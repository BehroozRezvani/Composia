import { expect, test, type Request } from '@playwright/test'
import { gzipSync } from 'node:zlib'
import { sitePath } from './site-path'

// Each test starts with a fresh browser cache. Use decoded responses and the same
// gzip settings on every host so the preview server's compression is irrelevant.
const budgets = [
  ['/', 20],
  ['/docs/introduction/', 25],
  ['/docs/element/', 25],
  ['/guide/', 30],
  ['/guide/scroll-view/', 30],
  ['/guide/texture/', 30],
  ['/cheatsheet/', 35],
] as const

for (const [path, limit] of budgets) {
  test(`cold load ${path} stays within ${limit} KiB`, async ({ page, baseURL }) => {
    const requests: Request[] = []
    page.on('request', (request) => requests.push(request))
    await page.addInitScript(() => {
      const metrics = window as Window & { shifts?: number }
      metrics.shifts = 0
      new PerformanceObserver((list) => {
        for (const entry of list.getEntries()) {
          const shift = entry as PerformanceEntry & { hadRecentInput: boolean; value: number }
          if (!shift.hadRecentInput) metrics.shifts! += shift.value
        }
      }).observe({ type: 'layout-shift', buffered: true })
    })
    await page.goto(sitePath(path))
    if (path.startsWith('/guide/')) await page.locator('[data-ready]').waitFor()
    await page.waitForLoadState('networkidle')
    const shifts = await page.evaluate(() => (window as Window & { shifts?: number }).shifts)
    expect(shifts).toBeLessThanOrEqual(0.05)
    const sizes: Record<string, number> = {}
    for (const request of requests) {
      const url = new URL(request.url())
      expect(url.origin).toBe(new URL(baseURL!).origin)
      expect(request.resourceType()).not.toBe('font')
      expect(url.pathname).not.toMatch(/\/(search|guide-index)\.json$/)
      const response = await request.response()
      expect(response?.ok(), url.pathname).toBe(true)
      const body = await response!.body()
      const size = /\.(png|webp|avif|jpe?g|woff2?)$/i.test(url.pathname) ? body.length : gzipSync(body).length
      sizes[url.pathname] = (sizes[url.pathname] ?? 0) + size
    }
    const total = Object.values(sizes).reduce((a, b) => a + b, 0)
    console.log(`${path} ${(total / 1024).toFixed(1)} KiB`)
    expect(total, JSON.stringify(sizes, null, 2)).toBeLessThanOrEqual(limit * 1024)
    expect(await page.locator('astro-island').count()).toBe(0)
    await expect
      .poll(() => page.locator('.search-btn use').evaluate((el: SVGUseElement) => el.getBBox().width))
      .toBeGreaterThan(0)
  })
}

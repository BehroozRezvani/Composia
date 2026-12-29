import { sitePath } from './site-path'
import { test, expect, type Page } from '@playwright/test'
import AxeBuilder from '@axe-core/playwright'
import { existsSync, readFileSync, readdirSync } from 'node:fs'

test('interactive layers, GPU and theme persistence', async ({ page }) => {
  await page.goto(sitePath('/'))
  await page.locator('#spacing').press('Home')
  await expect(page.locator('figcaption output')).toHaveText('0%')
  await expect(page.locator('#spacing')).toHaveAttribute('aria-valuetext', '0%')
  await expect(page.locator('.annotations')).toHaveCSS('opacity', '0')
  await page.locator('.drawing').hover({ position: { x: 150, y: 110 } })
  await page.mouse.down()
  const diagram = (await page.locator('.drawing').boundingBox())!
  await page.mouse.move(diagram.x + 150, diagram.y + 40)
  await page.mouse.up()
  await expect(page.locator('#spacing')).not.toHaveValue('0')
  await page.locator('canvas').press('ArrowRight')
  await expect(page.locator('.controls b')).toHaveText('2')
  for (const [key, value, frames] of [
    ['End', '359', '3'],
    ['End', '359', '3'],
    ['Home', '0', '4'],
    ['Home', '0', '4'],
  ]) {
    await page.locator('canvas').press(key)
    await expect(page.locator('canvas')).toHaveAttribute('aria-valuenow', value)
    await expect(page.locator('.controls b')).toHaveText(frames)
  }
  await page.getByText('Animation code').click()
  await expect(page.locator('#source code')).toContainText('CreateScalarKeyFrameAnimation')
  await page.locator('#theme').click()
  await page.locator('.primary').first().click()
  await expect(page.locator('h1')).toHaveText('Installation')
  await expect(page.locator('html')).toHaveAttribute('data-theme', 'dark')
})

test('GPU manual playback with reduced motion and primary drag only', async ({ page }) => {
  await page.goto(sitePath('/'))
  const pulse = page.locator('#pulse')
  await expect(pulse).toHaveAttribute('aria-pressed', 'false')
  await pulse.click()
  await expect(pulse).toHaveAttribute('aria-pressed', 'true')
  const dot = pulse.locator('i')
  await expect(dot).toHaveCSS('animation-duration', '1.8s')
  await expect(dot).toHaveCSS('animation-iteration-count', 'infinite')
  await pulse.click()
  await expect(dot).toHaveCSS('animation-name', 'none')
  const frames = page.locator('.controls b')
  await page.getByRole('button', { name: 'Turn left' }).click()
  await page.getByRole('button', { name: 'Turn right' }).click()
  await expect(frames).toHaveText('3')
  const canvas = page.locator('canvas')
  for (const button of ['right', 'left'] as const) {
    await canvas.hover()
    const rect = (await canvas.boundingBox())!
    await page.mouse.down({ button })
    await page.mouse.move(rect.x + rect.width * 0.6, rect.y + rect.height / 2)
    await page.mouse.up({ button })
    if (button === 'right') await expect(frames).toHaveText('3')
    else await expect(frames).not.toHaveText('3')
  }
})

test('search opens on shortcut, navigates to API and copies code', async ({ page, context }) => {
  await context.grantPermissions(['clipboard-read', 'clipboard-write'])
  await page.goto(sitePath('/'))
  await page.keyboard.press('Control+k')
  const box = page.getByRole('searchbox')
  for (const delimiter of ['::', '___', '---']) {
    await box.fill(delimiter)
    await expect(page.locator('#search p')).toHaveText('Suggested pages')
  }
  for (const [query, href] of [
    ['::Window', '/docs/window/'],
    ['composia::Window', '/docs/window/'],
    ['on_paint', '/docs/window/#window-hooks'],
    ['set_bounds', '/docs/window/#showing-and-invalidation'],
    ['composia::layout', '/docs/layout/'],
    ['composia::layout::stack', '/docs/layout/#stack'],
    ['composia::Button', '/docs/button/'],
    ['composia::controls::Button', '/docs/control/#button'],
    ['Window::set_bounds', '/docs/window/#showing-and-invalidation'],
    ['Window::Frame::extended', '/docs/window/#window-options'],
    ['Image::Stretch::uniformToFill', '/docs/image/#image'],
    ['composia::Text', '/docs/text/'],
    ['Image', '/docs/image/'],
    ['Panel', '/docs/panel/'],
    ['composia::controls::Progress', '/docs/progress/'],
    ['ElementWindow::set_title_bar', '/docs/element-window/#title-bar'],
    ['Window::on_key_unhandled', '/docs/window/#unhandled-keys'],
    ['Window::set_synchronized_resize', '/docs/window/#synchronized-resizing'],
    ['Slider::on_commit', '/docs/control/#slider'],
    ['TextBox::rtf', '/docs/text-box/#document-and-selection'],
    ['composia::animations::implicit_offset()', '/docs/animation-helpers/#implicit_offset'],
  ]) {
    await box.fill(query)
    await expect(page.locator('.results a').first()).toHaveAttribute('href', sitePath(href))
  }
  for (const query of ['forceWarp', 'highContrast', 'COMPOSIA_BUILD_CONTROLS', 'x64-windows-static']) {
    await box.fill(query)
    await expect(page.locator('.results')).toContainText(new RegExp(query, 'i'))
  }
  await box.fill('implicit_offset')
  await expect(page.locator('.results a').first()).toContainText('AnimationHelpers.hpp')
  await box.press('ArrowDown')
  await expect(page.locator('.results a').first()).toBeFocused()
  await page.keyboard.press('ArrowDown')
  await expect(page.locator('.results a').nth(1)).toBeFocused()
  await page.keyboard.press('ArrowUp')
  await page.keyboard.press('Enter')
  await expect(page).toHaveURL(/animation-helpers\/#implicit_offset$/)
  await page.locator('#implicit_offset + p + .snippet button').click()
  await expect(page.locator('#implicit_offset + p + .snippet [role=status]')).toHaveText('Copied')
  expect(await page.evaluate(() => navigator.clipboard.readText())).toContain('implicit_offset')
  await page.locator('.search-btn').click()
  await box.fill('zzznotfoundzz')
  await expect(page.locator('#search p')).toContainText('No results')
  await page.keyboard.press('Escape')
  await expect(page.locator('#search')).not.toBeVisible()
})

test('mobile menus and deep links', async ({ page }) => {
  await page.setViewportSize({ width: 360, height: 800 })
  await page.goto(sitePath('/'))
  await page.locator('.menu').click()
  await page.getByRole('link', { name: 'Documentation', exact: true }).click()
  await page.locator('#browse').click()
  await expect(page.locator('#chapter-nav [aria-current]')).toBeFocused()
  await page.keyboard.press('Shift+Tab')
  await expect(page.locator('#chapter-nav summary').first()).toBeFocused()
  await page.keyboard.press('Shift+Tab')
  await expect(page.locator('#browse')).toBeFocused()
  await expect(page.locator('#chapter-nav')).toBeVisible()
  await page.keyboard.press('Tab')
  await page.keyboard.press('Escape')
  await expect(page.locator('#chapter-nav')).not.toBeVisible()
  await expect(page.locator('#browse')).toBeFocused()
  await page.keyboard.press('Enter')
  await page.locator('#chapter-nav').getByText('Your first window').click()
  await expect(page.locator('h1')).toHaveText('Your first window')
  await page.goto(sitePath('/guide/#layout'))
  await expect(page.locator('[data-lesson=layout]')).toBeVisible()
})

test('guide validates edits and exports the edited C++ for each lesson', async ({ page, context }) => {
  await context.grantPermissions(['clipboard-read', 'clipboard-write'])
  await page.goto(sitePath('/guide/'))
  const drawing = page.locator('[data-ready="paint"]')
  const initialCircle = await drawing.locator('circle').first().elementHandle()
  await drawing.locator('[data-slider="0"]').press('ArrowRight')
  await expect(drawing.locator('[data-value="0"]')).toHaveValue('73')
  await expect(drawing.locator('circle').first()).toHaveAttribute('r', '73')
  expect(await initialCircle!.evaluate((node) => node.isConnected)).toBe(true)
  await drawing.locator('[data-copy-lesson]').click()
  await expect(drawing.locator('[data-copy-lesson]')).toHaveText('Copied')
  expect(await page.evaluate(() => navigator.clipboard.readText())).toContain('const float radius = 73;')
  const ids = ['paint', 'layout', 'visuals', 'animation']
  const solutions = [
    [36, 72],
    [120, 10],
    [380, 180],
    [1000, 332],
  ]
  const expectedCode = [
    ['const float radius = 36;', 'const float spacing = 72;', 'draw.context()->FillEllipse('],
    ['const float width = 120;', 'const float gap = 10;', 'layout::stack('],
    ['c, {380, 180}', 'animations::center_in_parent(tile, box);'],
    [
      'animations::implicit_offset(tile, 1000ms);',
      'destination = 332;',
      'tile.Offset({atTarget ? destination : 24.0f, 78, 0});',
    ],
  ]
  for (const [i, id] of ids.entries()) {
    await page.locator('#choose').click()
    await page.locator('[data-step="' + id + '"]').click()
    const panel = page.locator('[data-lesson="' + id + '"]')
    await expect(panel.locator('.lesson-notes a[href$="/docs/quickstart/"]')).toBeVisible()
    const fields = panel.locator('[data-value="0"]')
    await fields.first().fill('-1')
    await expect(panel.locator('[data-download]')).toBeDisabled()
    for (const [n, value] of solutions[i].entries())
      await panel
        .locator('[data-value="' + n + '"]')
        .first()
        .fill(String(value))
    await expect(panel.locator('.lesson-task')).toHaveClass(/solved/)
    if (i === 3) await panel.locator('[data-replay]').click()
    const file = page.waitForEvent('download')
    await panel.locator('[data-download]').click()
    const download = await file
    expect(download.suggestedFilename()).toBe('main.cpp')
    const program = readFileSync(await download.path(), 'utf8')
    expect(program).toContain('wWinMain')
    for (const fragment of expectedCode[i]) expect(program).toContain(fragment)
    await panel.locator('[data-reset]').click()
    await expect(panel.locator('.lesson-task')).not.toHaveClass(/solved/)
  }
})

async function audit(page: Page, state: string) {
  expect(await page.evaluate(() => document.body.scrollWidth <= innerWidth), state).toBe(true)
  const results = await new AxeBuilder({ page }).analyze()
  expect
    .soft(
      results.violations.map((v) => [v.id, v.nodes[0].target, v.nodes[0].failureSummary]),
      state,
    )
    .toEqual([])
}

for (const colorScheme of ['light', 'dark'] as const) {
  for (const width of [375, 1366]) {
    test(`accessibility in ${colorScheme} at ${width}px`, async ({ page }) => {
      test.setTimeout(90000)
      await page.emulateMedia({ colorScheme })
      await page.setViewportSize({ width, height: 880 })
      for (const path of [
        '/',
        '/docs/introduction/',
        '/docs/installation/',
        '/docs/element/',
        '/docs/api/',
        '/docs/configuration/',
        '/docs/benchmarks/',
        '/guide/',
        '/guide/#animation',
      ]) {
        await page.goto(sitePath(path))
        await audit(page, path)
      }
      await page.locator('[data-lesson=animation] [data-value="0"]').fill('-1')
      await audit(page, 'invalid guide value')
      await page.locator('[data-reset]').click()
      await page.locator('[data-full]').click()
      await audit(page, 'full program')
      await page.keyboard.press('Escape')
      await page.locator('#choose').click()
      await audit(page, 'catalog')
      await page.keyboard.press('Escape')
      await page.goto(sitePath('/cheatsheet/'))
      await audit(page, 'cheat sheet')
      await page.locator('.filter input').fill('on_paint')
      await audit(page, 'filtered cheat sheet')
      await page.goto(sitePath('/'))
      await page.getByText('Animation code').click()
      await audit(page, 'GPU animation code')
      await page.locator('.search-btn').click()
      await page.getByRole('searchbox').fill('set_bounds')
      await page.locator('.results a').first().waitFor()
      await audit(page, 'search results')
      if (width === 375) {
        await page.goto(sitePath('/docs/api/'))
        await page.locator('.menu').click()
        await audit(page, 'mobile navigation')
        await page.keyboard.press('Escape')
        await page.locator('#browse').click()
        await audit(page, 'documentation drawer')
      }
    })
  }
}

test('benchmark tables report the recorded medians for each workload', async ({ page }) => {
  await page.goto(sitePath('/docs/benchmarks/'))
  const workloads = [
    [
      'present',
      'window-presentation-and-memory',
      ['first_present_ms', 'present_p50_ms', 'present_p95_ms', 'private_150_bytes'],
    ],
    [
      'throughput',
      'completed-drawing-throughput',
      ['frames_per_second', 'batch_frame_p50_ms', 'batch_frame_p95_ms', 'private_600_bytes'],
    ],
    [
      'verified',
      'synchronous-pixel-readback',
      ['startup_ms', 'frame_p50_ms', 'frame_p95_ms', 'private_bytes', 'exe_bytes'],
    ],
  ] as const
  for (const [name, section, metrics] of workloads) {
    const file = `benchmarks/2026-12-17/${name}.csv`
    await expect(page.locator(`a[href$="/${file}"]`)).toBeVisible()
    const [header, ...rows] = readFileSync('../' + file, 'utf8')
      .trim()
      .split(/\r?\n/)
      .map((line) => line.split(','))
    const table = page.locator(`[aria-labelledby="${section}"] table`)
    await expect(table.locator('th')).toHaveText(['Metric', 'Composia', 'Direct2D', 'Win32 GDI'])
    for (const [index, backend] of ['Composia', 'Direct2D', 'Gdi'].entries()) {
      const trials = rows.filter((row) => row[1] === backend)
      expect(trials).toHaveLength(11)
      const expected = metrics.map((metric) => {
        const column = header.indexOf(metric)
        const value = trials.map((row) => Number(row[column])).sort((a, b) => a - b)[5]
        if (metric === 'exe_bytes') return value / 1024 + ' KiB'
        if (metric.endsWith('_bytes')) return (value / 1048576).toFixed(2) + ' MiB'
        if (metric === 'frames_per_second') return Math.round(value).toLocaleString('en-US')
        return value.toFixed(name === 'present' || metric === 'startup_ms' ? 2 : 3) + ' ms'
      })
      await expect(table.locator(`td:nth-child(${index + 2})`)).toHaveText(expected)
    }
  }
})

test('guide sections keep their examples and links to the public API', async ({ page }) => {
  await page.goto(sitePath('/docs/elements/'))
  await expect(page.locator('#a-row-of-swatches ~ .snippet').first()).toContainText('class Swatch')
  await expect(page.locator('#labels-images-and-panels ~ .snippet').first()).toContainText('composia::Text')
  await expect(page.locator('#expanding-damage-for-effects ~ .snippet').first()).toContainText('set_damage_expander')
  await page.goto(sitePath('/docs/text-input/'))
  await expect(page.locator('#rich-text-and-rtf ~ .snippet').first()).toContainText('.richText = true')
  await page.goto(sitePath('/docs/controls/'))
  await expect(page.locator('#sliders-and-progress-indicators ~ .snippet').first()).toContainText('on_commit')
  await expect(page.locator('.prose a[href$="/docs/progress/"]')).toHaveText('Progress.hpp')
})

test('documentation redirects, example images and static resources', async ({ page, request }) => {
  for (const route of ['/docs', '/docs/']) {
    await page.goto(sitePath(route))
    await expect(page).toHaveURL(/\/docs\/introduction\/$/)
  }
  await page.goto(sitePath('/docs/examples/#composia-clock'))
  const examples = page.locator('.doc img')
  await expect(examples).toHaveCount(2)
  for (const image of await examples.all()) {
    await image.scrollIntoViewIfNeeded()
    await expect.poll(() => image.evaluate((img: HTMLImageElement) => img.naturalWidth)).toBeGreaterThan(0)
  }
  for (const path of ['/robots.txt', '/licenses.txt', '/404.html']) {
    expect((await request.get(sitePath(path))).status(), path).toBe(200)
  }
  expect((await page.goto(sitePath('/docs/unknown-page/')))?.status()).toBe(404)
  await expect(page.locator('h1')).toHaveText('Page not found')
})

test('static pages have titles, descriptions, one H1 and valid local destinations', async ({ context }) => {
  test.setTimeout(90000)
  const children = (dir: string) =>
    readdirSync('dist/' + dir, { withFileTypes: true })
      .filter((f) => f.isDirectory())
      .map((f) => '/' + dir + '/' + f.name + '/')
  const groups = [['/', '/cheatsheet/'], ['/guide/', ...children('guide')], children('docs')]
  const licenses = readFileSync('dist/licenses.txt', 'utf8')
  expect(licenses).toBe(readFileSync('../LICENSE', 'utf8'))
  const targets = new Set<string>([sitePath('/licenses.txt')])
  const hrefs = new Set<string>()
  const titles = new Set<string>()
  const errors: string[] = []
  // Chromium throttles a single tab after 100 rapid navigations.
  for (const routes of groups) {
    const page = await context.newPage()
    page.on('pageerror', (e) => errors.push(e.message))
    await page.setViewportSize({ width: 320, height: 720 })
    for (const route of routes) {
      await page.goto(sitePath(route))
      await page.evaluate(() => document.fonts.ready)
      const result = await page.evaluate(() => ({
        links: Array.from(document.links, (a) => a.href)
          .filter((url) => url.startsWith(location.origin))
          .map((url) => url.slice(location.origin.length)),
        ids: Array.from(document.querySelectorAll('[id]'), (el) => el.id),
        h1: document.querySelectorAll('h1').length,
        title: document.title,
        meta: document.querySelector('meta[name=description]')?.getAttribute('content'),
        overflow: document.body.scrollWidth - innerWidth,
      }))
      expect(result.overflow, route).toBeLessThanOrEqual(0)
      expect(result.h1, route).toBe(1)
      expect(result.meta, route).toBeTruthy()
      titles.add(result.title)
      targets.add(sitePath(route))
      result.ids.forEach((id) => targets.add(sitePath(route) + '#' + id))
      result.links.forEach((link) => hrefs.add(decodeURI(link)))
    }
    await page.close()
  }
  const index = JSON.parse(readFileSync('dist/search.json', 'utf8'))
  expect(
    index.find((entry: { heading: string }) => entry.heading === 'Choose a starting point').text,
  ).not.toContain('---')
  expect(index.find((entry: { heading: string }) => entry.heading === 'implicit_offset').text).not.toContain(
    'cpp ',
  )
  for (const section of index) hrefs.add(section.url)
  expect([...hrefs].filter((href) => !targets.has(href))).toEqual([])
  expect(errors).toEqual([])
  expect(titles.size).toBe(groups.flat().length)
})

test('canonical metadata, sitemap and robots match the production origin', async ({ page }) => {
  const robots = readFileSync('dist/robots.txt', 'utf8')
  const missing = readFileSync('dist/404.html', 'utf8')
  expect(missing).toContain('noindex')
  expect(missing).not.toMatch(/rel="canonical"|property="og:url"/)
  await page.goto(sitePath('/'))
  const origin =
    process.env.SITE_URL ||
    (await page.evaluate(() => document.querySelector<HTMLLinkElement>('link[rel=canonical]')?.href))
  if (!origin) {
    expect(robots).not.toContain('Sitemap:')
    expect(existsSync('dist/sitemap-index.xml')).toBe(false)
    return
  }
  const url = (path: string) => new URL(sitePath(path), origin).href
  expect(robots).toContain('Sitemap: ' + url('/sitemap-index.xml'))
  expect(readFileSync('dist/sitemap-index.xml', 'utf8')).toContain(url('/sitemap-0.xml'))
  const sitemap = readFileSync('dist/sitemap-0.xml', 'utf8')
  expect(sitemap).not.toContain('/404')
  for (const path of ['/', '/guide/', '/cheatsheet/', '/docs/quickstart/']) {
    await page.goto(sitePath(path))
    await expect(page.locator('link[rel=canonical]')).toHaveAttribute('href', url(path))
    await expect(page.locator('meta[property="og:url"]')).toHaveAttribute('content', url(path))
    expect(sitemap).toContain('<loc>' + url(path) + '</loc>')
    if (path === '/guide/') {
      await page.locator('[data-ready=paint]').waitFor()
      await page.locator('.lesson-next').click()
      await expect(page.locator('[data-ready=layout]')).toBeVisible()
      await expect(page.locator('link[rel=canonical]')).toHaveAttribute('href', url('/guide/layout/'))
      await expect(page.locator('meta[property="og:url"]')).toHaveAttribute('content', url('/guide/layout/'))
      expect(sitemap).toContain('<loc>' + url('/guide/layout/') + '</loc>')
    }
  }
})

test('documentation tracks the reading position across large scroll jumps', async ({ page }) => {
  await page.setViewportSize({ width: 1440, height: 820 })
  await page.goto(sitePath('/docs/element/'))
  const sections = page.locator('.prose h2')
  for (const index of [0, 4, 1]) {
    const heading = sections.nth(index)
    await heading.evaluate((node) => window.scrollBy(0, node.getBoundingClientRect().top - 115))
    await expect(page.locator('.contents .reading')).toHaveAttribute(
      'href',
      '#' + (await heading.getAttribute('id')),
    )
  }
})

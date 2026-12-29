import { sitePath } from './site-path'
import { test, expect } from '@playwright/test'
import { readdirSync, readFileSync } from 'node:fs'
import { lessons } from '../src/guide/lessons'
import { defaults, program } from '../src/guide/program'
import { sheet } from '../src/lib/cheatsheet'
import { pages } from '../src/lib/docs'

test('bitmap and progress previews follow the native sizing and value rules', () => {
  const image = lessons.find((l) => l.id === 'image')!
  const pixels = defaults(image)
  pixels[1] = '192'
  for (const [mode, size] of [
    ['none', '120 × 90'],
    ['uniform', '293.3 × 220'],
    ['fill', '420 × 220'],
    ['uniformToFill', '420 × 315'],
  ]) {
    pixels[0] = mode
    expect(image.preview(pixels, 0).readout).toContain(size)
    expect(program(image, pixels)).toContain('Image::Stretch::' + mode)
  }

  const progress = lessons.find((l) => l.id === 'progress')!
  const values = defaults(progress)
  values[1] = '0'
  expect(progress.preview(values, 0).readout).toContain('Busy')
  values[0] = 'true'
  expect(progress.preview(values, 0).readout).toContain('0 of 100')
  values[1] = '75'
  expect(progress.preview(values, 0).svg).toContain('width="315"')
})

test('every guide binds each field, solves its exercise and exports the matching source', async ({
  page,
}) => {
  test.setTimeout(90000)
  const errors: string[] = []
  page.on('pageerror', (e) => errors.push(e.message))
  await page.setViewportSize({ width: 320, height: 820 })
  await page.goto(sitePath('/guide/'))
  await page.locator('[data-ready=paint]').waitFor()
  expect(new Set(lessons.map((l) => l.id)).size).toBe(lessons.length)
  expect(
    await page.locator('[data-step]').evaluateAll((links) => links.map((a) => a.getAttribute('data-step'))),
  ).toEqual(lessons.map((l) => l.id))
  for (const lesson of lessons) {
    const original = defaults(lesson)
    const solution = original.map((v, i) => String(lesson.solution[i] ?? v))
    const baseline = program(lesson)
    expect(baseline).not.toMatch(/\$\d+/)
    expect(baseline).toContain('int WINAPI wWinMain(')
    expect(baseline).toContain('window.show(showCommand);')
    expect(baseline).toContain('app.close();')
    for (const [i, field] of lesson.fields.entries()) {
      const variant = [...original]
      variant[i] =
        field.type === 'number'
          ? String(+field.initial === field.min ? field.max : field.min)
          : field.type === 'choice'
            ? field.choices![1]
            : field.type === 'color'
              ? '#ca00fe'
              : '<g id="unsafe">λ\\'
      expect(program(lesson, variant), lesson.id + ' ' + field.label).not.toBe(baseline)
      const { svg } = lesson.preview(variant, 1)
      expect(svg, lesson.id).not.toMatch(/NaN|Infinity|undefined|<g id="unsafe"/)
    }
    await page.locator('[data-step="' + lesson.id + '"]').evaluate((a: HTMLAnchorElement) => a.click())
    await page.locator('[data-ready="' + lesson.id + '"]').waitFor()
    const result = await page.evaluate(
      ({ id, solution }) => {
        const panel = document.querySelector<HTMLElement>('[data-lesson="' + id + '"]')!
        const update = (el: HTMLInputElement, value: string) => {
          el.value = value
          el.dispatchEvent(new Event('input', { bubbles: true }))
        }
        solution.forEach((value, i) => {
          const field = panel.querySelector<HTMLInputElement>('[data-slider="' + i + '"]')!
          update(field, value)
          for (const inline of panel.querySelectorAll<HTMLInputElement>('[data-value="' + i + '"]')) {
            if (inline.value !== (field.type === 'color' ? value.slice(1).toUpperCase() : value))
              throw new Error(id + ' field ' + i)
          }
        })
        panel.querySelector<HTMLButtonElement>('[data-replay]:not([hidden])')?.click()
        panel.querySelector<HTMLButtonElement>('[data-full]')!.click()
        const text = document.querySelector<HTMLTextAreaElement>('#program[open] textarea')!.value
        document.querySelector<HTMLDialogElement>('#program')!.close()
        return {
          text,
          solved: !!panel.querySelector('.lesson-task.solved'),
          width: document.body.scrollWidth,
          svg: panel.querySelector('[data-scene]')!.innerHTML,
        }
      },
      { id: lesson.id, solution },
    )
    expect(result.solved, lesson.id).toBe(true)
    expect(result.text, lesson.id).toBe(program(lesson, solution))
    expect(result.width, lesson.id).toBeLessThanOrEqual(320)
    expect(result.svg, lesson.id).not.toMatch(/NaN|Infinity|undefined/)
  }
  expect(errors).toEqual([])
})

test('filter lessons, edit Unicode and color values, copy and restore a complete program', async ({
  page,
  context,
}) => {
  await context.grantPermissions(['clipboard-read', 'clipboard-write'])
  await page.goto(sitePath('/guide/'))
  const choose = page.locator('#choose')
  await choose.click()
  const filter = page.locator('#catalog input')
  await filter.fill('does-not-exist')
  await expect(page.locator('#catalog [role=status]')).toBeVisible()
  await filter.fill('TextLayout')
  await page.locator('[data-step=typography]').click()
  await page.locator('[data-ready=typography]').waitFor()
  await page.locator('[data-slider="0"]').fill('Hi "λ" \\ <script>')
  await page.locator('[data-value="3"]').fill('bada55')
  await expect(page.locator('[data-slider="3"]')).toHaveValue('#bada55')
  await expect(page.locator('[data-scene] text')).toHaveText('Hi "λ" \\ <script>')
  const full = page.locator('[data-full]')
  await full.click()
  const editor = page.locator('#program textarea')
  const text = await editor.inputValue()
  expect(text).toContain('L"Hi \\"\\u03bb\\" \\\\ <script>"')
  expect(text).toContain('0xBADA55')
  const custom = text + '// custom edit\n'
  await editor.fill(custom)
  await page.locator('[data-copy-full]').click()
  await expect(page.locator('[data-copy-full]')).toHaveText('Copied')
  const copied = await page.evaluate(() => navigator.clipboard.readText())
  // Windows clipboard text uses CRLF while the textarea uses LF.
  expect(copied.replaceAll('\r\n', '\n')).toBe(custom)
  const waiting = page.waitForEvent('download')
  await page.locator('[data-save]').click()
  expect(readFileSync(await (await waiting).path(), 'utf8')).toBe(custom)
  await page.keyboard.press('Escape')
  await expect(full).toBeFocused()
  await expect(page.locator('[data-draft]')).toBeVisible()
  const customDownload = page.waitForEvent('download')
  await page.locator('[data-download]').click()
  expect(readFileSync(await (await customDownload).path(), 'utf8')).toBe(custom)
  await page.locator('[data-next]').click()
  await expect(page.locator('[data-lesson=window]')).toBeVisible()
  await expect(page.locator('[data-draft]')).toBeHidden()
  await page.goBack()
  await expect(page.locator('[data-lesson=typography]')).toBeVisible()
  await full.click()
  await expect(editor).toHaveValue(custom)
  await page.locator('[data-restore]').click()
  await expect(editor).toHaveValue(text)
})

test('cheat sheet covers all public headers, copies includes and finds qualified members', async ({
  page,
  context,
}) => {
  await context.grantPermissions(['clipboard-read', 'clipboard-write'])
  await page.goto(sitePath('/cheatsheet/'))
  const entries = sheet.flatMap((g) => g.entries)
  const headers = [
    'Version.hpp', // Generated by CMake from cmake/Version.hpp.in.
    ...['../include/composia', '../controls/include/composia'].flatMap((dir) =>
      readdirSync(dir).filter((file) => file.endsWith('.hpp')),
    ),
  ].sort()
  expect(pages.filter((p) => p.namespace).map((p) => p.title).sort()).toEqual(headers)
  expect(entries.map((e) => e.page.title).sort()).toEqual(headers)
  for (const e of entries) expect(e.lesson, e.header).toBeDefined()
  await expect(page.locator('article')).toHaveCount(entries.length)
  const filter = page.locator('.filter input')
  await filter.fill('composia::Window::on_paint')
  await expect(page.locator('article:visible')).toHaveCount(1)
  await expect(page.locator('#window .block:visible pre')).toContainText('void on_paint()')
  await page.locator('#window [data-copy]').click()
  await expect(page.locator('#window [role=status]')).toHaveText('Copied')
  expect(await page.evaluate(() => navigator.clipboard.readText())).toBe('#include <composia/Window.hpp>')
  await filter.fill('not_a_function')
  await page.locator('#empty button').click()
  await page.locator('#expand').click()
  await expect(page.locator('details[open]')).toHaveCount(entries.length)
  await page.locator('#expand').click()
  await expect(page.locator('details[open]')).toHaveCount(0)
  await page.locator('#timer .reference>a').click()
  await expect(page.locator('[data-lesson=timer]')).toBeVisible()
})

test.describe('without JavaScript', () => {
  test.use({ javaScriptEnabled: false })
  test('static guides expose complete source, preview and working pagination', async ({ page }) => {
    await page.goto(sitePath('/guide/layout/'))
    for (const lesson of lessons.slice(1, 3)) {
      await expect(page.locator('#lesson-title')).toHaveText(lesson.title)
      await expect(page.locator('.lesson-editor pre')).toBeVisible()
      await expect(page.locator('.lesson-editor pre')).toHaveText(program(lesson))
      await expect(page.locator('[data-scene] rect').first()).toBeVisible()
      await expect(page.locator('[data-context]')).toHaveText(lesson.context)
      await page.locator('.lesson-next').click()
    }
  })
})

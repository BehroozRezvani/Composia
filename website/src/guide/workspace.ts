import { sitePath } from '../lib/site-path'
import { editorMarkup } from './editor'
import { normalize } from './routes'
import { defaults, library, program, snippet } from './program'
import type { Lesson, Shape } from './model'

const get = <T extends HTMLElement = HTMLElement>(selector: string) =>
  document.querySelector<T>('.lessons ' + selector)!
const button = (selector: string) => get<HTMLButtonElement>(selector)
const catalog = get<HTMLDialogElement>('#catalog')
const modal = get<HTMLDialogElement>('#program')
const editor = get<HTMLTextAreaElement>('#program textarea')
const filter = get<HTMLInputElement>('#catalog input')
const links = Array.from(catalog.querySelectorAll('a'))
const topics = import.meta.glob<Record<string, Lesson[]>>('./{foundations,windows,controls,lists,graphics,tree}.ts')
const references = get('.lesson-notes nav')
const titles: Record<string, string> = JSON.parse(references.dataset.titles!)
const panel = get('[data-lesson]')
const scene = panel.querySelector<SVGSVGElement>('[data-scene]')!
const play = button('[data-replay]')
const error = get('.lesson-error')
const source = get('.lesson-source')
const controls = get('.lesson-controls')
const full = button('[data-full]')
const download = button('[data-download]')
const copy = button('[data-copy-lesson]')
const drafts = new Map<string, string>()
const states = new Map<string, string[]>()
let index = links.findIndex((a) => a.hasAttribute('aria-current'))
let step = 0
let lesson: Lesson
let values: string[]
type Control = HTMLInputElement | HTMLSelectElement
let inputs: Control[] = []

function renderCode(reuse = false) {
  if (!reuse) {
    const markup = editorMarkup(lesson, values)
    source.innerHTML = markup.source
    controls.innerHTML = markup.controls
  }
  inputs = Array.from(panel.querySelectorAll<Control>('[data-value],[data-slider]'))
  source.scrollTo(0, 0)
}

function updateGeometry(shapes: Shape[]) {
  shapes.forEach(([tag, attrs], i) => {
    let node = scene.children[i]
    if (node?.localName !== tag) {
      const next = document.createElementNS('http://www.w3.org/2000/svg', tag)
      if (node) node.replaceWith(next)
      else scene.append(next)
      node = next
    }
    for (const [key, value] of Object.entries(attrs)) {
      if (node.getAttribute(key) !== String(value)) node.setAttribute(key, String(value))
    }
  })
  while (scene.childElementCount > shapes.length) scene.lastElementChild!.remove()
}

let frame = 0
let animation: Animation | undefined
function draw(animate = false) {
  cancelAnimationFrame(frame)
  frame = 0
  animation?.cancel()
  const preview = lesson.preview(values, step)
  if (preview.shapes) updateGeometry(preview.shapes)
  else scene.innerHTML = preview.svg
  const label = lesson.title + '. ' + preview.readout
  if (scene.getAttribute('aria-label') !== label) {
    scene.setAttribute('aria-label', label)
    get('[data-readout]').textContent = preview.readout
  }
  if (animate && preview.duration) {
    const tile = scene.querySelector('[data-tile]')!
    const frames =
      preview.fade !== undefined
        ? [{ opacity: preview.fade }, { opacity: Number(tile.getAttribute('opacity')) }]
        : [{ transform: `translateX(${preview.dx}px)` }, { transform: 'translateX(0)' }]
    animation = tile.animate(frames, { duration: preview.duration, easing: 'ease-in-out' })
  }
}
let lastSolved: boolean | undefined
function progress() {
  const solved =
    error.hidden && lesson.solution.every((goal, i) => goal === null || String(goal) === values[i])
  if (lastSolved === solved) return
  lastSolved = solved
  links[index].classList.toggle('solved', solved)
  get('.lesson-task').classList.toggle('solved', solved)
  get('.lesson-task strong').textContent = solved ? 'Solved' : 'Try it'
  const message = solved ? lesson.result : lesson.task
  if (get('.lesson-task p').textContent !== message) get('.lesson-task p').textContent = message
  get('[data-progress]').textContent =
    catalog.querySelectorAll('.solved').length + ' / ' + links.length + ' solved'
}

function sync(changed?: Control, reuse = false) {
  step = 0
  const changedIndex = changed && Number(changed.dataset.value ?? changed.dataset.slider)
  if (changed) {
    const i = changedIndex!
    const field = lesson.fields[i]
    let value = changed.value
    if (field.type === 'color' && changed.dataset.value !== undefined) value = '#' + value.toLowerCase()
    if (field.type === 'number') value = String(Number(value))
    if (changed.validity.valid) {
      values[i] = value
      for (const other of inputs) {
        if (other === changed) continue
        if (other.dataset.value === String(i))
          other.value = field.type === 'color' ? value.slice(1).toUpperCase() : value
        if (other.dataset.slider === String(i)) other.value = value
      }
    }
  }
  let issue = ''
  for (const input of inputs) {
    const i = Number(input.dataset.value ?? input.dataset.slider)
    if (changed && error.hidden && changedIndex !== i) continue
    const field = lesson.fields[i]
    if (input.dataset.value !== undefined) {
      if (field.type === 'text')
        input.style.setProperty('--digits', Math.min(22, Math.max(5, input.value.length)) + 'ch')
      if (input.validity.valid) input.removeAttribute('aria-invalid')
      else input.setAttribute('aria-invalid', 'true')
      if (!input.validity.valid && !issue)
        issue =
          field.label +
          ' needs ' +
          (field.type === 'number'
            ? `a whole number from ${field.min} to ${field.max}`
            : 'six hexadecimal digits') +
          '. Preview paused.'
    } else if (input.type === 'range' || input.type === 'color') {
      const measurement = (values[i] + ' ' + (field.unit ?? '')).trim()
      input.nextElementSibling!.textContent = measurement
      if (input.type === 'range') input.setAttribute('aria-valuetext', measurement)
    }
  }
  if (changed && !issue && error.hidden) {
    progress()
    if (!frame) frame = requestAnimationFrame(() => draw())
    return
  }
  cancelAnimationFrame(frame)
  frame = 0
  error.hidden = !issue
  error.textContent = issue
  full.disabled = copy.disabled = play.disabled = !!issue
  updateDownload()
  progress()
  if (!issue && !reuse) draw()
}

let navigation = 0
async function openLesson(next: number, moveFocus: boolean, push = false) {
  const link = links[next]
  const topic = link.dataset.topic!
  const request = ++navigation
  const failure = get('[data-load-error]')
  failure.hidden = true
  catalog.close()
  modal.close()
  if (lesson && next === index) {
    if (moveFocus) get('#lesson-title').focus()
    return
  }
  let selected: Lesson | undefined
  try {
    const module = await topics['./' + topic + '.ts']()
    selected = module[topic].find((item) => item.id === link.dataset.step)
  } catch {
    // A stale cached page can reference a chunk removed by a new deployment.
  }
  if (request !== navigation) return
  if (!selected) {
    failure.hidden = false
    failure.textContent = 'Unable to load this playground. Reload the page to try again.'
    return
  }
  if (push && location.href !== link.href) history.pushState(null, '', link.href)
  const reuse = !lesson && panel.dataset.lesson === selected.id
  if (!reuse) {
    scene.replaceChildren()
    links[index].removeAttribute('aria-current')
  }
  lastSolved = undefined
  index = next
  lesson = selected
  values = states.get(lesson.id) ?? defaults(lesson)
  states.set(lesson.id, values)
  if (!reuse) updatePage(link)
  document.querySelectorAll('[data-library]').forEach((el) => (el.textContent = library(lesson)))
  source.inert = controls.inert = false
  button('[data-reset]').disabled = button('#choose').disabled = false
  renderCode(reuse)
  sync(undefined, reuse)
  panel.dataset.ready = lesson.id
  if (moveFocus) {
    get('#lesson-title').focus({ preventScroll: true })
    get('.lesson-nav').scrollIntoView({ block: 'start' })
  }
}

function updatePage(link: HTMLAnchorElement) {
  document.title = lesson.title + ' · Interactive C++ guide · Composia'
  document.querySelector('meta[name=description]')?.setAttribute('content', lesson.intro)
  const canonical = document.querySelector<HTMLLinkElement>('link[rel=canonical]')
  if (canonical) {
    canonical.href = new URL(link.pathname, canonical.href).href
    document.querySelector('meta[property="og:url"]')?.setAttribute('content', canonical.href)
  }
  document.querySelector('meta[property="og:description"]')?.setAttribute('content', lesson.intro)
  document.querySelector('meta[property="og:title"]')?.setAttribute('content', document.title)
  links[index].setAttribute('aria-current', 'step')
  panel.dataset.lesson = lesson.id
  get('#lesson-title').textContent = lesson.title
  get('.lesson-intro').textContent = lesson.intro
  get('[data-context]').textContent = lesson.context
  get('[data-optional]').hidden = !lesson.controls
  get('.lesson-dimensions').textContent = lesson.id === 'window' ? 'Scaled diagram' : '420 × 220 DIP'
  references.replaceChildren(
    ...lesson.docs.map((slug) => {
      const link = document.createElement('a')
      link.href = sitePath('/docs/' + slug + '/')
      link.textContent = titles[slug] + ' ↗'
      return link
    }),
  )
  get('[data-group]').textContent = lesson.group
  get('[data-position]').textContent = String(index + 1).padStart(2, '0') + ' / ' + links.length
  button('[data-prev]').disabled = index === 0
  button('[data-next]').disabled = index === links.length - 1
  const prev = get<HTMLAnchorElement>('[data-previous]')
  prev.hidden = index === 0
  prev.href = links[index - 1]?.href ?? link.href
  const forward = links[index + 1]
  get<HTMLAnchorElement>('.lesson-next').href = forward?.href ?? sitePath('/docs/examples/')
  get('.lesson-next span').textContent = forward ? 'Next lesson' : 'Explore examples'
  play.hidden = !lesson.action
  get('[data-replay] span').textContent = lesson.action ?? ''
}

panel.oninput = (e) => sync(e.target as Control)
panel.onchange = () => {
  if (!play.disabled && lesson.action === 'Replay' && !matchMedia('(prefers-reduced-motion: reduce)').matches)
    draw(true)
}
play.onclick = () => {
  step++
  draw(true)
}
button('[data-reset]').onclick = () => {
  values = defaults(lesson)
  states.set(lesson.id, values)
  renderCode()
  sync()
}
button('[data-prev]').onclick = () => openLesson(index - 1, true, true)
button('[data-next]').onclick = () => openLesson(index + 1, true, true)

let keywords: string[] | undefined
function search() {
  const terms = normalize(filter.value).trim().split(/\s+/)
  links.forEach(
    (a, i) => (a.hidden = !terms.every((t) => (keywords?.[i] ?? normalize(a.textContent!)).includes(t))),
  )
  catalog
    .querySelectorAll<HTMLElement>('nav div')
    .forEach((el) => (el.hidden = !el.querySelector('a:not([hidden])')))
  get('#catalog [role=status]').hidden = links.some((a) => !a.hidden)
}
button('#choose').onclick = async () => {
  filter.value = ''
  search()
  catalog.showModal()
  filter.focus()
  get('.lesson-steps').scrollTop = 0
  if (!keywords) {
    try {
      const response = await fetch(sitePath('/guide-index.json'))
      if (!response.ok) throw new Error()
      keywords = await response.json()
      search()
    } catch {
      filter.placeholder = 'Search by lesson title…'
    }
  }
}
filter.oninput = search
filter.onkeydown = (e) => {
  const first = links.find((a) => !a.hidden)
  if (e.key === 'Enter') first?.click()
  if (e.key === 'ArrowDown') {
    e.preventDefault()
    first?.focus()
  }
}
for (const a of [
  ...links,
  get<HTMLAnchorElement>('[data-previous]'),
  get<HTMLAnchorElement>('.lesson-next'),
]) {
  a.onclick = (e) => {
    if (e.metaKey || e.ctrlKey || e.shiftKey || e.altKey) return
    const next = links.findIndex((link) => link.href === a.href)
    if (next < 0) return
    e.preventDefault()
    openLesson(next, true, true)
  }
}
for (const dialog of [catalog, modal]) {
  dialog.querySelector<HTMLButtonElement>('[data-close]')!.onclick = () => dialog.close()
}

const timers = new Map<HTMLElement, number>()
async function clipboard(trigger: HTMLElement, text: string, original: string) {
  const status = trigger.querySelector('span')!
  try {
    await navigator.clipboard.writeText(text)
    status.textContent = 'Copied'
  } catch {
    status.textContent = 'Copy failed'
  }
  clearTimeout(timers.get(trigger))
  timers.set(
    trigger,
    window.setTimeout(() => (status.textContent = original), 2000),
  )
}
function save(text: string) {
  const link = document.createElement('a')
  link.href = URL.createObjectURL(new Blob([text], { type: 'text/plain;charset=utf-8' }))
  link.download = 'main.cpp'
  link.click()
  window.setTimeout(() => URL.revokeObjectURL(link.href), 1000)
}
copy.onclick = () => clipboard(copy, snippet(lesson, values), 'Copy')
download.onclick = () => save(drafts.get(lesson.id) ?? program(lesson, values))
const restore = button('[data-restore]')
const copyFull = button('[data-copy-full]')
function updateDownload() {
  get('[data-draft]').hidden = !drafts.has(lesson.id)
  download.disabled = !error.hidden || drafts.get(lesson.id)?.trim() === ''
  get('[data-download] span').textContent = drafts.has(lesson.id)
    ? 'Download custom main.cpp'
    : 'Download main.cpp'
}
function updateDraft() {
  const custom = editor.value !== program(lesson, values)
  if (custom) drafts.set(lesson.id, editor.value)
  else drafts.delete(lesson.id)
  updateDownload()
  restore.disabled = !custom
  button('[data-save]').disabled = copyFull.disabled = !editor.value.trim()
}
editor.oninput = updateDraft
restore.onclick = () => {
  editor.value = program(lesson, values)
  updateDraft()
  editor.focus()
}
full.onclick = () => {
  editor.value = drafts.get(lesson.id) ?? program(lesson, values)
  updateDraft()
  modal.showModal()
  editor.scrollTo(0, 0)
}
copyFull.onclick = () => clipboard(copyFull, editor.value, 'Copy full code')
button('[data-save]').onclick = () => save(editor.value)
function restoreLocation(moveFocus: boolean) {
  // Original bookmarks used /guide/#lesson. Keep them working alongside static lesson URLs.
  const hash = links.findIndex((link) => '#' + link.dataset.step === location.hash)
  const path = links.findIndex((link) => link.pathname === location.pathname)
  const next = hash >= 0 ? hash : Math.max(0, path)
  if (!moveFocus || next !== index || !lesson) openLesson(next, moveFocus)
  else navigation++
}
restoreLocation(false)
window.addEventListener('popstate', () => restoreLocation(true))

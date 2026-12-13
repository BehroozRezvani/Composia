import { sitePath } from '../lib/site-path'
import { lessons } from './lessons'
import { defaults, library, program, snippet } from './program'
import { escapeHtml, type Field } from './model'

const get = <T extends HTMLElement = HTMLElement>(selector: string) =>
  document.querySelector<T>('.lessons ' + selector)!
const button = (selector: string) => get<HTMLButtonElement>(selector)
const catalog = get<HTMLDialogElement>('#catalog')
const modal = get<HTMLDialogElement>('#program')
const editor = get<HTMLTextAreaElement>('#program textarea')
const filter = get<HTMLInputElement>('#catalog input')
const links = Array.from(catalog.querySelectorAll('a'))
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
const states = lessons.map(defaults)
let index = 0,
  step = 0,
  lesson = lessons[0],
  values = states[0]
type Control = HTMLInputElement | HTMLSelectElement
let inputs: Control[] = []

function control(field: Field, i: number, inline: boolean) {
  const value = escapeHtml(values[i])
  const name = escapeHtml(
    field.label + (inline ? ' in code' : '') + (field.unit ? ' (' + field.unit + ')' : ''),
  )
  const attrs = `aria-label="${name}" data-${inline ? 'value' : 'slider'}="${i}"`
  if (field.choices)
    return `<select ${attrs}>${field.choices.map((s) => `<option ${s === values[i] ? 'selected' : ''}>${escapeHtml(s)}</option>`).join('')}</select>`
  if (field.type === 'color')
    return inline
      ? `0x<input type="text" ${attrs} maxlength="6" required pattern="[0-9a-fA-F]{6}" value="${value.slice(1).toUpperCase()}" style="--digits:6ch">`
      : `<input type="color" ${attrs} value="${value}">`
  if (field.type === 'text') {
    const input = `<input type="text" ${attrs} value="${value}" maxlength="64" spellcheck="false" style="--digits:${Math.min(22, Math.max(5, value.length))}ch">`
    return inline ? 'L"' + input + '"' : input
  }
  return `<input type="${inline ? 'number' : 'range'}" ${attrs} min="${field.min}" max="${field.max}" required value="${value}" step="1" style="--digits:${Math.max(String(field.min).length, String(field.max).length)}ch">`
}

function renderCode() {
  source.innerHTML = lesson.code
    .split('\n')
    .map((line) => {
      const tokens = line.split(
        /(\$\d+|\/\/.*|\b(?:const|constexpr|auto|for|if|return|int|unsigned|float|bool|void|true|false)\b|\b(?:0x[\dA-F]+|\d+(?:\.\d+f)?)\b|\b\w+(?=\())/g,
      )
      return (
        '<div class="lesson-line">' +
        tokens
          .map((s, k) => {
            if (k % 2 === 0) return escapeHtml(s)
            if (s.startsWith('$')) {
              const i = Number(s.slice(1))
              return control(lesson.fields[i], i, true)
            }
            const kind = s.startsWith('//')
              ? 'comment'
              : /^\d/.test(s)
                ? 'literal'
                : tokens[k + 1]?.startsWith('(')
                  ? 'call'
                  : 'keyword'
            return `<span class="${kind}">${escapeHtml(s)}</span>`
          })
          .join('') +
        '</div>'
      )
    })
    .join('')
  controls.innerHTML = lesson.fields
    .map(
      (field, i) =>
        `<label class="field-${field.type}">${escapeHtml(field.label)}${control(field, i, false)}<span></span></label>`,
    )
    .join('')
  inputs = Array.from(panel.querySelectorAll<Control>('[data-value],[data-slider]'))
  source.scrollTo(0, 0)
}

function draw(animate = false) {
  const preview = lesson.preview(values, step)
  scene.innerHTML = preview.svg
  scene.setAttribute('aria-label', lesson.title + '. ' + preview.readout)
  get('[data-readout]').textContent = preview.readout
  if (animate && preview.duration) {
    const tile = scene.querySelector('[data-tile]')!
    const frames =
      preview.fade !== undefined
        ? [{ opacity: preview.fade }, { opacity: Number(tile.getAttribute('opacity')) }]
        : [{ transform: `translateX(${preview.dx}px)` }, { transform: 'translateX(0)' }]
    tile.animate(frames, { duration: preview.duration, easing: 'ease-in-out' })
  }
}
function progress() {
  const solved =
    error.hidden && lesson.solution.every((goal, i) => goal === null || String(goal) === values[i])
  links[index].classList.toggle('solved', solved)
  get('.lesson-task').classList.toggle('solved', solved)
  get('.lesson-task strong').textContent = solved ? 'Solved' : 'Try it'
  const message = solved ? lesson.result : lesson.task
  if (get('.lesson-task p').textContent !== message) get('.lesson-task p').textContent = message
  get('[data-progress]').textContent =
    catalog.querySelectorAll('.solved').length + ' / ' + lessons.length + ' solved'
}

function sync(changed?: Control) {
  step = 0
  if (changed) {
    const i = Number(changed.dataset.value ?? changed.dataset.slider)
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
    const field = lesson.fields[i]
    if (input.dataset.value !== undefined) {
      if (field.type === 'text')
        input.style.setProperty('--digits', Math.min(22, Math.max(5, input.value.length)) + 'ch')
      input.setAttribute('aria-invalid', String(!input.validity.valid))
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
  error.hidden = !issue
  error.textContent = issue
  full.disabled = copy.disabled = play.disabled = !!issue
  updateDownload()
  progress()
  if (!issue) draw()
}

function openLesson(moveFocus: boolean) {
  let next = location.hash ? lessons.findIndex((l) => '#' + l.id === location.hash) : 0
  if (next < 0 && moveFocus) return
  if (next < 0) next = 0
  catalog.close()
  modal.close()
  links[index].removeAttribute('aria-current')
  index = next
  lesson = lessons[index]
  values = states[index]
  links[index].setAttribute('aria-current', 'step')
  panel.dataset.lesson = lesson.id
  get('#lesson-title').textContent = lesson.title
  get('.lesson-intro').textContent = lesson.intro
  get('[data-context]').textContent = lesson.context
  get('[data-optional]').hidden = !lesson.controls
  document.querySelectorAll('[data-library]').forEach((el) => (el.textContent = library(lesson)))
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
  get('[data-position]').textContent = String(index + 1).padStart(2, '0') + ' / ' + lessons.length
  button('[data-prev]').disabled = index === 0
  button('[data-next]').disabled = index === lessons.length - 1
  const prev = get<HTMLAnchorElement>('[data-previous]')
  prev.hidden = index === 0
  prev.href = '#' + (lessons[index - 1]?.id ?? lesson.id)
  const forward = lessons[index + 1]
  get<HTMLAnchorElement>('.lesson-next').href = forward ? '#' + forward.id : sitePath('/docs/examples/')
  get('.lesson-next span').textContent = forward ? 'Next lesson' : 'Explore examples'
  play.hidden = !lesson.action
  get('[data-replay] span').textContent = lesson.action ?? ''
  renderCode()
  sync()
  if (moveFocus) {
    get('#lesson-title').focus({ preventScroll: true })
    get('.lesson-nav').scrollIntoView({ block: 'start' })
  }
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
  states[index] = values = defaults(lesson)
  renderCode()
  sync()
}
button('[data-prev]').onclick = () => (location.hash = lessons[index - 1].id)
button('[data-next]').onclick = () => (location.hash = lessons[index + 1].id)

const normalize = (s: string) =>
  s
    .toLowerCase()
    .replace(/^composia::/, '')
    .replace(/::|[-_]/g, ' ')
    .replace(/\(\)$/, '')
const topics = lessons.map((l) =>
  normalize(
    [l.title, l.group, l.intro, ...l.headers, ...l.docs, l.code, l.members ?? '', l.helpers ?? ''].join(' '),
  ),
)
function search() {
  const terms = normalize(filter.value).trim().split(/\s+/)
  links.forEach((a, i) => (a.hidden = !terms.every((t) => topics[i].includes(t))))
  catalog
    .querySelectorAll<HTMLElement>('nav div')
    .forEach((el) => (el.hidden = !el.querySelector('a:not([hidden])')))
  get('#catalog [role=status]').hidden = links.some((a) => !a.hidden)
}
button('#choose').onclick = () => {
  filter.value = ''
  search()
  catalog.showModal()
  filter.focus()
  get('.lesson-steps').scrollTop = 0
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
links.forEach(
  (a) =>
    (a.onclick = (e) => {
      if (e.metaKey || e.ctrlKey || e.shiftKey || e.altKey) return
      e.preventDefault()
      if (a.hash !== location.hash) history.pushState(null, '', a.hash)
      openLesson(true)
    }),
)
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
openLesson(false)
window.addEventListener('hashchange', () => openLesson(true))

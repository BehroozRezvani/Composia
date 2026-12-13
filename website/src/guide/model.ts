export type Field = {
  label: string
  initial: string
  min?: number
  max?: number
  unit?: string
  choices?: string[]
  type: 'number' | 'text' | 'color' | 'choice'
}

export const num = (label: string, initial: number, min: number, max: number, unit = 'DIP'): Field => ({
  label,
  initial: String(initial),
  min,
  max,
  unit,
  type: 'number',
})
export const color = (label: string, initial = '#164bff'): Field => ({ label, initial, type: 'color' })
export const choice = (label: string, ...choices: string[]): Field => ({
  label,
  initial: choices[0],
  choices,
  type: 'choice',
})
export const str = (label: string, initial: string): Field => ({ label, initial, type: 'text' })

export type Lesson = {
  id: string
  title: string
  group: string
  intro: string
  task: string
  result: string
  // Order matches the fields. Entries after the last target are unconstrained.
  solution: (number | string | null)[]
  fields: Field[]
  code: string
  context: string
  docs: string[]
  headers: string[] // composia headers without extensions
  controls?: boolean
  // Default: code runs in main, after Application app and before window.show(). Define window in the code.
  // Optional wrappers for shared-target Window samples:
  mode?: 'paint' | 'setup'
  members?: string
  setup?: string
  paint?: string
  beforePaint?: string
  helpers?: string // file scope
  action?: string // button to advance preview step; resets to zero on field change
  preview: (values: string[], step: number) => Scene
}
export type Shape =
  | ['rect', { x: number; y: number; width: number; height: number; fill: string }]
  | ['circle', { cx: number; cy: number; r: number; fill: string; opacity: number }]

// Use the same geometry for static SVG and live edits. Only serialize for the static page.
export function geometry(shapes: Shape[], readout: string): Scene {
  return {
    shapes,
    readout,
    get svg() {
      return shapes
        .map(([tag, attrs]) => {
          const attributes = Object.entries(attrs).map(([k, v]) => `${k}="${escapeHtml(String(v))}"`)
          return `<${tag} ${attributes.join(' ')}/>`
        })
        .join('')
    },
  }
}
export type Scene = {
  svg: string
  shapes?: Shape[]
  readout: string
  duration?: number
  dx?: number
  fade?: number
}
export const rect = (x: number, y: number, w: number, h: number, fill: string, r = 0) =>
  `<rect x="${x}" y="${y}" width="${w}" height="${h}" fill="${fill}" rx="${r}"/>`
export const circle = (x: number, y: number, r: number, fill: string, opacity = 1) =>
  `<circle cx="${x}" cy="${y}" r="${r}" fill="${fill}" opacity="${opacity}"/>`
export const escapeHtml = (s: string) =>
  s.replaceAll('&', '&amp;').replaceAll('<', '&lt;').replaceAll('>', '&gt;').replaceAll('"', '&quot;')
export const label = (x: number, y: number, text: string, size = 16, fill = '#192440', anchor = 'middle') =>
  `<text x="${x}" y="${y}" font-size="${size}" fill="${fill}" text-anchor="${anchor}" dominant-baseline="central">${escapeHtml(text)}</text>`

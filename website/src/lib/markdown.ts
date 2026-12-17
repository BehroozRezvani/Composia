import { sitePath } from './site-path'
import { Parser, Renderer } from 'marked'
import { createHighlighter } from 'shiki'
import { sections } from './sections'
import type { DocPage } from './docs'
import clock from '../../../examples/clock/clock.png'
import editor from '../../../examples/editor/editor.png'
import lens from '../../../examples/lens/lens.png'
import atlas from '../../../examples/atlas/atlas.png'

const examples = { clock, editor, lens, atlas }

const tokenColors = new Set([
  'color:#005cc5;--shiki-dark:#79b8ff',
  'color:#032f62;--shiki-dark:#9ecbff',
  'color:#24292e;--shiki-dark:#e1e4e8',
  'color:#586473;--shiki-dark:#a0acbe',
  'color:#6f42c1;--shiki-dark:#b392f0',
  'color:#ae4600;--shiki-dark:#ffab70',
  'color:#be2638;--shiki-dark:#f97583',
])

const highlighter = await createHighlighter({
  themes: ['github-light', 'github-dark'],
  langs: ['cpp', 'cmake', 'json', 'powershell'],
})

export function snippet(text: string, lang = 'cpp') {
  const code = highlighter.codeToHtml(text, {
    lang,
    themes: { light: 'github-light', dark: 'github-dark' },
    tabindex: 0,
    // Reuse the seven color pairs defined in global.css. Leave unfamiliar styles intact.
    transformers: [
      {
        span(node) {
          const style = String(node.properties.style).toLowerCase()
          if (tokenColors.has(style)) {
            node.properties.class = 'c' + style.slice(7, 13)
            delete node.properties.style
          }
        },
      },
    ],
    colorReplacements: {
      'github-light': { '#d73a49': '#be2638', '#6a737d': '#586473', '#e36209': '#ae4600' },
      'github-dark': { '#6a737d': '#a0acbe' },
    },
  })
  const label = lang === 'cpp' ? 'C++' : lang
  return `<div class="snippet"><div class="code-head"><span>${label}</span>
    <span role="status" aria-live="polite"></span>
    <button type="button" data-copy aria-label="Copy code" title="Copy code">
      <svg width="17" height="17" aria-hidden="true"><use href="${sitePath('/icons.svg#copy')}"/></svg>
    </button></div>${code}</div>`
}

export function article(page: DocPage) {
  const { tokens, headings } = sections(page)
  const renderer = new Renderer()
  let index = 0
  renderer.heading = ({ depth, tokens }) => {
    const { id } = headings[index++]
    return `<h${depth} id="${id}"><a href="#${id}">${renderer.parser.parseInline(tokens)}</a></h${depth}>`
  }
  renderer.code = ({ text, lang }) => snippet(text, lang)
  renderer.link = (token) => Renderer.prototype.link.call(renderer, { ...token, href: sitePath(token.href) })
  renderer.image = (token) => {
    const image = Object.entries(examples).find(([name]) =>
      token.href.endsWith(`/examples/${name}/${name}.png`),
    )?.[1]
    if (!image) return Renderer.prototype.image.call(renderer, token)
    return Renderer.prototype.image
      .call(renderer, { ...token, href: image.src })
      .replace('<img ', `<img width="${image.width}" height="${image.height}" loading="lazy" `)
  }
  renderer.table = (token) => {
    const label = headings[index - 1]?.id ?? 'doc-title'
    return `<div class="table-wrap" tabindex="0" role="region" aria-labelledby="${label}">${Renderer.prototype.table.call(renderer, token)}</div>`
  }
  return { html: Parser.parse(tokens, { renderer, gfm: true }), headings }
}

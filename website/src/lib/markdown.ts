import { sitePath } from './site-path'
import { Parser, Renderer } from 'marked'
import { createHighlighter } from 'shiki'
import { sections } from './sections'
import type { DocPage } from './docs'
import editor from '../../../examples/editor/editor.png'

const highlighter = await createHighlighter({
  themes: ['github-light', 'github-dark'],
  langs: ['cpp', 'cmake', 'json', 'powershell'],
})

export function snippet(text: string, lang = 'cpp') {
  const code = highlighter.codeToHtml(text, {
    lang,
    themes: { light: 'github-light', dark: 'github-dark' },
    tabindex: 0,
    colorReplacements: {
      'github-light': { '#d73a49': '#be2638', '#6a737d': '#586473', '#e36209': '#ae4600' },
      'github-dark': { '#6a737d': '#a0acbe' },
    },
  })
  const label = lang === 'cpp' ? 'C++' : lang
  return `<div class="snippet"><div class="code-head"><span>${label}</span>
    <span role="status" aria-live="polite"></span>
    <button type="button" data-copy aria-label="Copy code" title="Copy code">
      <svg width="17" height="17" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" aria-hidden="true">
        <rect x="8" y="8" width="13" height="13" rx="2"/><path d="M16 5V4a1 1 0 0 0-1-1H4a1 1 0 0 0-1 1v11a1 1 0 0 0 1 1h1"/>
      </svg>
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
    if (!token.href.endsWith('/examples/editor/editor.png')) return Renderer.prototype.image.call(renderer, token)
    return Renderer.prototype.image
      .call(renderer, { ...token, href: editor.src })
      .replace('<img ', `<img width="${editor.width}" height="${editor.height}" loading="lazy" `)
  }
  renderer.table = (token) => {
    const label = headings[index - 1]?.id ?? 'doc-title'
    return `<div class="table-wrap" tabindex="0" role="region" aria-labelledby="${label}">${Renderer.prototype.table.call(renderer, token)}</div>`
  }
  return { html: Parser.parse(tokens, { renderer, gfm: true }), headings }
}

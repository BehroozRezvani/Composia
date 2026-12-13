import GithubSlugger from 'github-slugger'
import { marked, type Tokens } from 'marked'
import type { DocPage } from './docs'

export function sections(page: DocPage) {
  const slugger = new GithubSlugger()
  const tokens = marked.lexer(page.markdown)
  const headings = tokens
    .filter((token): token is Tokens.Heading => token.type === 'heading')
    .map((token) => ({ title: token.text, id: slugger.slug(token.text), depth: token.depth }))
  return { tokens, headings }
}

export function searchEntries(page: DocPage) {
  const { tokens, headings } = sections(page)
  const results = [
    {
      title: page.title,
      namespace: page.namespace,
      heading: '',
      url: '/docs/' + page.slug + '/',
      text: page.description,
    },
  ]
  for (const token of tokens) {
    if (token.type === 'heading') {
      const { title, id } = headings.shift()!
      results.push({
        title: page.title,
        namespace: page.namespace,
        heading: title,
        url: results[0].url + '#' + id,
        text: '',
      })
    } else if (token.type !== 'space') {
      const raw =
        token.type === 'table'
          ? [token.header, ...token.rows]
              .flat()
              .map((cell: Tokens.TableCell) => cell.text)
              .join(' ')
          : token.raw
      const content =
        token.type === 'code' ? token.text : raw.replace(/\[([^\]]+)\]\([^)]+\)/g, '$1').replace(/[`|*]/g, '')
      const section = results.at(-1)!
      section.text = [section.text, content.replace(/\s+/g, ' ').trim()].filter(Boolean).join(' ')
    }
  }
  return results
}
export type SearchEntry = ReturnType<typeof searchEntries>[number]

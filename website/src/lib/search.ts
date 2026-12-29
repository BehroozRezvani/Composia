import type { SearchEntry } from './sections'

const recommended = ['Installation', 'Your first window', 'Architecture', 'API reference', 'Examples']
// Keep offsets aligned with the original text when slicing a result hint.
const normalize = (s: string) => s.toLowerCase().replace(/[:_-]/g, ' ')
export function createSearch(data: SearchEntry[]) {
  const entries = data.map((entry) => ({
    entry,
    title: normalize(entry.title),
    heading: normalize(entry.heading),
    raw: entry.text.toLowerCase(),
    text: normalize(entry.text),
  }))
  return (value: string) => {
    const query = value.trim().toLowerCase().replace(/^::/, '').replace(/\(\)$/, '')
    const symbol = query.replace(/^composia::/, '')
    const scope = symbol.match(/^(controls|layout|animations)::(?=\w)/)?.[1]
    const name = scope ? symbol.slice(scope.length + 2) : symbol
    const parts = name.split('::')
    const member = parts.at(-1)!
    const term = normalize(name).trim().replace(/\s+/g, ' ')
    const words = term.split(' ').filter(Boolean)
    // Prefer a declared API over incidental matches such as "activation" + "painter" for on_paint.
    const signature = /^[a-z_]\w*$/.test(member) ? new RegExp('\\b' + member + '\\s*\\(') : null
    // A use of Frame::extended in a comment can otherwise outrank the enum declaration.
    const owner = parts.at(-2)
    const declaration =
      owner && /^[a-z_]\w*$/.test(owner) ? new RegExp('\\b(?:struct|class) ' + owner + '\\b') : null
    const matches = entries
      .map((item) => {
        const { entry, title, heading, text, raw } = item
        if (!term) return { item, score: !entry.heading ? 1 + recommended.indexOf(entry.title) : 0 }
        let score = 0
        if (scope && entry.namespace === 'composia::' + scope) score += 150
        if (parts.length > 1 && title === parts[0] + '.hpp') score += 50
        for (const word of words) {
          if (heading.includes(word)) score += 15
          else if (title.includes(word)) score += entry.heading ? 3 : 12
          else if (text.includes(word)) score += 2
          else return { item, score: 0 }
        }
        // A constructor can also be the heading of a different type's section.
        // Count only the best match so Button.hpp wins over controls::Button.
        if (!entry.heading && title.replace('.hpp', '') === term) score += 120
        else if (heading === term) score += 100
        else if (entry.namespace && signature?.test(raw)) score += 65
        if (entry.namespace && declaration?.test(raw)) score += 45
        if (raw.includes(name)) score += 35
        else if (text.includes(term)) score += 3
        return { item, score }
      })
      .filter(({ score }) => score > 0)
      .sort((a, b) => (term ? b.score - a.score : a.score - b.score))
    const status = !term
      ? 'Suggested pages'
      : !matches.length
        ? 'No results. Try a header, function or topic.'
        : matches.length > 16
          ? 'Top 16 of ' + matches.length + ' results'
          : matches.length === 1
            ? '1 result'
            : matches.length + ' results'
    const results = matches.slice(0, 16).map(({ item: { entry, raw, text } }) => {
      const exact = raw.indexOf(member)
      const offset = exact >= 0 ? exact : text.indexOf(words[0])
      const start = term ? Math.max(0, offset - 38) : 0
      return { entry, hint: (start ? '…' : '') + entry.text.slice(start, start + 160) }
    })
    return { status, results }
  }
}

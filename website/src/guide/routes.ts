export const guidePath = (id: string) => (id === 'paint' ? '/guide/' : '/guide/' + id + '/')

export const normalize = (s: string) =>
  s
    .toLowerCase()
    .replace(/^composia::/, '')
    .replace(/::|[-_]/g, ' ')
    .replace(/\(\)$/, '')

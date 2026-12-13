const paths = {
  arrow: 'M4 12h16m-6-6 6 6-6 6',
  back: 'M20 12H4m6-6-6 6 6 6',
  upRight: 'M5 19 19 5M6 5h13v13',
  chevron: 'm6 9 6 6 6-6',
  search: 'M21 21l-5-5m2-6a8 8 0 1 1-16 0 8 8 0 1 1 16 0',
  sun: 'M12 2v2m0 16v2M2 12h2m16 0h2M5 5l1.5 1.5m11 11L19 19M5 19l1.5-1.5m11-11L19 5M17 12a5 5 0 1 1-10 0 5 5 0 1 1 10 0',
  moon: 'M20.8 14.1A9.2 9.2 0 0 1 9.9 3.2a9.2 9.2 0 1 0 10.9 10.9Z',
  play: 'M6 4.6q0-1.6 1.5-.8l12 7.4q1.2.8 0 1.6l-12 7.4Q6 21 6 19.4Z',
  copy: 'M8 10q0-2 2-2h9q2 0 2 2v9q0 2-2 2h-9q-2 0-2-2ZM15 5V4q0-1-1-1H4Q3 3 3 4v10q0 1 1 1h1',
  menu: 'M3 6h18M3 12h18M3 18h18',
  close: 'm5 5 14 14M5 19 19 5',
  book: 'M12 6C10 4 6 4 2 4v15q6-1 10 1 4-2 10-1V4q-6 0-10 2v14',
  layers: 'm2 7 10-5 10 5-10 5ZM2 12l10 5 10-5M2 17l10 5 10-5',
  pane: 'M3 4h18v16H3ZM9 4v16',
  code: 'm6 7-5 5 5 5m12-10 5 5-5 5M14 4l-4 16',
  github:
    'M12 .7a11.6 11.6 0 0 0-3.67 22.61c.58.11.79-.25.79-.56v-2.16c-3.23.7-3.91-1.37-3.91-1.37-.53-1.34-1.29-1.7-1.29-1.7-1.05-.72.08-.7.08-.7 1.17.08 1.78 1.19 1.78 1.19 1.04 1.78 2.72 1.27 3.38.97.1-.75.41-1.26.74-1.55-2.57-.29-5.28-1.29-5.28-5.73 0-1.27.45-2.3 1.19-3.12-.12-.3-.51-1.48.12-3.08 0 0 .98-.31 3.19 1.19a11 11 0 0 1 5.8 0c2.22-1.5 3.19-1.19 3.19-1.19.64 1.6.24 2.78.12 3.08.75.82 1.19 1.85 1.19 3.12 0 4.45-2.71 5.44-5.29 5.73.42.36.79 1.06.79 2.14v3.18c0 .31.21.67.8.56A11.6 11.6 0 0 0 12 .7Z',
}

export type IconName = keyof typeof paths

export function GET() {
  const symbols = Object.entries(paths).map(([name, d]) => {
    const paint =
      name === 'github'
        ? 'fill="currentColor"'
        : 'fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"'
    return `<symbol id="${name}" viewBox="0 0 24 24"><path ${paint} d="${d}"/></symbol>`
  })
  return new Response(`<svg xmlns="http://www.w3.org/2000/svg">${symbols.join('')}</svg>`, {
    headers: { 'Content-Type': 'image/svg+xml' },
  })
}

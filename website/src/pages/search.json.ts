import { guidePath } from '../guide/routes'
import { sitePath } from '../lib/site-path'
import { lessons } from '../guide/lessons'
import { pages } from '../lib/docs'
import { searchEntries } from '../lib/sections'

export function GET() {
  const entries = [
    ...pages.flatMap(searchEntries),
    {
      title: 'API cheat sheet',
      heading: '',
      text: 'Quick reference for C++ signatures, public headers and CMake targets.',
      url: '/cheatsheet/',
    },
    ...lessons.map((l) => ({
      title: 'Interactive guide',
      heading: l.title,
      url: guidePath(l.id),
      text: l.intro + ' ' + l.headers.join(' '),
    })),
  ]
  return Response.json(entries.map((entry) => ({ ...entry, url: sitePath(entry.url) })))
}

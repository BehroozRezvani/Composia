import { lessons } from '../guide/lessons'
import { normalize } from '../guide/routes'

// Keep source-level catalog filtering independent of the executable preview modules.
export function GET() {
  return Response.json(
    lessons.map((l) => {
      const text = [l.title, l.group, l.intro, ...l.headers, ...l.docs, l.code, l.members, l.helpers].join(
        ' ',
      )
      return [...new Set(normalize(text).split(/\s+/))].join(' ')
    }),
  )
}

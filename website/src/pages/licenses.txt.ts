import { readFileSync } from 'node:fs'

export function GET() {
  return new Response(readFileSync('../LICENSE', 'utf8'), {
    headers: { 'Content-Type': 'text/plain; charset=utf-8' },
  })
}

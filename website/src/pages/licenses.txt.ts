import { readFileSync } from 'node:fs'

export function GET() {
  const notices = [
    '../LICENSE',
    'node_modules/@fontsource-variable/inter/LICENSE',
    'node_modules/@fontsource-variable/jetbrains-mono/LICENSE',
  ].map((path) => readFileSync(path, 'utf8'))
  return new Response(notices.join('\n\n'), { headers: { 'Content-Type': 'text/plain; charset=utf-8' } })
}

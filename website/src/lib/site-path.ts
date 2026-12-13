// Astro prefixes bundled assets. Apply the same base to site routes and public files.
const base = import.meta.env.BASE_URL.replace(/\/$/, '')

export function sitePath(path: string) {
  return path.startsWith('/') && !path.startsWith('//') ? base + path : path
}

// Test the exact mount point selected for the static build, including project Pages.
const base = process.env.SITE_URL ? new URL(process.env.SITE_URL).pathname.replace(/\/$/, '') : ''
export const sitePath = (path: string) => base + path

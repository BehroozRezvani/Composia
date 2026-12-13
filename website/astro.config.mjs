import { defineConfig } from 'astro/config'
import sitemap from '@astrojs/sitemap'

const url = process.env.SITE_URL ? new URL(process.env.SITE_URL) : undefined
const base = url?.pathname.replace(/\/$/, '') || ''
export default defineConfig({
  site: url?.origin,
  base: base || '/',
  trailingSlash: 'ignore',
  redirects: { '/docs': base + '/docs/introduction/' },
  devToolbar: { enabled: false },
  integrations: url ? [sitemap()] : [],
})

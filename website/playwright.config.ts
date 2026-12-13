import { sitePath } from './tests/site-path'
import { defineConfig } from '@playwright/test'

export default defineConfig({
  testDir: './tests',
  use: { baseURL: 'http://127.0.0.1:4391', contextOptions: { reducedMotion: 'reduce' } },
  webServer: {
    command: 'npm run preview -- --ignore-lock --host 127.0.0.1 --port 4391',
    url: 'http://127.0.0.1:4391' + sitePath('/'),
  },
})

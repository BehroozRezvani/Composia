import { readFileSync } from 'node:fs'
import { posix } from 'node:path'
import { reference } from './docs/api.ts'

export interface DocPage {
  slug: string
  title: string
  group: string
  description: string
  markdown: string
  source?: string
  namespace?: string
}

const repo = 'https://github.com/BehroozRezvani/Composia/blob/main'
const read = (path: string) =>
  readFileSync('../' + path, 'utf8')
    .replaceAll('\r\n', '\n')
    .trim()
const readme = read('README.md')
const dev = JSON.parse(read('vcpkg.json'))['version-semver']
const release = JSON.parse(read('ports/composia/vcpkg.json')).version

// Keep code samples and option defaults synchronized with the project at build time.
function snippet(needle: string) {
  const match = readme.match(/^```\w+\n[\s\S]*?^```/gm)?.find((block) => block.includes(needle))
  if (!match) throw new Error(`README snippet missing: ${needle}`)
  return match
}

function projectLinks(markdown: string, path: string) {
  // Only rewrite relative file links. C++ lambdas in fenced code also use ](.
  return markdown.replace(
    /^```[^\n]*\n[\s\S]*?^```|\]\(([\w./-]+\.\w+(?:#[\w-]+)?)\)/gm,
    (match, href?: string) => {
      if (!href || href.startsWith('/')) return match
      const file = posix.join(posix.dirname(path), href)
      const routes: Record<string, string> = {
        'docs/architecture.md': '/docs/architecture/',
        'docs/resizing.md': '/docs/resizing/',
        'docs/releases.md': '/docs/releases/',
        'benchmarks/README.md': '/docs/benchmarks/',
        'examples/clock/README.md': '/docs/examples/#composia-clock',
        'examples/editor/README.md': '/docs/examples/#composia-editor',
        'examples/lens/README.md': '/docs/examples/#composia-lens',
        'examples/atlas/README.md': '/docs/examples/#composia-atlas',
        'README.md#using-composia': '/docs/installation/',
      }
      const [name, hash] = file.split('#')
      const url = routes[file] ?? (routes[name] ? routes[name] + (hash ? '#' + hash : '') : repo + '/' + file)
      return '](' + url + ')'
    },
  )
}

function article(path: string) {
  return projectLinks(read(path).replace(/^# .+\n+/, ''), path)
}

// Only the example READMEs sit under a section heading on another page.
function example(name: string) {
  return article(`examples/${name}/README.md`).replace(/^## /gm, '### ')
}

const options = [...read('CMakeLists.txt').matchAll(/^option\((COMPOSIA_\w+) "([^"]+)" (.+)\)$/gm)]
const replacements: Record<string, string> = {
  dev,
  release,
  repo,
  requirements: readme.split('## Requirements')[1].split('## Examples')[0].trim(),
  build: snippet('git clone'),
  cmake: snippet('CMAKE_MSVC_RUNTIME_LIBRARY'),
  port: '```json\n' + read('tests/port/vcpkg.json') + '\n```',
  overlay: snippet('VCPKG_OVERLAY_PORTS'),
  fetch: snippet('FetchContent_Declare'),
  hello: snippet('class HelloWindow'),
  options: [
    '| Option | Default | Purpose |',
    '| --- | --- | --- |',
    ...options.map(
      ([, option, description, value]) =>
        `| \`${option}\` | ${value === '${PROJECT_IS_TOP_LEVEL}' ? 'On at top level only' : value} | ${description} |`,
    ),
  ].join('\n'),
  clock: example('clock'),
  editor: example('editor'),
  lens: example('lens'),
  atlas: example('atlas'),
}
const start = read('website/src/lib/docs/start.md').split(/^# /m).slice(1)
const firstPages = start.map((body, i) => {
  const [title, description, ...content] = body.trim().split(/\n\n+/)
  return {
    title,
    description,
    group: 'Getting started',
    slug: ['introduction', 'installation', 'quickstart', 'configuration', 'examples'][i],
    source: ['README.md', 'README.md', 'README.md', 'CMakeLists.txt', 'examples/CMakeLists.txt'][i],
    markdown: content.join('\n\n').replace(/\{\{(\w+)\}\}/g, (_, key) => {
      if (!(key in replacements)) throw new Error(`Unknown docs placeholder: ${key}`)
      return replacements[key]
    }),
  }
})

const guideSource = 'docs/guide.md'
const guide = projectLinks(read(guideSource), guideSource)
  .replace('](#graphics-device-loss)),', '](/docs/recovery/)),')
  .replace('A list becomes a tree when', '## Lists and trees\n\nA list becomes a tree when')
  .replace(/^### /gm, '## ')

// Place subheadings at paragraph breaks in the upstream guide, outside sample code.
const sections: Record<string, string> = {
  'The message loop commits': 'When to commit',
  'To shut down,': 'Shutdown order',
  'Embed a manifest': 'DPI awareness',
  '`Window` owns an HWND': 'Create a window',
  'The window tracks': 'Pointer, focus and enabled state',
  'Keyboard accelerators go': 'Keyboard accelerators',
  'After the native window': 'After destruction',
  '`invalidate()` schedules': 'Partial repaints',
  '`ScopedSurfaceDraw` is': 'Drawing scope',
  '`TextLayout` keeps': 'Measure and draw text',
  '`AnimationHelpers.hpp` has': 'Animations and timers',
  '`PopupWindow` is': 'Popup windows',
  'For a window with a native': 'Native menu bars',
  '`ElementTree` retains': 'Layout containers',
  'A right click,': 'Context menus and tooltips',
  'Stack and flex containers': 'Alignment, scrolling and padding',
  '`set_offset` translates': 'Hit testing and input',
  '`set_focusable(true)` adds': 'Keyboard navigation',
  'For a custom host,': 'Hosting your own tree',
  'The controls live in': 'Renderers and style tokens',
  '| Control | Interaction |': 'Control behavior',
  'Wrap the window content': 'Dropdowns and popups',
  '`Command` combines': 'Commands and subscriptions',
  '`List::animate_rows` reveals': 'Row transitions',
  'A list is a List of': 'Automation and menu items',
  '`on_scroll` on': 'Visible rows',
  'Lists default to': 'Selection and keyboard position',
  '`on_drag_started` receives': 'Dragging and row content',
  'For a batch of changed': 'Variable heights',
  'For large lists,': 'Virtualization',
  'The default painter uses': 'Custom painting',
  'An `ElementWindow` exposes': 'Automation ranges',
  'For interfaces built from': 'Native controls',
  'When the user changes': 'Respond to settings changes',
  'The title bar and frame': 'Title bar color',
  'How it looks is up': 'Customize the painter',
  'Neither surface runs': 'Frame timing and recovery',
  'Sizes, viewports, and tiles': 'Document coordinates',
  'Dimensions are at most': 'Cache limits',
  'To show captured content': 'Frame lifetime and device changes',
  '`GraphicsDevice::recreate` replaces': 'Resource lifetime',
}

function chapter(
  slug: string,
  title: string,
  group: string,
  description: string,
  from: string,
  to: string,
  headers: string[],
): DocPage {
  const begin = guide.indexOf('## ' + from + '\n')
  const end = to ? guide.indexOf('## ' + to + '\n', begin + 1) : guide.length
  if (begin < 0 || end < 0) throw new Error(`Missing guide section for ${slug}`)
  let markdown = guide.slice(begin, end).trim()
  if (slug === 'elements') markdown = markdown.replace('```cpp', '## A row of swatches\n\n```cpp')
  for (const [prefix, heading] of Object.entries(sections)) {
    markdown = markdown.replace('\n' + prefix, '\n\n## ' + heading + '\n\n' + prefix)
  }
  if (markdown.startsWith('## ' + title + '\n')) markdown = markdown.slice(markdown.indexOf('\n')).trim()
  markdown +=
    '\n\n## Related API\n\n' +
    headers
      .map((header) => {
        const page = referencePages.find((p) => p.title === header + '.hpp')
        if (!page) throw new Error(`Missing API page: ${header}`)
        return `[${page.title}](/docs/${page.slug}/)`
      })
      .join(' · ')
  return { slug, title, group, description, markdown, source: guideSource }
}

function project(slug: string, title: string, group: string, description: string, source: string): DocPage {
  return { slug, title, group, description, source, markdown: article(source) }
}

const referencePages = reference(read, dev)
const core = 'Core concepts'
const ui = 'User interface'
const graphics = 'Graphics'
const app = 'The application and its thread'
const elements = 'Content inside one window'
const controls = 'Lookless controls'
const lists = 'Lists and trees'
const text = 'Text input and native controls'
const appearance = 'System appearance'
const gpu = 'GPU content'
const virtual = 'Virtual surfaces'
const capture = 'Screen capture'
const loss = 'Graphics device loss'

export const pages: DocPage[] = [
  ...firstPages,
  project(
    'architecture',
    'Architecture',
    core,
    'Follow a message from input to pixels, choose a dependency and understand who owns each object.',
    'docs/architecture.md',
  ),
  chapter(
    'application-lifecycle',
    'Application lifecycle',
    core,
    'Set up the UI thread, run the message loop and shut down in the right order.',
    app,
    'Windows',
    ['Application', 'Lifetime', 'Signal'],
  ),
  chapter(
    'windows',
    'Windows and input',
    core,
    'Handle HWND lifetime, focus, pointer capture and keyboard shortcuts.',
    'Windows',
    'Drawing',
    ['Window', 'Input', 'PopupWindow'],
  ),
  chapter(
    'drawing',
    'Drawing',
    core,
    'Paint Direct2D content into a Composition surface, measure text and animate visuals.',
    'Drawing',
    elements,
    ['CompositionWindowTarget', 'ScopedSurfaceDraw', 'TextLayout', 'AnimationHelpers', 'Timer'],
  ),
  {
    slug: 'best-practices',
    title: 'Best practices',
    group: core,
    source: guideSource,
    description:
      'Keep the UI responsive, manage callback lifetimes and decide how much work belongs in a repaint.',
    markdown: read('website/src/lib/docs/practices.md'),
  },
  chapter(
    'elements',
    'Retained elements',
    ui,
    'Compose a tree of custom elements with shared layout, painting, hit testing and focus.',
    elements,
    controls,
    ['Element', 'ElementWindow', 'Layout', 'HostedVisual', 'HostedWindow'],
  ),
  project(
    'resizing',
    'Resizable panes',
    ui,
    'Coordinate the placement, clipping and painting of child windows during a resize.',
    'docs/resizing.md',
  ),
  chapter(
    'appearance',
    appearance,
    ui,
    'Follow Windows theme colors, high contrast, text size and animation preferences.',
    appearance,
    'Button',
    ['Appearance', 'Application'],
  ),
  chapter(
    'buttons',
    'Window buttons',
    ui,
    'Use an accessible child window with a built-in painter or draw every state yourself.',
    'Button',
    gpu,
    ['Button', 'Accessible'],
  ),
  chapter(
    'controls',
    controls,
    ui,
    'Pair reusable control behavior with custom painters, shared style tokens and commands.',
    controls,
    lists,
    ['Controls', 'Command', 'Control', 'Picker', 'List'],
  ),
  chapter(
    'lists',
    lists,
    ui,
    'Represent large collections with indexed data, virtualized rows, selection and accessible tree navigation.',
    lists,
    'Accessibility',
    ['List', 'Control', 'Picker'],
  ),
  chapter(
    'text-input',
    'Text input',
    ui,
    'Edit Unicode text inside a retained surface or host standard Win32 controls as child windows.',
    text,
    appearance,
    ['TextBox', 'NativeControl', 'HostedWindow', 'HostedVisual'],
  ),
  chapter(
    'accessibility',
    'Accessibility',
    ui,
    'Expose retained elements and HWND controls to assistive technology through Windows UI Automation.',
    'Accessibility',
    text,
    ['Accessible', 'ElementAccessibility', 'TextBox'],
  ),
  chapter(
    'gpu',
    gpu,
    graphics,
    'Bring Direct3D 11 frames into a visual tree with a swap chain or a supported composition texture.',
    gpu,
    virtual,
    ['SwapChainSurface', 'TextureSurface', 'GraphicsDevice'],
  ),
  chapter(
    'virtual-surfaces',
    virtual,
    graphics,
    'Draw visible tiles of a large document and limit how much content the surface retains.',
    virtual,
    capture,
    ['VirtualSurface', 'ScopedSurfaceDraw'],
  ),
  chapter(
    'capture',
    capture,
    graphics,
    'Read BGRA frames from a window, monitor or visual with Windows Graphics Capture.',
    capture,
    loss,
    ['ScreenCapture', 'GraphicsDevice'],
  ),
  chapter(
    'recovery',
    'Recovery and errors',
    graphics,
    'Rebuild resources after device loss, handle callback failures and route diagnostics.',
    loss,
    '',
    ['GraphicsDevice', 'Application', 'Log'],
  ),
  ...referencePages,
  project(
    'testing',
    'Testing',
    'Project',
    'Run the core and desktop suites and inspect coverage, accessibility checks and platform limitations.',
    'docs/testing.md',
  ),
  project(
    'benchmarks',
    'Benchmarks',
    'Project',
    'Compare Composia, Direct2D and Win32 GDI on Windows 11. Measure desktop latency, offscreen drawing throughput and private memory.',
    'benchmarks/README.md',
  ),
  project(
    'releases',
    'Releases',
    'Project',
    'Choose a compatible release, install SDK assets and migrate from 0.3 to 0.4.',
    'docs/releases.md',
  ),
  project(
    'changelog',
    'Changelog',
    'Project',
    'Track additions, fixes and source compatibility changes across versions.',
    'CHANGELOG.md',
  ),
]

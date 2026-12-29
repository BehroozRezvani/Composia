import type { Tokens } from 'marked'
import { pages } from './docs.ts'
import { examples } from './docs/api.ts'
import { sections } from './sections.ts'
import { lessons } from '../guide/lessons.ts'

// Pick a few common operations for each collapsed entry. Resolve their actual
// signatures from the reference and fail the build if one disappears.
const groups: Record<string, Record<string, string>> = {
  'Windows & lifecycle': {
    Application: 'run update post retire close',
    Window: 'show set_bounds set_minimum_size invalidate on_key_preview on_key_unhandled set_synchronized_resize',
    Appearance: 'current',
    Timer: 'start stop running',
    Signal: 'connect emit disconnect',
    Lifetime: 'watch guard end',
    Log: 'set_log_handler',
  },
  'Drawing & motion': {
    CompositionWindowTarget: 'render root logical_size',
    ScopedSurfaceDraw: 'clear_opaque context solid_brush',
    AnimationHelpers: 'sprite implicit_offset center_in_parent',
    TextLayout: 'resize metrics layout',
    Composition: '',
  },
  'Elements & input': {
    Layout: 'stack contains',
    Element: 'add set_layout set_preferred_size set_flex_grow set_collapsed',
    Text: 'Text set_text set_style',
    Image: 'Image set_stretch',
    Panel: 'Panel set_painter',
    ElementWindow: 'set_title_bar focus_element screen_bounds request_frame snapshot',
    Input: '',
    HostedWindow: 'HostedWindow',
    HostedVisual: 'HostedVisual',
    PopupWindow: 'show_at show_below close',
  },
  'Text & accessibility': {
    TextBox: 'select replace_selection set_rtf on_text_changed',
    Button: 'set_label on_click invoke',
    NativeControl: 'set_bounds set_font send',
    Accessible: 'set_name set_value raise_invoked',
    ElementAccessibility: 'automation_peer',
  },
  Controls: {
    Controls: '',
    Command: 'set on_change execute',
    Control: 'set_renderer set_tokens set_name select on_commit on_resize set_content',
    Progress: 'Progress set_value',
    List: 'set_items replace_items set_row_renderer selected on_activate',
    Picker: 'open close set_selected on_selection show_below on_accept',
  },
  'Graphics & capture': {
    GraphicsDevice: 'generation recreate on_recreated',
    SwapChainSurface: 'resize present',
    TextureSurface: 'TextureSurface',
    VirtualSurface: 'update invalidate resize',
    ScreenCapture: 'supported start next_frame close',
  },
  'Platform & build': { Native: '', Platform: '', Version: '' },
}
export const sheet = Object.entries(groups).map(([name, headers]) => ({
  name,
  entries: Object.entries(headers).map(([header, methods]) => {
    const page = pages.find((p) => p.title === header + '.hpp')!
    const { headings, tokens } = sections(page)
    const blocks = tokens
      .filter((t): t is Tokens.Code => t.type === 'code')
      .slice(1, header in examples ? -1 : undefined)
      .map((block, i) => ({
        ...headings[i],
        text: block.text
          .replace(/\/\/.*$/gm, '')
          .replace(/\[\[nodiscard\]\] /g, '')
          .replace(/[ \t]+$/gm, '')
          .replace(/\n\s*\n/g, '\n')
          .trim(),
      }))
    const lines = blocks
      .map((b) => b.text)
      .join('\n')
      .split('\n')
    // Some headers declare multiple owners. Qualify methods that would otherwise be ambiguous.
    const owners: Record<string, Record<string, string>> = {
      Signal: { connect: 'Signal<Args...>', emit: 'Signal<Args...>', disconnect: 'Connection' },
      Command: { set: 'Observable<T>', on_change: 'Observable<T>', execute: 'Command' },
      Layout: { contains: 'Rect' },
      Control: {
        set_renderer: 'Control',
        set_tokens: 'Control',
        set_name: 'Control',
        select: 'RadioGroup',
        on_commit: 'Slider',
        on_resize: 'Splitter',
        set_content: 'ScrollView',
      },
      Picker: {
        open: 'Picker',
        close: 'Picker',
        set_selected: 'Picker',
        on_selection: 'Picker',
        show_below: 'ContextMenu',
        on_accept: 'AutoSuggest',
      },
    }
    const summary = methods
      ? methods
          .split(' ')
          .map((method) => {
            const i = lines.findIndex((line) => new RegExp('(^|\\s)' + method + '\\(').test(line))
            if (i < 0) throw new Error('Missing cheat sheet signature for ' + header + '::' + method)
            const signature = lines.slice(i).join('\n').split(';')[0].replace(/\s+/g, ' ').trim() + ';'
            const owner = owners[header]?.[method]
            return owner ? signature.replace(method + '(', owner + '::' + method + '(') : signature
          })
          .join('\n')
      : header === 'Input'
        ? blocks.map((b) => b.title).join(' · ')
        : blocks[0].text
    const matches = lessons.filter((l) => l.docs.includes(page.slug))
    const lesson = matches.find((l) => l.docs[0] === page.slug) ?? matches[0]
    return { page, header, summary, blocks, lesson }
  }),
}))

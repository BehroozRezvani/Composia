import type { DocPage } from '../docs.ts'

type Header = [name: string, description: string, guide: string, note: string]

// The catalog supplies the reading order and usage advice. Signatures and field
// defaults come from the same public headers that the installed package uses.
const ui: Header[] = [
  [
    'Application',
    'Own the UI thread’s message loop, compositor, dispatcher and graphics device.',
    'application-lifecycle',
    'Create one instance before constructing any windows. Queue worker results with `post` and use `update` when layout and painting must finish before the next commit.',
  ],
  [
    'Window',
    'Wrap a top-level or child HWND with DPI conversion, keyboard focus and pointer capture.',
    'windows',
    'Override the protected hooks inside a derived window, or keep a `Connection` to receive state changes from another object. Use `ModalScope` to disable an owner while its dialog is open.',
  ],
  [
    'CompositionWindowTarget',
    'Attach a DPI-scaled visual tree and canvas to an HWND.',
    'resizing',
    'Choose shared hosting for coordinated panes and construct the parent target first. In `on_paint`, call `render` with the window that owns this target.',
  ],
  [
    'ScopedSurfaceDraw',
    'Balance a Direct2D draw on a Composition surface and reuse brushes within that scope.',
    'drawing',
    'A target painter receives an open scope. Leave its lifetime to the caller. If you open a scope yourself, call `finish()` to observe errors before leaving it.',
  ],
  [
    'AnimationHelpers',
    'Create container and sprite visuals and animate their positions in the system compositor.',
    'drawing',
    'Use a container to group visuals and a sprite for a solid fill. Choose implicit motion for changing destinations or an expression for continuous centering.',
  ],
  [
    'TextLayout',
    'Shape, wrap, measure and draw reusable DirectWrite text.',
    'drawing',
    'Call `resize` before reading metrics. Keep this layout across paints and device replacements, and get the brush from the current drawing scope.',
  ],
  [
    'Appearance',
    'Read the Windows color scheme, high contrast palette, accent, text scale and animation preference.',
    'appearance',
    'Read `app.appearance()` during painting. When `highContrast` is set, use the paired foreground and background colors from `Colors`.',
  ],
  [
    'TextBox',
    'Edit plain Unicode text in a retained tree with Rich Edit selection, IME and undo history.',
    'text-input',
    'Selection offsets count UTF-16 code units. Use `replace_selection` to record an edit in history and `set_text` to replace the entire document and reset history.',
  ],
  [
    'Button',
    'Create an accessible push button in a child window with a default or custom painter.',
    'buttons',
    'Keep the `Connection` returned by `on_click`. To draw a button inside a retained tree, use [controls::Button](/docs/control/) with a renderer.',
  ],
  [
    'NativeControl',
    'Host Win32 controls with DPI-aware fonts, colors, bounds and parent notifications.',
    'text-input',
    'Reapply bounds from the parent’s resize hook. Use `Painting::buffered_edit` only for an EDIT beside moving panes.',
  ],
  [
    'Accessible',
    'Expose the name, role, focus and actions of a window through UI Automation.',
    'accessibility',
    'Attach at most one provider to a window. Send only public text in announcements. UI Automation can accept a request without guaranteeing speech.',
  ],
  [
    'Element',
    'Define a retained Element, choose an ElementLayout and route events through an ElementTree.',
    'elements',
    'Parents own their children. Remove a child from its old parent before moving it. For a custom element, measure in DIPs and paint relative to the local origin.',
  ],
  [
    'Layout',
    'Represent geometry in device-independent pixels and place a stack of rectangles.',
    'elements',
    'One DIP is 1/96 inch. For a standalone stack, supply the outer bounds and requested lengths along its axis. For an element tree, use [ElementLayout](/docs/element/).',
  ],
  [
    'Input',
    'Read pointer, key and context-menu events and choose a system cursor.',
    'windows',
    'Pointer coordinates change as an event bubbles. Each recipient sees a position relative to its own origin. Assign wheel fields by name to keep positional initializers portable.',
  ],
  [
    'ElementWindow',
    'Host a retained element tree in one window or child pane and repaint its dirty regions.',
    'elements',
    'Use `focus_element` to give the window and the retained element keyboard focus together. A snapshot captures the tree’s drawing at one point in time. Hosted visuals and HWNDs are separate.',
  ],
  [
    'ElementAccessibility',
    'Describe retained UI Automation fragments, relationships and interaction patterns.',
    'accessibility',
    'Give meaningful controls a name and role with `Element::set_accessibility`. Leave layout wrappers undescribed so the automation tree skips them.',
  ],
  [
    'HostedWindow',
    'Place a child HWND within retained layout and tab order.',
    'text-input',
    'Create the window as a child of the hosting ElementWindow. The tree places and clips it. Call `leave` when a nested host needs to hand Tab navigation back.',
  ],
  [
    'HostedVisual',
    'Keep a Composition visual aligned with a retained element through layout and scrolling.',
    'text-input',
    'Pass an unparented visual. It sits above the painted tree and passes pointer input through to the elements beneath it.',
  ],
  [
    'PopupWindow',
    'Show a reusable owned popup at a screen point or beside an anchor rectangle.',
    'elements',
    'Choose whether to activate the popup or leave focus on its owner. Anchor coordinates use screen pixels and the requested size uses DIPs. A close handler can run during message dispatch.',
  ],
  [
    'GraphicsDevice',
    'Access the Direct3D 11, Direct2D, DirectWrite and Composition devices used by the application.',
    'recovery',
    'Use `app.graphics()` and remember its generation when caching resources. A generation change invalidates references to old Direct3D and Direct2D devices.',
  ],
  [
    'SwapChainSurface',
    'Present individual Direct3D 11 frames through a DXGI swap chain in the visual tree.',
    'gpu',
    'Size the swap chain in physical pixels and the sprite in DIPs. Release references to the back buffer and its views before returning from the renderer.',
  ],
  [
    'TextureSurface',
    'Wrap an existing Direct3D 11 texture as a composition texture without copying it.',
    'gpu',
    'Check runtime and driver support first. Use [SwapChainSurface](/docs/swap-chain-surface/) on Windows 10. Recreate both texture and wrapper after device replacement.',
  ],
  [
    'VirtualSurface',
    'Cache the visible tiles of a sparse document surface with one tile of overscan.',
    'virtual-surfaces',
    'Pass the viewport in document pixels to `update` inside `Application::render`. Keep the viewport and overscan within the tile budget, especially when zooming out.',
  ],
  [
    'ScreenCapture',
    'Poll Windows Graphics Capture for BGRA frames of a window, monitor or visual.',
    'capture',
    'Capture only the target the user chooses. Close each frame before polling again, replacing the device or stopping the session.',
  ],
  [
    'Timer',
    'Schedule one-shot or repeating callbacks on the UI dispatcher queue.',
    'drawing',
    'Starting a running timer restarts the wait. For example, restart a save timer after every edit to defer work until typing pauses. Use the compositor for visual motion.',
  ],
  [
    'Signal',
    'Publish changes on the UI thread and manage subscriptions with movable Connection objects.',
    'architecture',
    'Store a connection for the lifetime of each subscription. Disconnecting skips future calls and lets the current invocation finish.',
  ],
  [
    'Lifetime',
    'Guard deferred callbacks against use after their owner closes.',
    'architecture',
    'Keep a Lifetime member in the owner. End it before teardown that may reenter the message loop. A guard checks once on entry. Use `watch()` again after a call that could destroy the owner.',
  ],
  [
    'Log',
    'Route Composia diagnostic events to an application log or the Windows debugger.',
    'recovery',
    'Install a handler before constructing Application to observe startup. Keep document contents, typed text and credentials out of logs.',
  ],
  [
    'Composition',
    'Import C++/WinRT Composition types and the composition and numerics namespace aliases.',
    'drawing',
    'Use `composia::composition` for visuals, brushes and animations, and `composia::numerics` for vector types.',
  ],
  [
    'Native',
    'Include Windows, COM and WIL declarations used by the native wrappers.',
    'windows',
    'Include this header for the platform declarations alone. For a wrapped HWND, include [Window.hpp](/docs/window/).',
  ],
  [
    'Platform',
    'Include the Windows, WIL, graphics and C++/WinRT headers used by the public API together.',
    'gpu',
    'Use this umbrella for platform interop. Include the individual Composia class headers for the library features you call.',
  ],
  [
    'Version',
    'Read the generated SDK version as a string or compare its numeric components.',
    'releases',
    'The version string includes the development suffix. Numeric comparisons use major × 10000 + minor × 100 + patch.',
  ],
]
const controls: Header[] = [
  [
    'Controls',
    'Include the complete optional controls API through one umbrella header.',
    'controls',
    'For smaller dependencies choose [Command](/docs/command/), [Control](/docs/control/), [List](/docs/list/) or [Picker](/docs/picker/). The retained [TextBox](/docs/text-box/) is also available from the UI library.',
  ],
  [
    'Command',
    'Share an action with observable availability and publish UI-thread values with Observable.',
    'controls',
    'Bind several views to the same command. Changing `enabled` updates the availability of bound controls. `Observable<T>` emits only when the value changes.',
  ],
  [
    'Control',
    'Draw buttons, toggles, sliders and scroll views with shared style tokens and interaction state.',
    'controls',
    'Supply a renderer and preferred size. Use `State::focusVisible` for keyboard focus cues. Set tokens on a `StyleScope` to theme its descendants together.',
  ],
  [
    'List',
    'Present indexed Items through a virtual list, tree or menu with keyboard and automation support.',
    'lists',
    'The application owns the model. Keep it stable while the list builds a row. Use `refresh` for label changes and `refresh_heights` for a half-open range of changed heights.',
  ],
  [
    'Picker',
    'Build dropdowns, menus and context menus from a list of commands or choices.',
    'controls',
    'Wrap the content in a `PopupHost` to keep pickers on the same surface. Without a host the picker creates a separate popup window that can extend beyond the owner.',
  ],
]

// Section markers use declarations, so inserting lines into a header cannot
// silently move an API into a different section.
const topics: Record<string, Record<string, string>> = {
  Application: {
    'int run(': 'Run and render',
    'bool post(': 'Post, retire and close',
    'GraphicsDevice& graphics(': 'Devices and appearance',
  },
  Window: {
    'class Window {': 'Window options',
    'Window(Application&': 'Construction',
    'void show(': 'Showing and invalidation',
    'void focus(': 'Focus and capture',
    'float scale(': 'DPI conversions',
    'Connection on_hover_changed(': 'Event subscriptions',
    'Connection on_key_preview(': 'Key preview',
    'void set_automation_provider(': 'Providers and notifications',
    'void set_dark_title_bar(': 'Title bar',
    'protected:\n    Window(': 'Window hooks',
    'class ModalScope': 'ModalScope',
  },
  AnimationHelpers: {
    'composition::SpriteVisual sprite(': 'sprite',
    'void implicit_offset(': 'implicit_offset',
    'void center_in_parent(': 'center_in_parent',
  },
  CompositionWindowTarget: {
    'void resize(': 'Resize and render',
    'void set_background(': 'Background and visuals',
  },
  ScopedSurfaceDraw: { 'void finish(': 'Drawing context', 'POINT update_offset(': 'Update area and brushes' },
  Button: { 'Button(Window&': 'Construction and painting', 'void invoke(': 'Activation and default painter' },
  Element: {
    'class Element {': 'Element',
    'void set_layout(': 'Layout and clipping',
    'void set_focusable(': 'Focus and accessibility',
    'void set_tooltip(': 'Tooltips and cursors',
    'void set_scroll_offset(': 'Scroll, bounds and damage',
    'protected:': 'Protected selection hooks',
    'bool capture_pointer(': 'Capture and layout hooks',
    'virtual layout::Size measure_content': 'Measurement and painting',
    'virtual bool claims_pointer': 'Input hooks',
    'class ElementTree {': 'ElementTree',
    'Element* hit_test(': 'Tree input and focus',
  },
  ElementWindow: {
    'bool focus_element(': 'Focus, frames and snapshots',
    'void set_dark_tooltips(': 'Tooltips',
    'protected:': 'Window hooks',
  },
  ElementAccessibility: {
    'struct ElementAccessibility': 'Value and selection patterns',
    'std::wstring name{}': 'Identity and relationships',
    'struct Switch': 'State and position',
  },
  Layout: {
    'struct Insets': 'Insets',
    'enum class Axis': 'Axis and Align',
    'std::vector<Rect> stack(': 'stack',
  },
  Input: {
    'enum class Cursor': 'Cursor',
    'struct ContextMenuEvent': 'ContextMenuEvent',
    'struct KeyEvent': 'KeyEvent',
  },
  Accessible: {
    'class Accessible {': 'Accessible options',
    'Accessible(Window&': 'Provider lifetime and events',
  },
  GraphicsDevice: {
    'ID3D11Device5>& d3d_device(': 'Native interfaces',
    'void mark_virtual_update(': 'Virtual surface updates',
  },
  NativeControl: {
    'void set_bounds(': 'Placement and state',
    'void set_font(': 'Fonts and colors',
    'HWND hwnd(': 'Messages and notifications',
  },
  TextBox: {
    'explicit TextBox(': 'Document and selection',
    'void set_style(': 'Style and native messages',
    'void set_painter(': 'Painter, geometry and events',
  },
  PopupWindow: {
    'PopupWindow(Window&': 'Construction',
    'void show_at(': 'Placement and dismissal',
    'RECT owner_area(': 'Owner, appearance and events',
  },
  ScreenCapture: { 'capture::Direct3D11CaptureFrame next_frame(': 'Frames and session state' },
  VirtualSurface: { 'void update(': 'Update and invalidate', 'RECT retained_region(': 'Cache statistics' },
  Signal: { 'template<class... Args>': 'Signal' },
  Command: { 'class Command {': 'Command' },
  Control: {
    'struct StyleTokens': 'StyleTokens',
    'class StyleScope': 'StyleScope',
    'using TextBox': 'TextBox and state_of',
    'class Control :': 'Control',
    'class Pressable :': 'Pressable',
    'class Button final': 'Button',
    'class Toggle final': 'Toggle',
    'class RadioGroup final': 'RadioGroup',
    'class Slider final': 'Slider',
    'class Splitter final': 'Splitter',
    'class ScrollView :': 'ScrollView',
    'explicit ScrollView(': 'Scrolling and scrollbars',
  },
  List: {
    'expanded{}': 'Expansion and row content',
    'checked{}': 'Checked rows and shortcuts',
    'enum class ListRole': 'ListRole and ListSelection',
    'class List final': 'List',
    'void set_items(': 'Model replacement',
    'void animate_rows(': 'Row animation and renderers',
    'const Items& items(': 'Selection and navigation',
    'void refresh(': 'Row updates and overlays',
    'bool navigate(': 'Keyboard and visible rows',
    'Connection on_drag_started(': 'Drag and expansion events',
  },
  Picker: {
    'class Picker :': 'Picker',
    'class ContextMenu': 'ContextMenu',
    'class AutoSuggest final': 'AutoSuggest',
    'class Dropdown final': 'Dropdown',
    'class Menu final': 'Menu',
  },
}

const firstHeading: Record<string, string> = {
  Application: 'Construction',
  Window: 'NotificationHandler',
  AnimationHelpers: 'container',
  Accessible: 'announce',
  Button: 'State and Painter',
  Element: 'ElementLayout',
  ElementAccessibility: 'automation_peer and SelectionAction',
  TextBox: 'Options and selection',
  Layout: 'Point, Size and Rect',
  Input: 'PointerEvent',
  Signal: 'Connection',
  Command: 'Observable',
  Control: 'State',
  List: 'Items',
  Picker: 'PopupHost',
  Native: 'Included headers',
  Platform: 'Included headers',
  Controls: 'Included headers',
  Version: 'Version macros',
  Composition: 'Namespace aliases',
  Log: 'LogLevel and LogHandler',
}

function code(body: string) {
  return '```cpp\n' + body.trim() + '\n```'
}

// The project's public headers consistently place access specifiers in column
// zero. Keep protected extension hooks, omit private blocks and inline bodies.
function declarations(name: string, header: string, version: string) {
  if (name === 'Version') {
    const [major, minor, patch] = version.split('-')[0].split('.')
    return header
      .slice(header.indexOf('#define'))
      .replace('@PROJECT_VERSION_MAJOR@', major)
      .replace('@PROJECT_VERSION_MINOR@', minor)
      .replace('@PROJECT_VERSION_PATCH@', patch)
      .replace('@COMPOSIA_SDK_VERSION@', version)
  }
  if (['Native', 'Platform', 'Controls'].includes(name)) return header.slice(header.indexOf('#include'))
  return header
    .slice(header.lastIndexOf('\nnamespace composia') + 1)
    .replace(/^namespace composia.*?\{\n/, '')
    .replace(/^}(?: \/\/.*)?$/gm, '')
    .replace(/^namespace detail .*\n/gm, '')
    .replace(/^(?:class|struct|enum class) \w+;\n/gm, '')
    .replace(/^private:\n[\s\S]*?^};/gm, '};')
    .replace(
      /^    (?!\/\/)([^\n]*?\)(?: const| noexcept| override)*)(?:(?: |\n +): .*)? \{(?:.*\}(?= \/\/|$)|\n[\s\S]*?^    \}$)/gm,
      '    $1;',
    )
    .replace(/\n\n};/g, '\n};')
    .trim()
}

// Some classes span several topics. Show the type once, followed by separate
// groups of member signatures, without leaving unmatched braces in the samples.
function excerptCode(body: string) {
  if (/^(class|struct) \w+.*\{$/m.test(body) && !/^};/m.test(body)) {
    return body + '\n    // Other members omitted.\n};'
  }
  if (!/^(class|struct|template)\b/m.test(body)) {
    body = body.replace(/\n};$/, '')
    if (body.startsWith('    ')) return body.replace(/^    /gm, '')
  }
  return body
}

function excerpts(name: string, text: string) {
  const sections = [{ title: firstHeading[name] ?? name, start: 0 }]
  for (const [needle, title] of Object.entries(topics[name] ?? {})) {
    const index = text.indexOf(needle)
    if (index <= sections[sections.length - 1].start) throw new Error(`Check API marker ${name} / ${needle}`)
    let start = text.lastIndexOf('\n', index) + 1
    // Keep the comment preceding the declaration in the same section.
    while (start > 0) {
      const prev = text.lastIndexOf('\n', start - 2) + 1
      if (!text.slice(prev, start).trimStart().startsWith('//')) break
      start = prev
    }
    sections.push({ title, start })
  }
  return sections
    .map(({ title, start }, i) => {
      const excerpt = text.slice(start, sections[i + 1]?.start).trimEnd()
      const comment = excerpt.match(/^(?: *\/\/.*\n)+/)?.[0] ?? ''
      const prose = comment
        .replace(/^ *\/\/ ?/gm, '')
        .trim()
        .replace(/(?<!\n)\n(?!\n)/g, ' ')
      return ['## ' + title, prose, code(excerptCode(excerpt.slice(comment.length)))]
        .filter(Boolean)
        .join('\n\n')
    })
    .join('\n\n')
}

const example = `## Animate a sprite

Inside a window with a live \`CompositionWindowTarget\` named \`target\`, add the sprite once. In a later input handler, change its offset. Windows interpolates each change over 300 ms by default.

\`\`\`cpp
auto marker = composia::animations::sprite(
    app.compositor(), {32, 32}, {255, 111, 230, 200});
target.root().Children().InsertAtTop(marker);
if (app.appearance().animations) {
    composia::animations::implicit_offset(marker);
}
// On a later input event, with marker still available:
marker.Offset({120, 32, 0});
\`\`\`

The helper assigns an implicit animation collection to the visual. If you already manage implicit animations on that visual, account for this replacement.

[Try changing the duration and destination in the interactive guide](/guide/animation/).`

export function reference(read: (path: string) => string, version: string): DocPage[] {
  function headers(catalog: Header[], optional: boolean) {
    return catalog.map(([name, description, guide, note]): DocPage => {
      const title = name + '.hpp'
      const source =
        name === 'Version'
          ? 'cmake/Version.hpp.in'
          : (optional ? 'controls/' : '') + 'include/composia/' + title
      const slug =
        name.replace(/([a-z])([A-Z])/g, '$1-$2').toLowerCase() +
        (['Appearance', 'Controls'].includes(name) ? '-api' : '')
      const target = optional ? 'Controls' : 'UI'
      const namespace = optional
        ? 'composia::controls'
        : name === 'AnimationHelpers'
          ? 'composia::animations'
          : name === 'Layout'
            ? 'composia::layout'
            : 'composia'
      const label = ['Native', 'Version', 'Platform'].includes(name) ? '' : ' · Namespace `' + namespace + '`'
      const markdown = [
        'Link `Composia::' + target + '`' + label,
        code('#include <composia/' + title + '>'),
        note,
        excerpts(name, declarations(name, read(source), version)),
        name === 'AnimationHelpers' ? example : '',
        `[Read the related guide](/docs/${guide}/) · [All headers](/docs/api/)`,
      ]
        .filter(Boolean)
        .join('\n\n')
      return { slug, title, group: target + ' headers', description, markdown, source, namespace }
    })
  }
  const core = headers(ui, false)
  const optional = headers(controls, true)
  function table(pages: DocPage[]) {
    return [
      '| Header | Use it to |',
      '| --- | --- |',
      ...pages.map((page) => `| [${page.title}](/docs/${page.slug}/) | ${page.description} |`),
    ].join('\n')
  }
  return [
    {
      slug: 'api',
      title: 'API reference',
      group: 'Reference',
      source: 'README.md',
      description:
        'Find a public header, its CMake target, declarations and usage notes for Composia ' + version + '.',
      markdown: [
        'Include the header that declares the type you use. Each page shows excerpts from the public headers, including protected hooks for subclasses. Private members and inline implementations are omitted.',
        '[Open the searchable API cheat sheet](/cheatsheet/) for common calls, includes and related lessons.',
        '## Find a type',
        [
          '- **Window infrastructure** · [ModalScope](/docs/window/#modalscope) · [NotificationHandler](/docs/window/#notificationhandler) · [Connection](/docs/signal/#connection)',
          '- **Layout and input** · [ElementLayout](/docs/element/#elementlayout) · [ElementTree](/docs/element/#elementtree) · [PointerEvent](/docs/input/#pointerevent) · [KeyEvent](/docs/input/#keyevent)',
          '- **Control styling** · [State](/docs/control/#state) · [StyleTokens](/docs/control/#styletokens) · [StyleScope](/docs/control/#stylescope)',
          '- **Controls** · [Observable](/docs/command/#observable) · [Button](/docs/control/#button) · [Toggle](/docs/control/#toggle) · [Slider](/docs/control/#slider) · [ScrollView](/docs/control/#scrollview)',
          '- **Lists and menus** · [Items](/docs/list/#items) · [PopupHost](/docs/picker/#popuphost) · [Dropdown](/docs/picker/#dropdown) · [Menu](/docs/picker/#menu) · [ContextMenu](/docs/picker/#contextmenu)',
        ].join('\n'),
        '## UI library',
        'Link `Composia::UI` for the foundation. Start at [Application](/docs/application/) for the message loop or [Element](/docs/element/) for retained layout.',
        table(core),
        '## Optional controls',
        'Link `Composia::Controls` for control behavior and commands. This target brings in `Composia::UI` automatically.',
        table(optional),
      ].join('\n\n'),
    },
    ...core,
    ...optional,
  ]
}

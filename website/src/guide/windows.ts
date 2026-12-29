import { num, color, choice, str, label, circle, rect, type Lesson } from './model.ts'

const group = 'Windows & text'
const events = 'Events & lifetime'
const enabled = (name: string) => choice(name, 'true', 'false')
const button = (text: string, w = 180, h = 48, on = true) =>
  rect(210 - w / 2 - 1, 109 - h / 2, w + 2, h + 2, '#d1d1d1', 5) +
  rect(210 - w / 2, 110 - h / 2, w, h, on ? '#fdfdfd' : '#f5f5f5', 4) +
  label(210, 110, text, 14, on ? '#1b1b1b' : '#9e9e9e')
export const windows: Lesson[] = [
  {
    group,
    id: 'window',
    title: 'Open a native window',
    intro: 'Choose a title and client size. The diagram scales the window down to show its proportions.',
    fields: [
      str('Title', 'Notes'),
      num('Width', 640, 240, 1440),
      num('Height', 480, 180, 960),
      choice('Dark frame', 'false', 'true'),
      choice('Frame', 'standard', 'extended', 'resizable_borderless', 'borderless'),
    ],
    task: 'Build a widescreen window with a 960 × 540 client area.',
    solution: [null, 960, 540],
    result: 'The client area has a 16∶9 aspect ratio. An extended frame includes the title bar in that area.',
    headers: ['ElementWindow', 'Text', 'Panel', 'ScopedSurfaceDraw'],
    docs: ['window', 'windows', 'element-window', 'resizing'],
    code: `const auto title = $0;
const bool dark = $3;
Window::Options options;
options.frame = Window::Frame::$4;
auto root = std::make_shared<Element>(
    ElementLayout{ElementLayout::Kind::flex});
ElementWindow window{app, title, $1, $2, root, options};
window.elements().set_background(0xffffff);
window.set_minimum_size({240, 180});
window.set_dark_title_bar(dark);
if (options.frame == Window::Frame::extended) {
    auto bar = std::make_shared<Panel>(
        [dark](ScopedSurfaceDraw& d, layout::Size size) {
            d.context()->FillRectangle({0, 0, size.width, size.height},
                d.solid_brush(dark ? 0x1d2532 : 0xe4ebfa));
        });
    auto caption = std::make_shared<Text>(title,
        Text::Style{.foreground = dark ? 0xffffffu : 0x161c27u,
            .vertical = DWRITE_PARAGRAPH_ALIGNMENT_CENTER});
    caption->set_hit_testable(false);
    bar->add(caption);
    root->add(bar);
    window.set_title_bar(bar);
} else if (options.frame != Window::Frame::standard) {
    window.set_frame_hit_test([](layout::Point p) {
        return p.y < 32 ? HTCAPTION : HTCLIENT;
    });
}`,
    context:
      'ElementWindow synchronizes resizing by default when the frame is resizable. On an extended frame, set_title_bar reserves space for the Windows caption buttons. The label lets a press reach the draggable bar. On a borderless frame, drag the top 32 DIPs to move the window and use Alt+F4 to close it.',
    preview(v) {
      const scale = Math.min(360 / +v[1], 154 / +v[2]),
        w = +v[1] * scale,
        h = +v[2] * scale,
        x = 210 - w / 2,
        frame = v[4],
        standard = frame === 'standard',
        y = (standard ? 96 : 110) - h / 2,
        dark = v[3] === 'true',
        chrome = dark ? '#1d2532' : '#e4ebfa',
        ink = dark ? '#fff' : '#161c27',
        border = frame === 'borderless' ? '#c8d0dd' : '#9eacc1'
      const buttons =
        w >= 84
          ? `<path d="M${x + w - 58} ${y + 13}h8M${x + w - 37} ${y + 9}h7v7h-7ZM${x + w - 16} ${y + 9}l7 7M${x + w - 16} ${y + 16}l7-7" fill="none" stroke="${ink}" stroke-width="1.2"/>`
          : ''
      const titleClip = (barH: number, reserve: number) =>
        `<svg x="${x}" y="${y}" width="${Math.max(0, w - reserve)}" height="${barH}" overflow="hidden">${label(9, barH / 2, v[0], 12, ink, 'start')}</svg>`
      const body = standard
        ? rect(x - 1, y - 1, w + 2, h + 30, border, 5) +
          rect(x, y, w, h + 28, chrome, 4) +
          rect(x, y + 28, w, h, '#fff') +
          titleClip(28, w >= 84 ? 66 : 8) + buttons
        : frame === 'extended'
          ? rect(x - 1, y - 1, w + 2, h + 2, border, 5) +
            rect(x, y, w, h, '#fff', 4) +
            rect(x, y, w, Math.min(26, h), chrome, 4) +
            titleClip(Math.min(26, h), w >= 84 ? 66 : 8) +
            buttons
          : rect(x - 1, y - 1, w + 2, h + 2, border, 5) + rect(x, y, w, h, '#fff', 4)
      return {
        svg: body,
        readout: v[1] + ' × ' + v[2] + ' DIP · ' + frame.replace('_', ' '),
      }
    },
  },
  {
    group,
    id: 'button',
    title: 'Handle a button click',
    intro: 'Connect a child button to a callback. Activate it to switch between two labels.',
    fields: [
      str('Label', 'Join'),
      str('After click', 'Joined'),
      num('Width', 180, 70, 380),
      num('Height', 48, 28, 160),
      enabled('Enabled'),
    ],
    task: 'Set the button width to 220 and disable it. Try activating it again.',
    solution: [null, null, 220, null, 'false'],
    result: 'Disabled buttons ignore activation. Re-enable it to test the callback.',
    headers: ['Button'],
    docs: ['button', 'buttons', 'signal'],
    action: 'Activate',
    code: `Window window{app, L"Composia", 420, 220};
Button join{window, $0};
join.set_bounds({210 - $2 / 2.f,
    110 - $3 / 2.f, $2, $3});
join.set_enabled($4);
bool joined = false;
auto click = join.on_click([&] {
    joined = !joined;
    join.set_label(joined ? $1 : $0);
});`,
    context:
      'Button owns a child window. set_bounds takes DIPs relative to its parent. Keep the returned Connection alive through app.run(). The native button supports mouse, keyboard and UI Automation activation. Its actual colors follow system appearance.',
    preview(v, step) {
      const on = v[4] === 'true',
        title = v[on ? step % 2 : 0]
      return { svg: button(title, +v[2], +v[3], on), readout: on ? 'Button · ' + title : 'Disabled' }
    },
  },
  {
    group,
    id: 'edit',
    title: 'Host a Win32 edit control',
    intro: 'Place a native EDIT inside a window and choose how it aligns the initial text.',
    fields: [
      str('Text', 'A note for later'),
      num('Font', 14, 8, 28, 'pt'),
      num('Width', 320, 100, 400),
      choice('Align', 'ES_LEFT', 'ES_CENTER', 'ES_RIGHT'),
      choice('Read only', 'false', 'true'),
    ],
    task: 'Center the text and switch on read-only mode.',
    solution: [null, null, null, 'ES_CENTER', 'true'],
    result: 'The centered text can be selected and copied while editing is disabled.',
    headers: ['NativeControl', 'Window'],
    docs: ['native-control', 'text-input'],
    code: `Window window{app, L"Composia", 420, 220};
NativeControl edit{window, L"EDIT",
    WS_VISIBLE | WS_TABSTOP | WS_BORDER |
    ES_AUTOHSCROLL | $3, $0};
edit.set_font(L"Segoe UI", $1);
edit.set_bounds({210 - $2 / 2.f, 84, $2, 52});
edit.send(EM_SETREADONLY, $4);`,
    context:
      'NativeControl adds WS_CHILD to the supplied styles and owns the HWND. The font size is in points and the rectangle is in DIPs. send forwards an edit message to the control. The preview approximates the native font and border.',
    preview(v) {
      const w = +v[2],
        x = 210 - w / 2,
        left = v[3] === 'ES_LEFT',
        right = v[3] === 'ES_RIGHT'
      return {
        svg:
          rect(x - 1, 83, w + 2, 54, '#8291a9') +
          rect(x, 84, w, 52, v[4] === 'true' ? '#eee' : '#fff') +
          `<svg x="${x}" y="84" width="${w}" height="52">` +
          label(
            left ? 4 : right ? w - 4 : w / 2,
            4 + +v[1] * 0.8,
            v[0],
            (+v[1] * 4) / 3,
            '#141d2b',
            left ? 'start' : right ? 'end' : 'middle',
          ) +
          '</svg>',
        readout: v[3] + ' · ' + (v[4] === 'true' ? 'Read only' : 'Editable'),
      }
    },
  },
  {
    group,
    id: 'textbox',
    title: 'Replace a text selection',
    intro:
      'Choose a UTF-16 range and replace it inside a retained Rich Edit text box. Compare the original with the edited line.',
    fields: [
      str('Original', 'Hello world'),
      num('Start', 6, 0, 64, 'units'),
      num('Length', 5, 0, 64, 'units'),
      str('Insert', 'Composia'),
      num('Font size', 24, 12, 40),
      num('Padding', 24, 2, 72),
      str('Placeholder', 'Type a message'),
      choice('Italic', 'false', 'true'),
    ],
    task: 'Insert at the beginning without deleting anything. Set both start and length to zero.',
    solution: [null, 0, 0],
    result: 'A collapsed selection makes replace_selection insert text at the caret.',
    headers: ['TextBox', 'ElementWindow'],
    docs: ['text-box', 'text-input', 'element-window'],
    action: 'Compare',
    code: `TextBox::Options options;
options.name = L"Message";
options.fontSize = $4;
options.padding = $5;
options.placeholder = $6;
options.italic = $7;
auto box = std::make_shared<TextBox>(
    options, $0);
ElementWindow window{app, L"Composia",
    420, 220, box};
box->select($1, $1 + $2);
box->replace_selection($3);`,
    context:
      'The end offset is exclusive. replace_selection participates in undo history, while set_text resets it. placeholder shows an empty-field hint outside the document and supplies fallback UI Automation help text. TextBox also supports on_selection_changed, set_word_wrap, richText (rtf/set_rtf) and AutoSuggest for single-line completion.',
    preview(v, step) {
      const [s, a, b, t, size, p, hint, italic] = v,
        after = step % 2 === 0,
        text = after ? s.slice(0, +a) + t + s.slice(+a + +b) : s,
        empty = !text && hint
      return {
        svg:
          `<g font-style="${italic === 'true' ? 'italic' : 'normal'}">` +
          label(+p, +p + +size * 0.6, empty ? hint : text, +size, empty ? '#6b768a' : '#141921', 'start') +
          '</g>',
        readout:
          (after ? 'After' : 'Before') + ' · ' + (empty ? 'placeholder shown' : text.length + ' UTF-16 units'),
      }
    },
  },
  {
    group,
    id: 'appearance',
    title: 'Respond to system colors',
    intro:
      'Choose two palettes for a status mark. Switch the simulated system theme to see which pair the painter reads.',
    fields: [
      color('Light paper', '#eff4ff'),
      color('Dark paper', '#101827'),
      color('Light ink'),
      color('Dark ink', '#90b0ff'),
      num('Radius', 52, 8, 100),
    ],
    task: 'Change the dark ink to #ffcc00 and switch themes to compare.',
    solution: [null, null, null, '#ffcc00'],
    result: 'The custom dark ink is used only outside high contrast.',
    headers: ['Appearance'],
    docs: ['appearance-api', 'appearance', 'window'],
    action: 'Switch theme',
    mode: 'paint',
    code: `const auto& look = application().appearance();
auto paper = look.highContrast ? look.colors.window
    : (look.dark ? $1 : $0);
auto ink = look.highContrast ? look.colors.windowText
    : (look.dark ? $3 : $2);
draw.clear_opaque(paper);
draw.context()->FillEllipse(
    {{210, 110}, $4, $4}, draw.solid_brush(ink));`,
    context:
      'Windows reports appearance changes to Application. Composia invalidates windows after notifying their hooks, so read the current values inside the painter. High contrast takes priority; use an opaque background then even if the window requests a Mica or Acrylic backdrop with set_backdrop. For lookless controls, StyleTokens::from(appearance) derives a matching palette.',
    preview(v, step) {
      const mode = step % 3
      return {
        svg:
          rect(0, 0, 420, 220, mode === 2 ? '#000' : v[mode]) +
          circle(210, 110, +v[4], mode === 2 ? '#fff' : v[mode + 2]),
        readout: ['Light', 'Dark', 'High contrast'][mode] + ' · simulated',
      }
    },
  },
  {
    group,
    id: 'provider',
    title: 'Expose a UI Automation value',
    intro:
      'Give a window a stable automation ID, a name and a read-only value. Inspect the properties an automation client can query.',
    fields: [
      str('Name', 'Sync status'),
      str('ID', 'sync-status'),
      str('Value', 'Up to date'),
      str('Role', 'status display'),
    ],
    task: 'Change the automation ID to sync and leave the visible name independent.',
    solution: [null, 'sync'],
    result: 'Automation clients can locate the same control even if its name changes.',
    headers: ['Accessible', 'Window'],
    docs: ['accessible', 'accessibility'],
    code: `Window window{app, $0, 420, 220};
Accessible provider{window, {
    .name = $0,
    .value = true,
    .automationId = $1,
    .localizedControlType = $3
}};
provider.set_value($2);`,
    context:
      'This preview is a property inspector. Accessible attaches a provider to the HWND and does not paint the properties. With no setValue callback, the Value pattern is read-only. Use Accessibility Insights or another UI Automation client to inspect the running native program.',
    preview(v) {
      return {
        svg: ['Name', 'AutomationId', 'Value', 'Control type']
          .map(
            (key, i) =>
              label(22, 47 + i * 42, key, 14, '#505d73', 'start') +
              label(156, 47 + i * 42, v[i], 16, '#164bff', 'start'),
          )
          .join(''),
        readout: 'UI Automation · read-only Value',
      }
    },
  },
  {
    group: events,
    id: 'keyboard',
    title: 'Route a keyboard shortcut',
    intro: 'Try a shortcut before or after the focused control handles input. The chosen key toggles a status label.',
    fields: [
      choice('Shortcut', 'VK_F2', 'VK_F3', 'VK_F4', 'VK_F6'),
      str('Off', 'Original'),
      str('On', 'Preview'),
      choice('Stage', 'on_key_preview', 'on_key_unhandled'),
    ],
    action: 'Press key',
    task: 'Bind the action to F6.',
    solution: ['VK_F6'],
    result: 'The handler consumes F6 on key-down and passes other events through.',
    headers: ['Input', 'Button'],
    docs: ['window', 'input', 'buttons'],
    code: `Window window{app, L"Composia", 420, 220};
Button mode{window, $1};
mode.set_bounds({120, 86, 180, 48});
bool active = false;
auto toggle = [&] {
    active = !active;
    mode.set_label(active ? $2 : $1);
};
auto click = mode.on_click(toggle);
auto key = window.$3(
    [&](const KeyEvent& event) {
        if (!event.down || event.key != $0)
            return false;
        toggle();
        return true;
    });`,
    context:
      'on_key_preview gets first refusal before controls see a key, suited to accelerators such as Ctrl+N or F6. on_key_unhandled runs only after the focused element leaves a key unused, suited to plain-key shortcuts such as Space or letters that should not steal typing from a TextBox or Button. Return true to consume the key.',
    preview(v, step) {
      const stage = v[3] === 'on_key_unhandled' ? 'unhandled' : 'preview'
      return {
        svg: button(v[1 + (step % 2)]),
        readout: v[0].slice(3) + ' · ' + stage + ' · ' + step + ' key presses',
      }
    },
  },
  {
    group: events,
    id: 'timer',
    title: 'Schedule a timer',
    intro: 'Start a dispatcher timer and advance the simulated clock by one interval at a time.',
    fields: [
      num('Interval', 500, 50, 2500, 'ms'),
      enabled('Repeat'),
      num('Initial', 0, 0, 20, ''),
      num('Increment', 1, 1, 20, ''),
    ],
    action: 'Advance',
    task: 'Set a 750 ms interval and turn off repetition.',
    solution: [750, 'false'],
    result: 'A one-shot timer fires once. Further advances leave the count unchanged.',
    headers: ['Timer', 'Button'],
    docs: ['timer', 'application-lifecycle'],
    code: `Window window{app, L"Composia", 420, 220};
int count = $2;
Button counter{window, std::to_wstring(count)};
counter.set_bounds({120, 86, 180, 48});
Timer timer{app, [&] {
    count += $3;
    counter.set_label(std::to_wstring(count));
}};
timer.start($0ms, $1);
auto restart = counter.on_click([&] {
    timer.start($0ms, $1);
});`,
    context:
      'The native timer starts automatically. Clicking the native counter starts its schedule again. The UI thread runs each callback, so a busy message loop can delay ticks. The preview advances manually and assumes an idle dispatcher.',
    preview(v, step) {
      const n = v[1] === 'true' ? step : Math.min(1, step)
      return { svg: button(String(+v[2] + n * +v[3])), readout: step * +v[0] + ' ms · ' + n + ' callbacks' }
    },
  },
  {
    group: events,
    id: 'signal',
    title: 'Disconnect a listener',
    intro:
      'Send a number through a Signal each time the button is pressed. Decide how many updates the listener receives.',
    fields: [num('Initial', 5, 0, 50, ''), num('Increment', 3, 1, 20, ''), num('Limit', 3, 1, 10, 'calls')],
    action: 'Emit',
    task: 'Double the increment to 6 and disconnect after two calls.',
    solution: [null, 6, 2],
    result: 'Later emissions have no connected listener, so the number stops changing.',
    headers: ['Signal', 'Button'],
    docs: ['signal', 'button'],
    code: `Window window{app, L"Composia", 420, 220};
int total = $0, remaining = $2;
Button count{window, std::to_wstring(total)};
count.set_bounds({120, 86, 180, 48});
Signal<int> add;
Connection listener;
listener = add.connect([&](int amount) {
    total += amount;
    count.set_label(std::to_wstring(total));
    if (--remaining == 0) listener.disconnect();
});
auto click = count.on_click([&] { add.emit($1); });`,
    context:
      'Signal invokes connected callbacks synchronously. A listener can disconnect itself during emission. Keeping the Connection in a variable also makes its destructor disconnect it automatically when the scope ends.',
    preview(v, step) {
      return {
        svg: button(String(+v[0] + +v[1] * Math.min(step, +v[2]))),
        readout: step + ' emissions · ' + (step >= +v[2] ? 'disconnected' : 'connected'),
      }
    },
  },
  {
    group: events,
    id: 'lifetime',
    title: 'Guard a queued update',
    intro: 'Queue a label change and decide whether the receiver is still alive when the dispatcher runs it.',
    fields: [str('Waiting', 'Pending'), str('Ready', 'Loaded'), choice('End early', 'false', 'true')],
    action: 'Dispatch',
    task: 'End the lifetime before the queued work runs.',
    solution: [null, null, 'true'],
    result: 'The callback is still queued, but its guard skips the label change.',
    headers: ['Lifetime', 'Button'],
    docs: ['lifetime', 'application'],
    code: `Window window{app, L"Composia", 420, 220};
Button status{window, $0};
status.set_bounds({120, 86, 180, 48});
Lifetime receiver;
app.post(receiver.guard([&] {
    status.set_label($1);
}));
if ($2) receiver.end();`,
    context:
      'Application::post queues work on the UI thread. Lifetime::guard checks a weak token when the work runs. Declare the Lifetime after the object it protects so it ends first. The native program dispatches automatically once app.run() starts.',
    preview(v, step) {
      const skip = v[2] === 'true'
      return {
        svg: button(v[step && !skip ? 1 : 0]),
        readout: !step ? 'Queued' : skip ? 'Guard expired' : 'Callback ran',
      }
    },
  },
]

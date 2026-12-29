import { choice, circle, color, num, rect, str, type Lesson } from './model.ts'
import { alias, base, caption, host, stack, text, thumb } from './control-renderers.ts'

const switchSkin = `${text}

void paintSwitch(ScopedSurfaceDraw& d, const ui::Control& c, ui::State state,
                 const ui::StyleTokens& t) {
    const auto& toggle = static_cast<const ui::Toggle&>(c);
    const float pos = toggle.drag_position().value_or(state.checked ? 1.f : 0.f);
    const auto b = c.bounds();
    const float x = b.width - 64, y = b.height / 2;
    d.context()->FillRectangle({0, 0, b.width, b.height}, d.solid_brush(t.background));
    caption(d, c.name(), 32, x - 76, b.height, t.foreground, t.fontSize);
    d.context()->FillRoundedRectangle({{x - 28, y - 15, x + 28, y + 15}, 15, 15},
        d.solid_brush(pos >= 0.5f ? t.accent : t.border));
    d.context()->FillEllipse({{x - 13.f + 26.f * pos, y}, 11, 11},
        d.solid_brush(0xffffff));
    if (state.focusVisible) {
        d.context()->DrawRectangle({2, 2, b.width - 2, b.height - 2}, d.solid_brush(t.focus));
    }
}`
function switchRow(
  y: number,
  h: number,
  name: string,
  on: boolean,
  accent: string,
  background = '#fff',
  foreground = '#202020',
  size = 16,
  off = '#8a8a8a',
) {
  return (
    rect(0, y, 420, h, background) +
    caption(32, y, 280, h, name, size, foreground) +
    rect(328, y + h / 2 - 15, 56, 30, on ? accent : off, 15) +
    circle(on ? 369 : 343, y + h / 2, 11, 'white')
  )
}

export const controls: Lesson[] = [
  {
    ...base,
    id: 'command',
    title: 'Gate a button with a command',
    intro: 'Choose whether the button is available, then press it to change its caption.',
    fields: [
      choice('Enabled', 'true', 'false'),
      str('Ready', 'Send invitation'),
      str('Done', 'Invitation sent'),
      color('Button'),
      color('Disabled', '#687386'),
    ],
    task: 'Set enabled to false, then try pressing the button.',
    solution: ['false'],
    result: 'The button is disabled. Its command refuses to execute even when called directly.',
    action: 'Press',
    docs: ['command', 'control'],
    helpers: text,
    code: `std::shared_ptr<ui::Button> button;
auto send = std::make_shared<ui::Command>([&] {
    button->set_name($2);
});
send->enabled.set($0);

button = std::make_shared<ui::Button>($1, send);
button->set_renderer([](ScopedSurfaceDraw& d,
    const ui::Control& c, ui::State s, const auto&) {
    const auto b = c.bounds();
    auto brush = d.solid_brush(s.disabled ? $4 : $3);
    d.context()->FillRoundedRectangle(
        {{24, 72, b.width - 24, 148}, 12, 12}, brush);
    caption(d, c.name(), 48,
            b.width - 96, 220, 0xffffff, 18);
});
${host('button')}`,
    context:
      'A controls::Button observes Command::enabled and updates its availability. Calling set_name updates the renderer caption, UI Automation name and any set_label_measure sizing together, and invalidates the control. On Windows, click the button or use Space with keyboard focus.',
    preview: ([enabled, ready, done, accent, disabled], step) => {
      const active = enabled === 'true'
      return {
        svg:
          rect(24, 72, 372, 76, active ? accent : disabled, 12) +
          caption(48, 0, 324, 220, active && step ? done : ready, 18, 'white'),
        readout: !active ? 'Disabled · no action' : step ? 'Executed' : 'Ready',
      }
    },
  },
  {
    ...base,
    id: 'observable',
    title: 'Observe a changing value',
    intro: 'Build a counter whose display refreshes only when the stored value changes.',
    fields: [num('Start', 8, 0, 99, ''), num('Add', 2, 0, 20, ''), str('Label', 'Plays'), color('Ink')],
    task: 'Set the increment to zero to keep the counter unchanged on every press.',
    solution: [null, 0],
    result: 'The old and new values compare equal. No change notification is emitted.',
    docs: ['command', 'signal'],
    action: 'Add',
    helpers: text,
    code: `ui::Observable<unsigned> count{$0};
auto button = std::make_shared<ui::Button>(
    $2, [&] { count.set(count.get() + $1); });
auto watch = count.on_change(
    [&](unsigned) { button->invalidate(); });
button->set_renderer([&](ScopedSurfaceDraw& d,
    const ui::Control& c, ui::State, const auto&) {
    auto line = std::wstring(c.name()) + L"  "
        + std::to_wstring(count.get());
    caption(d, line, 32, c.bounds().width - 64,
            c.bounds().height, $3, 32);
});
${host('button')}`,
    context:
      'Observable stores UI-thread state. Keep the Connection returned by on_change alive for as long as you need updates. The observer invalidates the button. The renderer reads the latest value when the tree paints.',
    preview: ([start, add, name, ink], step) => ({
      svg: caption(32, 0, 356, 220, name + '  ' + (+start + step * +add), 32, ink),
      readout: `${+add ? step : 0} change notifications`,
    }),
  },
  {
    ...base,
    id: 'toggle',
    title: 'Paint a switch',
    intro: 'Start a toggle in either state and give its track a different color for each position.',
    fields: [
      choice('Checked', 'false', 'true'),
      str('Name', 'Noise reduction'),
      color('On'),
      color('Off', '#8894ac'),
      num('Font size', 20, 12, 30),
      choice('Drag travel', '26', '0'),
    ],
    task: 'Make the switch start checked with an 18 DIP caption.',
    solution: ['true', null, null, null, 18],
    result: 'The initial state drives both the painted switch and its UI Automation toggle value.',
    action: 'Toggle',
    helpers: switchSkin,
    code: `auto toggle = std::make_shared<ui::Toggle>($1, $0);
toggle->set_drag_travel($5);
ui::StyleTokens palette;
palette.accent = $2;
palette.border = $3;
palette.fontSize = $4;
toggle->set_tokens(palette);
toggle->set_renderer(paintSwitch);

${host('toggle')}`,
    context:
      'Toggle supplies pointer, keyboard and automation behavior. set_drag_travel opts into horizontal drag and flick gestures; paintSwitch reads drag_position() to preview the knob while dragging and commits checked() on release. Pass 0 for click-only behavior.',
    preview: ([checked, name, on, off, size, travel], step) => {
      const active = (checked === 'true') !== (step % 2 === 1)
      return {
        svg: switchRow(0, 220, name, active, on, '#fff', '#202020', +size, off),
        readout:
          (active ? 'checked() = true' : 'checked() = false') +
          (travel === '0' ? ' · click only' : ' · draggable'),
      }
    },
  },
  {
    ...base,
    id: 'style-scope',
    title: 'Share a palette across controls',
    intro:
      'Give two switches a shared theme. Override the second switch to see which palette takes precedence.',
    fields: [
      choice('Override', 'true', 'false'),
      color('Inherited'),
      color('Local', '#a43766'),
      color('Surface', '#eef3ff'),
      color('Ink', '#17213a'),
      str('First', 'Desktop alerts'),
      str('Second', 'Email alerts'),
      choice('First on', 'true', 'false'),
      choice('Second on', 'true', 'false'),
      num('Font size', 18, 12, 30),
    ],
    task: 'Turn the local override off so both controls inherit their accent.',
    solution: ['false'],
    result: 'Both renderers now resolve their tokens from the same parent StyleScope.',
    helpers: switchSkin,
    code: `ui::StyleTokens theme;
theme.accent = $1;
theme.background = $3;
theme.foreground = $4;
theme.fontSize = $9;
auto scope = std::make_shared<ui::StyleScope>(
    theme, ${stack});
auto first = std::make_shared<ui::Toggle>($5, $7);
auto second = std::make_shared<ui::Toggle>($6, $8);
for (auto item : {first, second}) {
    item->set_renderer(paintSwitch);
    item->set_preferred_size({420, 110});
    scope->add(item);
}
if ($0) {
    auto local = theme;
    local.accent = $2;
    second->set_tokens(local);
}
${host('scope')}`,
    context:
      'A control first checks its own tokens, then walks up to the nearest control or StyleScope with tokens. An override replaces the whole set, so this example copies the inherited theme before changing its accent. Pass std::nullopt to resume inheritance, or call StyleTokens::from(app.appearance()) to follow Windows settings.',
    preview: ([override, accent, local, bg, fg, a, b, first, second, size]) => ({
      svg:
        switchRow(0, 110, a, first === 'true', accent, bg, fg, +size) +
        switchRow(110, 110, b, second === 'true', override === 'true' ? local : accent, bg, fg, +size),
      readout: override === 'true' ? 'Inherited · local' : 'Inherited · inherited',
    }),
  },
  {
    ...base,
    id: 'slider',
    title: 'Map a slider to a range',
    intro: 'Change the limits, choose a starting value and simulate the Right arrow key.',
    fields: [
      num('Minimum', 0, 0, 40, ''),
      num('Maximum', 100, 60, 200, ''),
      num('Start', 45, 0, 200, ''),
      num('Arrow step', 5, 1, 20, ''),
      num('Page step', 20, 1, 60, ''),
      color('Fill'),
      color('Track', '#d7e3ff'),
    ],
    task: 'Use a range from 20 to 80 and start at its midpoint.',
    solution: [20, 80, 50],
    result: 'A value of 50 fills half the track. The fraction uses the entire 60-unit range.',
    helpers: alias,
    docs: ['control', 'element-accessibility'],
    action: 'Right arrow',
    code: `constexpr double low = $0, high = $1;
auto slider = std::make_shared<ui::Slider>(
    L"Level", low, high, std::clamp($2.0, low, high),
    $3, $4);
slider->set_renderer([=](ScopedSurfaceDraw& d,
    const ui::Control& c, ui::State, const auto&) {
    auto value = static_cast<const ui::Slider&>(c).value();
    const float w = c.bounds().width;
    const float x = w * float((value - low) / (high - low));
    auto fill = d.solid_brush($5);
    d.context()->DrawLine({0,110}, {w,110}, d.solid_brush($6), 8);
    d.context()->DrawLine({0,110}, {x,110}, fill, 8);
    d.context()->FillEllipse({{x,110}, 12,12}, fill);
});
${host('slider')}`,
    context:
      'Slider uses a horizontal axis by default and maps pointer position across its width. Arrow keys use smallChange and Page Up/Down uses largeChange. Subscribe to on_change for every drag step (state().pressed stays true through release) and on_commit for the settled value after a drag, key or automation edit. For resizable panes, use Splitter.',
    preview: ([min, max, start, arrow, page, fill, track], step) => {
      const value = Math.min(+max, Math.max(+min, +start) + step * +arrow),
        x = (420 * (value - +min)) / (+max - +min)
      return {
        svg: rect(0, 106, 420, 8, track) + rect(0, 106, x, 8, fill) + circle(x, 110, 12, fill),
        readout: `Value ${value} · arrow +${arrow} · page +${page}`,
      }
    },
  },
  {
    ...base,
    id: 'progress',
    title: 'Show progress or a busy state',
    intro:
      'Use a read-only Progress control for a transfer. Show a centered marker while the file size is unknown, then fill the track as bytes arrive.',
    docs: ['progress', 'controls', 'element-accessibility'],
    headers: ['ElementWindow', 'Progress', 'ScopedSurfaceDraw'],
    helpers: alias,
    fields: [
      choice('Size known', 'false', 'true'),
      num('Complete', 40, 0, 100, '%'),
      num('Height', 14, 4, 44),
      color('Fill'),
      color('Track', '#e1eaff'),
    ],
    task: 'Report a known transfer at 75 percent.',
    solution: ['true', 75],
    result: 'The fill covers three quarters of the track. UI Automation reports a read-only value of 75.',
    code: `auto bar = std::make_shared<ui::Progress>(L"Transfer");
if ($0) { bar->set_value($1); }
bar->set_renderer([](ScopedSurfaceDraw& draw,
    const ui::Control& control, ui::State, const auto&) {
    const auto& p = static_cast<const ui::Progress&>(control);
    const auto b = p.bounds();
    const float y = (b.height - $2) / 2;
    const auto value = p.value();
    const float x = value ? 0.f : b.width * 0.4f;
    const float w = b.width * float(value.value_or(20) / 100);
    draw.context()->FillRectangle({0, y, b.width, y + $2},
        draw.solid_brush($4));
    draw.context()->FillRectangle({x, y, x + w, y + $2},
        draw.solid_brush($3));
});
${host('bar')}`,
    context:
      'The default range is 0 to 100. A value of zero means the operation has just started. With std::nullopt the progress is unknown, so the control omits the RangeValue pattern. The short marker is a choice made by this renderer.',
    preview([known, percent, height, fill, track]) {
      const busy = known === 'false'
      const y = (220 - +height) / 2
      return {
        svg:
          rect(0, y, 420, +height, track) +
          rect(busy ? 168 : 0, y, busy ? 84 : (420 * +percent) / 100, +height, fill),
        readout: busy ? 'Busy · no RangeValue' : `RangeValue · ${percent} of 100`,
      }
    },
  },
  {
    ...base,
    id: 'scroll-view',
    title: 'Scroll a stack of switches',
    intro: 'Fit a column of toggles into the window. Scroll past the last row to find the limit.',
    fields: [
      num('Offset', 48, 0, 1200),
      num('Rows', 8, 2, 16, ''),
      num('Height', 64, 40, 80),
      choice('Scrollbar', 'true', 'false'),
      str('Prefix', 'Channel'),
      color('Accent'),
    ],
    task: 'Use five 60 DIP rows and scroll to the exact end of the 220 DIP viewport.',
    solution: [80, 5, 60],
    result: 'The content is 300 DIPs tall. Subtracting the viewport leaves 80 DIPs of travel.',
    helpers: switchSkin,
    action: 'Page down',
    code: `auto stack = std::make_shared<Element>(
    ${stack});
ui::StyleTokens theme;
theme.accent = $5;
theme.fontSize = 16;
for (int i = 1; i <= $1; ++i) {
    auto name = std::wstring($4) + L" " + std::to_wstring(i);
    auto item = std::make_shared<ui::Toggle>(name, i % 2 == 1);
    item->set_preferred_size({420, $2});
    item->set_renderer(paintSwitch);
    stack->add(item);
}
auto view = std::make_shared<ui::ScrollView>(L"Channels");
view->set_tokens(theme);
view->set_content(stack);
view->set_scrollbar($3);
view->set_scroll_offset($0);
${host('view')}`,
    context:
      'ScrollView takes a single content element. The stack supplies its full height and the view clamps the requested double-precision offset during layout. Hiding the scrollbar leaves keyboard and wheel scrolling available. Use set_overlay_renderer to paint viewport-fixed cues above the content and scrollbar, even when the scrollbar is hidden.',
    preview: ([scroll, count, h, show, name, accent], step) => {
      const extent = +count * +h,
        limit = Math.max(0, extent - 220),
        offset = Math.min(limit, +scroll + 220 * step)
      let svg = ''
      for (let i = 0; i < +count; i++)
        svg += switchRow(i * +h - offset, +h, name + ' ' + (i + 1), i % 2 === 0, accent)
      return {
        svg: svg + (show === 'true' ? thumb(offset, extent) : ''),
        readout: `Offset ${offset} / ${limit} DIP`,
      }
    },
  },
]

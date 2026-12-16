import { choice, circle, color, label, num, rect, str, type Lesson } from './model.ts'

// Controls are lookless. Include the sample renderers in each standalone translation unit.
const base = {
  group: 'Controls',
  controls: true,
  headers: ['Controls', 'ElementWindow', 'ScopedSurfaceDraw', 'TextLayout'],
  docs: ['control', 'controls', 'controls-api'],
}
const alias = 'namespace ui = composia::controls;'
const text = `${alias}

void caption(ScopedSurfaceDraw& d, std::wstring_view value, float x, float width,
             float height, unsigned rgb, float size = 16) {
    if (width <= 0 || height <= 0 || value.empty()) { return; }
    TextLayout t(d.text_factory().get(), value, size);
    t.resize(width, height);
    auto* layout = t.layout().get();
    THROW_IF_FAILED(layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
    THROW_IF_FAILED(layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
    auto* dc = d.context().get();
    auto brush = d.solid_brush(rgb);
    dc->PushAxisAlignedClip({x, 0, x + width, height}, D2D1_ANTIALIAS_MODE_ALIASED);
    dc->DrawTextLayout({x, 0}, layout, brush);
    dc->PopAxisAlignedClip();
}`
const host = (root: string) => `ElementWindow window{app, L"Composia", 420, 220, ${root}};
window.elements().set_background(0xffffff);`

const switchSkin = `${text}

void paintSwitch(ScopedSurfaceDraw& d, const ui::Control& c, ui::State state,
                 const ui::StyleTokens& t) {
    const auto b = c.bounds();
    const float x = b.width - 64, y = b.height / 2;
    d.context()->FillRectangle({0, 0, b.width, b.height}, d.solid_brush(t.background));
    caption(d, c.name(), 32, x - 76, b.height, t.foreground, t.fontSize);
    d.context()->FillRoundedRectangle({{x - 28, y - 15, x + 28, y + 15}, 15, 15},
        d.solid_brush(state.checked ? t.accent : t.border));
    d.context()->FillEllipse({{x + (state.checked ? 13.f : -13.f), y}, 11, 11},
        d.solid_brush(0xffffff));
    if (state.focusVisible) {
        d.context()->DrawRectangle({2, 2, b.width - 2, b.height - 2}, d.solid_brush(t.focus));
    }
}`
// Match the native single-line DirectWrite box for long user-supplied captions.
function caption(x: number, y: number, w: number, h: number, name: string, size: number, fill: string) {
  return `<svg x="${x}" y="${y}" width="${w}" height="${h}" overflow="hidden">${label(0, h / 2, name, size, fill, 'start')}</svg>`
}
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
const stack = 'ElementLayout{ElementLayout::Kind::stack}'
const lists = { ...base, group: 'Lists & pickers', docs: ['list', 'lists'] }
const rows = `${text}

void paintRow(ScopedSurfaceDraw& d, std::size_t, std::wstring_view name,
              layout::Size size, ui::State state, const ui::StyleTokens& t) {
    const unsigned fill = state.selected ? t.accent : state.hovered ? t.hover : t.background;
    d.context()->FillRectangle({0, 0, size.width, size.height}, d.solid_brush(fill));
    caption(d, name, 24, size.width - 48, size.height,
            state.selected ? t.accentForeground : t.foreground, t.fontSize);
}`
const row = (y: number, h: number, name: string, selected: boolean, accent: string) =>
  rect(0, y, 420, h, selected ? accent : '#fff') +
  caption(24, y, 372, h, name, 16, selected ? 'white' : '#202020')
const thumb = (offset: number, extent: number) => {
  if (extent <= 220) return ''
  const height = Math.max(24, (216 * 220) / extent)
  return rect(416, 2 + ((216 - height) * offset) / (extent - 220), 2, height, '#20202066', 1)
}
const picker = `${rows}

void paintTrigger(ScopedSurfaceDraw& d, const ui::Control& c, ui::State,
                  const ui::StyleTokens& t) {
    const auto& field = static_cast<const ui::Picker&>(c);
    const auto b = c.bounds();
    d.context()->FillRectangle({0, 0, b.width, b.height}, d.solid_brush(0xeaf0ff));
    caption(d, field.selected_text().empty() ? c.name() : field.selected_text(),
            24, b.width - 80, b.height, t.foreground);
    const float dy = field.expanded() ? -3.f : 3.f;
    const float x = b.width - 32, y = b.height / 2;
    auto brush = d.solid_brush(t.accent);
    d.context()->DrawLine({x - 6, y - dy}, {x, y + dy}, brush, 2);
    d.context()->DrawLine({x, y + dy}, {x + 6, y - dy}, brush, 2);
}`
function trigger(name: string, open: boolean, accent: string) {
  return (
    rect(0, 0, 420, 56, '#eaf0ff') +
    caption(24, 0, 340, 56, name, 16, '#202020') +
    `<path d="${open ? 'M382 31l6-6 6 6' : 'M382 25l6 6 6-6'}" fill="none" stroke="${accent}" stroke-width="2"/>`
  )
}
const pickerHost = `ui::StyleTokens theme;
theme.accent = $4;
theme.fontSize = 16;
field->set_tokens(theme);
field->set_popup_tokens(theme);
field->set_renderer(paintTrigger);
field->set_row_renderer(paintRow);
field->set_preferred_size({420, 56});
auto panel = std::make_shared<Element>(${stack});
panel->add(field);
auto root = std::make_shared<ui::PopupHost>(panel);
${host('root')}`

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
    code: `bool sent = false;
std::shared_ptr<ui::Button> button;
auto send = std::make_shared<ui::Command>([&] {
    sent = true;
    button->invalidate();
});
send->enabled.set($0);

button = std::make_shared<ui::Button>($1, send);
button->set_renderer([&](ScopedSurfaceDraw& d,
    const ui::Control& c, ui::State s, const auto&) {
    const auto b = c.bounds();
    auto brush = d.solid_brush(s.disabled ? $4 : $3);
    d.context()->FillRoundedRectangle(
        {{24, 72, b.width - 24, 148}, 12, 12}, brush);
    caption(d, sent ? $2 : c.name(), 48,
            b.width - 96, 220, 0xffffff, 18);
});
${host('button')}`,
    context:
      'A controls::Button observes Command::enabled and updates its availability. Activation sets sent. The command invalidates the button, and its renderer reads the latest flag. On Windows, click the button or use Space with keyboard focus.',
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
    ],
    task: 'Make the switch start checked with an 18 DIP caption.',
    solution: ['true', null, null, null, 18],
    result: 'The initial state drives both the painted switch and its UI Automation toggle value.',
    action: 'Toggle',
    helpers: switchSkin,
    code: `auto toggle = std::make_shared<ui::Toggle>($1, $0);
ui::StyleTokens palette;
palette.accent = $2;
palette.border = $3;
palette.fontSize = $4;
toggle->set_tokens(palette);
toggle->set_renderer(paintSwitch);

${host('toggle')}`,
    context:
      'Toggle supplies pointer, keyboard and automation behavior. The paintSwitch renderer in the full code reads State::checked to choose the track brush and move the knob. On Windows you can also call set_checked and subscribe with on_change.',
    preview: ([checked, name, on, off, size], step) => {
      const active = (checked === 'true') !== (step % 2 === 1)
      return {
        svg: switchRow(0, 220, name, active, on, '#fff', '#202020', +size, off),
        readout: active ? 'checked() = true' : 'checked() = false',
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
      'A control first checks its own tokens, then walks up to the nearest control or StyleScope with tokens. An override replaces the whole set, so this example copies the inherited theme before changing its accent. Pass std::nullopt to resume inheritance.',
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
      'Slider uses a horizontal axis by default. The control maps pointer position across its entire width. Arrow keys use smallChange and Page Up or Page Down uses largeChange. Clamp the initial value before constructing the accessible range.',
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
      'ScrollView takes a single content element. The stack supplies its full height and the view clamps the requested offset during layout. Hiding the scrollbar leaves keyboard and wheel scrolling available. Page Down advances by one viewport when the view has focus.',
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
  {
    ...lists,
    id: 'multi-select',
    title: 'Add to a selection',
    intro: 'Compare replacing a selection with adding an item to it. The two row indices start at zero.',
    fields: [
      choice('Action', 'select', 'add', 'remove'),
      num('First', 0, 0, 3, ''),
      num('Next', 2, 0, 3, ''),
      color('Highlight'),
      str('Row 0', 'Vocals'),
      str('Row 1', 'Bass'),
      str('Row 2', 'Drums'),
      str('Row 3', 'Guitar'),
    ],
    task: 'Keep row zero selected and add row three.',
    solution: ['add', 0, 3],
    result: 'Rows zero and three are selected. Row three is current, so keyboard navigation starts there.',
    helpers: rows,
    code: `auto items = ui::Items::strings({$4, $5, $6, $7});
auto list = std::make_shared<ui::List>(
    L"Tracks", items, 55, 220, ui::ListRole::list,
    ui::ListSelection::multiple);
ui::StyleTokens theme;
theme.accent = $3;
theme.fontSize = 16;
list->set_tokens(theme);
list->set_row_renderer(paintRow);
list->select($1);
list->select($2, SelectionAction::$0);

${host('list')}`,
    context:
      'The first select establishes an exclusive selection. The second call selects, adds or removes a row according to SelectionAction. Read selected_rows() for the full ordered set. The selected() shorthand returns only its first entry.',
    preview: ([action, first, next, accent, ...names]) => {
      const picked = new Set([first])
      if (action === 'select') picked.clear()
      if (action === 'remove') picked.delete(next)
      else picked.add(next)
      return {
        svg: names.map((name, i) => row(i * 55, 55, name, picked.has(String(i)), accent)).join(''),
        readout: 'selected_rows() = [' + Array.from(picked).sort().join(', ') + ']',
      }
    },
  },
  {
    ...lists,
    id: 'virtual-list',
    title: 'Browse a large list',
    intro: 'Generate labels on demand and move a 220 DIP viewport through thousands of rows.',
    fields: [
      num('Rows', 10000, 20, 100000, ''),
      num('Height', 40, 24, 64),
      num('Scroll', 25, 0, 100, '%'),
      str('Prefix', 'Recording'),
      choice('Scrollbar', 'true', 'false'),
    ],
    task: 'Show exactly five complete rows at the very end of a 100,000-row model.',
    solution: [100000, 44, 100],
    result: 'The last five rows fit exactly. visible_rows().end is 100000, one past the final index.',
    helpers: rows,
    code: `ui::Items items;
items.count = $0;
items.label = [](std::size_t i) {
    return std::wstring($3) + L" " + std::to_wstring(i);
};
constexpr float height = $1;
auto list = std::make_shared<ui::List>(
    L"Library", items, height, 220);
ui::StyleTokens theme;
theme.fontSize = 16;
list->set_tokens(theme);
list->set_row_renderer(paintRow);
list->set_scrollbar($4);
const float limit = float(items.count) * height - 220;
list->set_scroll_offset(float(std::round(double(limit) * $2 / 100.0)));
${host('list')}`,
    context:
      'Items::label is an indexed callback. A uniform height lets List find the visible range from scroll position alone. That range includes partial rows and excludes its end index. The list can also retain a current or selected row outside the viewport.',
    preview: ([count, h, scroll, prefix, show]) => {
      const extent = +count * +h,
        offset = Math.round(((extent - 220) * +scroll) / 100)
      const first = Math.floor(offset / +h),
        end = Math.ceil((offset + 220) / +h)
      let svg = ''
      for (let i = first; i < end; i++) svg += row(i * +h - offset, +h, prefix + ' ' + i, false, '')
      return {
        svg: svg + (show === 'true' ? thumb(offset, extent) : ''),
        readout: `visible_rows() = [${first}, ${end})`,
      }
    },
  },
  {
    ...lists,
    id: 'tree-list',
    title: 'Expand a branch',
    intro: 'Represent a folder as a flat list. Rebuild the model when the user opens or folds the folder.',
    fields: [
      choice('Expanded', 'false', 'true'),
      str('Folder', 'Sessions'),
      str('First', 'Live take'),
      str('Second', 'Studio mix'),
      num('Height', 52, 30, 72),
      color('Accent'),
    ],
    task: 'Expand the folder at launch and use 60 DIP rows.',
    solution: ['true', null, null, null, 60],
    result: 'The open model has one parent and two children. Replacing the items keeps the parent selected.',
    action: 'Open / fold',
    helpers: rows,
    code: `auto model = [](bool open) {
    std::vector<std::wstring> names{
        std::wstring(open ? L"-  " : L"+  ") + $1};
    if (open) {
        names.push_back(std::wstring(L"      ") + $2);
        names.push_back(std::wstring(L"      ") + $3);
    }
    auto items = ui::Items::strings(std::move(names));
    items.level = [](std::size_t i) { return i ? 1u : 0u; };
    items.expanded = [open](std::size_t i) -> std::optional<bool> {
        if (i) { return std::nullopt; }
        return open;
    };
    return items;
};
auto list = std::make_shared<ui::List>(
    L"Folders", model($0), $4, 220);
list->select(0);
auto expand = list->on_expand([&](std::size_t i, bool open) {
    list->replace_items(model(open), i);
});
ui::StyleTokens theme;
theme.accent = $5;
theme.fontSize = 16;
list->set_tokens(theme);
list->set_row_renderer(paintRow);
${host('list')}`,
    context:
      'Items::level supplies depth. Items::expanded returns nullopt for a leaf and a boolean for a branch. Focus the selected folder on Windows and press Right or Left. The list requests expansion, and the owner rebuilds the rows through replace_items.',
    preview: ([initial, folder, a, b, h, accent], step) => {
      const open = (initial === 'true') !== (step % 2 === 1)
      const children =
        label(50, +h * 1.5, a, 16, '#202020', 'start') + label(50, +h * 2.5, b, 16, '#202020', 'start')
      return {
        svg: row(0, +h, (open ? '- ' : '+ ') + folder, true, accent) + (open ? children : ''),
        readout: open ? 'Expanded · 3 rows' : 'Folded · 1 row',
      }
    },
  },
  {
    ...lists,
    id: 'dropdown',
    title: 'Choose a dropdown value',
    intro: 'Choose the initial output, then open the dropdown to see how the popup highlights that row.',
    fields: [
      num('Selected', 0, 0, 2, ''),
      str('Row 0', 'Headphones'),
      str('Row 1', 'Speakers'),
      str('Row 2', 'HDMI output'),
      color('Highlight'),
      num('Row height', 44, 28, 54),
    ],
    task: 'Start on the third output with 50 DIP rows.',
    solution: [2, null, null, null, null, 50],
    result: 'The trigger displays the third label. All three rows fit in a 150 DIP popup.',
    action: 'Open / close',
    helpers: picker,
    docs: ['picker', 'lists', 'popup-window'],
    code: `auto items = ui::Items::strings({$1, $2, $3});
auto field = std::make_shared<ui::Dropdown>(
    L"Output", items, $5, 164);
field->set_selected($0);
${pickerHost}`,
    context:
      'PopupHost keeps the list inside the same window. The trigger retains keyboard focus while the user navigates. Open it with F4 on Windows, then choose another row. The renderer reads selected_text() and the picker signals value changes through on_selection.',
    preview: ([index, a, b, c, accent, h], step) => {
      const open = step % 2 === 1,
        names = [a, b, c],
        value = names[+index]
      const popup = names.map((name, i) => row(56 + i * +h, +h, name, i === +index, accent)).join('')
      return {
        svg: trigger(value || 'Output', open, accent) + (open ? popup : ''),
        readout: `Row ${index} · ${open ? 'expanded' : 'closed'}`,
      }
    },
  },
  {
    ...lists,
    id: 'menu',
    title: 'Separate groups in a menu',
    intro:
      'Open a menu and place a separator between its actions. Compare the line with a normal selectable row.',
    fields: [
      num('Separator', 1, 1, 2, ''),
      str('Action 1', 'Import audio'),
      str('Action 2', 'Export mix'),
      str('Action 3', 'Close project'),
      color('Highlight'),
      str('Trigger', 'File'),
      num('Row height', 40, 28, 50),
    ],
    task: 'Move the separator after the second action and use 48 DIP rows.',
    solution: [2, null, null, null, null, null, 48],
    result: 'Two actions sit above the separator and one below. The line takes nine DIPs of its own.',
    action: 'Open / close',
    helpers: picker,
    docs: ['picker', 'list', 'lists'],
    code: `std::vector<std::wstring> labels{$1, $2, $3};
labels.insert(labels.begin() + $0, std::wstring{});
auto items = ui::Items::strings(std::move(labels));
items.separator = [](std::size_t i) { return i == $0; };
auto field = std::make_shared<ui::Menu>(
    $5, items, $6, 164);
${pickerHost}`,
    context:
      'A separator occupies a row index, but the keyboard skips it. The built-in separator renderer uses the border color and padding. On Windows, choosing an action updates the trigger caption in this example. Connect on_selection to handle the choice, including repeat choices.',
    preview: ([index, a, b, c, accent, name, h], step) => {
      const open = step % 2 === 1
      const popup =
        [a, b, c].map((s, i) => row(56 + i * +h + (i >= +index ? 9 : 0), +h, s, i === 0, accent)).join('') +
        rect(6, 60 + +h * +index, 408, 1, '#8a8a8a')
      return {
        svg: trigger(name, open, accent) + (open ? popup : ''),
        readout: `3 actions · ${3 * +h + 9} DIP menu`,
      }
    },
  },
]

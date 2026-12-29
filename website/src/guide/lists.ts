import { choice, color, label, num, rect, str, type Lesson } from './model.ts'
import { base, caption, host, stack, text, thumb } from './control-renderers.ts'

const listBase = { ...base, group: 'Lists & pickers', docs: ['list', 'lists'] }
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

export const lists: Lesson[] = [
  {
    ...listBase,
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
      'The first select establishes an exclusive selection. The second call selects, adds or removes a row according to SelectionAction. Read selected_rows() for the full ordered set; selected() returns only its first entry. Pass a second callback to set_row_renderer to draw focus cues above opaque Items::content, or use RadioGroup for small fixed single-choice groups.',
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
    ...listBase,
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
const double limit = double(items.count) * height - 220;
list->set_scroll_offset(std::round(limit * $2 / 100.0));
${host('list')}`,
    context:
      'Items::label is an indexed callback, and scroll offsets use double precision so long lists stay exact. A uniform height lets List find the visible range from scroll position alone. Call set_default_row_height to resize all uniform rows at once (such as on a text-scale change) while keeping the first visible row in place.',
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
    ...listBase,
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
      'Items::level supplies depth. Items::expanded returns nullopt for a leaf and a boolean for a branch. Focus the selected folder on Windows and press Right or Left; the owner rebuilds the rows through replace_items. Call Element::position_in_set() to read a tree row’s sibling position and set size, which List computes lazily.',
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
    ...listBase,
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
      'Press F4 to open the list. PopupHost keeps it inside the window. Without a host it opens in a PopupWindow that can extend past the owner. This example caps the rows at 164 DIPs in total. Use set_popup_presentation to add padding or align the opening selection with the trigger.',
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
    ...listBase,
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
      'A separator occupies a row index, but the keyboard skips it. Choosing an action raises on_selection, including repeat choices; set Items::staysOpen to toggle an option in place. For a standalone popup menu anchored to a button or context request, use ContextMenu::show_below and set_measure.',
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

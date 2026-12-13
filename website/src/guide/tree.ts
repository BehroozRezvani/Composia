import { choice, color, label, num, rect, str, type Lesson } from './model.ts'

// Each standalone program gets its own copy of the leaf used by its container.
const swatches = {
  group: 'Element trees',
  headers: ['ElementWindow', 'ScopedSurfaceDraw'],
  helpers: `class Swatch final : public Element {
public:
    explicit Swatch(unsigned rgb) : rgb_(rgb) {}

private:
    unsigned rgb_;
    void paint(ScopedSurfaceDraw& draw) override {
        draw.context()->FillRectangle(
            {0, 0, bounds().width, bounds().height},
            draw.solid_brush(rgb_));
    }
};`,
}

const host = `ElementWindow window{app, L"Composia", 420, 220, root};
window.elements().set_background(0xFFFFFF);`

function aligned(space: number, align: string) {
  return align === 'center' ? space / 2 : align === 'end' ? space : 0
}

export const tree: Lesson[] = [
  {
    ...swatches,
    id: 'align',
    title: 'Align a stack of elements',
    intro:
      'Arrange a pair of swatches in a column. Move the group vertically and the individual swatches horizontally.',
    docs: ['element', 'element-window', 'layout'],
    task: 'Center the pair on both axes without stretching either swatch.',
    result: 'The stack centers the group along its main axis and each swatch across it.',
    solution: ['center', 'center'],
    fields: [
      choice('Main axis', 'start', 'center', 'end'),
      choice('Cross axis', 'stretch', 'start', 'center', 'end'),
      num('Padding', 20, 0, 32),
      num('Gap', 12, 0, 28),
      num('Width', 224, 80, 350),
      num('Height', 48, 16, 64),
      color('First'),
      color('Second', '#8cb0ff'),
    ],
    code: `ElementLayout column{ElementLayout::Kind::stack};
column.mainAlign = layout::Align::$0;
column.crossAlign = layout::Align::$1;
column.padding = layout::Insets::all($2);
column.gap = $3;
auto root = std::make_shared<Element>(column);
for (unsigned rgb : {$6u, $7u}) {
    auto tile = std::make_shared<Swatch>(rgb);
    tile->set_preferred_size({$4, $5});
    root->add(tile);
}
${host}`,
    context:
      'ElementWindow gives the root the whole client area. A vertical stack measures the children before arranging them. With stretch, their preferred width gives way to the available width inside the padding. Resize the Windows app to see alignment adapt.',
    preview(v) {
      const [main, cross] = v
      const [, , p, gap, w, h] = v.map(Number)
      const width = cross === 'stretch' ? 420 - 2 * p : w
      const x = p + aligned(420 - 2 * p - width, cross)
      const y = p + aligned(220 - 2 * p - 2 * h - gap, main)
      return {
        svg: rect(x, y, width, h, v[6]) + rect(x, y + h + gap, width, h, v[7]),
        readout: `First swatch at (${x}, ${y}) · ${width} × ${h} DIP`,
      }
    },
  },
  {
    ...swatches,
    id: 'flex',
    title: 'Share space with flex weights',
    intro:
      'Give two elements the same starting width. Decide how they split the space left over after the gap.',
    docs: ['elements', 'element'],
    task: 'Start both widths at zero with a 20 DIP gap. Give the first tile a weight of 3 and the second a weight of 1.',
    result: 'The first tile takes 300 DIPs and the second takes 100. The gap accounts for the remaining 20.',
    solution: [0, 20, 3, 1],
    fields: [
      num('Base width', 64, 0, 280),
      num('Gap', 12, 0, 40),
      num('Left weight', 1, 0, 6, ''),
      num('Right weight', 2, 0, 6, ''),
      color('Left'),
      color('Right', '#96baff'),
    ],
    code: `ElementLayout row{ElementLayout::Kind::flex,
    layout::Axis::horizontal, $1};
auto root = std::make_shared<Element>(row);
auto add = [&](unsigned rgb, float weight) {
    auto tile = std::make_shared<Swatch>(rgb);
    tile->set_preferred_size({$0, 0});
    tile->set_flex_grow(weight);
    root->add(tile);
};
add($4, $2);
add($5, $3);
${host}`,
    context:
      'Flex distributes extra length in proportion to the grow weights. Both weights at zero leave extra space at the end. If the preferred widths exceed the room available, Composia shrinks them in proportion to their original widths, regardless of weight.',
    preview(v) {
      const [base, gap, a, b] = v.map(Number)
      const free = 420 - gap - 2 * base
      const width = (weight: number) =>
        free < 0 ? (420 - gap) / 2 : base + (a + b ? (free * weight) / (a + b) : 0)
      const left = width(a)
      const right = width(b)
      return {
        svg: rect(0, 0, left, 220, v[4]) + rect(left + gap, 0, right, 220, v[5]),
        readout: `Widths · ${+left.toFixed(1)} / ${+right.toFixed(1)} DIP`,
      }
    },
  },
  {
    ...swatches,
    id: 'grid',
    title: 'Fill an equal-column grid',
    intro:
      'Flow tiles from left to right, then down. Make the first tile taller and see which siblings follow it.',
    docs: ['element', 'elements'],
    task: 'Make two rows of four. Set the first tile to 100 DIPs tall, the others to 80 and the gap to 10.',
    result: 'All four tiles in the first row are 100 DIPs tall. The second row starts at y = 110.',
    solution: [4, 8, 100, 80, 10],
    fields: [
      num('Columns', 3, 1, 6, ''),
      num('Tiles', 9, 1, 18, ''),
      num('First height', 76, 16, 128),
      num('Other height', 54, 16, 100),
      num('Gap', 12, 0, 24),
      color('First'),
      color('Other', '#acc4ff'),
    ],
    code: `ElementLayout grid{ElementLayout::Kind::grid};
grid.columns = $0;
grid.gap = $4;
auto root = std::make_shared<Element>(grid);
for (int i = 0; i < $1; ++i) {
    auto tile = std::make_shared<Swatch>(
        i == 0 ? $5 : $6);
    float height = i == 0 ? $2.0f : $3.0f;
    tile->set_preferred_size({0, height});
    root->add(tile);
}
${host}`,
    context:
      'Each row takes the height of its tallest child. Gaps apply in both directions. Even a partially filled row uses the same column width. The window clips any rows that extend past the bottom. Use a scroll parent to reach them.',
    preview(v) {
      const [cols, count, first, height, gap] = v.map(Number)
      const width = (420 - gap * (cols - 1)) / cols
      const firstRow = count === 1 || cols === 1 ? first : Math.max(first, height)
      let svg = ''
      for (let i = 0; i < count; ++i) {
        const row = Math.floor(i / cols)
        const y = row ? firstRow + gap + (row - 1) * (height + gap) : 0
        svg += rect((i % cols) * (width + gap), y, width, row ? height : firstRow, i ? v[6] : v[5])
      }
      return { svg, readout: `${Math.ceil(count / cols)} rows · Column width ${+width.toFixed(1)} DIP` }
    },
  },
  {
    ...swatches,
    id: 'canvas',
    title: 'Clip and layer a canvas',
    intro:
      'Slide a foreground square across a second one. Change its visible width while keeping its layout bounds intact.',
    docs: ['element', 'elements'],
    task: 'Set the moving square’s X to 160 and clip it to 80 DIPs. Give it a z-index of −1.',
    result:
      'The earlier layer covers the moving square wherever they overlap. The clip still applies in local coordinates.',
    solution: [160, 80, -1],
    fields: [
      num('X', 190, 0, 400),
      num('Clip width', 140, 0, 160),
      num('Z-index', 1, -2, 2, ''),
      num('Y', 48, 0, 200),
      num('Base X', 72, 0, 260),
      num('Base Y', 12, 0, 60),
      color('Moving'),
      color('Base', '#a6c5ff'),
    ],
    code: `auto root = std::make_shared<Element>(
    ElementLayout{ElementLayout::Kind::canvas});
auto base = std::make_shared<Swatch>($7);
auto tile = std::make_shared<Swatch>($6);
base->set_preferred_size({160, 160});
base->set_offset({$4, $5});
tile->set_preferred_size({160, 160});
tile->set_offset({$0, $3});
tile->set_clip(layout::Rect{0, 0, $1, 160});
tile->set_z_index($2);
root->add(base);
root->add(tile);
${host}`,
    context:
      'Canvas children keep their measured size. Their offsets locate them in parent DIPs. A local clip limits drawing and pointer hits without changing those measurements. Higher z-indices paint later. At equal indices the last child added paints on top.',
    preview(v) {
      const [x, clip, z, y, bx, by] = v.map(Number)
      const base = rect(bx, by, 160, 160, v[7])
      const tile = rect(x, y, clip, 160, v[6])
      return {
        svg: z < 0 ? tile + base : base + tile,
        readout: `Bounds 160 × 160 · Local clip ${clip} × 160 DIP`,
      }
    },
  },
  {
    ...swatches,
    id: 'scroll',
    title: 'Scroll a stack through a viewport',
    intro:
      'Move a column of alternating rows behind a fixed viewport. Ask for more travel than the content allows.',
    docs: ['element', 'elements', 'input'],
    task: 'Request an offset of 500 DIPs for six 60 DIP rows with 8 DIP gaps.',
    result:
      'The stack measures 400 DIPs. The 220 DIP viewport clamps the offset to 180, revealing the last row.',
    solution: [500, 6, 60, 8],
    fields: [
      num('Offset', 24, 0, 900),
      num('Rows', 8, 1, 10, ''),
      num('Row height', 52, 18, 90),
      num('Gap', 6, 0, 12),
      color('Odd rows'),
      color('Even rows', '#b4ccff'),
    ],
    code: `auto root = std::make_shared<Element>(
    ElementLayout{ElementLayout::Kind::scroll});
ElementLayout stack{ElementLayout::Kind::stack};
stack.gap = $3;
auto list = std::make_shared<Element>(stack);
for (int i = 0; i < $1; ++i) {
    auto row = std::make_shared<Swatch>(
        i % 2 == 0 ? $4 : $5);
    row->set_preferred_size({0, $2});
    list->add(row);
}
root->add(list);
root->set_scroll_offset($0);
${host}`,
    context:
      'A scroll element takes a single child and measures it without a limit along its scrolling axis. Layout clamps the offset between zero and the excess height. The Windows app also handles wheel input through ElementTree. The preview shows the initial offset.',
    preview(v) {
      const [requested, count, height, gap] = v.map(Number)
      const limit = Math.max(0, count * (height + gap) - gap - 220)
      const offset = Math.min(requested, limit)
      let svg = ''
      for (let i = 0; i < count; ++i) svg += rect(0, i * (height + gap) - offset, 420, height, v[4 + (i % 2)])
      return { svg, readout: `Offset ${offset} / ${limit} DIP · Requested ${requested}` }
    },
  },
  {
    id: 'pointer',
    group: 'Input & hosting',
    title: 'Route a pointer press',
    intro:
      'Place a test press in viewport coordinates. The target changes color only when the point lands inside its bounds.',
    docs: ['input', 'element', 'element-window'],
    headers: ['ElementWindow', 'ScopedSurfaceDraw'],
    task: 'Put the left edge at x = 100, the width at 200 and the press at (300, 110).',
    result:
      'The press misses. A rectangle includes its left and top edges but excludes its right and bottom edges.',
    solution: [100, 200, 300, 110],
    fields: [
      num('Left', 80, 0, 180),
      num('Width', 220, 40, 240),
      num('Press X', 318, 0, 419),
      num('Press Y', 76, 0, 219),
      color('Idle', '#b3caff'),
      color('Pressed'),
    ],
    code: `class Target final : public Element {
    bool active{};
    bool on_pointer(const PointerEvent& e) override {
        if (e.kind != PointerEvent::Kind::down)
            return false;
        active = !active;
        invalidate();
        return true;
    }
    void paint(ScopedSurfaceDraw& draw) override {
        draw.context()->FillRectangle(
            {0, 0, bounds().width, bounds().height},
            draw.solid_brush(active ? $5 : $4));
    }
};
auto root = std::make_shared<Element>(
    ElementLayout{ElementLayout::Kind::canvas});
auto tile = std::make_shared<Target>();
tile->set_preferred_size({$1, 140});
tile->set_offset({$0, 40});
tile->set_cursor(Cursor::hand);
root->add(tile);
${host}
auto& tree = window.elements();
tree.set_viewport({420, 220});
tree.pointer({PointerEvent::Kind::down,
    {$2, $3}, PointerEvent::Button::left});`,
    context:
      'ElementTree hit-tests the synthetic press after layout. Each recipient sees a local position. Returning true stops the event from bubbling up. The crosshair marks the test point only in the preview. Click the tile in the Windows app to toggle it again.',
    preview(v) {
      const [left, width, x, y] = v.map(Number)
      const hit = x >= left && x < left + width && y >= 40 && y < 180
      const marker = `M${x - 10} ${y}h20 M${x} ${y - 10}v20`
      return {
        svg:
          rect(left, 40, width, 140, hit ? v[5] : v[4]) +
          `<path d="${marker}" stroke="white" stroke-width="5"/><path d="${marker}" stroke="#192440" stroke-width="2"/>`,
        readout: hit ? `Hit · Local position (${x - left}, ${y - 40})` : 'Miss · Press reaches the canvas',
      }
    },
  },
  {
    ...swatches,
    id: 'range-value',
    group: 'Input & hosting',
    title: 'Expose progress to UI Automation',
    intro:
      'Connect the filled width of a progress bar to its accessible value. Inspect the name and help text in the preview readout.',
    docs: ['element-accessibility', 'accessibility', 'element'],
    headers: [...swatches.headers, 'ElementAccessibility'],
    task: 'Set the name to Download and the value to 75 percent.',
    result: 'The visible bar and its read-only RangeValue now both report three quarters complete.',
    solution: ['Download', 75],
    fields: [
      str('Name', 'Upload'),
      num('Progress', 42, 0, 100, '%'),
      str('Tooltip', 'Files transferred'),
      num('Height', 32, 8, 100),
      color('Fill'),
      color('Track', '#dce6ff'),
    ],
    code: `auto root = std::make_shared<Element>(
    ElementLayout{ElementLayout::Kind::canvas});
auto track = std::make_shared<Swatch>($5);
track->set_preferred_size({360, $3});
track->set_offset({30, 110 - $3 / 2.0f});
track->set_tooltip($2);
constexpr double progress = $1;
ElementAccessibility info;
info.name = $0;
info.controlType = UIA_ProgressBarControlTypeId;
info.value = ElementAccessibility::RangeValue{
    progress, 0, 100};
track->set_accessibility(std::move(info));
auto fill = std::make_shared<Swatch>($4);
fill->set_clip(layout::Rect{
    0, 0, 360.0f * float(progress) / 100, $3});
track->add(fill);
root->add(track);
${host}`,
    context:
      'The track owns one UI Automation description. Its decorative child needs none. Leaving the RangeValue setter empty makes the value read-only. The tooltip supplies help text when the description omits it. For live updates, change the clip and call set_accessible_value on the track.',
    preview(v) {
      const height = Number(v[3])
      const y = 110 - height / 2
      return {
        svg: rect(30, y, 360, height, v[5]) + rect(30, y, (360 * Number(v[1])) / 100, height, v[4]),
        readout: `${v[0]} · ${v[1]}% · ${v[2]}`,
      }
    },
  },
  {
    id: 'hosted-visual',
    group: 'Input & hosting',
    title: 'Fit a sprite to a retained slot',
    intro:
      'Place a Composition sprite over a painted track. Resize its slot and let the sprite follow it proportionally.',
    docs: ['hosted-visual', 'element-window', 'animation-helpers'],
    headers: [...swatches.headers, 'HostedVisual', 'AnimationHelpers'],
    helpers:
      swatches.helpers +
      `

winrt::Windows::UI::Color opaque(unsigned rgb) {
    return {255, static_cast<unsigned char>(rgb >> 16),
        static_cast<unsigned char>(rgb >> 8),
        static_cast<unsigned char>(rgb)};
}`,
    task: 'Use a 320 DIP slot and set the sprite to 25 percent of its width.',
    result: 'The sprite fills 80 DIPs of its parent. The remaining 240 DIPs show the painted track.',
    solution: [320, 25],
    fields: [
      num('Slot width', 360, 80, 420),
      num('Relative X', 65, 0, 125, '%'),
      num('Slot height', 70, 12, 200),
      color('Sprite'),
      color('Track', '#c4d6ff'),
    ],
    code: `auto root = std::make_shared<Element>(
    ElementLayout{ElementLayout::Kind::canvas});
auto track = std::make_shared<Swatch>($4);
track->set_preferred_size({$0, $2});
track->set_offset({
    (420 - $0) / 2.0f, (220 - $2) / 2.0f});
auto sprite = animations::sprite(
    app.compositor(), {0, 0}, opaque($3));
sprite.RelativeSizeAdjustment({$1 / 100.0f, 1});
track->add(std::make_shared<HostedVisual>(sprite));
root->add(track);
${host}`,
    context:
      'HostedVisual takes a visual with no parent. Its container follows the element’s size, position and clip. The sprite starts at zero absolute size and adds a fraction of the container size on each axis. Try more than 100 percent to see clipping. Pointer events pass through the visual.',
    preview(v) {
      const [width, percent, height] = v.map(Number)
      const x = (420 - width) / 2
      const y = (220 - height) / 2
      const drawn = (width * percent) / 100
      const visible = Math.min(width, drawn)
      return {
        svg: rect(x, y, width, height, v[4]) + rect(x, y, visible, height, v[3]),
        readout: `Sprite ${drawn} DIP · Visible ${visible} DIP`,
      }
    },
  },
  {
    id: 'hosted-window',
    group: 'Input & hosting',
    title: 'Host a native edit field',
    intro:
      'Let a retained stack position a Win32 EDIT control. Change the stack alignment and disable the hosted child through its slot.',
    docs: ['hosted-window', 'native-control', 'text-input'],
    headers: ['ElementWindow', 'HostedWindow', 'NativeControl'],
    task: 'Move the field to the bottom of the stack and set enabled to false.',
    result:
      'The stack places the field above its bottom padding. The hosted HWND follows the slot’s disabled state.',
    solution: ['end', 'false'],
    fields: [
      choice('Alignment', 'center', 'start', 'end'),
      choice('Enabled', 'true', 'false'),
      str('Initial text', 'Search files'),
      num('Padding', 28, 0, 80),
      num('Height', 36, 32, 56),
      num('Font size', 11, 8, 14, 'pt'),
    ],
    code: `ElementLayout stack{ElementLayout::Kind::stack};
stack.mainAlign = layout::Align::$0;
stack.padding = layout::Insets::all($3);
auto root = std::make_shared<Element>(stack);
${host}
NativeControl edit{window, L"EDIT",
    WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, $2};
edit.set_font(L"Segoe UI", $5);
auto slot = std::make_shared<HostedWindow>(
    edit.hwnd());
slot->set_preferred_size({0, $4});
slot->set_enabled($1);
root->add(slot);`,
    context:
      'Create the ElementWindow first so the native child has the correct parent. HostedWindow places the HWND over its slot, applies ancestor clips and integrates keyboard traversal. The preview approximates the system font and border. In the Windows app, Tab to the enabled field and type.',
    preview(v) {
      const [, , , pad, height, points] = v.map(Number)
      const width = 420 - 2 * pad
      const top = pad + aligned(220 - 2 * pad - height, v[0])
      const enabled = v[1] === 'true'
      const text = label(6, height / 2, v[2], (points * 96) / 72, enabled ? '#172340' : '#64748b', 'start')
      return {
        svg:
          rect(pad, top, width, height, '#8591a3') +
          rect(pad + 1, top + 1, width - 2, height - 2, enabled ? '#fff' : '#e9edf4') +
          `<svg x="${pad + 1}" y="${top}" width="${width - 2}" height="${height}" overflow="hidden">${text}</svg>`,
        readout: `EDIT · ${width} × ${height} DIP · ${enabled ? 'Enabled' : 'Disabled'}`,
      }
    },
  },
  {
    id: 'popup',
    group: 'Input & hosting',
    title: 'Anchor a popup to a button',
    intro: 'Open a color swatch below a button. Compare the requested width with the width of the anchor.',
    docs: ['popup-window', 'button', 'hosted-window'],
    headers: ['ElementWindow', 'HostedWindow', 'Button', 'PopupWindow'],
    task: 'Switch placement to match_width and set an 8 DIP gap. Toggle the popup to inspect its edges.',
    result: 'The popup takes its width from the button and opens 8 DIPs below it when space permits.',
    solution: ['match_width', 8],
    fields: [
      choice('Placement', 'leading', 'match_width', 'trailing_inside_owner'),
      num('Gap', 4, 0, 28),
      num('Popup width', 128, 60, 250),
      num('Height', 76, 24, 112),
      color('Swatch'),
      str('Button', 'Show color'),
    ],
    action: 'Toggle popup',
    code: `auto root = std::make_shared<Element>(
    ElementLayout{ElementLayout::Kind::canvas});
${host}
Button button{window, $5};
auto anchor = std::make_shared<HostedWindow>(button);
anchor->set_offset({110, 24});
anchor->set_preferred_size({200, 44});
root->add(anchor);
PopupWindow::Options options;
options.background = $4;
options.gap = $1;
PopupWindow popup{window, std::make_shared<Element>(),
    L"Swatch", options};
auto click = button.on_click([&] {
    RECT box{};
    if (GetWindowRect(button.hwnd(), &box)) {
        popup.show_below(box, {$2, $3},
            PopupWindow::Below::$0);
    }
});`,
    context:
      'The anchor rectangle uses screen pixels. The requested size and gap use DIPs. The preview assumes enough space below the button. Windows can flip the popup above the anchor or shorten it to fit the monitor. Press Escape or click outside to close it, then reuse the same popup.',
    preview(v, step) {
      const [placement] = v
      const [, gap, requested, height] = v.map(Number)
      const width = placement === 'match_width' ? 200 : requested
      const x = placement === 'trailing_inside_owner' ? 310 - width : 110
      const open = step % 2 === 1
      const text = label(100, 22, v[5], 15)
      return {
        svg:
          rect(110, 24, 200, 44, '#94a4bc', 5) +
          rect(111, 25, 198, 42, '#f2f6fc', 4) +
          `<svg x="110" y="24" width="200" height="44" overflow="hidden">${text}</svg>` +
          (open ? rect(x, 68 + gap, width, height, v[4], 6) : ''),
        readout: `${open ? 'Open' : 'Closed'} · Popup ${width} × ${height} DIP · Gap ${gap} DIP`,
      }
    },
  },
]

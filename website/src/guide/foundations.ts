import { num, color, choice, str, label, geometry, rect, type Lesson, type Shape } from './model.ts'

const group = 'Foundations'
const helpers = `winrt::Windows::UI::Color rgb(unsigned value) {
    return {255, static_cast<unsigned char>(value >> 16),
        static_cast<unsigned char>(value >> 8), static_cast<unsigned char>(value)};
}`
export const foundations: Lesson[] = [
  {
    group,
    id: 'paint',
    title: 'Paint a surface',
    intro: 'Draw translucent circles with one Direct2D brush. Overlapping pixels get a second coat of ink.',
    task: 'Set the radius to 36 and spacing to 72 so the circles just touch.',
    solution: [36, 72],
    result: 'Spacing equals one diameter. Adjacent circles touch without overlapping.',
    fields: [
      num('Radius', 72, 12, 100),
      num('Spacing', 54, 0, 90),
      num('Circles', 5, 2, 12, ''),
      color('Ink'),
      num('Opacity', 52, 0, 100, '%'),
      num('Center X', 210, 0, 420),
      num('Center Y', 110, 0, 220),
      color('Paper', '#ffffff'),
    ],
    mode: 'paint',
    headers: [],
    docs: ['scoped-surface-draw', 'composition-window-target', 'drawing'],
    code: `const float radius = $0;
const float spacing = $1;
const int count = $2;
auto ink = draw.solid_brush($3, $4 / 100.f);
draw.clear_opaque($7);

for (int i = 0; i < count; ++i) {
    float x = $5 + (i - (count - 1) / 2.f) * spacing;
    draw.context()->FillEllipse(
        {{x, $6}, radius, radius}, ink);
}`,
    context:
      'CompositionWindowTarget::render supplies a ScopedSurfaceDraw. Its context uses device-independent pixels (DIPs). Divide the opacity by 100 to convert it to a brush alpha. Request the brush again on the next paint because the scope owns it.',
    preview(v) {
      const [r, s, n, , opacity, x, y] = v.map(Number)
      const gap = s - 2 * r
      return geometry(
        [
          ['rect', { x: 0, y: 0, width: 420, height: 220, fill: v[7] }],
          ...Array.from({ length: n }, (_, i): Shape => [
            'circle',
            { cx: x + (i - (n - 1) / 2) * s, cy: y, r, fill: v[3], opacity: opacity / 100 },
          ]),
        ],
        (gap === 0 ? 'Edges touching' : Math.abs(gap) + ' DIP ' + (gap < 0 ? 'overlap' : 'gap')) +
          (r + ((n - 1) / 2) * s > Math.min(x, 420 - x) || r > Math.min(y, 220 - y)
            ? ' · edges clipped'
            : ''),
      )
    },
  },
  {
    group,
    id: 'layout',
    title: 'Arrange a stack',
    intro: 'Give three rectangles the same requested length. The last one gets only the space left over.',
    task: 'Fill the default horizontal row with three widths of 120 and gaps of 10.',
    solution: [120, 10, 380, 180, 'horizontal'],
    result: 'Three widths and two gaps use exactly 380 DIPs.',
    fields: [
      num('Length', 150, 1, 190),
      num('Gap', 10, 0, 44),
      num('Row width', 380, 50, 380),
      num('Row height', 180, 40, 180),
      choice('Axis', 'horizontal', 'vertical'),
      color('First'),
      color('Second', '#6999ff'),
      color('Third', '#cdddff'),
    ],
    mode: 'paint',
    headers: ['Layout'],
    docs: ['layout', 'elements'],
    code: `const float width = $0;
const float gap = $1;
const auto boxes = layout::stack(
    {20, 20, $2, $3},
    std::array{width, width, width},
    gap, layout::Axis::$4);

const unsigned colors[] = {$5, $6, $7};
for (std::size_t i = 0; i < boxes.size(); ++i) {
    const auto& r = boxes[i];
    draw.context()->FillRectangle(
        {r.x, r.y, r.x + r.width, r.y + r.height},
        draw.solid_brush(colors[i]));
}`,
    context:
      'layout::stack computes geometry. Each rectangle fills the cross axis. Overflow shortens items at the far edge, even to zero. With a vertical stack the same requested length becomes a height.',
    preview(v) {
      const [length, gap, w, h] = v.map(Number)
      const row = v[4] === 'horizontal',
        end = row ? w : h
      let at = 0
      const lengths: number[] = []
      const boxes = v.slice(5).map((fill) => {
        const n = Math.min(length, end - at)
        lengths.push(n)
        const box = row
          ? { x: 20 + at, y: 20, width: n, height: h, fill }
          : { x: 20, y: 20 + at, width: w, height: n, fill }
        at = Math.min(end, at + n + gap)
        return box
      })
      return geometry(
        boxes.map((box) => ['rect', box]),
        (row ? 'Widths' : 'Heights') + ' · ' + lengths.join(' / ') + ' DIP',
      )
    },
  },
  {
    group,
    id: 'visuals',
    title: 'Center a child visual',
    intro: 'Nest a sprite inside another. Resize the parent and watch the child stay centered.',
    task: 'With the parent at (20, 20), resize it to 380 × 180 to center it in the window.',
    solution: [380, 180, 20, 20],
    result: 'Equal margins of 20 DIPs surround the parent. The child shares the window’s center.',
    fields: [
      num('Width', 280, 80, 400),
      num('Height', 148, 80, 200),
      num('Left', 20, 0, 100),
      num('Top', 20, 0, 100),
      color('Parent', '#cdddff'),
      num('Child size', 64, 10, 80),
      color('Child'),
    ],
    mode: 'setup',
    headers: ['AnimationHelpers'],
    docs: ['animation-helpers', 'composition'],
    helpers,
    code: `auto c = app.compositor();
auto box = animations::sprite(
    c, {$0, $1}, rgb($4));
box.Offset({$2, $3, 0});
target.root().Children().InsertAtTop(box);

auto tile = animations::sprite(
    c, {$5, $5}, rgb($6));
box.Children().InsertAtTop(tile);
animations::center_in_parent(tile, box);`,
    context:
      'InsertAtTop puts a visual above its siblings. The centering helper starts an expression animation that subtracts the child size from the parent size and halves the difference on each axis. The rgb helper in the full program produces an opaque Windows color.',
    preview(v) {
      const [w, h, x, y, , s] = v.map(Number),
        dx = (w - s) / 2,
        dy = (h - s) / 2
      return geometry(
        [
          ['rect', { x, y, width: w, height: h, fill: v[4] }],
          ['rect', { x: x + dx, y: y + dy, width: s, height: s, fill: v[6] }],
        ],
        `Child offset · (${dx}, ${dy}) DIP`,
      )
    },
  },
  {
    group,
    id: 'animation',
    title: 'Animate an offset',
    intro: 'Set the start and destination of a square, then replay the move to feel the timing.',
    task: 'With a 64 DIP tile, leave a 24 DIP margin on each side. Move from x = 24 to x = 332 in one second.',
    solution: [1000, 332, 24, null, 64],
    result: 'A 64 DIP tile at x = 332 leaves 24 DIPs on the right.',
    fields: [
      num('Duration', 600, 100, 2400, 'ms'),
      num('Target X', 260, 0, 420),
      num('Start X', 24, 0, 420),
      num('Top', 78, 0, 200),
      num('Size', 64, 8, 110),
      color('Tile'),
    ],
    mode: 'setup',
    headers: ['AnimationHelpers'],
    docs: ['animation-helpers', 'window'],
    helpers,
    action: 'Replay',
    code: `tile = animations::sprite(
    app.compositor(), {$4, $4}, rgb($5));
tile.Offset({$2, $3, 0});
target.root().Children().InsertAtTop(tile);
animations::implicit_offset(tile, $0ms);
destination = $1;`,
    members: `composition::SpriteVisual tile{nullptr};
float destination{};
bool atTarget{};

std::optional<LRESULT> on_message(UINT message, WPARAM, LPARAM) override {
    if (message != WM_LBUTTONDOWN) { return std::nullopt; }
    atTarget = !atTarget;
    tile.Offset({atTarget ? destination : $2.0f, $3, 0});
    return 0;
}`,
    context:
      'implicit_offset animates later changes to Offset without a render loop. Click inside the native window to move the square back and forth. The browser illustrates one trip with approximate easing and a dashed start position.',
    preview(v) {
      const [duration, end, start, y, s] = v.map(Number)
      return {
        svg: `<rect x="${start}" y="${y}" width="${s}" height="${s}" stroke="#9eb8fd" stroke-dasharray="4 4" fill="none"/><rect data-tile="" x="${end}" y="${y}" width="${s}" height="${s}" fill="${v[5]}"/>`,
        readout: `x = ${start} → ${end} DIP · ${duration} ms`,
        duration,
        dx: start - end,
      }
    },
  },
  {
    group,
    id: 'typography',
    title: 'Set type with DirectWrite',
    intro:
      'Place a line of text inside a layout box. Try a heavier weight or move the baseline by changing the top inset.',
    fields: [
      str('Message', 'Hello, Composia'),
      num('Font size', 36, 10, 72),
      choice('Weight', 'NORMAL', 'BOLD', 'LIGHT'),
      color('Ink'),
      num('Left', 38, 0, 210),
      num('Top', 84, 0, 196),
      color('Paper', '#f0f5ff'),
    ],
    task: 'Set the size to 48 and the weight to BOLD.',
    solution: [null, 48, 'BOLD'],
    result: 'The font size and weight are set when the layout is created.',
    mode: 'paint',
    headers: ['TextLayout'],
    docs: ['text-layout', 'drawing'],
    code: `draw.clear_opaque($6);
TextLayout line{draw.text_factory().get(),
    $0, $1, DWRITE_FONT_WEIGHT_$2};
line.resize(420, 220);
line.layout()->SetWordWrapping(
    DWRITE_WORD_WRAPPING_NO_WRAP);
draw.context()->DrawTextLayout(
    {$4, $5}, line.layout().get(),
    draw.solid_brush($3));`,
    context:
      'TextLayout owns the DirectWrite format and layout. resize sets the maximum dimensions. With word wrapping off, longer lines extend beyond the box. Font metrics in the browser approximate Segoe UI. In a busy paint path, cache the layout until its inputs change. For a retained element tree, Text wraps DirectWrite measurement, wrapping, trimming and UI Automation.',
    preview(v) {
      const [, size, , , x, y] = v.map(Number)
      return {
        svg:
          rect(0, 0, 420, 220, v[6]) +
          `<g font-family="Segoe UI, sans-serif" font-weight="${v[2] === 'LIGHT' ? 300 : v[2] === 'BOLD' ? 700 : 400}">` +
          label(x, y + size * 0.65, v[0], size, v[3], 'start') +
          '</g>',
        readout: `Segoe UI · ${size} DIP · ${v[2].toLowerCase()}`,
      }
    },
  },
]

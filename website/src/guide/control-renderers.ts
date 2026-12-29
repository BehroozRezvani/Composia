import { label, rect } from './model.ts'

// Controls are lookless. Include the sample renderers in each standalone translation unit.
export const base = {
  group: 'Controls',
  controls: true,
  headers: ['Controls', 'ElementWindow', 'ScopedSurfaceDraw', 'TextLayout'],
  docs: ['control', 'controls', 'controls-api'],
}
export const alias = 'namespace ui = composia::controls;'
export const text = `${alias}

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
export const host = (root: string) => `ElementWindow window{app, L"Composia", 420, 220, ${root}};
window.elements().set_background(0xffffff);`

// Match the native single-line DirectWrite box for long user-supplied captions.
export function caption(x: number, y: number, w: number, h: number, name: string, size: number, fill: string) {
  return `<svg x="${x}" y="${y}" width="${w}" height="${h}" overflow="hidden">${label(0, h / 2, name, size, fill, 'start')}</svg>`
}

export const stack = 'ElementLayout{ElementLayout::Kind::stack}'
export const thumb = (offset: number, extent: number) => {
  if (extent <= 220) return ''
  const height = Math.max(24, (216 * 220) / extent)
  return rect(416, 2 + ((216 - height) * offset) / (extent - 220), 2, height, '#20202066', 1)
}

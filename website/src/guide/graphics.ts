import metadata from '../../../vcpkg.json' with { type: 'json' }
import { choice, color, label, num, rect, type Lesson } from './model.ts'

const rgb = `winrt::Windows::UI::Color rgb(unsigned value) {
    return {255, static_cast<unsigned char>(value >> 16),
        static_cast<unsigned char>(value >> 8), static_cast<unsigned char>(value)};
}`

const diagnostics: Lesson = {
  group: 'Graphics',
  id: 'diagnostics',
  title: 'Filter device diagnostics',
  intro:
    'Route Composia events to the debugger. Simulate a successful hardware device replacement to see which messages pass the filter.',
  fields: [choice('Level', 'info', 'warning'), choice('Show version', 'false', 'true')],
  task: 'Select warning to filter out routine creation events and enable the version prefix.',
  solution: ['warning', 'true'],
  result: 'A successful device creation is an info event. With this filter only warnings reach the debugger.',
  docs: ['log', 'version', 'graphics-device', 'native', 'platform'],
  headers: ['Log', 'Version', 'Window'],
  code: `Window window{app, L"See debugger output", 420, 220};
set_log_handler([](LogLevel level, std::string_view message) {
    if (level != LogLevel::$0) return;
    std::string line;
    if ($1) line = COMPOSIA_VERSION_STRING " ";
    line.append(message).push_back('\\n');
    OutputDebugStringA(line.c_str());
});
app.graphics().recreate();
set_log_handler(nullptr);`,
  context:
    'The handler is installed after startup, so this example explicitly recreates the device once. Read the native event in your debugger. The driver can also be WARP. To include initial events install the handler before creating Application. Passing nullptr restores the default logger.',
  preview: ([level, version]) => ({
    svg:
      rect(0, 0, 420, 220, '#162038') +
      label(22, 44, 'DEBUG OUTPUT', 13, '#9eb8ff', 'start') +
      (level === 'info'
        ? label(
            22,
            95,
            (version === 'true' ? metadata['version-semver'] + ' ' : '') + 'event=graphics_device_created',
            14,
            'white',
            'start',
          ) + label(22, 125, 'generation=2 driver=hardware', 14, 'white', 'start')
        : label(22, 110, 'No matching event', 16, '#c5d2ee', 'start')),
    readout: 'Simulated driver · hardware',
  }),
}

export const graphics: Lesson[] = [
  {
    id: 'layers',
    group: 'Composition',
    title: 'Order a group of sprites',
    intro:
      'Overlap two sprites in a container. Change the insertion order to see which color wins at the intersection.',
    task: 'Move the second square 48 DIPs to the right and insert it at the bottom.',
    result:
      'The first square covers the intersection. Only the rightmost 48 DIPs of the second square are visible.',
    fields: [
      num('Offset', 78, 0, 160),
      choice('Insert', 'InsertAtTop', 'InsertAtBottom'),
      num('Side', 120, 64, 170),
      color('First'),
      color('Second', '#eda24d'),
    ],
    solution: [48, 'InsertAtBottom'],
    mode: 'setup',
    headers: ['AnimationHelpers'],
    docs: ['animation-helpers', 'composition-window-target'],
    helpers: rgb,
    code: `auto c = app.compositor();
constexpr float shift = $0;
constexpr float side = $2;
auto group = animations::container(
    c, {side + shift, side});
group.Offset({(420 - side - shift) / 2,
              (220 - side) / 2, 0});
target.root().Children().InsertAtTop(group);

auto a = animations::sprite(
    c, {side, side}, rgb($3));
auto b = animations::sprite(
    c, {side, side}, rgb($4));
b.Offset({shift, 0, 0});
group.Children().InsertAtTop(a);
group.Children().$1(b);`,
    context:
      'A container positions its children together. Child offsets are relative to the group, while insertion order controls which sibling covers another. Inserting into the group keeps both sprites above the drawing canvas.',
    preview: ([shift, order, side, first, second]) => {
      const x = (420 - +side - +shift) / 2
      const y = (220 - +side) / 2
      const a = rect(x, y, +side, +side, first)
      const b = rect(x + +shift, y, +side, +side, second)
      return {
        svg: order === 'InsertAtTop' ? a + b : b + a,
        readout: `${Math.max(0, +side - +shift)} DIP overlap · ${order === 'InsertAtTop' ? 'second' : 'first'} on top`,
      }
    },
  },
  {
    id: 'clip',
    group: 'Composition',
    title: 'Clip a sprite to a curve',
    intro:
      'Give a rectangular sprite a geometric clip. Round each axis independently, from a sharp corner to a quarter ellipse.',
    task: 'Make a 160 DIP circle by matching both side lengths and setting both radii to 80.',
    result: 'Each corner spans half of both sides. The four quarter circles meet.',
    solution: [160, 160, 80, 80],
    fields: [
      num('Width', 300, 160, 400),
      num('Height', 160, 160, 210),
      num('Radius X', 52, 0, 80),
      num('Radius Y', 24, 0, 80),
      color('Fill'),
    ],
    mode: 'setup',
    headers: ['AnimationHelpers'],
    docs: ['drawing', 'animation-helpers', 'composition'],
    helpers: rgb,
    code: `auto c = app.compositor();
auto panel = animations::sprite(
    c, {$0, $1}, rgb($4));
panel.Offset({(420 - panel.Size().x) / 2,
              (220 - panel.Size().y) / 2, 0});

auto shape = c.CreateRoundedRectangleGeometry();
shape.Size(panel.Size());
shape.CornerRadius({$2, $3});
panel.Clip(c.CreateGeometricClip(shape));
target.root().Children().InsertAtTop(panel);`,
    context:
      'The clip masks the sprite in its local coordinates. Its size comes from a one-time copy of the sprite size. If your app resizes the sprite, update the geometry too. Composition clips the visual on the GPU without redrawing its surface.',
    preview: ([width, height, rx, ry, fill]) => ({
      svg: `<rect x="${(420 - +width) / 2}" y="${(220 - +height) / 2}" width="${width}" height="${height}" rx="${rx}" ry="${ry}" fill="${fill}"/>`,
      readout: `${width} × ${height} DIP · radii ${rx} × ${ry}`,
    }),
  },
  {
    id: 'fade',
    group: 'Composition',
    title: 'Fade between two keyframes',
    intro:
      'Animate the opacity of a single sprite. Replay the transition to compare a slow reveal with a quick fade.',
    task: 'Start fully opaque, then fade to 20% over 800 ms.',
    result:
      'The opacity drops by 80 percentage points. The sprite keeps its final opacity after the animation.',
    solution: [100, 20, 800],
    fields: [
      num('Start', 10, 0, 100, '%'),
      num('End', 100, 0, 100, '%'),
      num('Duration', 1200, 100, 4000, 'ms'),
      num('Side', 148, 32, 210),
      color('Fill'),
    ],
    mode: 'setup',
    action: 'Replay',
    headers: ['AnimationHelpers'],
    docs: ['composition', 'animation-helpers', 'drawing'],
    helpers: rgb,
    code: `auto c = app.compositor();
constexpr float side = $3;
auto tile = animations::sprite(
    c, {side, side}, rgb($4));
tile.Offset({(420 - side) / 2,
             (220 - side) / 2, 0});
target.root().Children().InsertAtTop(tile);

auto fade = c.CreateScalarKeyFrameAnimation();
fade.InsertKeyFrame(0.0f, $0 / 100.0f);
fade.InsertKeyFrame(1.0f, $1 / 100.0f);
fade.Duration($2ms);
tile.StartAnimation(L"Opacity", fade);`,
    context:
      'Keyframe positions are fractions of the total duration. Windows Composition interpolates Opacity between the two values on its own. The native app plays once at startup. Replay approximates the easing here without presenting new GPU frames.',
    preview: ([start, end, duration, side, fill]) => ({
      svg: `<g data-tile="" opacity="${+end / 100}">${rect((420 - +side) / 2, (220 - +side) / 2, +side, +side, fill)}</g>`,
      duration: +duration,
      fade: +start / 100,
      readout: `${start}% → ${end}% · ${duration} ms`,
    }),
  },
  {
    id: 'swap-chain',
    group: 'Graphics',
    title: 'Present one GPU frame at a time',
    intro:
      'Place a DXGI swap chain above the window canvas. Present another frame to switch the clear color. In the native app, press Space.',
    task: 'Give the panel a 30 DIP margin on all four sides by setting its width and height.',
    result:
      'The centered panel measures 360 × 160 DIPs. The swap chain keeps showing its last frame between presents.',
    solution: [360, 160],
    fields: [
      num('Width', 280, 40, 420),
      num('Height', 140, 40, 220),
      color('Frame A'),
      color('Frame B', '#ef8345'),
    ],
    mode: 'setup',
    action: 'Present',
    headers: ['SwapChainSurface'],
    docs: ['swap-chain-surface', 'gpu', 'graphics-device'],
    code: `constexpr float width = $0, height = $1;
auto panel = app.compositor().CreateSpriteVisual();
panel.Size({width, height});
panel.Offset({(420 - width) / 2,
              (220 - height) / 2, 0});
panel.Brush(chain.brush());
target.root().Children().InsertAtTop(panel);

present = [this] {
    chain.resize({std::lround(width * scale()),
                  std::lround(height * scale())});
    chain.present([this](ID3D11RenderTargetView* view,
                         ID3D11Texture2D*) {
        const auto rgba = channels(second ? $3 : $2);
        auto& gpu = application().graphics();
        gpu.d3d_context()->ClearRenderTargetView(
            view, rgba.data());
    });
};`,
    helpers: `std::array<float, 4> channels(unsigned rgb) {
    return {(rgb >> 16) / 255.0f, ((rgb >> 8) & 255) / 255.0f,
        (rgb & 255) / 255.0f, 1.0f};
}`,
    members: `SwapChainSurface chain{application(), {1, 1}};
std::function<void()> present;
bool second{}, dirty{true};
float lastScale{};
Connection key = on_key_preview([this](const KeyEvent& e) {
    if (e.key != VK_SPACE) { return false; }
    second = !second;
    dirty = true;
    invalidate();
    return true;
});
void on_graphics_recreated() override { dirty = true; }`,
    beforePaint: `if (dirty || scale() != lastScale) {
    present();
    lastScale = scale();
    dirty = false;
}`,
    context:
      'SwapChainSurface owns the DXGI buffers. Its brush survives buffer replacement. The full example scales DIPs to physical pixels and presents on first paint, a color change, a DPI change or graphics recovery. Keep the view and buffer inside the present callback.',
    preview: ([width, height, a, b], step) => ({
      svg: rect((420 - +width) / 2, (220 - +height) / 2, +width, +height, step % 2 ? b : a),
      readout: `Frame ${step + 1} · ${width} × ${height} DIP`,
    }),
  },
  {
    id: 'tiles',
    group: 'Graphics',
    title: 'Pan across a sparse surface',
    intro:
      'Move a 420 × 220 viewport across a 2048 × 1024 pixel checkerboard. Watch the cache count change at tile boundaries.',
    task: 'Use 128 px tiles and move the viewport to the top-left corner.',
    result:
      'The visible area touches eight tiles. Overscan adds seven more because the viewport meets two document edges.',
    solution: [128, 0, 0],
    fields: [
      num('Tile size', 96, 64, 256, 'px'),
      num('Left', 80, 0, 1628, 'px'),
      num('Top', 120, 0, 804, 'px'),
      color('Even'),
      color('Odd', '#cdddff'),
    ],
    mode: 'setup',
    headers: ['VirtualSurface'],
    docs: ['virtual-surface', 'virtual-surfaces', 'application'],
    code: `constexpr LONG tile = $0, x = $1, y = $2;
page.emplace(app.graphics(), SIZE{2048, 1024}, tile);
auto c = app.compositor();
auto viewport = c.CreateContainerVisual();
viewport.Size({420, 220});
viewport.Clip(c.CreateInsetClip());
target.root().Children().InsertAtTop(viewport);
auto sheet = c.CreateSpriteVisual();
sheet.Size({2048, 1024});
sheet.Offset({-float(x), -float(y), 0});
sheet.Brush(c.CreateSurfaceBrush(page->surface()));
viewport.Children().InsertAtTop(sheet);

updateTiles = [this] {
    page->update({x, y, x + 420, y + 220},
        [](ScopedSurfaceDraw& draw, const RECT& r) {
            auto odd = (r.left / tile + r.top / tile) % 2;
            draw.context()->Clear(
                D2D1::ColorF(odd ? $4 : $3));
        });
};`,
    members: `std::optional<VirtualSurface> page;
std::function<void()> updateTiles;`,
    beforePaint: `application().render(updateTiles);`,
    context:
      'The full example maps one document pixel to one DIP and clips a translated sprite to a fixed viewport. VirtualSurface paints in tile-local pixels, keeps a one-tile overscan border and trims the rest. Update it inside Application::render before opening the canvas drawing scope.',
    preview: ([size, x, y, even, odd]) => {
      const tile = +size
      const left = Math.floor(+x / tile)
      const top = Math.floor(+y / tile)
      const right = Math.ceil((+x + 420) / tile)
      const bottom = Math.ceil((+y + 220) / tile)
      let svg = ''
      for (let row = top; row < bottom; row++) {
        for (let col = left; col < right; col++) {
          svg += rect(col * tile - +x, row * tile - +y, tile, tile, (row + col) % 2 ? odd : even)
        }
      }
      const count = (lo: number, hi: number, extent: number) =>
        Math.min(Math.ceil(extent / tile), hi + 1) - Math.max(0, lo - 1)
      return {
        svg,
        readout: `${(right - left) * (bottom - top)} visible · ${count(left, right, 2048) * count(top, bottom, 1024)} cached tiles`,
      }
    },
  },
  {
    id: 'texture',
    group: 'Graphics',
    title: 'Wrap a Direct3D texture',
    intro:
      'Build a striped BGRA texture and display it through a surface brush. Toggle the preference to see the solid fallback on unsupported systems.',
    task: 'Enable the texture, set its width to 320 pixels and divide it into eight equal stripes.',
    result:
      'Eight stripes fit at 40 pixels each. The fallback still works when composition textures are unavailable.',
    solution: ['true', 40, null, null, null, 320],
    fields: [
      choice('Use texture', 'true', 'false'),
      num('Stripe', 24, 4, 160, 'px'),
      color('First'),
      color('Second', '#91b6ff'),
      color('Fallback', '#344362'),
      num('Width', 320, 48, 400, 'px'),
      num('Height', 140, 48, 200, 'px'),
    ],
    mode: 'setup',
    headers: ['TextureSurface'],
    docs: ['texture-surface', 'swap-chain-surface', 'graphics-device'],
    helpers: `${rgb}

wil::com_ptr<ID3D11Texture2D> stripes(ID3D11Device* device,
    unsigned width, unsigned height, unsigned stripe, unsigned first, unsigned second) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    std::vector<unsigned> pixels(desc.Width * desc.Height);
    for (unsigned i = 0; i < pixels.size(); ++i) {
        const auto x = i % desc.Width;
        pixels[i] = 0xff000000u | ((x / stripe) % 2 ? second : first);
    }
    D3D11_SUBRESOURCE_DATA data{pixels.data(), desc.Width * 4, 0};
    wil::com_ptr<ID3D11Texture2D> texture;
    THROW_IF_FAILED(device->CreateTexture2D(&desc, &data, texture.put()));
    return texture;
}`,
    code: `auto panel = app.compositor().CreateSpriteVisual();
panel.Size({$5, $6});
panel.Offset({(420 - panel.Size().x) / 2,
              (220 - panel.Size().y) / 2, 0});
target.root().Children().InsertAtTop(panel);

build = [this, panel] {
    auto c = application().compositor();
    auto device = application().graphics().d3d_device();
    if ($0 && TextureSurface::supported(c, device.get())) {
        auto pixels = stripes(device.get(), $5, $6,
                              $1, $2, $3);
        surface.emplace(c, pixels.get());
        panel.Brush(c.CreateSurfaceBrush(
            surface->surface()));
    } else {
        surface.reset();
        panel.Brush(c.CreateColorBrush(rgb($4)));
    }
};`,
    members: `std::optional<TextureSurface> surface;
std::function<void()> build;
bool stale{true};
void on_graphics_recreated() override { stale = true; }`,
    beforePaint: `if (stale) {
    application().render(build);
    stale = false;
}`,
    context:
      'The preview assumes a compatible Windows 11 runtime and device when enabled. The app tests both at runtime and rebuilds after device replacement. It writes pixels once, before wrapping. If you reuse the texture for later frames, wait for available() before writing or rotate several textures. For CPU-decoded pixels in a retained tree without managing a Direct3D texture, use Image.',
    preview: ([enabled, stripe, first, second, fallback, width, height]) => {
      const left = (420 - +width) / 2
      const top = (220 - +height) / 2
      if (enabled === 'false')
        return { svg: rect(left, top, +width, +height, fallback), readout: 'Solid color fallback' }
      let svg = ''
      for (let x = 0; x < +width; x += +stripe) {
        svg += rect(left + x, top, Math.min(+width - x, +stripe), +height, (x / +stripe) % 2 ? second : first)
      }
      return { svg, readout: `${width} × ${height} px · ${Math.ceil(+width / +stripe)} stripes` }
    },
  },
  {
    id: 'device',
    group: 'Graphics',
    title: 'Track a graphics device replacement',
    intro:
      'Use a row of markers to show device generations. Press Space in the native app to replace the device and see the active marker advance.',
    task: 'Set the row to eight markers with a 6 DIP gap, then try replacing the device.',
    result:
      'The row shows an eight-generation cycle. Each successful replacement advances the highlighted position.',
    solution: [8, 6],
    fields: [
      num('Markers', 5, 2, 10, ''),
      num('Gap', 12, 0, 24),
      num('Height', 96, 20, 180),
      color('Active'),
      color('Idle', '#cdddff'),
    ],
    mode: 'paint',
    action: 'Replace',
    headers: ['GraphicsDevice'],
    docs: ['graphics-device', 'recovery', 'window'],
    code: `auto& gpu = application().graphics();
constexpr unsigned count = $0;
constexpr float gap = $1, height = $2;
const auto index = (gpu.generation() - 1) % count;
const float width = (380 - gap * (count - 1)) / count;
const float y = (220 - height) / 2;
for (unsigned i = 0; i < count; ++i) {
    const float x = 20 + i * (width + gap);
    draw.context()->FillRectangle(
        {x, y, x + width, y + height},
        draw.solid_brush(i == index ? $3 : $4));
}`,
    members: `Connection key = on_key_preview([this](const KeyEvent& event) {
    if (event.key != VK_SPACE) { return false; }
    if ((event.keyData & (1LL << 30)) == 0) {
        application().graphics().recreate();
    }
    return true;
});`,
    context:
      'The generation starts at one. Application invalidates each live window after replacement, so the next paint reads the new generation. Use this number to detect stale device resources. Calling recreate() manually here exercises recovery without waiting for a real device loss.',
    preview: ([count, gap, height, active, idle], step) => {
      const width = (380 - +gap * (+count - 1)) / +count
      const index = step % +count
      return {
        svg: Array.from({ length: +count }, (_, i) =>
          rect(20 + i * (width + +gap), (220 - +height) / 2, width, +height, i === index ? active : idle),
        ).join(''),
        readout: `Generation ${step + 1} · marker ${index + 1} of ${count}`,
      }
    },
  },
  {
    id: 'capture',
    group: 'Graphics',
    title: 'Inspect a frame from your own visual',
    intro:
      'Set the size of a sprite, then simulate a frame arriving. On Windows, press Space to capture only that sprite and show the frame size in the title bar.',
    task: 'Set the sprite to 320 × 180 and poll every 50 ms.',
    result:
      'The sprite has a 16∶9 aspect ratio. The timer checks for a frame about 20 times per second until it gets one or times out.',
    solution: [320, 180, 50],
    fields: [
      num('Width', 260, 48, 400),
      num('Height', 130, 48, 200),
      num('Poll', 100, 20, 500, 'ms'),
      color('Fill'),
      num('Timeout', 5, 1, 20, 's'),
    ],
    action: 'Simulate',
    mode: 'setup',
    headers: ['AnimationHelpers', 'Timer', 'ScreenCapture'],
    docs: ['screen-capture', 'capture', 'timer'],
    helpers: rgb,
    code: `auto panel = animations::sprite(
    app.compositor(), {$0, $1}, rgb($3));
panel.Offset({(420 - panel.Size().x) / 2,
              (220 - panel.Size().y) / 2, 0});
target.root().Children().InsertAtTop(panel);

key = on_key_preview([this, panel](const KeyEvent& e) {
    if (e.key != VK_SPACE) { return false; }
    if (shot.active()) { return true; }
    if (!ScreenCapture::supported()) {
        SetWindowTextW(hwnd(), L"Capture unavailable");
        return true;
    }
    auto item = capture::GraphicsCaptureItem::
        CreateFromVisual(panel);
    auto& gpu = application().graphics();
    shot.start(item, gpu.d3d_device().get());
    poll.start($2ms, true);
    timeout.start($4s);
    return true;
});`,
    members: `ScreenCapture shot;
Connection key;
Timer timeout{application(), [this] { finish(L"No frame received"); }};
Timer poll{application(), [this] {
    auto frame = shot.next_frame();
    if (!frame) { return; }
    const auto size = frame.ContentSize();
    frame.Close();
    finish(std::to_wstring(size.Width) + L" x " + std::to_wstring(size.Height) + L" px");
}};

void finish(const std::wstring& status) {
    poll.stop();
    timeout.stop();
    shot.close();
    SetWindowTextW(hwnd(), status.c_str());
}

void on_graphics_recreated() override {
    if (shot.active()) { shot.recreate(application().graphics().d3d_device().get()); }
}`,
    context:
      'The browser simulates the status at 96 DPI and never requests screen access. The Windows program starts a session for its own sprite. A null next_frame() means there is no usable frame yet. The timer closes the first valid frame before ending the session. No pixels are saved.',
    preview: ([width, height, poll, fill, timeout], step) => ({
      svg: rect((420 - +width) / 2, (220 - +height) / 2, +width, +height, fill),
      readout: step
        ? `Frame ${step} · ${width} × ${height} px at 96 DPI · closed`
        : `Ready · poll every ${poll} ms for ${timeout} s`,
    }),
  },
  diagnostics,
]

import type { Field, Lesson } from './model.ts'

export const defaults = (lesson: Lesson) => lesson.fields.map((field) => field.initial)
export const library = (lesson: Lesson) => (lesson.controls ? 'Composia::Controls' : 'Composia::UI')

function literal(field: Field, value: string) {
  switch (field.type) {
    case 'number':
      return String(Number(value))
    case 'color':
      return '0x' + value.slice(1).toUpperCase()
    case 'choice':
      return value
    case 'text':
      // Keep the source portable even when MSVC uses a legacy source encoding.
      return (
        'L"' +
        Array.from(value, (char) => {
          const n = char.codePointAt(0)!
          if (n < 32 || n === 127) return '\\' + n.toString(8).padStart(3, '0')
          if (n >= 128)
            return n > 65535
              ? '\\U' + n.toString(16).padStart(8, '0')
              : '\\u' + n.toString(16).padStart(4, '0')
          return char === '"' || char === '\\' ? '\\' + char : char
        }).join('') +
        '"'
      )
  }
}

function expand(template: string, lesson: Lesson, values: string[]) {
  return template.replace(/\$(\d+)/g, (_, i) => literal(lesson.fields[i], values[i]))
}

export const snippet = (lesson: Lesson, values: string[]) => expand(lesson.code, lesson, values)
const indent = (body: string, count: number) => body.replace(/^./gm, (c) => ' '.repeat(count) + c)

export function program(lesson: Lesson, values = defaults(lesson)) {
  const headers = new Set(['Application', ...lesson.headers])
  let demo = ''
  let body = lesson.code
  if (lesson.mode) {
    headers.add('CompositionWindowTarget')
    headers.add('ScopedSurfaceDraw')
    const setup = lesson.mode === 'setup' ? lesson.code : lesson.setup
    const paint = lesson.mode === 'paint' ? lesson.code : lesson.paint
    const clear = paint?.includes('draw.clear_opaque(')
      ? ''
      : '            draw.context()->Clear(D2D1::ColorF(0xFFFFFF));\n'
    demo = `class Demo final : public Window {
public:
    explicit Demo(Application& app)
        : Window(app, L"Composia", 420, 220, Content::composition),
          target(*this, CompositionWindowTarget::Hosting::shared) {${setup ? '\n' + indent(setup, 8) + '\n    ' : ''}}

private:
    CompositionWindowTarget target;
${lesson.members ? indent(lesson.members, 4) + '\n' : ''}
    void on_resize() override { invalidate(); }
    void on_paint() override {
${lesson.beforePaint ? indent(lesson.beforePaint, 8) + '\n' : ''}        target.render(*this, ${paint?.includes('application()') ? '[this]' : '[]'}(ScopedSurfaceDraw& draw, numerics::float2) {
${clear}${paint ? indent(paint, 12) + '\n' : ''}        });
    }
};

`
    body = 'Demo window{app};'
  }
  const includes = Array.from(headers)
    .sort()
    .map((name) => '#include <composia/' + name + '.hpp>')
    .join('\n')
  const standard: Record<string, RegExp> = {
    algorithm: /std::(min|max|clamp|sort|find)/,
    array: /std::array/,
    chrono: /\d(ms|s)\b|std::chrono/,
    cmath: /std::(lround|round|floor|ceil|abs)/,
    cstddef: /std::size_t/,
    cstdint: /std::uint32_t/,
    functional: /std::function/,
    memory: /std::(make_shared|make_unique|shared_ptr|unique_ptr)/,
    optional: /std::(optional|nullopt)/,
    string: /std::(wstring|string|to_wstring|to_string)\b/,
    string_view: /std::(wstring_view|string_view)/,
    utility: /std::(move|pair|exchange)/,
    vector: /std::vector/,
  }
  const code = [lesson.helpers, demo, body].join('\n')
  const used = Object.keys(standard).filter((header) => standard[header].test(code))
  const source = `// Composia interactive guide - ${lesson.title}
// Build as a C++23 WIN32 executable with ${library(lesson)} and COMPOSIA_MANIFEST.
${includes}
${used.map((h) => '#include <' + h + '>\n').join('')}
using namespace composia;${used.includes('chrono') ? '\nusing namespace std::chrono_literals;' : ''}

${lesson.helpers ? lesson.helpers + '\n\n' : ''}${demo}int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int showCommand) {
    try {
        Application app;
        int result{};
        {
${indent(body, 12)}
            window.show(showCommand);
            result = app.run();
        }
        app.close();
        return result;
    } catch (...) {
        MessageBoxW(nullptr, L"Could not run the example.", L"Composia", MB_ICONERROR);
        return 1;
    }
}
`
  return expand(source, lesson, values)
}

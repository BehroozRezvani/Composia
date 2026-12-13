import metadata from '../../../vcpkg.json' with { type: 'json' }
import { foundations } from './foundations.ts'
import { windows } from './windows.ts'
import { tree } from './tree.ts'
import { controls } from './controls.ts'
import { graphics } from './graphics.ts'
import { choice, label, rect, type Lesson } from './model.ts'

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
export const lessons = [...foundations, ...windows, ...tree, ...controls, ...graphics, diagnostics]

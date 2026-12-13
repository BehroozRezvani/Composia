// Generate a native build project from the exact exporter the browser uses.
// This stays separate from the library build so website tooling is optional.
import { mkdirSync, writeFileSync } from 'node:fs'
import { lessons } from '../src/guide/lessons.ts'
import { defaults, library, program } from '../src/guide/program.ts'

const output = new URL('../../out/guide-examples/', import.meta.url)
mkdirSync(output, { recursive: true })
const cmake = [
  'cmake_minimum_required(VERSION 3.25)',
  'project(GuideExamples LANGUAGES CXX)',
  'set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")',
  'set(COMPOSIA_BUILD_CONTROLS ON)',
  'add_subdirectory(../.. composia-build)',
]
for (const lesson of lessons) {
  const original = defaults(lesson)
  const solved = original.map((v, i) => String(lesson.solution[i] ?? v))
  for (const [suffix, values] of [
    ['', original],
    ['-solution', solved],
  ]) {
    const name = 'guide-' + lesson.id + suffix
    writeFileSync(new URL(name + '.cpp', output), program(lesson, values))
    cmake.push(
      'add_executable(' + name + ' WIN32 ' + name + '.cpp ${COMPOSIA_MANIFEST})',
      'target_link_libraries(' + name + ' PRIVATE ' + library(lesson) + ')',
    )
  }
}
writeFileSync(new URL('CMakeLists.txt', output), cmake.join('\n') + '\n')
console.log('Generated ' + lessons.length * 2 + ' programs in ' + output.pathname)

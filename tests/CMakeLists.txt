# Each test executable takes a scenario name and, optionally, --warp for the WARP software device.
# Tests labeled core need no desktop; tests labeled desktop open windows, so they need an
# interactive session and run one at a time. A scenario this machine cannot run exits with 77,
# which CTest reports as skipped.

# A test executable linking Composia::UI, or the library named by a third argument. A coverage
# build instruments the tests too, for the inline functions in the public headers, and links them
# all to one library variant, so each library function has one set of counters.
function(composia_test_target target source)
    set(library Composia::UI)
    if(ARGC GREATER 2)
        set(library ${ARGV2})
    elseif(COMPOSIA_COVERAGE)
        set(library composia-testing)
    endif()
    add_executable(${target} ${source} ${COMPOSIA_MANIFEST})
    target_link_libraries(${target} PRIVATE ${library})
    target_compile_options(${target} PRIVATE /W4 $<$<BOOL:${COMPOSIA_WARNINGS_AS_ERRORS}>:/WX>)
    if(COMPOSIA_COVERAGE)
        target_compile_options(${target} PRIVATE -fprofile-instr-generate -fcoverage-mapping)
    endif()
endfunction()

# Registers a test named <area>-<scenario> for each scenario of a test executable, and with WARP
# an <area>-<scenario>-warp variant too. CORE labels them core instead of desktop.
function(composia_add_scenarios target area)
    cmake_parse_arguments(PARSE_ARGV 2 arg "WARP;CORE" "TIMEOUT" "SCENARIOS")
    if(NOT arg_TIMEOUT)
        set(arg_TIMEOUT 30)
    endif()
    foreach(scenario IN LISTS arg_SCENARIOS)
        set(names ${area}-${scenario})
        add_test(NAME ${area}-${scenario} COMMAND ${target} ${scenario})
        if(arg_WARP)
            add_test(NAME ${area}-${scenario}-warp COMMAND ${target} ${scenario} --warp)
            list(APPEND names ${area}-${scenario}-warp)
        endif()
        if(arg_CORE)
            set_tests_properties(${names} PROPERTIES TIMEOUT ${arg_TIMEOUT} LABELS core)
        else()
            set_tests_properties(${names} PROPERTIES TIMEOUT ${arg_TIMEOUT} LABELS desktop RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
        endif()
    endforeach()
endfunction()

if(COMPOSIA_BUILD_EXAMPLES)
    enable_language(RC)
    composia_test_target(composia-clock-tests ClockTests.cpp)
    target_sources(composia-clock-tests PRIVATE ../examples/clock/Clock.cpp ../examples/clock/Timing.cpp)
    composia_add_scenarios(composia-clock-tests clock CORE SCENARIOS timing)
    composia_add_scenarios(composia-clock-tests clock WARP SCENARIOS window)

    if(COMPOSIA_BUILD_CONTROLS)
        composia_test_target(composia-editor-tests EditorTests.cpp Composia::Controls)
        target_sources(composia-editor-tests PRIVATE ../examples/editor/Commands.cpp ../examples/editor/Dialogs.cpp
            ../examples/editor/Document.cpp ../examples/editor/Editor.cpp ../examples/editor/FileDialog.cpp
            ../examples/editor/Find.cpp ../examples/editor/Markdown.cpp ../examples/editor/MarkdownView.cpp
            ../examples/editor/Menu.cpp ../examples/editor/Print.cpp ../examples/editor/Session.cpp
            ../examples/editor/SettingsPage.cpp ../examples/editor/Spelling.cpp ../examples/editor/Store.cpp
            ../examples/editor/Text.cpp ../examples/editor/Theme.cpp ../examples/editor/TitleBar.cpp
            ../examples/editor/Workspace.cpp)
        target_include_directories(composia-editor-tests PRIVATE ../examples/editor)
        target_link_libraries(composia-editor-tests PRIVATE shell32 comdlg32 shlwapi)
        composia_add_scenarios(composia-editor-tests editor CORE SCENARIOS documents storage printing)
        composia_add_scenarios(composia-editor-tests editor WARP SCENARIOS tabs search menus settings session spelling markdown)

        composia_test_target(composia-atlas-tests AtlasTests.cpp Composia::Controls)
        target_sources(composia-atlas-tests PRIVATE ../examples/atlas/Atlas.cpp ../examples/atlas/Cartography.cpp
            ../examples/atlas/Drawn.cpp ../examples/atlas/Files.cpp ../examples/atlas/Gazetteer.cpp ../examples/atlas/Http.cpp ../examples/atlas/Map.cpp
            ../examples/atlas/Names.cpp ../examples/atlas/Navigator.cpp ../examples/atlas/Offline.cpp ../examples/atlas/Program.cpp
            ../examples/atlas/Regions.cpp ../examples/atlas/Shapes.cpp
            ../examples/atlas/Tiles.cpp ../examples/atlas/Trip.cpp ../examples/atlas/World.cpp ../examples/atlas/Earth.rc)
        target_link_libraries(composia-atlas-tests PRIVATE bcrypt cabinet normaliz shell32 shlwapi wininet windowscodecs winsqlite3 xmllite)
        target_include_directories(composia-atlas-tests PRIVATE ../examples/atlas)
        composia_add_scenarios(composia-atlas-tests atlas CORE SCENARIOS trips names countries routing shapes drawing offline)
        composia_add_scenarios(composia-atlas-tests atlas WARP SCENARIOS navigation planning layers tiles downloads routes)

        composia_test_target(composia-lens-tests LensTests.cpp Composia::Controls)
        target_sources(composia-lens-tests PRIVATE ../examples/lens/Color.cpp ../examples/lens/LensModel.cpp
            ../examples/lens/LensRenderer.cpp ../examples/lens/LensWindow.cpp ../examples/lens/Palette.cpp
            ../examples/lens/Panels.cpp ../examples/lens/Theme.cpp ../examples/lens/Viewport.cpp)
        target_include_directories(composia-lens-tests PRIVATE ../examples/lens)
        target_link_libraries(composia-lens-tests PRIVATE d3d11 d3dcompiler windowscodecs)
        composia_add_scenarios(composia-lens-tests lens WARP SCENARIOS inspect window capture)
    endif()
endif()

# Every public header compiles on its own and tolerates a second inclusion; the build fails if not.
file(GLOB publicHeaders CONFIGURE_DEPENDS RELATIVE ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/include/composia/*.hpp)
list(APPEND publicHeaders composia/Version.hpp)
if(COMPOSIA_BUILD_CONTROLS)
    file(GLOB controlHeaders CONFIGURE_DEPENDS RELATIVE ${PROJECT_SOURCE_DIR}/controls/include
        ${PROJECT_SOURCE_DIR}/controls/include/composia/*.hpp)
    list(APPEND publicHeaders ${controlHeaders})
endif()
set(headerSources)
set(portableHeaders Appearance Command Control Element Input Layout Lifetime Log Panel Progress Signal Version)
foreach(header IN LISTS publicHeaders)
    get_filename_component(name ${header} NAME_WE)
    set(source ${CMAKE_CURRENT_BINARY_DIR}/headers/${name}.cpp)
    set(check "#include <${header}>\n#include <${header}>\n")
    if(name IN_LIST portableHeaders)
        string(APPEND check "#ifdef _WINDOWS_\n#error ${header} must stay independent of windows.h\n#endif\n")
    endif()
    file(CONFIGURE OUTPUT ${source} CONTENT "${check}")
    list(APPEND headerSources ${source})
endforeach()
add_library(composia-header-check OBJECT ${headerSources})
target_link_libraries(composia-header-check PRIVATE Composia::UI)
if(COMPOSIA_BUILD_CONTROLS)
    target_link_libraries(composia-header-check PRIVATE Composia::Controls)
endif()
target_compile_options(composia-header-check PRIVATE /W4 $<$<BOOL:${COMPOSIA_WARNINGS_AS_ERRORS}>:/WX>)

add_test(NAME layers COMMAND ${CMAKE_COMMAND} "-DGENERATOR=${CMAKE_GENERATOR}" "-DNINJA=${CMAKE_MAKE_PROGRAM}"
    "-DBUILD=${CMAKE_BINARY_DIR}" "-DUI_OBJECTS=$<TARGET_OBJECTS:composia>"
    "-DHEADER_OBJECTS=$<TARGET_OBJECTS:composia-header-check>" -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckLayers.cmake)
set_tests_properties(layers PROPERTIES LABELS core)

# The library with failure injection compiled in, for the application checks only.
composia_add_library(composia-testing)
target_compile_definitions(composia-testing PRIVATE COMPOSIA_TESTING)

# Signals, layout, and text measurement: no window or graphics device.
composia_test_target(composia-core-tests CoreTests.cpp)
composia_add_scenarios(composia-core-tests core CORE TIMEOUT 10 SCENARIOS signal layout text retained-text)

composia_test_target(composia-display-tests DisplayTests.cpp)
composia_add_scenarios(composia-display-tests display CORE WARP SCENARIOS panel image placeholder)

# The Application and its graphics device: replacement, WARP fallback, shutdown, and threading.
composia_test_target(composia-application-tests ApplicationTests.cpp composia-testing)
target_compile_definitions(composia-application-tests PRIVATE COMPOSIA_TESTING)
target_include_directories(composia-application-tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
composia_add_scenarios(composia-application-tests application TIMEOUT 20
    SCENARIOS transaction repeated failed sequential hardware-fallback shutdown callback-error wrong-thread)

# The system appearance, its changes, the dark title bar, and Button's painters.
composia_test_target(composia-appearance-tests AppearanceTests.cpp composia-testing)
target_compile_definitions(composia-appearance-tests PRIVATE COMPOSIA_TESTING)
target_include_directories(composia-appearance-tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(composia-appearance-tests PRIVATE dwmapi)
composia_add_scenarios(composia-appearance-tests appearance WARP SCENARIOS system changes title-bar button-painter button-default)

# Window and message loop lifetime.
composia_test_target(composia-window-tests WindowTests.cpp)
composia_add_scenarios(composia-window-tests window TIMEOUT 15
    SCENARIOS closed closed-parent secondary-close secondary-error quit-code callback-rethrow key-preview dialog-options retire)

# Borderless windows, sizing and transparent content.
composia_test_target(composia-frame-tests FrameTests.cpp)
target_link_libraries(composia-frame-tests PRIVATE dwmapi)
composia_add_scenarios(composia-frame-tests window WARP SCENARIOS frame transparent backdrop)

# The content of a new size, prepared before Windows applies it.
composia_test_target(composia-resize-tests ResizeTests.cpp composia-testing)
target_compile_definitions(composia-resize-tests PRIVATE COMPOSIA_TESTING)
target_include_directories(composia-resize-tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
composia_add_scenarios(composia-resize-tests resize WARP SCENARIOS content handlers closing updates children plain shape)

# An application window through its whole life in the message loop.
composia_test_target(composia-smoke-tests SmokeTests.cpp)
composia_add_scenarios(composia-smoke-tests smoke WARP SCENARIOS lifecycle)

# The mechanisms Window provides: pointer, focus, enabled state, rendering, accessibility, controls.
composia_test_target(composia-foundation-tests FoundationTests.cpp)
composia_add_scenarios(composia-foundation-tests foundation WARP
    SCENARIOS pointer focus render commit partial swapchain swapchain-resize accessible native)

# Shared composition panes, coordinated updates, and whole-window capture with a native EDIT.
composia_test_target(composia-pane-tests PaneTests.cpp)
composia_add_scenarios(composia-pane-tests pane WARP TIMEOUT 30 SCENARIOS arguments geometry visibility updates restrictions capture)

# Button input as Windows delivers it, and a UI Automation client in another apartment.
composia_test_target(composia-interaction-tests InteractionTests.cpp)
composia_add_scenarios(composia-interaction-tests interaction SCENARIOS input accessibility)

# Per-monitor DPI.
composia_test_target(composia-dpi-tests DpiTests.cpp)
composia_add_scenarios(composia-dpi-tests dpi WARP SCENARIOS monitors messages surfaces)

# Drawing into a window's composition surface.
composia_test_target(composia-surface-tests SurfaceTests.cpp)
composia_add_scenarios(composia-surface-tests surface WARP SCENARIOS pixels resize)

# The animation helpers, through composited pixels.
composia_test_target(composia-animation-tests AnimationTests.cpp)
composia_add_scenarios(composia-animation-tests animation WARP SCENARIOS helpers)

# Retained layout, routing, focus, and damage on the UI thread.
composia_test_target(composia-element-tests ElementTests.cpp)
composia_add_scenarios(composia-element-tests element CORE SCENARIOS layout alignment routing clipping cursors layout-hooks damage context-menu hover collapsed)
composia_test_target(composia-element-window-tests ElementWindowTests.cpp)
composia_add_scenarios(composia-element-window-tests element-window WARP SCENARIOS pixels lifetime navigation snapshot layout-draws layout-closes native-menu)
composia_add_scenarios(composia-element-window-tests element-window SCENARIOS hosted hosted-teardown focus-cues focus-keeping tooltips visuals)

# Popups in windows of their own: placement, showing, closing, and their menu events.
composia_test_target(composia-popup-window-tests PopupWindowTests.cpp)
target_include_directories(composia-popup-window-tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
composia_add_scenarios(composia-popup-window-tests popup-window CORE SCENARIOS placement)
composia_add_scenarios(composia-popup-window-tests popup-window WARP SCENARIOS showing closing)
composia_add_scenarios(composia-popup-window-tests popup-window SCENARIOS automation dismissal anchor nested owner)

composia_test_target(composia-timer-tests TimerTests.cpp)
composia_add_scenarios(composia-timer-tests timer SCENARIOS basics errors)

composia_test_target(composia-text-box-tests TextBoxTests.cpp)
composia_add_scenarios(composia-text-box-tests text-box WARP SCENARIOS editing rendering rich view)
composia_add_scenarios(composia-text-box-tests text-box SCENARIOS accessibility accessibility-moved automation-ranges clipboard composition cursor password rich-automation)
composia_test_target(composia-element-accessibility-tests ElementAccessibilityTests.cpp)
composia_add_scenarios(composia-element-accessibility-tests element-accessibility WARP SCENARIOS inspect fragments)
composia_add_scenarios(composia-element-accessibility-tests element-accessibility CORE SCENARIOS selection)
composia_add_scenarios(composia-element-accessibility-tests element-accessibility SCENARIOS relations)

set(COMPOSIA_TEST_NVDA "" CACHE FILEPATH "Portable NVDA executable for screen-reader testing")
set(COMPOSIA_TEST_ACCCHECK "" CACHE FILEPATH "Windows SDK AccCheckConsole executable for accessibility inspection")
if(COMPOSIA_TEST_NVDA AND COMPOSIA_TEST_ACCCHECK)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME accessibility-tools COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/accessibility_tools.py"
        --fixture $<TARGET_FILE:composia-element-accessibility-tests>
        --nvda "${COMPOSIA_TEST_NVDA}" --checker "${COMPOSIA_TEST_ACCCHECK}")
    set_tests_properties(accessibility-tools PROPERTIES LABELS desktop RUN_SERIAL TRUE TIMEOUT 120)
endif()

# Optional appearance-independent controls.
if(COMPOSIA_BUILD_CONTROLS)
    composia_test_target(composia-stress-tests StressTests.cpp Composia::Controls)
    composia_add_scenarios(composia-stress-tests stress CORE TIMEOUT 120 SCENARIOS lifetime)
    composia_test_target(composia-controls-tests ControlsTests.cpp Composia::Controls)
    composia_add_scenarios(composia-controls-tests controls CORE SCENARIOS progress)
    composia_add_scenarios(composia-controls-tests controls CORE SCENARIOS behaviour virtualization multiselect popup choices scrolled separators positions checks stays-open roles style scrollbar context heights current tree replace content disclosure)
    composia_test_target(composia-control-window-tests ControlWindowTests.cpp Composia::Controls)
    composia_add_scenarios(composia-control-window-tests controls WARP SCENARIOS interaction selection-providers row-drag tokens scrollbar-drawing separator-drawing menu-states overlay live-rows caption-button)
    composia_add_scenarios(composia-control-window-tests controls SCENARIOS dropdown-window menu-window context-menu auto-suggest)
    if(COMPOSIA_TEST_NVDA AND COMPOSIA_TEST_ACCCHECK)
        add_test(NAME accessibility-playback COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/accessibility_tools.py" --playback
            --fixture $<TARGET_FILE:composia-control-window-tests>
            --nvda "${COMPOSIA_TEST_NVDA}" --checker "${COMPOSIA_TEST_ACCCHECK}")
        set_tests_properties(accessibility-playback PROPERTIES LABELS desktop RUN_SERIAL TRUE TIMEOUT 120)
    endif()
endif()

# Sparse virtual surfaces.
composia_test_target(composia-virtual-tests VirtualSurfaceTests.cpp)
composia_add_scenarios(composia-virtual-tests virtual WARP TIMEOUT 40 SCENARIOS sparse-cache partial-updates window-pixels)
composia_add_scenarios(composia-virtual-tests virtual TIMEOUT 20 SCENARIOS arguments)

# Direct3D textures in the visual tree, where the system supports composition textures.
composia_test_target(composia-texture-tests TextureTests.cpp)
composia_add_scenarios(composia-texture-tests texture WARP SCENARIOS surface)

# Windows Graphics Capture of a window and of a monitor.
composia_test_target(composia-capture-tests CaptureTests.cpp)
composia_add_scenarios(composia-capture-tests capture WARP TIMEOUT 40 SCENARIOS window monitor)

# WARP keeps the pull-request checks independent of a particular graphics adapter.
set_property(TEST foundation-focus-warp element-window-pixels-warp element-window-navigation-warp
    popup-window-closing-warp APPEND PROPERTY LABELS smoke)
if(COMPOSIA_BUILD_CONTROLS)
    set_property(TEST controls-selection-providers-warp APPEND PROPERTY LABELS smoke)
endif()

if(COMPOSIA_ASAN)
    file(COPY "${asanDir}/clang_rt.asan_dynamic-x86_64.dll" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")
    return() # Instrumented libraries are private to this build.
endif()

# The installed package, relocated, consumed through find_package.
add_test(NAME package-consumer COMMAND ${CMAKE_COMMAND}
    -DEXPECT_CONTROLS=${COMPOSIA_BUILD_CONTROLS}
    -DBINARY_DIR=${PROJECT_BINARY_DIR} -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DCONFIG=$<CONFIG> -DCOMPILER=${CMAKE_CXX_COMPILER}
    -DTOOLCHAIN=${CMAKE_TOOLCHAIN_FILE} -DVCPKG_INSTALLED_DIR=${VCPKG_INSTALLED_DIR}
    -DTRIPLET=${VCPKG_TARGET_TRIPLET} -DRUNTIME=${CMAKE_MSVC_RUNTIME_LIBRARY}
    -P ${CMAKE_CURRENT_SOURCE_DIR}/PackageTest.cmake)
set_tests_properties(package-consumer PROPERTIES TIMEOUT 300 LABELS core RUN_SERIAL TRUE)

# The source tree, added to another build with add_subdirectory.
add_test(NAME subproject-consumer COMMAND ${CMAKE_COMMAND}
    -DBINARY_DIR=${PROJECT_BINARY_DIR} -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DCONFIG=$<CONFIG> -DCOMPILER=${CMAKE_CXX_COMPILER}
    -DTOOLCHAIN=${CMAKE_TOOLCHAIN_FILE} -DVCPKG_INSTALLED_DIR=${VCPKG_INSTALLED_DIR}
    -DTRIPLET=${VCPKG_TARGET_TRIPLET} -P ${CMAKE_CURRENT_SOURCE_DIR}/SubprojectTest.cmake)
set_tests_properties(subproject-consumer PROPERTIES TIMEOUT 300 LABELS core RUN_SERIAL TRUE)

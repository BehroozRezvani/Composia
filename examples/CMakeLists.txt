# Standalone programs that use only the public headers and Composia::UI.
function(composia_example target source)
    add_executable(${target} WIN32 ${source} ${COMPOSIA_MANIFEST})
    target_link_libraries(${target} PRIVATE Composia::UI ${ARGN})
    target_compile_options(${target} PRIVATE /W4 $<$<BOOL:${COMPOSIA_WARNINGS_AS_ERRORS}>:/WX>)
endfunction()

# The smallest complete program: a drawn window and a Button. The README shows it.
composia_example(composia-hello-example hello/main.cpp)
# Text in a composition canvas, hosted EDIT controls and a check box, a Button, and an accessible slider.
composia_example(composia-inputs-example inputs/main.cpp)
# Direct3D 11 content in a swap chain surface, presented only when it changes.
composia_example(composia-gpu-example gpu/main.cpp d3dcompiler)
enable_language(RC)
add_subdirectory(clock)
composia_example(composia-editor editor/main.cpp comdlg32 shell32)
target_sources(composia-editor PRIVATE editor/Editor.cpp editor/Document.cpp editor/Editor.rc)
if(COMPOSIA_BUILD_CONTROLS)
    add_subdirectory(atlas)
    add_subdirectory(lens)
    composia_example(composia-controls-example controls/main.cpp Composia::Controls)
endif()

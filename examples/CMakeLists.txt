# Standalone programs using only the public targets and headers.
function(composia_example target source)
    add_executable(${target} WIN32 ${source} ${COMPOSIA_MANIFEST})
    target_link_libraries(${target} PRIVATE Composia::UI ${ARGN})
    target_compile_options(${target} PRIVATE /W4 $<$<BOOL:${COMPOSIA_WARNINGS_AS_ERRORS}>:/WX>)
endfunction()

enable_language(RC)
add_subdirectory(clock)
if(COMPOSIA_BUILD_CONTROLS)
    add_subdirectory(atlas)
    add_subdirectory(editor)
    add_subdirectory(lens)
endif()

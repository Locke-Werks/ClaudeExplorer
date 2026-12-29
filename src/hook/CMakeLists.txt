cx_configure_rc(CX_HOOK_RC "cxhook" "cxhook.exe" "Claude Explorer hook receiver")

add_executable(cxhook
    main.cpp
    hook.cpp
    "${CX_HOOK_RC}"
)

# Console subsystem. WIN32_EXECUTABLE is forced off rather than left alone
# because qt_add_executable(... WIN32) in the viewer sets it ON for the whole
# tree, and a hook receiver built as a GUI app writes its diagnostics nowhere.
set_target_properties(cxhook PROPERTIES
    OUTPUT_NAME "cxhook"
    WIN32_EXECUTABLE OFF
)

target_link_libraries(cxhook PRIVATE cx_core)

cx_apply_warnings(cxhook)

if(CX_HARDENING)
    cx_apply_hardening(cxhook)
endif()

cx_embed_manifest(cxhook "${CX_MANIFEST}")

install(TARGETS cxhook RUNTIME DESTINATION .)

# --------------------------------------------------- the same one for Wetware
if(NOT CX_BUILD_WETWARE)
    return()
endif()

cx_configure_rc(WET_HOOK_RC "wethook" "wethook.exe" "Wetware hook receiver" WETWARE)

# The sources of cx_core again instead of the library, because this one links the
# static runtime. Wetware's installer runs it before the rest of the payload is
# on the disk, the runtime DLLs among it.
set(_core "${CMAKE_SOURCE_DIR}/src/core")
add_executable(wethook
    wethook_main.cpp
    hook.cpp
    setup.cpp
    "${_core}/json.cpp"
    "${_core}/strutil.cpp"
    "${_core}/tool_summary.cpp"
    "${WET_HOOK_RC}"
)
target_include_directories(wethook PRIVATE "${_core}")
target_compile_definitions(wethook PRIVATE CX_HOOK_WETWARE)
set_target_properties(wethook PROPERTIES
    WIN32_EXECUTABLE OFF
    AUTOMOC OFF
    AUTORCC OFF
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)

# The restart manager is for one verb of the installer. The receiver runs on
# every tool call and does not load it.
target_link_libraries(wethook PRIVATE shell32 ole32 advapi32 rstrtmgr delayimp)
target_link_options(wethook PRIVATE /DELAYLOAD:rstrtmgr.dll)

cx_apply_warnings(wethook)
if(CX_HARDENING)
    cx_apply_hardening(wethook)
endif()
cx_embed_manifest(wethook "${CMAKE_CURRENT_SOURCE_DIR}/wethook.manifest")

# No install() for it: that would put it into Claude Explorer's payload.
# scripts/stage-wetware.ps1 collects Wetware's.

if(CX_BUILD_TESTS)
    add_executable(wethook_standin WIN32 standin.cpp)
    target_link_libraries(wethook_standin PRIVATE shell32 user32)
    cx_apply_warnings(wethook_standin)
    set_target_properties(wethook_standin PROPERTIES
        AUTOMOC OFF
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests"
    )
endif()

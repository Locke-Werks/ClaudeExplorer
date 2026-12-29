# The parts put together. Everything but main is a library, for the tests.
foreach(_need wet_feed wet_render wet_looks wet_stage wet_host wet_pause wet_shell)
    if(NOT TARGET ${_need})
        message(STATUS "Wetware: no app, it needs ${_need}")
        return()
    endif()
endforeach()

wet_library(wet_app
    SOURCES
        budget.cpp
        frame_clock.cpp
        frame_stats.cpp
        render_loop.cpp
    LINK
        avrt
        wet_host
        wet_render
        wet_stage
)

cx_configure_rc(WET_APP_RC "Wetware" "Wetware.exe" "Wetware" WETWARE)

add_executable(Wetware WIN32 main.cpp "${WET_APP_RC}")
target_link_libraries(Wetware PRIVATE wet_app wet_looks wet_feed wet_pause wet_shell ole32 user32)
cx_apply_warnings(Wetware)
if(CX_HARDENING)
    cx_apply_hardening(Wetware)
endif()
cx_embed_manifest(Wetware "${CMAKE_CURRENT_SOURCE_DIR}/wetware.manifest")

# No install() for it: that would put it into Claude Explorer's payload.

cx_configure_rc(CX_GUI_RC "ClaudeExplorer" "ClaudeExplorer.exe" "Claude Explorer")

# What reads the sessions and folds them into a board. No widgets and no Qt, so
# anything else that wants to show them can link it.
add_library(cx_sessions STATIC
    agent_board.cpp
    claude_state.cpp
    claude_files.cpp
    message_finder.cpp
    replay_timeline.cpp
    transcript_usage.cpp
)

target_include_directories(cx_sessions PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cx_sessions PUBLIC cx_core)

# Everything else but main and the resources, apart from the executable so that
# the tests can link it.
add_library(cx_view STATIC
    explorer_window.cpp
    desktop_wallpaper.cpp
    board_watcher.cpp
    node_explorer_panel.cpp
    node_effects.cpp
    attention_watch.cpp
    node_graph.cpp
    conflict_edges.cpp
    replay_controller.cpp
    replay_hud.cpp
    theme_qt.cpp
    work_marks.cpp
)

target_link_libraries(cx_view PUBLIC
    cx_sessions
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    user32
)

qt_add_executable(ClaudeExplorer WIN32
    main.cpp
    resources.qrc
    "${CX_GUI_RC}"
)

target_link_libraries(ClaudeExplorer PRIVATE cx_view)

foreach(_target cx_sessions cx_view ClaudeExplorer)
    cx_apply_warnings(${_target})

    if(CX_HARDENING)
        cx_apply_hardening(${_target})
    endif()
endforeach()

cx_embed_manifest(ClaudeExplorer "${CX_MANIFEST}")
cx_deploy_qt(ClaudeExplorer)

install(TARGETS ClaudeExplorer RUNTIME DESTINATION .)

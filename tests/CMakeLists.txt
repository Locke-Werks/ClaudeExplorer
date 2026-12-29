# The viewer's tests. The hook receiver has scripts/test-hooks.ps1.
#
# They read made-up sessions and folders of their own, never ~/.claude, and paint
# into images: the offscreen platform puts no window on the desktop.

find_package(Qt6 6.5 REQUIRED COMPONENTS Test)
get_target_property(_cx_qmake Qt6::qmake IMPORTED_LOCATION)
get_filename_component(_cx_qt_bin "${_cx_qmake}" DIRECTORY)

function(cx_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE cx_view Qt6::Test)
    cx_apply_warnings(${name})

    # Not beside the viewer, whose folder is what gets staged and shipped.
    set_target_properties(${name} PROPERTIES
        WIN32_EXECUTABLE OFF
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests"
    )

    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES
        TIMEOUT 120
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_cx_qt_bin}"
    )
endfunction()

cx_add_test(test_board)
cx_add_test(test_messages)
cx_add_test(test_sessions)
cx_add_test(test_canvas)

# Wetware's tests, without Qt. Each test_*.cpp is a program of its own and the
# ctest name wetware_*. What a test links beyond the default set goes in
# WETWARE_LINK_<file name>, set below.
#
# None of them shows a window, reads ~/.claude or needs a graphics card.

add_library(wet_check STATIC check_main.cpp scenes.cpp)
target_include_directories(wet_check PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(wet_check PUBLIC wet_scene wet_draw)
cx_apply_warnings(wet_check)

# Not a test: draws a look into a PNG while someone works on it.
if(TARGET wet_feed AND TARGET wet_render AND TARGET wet_looks AND TARGET wet_stage)
    add_executable(wetshot wetshot.cpp)
    target_link_libraries(wetshot PRIVATE wet_check wet_feed wet_render wet_looks wet_stage)
    cx_apply_warnings(wetshot)
    set_target_properties(wetshot PROPERTIES
        WIN32_EXECUTABLE OFF
        AUTOMOC OFF
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests"
    )
endif()

file(GLOB _tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp")

set(WETWARE_LINK_test_scene   wet_feed)
set(WETWARE_LINK_test_feed    wet_feed)
set(WETWARE_LINK_test_motion  wet_draw)
set(WETWARE_LINK_test_quiet   wet_draw)
set(WETWARE_LINK_test_render  wet_render)
set(WETWARE_LINK_test_solids  wet_render)
set(WETWARE_LINK_test_looks   wet_looks)
set(WETWARE_LINK_test_symbiont wet_looks)
set(WETWARE_LINK_test_symbiont_text wet_looks wet_stage wet_render)
# It calls the parts of that look, which are only there when the look is built.
if(NOT "symbiont" IN_LIST WETWARE_LOOKS)
    list(FILTER _tests EXCLUDE REGEX "test_symbiont")
endif()
set(WETWARE_LINK_test_stage   wet_looks wet_stage)
set(WETWARE_LINK_test_switching wet_looks wet_stage wet_render)
set(WETWARE_LINK_test_host   wet_host)
set(WETWARE_LINK_test_pause   wet_pause)
set(WETWARE_LINK_test_shell   wet_shell)
set(WETWARE_LINK_test_app     wet_app wet_looks)
set(WETWARE_LINK_test_missed_messages wet_feed)
set(WETWARE_LINK_test_records wet_feed)

foreach(_file IN LISTS _tests)
    get_filename_component(_name "${_file}" NAME_WE)
    string(REGEX REPLACE "^test_" "wetware_" _test "${_name}")

    # Only with a WETWARE_PARTS that leaves some out.
    set(_missing "")
    foreach(_lib IN LISTS WETWARE_LINK_${_name})
        if(NOT TARGET ${_lib})
            list(APPEND _missing ${_lib})
        endif()
    endforeach()
    if(_missing)
        message(STATUS "Wetware: no ${_test}, it needs ${_missing}")
        continue()
    endif()

    add_executable(${_test} "${_file}")
    target_link_libraries(${_test} PRIVATE wet_check ${WETWARE_LINK_${_name}})
    target_compile_definitions(${_test} PRIVATE
        WETWARE_SOURCE_DIR="${CMAKE_SOURCE_DIR}/src/wetware"
        WETWARE_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    cx_apply_warnings(${_test})
    set_target_properties(${_test} PROPERTIES
        WIN32_EXECUTABLE OFF
        AUTOMOC OFF
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests"
    )
    if(_test STREQUAL "wetware_looks")
        # One run for each look, so that the time limit holds for one of them.
        foreach(_id IN LISTS WETWARE_LOOKS)
            if(NOT EXISTS "${CMAKE_SOURCE_DIR}/src/wetware/looks/look_${_id}.cpp")
                continue()
            endif()
            add_test(NAME ${_test}_${_id} COMMAND ${_test})
            set_tests_properties(${_test}_${_id} PROPERTIES
                TIMEOUT 300
                ENVIRONMENT "WETWARE_TEST_LOOK=${_id}"
            )
        endforeach()
    else()
        add_test(NAME ${_test} COMMAND ${_test})
        set_tests_properties(${_test} PROPERTIES TIMEOUT 300)
    endif()
endforeach()

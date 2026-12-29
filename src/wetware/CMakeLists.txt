# Wetware, the wallpaper. No Qt anywhere in here.
#
# One library for each part, so that each can be tested without the others:
#
#   scene    what is on screen, as data
#   feed     reads the sessions and publishes scenes
#   draw     the canvas, places, panels, messages
#   render   Direct3D 11
#   looks    eight of them, on draw alone
#   stage    layouts, transitions and the clock of one picture
#   host     the place behind the icons, monitors, swap chains
#   pause    when nobody can see it
#   shell    tray, settings
include(WetwareVersion)

set(CMAKE_AUTOMOC OFF)
set(CMAKE_AUTORCC OFF)

function(wet_library name)
    cmake_parse_arguments(A "" "" "SOURCES;LINK" ${ARGN})
    add_library(${name} STATIC ${A_SOURCES})
    target_include_directories(${name} PUBLIC "${CMAKE_SOURCE_DIR}/src/wetware")
    target_link_libraries(${name} PUBLIC ${A_LINK})
    cx_apply_warnings(${name})
    if(CX_HARDENING)
        cx_apply_hardening(${name})
    endif()
endfunction()

# A build of a few parts only, for work on one of them. Tests of the others are
# left out as well.
set(WETWARE_PARTS "scene;feed;draw;render;looks;stage;host;pause;shell;app" CACHE STRING
    "Which parts of Wetware to build")

foreach(_part IN LISTS WETWARE_PARTS)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_part}/CMakeLists.txt")
        add_subdirectory(${_part})
    endif()
endforeach()

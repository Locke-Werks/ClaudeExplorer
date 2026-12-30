include(Shaders)

# look_<id>.cpp, and bg_<id>.hlsl for a look with a background of its own, whose
# psBackground becomes kBg_<id>. The order in the menu is in looks.cpp.
set(WETWARE_LOOKS "cortex;substrate;orrery;cerebrum;arcology;slipstream;ridgeline;abyss;classic" CACHE STRING
    "Which looks to build, for work on one of them")

set(_sources looks.cpp)
set(_defines "")
foreach(_id IN LISTS WETWARE_LOOKS)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/look_${_id}.cpp")
        message(STATUS "Wetware: no look ${_id}")
        continue()
    endif()
    list(APPEND _sources "look_${_id}.cpp")
    list(APPEND _defines "WET_LOOK_${_id}")
endforeach()

wet_library(wet_looks SOURCES ${_sources} LINK wet_draw)
target_compile_definitions(wet_looks PRIVATE ${_defines})

foreach(_id IN LISTS WETWARE_LOOKS)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bg_${_id}.hlsl")
        wet_compile_shader(wet_looks "${CMAKE_CURRENT_SOURCE_DIR}/bg_${_id}.hlsl"
            psBackground ps_5_0 "kBg_${_id}")
    endif()
endforeach()

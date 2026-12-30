include(Shaders)

# look_<id>.cpp, and bg_<id>.hlsl for a look with a background of its own, whose
# psBackground becomes kBg_<id>. The order in the menu is in looks.cpp.
#
# A look with solids has its shaders in a folder <id>, each only when it is needed:
#   surface.hlsl   the material of its solids     kSolid_<id>, kGlass_<id>
#                  with #define WET_BENDS as well  kVsSolid_<id>, kVsShadow_<id>
#   bg.hlsl        psBackground                   kBg_<id>
#   bake.hlsl      psBake, for Solids::bakes      kBake_<id>
# Every other .cpp in that folder is a part of the look as well.
set(WETWARE_LOOKS "cortex;substrate;orrery;cerebrum;arcology;slipstream;ridgeline;abyss;classic;symbiont" CACHE STRING
    "Which looks to build, for work on one of them")

set(_sources looks.cpp)
set(_defines "")
foreach(_id IN LISTS WETWARE_LOOKS)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/look_${_id}.cpp")
        message(STATUS "Wetware: no look ${_id}")
        continue()
    endif()
    list(APPEND _sources "look_${_id}.cpp")
    file(GLOB _parts CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${_id}/*.cpp")
    list(APPEND _sources ${_parts})
    list(APPEND _defines "WET_LOOK_${_id}")
endforeach()

wet_library(wet_looks SOURCES ${_sources} LINK wet_draw)
target_compile_definitions(wet_looks PRIVATE ${_defines})

foreach(_id IN LISTS WETWARE_LOOKS)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bg_${_id}.hlsl")
        wet_compile_shader(wet_looks "${CMAKE_CURRENT_SOURCE_DIR}/bg_${_id}.hlsl"
            psBackground ps_5_0 "kBg_${_id}")
    endif()

    set(_own "${CMAKE_CURRENT_SOURCE_DIR}/${_id}")
    # A shader that is added later is seen by the next build.
    file(GLOB _shaders CONFIGURE_DEPENDS "${_own}/*.hlsl")
    if("${_own}/bg.hlsl" IN_LIST _shaders)
        wet_compile_shader(wet_looks "${_own}/bg.hlsl" psBackground ps_5_0 "kBg_${_id}")
    endif()
    if("${_own}/bake.hlsl" IN_LIST _shaders)
        wet_compile_shader(wet_looks "${_own}/bake.hlsl" psBake ps_5_0 "kBake_${_id}")
    endif()
    if("${_own}/surface.hlsl" IN_LIST _shaders)
        set(_solid "${WET_SHADER_DIR}/solid.hlsl")
        wet_compile_shader(wet_looks "${_solid}" psSolid ps_5_0 "kSolid_${_id}" INCLUDE "${_own}")
        wet_compile_shader(wet_looks "${_solid}" psGlass ps_5_0 "kGlass_${_id}" INCLUDE "${_own}")
        file(STRINGS "${_own}/surface.hlsl" _bends REGEX "^#define WET_BENDS")
        if(_bends)
            wet_compile_shader(wet_looks "${_solid}" vsSolid vs_5_0 "kVsSolid_${_id}" INCLUDE "${_own}")
            wet_compile_shader(wet_looks "${_solid}" vsShadow vs_5_0 "kVsShadow_${_id}" INCLUDE "${_own}")
        endif()
    endif()
endforeach()

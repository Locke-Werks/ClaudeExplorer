include(Shaders)

set(_fonts "")
foreach(_font SemiBold Regular)
    set(_ttf "${CMAKE_SOURCE_DIR}/assets/fonts/ChakraPetch-${_font}.ttf")
    set(_cpp "${CMAKE_CURRENT_BINARY_DIR}/font_${_font}.cpp")
    add_custom_command(
        OUTPUT "${_cpp}"
        COMMAND "${CMAKE_COMMAND}" "-DINPUT=${_ttf}" "-DOUTPUT=${_cpp}" "-DNAME=kChakra${_font}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake"
        DEPENDS "${_ttf}" "${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake"
        COMMENT "Font ChakraPetch-${_font}"
        VERBATIM
    )
    list(APPEND _fonts "${_cpp}")
endforeach()

wet_library(wet_render
    SOURCES
        atlas.cpp
        card.cpp
        fonts.cpp
        png.cpp
        renderer.cpp
        solid_pass.cpp
        ${_fonts}
    LINK
        wet_scene
        d3d11
        dwrite
        dxgi
        dxguid
        ole32
        windowscodecs
)

set(_dir "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
wet_compile_shader(wet_render "${_dir}/haze.hlsl"      vsFull     vs_5_0 kVsFull)
wet_compile_shader(wet_render "${_dir}/haze.hlsl"      psHaze     ps_5_0 kPsHaze)
wet_compile_shader(wet_render "${_dir}/instances.hlsl" vsInst     vs_5_0 kVsInst)
wet_compile_shader(wet_render "${_dir}/instances.hlsl" psInst     ps_5_0 kPsInst)
wet_compile_shader(wet_render "${_dir}/particles.hlsl" vsParticle vs_5_0 kVsParticle)
wet_compile_shader(wet_render "${_dir}/particles.hlsl" psParticle ps_5_0 kPsParticle)
wet_compile_shader(wet_render "${_dir}/passes.hlsl"    psDown     ps_5_0 kPsDown)
wet_compile_shader(wet_render "${_dir}/passes.hlsl"    psUp       ps_5_0 kPsUp)
wet_compile_shader(wet_render "${_dir}/passes.hlsl"    psUpAdd    ps_5_0 kPsUpAdd)
wet_compile_shader(wet_render "${_dir}/passes.hlsl"    psShafts   ps_5_0 kPsShafts)
wet_compile_shader(wet_render "${_dir}/passes.hlsl"    psTrailOld ps_5_0 kPsTrailOld)
wet_compile_shader(wet_render "${_dir}/passes.hlsl"    psAdd      ps_5_0 kPsAdd)
wet_compile_shader(wet_render "${_dir}/passes.hlsl"    psDim      ps_5_0 kPsDim)
wet_compile_shader(wet_render "${_dir}/final.hlsl"     psFinal    ps_5_0 kPsFinal)

# For looks with solids. The others keep the shaders above, which know nothing of depth.
wet_compile_shader(wet_render "${_dir}/instances.hlsl" vsInst     vs_5_0 kVsInstDeep     DEFINES WET_SOLID)
wet_compile_shader(wet_render "${_dir}/instances.hlsl" psInst     ps_5_0 kPsInstDeep     DEFINES WET_SOLID)
wet_compile_shader(wet_render "${_dir}/particles.hlsl" vsParticle vs_5_0 kVsParticleDeep DEFINES WET_SOLID)
foreach(_name Solid Shadow)
    wet_compile_shader(wet_render "${_dir}/solid.hlsl" vs${_name} vs_5_0 kVs${_name} INCLUDE "${_dir}/plain")
endforeach()
foreach(_name Prepass Ao AoBlur Solid Glass Resolve)
    wet_compile_shader(wet_render "${_dir}/solid.hlsl" ps${_name} ps_5_0 kPs${_name} INCLUDE "${_dir}/plain")
endforeach()

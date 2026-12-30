# Shaders are compiled by fxc during the build and end up as byte arrays in
# headers. The program needs no shader compiler and no shader files.
#
#   wet_compile_shader(target file.hlsl entry profile variable
#                      [INCLUDE folder] [DEFINES name...])
#
# gives `target` the header "<variable>.h" with `const BYTE variable[]`. BYTE
# comes from windows.h, which has to be included first. Shaders outside of
# render/shaders find common.hlsli there.

include_guard(GLOBAL)

set(WET_SHADER_DIR "${CMAKE_CURRENT_LIST_DIR}/../src/wetware/render/shaders")
cmake_path(NORMAL_PATH WET_SHADER_DIR)
# This file is read once, in whichever folder includes it first, and the functions
# below run in others, where an ordinary variable would be empty.
set(WET_SHADER_DIR "${WET_SHADER_DIR}" CACHE INTERNAL "")

# The SDK of the build first. WindowsSdkVerBinPath is set in a developer prompt,
# which Ninja builds run in. The newest installed SDK is the last resort.
set(_wet_fxc_hints "")
cmake_host_system_information(RESULT _wet_kits
    QUERY WINDOWS_REGISTRY "HKLM/SOFTWARE/Microsoft/Windows Kits/Installed Roots"
    VALUE KitsRoot10 VIEW BOTH)
if(NOT _wet_kits)
    set(_wet_kits "$ENV{ProgramFiles\(x86\)}/Windows Kits/10")
endif()
file(TO_CMAKE_PATH "${_wet_kits}" _wet_kits)
string(REGEX REPLACE "/$" "" _wet_kits "${_wet_kits}")
if(CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION)
    list(APPEND _wet_fxc_hints "${_wet_kits}/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64")
endif()
if(DEFINED ENV{WindowsSdkVerBinPath})
    file(TO_CMAKE_PATH "$ENV{WindowsSdkVerBinPath}" _wet_sdk_bin)
    string(REGEX REPLACE "/$" "" _wet_sdk_bin "${_wet_sdk_bin}")
    list(APPEND _wet_fxc_hints "${_wet_sdk_bin}/x64")
endif()
file(GLOB _wet_sdks "${_wet_kits}/bin/10.*/x64/fxc.exe")
list(SORT _wet_sdks COMPARE NATURAL ORDER DESCENDING)
foreach(_sdk IN LISTS _wet_sdks)
    cmake_path(GET _sdk PARENT_PATH _sdk)
    list(APPEND _wet_fxc_hints "${_sdk}")
endforeach()

find_program(WET_FXC fxc HINTS ${_wet_fxc_hints} DOC "The shader compiler of the Windows SDK")
if(NOT WET_FXC)
    message(FATAL_ERROR "fxc.exe not found. It is part of the Windows SDK.")
endif()

# fxc cannot write a dependency file, so the includes are read here. Each file is
# also a dependency of the configure step: a new #include is seen at once.
function(_wet_shader_includes file dirs out_var)
    set(_seen "")
    set(_open "${file}")
    while(_open)
        list(POP_FRONT _open _file)
        if(_file IN_LIST _seen OR NOT EXISTS "${_file}")
            continue()
        endif()
        list(APPEND _seen "${_file}")
        cmake_path(GET _file PARENT_PATH _dir)
        file(STRINGS "${_file}" _lines REGEX "^[ \t]*#[ \t]*include[ \t]+\"")
        foreach(_line IN LISTS _lines)
            string(REGEX REPLACE "^[^\"]*\"([^\"]+)\".*$" "\\1" _name "${_line}")
            foreach(_place IN ITEMS "${_dir}" ${dirs} "${WET_SHADER_DIR}")
                if(EXISTS "${_place}/${_name}")
                    list(APPEND _open "${_place}/${_name}")
                    break()
                endif()
            endforeach()
        endforeach()
    endwhile()
    set(${out_var} "${_seen}" PARENT_SCOPE)
endfunction()

function(wet_compile_shader target file entry profile variable)
    cmake_parse_arguments(A "" "INCLUDE" "DEFINES" ${ARGN})
    cmake_path(ABSOLUTE_PATH file BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE)
    set(_more "")
    if(A_INCLUDE)
        list(APPEND _more /I "${A_INCLUDE}")
    endif()
    foreach(_define IN LISTS A_DEFINES)
        list(APPEND _more /D "${_define}=1")
    endforeach()
    _wet_shader_includes("${file}" "${A_INCLUDE}" _depends)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_depends})

    set(_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
    set(_header "${_dir}/${variable}.h")
    file(MAKE_DIRECTORY "${_dir}")

    add_custom_command(
        OUTPUT "${_header}"
        COMMAND "${WET_FXC}" /nologo /WX /O3 /Qstrip_debug /Qstrip_reflect
                /T ${profile} /E ${entry} /Vn ${variable}
                ${_more} /I "${WET_SHADER_DIR}" /Fh "${_header}" "${file}"
        DEPENDS ${_depends} "${WET_FXC}"
        COMMENT "Shader ${variable}"
        VERBATIM
    )
    target_sources(${target} PRIVATE "${_header}")
    target_include_directories(${target} PRIVATE "${_dir}")
endfunction()

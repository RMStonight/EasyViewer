cmake_minimum_required(VERSION 3.24)
if(NOT CMAKE_HOST_WIN32 OR NOT config STREQUAL "Release" OR NOT EXISTS "${app}")
    message(FATAL_ERROR "Use the stage_win11 target with a Windows Release build.")
endif()
find_program(scanner dumpbin HINTS "${tools}" REQUIRED)
set(CMAKE_GET_RUNTIME_DEPENDENCIES_PLATFORM "windows+pe")
set(CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL dumpbin)
set(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND "${scanner}")
set(deploy "${qt_bin}/windeployqt.exe")
if(NOT EXISTS "${deploy}")
    message(FATAL_ERROR "Missing windeployqt next to the linked Qt runtime.")
endif()
string(TIMESTAMP stamp "%Y%m%d-%H%M%S")
set(package "${output}/EasyViewer-${version}-${stamp}")
set(dest "${output}/.building-${stamp}")
if(EXISTS "${package}" OR EXISTS "${dest}")
    message(FATAL_ERROR "Refusing to overwrite an existing build for ${stamp}")
endif()
file(MAKE_DIRECTORY "${dest}")
set(exe "${dest}/EasyViewer.exe")
file(COPY_FILE "${app}" "${exe}")
set(tool_dirs "${qt_bin};${occ_bin}")
if(extra)
    list(APPEND tool_dirs ${extra})
endif()
set(ENV{PATH} "${tool_dirs};$ENV{PATH}")
# A supported x64 Visual C++ Redistributable is a prerequisite on the test PC.
execute_process(COMMAND "${deploy}" --release --no-compiler-runtime --no-translations
    --no-patchqt --no-system-d3d-compiler --no-system-dxc-compiler
    --skip-plugin-types generic,networkinformation,tls
    --dir "${dest}" "${exe}" COMMAND_ERROR_IS_FATAL ANY)
file(WRITE "${dest}/qt.conf" "[Paths]\nPrefix=.\nPlugins=.\n")

# windeployqt knows Qt plugins, but not the entire OCCT / third-party graph.
# Fail on conflicts or unresolved imports. The second pass excludes SDK directories.
function(scan result)
    file(GLOB_RECURSE modules "${dest}/*.dll")
    file(GET_RUNTIME_DEPENDENCIES
        EXECUTABLES "${exe}" LIBRARIES ${modules}
        DIRECTORIES "${dest}" ${ARGN}
        # CMake matches PE imports in lower case. Some SDKs also carry VC
        # runtime DLLs. Use the machine's installed redistributable, as for
        # windeployqt above, without copying either SDK or OS runtime files.
        PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-" "^ucrtbase[.]dll$"
            "^(msvcp140|vcruntime140|concrt140|vcomp140|vccorlib140|vcamp140)(_[a-z0-9_]+)?[.]dll$"
        POST_EXCLUDE_REGEXES [=[[/\\][Ss][Yy][Ss][Tt][Ee][Mm]32[/\\]]=]
            [=[[/\\][Ss][Yy][Ss][Ww][Oo][Ww]64[/\\]]=] [=[[/\\][Ww][Ii][Nn][Ss][Xx][Ss][/\\]]=]
        RESOLVED_DEPENDENCIES_VAR dependencies)
    set(${result} "${dependencies}" PARENT_SCOPE)
endfunction()

scan(found "${occ_bin}" ${extra})
foreach(dll IN LISTS found)
    cmake_path(IS_PREFIX dest "${dll}" NORMALIZE local)
    if(NOT local)
        get_filename_component(name "${dll}" NAME)
        if(EXISTS "${dest}/${name}")
            message(FATAL_ERROR "Conflicting dependencies for ${name}")
        endif()
        file(COPY_FILE "${dll}" "${dest}/${name}")
    endif()
endforeach()
scan(checked)
foreach(dll IN LISTS checked)
    cmake_path(IS_PREFIX dest "${dll}" NORMALIZE local)
    if(NOT local)
        message(FATAL_ERROR "External runtime dependency: ${dll}")
    endif()
endforeach()
foreach(folder BOPAlgo SHMessage Shaders StdResource Textures UnitsAPI XSMessage XSTEPResource)
    file(COPY "${occ_data}/${folder}" DESTINATION "${dest}/occt")
endforeach()
foreach(key platforms/qwindows.dll imageformats/qico.dll Qt6Core.dll Qt6Widgets.dll
        TKOpenGl.dll TKDESTEP.dll TKDEIGES.dll TKGeomBase.dll TKGeomAlgo.dll TKShHealing.dll)
    if(NOT EXISTS "${dest}/${key}")
        message(FATAL_ERROR "Missing staged component: ${key}")
    endif()
endforeach()
# A different OCCT installation on PATH can resolve the same DLL names.
# Compare the binary contents even when the dependency scan succeeded.
file(GLOB kernels "${dest}/TK*.dll")
foreach(kernel IN LISTS kernels)
    get_filename_component(name "${kernel}" NAME)
    file(SHA256 "${occ_bin}/${name}" expected)
    file(SHA256 "${kernel}" actual)
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "Wrong OCCT binary in stage: ${name}")
    endif()
endforeach()
file(GLOB_RECURSE files RELATIVE "${dest}" "${dest}/*")
foreach(name IN LISTS files)
    file(SHA256 "${dest}/${name}" digest)
    file(APPEND "${dest}/SHA256SUMS" "${digest}  ${name}\n")
endforeach()
file(RENAME "${dest}" "${package}" NO_REPLACE)
get_filename_component(folder "${package}" NAME)
file(WRITE "${output}/latest.txt" "${folder}\n")
message(STATUS "Local test copy only. Check licenses and verify offline on Windows: ${package}")

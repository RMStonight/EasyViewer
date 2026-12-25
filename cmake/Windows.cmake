# Only the Windows build includes this file. Use the very same imported
# targets for the link step, developer runtime and local deployment.
if(CMAKE_VERSION VERSION_LESS 3.25)
    message(FATAL_ERROR "Windows launch targets use cmake -E env --modify (CMake 3.25+).")
endif()
rcv_occt_target(occ_kernel TKernel)
foreach(runtime IN ITEMS Qt6::Core "${occ_kernel}")
    get_target_property(runtime_type "${runtime}" TYPE)
    if(runtime_type STREQUAL "STATIC_LIBRARY")
        message(FATAL_ERROR "The win11 preset expects a shared build of ${runtime}, with DLLs.")
    endif()
endforeach()
set(qt_bin "$<TARGET_FILE_DIR:Qt6::Core>")
set(occ_bin "$<TARGET_FILE_DIR:${occ_kernel}>")
set(RCV_OCCT_RESOURCES "${OpenCASCADE_RESOURCE_DIR}" CACHE PATH "Root containing Shaders and XSTEPResource")
set(RCV_EXTRA_DLL_DIRS "" CACHE STRING "Extra Windows DLL directories separated by semicolons")
set(occ_data "${RCV_OCCT_RESOURCES}")
foreach(key BOPAlgo/BOPAlgo.msg Textures/1d_elevation.rgb
        Shaders/Declarations.glsl XSTEPResource/STEP XSTEPResource/IGES StdResource/XCAF
        StdResource/MigrationSheet.txt XSMessage/XSTEP.us SHMessage/SHAPE.us UnitsAPI/Units.dat)
    if(NOT EXISTS "${occ_data}/${key}")
        message(FATAL_ERROR "Missing OCCT resource ${key}. Set RCV_OCCT_RESOURCES to the resource root.")
    endif()
endforeach()
foreach(directory IN LISTS RCV_EXTRA_DLL_DIRS)
    if(NOT IS_ABSOLUTE "${directory}" OR NOT IS_DIRECTORY "${directory}")
        message(FATAL_ERROR "RCV_EXTRA_DLL_DIRS must contain absolute, existing directories.")
    endif()
endforeach()

# The development executable can be launched from Visual Studio or via
# run_win11. Neither requires global changes to PATH or the OCCT environment.
set(runtime_dirs "${qt_bin};${occ_bin}")
if(RCV_EXTRA_DLL_DIRS)
    list(APPEND runtime_dirs ${RCV_EXTRA_DLL_DIRS})
endif()
set(runtime_env "PATH=${runtime_dirs};%PATH%\nCSF_OCCTResourcePath=${occ_data}")
set_target_properties(EasyViewer PROPERTIES VS_DEBUGGER_ENVIRONMENT "${runtime_env}")
# Keep the inherited PATH out of generated files. Prepend in reverse order
# so the matching Qt and OCCT builds take precedence over third-party DLLs.
list(REVERSE runtime_dirs)
set(runtime_command "${CMAKE_COMMAND}" -E env)
foreach(directory IN LISTS runtime_dirs)
    list(APPEND runtime_command --modify "PATH=path_list_prepend:${directory}")
endforeach()
list(APPEND runtime_command "CSF_OCCTResourcePath=${occ_data}"
    "CSF_STEPDefaults=${occ_data}/XSTEPResource" "CSF_XSMessage=${occ_data}/XSMessage" --)
add_custom_target(run_win11
    COMMAND ${runtime_command} "$<TARGET_FILE:EasyViewer>"
    DEPENDS EasyViewer VERBATIM USES_TERMINAL)

if(BUILD_TESTING)
    # Test the same Windows path, encoding and DPI settings as EasyViewer.
    get_property(targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS targets)
        if(target MATCHES "^rcv_")
            get_target_property(kind "${target}" TYPE)
            if(kind STREQUAL "EXECUTABLE")
                target_sources("${target}" PRIVATE "${PROJECT_SOURCE_DIR}/resources/windows/EasyViewer.manifest")
            endif()
        endif()
    endforeach()
    if(NOT DEFINED ENV{QT_QPA_FONTDIR} AND IS_DIRECTORY "$ENV{SystemRoot}/Fonts")
        file(TO_CMAKE_PATH "$ENV{SystemRoot}/Fonts" system_fonts)
        set_property(TEST document_transactions measure_panel APPEND PROPERTY ENVIRONMENT
            "QT_QPA_FONTDIR=${system_fonts}")
    endif()
    get_property(suite DIRECTORY PROPERTY TESTS)
    # QtTest otherwise routes diagnostics to the debugger when CTest pipes
    # the output on Windows. Preserve each assertion in the test log.
    set_property(TEST ${suite} APPEND PROPERTY ENVIRONMENT
        "QT_FORCE_STDERR_LOGGING=1"
        "CSF_OCCTResourcePath=${occ_data}" "CSF_ShadersDirectory=${occ_data}/Shaders"
        "CSF_STEPDefaults=${occ_data}/XSTEPResource" "CSF_IGESDefaults=${occ_data}/XSTEPResource"
        "CSF_XSMessage=${occ_data}/XSMessage" "CSF_SHMessage=${occ_data}/SHMessage"
        "CSF_XCAFDefaults=${occ_data}/StdResource" "CSF_StandardDefaults=${occ_data}/StdResource"
        "CSF_PluginDefaults=${occ_data}/StdResource" "CSF_StandardLiteDefaults=${occ_data}/StdResource")
    foreach(directory IN LISTS runtime_dirs)
        set_property(TEST ${suite} APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${directory}")
    endforeach()
endif()

get_filename_component(msvc_tools "${CMAKE_LINKER}" DIRECTORY)
add_custom_target(stage_win11
    COMMAND "${CMAKE_COMMAND}"
        "-Dapp=$<TARGET_FILE:EasyViewer>" "-Dconfig=$<CONFIG>"
        "-Dqt_bin=${qt_bin}" "-Docc_bin=${occ_bin}" "-Docc_data=${occ_data}"
        "-Dextra=${RCV_EXTRA_DLL_DIRS}" "-Dtools=${msvc_tools}"
        "-Doutput=${PROJECT_BINARY_DIR}/stage" "-Dversion=${PROJECT_VERSION}"
        -P "${PROJECT_SOURCE_DIR}/cmake/StageWindows.cmake"
    DEPENDS EasyViewer VERBATIM USES_TERMINAL)

# Adds a post-build step that assembles a self-contained runtime tree under
# <STAGE_DIR> using OBS Studio's native Windows layout:
#   <STAGE_DIR>/bin/64bit/obscam.exe (+ Qt6 & curated libobs/obs-deps DLLs)
#   <STAGE_DIR>/data/libobs/
#   <STAGE_DIR>/data/obs-plugins/<module>/
#   <STAGE_DIR>/obs-plugins/64bit/<module>.dll

function(obscam_configure_runtime_staging target)
    set(options "")
    set(oneValueArgs STAGE_DIR QT6_ROOT OBS_SDK_DIR OBS_DEPS_DIR SIGNED_HOOKS_DIR USE_SIGNED_HOOKS)
    set(multiValueArgs "")
    cmake_parse_arguments(PARSE_ARGV 1 ARG "${options}" "${oneValueArgs}" "${multiValueArgs}")

    find_program(OBSCAM_WINDEPLOYQT
        NAMES windeployqt
        HINTS "${ARG_QT6_ROOT}/bin"
        REQUIRED
    )

    set(_msvc_crt_dir "")
    if(MSVC)
        if(CMAKE_CXX_COMPILER)
            # Derive <VS>/VC/Redist/MSVC/<major.minor>*/x64/Microsoft.VC*.CRT
            # matching the active compiler toolset (works across VS 2022 and VS 2026).
            get_filename_component(_vc_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
            get_filename_component(_vc_dir "${_vc_dir}" DIRECTORY)
            get_filename_component(_vc_dir "${_vc_dir}" DIRECTORY)
            get_filename_component(_vc_ver_dir "${_vc_dir}" DIRECTORY)
            get_filename_component(_vc_ver_name "${_vc_ver_dir}" NAME)
            string(REGEX REPLACE "^([0-9]+\\.[0-9]+)\\..*$" "\\1" _vc_major_minor "${_vc_ver_name}")
            get_filename_component(_vc_root "${_vc_ver_dir}/../../.." ABSOLUTE)
            file(GLOB _crt_exact "${_vc_root}/Redist/MSVC/${_vc_major_minor}*/x64/Microsoft.VC*.CRT")
            if(_crt_exact)
                list(SORT _crt_exact)
                list(GET _crt_exact -1 _msvc_crt_dir)
            endif()
        endif()
        if(NOT _msvc_crt_dir AND DEFINED ENV{VCToolsRedistDir})
            file(TO_CMAKE_PATH "$ENV{VCToolsRedistDir}" _redist_root)
            file(GLOB _crt_candidates "${_redist_root}/x64/Microsoft.VC*.CRT")
            if(_crt_candidates)
                list(SORT _crt_candidates)
                list(GET _crt_candidates -1 _msvc_crt_dir)
            endif()
        endif()
        if(NOT _msvc_crt_dir AND _vc_root)
            file(GLOB _crt_any "${_vc_root}/Redist/MSVC/*/x64/Microsoft.VC*.CRT")
            if(_crt_any)
                list(SORT _crt_any)
                list(GET _crt_any -1 _msvc_crt_dir)
            endif()
        endif()
        message(STATUS "Obscam MSVC CRT redist dir: ${_msvc_crt_dir}")
    endif()

    set(_stage_script "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/StageRuntimeScript.cmake")

    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
            "-DSTAGE_DIR=${ARG_STAGE_DIR}"
            "-DQT6_ROOT=${ARG_QT6_ROOT}"
            "-DEXE_PATH=$<TARGET_FILE:${target}>"
            "-DCONFIG=$<CONFIG>"
            "-DWINDEPLOYQT=${OBSCAM_WINDEPLOYQT}"
            "-DMSVC_CRT_DIR=${_msvc_crt_dir}"
            "-DOBS_SDK_DIR=${ARG_OBS_SDK_DIR}"
            "-DOBS_DEPS_DIR=${ARG_OBS_DEPS_DIR}"
            "-DSIGNED_HOOKS_DIR=${ARG_SIGNED_HOOKS_DIR}"
            "-DUSE_SIGNED_HOOKS=${ARG_USE_SIGNED_HOOKS}"
            -P "${_stage_script}"
        COMMENT "Staging Obscam runtime into ${ARG_STAGE_DIR}"
        VERBATIM
    )
endfunction()

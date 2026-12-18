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

    set(_stage_script "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/StageRuntimeScript.cmake")

    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
            "-DSTAGE_DIR=${ARG_STAGE_DIR}"
            "-DQT6_ROOT=${ARG_QT6_ROOT}"
            "-DEXE_PATH=$<TARGET_FILE:${target}>"
            "-DCONFIG=$<CONFIG>"
            "-DWINDEPLOYQT=${OBSCAM_WINDEPLOYQT}"
            "-DOBS_SDK_DIR=${ARG_OBS_SDK_DIR}"
            "-DOBS_DEPS_DIR=${ARG_OBS_DEPS_DIR}"
            "-DSIGNED_HOOKS_DIR=${ARG_SIGNED_HOOKS_DIR}"
            "-DUSE_SIGNED_HOOKS=${ARG_USE_SIGNED_HOOKS}"
            -P "${_stage_script}"
        COMMENT "Staging Obscam runtime into ${ARG_STAGE_DIR}"
        VERBATIM
    )
endfunction()

# Executed at post-build time via `cmake -P` by StageRuntime.cmake.

set(_bin_dir "${STAGE_DIR}/bin/64bit")
set(_data_dir "${STAGE_DIR}/data")
set(_plugins_dir "${STAGE_DIR}/obs-plugins/64bit")

file(MAKE_DIRECTORY "${_bin_dir}" "${_data_dir}/libobs" "${_data_dir}/obs-plugins" "${_plugins_dir}")

function(_copy_if_exists src dst_dir)
    if(EXISTS "${src}")
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${src}" "${dst_dir}"
            RESULT_VARIABLE _rc
        )
        if(NOT _rc EQUAL 0)
            message(FATAL_ERROR "Failed to copy '${src}' to '${dst_dir}'")
        endif()
    endif()
endfunction()

function(_copy_dir_if_exists src_dir dst_dir)
    if(IS_DIRECTORY "${src_dir}")
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different "${src_dir}" "${dst_dir}"
            RESULT_VARIABLE _rc
        )
        if(NOT _rc EQUAL 0)
            message(FATAL_ERROR "Failed to copy directory '${src_dir}' to '${dst_dir}'")
        endif()
    endif()
endfunction()

# 1. Deploy Qt 6 runtime DLLs and plugins via windeployqt first so that
# obs-deps FFmpeg binaries copied afterward remain authoritative if Qt
# Multimedia ever bundles a matching SOVERSION.
set(_deploy_mode "--release")
if(CONFIG STREQUAL "Debug")
    set(_deploy_mode "--debug")
endif()

execute_process(
    COMMAND "${WINDEPLOYQT}"
        "${_deploy_mode}"
        --no-translations
        --no-compiler-runtime
        --no-system-d3d-compiler
        --no-opengl-sw
        --no-quick-import
        --dir "${_bin_dir}"
        "${EXE_PATH}"
    RESULT_VARIABLE _qt_rc
)
if(NOT _qt_rc EQUAL 0)
    message(FATAL_ERROR "windeployqt failed with exit code ${_qt_rc}")
endif()

# Obscam uses Qt Multimedia strictly for QAudioSink/QMediaDevices with the
# native 'windows' WASAPI plugin so no second FFmpeg ABI is ever loaded beside
# obs-deps FFmpeg (avcodec-62 / avformat-62 / avutil-60 / swscale-9 / swresample-6).
file(GLOB _qt_ffmpeg_plugins "${_bin_dir}/multimedia/ffmpegmediaplugin*.dll")
if(_qt_ffmpeg_plugins)
    file(REMOVE ${_qt_ffmpeg_plugins})
endif()
foreach(_stale_ff IN ITEMS avcodec-61.dll avformat-61.dll avutil-59.dll swscale-8.dll swresample-5.dll avfilter-10.dll avdevice-61.dll)
    if(EXISTS "${_bin_dir}/${_stale_ff}")
        file(REMOVE "${_bin_dir}/${_stale_ff}")
    endif()
endforeach()

# 1b. Bundle matching MSVC C++ runtime DLLs alongside obscam.exe so portable
# builds work out of the box on clean Windows 10/11 machines regardless of
# whether a matching VC++ 2015-2022 Redistributable (>= 14.40) is installed.
if(NOT CONFIG STREQUAL "Debug")
    if(NOT IS_DIRECTORY "${MSVC_CRT_DIR}")
        message(FATAL_ERROR "MSVC CRT redist directory not found ('${MSVC_CRT_DIR}'). Cannot assemble self-contained runtime.")
    endif()
    set(_msvc_crt_required
        msvcp140.dll
        msvcp140_1.dll
        msvcp140_2.dll
        vcruntime140.dll
        vcruntime140_1.dll
    )
    set(_msvc_crt_optional
        msvcp140_atomic_wait.dll
        msvcp140_codecvt_ids.dll
        vcruntime140_threads.dll
        concrt140.dll
    )
    foreach(_f IN LISTS _msvc_crt_required)
        if(NOT EXISTS "${MSVC_CRT_DIR}/${_f}")
            message(FATAL_ERROR "Required MSVC CRT runtime '${_f}' not found in '${MSVC_CRT_DIR}'.")
        endif()
        _copy_if_exists("${MSVC_CRT_DIR}/${_f}" "${_bin_dir}")
    endforeach()
    foreach(_f IN LISTS _msvc_crt_optional)
        _copy_if_exists("${MSVC_CRT_DIR}/${_f}" "${_bin_dir}")
    endforeach()
endif()

# 2. Core libobs binaries and helper executables (no obs-frontend-api or Qt).
set(_sdk_bins
    obs.dll
    obs.pdb
    libobs-d3d11.dll
    libobs-d3d11.pdb
    libobs-winrt.dll
    libobs-winrt.pdb
    w32-pthreads.dll
    w32-pthreads.pdb
    obs-ffmpeg-mux.exe
    obs-nvenc-test.exe
    obs-qsv-test.exe
    obs-amf-test.exe
)
foreach(_f IN LISTS _sdk_bins)
    _copy_if_exists("${OBS_SDK_DIR}/bin/64bit/${_f}" "${_bin_dir}")
endforeach()

# 3. Matching obs-deps runtime DLLs (shared FFmpeg ABI with obs-ffmpeg.dll).
set(_deps_bins
    avcodec-62.dll
    avdevice-62.dll
    avfilter-11.dll
    avformat-62.dll
    avutil-60.dll
    swresample-6.dll
    swscale-9.dll
    libx264-164.dll
    librist.dll
    srt.dll
    zlib.dll
    libcurl.dll
)
foreach(_f IN LISTS _deps_bins)
    _copy_if_exists("${OBS_DEPS_DIR}/bin/${_f}" "${_bin_dir}")
endforeach()

# 3. Core libobs shaders and data.
_copy_dir_if_exists("${OBS_SDK_DIR}/data/libobs" "${_data_dir}/libobs")

# 4. Curated OBS plugin allowlist (must match ObsEngine.cpp kCuratedModules).
set(_plugins
    win-capture
    win-dshow
    win-wasapi
    image-source
    obs-text
    text-freetype2
    obs-filters
    obs-transitions
    obs-ffmpeg
    obs-nvenc
    obs-qsv11
    obs-x264
    obs-outputs
)
foreach(_p IN LISTS _plugins)
    _copy_if_exists("${OBS_SDK_DIR}/obs-plugins/64bit/${_p}.dll" "${_plugins_dir}")
    _copy_if_exists("${OBS_SDK_DIR}/obs-plugins/64bit/${_p}.pdb" "${_plugins_dir}")
    _copy_dir_if_exists("${OBS_SDK_DIR}/data/obs-plugins/${_p}" "${_data_dir}/obs-plugins/${_p}")
endforeach()

# 5. Overlay official signed win-capture hook binaries when enabled.
if(USE_SIGNED_HOOKS AND IS_DIRECTORY "${SIGNED_HOOKS_DIR}")
    set(_wc_data "${_data_dir}/obs-plugins/win-capture")
    set(_signed_files
        graphics-hook32.dll
        graphics-hook64.dll
        get-graphics-offsets32.exe
        get-graphics-offsets64.exe
        inject-helper32.exe
        inject-helper64.exe
        obs-vulkan32.json
        obs-vulkan64.json
    )
    foreach(_f IN LISTS _signed_files)
        _copy_if_exists("${SIGNED_HOOKS_DIR}/${_f}" "${_wc_data}")
    endforeach()
endif()

# 6. Copy matching Qt base translation catalogs (OK/Cancel/Yes/No/file dialogs)
# for every compiled obscam_<lang>.qm present in data/translations/.
set(_tr_dir "${_data_dir}/translations")
set(_qt_tr_dir "${QT6_ROOT}/translations")
if(IS_DIRECTORY "${_tr_dir}" AND IS_DIRECTORY "${_qt_tr_dir}")
    file(GLOB _app_qms "${_tr_dir}/obscam_*.qm")
    foreach(_qm IN LISTS _app_qms)
        get_filename_component(_stem "${_qm}" NAME_WE)
        string(REGEX REPLACE "^obscam_" "" _lang "${_stem}")
        if(EXISTS "${_qt_tr_dir}/qtbase_${_lang}.qm")
            _copy_if_exists("${_qt_tr_dir}/qtbase_${_lang}.qm" "${_tr_dir}")
        else()
            string(REGEX REPLACE "_.*$" "" _primary "${_lang}")
            if(_primary AND EXISTS "${_qt_tr_dir}/qtbase_${_primary}.qm")
                _copy_if_exists("${_qt_tr_dir}/qtbase_${_primary}.qm" "${_tr_dir}")
            endif()
        endif()
    endforeach()
endif()

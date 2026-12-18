# Locates the FFmpeg shared development libraries shipped inside obs-deps so
# Obscam's media subsystem links against the exact same FFmpeg ABI as
# obs-ffmpeg.dll.

include(FindPackageHandleStandardArgs)

set(_ffmpeg_hints "${OBS_DEPS_DIR}" "${OBS_SDK_DIR}")

find_path(OBS_FFMPEG_INCLUDE_DIR
    NAMES libavcodec/avcodec.h libavformat/avformat.h libavutil/avutil.h
    HINTS ${_ffmpeg_hints}
    PATH_SUFFIXES include
    NO_DEFAULT_PATH
)

set(_ffmpeg_libs avcodec avformat avutil swscale swresample)
set(_ffmpeg_found_libs "")

foreach(_lib IN LISTS _ffmpeg_libs)
    string(TOUPPER "${_lib}" _lib_upper)
    find_library(OBS_FFMPEG_${_lib_upper}_LIBRARY
        NAMES ${_lib}
        HINTS ${_ffmpeg_hints}
        PATH_SUFFIXES lib bin
        NO_DEFAULT_PATH
    )
    list(APPEND _ffmpeg_found_libs OBS_FFMPEG_${_lib_upper}_LIBRARY)
endforeach()

find_package_handle_standard_args(ObsFFmpeg
    REQUIRED_VARS OBS_FFMPEG_INCLUDE_DIR ${_ffmpeg_found_libs}
)

if(ObsFFmpeg_FOUND AND NOT TARGET ObsFFmpeg::FFmpeg)
    add_library(ObsFFmpeg::FFmpeg INTERFACE IMPORTED)
    target_include_directories(ObsFFmpeg::FFmpeg INTERFACE "${OBS_FFMPEG_INCLUDE_DIR}")
    foreach(_lib IN LISTS _ffmpeg_libs)
        string(TOUPPER "${_lib}" _lib_upper)
        target_link_libraries(ObsFFmpeg::FFmpeg INTERFACE "${OBS_FFMPEG_${_lib_upper}_LIBRARY}")
    endforeach()
endif()

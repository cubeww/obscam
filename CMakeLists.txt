cmake_minimum_required(VERSION 3.28)

project(
    Obscam
    VERSION 0.4.0
    DESCRIPTION "Open-source Windows screen, game, device, and audio recorder"
    LANGUAGES C CXX
)

if(NOT WIN32)
    message(FATAL_ERROR "Obscam currently targets Windows x64 only.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

set(QT6_ROOT "C:/Qt/6.11.3/msvc2022_64" CACHE PATH "Path to Qt 6 MSVC x64 installation")
set(OBS_SDK_DIR "C:/deps/obs-sdk-32.2.2" CACHE PATH "Path to installed headless libobs 32.2.2 SDK")
set(OBS_DEPS_DIR "C:/deps/obs-studio-32.2.2/.deps/obs-deps-2026-07-15-x64" CACHE PATH "Path to prebuilt obs-deps matching OBS 32.2.2")
set(OBS_SIGNED_HOOKS_DIR "${OBS_SDK_DIR}/signed-hooks" CACHE PATH "Path to cached official signed win-capture hook binaries")
option(OBSCAM_USE_SIGNED_HOOKS "Stage official signed graphics-hook binaries when present" ON)

if(EXISTS "${QT6_ROOT}")
    list(PREPEND CMAKE_PREFIX_PATH "${QT6_ROOT}")
endif()
if(EXISTS "${OBS_SDK_DIR}")
    list(APPEND CMAKE_PREFIX_PATH "${OBS_SDK_DIR}")
endif()
if(EXISTS "${OBS_DEPS_DIR}")
    list(APPEND CMAKE_PREFIX_PATH "${OBS_DEPS_DIR}")
endif()

# Map single-config builds onto OBS SDK's RelWithDebInfo imported targets.
set(CMAKE_MAP_IMPORTED_CONFIG_DEBUG RelWithDebInfo Release "")
set(CMAKE_MAP_IMPORTED_CONFIG_RELEASE RelWithDebInfo Release "")
set(CMAKE_MAP_IMPORTED_CONFIG_MINSIZEREL RelWithDebInfo Release "")
set(CMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO RelWithDebInfo Release "")

find_package(Qt6 6.11 REQUIRED COMPONENTS Core Gui Widgets Svg SvgWidgets Multimedia LinguistTools)
find_package(libobs CONFIG REQUIRED)
find_package(ObsFFmpeg REQUIRED)

qt_standard_project_setup(REQUIRES 6.11)

set(OBSCAM_STAGE_DIR "${CMAKE_BINARY_DIR}/stage")
set(OBSCAM_BIN_DIR "${OBSCAM_STAGE_DIR}/bin/64bit")

add_library(obscam_core STATIC
    src/core/AppTypes.h
    src/core/AppState.h
    src/core/AppState.cpp
    src/core/FormatPresets.h
    src/core/FormatPresets.cpp
    src/core/I18n.h
    src/core/I18n.cpp
    src/core/Log.h
    src/core/Log.cpp
    src/core/OutputNaming.h
    src/core/OutputNaming.cpp
    src/core/PixelFpsFont.h
    src/core/Settings.h
    src/core/Settings.cpp
    src/core/SettingsStore.h
    src/core/SettingsStore.cpp
    src/core/TextMacros.h
    src/core/TextMacros.cpp
    src/platform/DisplayInfo.h
    src/platform/DisplayInfo.cpp
)
target_include_directories(obscam_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(obscam_core PUBLIC Qt6::Core Qt6::Gui OBS::libobs user32)

add_library(obscam_platform STATIC
    src/platform/AutoStart.h
    src/platform/AutoStart.cpp
    src/platform/HotkeyManager.h
    src/platform/HotkeyManager.cpp
    src/platform/InputHook.h
    src/platform/InputHook.cpp
    src/platform/PresentFpsMonitor.h
    src/platform/PresentFpsMonitor.cpp
    src/platform/SystemPower.h
    src/platform/SystemPower.cpp
    src/platform/TrayController.h
    src/platform/TrayController.cpp
    src/platform/UacHelper.h
    src/platform/UacHelper.cpp
    src/platform/WindowTracker.h
    src/platform/WindowTracker.cpp
    src/platform/WindowUtils.h
    src/platform/WindowUtils.cpp
)
target_include_directories(obscam_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(obscam_platform PUBLIC obscam_core Qt6::Core Qt6::Gui Qt6::Widgets advapi32 dwmapi dxgi gdi32 powrprof shell32 user32 winmm)

add_library(obscam_obs STATIC
    src/obs/AudioOnlyOutput.h
    src/obs/AudioOnlyOutput.cpp
    src/obs/AudioRouter.h
    src/obs/AudioRouter.cpp
    src/obs/BlurRegionFilter.h
    src/obs/BlurRegionFilter.cpp
    src/obs/EncodedMuxOutput.h
    src/obs/EncodedMuxOutput.cpp
    src/obs/EncoderFactory.h
    src/obs/EncoderFactory.cpp
    src/obs/FfmpegMediaOutput.h
    src/obs/FfmpegMediaOutput.cpp
    src/obs/MouseFxSource.h
    src/obs/MouseFxSource.cpp
    src/obs/ObsEngine.h
    src/obs/ObsEngine.cpp
    src/obs/RgbaImageSource.h
    src/obs/RgbaImageSource.cpp
    src/obs/SceneGraph.h
    src/obs/SceneGraph.cpp
    src/obs/SidecarAudioWriter.h
    src/obs/SidecarAudioWriter.cpp
    src/obs/StillCapture.h
    src/obs/StillCapture.cpp
    src/obs/WebcamMaskFilter.h
    src/obs/WebcamMaskFilter.cpp
    src/obs/WebcamRecorder.h
    src/obs/WebcamRecorder.cpp
)
target_include_directories(obscam_obs PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(obscam_obs PUBLIC obscam_core obscam_platform OBS::libobs ObsFFmpeg::FFmpeg)

add_library(obscam_media STATIC
    src/media/D3d11HwDecode.h
    src/media/D3d11HwDecode.cpp
    src/media/MediaExporter.h
    src/media/MediaExporter.cpp
    src/media/MediaProbe.h
    src/media/MediaProbe.cpp
    src/media/PlayerBackend.h
    src/media/PlayerBackend.cpp
    src/media/RecoveryService.h
    src/media/RecoveryService.cpp
    src/media/ThumbnailGenerator.h
    src/media/ThumbnailGenerator.cpp
    src/media/WaveformGenerator.h
    src/media/WaveformGenerator.cpp
)
target_include_directories(obscam_media PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(obscam_media PUBLIC obscam_core Qt6::Core Qt6::Gui Qt6::Multimedia ObsFFmpeg::FFmpeg d3d11 dxgi)

qt_add_executable(obscam WIN32
    src/main.cpp
    src/services/AutoCompleteMonitor.h
    src/services/AutoCompleteMonitor.cpp
    src/services/AutoPauseMonitor.h
    src/services/AutoPauseMonitor.cpp
    src/services/GameMonitor.h
    src/services/GameMonitor.cpp
    src/services/LibraryIndex.h
    src/services/LibraryIndex.cpp
    src/services/OverlayController.h
    src/services/OverlayController.cpp
    src/services/RecorderController.h
    src/services/RecorderController.cpp
    src/services/ScheduleManager.h
    src/services/ScheduleManager.cpp
    src/ui/theme/IconProvider.h
    src/ui/theme/IconProvider.cpp
    src/ui/widgets/HotkeyField.h
    src/ui/widgets/HotkeyField.cpp
    src/ui/widgets/LevelMeter.h
    src/ui/widgets/LevelMeter.cpp
    src/ui/widgets/ObsPropertiesWidget.h
    src/ui/widgets/ObsPropertiesWidget.cpp
    src/ui/widgets/RecButton.h
    src/ui/widgets/RecButton.cpp
    src/ui/overlays/AroundMouseTracker.h
    src/ui/overlays/AroundMouseTracker.cpp
    src/ui/overlays/CountdownOverlay.h
    src/ui/overlays/CountdownOverlay.cpp
    src/ui/overlays/DevicePreviewWindow.h
    src/ui/overlays/DevicePreviewWindow.cpp
    src/ui/overlays/DrawingOverlay.h
    src/ui/overlays/DrawingOverlay.cpp
    src/ui/overlays/DrawingToolbar.h
    src/ui/overlays/DrawingToolbar.cpp
    src/ui/overlays/FpsHudOverlay.h
    src/ui/overlays/FpsHudOverlay.cpp
    src/ui/overlays/FullscreenControlBar.h
    src/ui/overlays/FullscreenControlBar.cpp
    src/ui/overlays/RegionFrameWindow.h
    src/ui/overlays/RegionFrameWindow.cpp
    src/ui/overlays/SavedToast.h
    src/ui/overlays/SavedToast.cpp
    src/ui/overlays/WebcamPreviewWindow.h
    src/ui/overlays/WebcamPreviewWindow.cpp
    src/ui/overlays/WindowPickerOverlay.h
    src/ui/overlays/WindowPickerOverlay.cpp
    src/ui/dialogs/AdvancedDialog.h
    src/ui/dialogs/AdvancedDialog.cpp
    src/ui/dialogs/AudioFormatDialog.h
    src/ui/dialogs/AudioFormatDialog.cpp
    src/ui/dialogs/AutoCompleteDialog.h
    src/ui/dialogs/AutoCompleteDialog.cpp
    src/ui/dialogs/BlockedProcessDialog.h
    src/ui/dialogs/BlockedProcessDialog.cpp
    src/ui/dialogs/CodecOptionsDialog.h
    src/ui/dialogs/CodecOptionsDialog.cpp
    src/ui/dialogs/CustomSizeDialog.h
    src/ui/dialogs/CustomSizeDialog.cpp
    src/ui/dialogs/DeviceSelectionDialog.h
    src/ui/dialogs/DeviceSelectionDialog.cpp
    src/ui/dialogs/ExportProgressDialog.h
    src/ui/dialogs/ExportProgressDialog.cpp
    src/ui/dialogs/FpsModeDialog.h
    src/ui/dialogs/FpsModeDialog.cpp
    src/ui/dialogs/ImageSettingsDialog.h
    src/ui/dialogs/ImageSettingsDialog.cpp
    src/ui/dialogs/PresetManagerDialog.h
    src/ui/dialogs/PresetManagerDialog.cpp
    src/ui/dialogs/RecordingSettingsDialog.h
    src/ui/dialogs/RecordingSettingsDialog.cpp
    src/ui/dialogs/RecoveryDialog.h
    src/ui/dialogs/RecoveryDialog.cpp
    src/ui/dialogs/ScheduleEditorDialog.h
    src/ui/dialogs/ScheduleEditorDialog.cpp
    src/ui/dialogs/ScheduleListDialog.h
    src/ui/dialogs/ScheduleListDialog.cpp
    src/ui/dialogs/TextOverlayEditor.h
    src/ui/dialogs/TextOverlayEditor.cpp
    src/ui/dialogs/ThresholdDialogs.h
    src/ui/dialogs/ThresholdDialogs.cpp
    src/ui/dialogs/TimerSettingsDialog.h
    src/ui/dialogs/TimerSettingsDialog.cpp
    src/ui/dialogs/TimerWaitingDialog.h
    src/ui/dialogs/TimerWaitingDialog.cpp
    src/ui/dialogs/VideoFormatDialog.h
    src/ui/dialogs/VideoFormatDialog.cpp
    src/ui/dialogs/WebcamOverlayEditor.h
    src/ui/dialogs/WebcamOverlayEditor.cpp
    src/ui/player/PlayerWindow.h
    src/ui/player/PlayerWindow.cpp
    src/ui/player/TransportBar.h
    src/ui/player/TransportBar.cpp
    src/ui/player/TrimTimeline.h
    src/ui/player/TrimTimeline.cpp
    src/ui/player/VideoViewport.h
    src/ui/player/VideoViewport.cpp
    src/ui/shell/AboutPage.h
    src/ui/shell/AboutPage.cpp
    src/ui/shell/AudioPage.h
    src/ui/shell/AudioPage.cpp
    src/ui/shell/FpsPage.h
    src/ui/shell/FpsPage.cpp
    src/ui/shell/GeneralPage.h
    src/ui/shell/GeneralPage.cpp
    src/ui/shell/GetStartedView.h
    src/ui/shell/GetStartedView.cpp
    src/ui/shell/HomeView.h
    src/ui/shell/HomeView.cpp
    src/ui/shell/ImagePage.h
    src/ui/shell/ImagePage.cpp
    src/ui/shell/LibraryView.h
    src/ui/shell/LibraryView.cpp
    src/ui/shell/MainWindow.h
    src/ui/shell/MainWindow.cpp
    src/ui/shell/ModeDetailView.h
    src/ui/shell/ModeDetailView.cpp
    src/ui/shell/NavStrip.h
    src/ui/shell/NavStrip.cpp
    src/ui/shell/SettingsView.h
    src/ui/shell/SettingsView.cpp
    src/ui/shell/SourceToolbar.h
    src/ui/shell/SourceToolbar.cpp
    src/ui/shell/TitleBar.h
    src/ui/shell/TitleBar.cpp
    src/ui/shell/VideoPage.h
    src/ui/shell/VideoPage.cpp
    resources/obscam.qrc
    resources/app.rc
    resources/obscam.manifest
)

set_source_files_properties(resources/app.rc PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/resources"
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/obscam.ico"
)

set_target_properties(obscam PROPERTIES
    OUTPUT_NAME "obscam"
    RUNTIME_OUTPUT_DIRECTORY "${OBSCAM_BIN_DIR}"
)

target_include_directories(obscam PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(obscam PRIVATE
    obscam_core
    obscam_platform
    obscam_obs
    obscam_media
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Svg
    Qt6::SvgWidgets
    Qt6::Multimedia
)

if(MSVC)
    foreach(tgt IN ITEMS obscam_core obscam_platform obscam_obs obscam_media obscam)
        target_compile_options(${tgt} PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
        target_compile_definitions(${tgt} PRIVATE
            UNICODE
            _UNICODE
            WIN32_LEAN_AND_MEAN
            NOMINMAX
            _DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR
        )
    endforeach()
endif()

set(OBSCAM_TRANSLATIONS_DIR "${OBSCAM_STAGE_DIR}/data/translations")
set(OBSCAM_TS_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/translations/obscam_zh_CN.ts"
)
set(OBSCAM_QM_FILES)
foreach(_ts IN LISTS OBSCAM_TS_FILES)
    get_filename_component(_ts_name "${_ts}" NAME_WE)
    set(_qm "${OBSCAM_TRANSLATIONS_DIR}/${_ts_name}.qm")
    add_custom_command(
        OUTPUT "${_qm}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${OBSCAM_TRANSLATIONS_DIR}"
        COMMAND Qt6::lrelease -silent "${_ts}" -qm "${_qm}"
        DEPENDS "${_ts}"
        COMMENT "Compiling translation ${_ts_name}.qm"
        VERBATIM
    )
    list(APPEND OBSCAM_QM_FILES "${_qm}")
endforeach()
add_custom_target(obscam_translations DEPENDS ${OBSCAM_QM_FILES})
add_dependencies(obscam obscam_translations)

include(StageRuntime)
obscam_configure_runtime_staging(obscam
    STAGE_DIR "${OBSCAM_STAGE_DIR}"
    QT6_ROOT "${QT6_ROOT}"
    OBS_SDK_DIR "${OBS_SDK_DIR}"
    OBS_DEPS_DIR "${OBS_DEPS_DIR}"
    SIGNED_HOOKS_DIR "${OBS_SIGNED_HOOKS_DIR}"
    USE_SIGNED_HOOKS "${OBSCAM_USE_SIGNED_HOOKS}"
)

add_custom_target(package_portable
    COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DSTAGE_DIR=${OBSCAM_STAGE_DIR}"
        "-DPACKAGE_ROOT=${CMAKE_BINARY_DIR}/package"
        "-DVERSION=${PROJECT_VERSION}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/PackagePortable.cmake"
    DEPENDS obscam
    COMMENT "Assembling portable Obscam ${PROJECT_VERSION} package"
    VERBATIM
)

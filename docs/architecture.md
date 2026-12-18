# Obscam — Architecture & Phased Implementation Plan

> Open-source Windows desktop recorder replicating the UI and core workflows of Bandicam 2027 (`27.0.7.2687`), built with **C++20**, **Qt 6 Widgets**, **`libobs` (32.2.2)**, and **FFmpeg**.
>
> Reference documentation: [README.md](bandicam/README.md) · [implementation.md](bandicam/implementation.md) · [atlas.md](bandicam/atlas.md) · [coverage.md](bandicam/coverage.md) · [round-2.md](bandicam/round-2.md) · [round-3.md](bandicam/round-3.md) · [dialog-inventory.csv](bandicam/dialog-inventory.csv)

## Locked-In Project Decisions

- **Commercial and online features removed**: No licensing/registration flow, watermarks, duration limits, promotional banners, update/telemetry hooks, cloud uploads, or AI Studio / transcription features.
- **Inconsistent reference quirks normalized**: Cancel/Esc rollback, preset validation, trim handle bounds, modifier matching, and readiness checks follow strict, predictable rules rather than reproducing vendor bugs.
- **Independent branding and assets**: Named **Obscam**, using original SVG icons and custom-drawn/vector card artwork. Vendor captures under `docs/bandicam/` remain reference-only and are excluded from builds and distribution.
- **Language**: All project deliverables—code, CMake, comments, documentation, and UI strings—are written in **English**.
- **No automated tests**: No test frameworks (QtTest/GTest) or automated test files will be created. Each milestone defines concise manual verification checks only.
- **License**: `GPL-3.0-or-later` (compatible with Qt 6 LGPLv3/GPLv3, `libobs` GPL-2.0-or-later, `obs-x264`, and GPLv3 FFmpeg).
- **SDK strategy (Decision 1 — Option B)**: Build `obs-studio` `32.2.2` headless against official prebuilt `obs-deps` into `C:\deps\obs-sdk-32.2.2`, and pair with **`Qt 6.11.3` (`msvc2022_64`)** installed via Qt Maintenance Tool.
- **Window geometry (Decision 2)**: Main window `650 × 564` expanded (`650 × 130` collapsed); independent player default `800 × 540` (resizable).
- **Game FPS overlay & limiter (Decision 3)**: M5 ships the external transparent overlay preserving signed OBS `graphics-hook{32,64}.dll` (FPS limiter disabled with an explicit note, real game FPS via ETW/capture stats). A custom patched `graphics-hook` for exclusive-fullscreen HUD and true frame limiting is **not currently supported**; Obscam retains the official signed hook for anti-cheat compatibility.
- **Legacy AVI external VFW codecs (Decision 4)**: Omitted (`VIDEO_CODEC_EX` not implemented); AVI uses built-in FFmpeg/OBS codecs only.

---

## 1. Local Environment Audit

### 1.1 Detected Hardware & Toolchain

| Component | Status | Observed Details |
|---|---|---|
| OS | Ready | Windows 11 Enterprise, Build `26300`, 64-bit |
| CPU / RAM | Ready | Intel Core i7-12700H (14C / 20T), `39.8 GB` RAM |
| GPU | Ready (NVENC) | NVIDIA GeForce RTX 3060 Laptop GPU (`6144 MiB`, driver `617.42`). Only virtual adapters (`MuMu`, `GameViewer`) appear alongside it—no Intel iGPU or AMD GPU exposed. |
| Disk space | Ready | `C:` `146.2 GB` free, `D:` `135.6 GB` free |
| Visual Studio / MSVC | Ready | VS Community 2026 (`18.8.12021.73`) with MSVC `14.44.35207` (v143) and `14.51.36231` (v145); VS 2019 Build Tools (`16.11.35826.135`) with `14.16` / `14.29`. `vcvars64.bat` present. |
| Windows SDK | Ready | `10.0.26100.0` (plus legacy `10.0.10240.0`) |
| Build tools | Ready | CMake `3.31.5`, Ninja `1.12.1`, Git `2.47.1.windows.2`, Python `3.11`, Clang/clang-cl (`D:\LLVM\bin`) |
| Qt 6 | **Gap (ABI)** | `C:\Qt\6.11.2\mingw_64` (GCC `13.1.0`) with Core, Gui, Widgets, Svg, SvgWidgets, Network, Multimedia, Concurrent, LinguistTools, OpenGL, OpenGLWidgets. **No `msvc2022_64` kit installed.** |
| OBS Studio / `libobs` | **Gap (SDK)** | `C:\Program Files\obs-studio` (`32.2.2`) has runtime DLLs, PDBs, `data/`, and `obs-plugins/64bit/`, plus signed `graphics-hook{32,64}.dll`. **No `.h` headers or `.lib` import libraries.** |
| FFmpeg | **Gap (SDK)** | CLI-only builds at `%LOCALAPPDATA%\Programs\FFmpeg\` (`gyan.dev` 2025-02-02) and `D:\ffmpeg\`. **No `.h` headers or `.lib` files.** |
| vcpkg | Partial | `D:\Projects\C\vcpkg` (`2025-07-21`, on `PATH`, contains `ffmpeg` and `qtbase` ports, **no `libobs` port**; only `openjpeg`/`stb` installed). Older `D:\vcpkg` (2022–2023 x86-only) should not be used. |
| MSYS2 | Unused | `C:\msys64` has no Qt 6, FFmpeg, or `libobs` headers installed. |

### 1.2 Critical Gaps & ABI Strategy

1. **Standardize on MSVC x64 + Qt 6 MSVC kit (do not mix MinGW)**
   - Although `libobs` exposes a C ABI, `obs-studio`, `obs-deps`, FFmpeg, WinRT (`Windows.Graphics.Capture`), Direct3D 11, WASAPI, and VFW COM interop all target MSVC (`ucrt` / `vcruntime140`) on Windows.
   - Install **`Qt 6.11.3` (`MSVC 2022 64-bit` / `msvc2022_64`)** (base Qt Widgets plus `Qt SVG`, `Qt Multimedia`, `Qt Shader Tools`, `Qt Image Formats`) via `C:\Qt\MaintenanceTool.exe`. (`6.11.3` is the latest `6.11.x` patch in the Maintenance Tool and keeps full API compatibility without needing the Archive filter; existing `6.11.2\mingw_64` can stay untouched.)
   - Build with VS 2026's MSVC **`14.44.35207` (v143)** (`vcvars64.bat -vcvars_ver=14.44`) for guaranteed binary compatibility with `msvc2022_64` and `obs-deps` (v145 `14.51` also preserves v14x compatibility as a fallback).

2. **Provisioning `libobs` 32.2.2 + FFmpeg dev files (Selected: Option B)**
   - **Option B (Selected)**: Install prebuilt `obs-deps` matching OBS `32.2.2` and build `obs-studio` tag `32.2.2` headless (`ENABLE_UI=OFF`, `ENABLE_BROWSER=OFF`, `ENABLE_SCRIPTING=OFF`, `ENABLE_WEBSOCKET=OFF`, `ENABLE_WEBRTC=OFF`, `ENABLE_VST=OFF`, `ENABLE_AJA=OFF`, `ENABLE_DECKLINK=OFF`) into an external directory (`C:\deps\obs-sdk-32.2.2`).
     - Produces exact `libobs` headers, `obsconfig.h`, `obs.lib`, `libobsConfig.cmake`, **and** gives matching FFmpeg shared headers + `.lib` + `.dll` from `obs-deps`.
     - Keeps source access available locally if a custom `graphics-hook{32,64}` mode is ever revisited (not currently supported).
     - Note on signed hooks: Official OBS `32.2.2` `graphics-hook{32,64}.dll` files are **digitally signed**, which improves compatibility with anti-cheat games. Runtime staging preserves the official signed hook binaries from the local OBS `32.2.2` installation (cached inside `C:\deps\obs-sdk-32.2.2\signed-hooks\`).

3. **Prevent DLL version collisions**
   - `C:\Program Files\obs-studio\bin\64bit\` ships **`Qt6Core.dll` `6.11.1.0`** and **`avcodec-62.dll` (`62.28.102`), `avformat-62.dll` (`62.12.102`), `avutil-60.dll` (`60.26.102`), `swscale-9.dll`, `swresample-6.dll`**.
   - **Never** launch `obscam.exe` directly from the OBS install folder (Qt `6.11.1` vs `6.11.3` mismatch).
   - **Never** link a second, mismatched FFmpeg (e.g., different SOVERSION from vcpkg) into the same process as `obs-ffmpeg.dll`.
   - Always stage a curated, self-contained runtime tree into `<build>/bin/` via CMake post-build (`windeployqt` for Qt + curated OBS subset):
     - **Core binaries**: `obs.dll`, `libobs-d3d11.dll`, `libobs-winrt.dll`, `w32-pthreads.dll`, `zlib.dll`, `libcurl.dll`, `librist.dll`, `srt.dll`, `libx264-164.dll`, `avcodec-62.dll`, `avdevice-62.dll`, `avfilter-11.dll`, `avformat-62.dll`, `avutil-60.dll`, `swscale-9.dll`, `swresample-6.dll`, `obs-ffmpeg-mux.exe`, `obs-nvenc-test.exe`, `obs-qsv-test.exe`, `obs-amf-test.exe`.
     - **Curated `obs-plugins/64bit/`**: `win-capture.dll`, `win-dshow.dll`, `win-wasapi.dll`, `image-source.dll`, `obs-text.dll`, `text-freetype2.dll`, `obs-filters.dll`, `obs-ffmpeg.dll`, `obs-nvenc.dll`, `obs-x264.dll`, `obs-qsv11.dll`, `obs-outputs.dll`, plus corresponding `data/libobs/` and `data/obs-plugins/<name>/` (including `win-capture` helpers and Vulkan JSON manifests).
     - **Explicitly excluded**: `obs-browser`/`libcef`, `vlc-video`, `aja*`, `decklink*`, `obs-websocket`, `obs-webrtc`, `obs-vst`, `obs-scripting`, `frontend-tools`, `rtmp-services`, `bililive_obs_plugin`, `coreaudio-encoder`, `obs-frontend-api`, and OBS's bundled `Qt6*.dll`.

4. **Hardware encoder verification limit**
   - NVENC H.264/HEVC and CPU x264 can be exercised locally on the RTX 3060. QSV and AMF must be discovered and gated dynamically at runtime (via `obs_enum_encoder_types`) and cannot be live-verified on this GPU configuration.

---

## 2. Scope Removals & Normalized Behaviors

### 2.1 Removed Commercial / Online Surfaces

| Reference Element | Evidence | Obscam Treatment |
|---|---|---|
| `UNREGISTERED` badge, green lock button, `REGISTER` dialog, 5-minute watermark prompt | B001, B072, B159 | Removed. Title bar shows `OBSCAM` (plus `ADMIN` badge when elevated). |
| Bottom promotional banner (`y 564–599`) | B001, B065 | Removed. Main window trims to `650 × 564` expanded (`650 × 130` collapsed) so all interior y-coordinates remain 1:1. |
| `BANDICUT >>>` button on Settings rail | B065 | Removed. |
| `AI Studio` home tab | B001, B139–B140 | Removed. Home tabs are `Get Started`, `Videos`, `Audios`, `Images`. |
| Cloud upload button & dialogs (YouTube, Vimeo, Facebook, Google Drive) | B128, B141 | Removed from Library inspector and Player footer. |
| Player transcript / AI sidebar, Smart Zoom, AI Subtitles | B141, B146–B148, B314 | Removed. Player opens as a clean video/audio-only window (default `800 × 540`, resizable; sidebar toggle omitted). |
| Watermarked export dialog (MP4) & activation paywall (WAV) | B152, B319 | Removed. `Export` proceeds directly to export progress with no watermark. |
| Webcam shape lock badges | B234 | Removed. All implemented mask shapes are unlocked. |
| `UPDATE_CHECK` dialog, analytics opt-in, vendor online help links | B048, B072 | Removed (or replaced by a concise About page with version, `libobs`/Qt/FFmpeg versions, and license text). |
| `UPLOAD_*`, `REGISTER`, `UPDATE_CHECK`, `VIDEO_CODEC_EX` dialog groups | `dialog-inventory.csv` | Omitted from implementation (reduces dialog scope cleanly; AVI uses built-in FFmpeg/OBS codecs only). |

### 2.2 Normalized Reference Quirks

| Area | Observed Bandicam Quirk | Obscam Normalized Behavior |
|---|---|---|
| `Recording settings` cancel/Esc | Mouse tab edits persisted while Sound/Keystroke/Logo reverted (B083). | Every dialog edits a deep-copied draft struct; `Cancel`/`Esc` rolls back **all** tabs atomically. |
| `Format settings` cancel/Esc | Container switch committed partially even after Esc (B194–B195). | Entire `VideoFormatConfig` (including per-container remembered codecs) is transactional until `OK`. |
| `Advanced` → `Timer` transition | Opening Timer closed Advanced while keeping unsaved draft subfolder option (B052). | Either prompt/keep Advanced open as modal parent, or discard uncommitted drafts consistently. |
| Audio-only empty inputs | Warning dismissed left both sources off while the red start button stayed active (B033–B034). | Allow saving/displaying empty config, disable `REC` / `Start recording` (`targetReady = false`), and explain why on the status strip and tooltip. |
| `F12` vs `Shift+F12` | Modified `Shift+F12` appeared to trigger stop/F12 (B221, B228). | Strict exact-modifier matching; a single keystroke never dispatches two bindings, and key auto-repeat is suppressed for toggle hotkeys. |
| Countdown & start parity | Hotkey vs mouse start behaved inconsistently regarding countdown/remaining clock (B211 vs B223). | Single `RecorderController::start()` path. Countdown runs whenever enabled; timer shows elapsed time by default, or remaining time when a time-based auto-complete limit is active (explicitly marked `elapsed` vs `remaining`). |
| Preset name validation | Three spaces enabled `OK` (B354–B356). | Trim whitespace before validation; reject empty or duplicate names with inline hint. |
| Custom video size `0 × 0` | Switching to `Custom` displayed `0 × 0` (B181). | Pre-populate with current resolved dimensions and require positive integers (within codec bounds) before accepting `OK`. |
| Trim handles crossing | Dragging past the opposite handle merged grips visually while showing stale duration (B310–B314). | Track `inPts` and `outPts` independently of handle pixel width; clamp so `inPts + minDuration <= outPts` (min 1 frame or `100 ms`), update duration immediately, and reset draft cleanly when clicking `Cancel`. |
| Specific window status size | Status added `+6 px` (`3 px` decorative border per side) whereas Rectangle reported inner size (B328–B335 vs B263). | Always report the true **inner capture dimensions** on the status strip in both modes; store decorative border, DWM visible bounds, and encoder surface size separately. |
| Text overlay `Alpha` | Sample stayed visible at `Alpha 0%` (B091–B094). | Store `opacity` in `0–100%` (100% = opaque, matching Logo and Mouse highlight) and label consistently as `Opacity`. |
| Recovery diagnostics | Intact and truncated MP4 both showed one ambiguous warning (B276–B277). | Distinguish `Already intact`, `Missing index / unrecoverable`, `Repaired successfully`, and `Read/parse error` via FFmpeg probing; never mutate input bytes in place. |
| Odd / unaligned capture dimensions | Accepted `1203 × 709` in UI (B265). | Preserve exact user rectangle in UI; because `libobs` `obs_reset_video` masks output width to multiples of 4 and height to multiples of 2, pad the `Full Size` canvas and output size **upward** to the nearest `4 × 2` multiple (black border on the right/bottom) so selected pixels stay 1:1 with zero shrinking or clipping, and report the effective output dimensions. |
| Still capture (`F11`) self-exclusion | Idle `F11` included the main window while recording excluded it (B157–B158). | Consistently honor `Exclude Obscam from capture` across both video and `F11` stills by applying `WDA_EXCLUDEFROMCAPTURE` at the window level whenever enabled. |

---

## 3. System Architecture

### 3.1 High-Level Layering

```mermaid
flowchart TB
    subgraph UI["UI Layer (Qt 6 Widgets)"]
        Shell["Dark Frameless Shell (MainWindow, Home, Settings, Library)"]
        Overlays["Floating Overlays (RegionFrame, WindowPicker, Drawing, Countdown, Previews)"]
        Dialogs["Native Light Dialogs (Advanced, Recording, Format, Schedule, Timer, Recovery)"]
        Editors["Dark Child Editors (WebcamOverlayEditor, TextOverlayEditor)"]
        PlayerUI["PlayerWindow (Viewport, Transport, TrimTimeline)"]
    end

    subgraph App["Application & Service Layer"]
        State["AppState and SettingsStore (JSON, Transactional Drafts)"]
        Ctrl["RecorderController (Single Start/Stop/Pause Dispatcher)"]
        Jobs["AutoComplete, AutoPause, TimerManager, ScheduleManager"]
        LibIdx["LibraryIndex (QFileSystemWatcher + Async Metadata)"]
    end

    subgraph Engine["Engine & Platform Layer"]
        OBS["ObsEngine (SceneGraph, AudioRouter, EncoderFactory, StillCapture, Custom Sources)"]
        Media["MediaEngine (FFmpeg Probe, Thumbnails, Waveform, PlayerBackend, Exporter, Recovery)"]
        Win32["Win32Platform (Hotkeys, Hooks, DWM, DisplayAffinity, Tray, UAC, Power)"]
    end

    Shell --> Ctrl
    Shell --> State
    Overlays --> Ctrl
    Dialogs --> State
    Editors --> State
    PlayerUI --> Media
    Shell --> LibIdx

    Jobs --> Ctrl
    Ctrl --> OBS
    Ctrl --> Win32
    LibIdx --> Media
    OBS --> Win32
```

### 3.2 Authoritative State & Threading Model

- **Decoupled state (`AppState`)**:
  - `CaptureMode`: `None`, `Rectangle`, `Fullscreen`, `SpecificWindow`, `AroundMouse`, `Device`, `Game`, `AudioOnly`.
  - `CaptureTarget`: mode-specific descriptor (monitor device ID, physical-pixel `QRect`, `HWND` + `PID` + exe name + `TargetWindowState` (`Selected` | `Minimized` | `Lost`), DirectShow device ID + format, game capture policy + detected process/API/size).
  - `targetReady` (`bool`) + `notReadyReason` (`QString`).
  - `RecorderPhase`: `Idle`, `Countdown`, `Starting`, `Recording`, `Paused`, `Stopping`, `Error`.
  - `RecordingTelemetry`: `elapsedMs`, `remainingMs` (optional), `bytesWritten`, `freeDiskBytes`, `isCountdownLimit`.
  - Collapsing/expanding the shell, switching Home/Settings tabs, or opening/closing the player never rebuilds the active `libobs` scene or output.
- **Persistence (`SettingsStore`)**:
  - Stored as versioned JSON at `%APPDATA%/Obscam/config.json` (plus `presets.json` and `schedules.json`).
  - Every modal sheet clones the relevant sub-struct into a draft and commits only on `OK` (or `Apply`), emitting targeted change signals.
- **Threading rules**:
  - **Qt UI thread**: owns all `QWidget`s, `AppState`, `SettingsStore`, timers, and serialized calls into `ObsEngine` setup/teardown.
  - **OBS graphics thread**: executes custom `obs_source_info` / `obs_source_filter` rendering and `StillCapture` (`gs_texrender` + `gs_stagesurf` readback).
  - **OBS output/signal callbacks**: strictly non-blocking; marshal all state transitions (`start`, `stop`, `pause`, `unpause`, `deactivate`) back to the Qt UI thread via `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`. Never call `obs_reset_video`, `obs_reset_audio`, or `obs_shutdown` from an OBS callback.
  - **Background workers (`QThreadPool` / dedicated threads)**: `StillCapture` encoding, FFmpeg library probing/thumbnailing, waveform peak extraction, player demux/decode, FFmpeg clip export, and recovery remuxing.

### 3.3 Repository Layout

```text
c:/dev/obscam/
├── CMakeLists.txt
├── CMakePresets.json
├── cmake/
│   ├── FindLibObs.cmake
│   ├── FindObsFFmpeg.cmake
│   └── StageRuntime.cmake
├── resources/
│   ├── obscam.qrc
│   ├── app.rc
│   ├── obscam.manifest          # PerMonitorV2 DPI awareness, asInvoker
│   ├── icons/                   # Original SVG icon set
│   ├── artwork/                 # Original SVG landing-card illustrations
│   ├── shaders/                 # .effect files (webcam mask/border, blur region, cursor fx)
│   └── sounds/                  # Optional original click / shutter / event WAV cues
├── src/
│   ├── main.cpp
│   ├── core/                    # AppState, Settings, SettingsStore, Presets, CodecMatrix,
│   │                            # OutputNaming, HotkeyTypes, Log
│   ├── platform/                # HotkeyManager, InputHook (PTT/PTM/mouse/keys), DisplayInfo,
│   │                            # WindowTracker, UacHelper, TrayController, SystemPower,
│   │                            # AutoStart, ShellUtils (Recycle Bin, reveal), AudioDeviceInfo
│   ├── obs/                     # ObsEngine, SceneGraph, AudioRouter, SidecarAudioWriter,
│   │                            # EncoderFactory, StillCapture, SilenceDetector,
│   │                            # sources/{MouseFxSource, KeystrokeSource, AnnotationSource,
│   │                            #          WebcamMaskFilter, BlurRegionFilter}
│   ├── media/                   # MediaProbe, ThumbnailGenerator, WaveformGenerator,
│   │                            # PlayerBackend, MediaExporter, RecoveryService
│   ├── services/                # RecorderController, AutoCompleteMonitor, AutoPauseMonitor,
│   │                            # TimerManager, ScheduleManager, LibraryIndex
│   └── ui/
│       ├── theme/               # Palette tokens, DarkTheme.qss, IconProvider, NativeDialogBase
│       ├── shell/               # MainWindow, TitleBar, SourceToolbar, RecButton, NavStrip,
│       │                        # HomeView, GetStartedView, ModeDetailView, LibraryView,
│       │                        # SettingsView, GeneralPage, FpsPage, VideoPage, AudioPage,
│       │                        # ImagePage, AboutPage
│       ├── overlays/            # CountdownOverlay, RegionFrameWindow, RegionToolbar,
│       │                        # WindowPickerOverlay, AroundMouseTracker, DrawingOverlay,
│       │                        # DrawingToolbar, DevicePreviewWindow, WebcamPreviewWindow,
│       │                        # FpsHudOverlay, SavedToast
│       ├── dialogs/             # AdvancedDialog (6 tabs), RecordingSettingsDialog (7 tabs),
│       │                        # VideoFormatDialog, CodecOptionsDialog, FpsModeDialog,
│       │                        # AudioFormatDialog, DeviceSelectionDialog, ImageSettingsDialog,
│       │                        # AutoCompleteDialog, ThresholdDialogs, TimerSettingsDialog,
│       │                        # TimerWaitingDialog, ScheduleListDialog, ScheduleEditorDialog,
│       │                        # PresetManagerDialog, BlockedProcessDialog, CustomSizeDialog,
│       │                        # RecoveryDialog, ExportProgressDialog
│       ├── editors/             # WebcamOverlayEditor (900x600), TextOverlayEditor (938x491)
│       └── player/              # PlayerWindow, VideoViewport, TransportBar, TrimTimeline
└── docs/
    └── bandicam/                # Existing reference documentation (untouched)
```

### 3.4 Key Subsystem Designs

#### Dual-Theme Styling & Geometry
- **Dark frameless theme** (`MainWindow`, `WebcamOverlayEditor`, `TextOverlayEditor`, `PlayerWindow`, `RegionToolbar`, `DrawingToolbar`): scoped QSS using sampled palette tokens (`#344152` upper band, `#18222e` tool strip, `#283548` target strip, `#1e293b` body, `#2d92fe` active tile, `#f72723` record disc, `#ff5a1f` stop button). Frameless dragging and hit-testing use `WM_NCHITTEST` in `nativeEvent` for crisp Windows 11 snap/shadow behavior.
- **Overhanging `REC` disc**: `SourceToolbar` (`y 35–94`) hosts the `62 px` circular `RecButton` centered at `(577, 65)` painted as a child of the upper container so its bottom edge extends cleanly over the `NavStrip` border as in Bandicam.
- **Native light dialogs**: Modal property sheets (`Advanced`, `Recording settings`, `Format settings`, `Auto Complete`, `Device Selection`, `Scheduled Recording`, etc.) inherit Qt's default Windows style (not the dark QSS) with standard light tabs, group boxes, and bottom-right `OK`/`Cancel` buttons, preserving Bandicam's hybrid visual identity.
- **DPI handling**: `PerMonitorV2` manifest. UI layout uses logical pixel coordinates matching `implementation.md`; Win32 window bounds, monitor rectangles, cursor tracking, and `RegionFrameWindow` capture rects convert strictly to **physical pixels** with exclusive right/bottom (`width = right - left`, `height = bottom - top`).

#### Scene Graph & Compositing Order
A single OBS scene feeds both preview (`obs_display`) and output encoding. Layers bottom-to-top:
1. Base capture source (`monitor_capture`, `window_capture`, `game_capture`, or `dshow_input`) + crop/scale transform
2. `BlurRegionFilter` (optional rectangle blur mask)
3. Webcam (`dshow_input`, fanned out once) → flip/rotate/crop → `WebcamMaskFilter` (shape mask + solid/faded border) → chroma key (`chroma_key_filter_v2`) / background blur
4. `AnnotationSource` (live drawing canvas & optional whiteboard opaque backdrop)
5. `MouseFxSource` (cursor rendering/scale if overriding source cursor, click ripple rings, highlight halo)
6. Logo overlay (`image_source`, 9-point anchor + margins + opacity)
7. Text overlays (`obs-text` / `text-freetype2`, list order, macros `<#date1..4>`, `<#time1..2>`, `<#rectime>`, `<#cpu>`, `<#memory>`, `<#vsize>`)
8. `KeystrokeSource` (screen modes only, Small/Medium/Large, 9-point anchor)

Overlay positioning in `WebcamOverlayEditor` uses remaining travel after scaling: `x = round((canvasW - overlayW) * pctX / 100.0)` and `y = round((canvasH - overlayH) * pctY / 100.0)` (matching B238–B240).

#### Capture Modes & `libobs` Mapping
- **Fullscreen**: `monitor_capture` (`Auto`, `Method 1` DXGI, `Method 2` WGC). `All displays` composes all active monitors side-by-side onto the virtual desktop bounding rect.
- **Rectangle**: `monitor_capture` + crop transform (no source rebuild on move/resize). `RegionFrameWindow` draws a `3 px` outer border strictly outside the target rect, with a collapsible `29 px` top toolbar (`1284 × 724` inner → `1290 × 730` outer). `Ctrl+Alt+H` hides the frame without clearing bounds.
- **Around mouse**: `monitor_capture` with cursor-tracked crop update: `left = clamp(cursor.x - width / 2, L, L + W - width)`, `top = clamp(cursor.y - height / 2, T, T + H - height)`. Preserves exact preset menu including `480 × 268`.
- **Specific window**: `window_capture` (WGC preferred, BitBlt fallback) + `WindowPickerOverlay` (crosshair + magnified lens). `WindowTracker` matches `HWND` + `PID` + executable to reject recycled handles; closing while idle clears the target to `Get Started`; minimizing retains title/target; closing while recording holds last frame or stops gracefully per policy (default: stop and finalize cleanly with notification). Optional process-only audio uses `wasapi_process_output_capture`.
- **Game**: `game_capture` with API hook toggles, blocked-process list, and UAC policy (`Standard`, `Always admin`, `Admin for game mode only` via `ShellExecuteExW("runas")` passing `--mode=game`).
  - **Game FPS overlay & limiter**: `libobs` `win-capture` does not provide an in-game FPS HUD or frame limiter. M5 implements a transparent, click-through `WS_EX_TOPMOST` `FpsHudOverlay` anchored to the chosen 3×2 cell of the target game window (reading real game FPS via Windows ETW Present events with capture-cadence fallback; works for windowed/borderless; when `Show FPS in video` is enabled, renders a matching top-layer OBS scene text source since `game_capture` reads the swapchain directly). The `Set FPS Limit to` controls are shown disabled with a clear tooltip/note in M5. True exclusive-fullscreen HUD and render-thread frame limiting via a patched `graphics-hook{32,64}` are not currently supported; Obscam continues to use the official signed hook.
- **Device**: `dshow_input` shared between `DevicePreviewWindow` (`obs_display`) and recording output. Closing the preview window returns to `Get Started`; canceling `DeviceSelectionDialog` leaves the empty preview open with `targetReady = false`.
- **Audio only**: `wasapi_output_capture` / `wasapi_input_capture` with an audio-only FFmpeg output (MP3/WAV) and no active video encoder.

#### Audio Routing, Mixing & Sidecars
- Independent fields for master `Record sound`, primary speakers, primary microphone, and optional secondary device (each with endpoint ID, volume, mute, mono flag, and optional OBS filter such as noise suppression/gain).
- `Two Sound Mixing`: maps all active sources to OBS audio mixer Track 1; when disabled, assigns separate tracks (Track 1 primary speaker, Track 2 primary mic, Track 3 secondary).
- `Save audio tracks while recording` (`WAV` / `MP3`): `SidecarAudioWriter` subscribes to `obs_source_add_audio_capture_callback` (or mix callback) and encodes directly via FFmpeg/WAV writer on a worker thread, gating writes when `RecorderPhase == Paused` so sidecars match the paused video duration.
- `PTT` / `PTM`: driven by low-level keyboard hook without blocking the key.
- `obs_volmeter_create` feeds toolbar and Audio-only peak meters; `SilenceDetector` watches combined output RMS/peak when silence-based auto-complete is enabled.
- Independent separate webcam MP4 recording (when enabled) attaches a dedicated recording output sourced from a `video_output` / offscreen view (`obs_view`) of the raw webcam source.

#### Encoding, Pause & Crash Recovery
- **Runtime capability matrix**: built once at startup from `obs_enum_encoder_types` + GPU probes:
  - **MP4** (video): `obs_nvenc_hevc_tex`, `obs_nvenc_h264_tex`, `obs_x264` (plus QSV/AMF if detected), and `mpeg4` via `ffmpeg_output`. (audio): `ffmpeg_aac`, and `libmp3lame` via `ffmpeg_output` (or direct FFmpeg encoder).
  - **AVI** (video): via `ffmpeg_output` (`avi` muxer) — H.264 (NVENC/x264), `mpeg4` (FourCC `XVID` fallback; note `obs-deps` FFmpeg 8.1 omits `libxvid`), `mjpeg`, `rawvideo` (`yuv420p` / `bgr24`). (audio): `mp2`, `libmp3lame`, `pcm_s16le` (or `Preserve original format` using source sample rate/channels).
  - **Quality `10–100`**: mapped to a calibrated `CQP`/`CRF` curve (e.g., `80 → 18`, `100 → 10`, `50 → 30`, `10 → 46`) when `VBR` is selected; explicit kbps when `CBR` is selected. Keyframe interval options (`1, 24, 30, 60, 120, 150, 300` frames) convert to `keyint_sec = interval / fps` (or `keyint` for x264). Exact rational frame rates (`30000/1001`, `24000/1001`, `60000/1001`, etc.) are stored internally.
  - **VFR vs Prefer CFR**: `libobs` renders at a fixed tick cadence. `Prefer CFR` maps directly to standard `libobs` output; `VFR` is approximated by enabling skip-unchanged-frame / dynamic drop where supported and noted clearly in `FpsModeDialog` (cannot match true native variable-tick capture without bypassing `libobs`'s video compositor).
- **Pause/resume**: Uses `obs_output_pause` so output PTS advances continuously with paused wall-clock gaps excised (matching B162).
- **Crash-safe recording & recovery**: Default MP4 output uses `libobs` **`mp4_output`** (OBS's Hybrid MP4 muxer in `32.2.2`), producing a seekable, crash-recoverable MP4 without a `.bfix` sidecar or mandatory post-remux. `RecoveryDialog` uses FFmpeg to inspect and remux/salvage damaged fragmented MP4, MKV, or AVI files into a new output file while preserving the original bytes.

#### Still Capture, Library & Player/Editor
- **Still capture (`F11` & repeat timer)**: `gs_texrender` → `gs_stagesurf` readback on the graphics thread → off-thread encode (`BMP`, `PNG`, `JPG` normal 75 / high 95 / custom 20–100) compositing the separate Image Logo setting when enabled.
- **Media library**: `QFileSystemWatcher` + async worker probing new/modified files via FFmpeg (videos/audios) and `QImageReader` (images). Supports list/grid view, sort by Date/Name/Size, inline `F2` stem rename with Unicode & collision dialog, Recycle Bin `Del`, `Ctrl+A` multi-select, and context menus.
- **Player & trim editor**: Built directly on the staged OBS FFmpeg libraries (`avformat-62`, `avcodec-62`, `avutil-60`, `swscale-9`, `swresample-6`) + `QAudioSink` (master audio clock) + `QWidget`/`QOpenGLWidget` viewport.
  - Formats: `AVI`, `MP4`, `M4V`, `MOV`, `MKV`, `MP3`, `WAV`.
  - Transport: `Space` play/pause, stop (retains playback rate), 10 rates (`0.25×`–`3×`), `Left`/`Right` ±10 s source-time seek clamped to `[0, last_frame]`, mute preserving prior non-zero volume, fullscreen toggle (`Esc` exits).
  - Edit mode: filmstrip thumbnails (video) / peak waveform (audio), clamped `[in, out]` handles, `HW` encoder switch (NVENC vs CPU x264), non-destructive export (`<stem>_edit.<ext>`, auto-numbered on collision) via `ExportProgressDialog` with cancellation, opening the finished file in a new `PlayerWindow`.

---

## 4. Phased Implementation Milestones

Each milestone produces a compiling, runnable executable. No automated test code is written; verification is manual.

### M0 — Environment Setup & Project Bootstrap
- Install `Qt 6.11.3` (`msvc2022_64`) via Qt Maintenance Tool and build `libobs` `32.2.2` + `obs-deps` FFmpeg dev files into `C:\deps\obs-sdk-32.2.2` (Option B), caching official signed `graphics-hook{32,64}.dll`.
- Create `CMakeLists.txt`, `CMakePresets.json`, `cmake/FindLibObs.cmake`, `cmake/FindObsFFmpeg.cmake`, `cmake/StageRuntime.cmake`, `.gitignore`, `obscam.manifest` (`PerMonitorV2`), and `LICENSE`.
- Implement minimal `main.cpp` + `ObsEngine` (`obs_startup`, `obs_reset_video`, `obs_reset_audio`, curated plugin load, log enumerated sources/encoders, `obs_shutdown`) + empty dark `MainWindow`.
- **Manual check**: Configure & build cleanly with MSVC + Ninja; run staged `obscam.exe` (zero missing-DLL dialogs, no `obs-studio` folder dependency); confirm log lists `win-capture`, `win-dshow`, `win-wasapi`, `obs-nvenc`, `obs-x264`, `obs-ffmpeg`, `obs-outputs`, and exits cleanly.

### M1 — Main Shell, Theme & Original Assets
- Author original SVG icon set and custom-drawn/SVG landing-card artwork under `resources/`.
- Implement `AppState`, `Settings`, `SettingsStore` (JSON load/save), and `DarkTheme.qss`.
- Build frameless `MainWindow` (`650 × 564` expanded / `650 × 130` collapsed with fixed top edge, `WM_NCHITTEST` drag), `TitleBar`, `SourceToolbar` (overhanging `62 px` `RecButton`, mode tiles, split arrow, live telemetry slot, meter widgets), and `NavStrip`.
- Build `HomeView` (`Get Started` 4 primary + 4 secondary cards + 4 quick links, empty `Videos`/`Audios`/`Images` tabs), `ModeDetailView` (8-icon mode strip + layout skeletons for all 7 modes), and `SettingsView` (dynamic left rail: `General`, `FPS` in game mode, `Video`/`Image` or `Audio` in audio-only mode, `About`).
- **Manual check**: Compare layout, collapse/expand, hover tooltips, mode switching, and dynamic Settings rail against `docs/bandicam/screens/`. Confirm settings persist across restarts.

### M2 — Core Recording Pipeline (Fullscreen, Audio-Only & Still Capture)
- Implement `SceneGraph`, `AudioRouter` (WASAPI speaker/mic/secondary, mute, volume, `obs_volmeter`), `EncoderFactory` (MP4 NVENC H.264/HEVC + x264 + AAC/MP3 via `mp4_output` / `ffmpeg_output`), `OutputNaming`, and `StillCapture` (`F11` + repeat).
- Implement `RecorderController` state machine (`Idle` → `Countdown` → `Starting` → `Recording` ⇄ `Paused` → `Stopping` → `Idle`/`Error`), `CountdownOverlay` (`260 × 260` arc), `SavedToast`, `HotkeyManager` (exact modifiers, repeat suppression), and `WDA_EXCLUDEFROMCAPTURE`.
- Implement initial native light dialogs: `RecordingSettingsDialog` (`Sound` + `Options` tabs), `VideoFormatDialog` (MP4 subset), `AudioFormatDialog` (`MP3`/`WAV`).
- **Manual check**: Record Fullscreen MP4 (NVENC & x264) and Audio-only MP3/WAV; pause/resume and verify continuous PTS with `ffprobe` (gap excised); capture `F11` JPEG/PNG while idle and while recording; collapse/expand mid-recording; verify audio-only disables `REC` when both inputs are off; confirm `F12` vs `Shift+F12` never double-fire.

### M3 — Screen Target Modes & Floating Overlays
- Implement `DisplayInfo` (multi-monitor, physical/logical DPI) and `All displays` composition.
- Implement `RegionFrameWindow` (`3 px` outer border, edge/corner drag including reversed drags, odd dimensions, keyboard nudge, collapsible `29 px` `RegionToolbar`, size/aspect/recent/custom menus, `Ctrl+Alt+H` hide, opacity, `CustomSizeDialog`).
- Implement `AroundMouseTracker` (center-and-clamp across display bounds + preset sizes including `480 × 268`).
- Implement `WindowPickerOverlay` (crosshair + magnified lens, `Esc` cancel) and `WindowTracker` (`HWND`+`PID`+exe identity, `Selected`/`Minimized`/`Lost` states, `Specific window` mode + optional per-process audio).
- Implement `BlurRegionFilter` toggled from the rectangle toolbar.
- **Manual check**: Record an odd-sized rectangle (verify even-padded output & clean boundaries), move/follow cursor into display edges, bind a resizable window (cover, move, maximize, minimize, restore, close while idle and while recording), and toggle region blur.

### M4 — Full Configuration Dialogs, Codecs & Presets
- Build `AdvancedDialog` (General, Output + live naming example + subfolders, Hooking + `BlockedProcessDialog`, Language placeholder/English, Hotkeys full list + per-row reset, Others + UAC restart + global Reset).
- Expand `VideoFormatDialog` with AVI (`MPEG-4`, `Xvid` if built, `MJPEG`, `YV12`, `RGB24`, `MP2`/`MP3`/`PCM` + `Preserve original format`), `CodecOptionsDialog` (NVENC/HEVC/x264/Xvid VBR/CBR, GPU, profile, keyframe, colorspace, FourCC), and `FpsModeDialog` (`VFR`/`Prefer CFR`).
- Implement built-in format presets menu and `PresetManagerDialog` (Add/Edit/Rename/Delete/Up/Down, whitespace trimming, duplicate rejection).
- Implement `ImageSettingsDialog` (`Logo` tab).
- **Manual check**: Verify every dialog rolls back atomically on `Cancel`/`Esc`; verify dynamic row visibility across MP4/AVI codecs; verify preset creation, whitespace rejection, reorder, and apply; record sample AVI clips.

### M5 — Game Mode & Device Mode
- Implement `game_capture` wiring (waiting vs detected process/API/size, `targetReady` gating), blocked-process list enforcement, and `UacHelper` (`ADMIN` badge + relaunch with `--mode=game`).
- Complete `FpsPage` (3×2 grid retaining hidden anchor, `F9`/`Shift+F9`/`F10` hotkeys, limit field + `Only when capturing`) and `FpsHudOverlay` (external transparent click-through HUD).
- Implement `DeviceSelectionDialog` (DirectShow device enumeration, capability format dropdown, flip/rotate/deinterlace, custom audio) and `DevicePreviewWindow` (`obs_display`, cancel leaves empty preview, close returns to `Get Started`, zoom shortcuts `Alt+1..4`, fullscreen `Enter`).
- **Manual check**: Capture a DirectX/Vulkan/OpenGL window in Game mode, test FPS grid & hotkey states, and preview/record from a webcam or virtual camera in Device mode (including cancel and close lifecycle).

### M6 — Overlays & Live Drawing
- Complete remaining `RecordingSettingsDialog` tabs: `Webcam`, `Mouse`, `Keystroke`, `Logo`, `Text`.
- Build dark `WebcamOverlayEditor` (`900 × 600`, live preview, 6 position presets, size/X/Y sliders, flip/rotate/border, unlocked shape grid, chroma key & background blur) + `WebcamMaskFilter` + `WebcamPreviewWindow` (`Shift+Tab` maximize) + separate webcam MP4 output.
- Build dark `TextOverlayEditor` (`938 × 491`, checkerboard preview, alignment, font/size/margin/opacity/color/outline/shadow, live macro expansion, multi-item list ordering).
- Implement `InputHook` + `MouseFxSource` (cursor size, click ripples, highlight halo, optional click WAV cues) and `KeystrokeSource`.
- Implement `DrawingOverlay` + `DrawingToolbar` (`67 × 350`, whiteboard toggle, cursor, pen, highlighter, line, arrow, box, ellipse, numbering, inline text commit, eraser hit-test, clear all, width menu, undo/redo, `Ctrl+Alt+D` & tool hotkeys) + `AnnotationSource` compositing.
- **Manual check**: Record with webcam + shape + border, mouse highlight/clicks, keystrokes, logo, dynamic text macro (`<#rectime>`), and live whiteboard/annotation strokes; confirm compositing order and undo/redo.

### M7 — Automation, Scheduling, Tray, Sidecar Audio & Recovery
- Implement `TrayController` (tray icon, context menu, start minimized, minimize to tray, balloon suppression), `AutoStart`, and `SystemPower` (shutdown/hibernate).
- Implement `AutoCompleteDialog` (time/size/silence + `ThresholdDialogs` + post-recording actions incl. `Start new recording` & silence warning) and `AutoCompleteMonitor`.
- Implement `AutoPauseMonitor` (`GetLastInputInfo`, `5–60 s` intervals).
- Implement `TimerSettingsDialog` and `TimerWaitingDialog` (delay or clock time, progress bar, elapsed/remaining, cancel).
- Implement `ScheduleListDialog`, `ScheduleEditorDialog` (one-time/daily/weekly, end time vs duration, target, post-action), and `ScheduleManager`.
- Implement `SidecarAudioWriter` (WAV/MP3) and `PTT`/`PTM` hook wiring.
- Implement `RecoveryDialog` + `RecoveryService` (FFmpeg probe & non-destructive remux with distinct diagnostics).
- **Manual check**: Run short auto-complete by time, size, and silence (with `Do nothing` and `Start new recording`); verify timer countdown & cancel; run a 1-minute one-time schedule; verify sidecar WAV/MP3 sync across a pause; test `RecoveryDialog` on intact, truncated, and recoverable clips.

### M8 — Media Library
- Implement `MediaProbe`, `ThumbnailGenerator`, and `LibraryIndex` (`QFileSystemWatcher` + async worker pool, stale-event invalidation).
- Complete `Videos`, `Audios`, and `Images` views: list and thumbnail grid modes, sort (`Date`/`Name`/`Size`), path bar & folder switcher, status strip, right inspector pane (preview, metadata, delete, `Play`/`Open`, `Edit`).
- Implement inline `F2` stem rename (Unicode-safe, collision dialog preserving original selection and bytes), `Del` (Recycle Bin), `Ctrl+A` multi-select, and context menus.
- **Manual check**: Populate output folder with MP4, AVI, WAV, PNG; verify async thumbnails, sort switching, grid/list toggle, Unicode rename, duplicate rename rejection, multi-select delete, and instant refresh after new recordings.

### M9 — Independent Player, Trim Editor & Packaging
- Implement FFmpeg `PlayerBackend` (demux, decode, `swscale`, `swresample`, `QAudioSink` master clock, 10 playback rates `0.25×`–`3×`, frame-accurate seek).
- Build dark `PlayerWindow` (clean video/audio-only layout, `VideoViewport`, `TransportBar`, `Left`/`Right` ±10 s seek clamped to `[0, last_frame]`, mute/unmute restore, fullscreen toggle, empty launch state, failed-open error recovery).
- Build `TrimTimeline` (filmstrip for video, `WaveformGenerator` for audio, clamped `[in, out]` handles, `HW` switch, `Export`/`Cancel`).
- Implement `MediaExporter` (HW NVENC / CPU x264 / stream-copy option when applicable, WAV/MP3 audio trim, collision-safe suffixed output, no watermark) and `ExportProgressDialog` (progress + cancel).
- High-DPI pass (`125%`, `150%`, `200%`, multi-monitor) and portable package target (staged DLLs + plugins + data + `LICENSE` + third-party notices).
- **Manual check**: Play MP4/AVI/WAV at `0.5×`, `1×`, `2×`; verify ±10 s stepping at start/end boundaries; verify failed MP4 load followed by valid reopen; trim & export both MP4 and WAV; verify exported durations with `ffprobe` and check library update.

---

## 5. Not Currently Supported

- **Custom `graphics-hook{32,64}.dll` mode (not currently supported)**: An optional unsigned/patched hook DLL for true render-thread FPS limiting (`F10` / `Only when capturing`) and per-API in-game HUD rendering (D3D9, D3D10/11, D3D12, OpenGL, Vulkan) across exclusive fullscreen is not currently supported. Obscam ships only the official signed OBS `graphics-hook{32,64}.dll` binaries (for anti-cheat compatibility and to avoid altering shared `C:\ProgramData\obs-studio-hook\` files or system-wide Vulkan implicit layers), paired with the external transparent `FpsHudOverlay` and ETW-based Present FPS readout.

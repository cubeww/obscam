<div align="center">
  <img src="resources/icons/obscam.svg" alt="Obscam" width="112" height="112" />
  <h1>Obscam</h1>
  <p>An open-source Windows x64 screen, game, device, and audio recorder built with C++20, Qt 6 Widgets, <code>libobs</code>, and FFmpeg.</p>
  <p>No watermarks · No duration limits · No telemetry · <a href="LICENSE">GPL-3.0-or-later</a></p>
</div>

## Overview

Obscam provides a lightweight desktop recorder inspired by Bandicam's workflow, with all commercial, registration, and online-only features removed. Builds assemble a self-contained runtime tree so Obscam runs cleanly without conflicting with a system OBS Studio installation.

## Features

- **Capture modes**: Rectangle area (with window/content snapping and resize magnifier), fullscreen and all displays, specific window, around mouse, DirectShow video devices, game recording (`game_capture`), and audio-only (MP3/WAV).
- **Recording & output**: Hardware (NVIDIA NVENC, Intel QSV, AMD AMF — H.264 / HEVC / AV1) and CPU (x264, SVT-AV1, AOM-AV1) encoding via `libobs` and FFmpeg; crash-safe **MKV** and **Hybrid MP4** (plus legacy **AVI**); dual-layer Simple / native OBS encoder parameters; pause/resume; still image capture (BMP/PNG/JPG); and non-destructive MP4/MKV/AVI recovery.
- **Audio**: WASAPI speaker, microphone, and secondary device capture with up to 200% gain, live peak meters, AAC / Opus / FLAC / PCM encoding, mixed or multi-track output, optional sidecar WAV/MP3 tracks, and push-to-talk / push-to-mute.
- **Overlays & annotation**: Webcam overlay (shapes, borders, chroma key, optional separate MP4 recording), logo, dynamic macro text, GPU mouse effects, keystrokes, region blur, and live on-screen drawing / whiteboard.
- **Automation & tools**: Global non-consuming hotkeys, auto-complete (time, size, or silence), auto-pause on idle, centered countdown overlay, scheduled recording, built-in media library, and a standalone player with **default lossless stream-copy trimming** (plus optional frame-accurate re-encode).
- **Multi-language UI**: English and Simplified Chinese (`简体中文`), with automatic `libobs` plugin localization.
- **Game FPS overlay**: Real-time Present FPS readout via Windows ETW with an external transparent click-through HUD (and optional video burn-in), preserving the official signed OBS `graphics-hook` binaries.

## System Requirements

- **OS**: Windows 10 version 1903 (Build 18362) or later (64-bit x64), or Windows 11.
- **Graphics**: Direct3D 11-capable GPU and driver.
- **Runtime**: Portable builds bundle Qt 6, `libobs`, FFmpeg, and the MSVC C++ runtime DLLs (no separate Visual C++ Redistributable install required). On Windows 10/11 **N / KN** editions, install Microsoft's **Media Feature Pack**.

## Current Limitations

- **Windows x64 only.**
- **In-game FPS limiting and exclusive-fullscreen HUD** are not currently supported; Obscam ships only the official signed OBS `graphics-hook{32,64}.dll` binaries for anti-cheat compatibility.
- **External VFW codecs** for AVI are not supported; AVI uses built-in FFmpeg/OBS codecs only.

## Building

### Prerequisites

- Visual Studio 2022/2026 with MSVC v143 (`14.44+`) and Windows 11 SDK (`10.0.26100.0`)
- CMake `3.28+` and Ninja
- Qt `6.11.3` (`msvc2022_64`: Widgets, SVG, Multimedia, Shader Tools, Image Formats)
- Headless `libobs` `32.2.2` SDK, matching `obs-deps`, and official signed OBS `graphics-hook` binaries (default paths are defined in [CMakePresets.json](CMakePresets.json) and can be overridden via `CMakeUserPresets.json` or `-DQT6_ROOT`, `-DOBS_SDK_DIR`, `-DOBS_DEPS_DIR`, and `-DOBS_SIGNED_HOOKS_DIR`)

### Build & Package

```powershell
# Run from an MSVC x64 developer shell (v143 toolset, e.g. vcvarsall.bat x64 -vcvars_ver=14.44)
cmake --preset windows-x64-relwithdebinfo
cmake --build --preset windows-x64-relwithdebinfo --parallel

# Optional: assemble the portable folder and ZIP archive
cmake --build --preset windows-x64-relwithdebinfo --target package_portable --parallel
```

## License

Licensed under the [GNU General Public License v3.0 or later](LICENSE). See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party licenses.

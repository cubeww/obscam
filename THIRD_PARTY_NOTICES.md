# Third-Party Notices

Obscam itself is licensed under the **GNU General Public License v3.0 or later** (`GPL-3.0-or-later`). See [LICENSE](LICENSE) for the full text.

The staged and portable Windows x64 distributions bundle dynamic libraries and helper components from the following third-party open-source projects:

| Component | Version (Build Baseline) | License | Notes |
|---|---|---|---|
| **Qt 6** (`Core`, `Gui`, `Widgets`, `Svg`, `Multimedia`, `Network` plugins) | 6.11.3 | LGPL-3.0-or-later / GPL-3.0 | Dynamically linked. Uses `windowsmediaplugin.dll` for `QAudioSink` / `QMediaDevices`; Qt's `ffmpegmediaplugin` is excluded. |
| **OBS Studio / `libobs`** and curated plugins | 32.2.2 | GPL-2.0-or-later | Built headless against `obs-deps`. Official digitally signed `graphics-hook{32,64}.dll`, `get-graphics-offsets{32,64}.exe`, and `inject-helper{32,64}.exe` binaries are staged unmodified from OBS Studio `32.2.2`. |
| **FFmpeg** (`avcodec`, `avdevice`, `avfilter`, `avformat`, `avutil`, `swresample`, `swscale`) | 8.1 (`obs-deps 2026-07-15`) | GPL-3.0-or-later (with GPL encoders enabled) | Shared single ABI between `obs-ffmpeg.dll` and `obscam.exe`. |
| **x264** (`libx264`) | `obs-deps 2026-07-15` | GPL-2.0-or-later | Software H.264 encoder. |
| **LAME** (`libmp3lame`, linked into FFmpeg) | `obs-deps 2026-07-15` | LGPL-2.0-or-later | MP3 audio encoder. |
| **w32-pthreads** (`pthreads4w` / OBS wrapper) | 32.2.2 | GPL-2.0-or-later / Apache-2.0 | POSIX threads compatibility for `libobs`. |
| **zlib** | `obs-deps 2026-07-15` | zlib License | Compression support. |
| **libcurl** | `obs-deps 2026-07-15` | curl License | Transitive dependency of `obs.dll` / `obs-deps`. |
| **SRT** (`libsrt`) | `obs-deps 2026-07-15` | MPL-2.0 | Transitive dependency of `obs-ffmpeg`. |
| **libRIST** (`librist`) | `obs-deps 2026-07-15` | BSD-2-Clause | Transitive dependency of `obs-ffmpeg`. |

## Excluded Reference Material

- Behavior-reference notes and captures stored under `docs/bandicam/` in the source repository are **not** linked into the application and are **excluded** from all staged and portable distribution packages.
- All UI icons, landing-card artwork, and shaders in `resources/` are original assets authored for Obscam.

## Source & Upstream Links

- Qt: https://www.qt.io/ / https://code.qt.io/
- OBS Studio: https://github.com/obsproject/obs-studio
- obs-deps: https://github.com/obsproject/obs-deps
- FFmpeg: https://ffmpeg.org/
- x264: https://www.videolan.org/developers/x264.html

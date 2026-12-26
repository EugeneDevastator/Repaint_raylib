# RePaint

**RePaint** is a free, open-source, offline painting app for Windows, macOS, and Linux. It is written in C++ with Raylib and built around a shader-based brush engine with native 16-bit painting.

[![itch.io](https://img.shields.io/badge/itch.io-RePaint-FA5C5C?logo=itch.io&logoColor=white)](https://daveastator.itch.io/repaint)
[![GitHub](https://img.shields.io/badge/GitHub-Repaint__raylib-181717?logo=github&logoColor=white)](https://github.com/EugeneDevastator/Repaint_raylib)
[![Discord](https://img.shields.io/badge/Discord-Join%20the%20community-5865F2?logo=discord&logoColor=white)](https://discord.gg/HtCvjPKyb)
[![YouTube](https://img.shields.io/badge/YouTube-Watch%20tutorials-FF0000?logo=youtube&logoColor=white)](https://www.youtube.com/playlist?list=PLbvqc9wW3qag)
[![Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/F1F61TNO40)

## Why RePaint?

- **Free and open source** — licensed under AGPL v3.
- **Fully offline** — no servers, no ads, no data collection, no internet required.
- **No bloat** — no JavaScript, no web runtime, just a native desktop app.
- **Cross-platform** — Windows, macOS, and Linux builds.
- **Native 16-bit painting** — smooth gradients and ultra-transparent strokes without banding.
- **Shader-based brush engine** — every brush parameter can be modulated by tablet pressure, velocity, tilt, direction, and more.
- **Non-destructive layer transforms** — scale, rotate, and move layers without losing content.
- **Seamless texture painting** — paint and transform layers seamlessly for tileable textures.
- **Tablet support** — including a GPU resolver for notebooks.
- **Local AI tools** — Vulkan-based matte extraction, upscaling, and local Stable Diffusion through the bundled NNServer.
- **Your art is yours** — RePaint does not claim any rights over the artwork or content you create with it.

## Screenshots

![RePaint interface](docs/screenshot-2.png)

![RePaint artwork example](docs/screenshot-1.png)

## Download

Get the latest builds from [itch.io](https://daveastator.itch.io/repaint) (name your own price) or directly from the [GitHub latest release](https://github.com/EugeneDevastator/Repaint_raylib/releases/tag/latest).

| Platform | Download |
|----------|----------|
| Windows x64 | [repaint-windows.zip](https://github.com/EugeneDevastator/Repaint_raylib/releases/download/latest/repaint-windows.zip) |
| Windows x86 | [repaint-windows-32.zip](https://github.com/EugeneDevastator/Repaint_raylib/releases/download/latest/repaint-windows-32.zip) |
| Linux x64 | [repaint-linux.zip](https://github.com/EugeneDevastator/Repaint_raylib/releases/download/latest/repaint-linux.zip) |
| Linux x86 | [repaint-linux-32.zip](https://github.com/EugeneDevastator/Repaint_raylib/releases/download/latest/repaint-linux-32.zip) |
| macOS | [repaint-mac.zip](https://github.com/EugeneDevastator/Repaint_raylib/releases/download/latest/repaint-mac.zip) |
| NNServer (Windows) | [nnserver-windows.zip](https://github.com/EugeneDevastator/Repaint_raylib/releases/download/latest/nnserver-windows.zip) |
| NNServer (Linux) | [nnserver-linux.zip](https://github.com/EugeneDevastator/Repaint_raylib/releases/download/latest/nnserver-linux.zip) |

## Getting started

- **Press `F1` in the app** to see the current list of controls.
- **Watch tutorials:** [YouTube playlist](https://www.youtube.com/playlist?list=PLbvqc9wW3qag)
- **Join the community:** [Discord](https://discord.gg/HtCvjPKyb)
- **Report issues:** [GitHub Issues](https://github.com/EugeneDevastator/Repaint_raylib/issues)
- **Follow development:** [itch.io devlog](https://daveastator.itch.io/repaint/devlog)

## Features

### Brush engine
- Every brush parameter is modulatable — assign tablet pressure, velocity, tilt, direction, and more to any slider.
- Custom brush textures can be drawn directly inside the app.
- Multiple blend modes, stroke smoothing, smudge, line tools, and per-layer threshold/feather controls.
- Shaders can be edited at runtime.

### Painting and layers
- Native 16-bit per-channel painting with dithered export.
- Non-destructive layer transformations — scale down to 1 px and back without losing content.
- Seamless painting and seamless layer work for texture creation.
- Layer masks, opacity, blend modes, and texture editing.

### Local AI tools
- Matte extraction, upscaling, and local Stable Diffusion support through NNServer.
- Everything runs locally; no cloud service is required.

## AI disclaimer

- RePaint can use local neural networks such as LCM Dreamshaper 8 through NNServer.
- You are responsible for how you use generated content.
- If you share AI-generated work, clearly label it. Do not present AI-generated work as handmade.

## History

RePaint started as a graduation project — a pixel-based painter built with BCB6. In 2012 it was ported to Qt, and in 2026 it was ported to C++ and Raylib with a shader-based painting engine and runtime-editable shaders.

## Building from source

Requirements: CMake 3.20+, a C/C++ compiler, and the platform dependencies for Raylib (on Linux: X11 or Wayland development packages and OpenGL headers). Raylib, Dear ImGui, and rlImGui are fetched automatically by CMake.

```bash
# Linux
cmake --preset linux-release
cmake --build build/linux-release --parallel

# Windows (MSYS2 / MinGW)
./build-win64-rel.sh
```

Other presets are available in `CMakePresets.json`, including `linux-debug`, `win64-debug`, `win32-release`, `linux32-release`, and `mac-release`. The local AI server lives in `NNModelServer/` and can be built separately.

## License

Source code is licensed under **AGPL v3**: [![License: AGPL v3](https://img.shields.io/badge/License-AGPL_v3-blue.svg)](https://www.gnu.org/licenses/agpl-3.0)

**Content creation:** RePaint does not claim any rights over artwork or content you create with it. Your work is yours — use it however you want.

## Links

- [itch.io page](https://daveastator.itch.io/repaint)
- [GitHub repository](https://github.com/EugeneDevastator/Repaint_raylib)
- [Latest release](https://github.com/EugeneDevastator/Repaint_raylib/releases/tag/latest)
- [Discord](https://discord.gg/HtCvjPKyb)
- [YouTube tutorials](https://www.youtube.com/playlist?list=PLbvqc9wW3qag)
- [Ko-fi](https://ko-fi.com/F1F61TNO40)

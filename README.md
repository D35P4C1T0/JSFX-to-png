# jsfx-to-png

Minimal C++ library and CLI for rendering the `@gfx` section of simple JSFX files to PNG.

This project intentionally does not vendor YSFX/WDL. The `reference/` folder is for local study only and should stay out of commits.

## Build

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

## CLI

```sh
./build/jsfx-to-png --width 640 --height 360 examples/simple-meter.jsfx out.png
./build/jsfx-to-png --size 640x360 examples/simple-meter.jsfx out.png
./build/jsfx-to-png --slider 1=0.9 examples/simple-meter.jsfx out.png
```

If `--width` / `--height` are omitted, the CLI uses dimensions declared by `@gfx W H`, falling back to `640x360`.

## Library

```cpp
#include <jsfx_to_png/jsfx_to_png.hpp>

jsfx_to_png::RenderOptions options;
options.width = 640;
options.height = 360;
jsfx_to_png::render_file_to_png("plugin.jsfx", "plugin.png", options);
```

## Current Scope

The renderer is deliberately small but can draw many static JSFX UIs. It supports numeric expressions, variables, default/overridden sliders, simple user functions, simple ternaries, `@init`, and a useful subset of `@gfx` drawing calls:

- `gfx_set`
- `gfx_rect`
- `gfx_line`
- `gfx_lineto`
- `gfx_rectto`
- `gfx_circle`
- `gfx_gradrect` as a solid rectangle fallback
- `gfx_setpixel`
- `gfx_setfont` as state only
- `gfx_drawstr`, `gfx_drawnumber`, and `gfx_printf` using CoreText on macOS, with a tiny built-in bitmap fallback elsewhere
- `gfx_measurestr` approximately

Unsupported or approximate JSFX/EEL features currently include loops, full boolean/bitwise logic, full string semantics, cross-platform real fonts, images/blits, imports, audio processing, mouse interaction, and exact REAPER/YSFX compatibility. The API shape is meant to leave room for swapping in a fuller EEL runtime later.

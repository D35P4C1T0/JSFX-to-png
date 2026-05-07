# JSFX to PNG

Render the `@gfx` UI section of JSFX plugins to PNG from C++ or a small CLI.

**Alpha software:** this project is early, incomplete, and intentionally approximate. Expect missing JSFX/EEL2 features and visual differences from REAPER.

This project is a lightweight static renderer. It is useful for generating plugin thumbnails, catalog previews, documentation images, and quick visual checks without launching REAPER.

It is not a full JSFX host yet. The renderer implements a practical subset of EEL2 and REAPER `gfx_*` calls, with enough behavior to draw many static plugin UIs.

## Features

- C++17 library API
- CLI binary: `jsfx-to-png`
- Self-contained PNG writer
- Default size from `@gfx W H`, with CLI overrides
- Slider defaults and one-based slider overrides
- Numeric expressions, variables, simple functions, ternaries, loops, and indexed slots
- Common drawing primitives: rectangles, lines, circles, triangles, arcs, rounded rectangles, gradients, pixel read/write, and mul/add rectangles
- Text drawing via CoreText on macOS, with a tiny fallback renderer on other platforms
- Basic string support for labels and formatted values
- Simple `filename:N,path` PNG asset loading, `gfx_blit`/`gfx_blitext` sprite drawing, offscreen buffers, image dimensions, and blur rectangles

## Build

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

The project has no vendored JSFX runtime dependency. On macOS it uses Foundation, CoreGraphics, CoreText, and ImageIO for text and PNG asset loading.

## CLI

```sh
./build/jsfx-to-png examples/simple-meter.jsfx out.png
./build/jsfx-to-png --size 640x360 examples/simple-meter.jsfx out.png
./build/jsfx-to-png --slider 1=0.9 examples/simple-meter.jsfx out.png
./build/jsfx-to-png --background 202020 examples/simple-meter.jsfx out.png
```

Options:

- `--width <px>`: output width
- `--height <px>`: output height
- `--size <WxH>`: output size
- `--frames <count>`: number of `@gfx` passes
- `--slider N=VALUE`: override one-based JSFX slider value
- `--background RRGGBB`: background color

If no size is passed, the renderer uses `@gfx W H`. If the JSFX does not declare a size, it falls back to `640x360`.

## Library

```cpp
#include <jsfx_to_png/jsfx_to_png.hpp>

jsfx_to_png::RenderOptions options;
options.width = 640;
options.height = 360;
options.sliders.push_back({1, 0.75});

jsfx_to_png::render_file_to_png("plugin.jsfx", "plugin.png", options);
```

For in-memory rendering:

```cpp
const auto result = jsfx_to_png::render_file("plugin.jsfx", options);
jsfx_to_png::write_png_file("plugin.png", result.image);
```

## Current Scope

Supported or partially supported:

- `@init`, `@slider`, and `@gfx`
- slider defaults, aliases, `slider(n)`, and CLI overrides
- simple user functions, including expression-return helpers
- `loop`, `while`, ternaries, bitwise/logical ops, EEL-style `^`
- array-like slots such as `foo[i]`
- `sprintf`, `strcpy`, string literals, and `#name` string handles
- `gfx_set`, `gfx_rect`, `gfx_line`, `gfx_lineto`, `gfx_rectto`
- `gfx_circle`, `gfx_triangle`, `gfx_roundrect`, `gfx_arc`
- `gfx_gradrect`, `gfx_muladdrect`, `gfx_getpixel`, `gfx_setpixel`
- `gfx_setfont`, `gfx_measurestr`, `gfx_drawstr`, `gfx_drawnumber`, `gfx_drawchar`, `gfx_printf`
- `filename:N,path` PNG assets, simple `gfx_blit`, `gfx_blitext`, `gfx_dest`/`gfx_setimgdim` offscreen buffers, `gfx_getimgdim`, and `gfx_blurto`

Known limitations:

- no full EEL2 runtime yet
- imports are expanded for static rendering, but runtime side effects remain approximate
- rotation, blend modes, and `gfx_loadimg` are incomplete
- mouse interaction and audio processing are not simulated
- cross-platform font fidelity is basic outside macOS
- output aims for useful static previews, not pixel-perfect REAPER compatibility

## Examples

```sh
./build/jsfx-to-png examples/simple-meter.jsfx /tmp/simple-meter.png
./build/jsfx-to-png examples/syntax-showcase.jsfx /tmp/syntax-showcase.png
```

## Project Notes

This repository intentionally does not vendor YSFX or WDL. The API is kept small so a fuller EEL2/runtime backend can be added later without changing basic usage.

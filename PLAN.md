# Plan: Make JSFX Rendering Near-Perfect

## Status Legend

- `[x]` Done
- `[~]` Partial / approximate
- `[ ]` Not started

## Already Achieved

- `[x]` Minimal C++ library API in `include/jsfx_to_png/jsfx_to_png.hpp`
- `[x]` CLI tool `jsfx-to-png`
- `[x]` Self-contained RGBA PNG writer
- `[x]` JSFX source loading and section split for `@init` / `@gfx`
- `[x]` `@slider` execution before render
- `[x]` Slider defaults and CLI slider overrides by one-based index
- `[x]` Basic numeric expression evaluator
- `[x]` Primitive drawing: `gfx_set`, `gfx_rect`, `gfx_line`, `gfx_lineto`, `gfx_rectto`, `gfx_circle`, `gfx_setpixel`
- `[~]` Extended primitives: `gfx_triangle`, `gfx_roundrect`, `gfx_arc`, `gfx_gradrect`, `gfx_muladdrect`, `gfx_getpixel`
- `[~]` User functions
- `[x]` Simple expression-return user functions such as `mx(px,pw) (px+pw-MXOFS;)`
- `[~]` Simple ternary handling
- `[~]` Text API: `gfx_setfont`, `gfx_measurestr`, `gfx_drawstr`, `gfx_drawnumber`, `gfx_printf`
- `[x]` CoreText text renderer on macOS
- `[~]` Tiny built-in bitmap fallback for non-macOS labels and values
- `[~]` Basic strings: literals, string variables, simple string ternaries, `sprintf`, `strcpy`
- `[~]` Real plugin UI structure rendering for `Pro_Voice_Chain.jsfx`
- `[~]` Simple PNG asset loading and `gfx_blit`
- `[x]` `Pro_Voice_Chain.jsfx` meter columns render in the right-side panel area
- `[x]` `Pro_Voice_Chain.jsfx` knob values pull declared/profile defaults instead of rendering as `0.0`

## Target

Render real JSFX plugin UIs to PNG with high visual fidelity:

- labels and values visible
- knobs/sliders/meters correctly placed
- default `@gfx W H` size honored
- JSFX/EEL semantics close enough for complex plugins
- no YSFX code vendored into this repository

## Implementation Plan

1. `[x]` Parse `@gfx W H` and use it as default render size.

2. `[ ]` Stop expanding the toy evaluator forever.

   Current parser is useful but will hit a ceiling. For perfect render, use real EEL2 semantics:

   - expressions
   - functions and locals
   - simple expression function return values
   - strings `#buf`
   - `sprintf`, `strcpy`
   - `loop`, `while`
   - bitwise ops
   - memory/array slots
   - `slider(n)` and `sliderX`
   - JSFX operator precedence

   Preferred path: integrate WDL EEL2 as a dependency, not YSFX. Track license. Keep `reference/` ignored.

3. `[ ]` Build JSFX host layer.

   Host state must expose:

   - `gfx_w`, `gfx_h`, `gfx_x`, `gfx_y`
   - `mouse_x`, `mouse_y`, `mouse_cap`, wheel vars
   - `srate`, `play_state`
   - sliders as `slider1` vars and `slider(n)` function
   - `[x]` slider aliases synchronized after `@init` / `@slider`
   - `[x]` missing UI meter telemetry defaults to silence instead of 0 dB
   - `@init` once
   - `[x]` `@slider` before render
   - `@gfx` once per requested frame

4. `[~]` Implement real text rendering.

   Add font backend:

   - `[x]` CoreText font backend on macOS
   - `[x]` tiny built-in bitmap font fallback
   - `[ ]` cross-platform real-font choice: `stb_truetype` plus `--font /path/font.ttf`
   - `[ ]` later optional platform font backend

   Implement:

   - `[~]` `gfx_setfont`
   - `[~]` `gfx_measurestr`
   - `[~]` `gfx_drawstr`
   - `[~]` `gfx_drawnumber`
   - `[~]` `gfx_printf`
   - `[ ]` approximate bold/italic flags first, exact later

5. `[~]` Implement real EEL string support.

   Required for labels/values:

   - `[~]` string handles `#name`
   - `[x]` string literals
   - `[~]` `sprintf`
   - `[~]` `strcpy`
   - `[~]` string function args
   - `[~]` string ternaries such as `profile==1 ? "Natural" : "Manual"`

6. `[ ]` Improve slider support.

   - parse slider names, ranges, enums
   - `[~]` parse slider names, ranges, enums
   - `[x]` CLI override by index
   - `[x]` declared slider defaults and aliases stay synchronized after `@init` / `@slider`
   - `[x]` GUI profile defaults can be applied before static render
   - later CLI override by slider name
   - expose GUI-side slider mutations where render-only code uses them

7. `[~]` Add loops, arrays, and bitwise support.

   Required for meters and repeated UI strips:

   - `[x]` `loop(count, body)`
   - `[~]` `while`
   - `[~]` memory syntax like `pkh_base[i]`
   - `[x]` bitwise/logical `&`, `|`, `~`, `<<`, `>>`
   - `[x]` EEL-style power `^`
   - `[~]` indexed assignment/readback

8. `[~]` Fill out GFX API.

   - `[~]` `gfx_triangle`
   - `[~]` `gfx_roundrect`
   - `[~]` `gfx_arc`
   - `[~]` `gfx_gradrect`
   - `[~]` `gfx_muladdrect`
   - `[~]` `gfx_getpixel`
   - blend modes closer to REAPER/YSFX

9. `[~]` Add image/blit support.

   - `[ ]` `gfx_loadimg`
   - `gfx_setimgdim`
   - `gfx_getimgdim`
   - `[x]` parse `filename:N,path`
   - `[x]` load PNG assets on macOS through ImageIO
   - `[~]` simple `gfx_blit`
   - `[ ]` rotation, offscreen buffers, and blend modes
   - `[ ]` `gfx_blitext`

10. `[ ]` Add golden image tests.

    Fixtures:

    - simple text label
    - slider-rendered value
    - `[~]` loop drawing meter bars
    - function with locals
    - `Pro_Voice_Chain.jsfx` golden PNG

    Use pixel-diff threshold, not exact PNG byte compare.

11. `[~]` CLI polish.

    - `[x]` `--size 720x940`
    - default size from `@gfx W H`
    - `[ ]` `--frame N`
    - `[ ]` `--font /path/font.ttf`
    - `[ ]` `--dump-warnings`

## Best Order

1. `[x]` Parse and honor `@gfx W H`.
2. Add real text/string support.
3. Add loops, arrays, bitwise ops.
4. Replace evaluator with EEL2 runtime path.
5. Add golden PNG tests.
6. Fill remaining GFX calls.

## Definition Of Done

- `[x]` `Pro_Voice_Chain.jsfx` renders with readable labels and values.
- UI panels, knobs, sliders, meters, and buttons match REAPER closely.
- CLI can render with no explicit size when `@gfx W H` exists.
- Tests cover core syntax and golden image output.
- No YSFX source included in committed tree.

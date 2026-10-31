# Canvas web roadmap

Canvas moves to the browser and stays there: C++ compiled to WebAssembly, calling the browser's WebGPU, with no
expectation of running on the desktop. Forge remains the renderer for everything else. Written 2026-10-31 as a
starting point for discussion; nothing here is built yet, and the open questions at the end come first.

This is a new web renderer that keeps the shape of the Canvas API, not a backend swap. The API changes where the
browser forces it to, and those places are listed below.

---

## Why this split

- Canvas is already Windows only. `src/canvas/context.cpp` is bound to WGL, so CMake forces `RNDR_CANVAS` off on
  Linux and Android, and OpenGL 4.5 rules out macOS. Leaving the desktop drops one platform, not four.
- The browser supplies WebGPU, so there is no Dawn or wgpu-native to build, pin and describe in builder rules.
- A single target is simpler than a backend abstraction over OpenGL and WebGPU.
- Canvas is small: about 8.8k lines across source and headers, 86 distinct OpenGL functions, and no geometry
  stages, tessellation or multi-draw, none of which WebGPU would offer.
- Forge sources and Forge samples include nothing from Canvas, so Forge is untouched.

---

## What the desktop loses

This is the real cost of the plan.

- Canvas holds the only text, shape, grid, cubemap and PBR renderers in the repo. Forge has none.
- `src/imgui-system.cpp` is Win32 and OpenGL3 only, and Forge has no ImGui backend, so the desktop loses ImGui.
- `window-sample` and `text-rendering-sample` render through Canvas and go or get rebuilt on Forge.
- `[canvas]` stops running in the native `rndr-test`.
- `RNDR_CANVAS` defaults to ON and `RNDR_FORGE` to OFF. The defaults have to flip, or a stock desktop configure
  ends up with no renderer.

---

## Hard parts, in order of size

### 1. Shaders

Canvas compiles Slang at run time, and CMake refuses `RNDR_CANVAS` without the compiler. There is no Slang in the
browser build, so shaders have to compile on the host, the way Android already does it.

- Slang to WGSL at build time.
- Reflection baked beside the WGSL, since `Brush` reads it to bind uniforms and textures.
- The inline Slang in the built-in renderers moves into that build step.
- `Shader` built from source at run time goes away, or becomes a load of a precompiled result.
- WebGPU has no push constants in core, and `Brush` binds resources one at a time where WebGPU wants bind groups
  created up front. `Brush` needs a rethink, not a translation.

Unverified: how good Slang's WGSL output is on the shaders Canvas actually has. The spike below exists to answer
this, and the rest of the plan depends on the answer.

### 2. Main loop

Samples run `while (!window->IsClosed())`, which freezes a browser tab. The browser needs a per-frame callback
driven by `requestAnimationFrame`, so `Application` needs a web version: a canvas element as the window, DOM events
as input, and the caller's loop body handed over as a function.

### 3. Async

Device creation and buffer mapping are asynchronous in WebGPU, and the browser cannot block on them without JSPI or
Asyncify.

- A static `Create` returning `Expected` cannot hold for device creation.
- `Texture::Read`, `ReadRegion` and `ReadLayer` are synchronous today and have to change.

Proposed: callbacks for both, without Asyncify or JSPI. Single threaded at first, since WASM threads need COOP and
COEP headers from whatever serves the page.

### 4. Opal

Opal 0.10.0 does not mention emscripten anywhere in its source. It needs a port first, and that happens in the Opal
repo, not here. The Android CI failure on `src/process.cpp` shows the kind of gap to expect.

### 5. Core depends on Canvas

- `include/rndr/file.hpp` includes `rndr/canvas/renderers/pbr-renderer.hpp`.
- `src/projection-camera.cpp` includes `rndr/canvas/projections.hpp`.

Both have to leave Canvas whichever way the rest goes, or the desktop build cannot drop it. File loading is blocking
`fopen`; the emscripten preloaded virtual filesystem keeps that working at first.

### 6. Tests

`[canvas]` needs a headless browser with WebGPU, in CI as well as locally, apart from the single native `rndr-test`
binary. The `ForgeFixture` rule holds here too: a run that found no device must not look like a run that passed.

### 7. Smaller API gaps

- `TimestampQuery` becomes an optional feature, with coarser placement than `glQueryCounter`.
- `glBlitNamedFramebuffer` has no direct equivalent, so blits and resolves become render passes.
- `GetNativeHandle()` returning a `u32` cannot mean anything, and `gl-result.hpp` goes with OpenGL.
- ImGui has a WebGPU backend, which `imgui-system.cpp` would need alongside a web platform backend.

Out of the first web build: audio, which needs a WebAudio device beside WASAPI and AAudio, and assimp and KTX, whose
assets can be converted on the host.

---

## Order

1. Untangle core from Canvas (hard part 5). Worth doing regardless of what the spike says.
2. Port Opal and rndr's core to emscripten, in CMake first, the way Android started.
3. Spike: one Slang shader through WGSL to a triangle in a browser. Decides whether the plan stands.
4. `Application`, window and input on the web.
5. Port the renderers, with the shader build step and the `Brush` rework.
6. Tests in a headless browser.
7. Delete OpenGL, WGL and `glad`, and flip the build defaults.

---

## Open questions

- Does any desktop project outside this repo, such as the video player, use Canvas or ImGui? If none does, OpenGL is
  deleted at cutover. If one does, the OpenGL Canvas is frozen until a replacement exists on Forge.
- Is builder expected to target emscripten, or does the web stay CMake only for now, as Android has?
- Does the C++ API stay the public surface, or do pages need a JavaScript or TypeScript binding as well?
- Which browsers are the target? Unverified: current WebGPU and JSPI support, which decides how far this reaches.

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
browser build, so shaders have to compile on the host, the way Android already does it. The target is WGSL rather
than SPIR-V: `createShaderModule` in a browser takes WGSL text.

**Decided, 2026-10-31:** baked shaders are embedded in the `.wasm`, built-in and application shaders alike, and
Canvas stops taking Slang source at run time.

- Slang to WGSL at build time, through the bake tool described below.
- The build generates C++ holding the WGSL and a reflection table of names, bindings and layouts. A shader cannot
  drift from the code binding it, needs no fetch, has no failure path and is available synchronously.
- Reflection JSON stays on the host. It runs to 4-33 KB per entry point, more than the shader, and would bring a
  JSON parser into the WASM.
- `Shader` takes a baked shader instead of source. The inline Slang in the built-in renderers moves into the build
  step.
- Changing a shader means rebuilding the `.wasm`. WGSL compresses with it under the server's gzip or brotli.
- Separate files over HTTP are added only if an application needs to swap shaders without a rebuild, since they
  bring async and a network failure path into `Shader`. `slang-wasm` in the page is left for a live shader editor.
- WebGPU has no push constants in core, and `Brush` binds resources one at a time where WebGPU wants bind groups
  created up front. `Brush` needs a rethink, not a translation.
- A `Sampler2D` comes out of Slang as two bindings, a texture and a sampler, and `Brush` has to fill both.

**Decided, 2026-10-31:** Slang is the only source of truth for what the CPU and the GPU share. A bake tool generates
the C++ structs from reflection, and nobody writes them by hand.

A header included from both sides would need padding by hand, since C++ knows neither std140 nor WGSL alignment, and
C++ as the source would mean parsing C++. Reflection already has the exact offsets per layout: those of `InstanceData`
match the hand-written struct in `pbr-renderer.hpp`.

The tool is a host C++ executable on `ShaderCompiler` in `src/core`, which gains a WGSL output and struct layouts in
its reflection.

- `CompileResult` already carries `parameters` and `vertex_inputs`, and entry points are discovered, not listed.
- The options stay in one place, rather than a second list to keep equal, the way `cmake/shaders.cmake` does with a
  test guarding it. They include `-matrix-layout-row-major`, which `ShaderCompiler` sets and which changes the WGSL.
- Python stays out of the build. The tool builds in the host configuration builder adds to a cross build, and runs
  as a step.
- It is not web specific. A SPIR-V target later would give Forge the same structs.

It generates a header and a `.cpp` per `.slang` into the build directory, not checked in, through a builder step,
with a depfile so an `#include`d Slang file triggers a rebuild.

```cpp
namespace Rndr::Canvas::Baked::CanvasPbr
{
struct InstanceData
{
    Matrix4x4f model_transform;
    // ...
    u32 material_flags;
};
static_assert(sizeof(InstanceData) == 192);
static_assert(offsetof(InstanceData, material_flags) == 188);

extern const BakedShader k_shader;
inline constexpr UniformSlot<FrameConstants> k_frame_constants{1};
inline constexpr StorageSlot<InstanceData> k_instances{0};
inline constexpr TextureSlot k_albedo_texture{2, 3};
}
```

- The `static_assert`s cover every field, and gaps become explicit padding fields.
- Typed slots replace the strings `Brush` takes today, so renaming a field in Slang breaks the compile rather than
  failing at run time.
- `TextureSlot` holds the texture and sampler pair, which hides the `Sampler2D` split.
- `FrameConstants` uploads whole rather than a field at a time, which fits bind groups and settles part of the
  `Brush` rework.
- `VertexInput` gets the same treatment: a struct and a vertex layout.

Still to settle:

- A struct used in both uniform and storage buffers can differ in layout. Proposed: the tool refuses it and the
  author splits the struct.
- `static const` values such as `k_flag_albedo_texture` are probably missing from reflection, which has not been
  checked. The CPU copies stay by hand, or move to a small shared include.
- `float3` generates `Vector3f` where code like `SetCameraPosition` holds a `Point3f`. The caller converts.

Checked on 2026-10-31: `slangc` 2026.10.2, the pinned version, compiled both entry points of
`bitmap-text-render.slang` and `canvas-pbr.slang` to WGSL. The PBR fragment shader is 13.4 KB, 3.1 KB gzipped, from
a run without the row-major option. The PBR vertex shader also compiles with it.

The spike settled the core of it, 2026-11-01: a Slang shader with a uniform matrix, compiled to WGSL with
`-matrix-layout-row-major`, renders correctly in a browser on a real GPU, see step 3 of the order. Slang stores the rows
as an array of `vec4` and multiplies `v * M`, so a row-major `Matrix4x4f` goes in by `memcpy`. Still unverified: textures,
samplers and storage buffers through WGSL, the PBR shaders in a browser, and the inline shaders in the grid, shape and
cubemap renderers.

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
repo. The Android CI failure on `src/process.cpp` shows the kind of gap to expect.

The port happens on Opal's `web` branch, cut from `main` at 0.11.0, and `canvas-web` follows that branch rather than a
tag: CMake through `GIT_TAG web`, builder through `{"path": "../opal"}`, since a builder `url` needs a fixed
`sha256`. CMake picks up new commits at configure time, and builder uses whatever the local checkout holds, so that
checkout has to stay on `web`. Before this reaches `master`, Opal's work merges to `main` and rndr pins a tag again.

**Decided, 2026-10-31:** the first web build is wasm64 (`-m64`). `String` packs its SSO flag and size into the
top bits of the allocator pointer and has `static_assert(sizeof(void*) == 8)`, so wasm32 fails nearly everywhere rndr
includes it. wasm32 is dealt with if it turns out to be needed.

What that costs:

- Safari, on macOS and iOS, does not run Memory64. Chrome has since 133 and Firefox since 134, so those two are the
  target for now.
- `emdawnwebgpu`, the WebGPU binding emscripten uses, works under `MEMORY64`. The spike ran on it as wasm64: adapter,
  device, pipelines, a canvas surface, a texture copy and a buffer map.
- Unverified: `-sMEMORY64=2`, which as remembered lowers a wasm64 build to run on wasm32 engines. If it holds, it may
  reach Safari without changing `String`.

The steps are in [Opal port](#opal-port) below.

rndr itself needs `RNDR_WEB` in `definitions.hpp`, where `RNDR_DEBUG_BREAK` and the like branch, and link flags for
memory growth and a larger stack.

### 5. Core depends on Canvas

Done, 2026-11-01.

- `include/rndr/file.hpp` included `rndr/canvas/renderers/pbr-renderer.hpp` and used nothing from it, so the include
  went.
- `src/projection-camera.cpp` needed `Canvas::Orthographic` and `Canvas::Perspective`. They moved to
  `rndr/projections.hpp` as `OrthographicOpenGL` and `PerspectiveOpenGL`, beside the Vulkan pair.

`ApiComplexity::Basic` still means OpenGL's depth range of -1 to 1, and WebGPU's is 0 to 1, so the projection Canvas
uses changes when the renderers move.

The core then compiled for the web in Debug and Release with `builder build --platform=web`, in the second half of
step 2 of the order, and a small program linked against it ran under Node: projections, `ProjectionCamera`, `Bitmap`
and the clock. It needed `RNDR_WEB`, and rules that leave out `process.cpp` and `socket.cpp` in `opal.rules.cpp`, the
OpenGL backend in `imgui.rules.cpp`, and Slang. `application.cpp` and `platform-application.cpp` stay out of the web
build until step 4, since `Application` is built around a window. `assimp`, `ktx`, `tests` and `samples` default off
on the web, so `rndr_test` does not build there yet.

### 6. Tests

`[canvas]` needs a headless browser with WebGPU, in CI as well as locally, apart from the single native `rndr-test`
binary. The `ForgeFixture` rule holds here too: a run that found no device must not look like a run that passed.

### 7. Smaller API gaps

- `TimestampQuery` becomes an optional feature, with coarser placement than `glQueryCounter`.
- `glBlitNamedFramebuffer` has no direct equivalent, so blits and resolves become render passes.
- `GetNativeHandle()` returning a `u32` cannot mean anything, and `gl-result.hpp` goes with OpenGL.
- ImGui has a WebGPU backend, which `imgui-system.cpp` would need alongside a web platform backend.

### 8. Files

A browser has no filesystem. Emscripten gives an in-memory one that is reset on each page load.

1. Bundled, in the first build: `--preload-file` packs assets into a `.data` file, and `fopen`, `Opal::Exists`,
   `ReadEntireFile` and `LoadImage` work unchanged. The whole pack downloads before the first frame.
2. Lazy, later: an async fetch on `emscripten_fetch`, feeding `DecodeImage` and `DecodeAudioClip`, which take bytes
   already. Textures need a matching path from memory.
3. Saves, only if something needs them: IDBFS or OPFS, with an async sync. `SaveImage` becomes a browser download.

`RNDR_CORE_ASSETS_DIR` is a host path baked in at compile time, and the web build points it at a virtual path.

The first is in, with step 7 of the Web Canvas: `RNDR_CORE_ASSETS_DIR` is `/rndr-assets` on the web, and a program's
module packs what it reads there with `PreloadAssets` in `rndr.rules.cpp`, file by file, since `assets/` is 1.3 GB.

### 9. Threading

The first build is single threaded. Outside Forge the only threads are in the audio device backends, and audio is out
of it, so the Canvas path uses none.

- Opal needs defined behaviour rather than threads: creating a thread returns an error, and a wait nothing can wake
  is a contract violation, not a silent hang.
- Nothing may block the main thread. WebGPU callbacks only run after returning to the browser, so waiting on the GPU
  in a loop deadlocks, and `SleepCurrentThread` stays out.
- Audio is the real decision, later. An AudioWorklet over shared memory needs `-pthread`, COOP and COEP headers and a
  thread pool created up front, which makes it a second build flavour.

Out of the first web build: audio, which needs a WebAudio device beside WASAPI and AAudio, and assimp and KTX, whose
assets can be converted on the host.

---

## Order

1. Untangle core from Canvas (hard part 5). Worth doing regardless of what the spike says.
2. Teach builder emscripten, since Opal's CI is builder only and builder's host configuration runs the bake tool.
   Then port Opal, then rndr's core.
3. Spike: one Slang shader through WGSL to a triangle in a browser, built as wasm64, with a readback that checks a
   row-major matrix arrives correct. Decides whether the plan stands. **Done, 2026-11-01: it stands.** In Chromium 152
   on an NVIDIA GPU, emscripten 6.0.13 with `--use-port=emdawnwebgpu`, linked against `libRndr.a`, a triangle drew on a
   canvas with `sizeof(void*) == 8`. Every one of the 4096 readback pixels not within a pixel of an edge matched what
   the CPU worked out from the rndr matrix. The same program without `-matrix-layout-row-major` fails with 934
   mismatched, so the check tells the two apart, and the flag is required. It ran on callbacks alone, as hard part 3
   proposed: no Asyncify, no JSPI, and `main` returned at once. Not covered: Firefox, a software adapter, and rndr's
   pinned Slang, since this ran on the Vulkan SDK's `slangc`.
4. `Application`, window and input on the web. See the section below.
5. The bake tool, then the renderers on top of it with the `Brush` rework. See [Bake tool](#bake-tool) and
   [Web Canvas](#web-canvas) below. **Done, 2026-11-15,** but for running the sample in a visible window of the default
   browser.
6. Tests in a headless browser.
7. Delete OpenGL, WGL and `glad`, and flip the build defaults.

---

## Application on the web

Step 4 of the order, read against `canvas-web` at `829d321` on 2026-11-02. `PlatformApplication` and `GenericWindow` are
interfaces and `SystemMessageHandler` already carries what `InputSystem` needs, so the web is one more backend beside
Linux and Android, with one API addition.

**Done when** a sample in a browser opens a canvas, clears it through WebGPU, ticks frames and reports keyboard and mouse
input, with `application.cpp` and `platform-application.cpp` back in the web build.

Two things shape it:

- **`main`'s stack does not survive.** The browser needs `main` to return, so a loop body cannot reach `app` and `window`
  as locals. The frame's state lives on the heap and the loop owns it. The spike got away with globals.
- **Events cannot be pulled.** DOM callbacks fire between frames, not inside `ProcessSystemEvents`. `WebApplication`
  queues them and drains the queue in `ProcessSystemEvents`, so handlers run at the same point in a frame as on the
  desktop. `timeout_ms` is ignored, since nothing may block.

Steps:

1. **Frame loop. Done, 2026-11-02.** `Application::RunFrames` takes an owned `FrameHandler`, whose `Frame` returns false
   to stop. It is static, because the handler owns the `Application` and may destroy it. On the desktop it loops in place,
   so `while` loops keep working and no sample has to move.
2. **Backend skeleton. Done, 2026-11-02.** `WebApplication` and `WebWindow` in `platform/`, `RNDR_WEB` branches in
   `application.cpp` and `platform-application.cpp`, and both back in the web build. `RunFrames` registers with
   `requestAnimationFrame` and clamps a delta to 0.25 s, so the first frame back from a hidden tab does not jump. In
   headless Edge `main` returned first, then 120 frames ran from a handler owning the `Application` and its window. The
   window is a size from the desc for now, and `ProcessSystemEvents` has nothing to drain yet.
3. **Window on a canvas element. Done, 2026-11-02.** One window: a second `CreateGenericWindow` reports
   `FeatureNotSupported`, and a missing element `InvalidArgument`. The selector comes through
   `GenericWindowDesc::web_canvas_selector`, `#canvas` by default, and is what `GetNativeHandle` returns. `GetSize` is
   the element's CSS size times `devicePixelRatio`, and the drawing buffer follows it. `ProcessSystemEvents` measures
   the element every frame instead of listening for `resize`, since a page's layout can change it without an event. An
   element with no CSS size of its own takes its layout from the drawing buffer, which would grow it every frame, so
   `Initialize` tests for that by nudging the buffer, and then `width` and `height` from the desc set its CSS size.
   Without that guard a canvas reached 33554432 pixels wide in 20 frames. Move, minimize and opacity do nothing or
   report `FeatureNotSupported`, `SetTitle` sets the page's title, and fullscreen waits. The browser never sends
   `OnWindowClose`, since a tab just goes away.
4. **Input through `emscripten/html5.h`. Done, 2026-11-02.** DOM listeners queue into `WebApplication`, and
   `ProcessSystemEvents` delivers. `KeyboardEvent.code` gives the `InputPrimitive`, so keys are physical where the
   desktop's follow the layout, and `key` gives `OnCharacter`, which a shortcut does not type. Mouse positions and deltas
   are device pixels, and a wheel notch is 1, positive away from the user. Keys listen on the window, so they work
   without clicking the canvas, and mouse up does too, so a button let go outside it is seen. Losing the focus releases
   held keys, since their key up goes elsewhere. Game keys are `preventDefault`ed, while `Ctrl`, `Cmd`, the function
   keys and unknown keys stay the browser's, and the canvas blocks the right-click menu. A page with its own text fields
   would lose keys to this, which nothing needs yet. Checked with synthetic events, then by hand through the sample of
   step 6 on 2026-11-07. `EM_JS` gets a pointer as a BigInt on wasm64, so `UTF8ToString` needs a `Number` around it.
5. **The rest. Done, 2026-11-07.** `CursorPositionMode::ResetToCenter` is Pointer Lock. A page may lock the pointer
   only from a click or a key, so `ProcessSystemEvents` asks once through emscripten's deferred request, which the next
   click carries out. Escape lets go, and the click after locks again. A refusal, as Chrome gives for a second after
   Escape, is not retried every frame: the next click lets the page ask, and the one after locks. While locked the
   cursor reports the canvas's center, as the desktop warps it there, and deltas still come from `movementX` and
   `movementY`. `SetCursorPosition` does nothing. `ShowCursor` and `SetCursorShape` set the canvas's CSS `cursor`. One
   monitor, from `window.screen`, in device pixels like a window's size, the work area from `availWidth` and
   `availHeight`, and a refresh rate of 60, which a page cannot learn. `SetClipboardText` hands the text to
   `navigator.clipboard.writeText`, whose refusal arrives later and reaches only the console, and outside a secure
   context there is no clipboard, so it is `FeatureNotSupported`. Get stays `FeatureNotSupported`. Gamepads wait.
   Checked in headless Edge at 1x and 2x with 36 checks against the DOM, with `requestPointerLock`,
   `navigator.userActivation` and the clipboard stubbed in the page, since synthetic events carry no user activation;
   ten mutations of the backend each fail at least one. A real mouse locked the pointer through the sample of step 6.
6. **Page and sample. Done, 2026-11-07.** `web_window_sample`, from `samples/web-window`, builds for the web alone and
   `builder run web_window_sample --platform=web` serves it, on builder 0.6.1 with no change to builder. Its module turns
   the WebGPU port on with `--use-port=emdawnwebgpu` in its own compile and link flags, and `t.web.page` names its
   `index.html`, which lays the canvas out above a status line and the printed output. `-sENVIRONMENT=web` is not needed,
   since emscripten's default loader runs in a browser. The adapter and the device arrive in callbacks after `main` has
   returned, frames run meanwhile and draw nothing, and the surface is configured again on every `on_window_resize`.
   Each frame clears the canvas, to orange while the left button is down, and nothing presents it, since
   `wgpuSurfacePresent` aborts on the web and the browser shows the frame when it returns. Keys, text, mouse buttons,
   movement summed per frame and the wheel go through `InputSystem` actions to the page, and L toggles
   `ResetToCenter`. The `samples` option is now on by default for the web as well, since every other sample is gated on
   `canvas`, `forge` or `audio`. Checked in headless Edge at 1x and 2x with synthetic events and a 2D-canvas readback:
   the clear color reads 13,89,102 idle and 217,115,25 while pressed, and again after a layout change shrank the canvas,
   with every event printed. Read between frames rather than inside one, `drawImage` of the WebGPU canvas gives black,
   so a readback belongs inside `requestAnimationFrame`. Run by hand on 2026-11-07 in a visible window of the default
   browser on Windows, with a real keyboard and mouse, pointer lock and resizing included: all as described. Not
   tried: Firefox and Safari, and a software adapter.
7. **Test. Done, 2026-11-07.** `html5.h` does not run under Node, so the backend's test is a page of its own rather
   than a case in `rndr_test`: `web_platform_test`, from `test/web`, built for the web alone. The program registers a
   `SystemMessageHandler` that records every event it is given as a line the page reads, and exports what the page
   calls. `web-platform-test.html` drives it with synthetic DOM events and checks 61 things against the recorded
   events, the DOM and what the backend reports: the window and frame loop of steps 1 to 3, the keyboard and mouse of
   step 4, and the cursor, pointer lock, clipboard and monitor of step 5. Synthetic events carry no user activation,
   so the page stands in for `navigator.userActivation`, the pointer lock and the clipboard. `run-web-platform-test.py`
   serves the build's `bin`, opens the page with `?report` in headless Edge or Chrome, or `RNDR_TEST_BROWSER`, at
   device pixel ratios 1 and 2, each with a fresh profile, collects the lines the page sends to `/log` and exits 1
   on a failed check or a page that never finishes. `--headless=new` ticks `requestAnimationFrame` in real time, where
   the app's browser pane does not while hidden and `--virtual-time-budget` does not at all. All 61 pass at both
   ratios, and fourteen mutations of the backend each fail at least one. Opened through `builder run
   web_platform_test --platform=web` the page lists the checks itself. Not covered: WebGPU, which the sample of step 6
   shows by hand, the clamp on a frame's delta, an element with no CSS size of its own, and browsers other than
   Chromium. It is not part of `builder test`, which runs Node, and step 6 of the order is where the suite moves into
   a browser.

---

## Bake tool

First half of step 5 of the order, planned against `canvas-web` at `38adb81e` on 2026-11-08. Hard part 1 says what it
generates and why. This section says how it is built, in what order and how each step is checked. The renderers and the
`Brush` rework, the second half of step 5, come after it in [Web Canvas](#web-canvas).

**Done when** `builder build --platform=web` bakes the five built-in shaders into a header and a source each, with
every struct layout checked by `static_assert`. An edit to a `.slang` file, or to a file it imports, reruns only that
bake and what includes its header. A readback in a browser confirms on a real GPU that the generated layouts are the
ones WGSL uses.

What is there to build on:

- **builder already has what the step needs.** `m.Run(name, tool)` takes an executable target of the root package as
  its tool, builds it in the host configuration of a web build, and waits for its link. A `Header` output puts the
  step's directory on the module's include path, a `Source` output compiles with the module, `Depfile()` reads a
  Makefile depfile and `Restat()` keeps an unchanged output from rebuilding what reads it. builder needs no change.
- **`ShaderCompiler` loads a string, with no search paths,** so that `ShaderCacheKey` can hash exactly what Slang saw. A
  file that `import`s another does not compile through it today, and nothing reports which files a module read.
- **Reflection is flat.** `ShaderParameter` gives a name, a binding, an offset and a size, with no field types and no
  nested structs. A struct with a nested struct or an array of structs cannot be generated from it.
- **The shaders.** `bitmap-text-render.slang` and `canvas-pbr.slang` are files under `assets/shaders`. The grid, shape
  and cubemap renderers hold theirs inline. They declare bare `uniform` globals, which Slang gathers into an implicit
  buffer, and also a `cbuffer`, a `StructuredBuffer`, a `Sampler2D` and a `SamplerCube`. `canvas-pbr.slang` has
  `static const` flags that the CPU repeats by hand.
- **No case tests `ShaderCompiler` on its own.** The only check is the `[forge]` case comparing it with `slangc`.

Decided in this plan, open to change before step 2:

- **builder only.** CMake's desktop build keeps Canvas on OpenGL compiling at run time until step 7 of the order
  deletes it, so nothing there reads a baked shader. That settles the open question about CMake for the bake. The
  generator's cases run in `rndr_test` under CMake as well, since they need nothing from builder.
- **The tool compiles its own copy of `shader-compiler.cpp`, the generator and `log.cpp`** against Opal and Slang. It
  does not link `Rndr`. Otherwise the host configuration would build Canvas, OpenGL and audio only to run a code generator.
- **The slot types are core, not Canvas.** `BakedShader`, `UniformSlot<T>`, `StorageSlot<T>` and `TextureSlot` go in
  `include/rndr/core/baked-shader.hpp`, so a SPIR-V bake for Forge later uses the same ones. Each generated namespace
  is named in the rules, as `Rndr::Canvas::Baked::CanvasPbr` is for a built-in shader. An application names its own.
- **Bare globals become a struct named `Globals`.** Slang already treats them as one buffer, and the built-in shaders
  keep their `uniform` declarations unchanged.
- **The tool refuses what the CPU cannot mirror without guessing.**
  - A struct whose size or field offsets differ between a uniform and a storage buffer. The author splits it.
    Alignment alone does not count, since the struct that contains it gets explicit offsets and padding anyway.
  - `bool` in a buffer.
  - `float3x3` in a buffer, whose columns WGSL pads to 16 bytes. The author uses `float4x4`.
  - A uniform array whose stride is not the element's size. An example is `float[4]`, whose elements WGSL spaces 16
    bytes apart.

  Each refusal names the field and the `.slang` file and line, and the build stops.

Steps:

1. **Probe by hand.** Run Slang 2026.10.2 on its WGSL target, through a scratch program on the API rather than slangc, to
   settle what the later steps assume:
   - the type layouts reflection gives under WGSL rules, for a `cbuffer`, bare globals, a `StructuredBuffer` and a
     nested struct;
   - which `@group` and `@binding` each resource gets, both halves of a `Sampler2D` included;
   - whether `static const` values are reachable;
   - whether `getDependencyFileCount` on a module that `import`s another lists the imported file;
   - whether the five built-in shaders compile to WGSL with the row-major layout. Only two have been tried, and the PBR
     fragment shader only without it.

   The findings go into this section. Nothing from the probe is committed.

   **Done, 2026-11-08.** A scratch program on Slang 2026.10.2's API, with the WGSL target, a row-major default and the
   source's directory as the search path, ran a test shader and the five built-in shaders. Headless Edge then checked
   the WGSL on an NVIDIA GPU through `createShaderModule` and a pipeline with `layout: 'auto'`. Findings:
   - **Layouts are the target's.** Reflection gives each field's offset, size and alignment under WGSL rules, and
     Slang writes `@align` on every member, so the WGSL holds the offsets reflection reports. `InstanceData` reflects
     as 192 bytes with `material_flags` at 188, matching the struct written by hand in `pbr-renderer.hpp`. A `float3`
     followed by a `uint` packs at 12, and a `float` before a `float4` leaves 12 bytes of padding.
   - **A struct differs between the two buffer kinds.** The same `{float2 a; float b;}` aligns to 16 in a `cbuffer` and
     to 8 in a `StructuredBuffer`. Its size and field offsets are the same in both, so one C++ struct serves both, and
     the refusal is narrowed to size and offsets.
   - **`float[4]` in a `cbuffer`** has a stride of 16. Slang wraps it as an array of `vec4<f32>` and uses `.x`. The
     refusal stands, since the CPU side would need a padded element of its own.
   - **Bare globals** become one `uniform` buffer named `globalParams`, at `@group(0) @binding(0)`, and every other
     resource moves up a binding. Reflection lists each global on its own with the `Uniform` category. Its binding index
     is then its byte offset, not a binding, so the buffer's binding comes from `getGlobalParamsVarLayout`.
   - **A `Sampler2D` or `SamplerCube` is one parameter at binding n,** with one binding range. The WGSL has
     `<name>_texture` at n and `<name>_sampler` at n + 1. Everything lands in `@group(0)`, in declaration order.
   - **`static const` values are reachable** through `getModuleReflection`. They are the variables with the `Static`
     modifier, and they carry their value through `getDefaultValueInt` or `getDefaultValueFloat`. An integer that has a
     value reads through both, so the tool tries the integer first.
   - **Dependencies.** `getDependencyFileCount` lists the module's own file and every file it imports, as absolute paths.
     `loadModule` maps `_` in a name to `-` in a file name, so `import probe_shared` finds `probe-shared.slang`, and
     `canvas-pbr` loads by either spelling.
   - **One WGSL module per `.slang`.** Every entry point composed and linked together gives one module through
     `getTargetCode`, 18.8 KB for the PBR shader, and one `createShaderModule` takes it. The generated source holds one
     string per shader, not one per stage.
   - **Vertex inputs** take `@location`s in declaration order, and `SV_VulkanInstanceID` becomes
     `@builtin(instance_index)`.
   - **Four of five pass the browser.** `bitmap-text-render`, `cubemap`, `grid` and `shape` compile and build a render
     pipeline, and so does the test shader, with a `StructuredBuffer` read in its vertex stage and a compute entry point.
     The `canvas-pbr` fragment shader compiles to WGSL with the row-major layout but fails in the browser. WGSL requires
     `textureSample` in uniform control flow, and it samples six textures inside `if`s on the per-instance
     `material_flags`. GLSL had no such rule. The renderers' half of step 5 changes the shader: it samples
     unconditionally and selects, or uses `SampleLevel`. The bake does not have to wait for that, since Slang emits the
     WGSL either way.
2. **`ShaderCompiler` for the bake.**
   - `ShaderOutputFormat::Wgsl`.
   - `LoadModuleFromFile`, with the source's directory as a search path. It reports every file the module read, for the
     depfile. `LoadModule` from a string keeps its empty search path, for the cache.
   - A type layout on each top-level parameter: kind, scalar type, rows and columns, element count and stride, size,
     alignment, and fields with their offsets, nested.

   Checked by a new `[shader]` tag in `rndr_test`, natively. The cases cover:
   - a WGSL entry point that compiles;
   - the layouts of a struct with each kind of field, against offsets worked out by hand from the WGSL rules;
   - a dependency list that names an imported file;
   - a file that does not exist, and a source that does not compile.

   **Done, 2026-11-08.** The step grew by what step 1 found, so that the generator needs nothing from Slang itself:
   - **`CompileModule`** links every entry point into one piece of code, with the global parameters, the vertex inputs
     of the vertex entry point and the thread group size of the compute one. GLSL holds a single entry point, so it
     refuses GLSL.
   - **`DiscoverConstants`** returns the scalar `static const` values.
   - **`GetDependencies`** lists the files the module read.
   - **Types.** Layouts live in a flat `CompileResult::types` array of `ShaderTypeLayout`s that refer to each other by
     index. A parameter's `type_index` points into it: a uniform buffer's struct, a structured buffer's element, a bare
     global's own type. `Rndr::ShaderType` was already taken by an enum in `graphics-types.hpp`.
   - **The bare globals' buffer** has its binding and its struct in `global_uniform_binding_index` and
     `global_uniform_type_index`. Each global is still a parameter of its own, whose `binding_index` is its byte offset,
     as before. With one bare global at offset 0, as every built-in shader has, that is the same number. With two, the
     OpenGL `Brush` would make a second buffer at the second one's offset. That bug is out of this step.
   - **Resources** say their texture shape, whether they are a combined sampler, and whether a storage buffer is
     writable. Vertex inputs carry their location. `ScalarType` gained `UInt32` and `Bool`. A `uint` vertex input used to
     report `Unknown`, and the OpenGL vertex layout treats both alike.
   - **`MergeParameters`** clears `type_index`, since the two stages' indices point into different arrays.

   The tag is `[shader-compiler]`, since the Canvas shader cases already use `[shader]`. Its nine cases cover:
   - one WGSL module holding every entry point, and one entry point compiled alone;
   - the vertex inputs' locations and types, and the thread group size;
   - every binding, the texture shapes, the combined samplers and the writable buffer;
   - a uniform buffer and a storage buffer laid out by hand from the WGSL rules, as are the bare globals' struct and a
     module that has none;
   - an import from a file beside it, with both files in the dependencies;
   - a missing file, a source that does not compile and a missing import;
   - the static constants;
   - the merge;
   - each call `CompileModule` refuses.

   They write their files into `build/shader-compiler-test`, or under `RNDR_TEST_DATA_DIR`. Fourteen mutations of
   `shader-compiler.cpp` each fail a case. A fifteenth dropped the search path planned above and nothing failed: Slang
   looks for a file-loaded module's imports beside the file, so the session has no search path for either kind of load.
3. **The generator.** `src/core/shader-bake.cpp` turns the compiled entry points and their reflection into the text of
   a header and a source. It is a pure function, so `rndr_test` drives it without running the tool.
   - The header has a struct per buffer type, with gaps as explicit padding fields and a `static_assert` on the size and
     on every field's offset.
   - Its slots carry binding numbers, and a `TextureSlot` holds both halves of a `Sampler2D`.
   - It has a vertex layout from the vertex inputs, and the `static const` values if step 1 finds them.
   - The source holds the WGSL of each entry point and the binding table, as one `BakedShader`.

   Checked by `[shader]` cases on small shaders: padding before a `float4`, none between a `float3` and a `float`, a
   nested struct, an array of structs, each refusal above with its message, and a source that is the same on every run.

   **Done, 2026-11-08.** `GenerateBakedShader` in `include/rndr/core/shader-bake.hpp` takes a module from
   `CompileModule`, its entry points and its constants, and a namespace, the header's include name and the `.slang`
   path. It returns the two files' text.
   - **The header.**
     - It has a struct per buffer type. A struct comes after the structs it contains, once per name, with every gap a
       `u8 padding_N[]` and a `static_assert` on its size and on each field's offset. The bare globals' struct is
       `Globals`, and a `cbuffer`'s is the cbuffer's name.
     - Fields are `Rndr::f32`, `i32` and `u32`, `Vector2f` to `Vector4f`, `Opal::Vector` of `i32` or `u32`, and
       `Matrix4x4f`. Everything is qualified, so an application's namespace outside `Rndr` works too.
     - Each binding gets a slot named `k_` and its name in snake case. `UniformSlot`, `StorageSlot`, `TextureSlot` and
       `SamplerSlot` are in `include/rndr/core/baked-shader.hpp`. A texture declared alone has `k_baked_no_binding` for
       its sampler.
     - The `static const`s keep their names, and the vertex inputs become `k_vertex_inputs`.
   - **The source** holds `k_shader`, a `BakedShader`. The WGSL is an array of character literals, because MSVC caps a
     string literal at 16 KB before concatenation. The entry points are listed, and the binding table is sorted by group
     and binding. Each binding has its kind, view dimension and smallest buffer size, and both halves of a `Sampler2D`
     are listed.
   - **Refusals.** All of them are logged, not only the first, and the bake returns `ShaderCompilationError`. On top of
     the four above, it refuses:
     - a matrix other than `float4x4`;
     - an unsized array;
     - a storage buffer element whose size is not a multiple of its alignment, such as `float3`;
     - a storage buffer with no element type, such as a `ByteAddressBuffer` or a storage texture;
     - a struct with no name.

     A field's refusal names its file and line. `ShaderField` gained `source_path` and `source_line`, which
     `CompileModule` fills in from Slang's declarations of every loaded module, so an imported struct's field names its
     own file. A refusal of a whole parameter names the `.slang` file alone, since reflection gives parameters no
     line.

   The tag is `[shader-bake]`. Its cases cover:
   - the padding and nesting laid out by hand;
   - one shader with every kind of binding, constant, vertex input and stage, checked line by line against the slots
     and the table;
   - the code read back from its characters, and two bakes compared byte for byte;
   - one shader holding every refusal, checked by message and line;
   - two modules built by hand, for what no shader gives: a struct laid out two ways with the same size, bindings out
     of order, and every character that needs escaping;
   - options that would break the text.

   The two generated pairs compiled by hand with MSVC at `/W4 /WX` and every `static_assert` held. Step 4 makes that a
   build step.

   Not covered yet:
   - a texture array or a multisampled texture, which reflection reports as its base shape;
   - resources inside a `ParameterBlock`.
4. **Tool and step.** `tools/bake/main.cpp` becomes `rndr_bake`, a host executable target that runs where the shader
   compiler does. `BakeShader(m, source, ns)` in `rndr.rules.cpp` declares the step with `Depfile()` and `Restat()`. A
   `BakeTest` module in `rndr_test` bakes `test/shaders/bake-test.slang`, which holds every supported case, and its cases
   use the generated structs and slots. Their `static_assert`s run in every compile.

   Checked on the native build and on `--platform=web`, where the tool comes from `windows-debug-host`:
   - Editing `bake-test.slang` reruns the bake. Editing a file it imports does too, and both prove the depfile.
   - An unchanged rebake recompiles nothing, which proves restat.
   - Renaming a field in Slang breaks the compile where C++ uses the old name.
   - A refused field stops the build with its message.

   **Done, 2026-11-09.**
   - **The tool.** `rndr_bake <source> --namespace <ns> --output-dir <dir> --name <stem> --depfile <path>` writes
     `<stem>.baked.hpp` and `<stem>.baked.cpp`. It leaves a file alone when its text would not change, and its depfile
     names the header and lists every file the module read.
   - **New modules.** builder lets one file belong to one module only, so the shared sources moved out of `Rndr`:
     `log.cpp` into `RndrLog`, and the shader compiler and the generator into `RndrShaderCompiler`. `Rndr` depends on
     both publicly. `rndr_bake` links them without `Rndr`, so the host configuration of a web build compiles no
     Canvas. `Rndr` keeps Slang as a private dependency, for the shader cache's build tag.
   - **The step.** `BakeShader(m, source, namespace)` names the step `bake-<stem>`. The test shader imports
     `bake-test-shared.slang`, which exercises the depfile. `BakeTest` is a second root of `rndr_test` wherever a shader
     compiler runs. Its three `[shader-bake]` cases fill the generated structs and check the slots against the binding
     table, the constants, the entry points and the vertex inputs.
   - **On the web,** `web_bake_test` compiles the same generated code. For now it prints what the shader holds, and it
     runs under Node, giving 4481 bytes of WGSL and a 192-byte `FrameConstants`, as natively. Step 6 gives it a page
     and a GPU.
   - **Checked by editing the shaders and rebuilding,** natively and with `--platform=web`:
     - A comment in either file reruns the bake and nothing else.
     - A new field recompiles what includes the header.
     - A renamed field in either file fails the native compile where `bake-test.cpp` uses the old name. On the web,
       `web_bake_test` uses no field.
     - A `bool` stops both builds with `bake-test.slang:26: FrameConstants.flag: a bool has no layout in a WGSL
       buffer; use uint`.

     Two mutations of `rndr_bake` each fail a check. Writing every file, changed or not, makes a comment edit
     recompile. A depfile without the imports leaves an edit to `bake-test-shared.slang` unbaked.
   - **Found in builder.** Under em++, a change to a generated header reaches what includes it one build late. The
     header is an order-only input of each compile, so ninja learns of it only from the compiler's depfile. MSVC's
     `/showIncludes` paths come back relative and name the step's output. em++'s `-MD` depfile gives the absolute
     path, which ninja treats as a different file, unchanged when it plans. The web build then recompiled
     `web-bake-test.cpp` only on the build after the header changed. Any toolchain that writes Makefile depfiles is
     affected, not only the bake. Fixed in builder 0.6.2, which keeps the paths of such a configuration absolute;
     with it the change to the header recompiles `web-bake-test.cpp` in the same build.
5. **Built-in shaders.**
   - The grid, shape and cubemap shaders move out of their `.cpp` files into `assets/shaders`, and the OpenGL renderers
     read them with `FromSource`, as the PBR renderer does. The desktop is unchanged otherwise.
   - The Rndr module bakes all five in the web build, under `Rndr::Canvas::Baked`.
   - Nothing reads the result yet. The web Canvas does, in the second half of step 5.
   - Checked by a web build that compiles all five generated headers, and by `[canvas]` on the desktop with the moved
     shaders.

   **Done, 2026-11-09.**
   - **The moved shaders.** `canvas-grid.slang`, `canvas-shape.slang` and `canvas-cubemap.slang` hold the text that was
     inline, unchanged apart from a comment line at the top.
   - **The bakes.** `Rndr` bakes the five shaders on the web into `Rndr::Canvas::Baked::BitmapTextRender`,
     `CanvasPbr`, `CanvasGrid`, `CanvasShape` and `CanvasCubemap`. The bake refused nothing, so none of them changed.
     The PBR shader's `InstanceData` comes out at 192 bytes with `material_flags` at 188, matching the struct
     `pbr-renderer.hpp` declares by hand.
   - **The web build** runs the five steps and compiles every generated source, and with it its header and
     `static_assert`s.
   - **A new test.** No case created the grid, shape or cube map renderer before, only the samples did. A new
     `[canvas]` case creates those three and the PBR renderer, and fails if any of their shader files is missing. Each
     of the four was taken away in turn to prove it.
   - **Suites.** The full suites pass under builder and CMake.
6. **Layouts on a GPU.**
   - A `web_bake_test` page fills `bake-test.slang`'s uniform and storage buffers from the generated structs, and
     fills its texture slot with a 1x1 texture of a known color.
   - A compute entry point copies every field, and the sampled color, into a storage buffer of `u32`.
   - The page maps that buffer and compares it with the values the CPU wrote.

   The device setup follows `web_window_sample`, and `run-web-platform-test.py` learns to run a page other than the
   platform test. It is the first check that a struct the generator laid out reads back the same on a real GPU. A
   mutation that drops one padding field must fail it.

   **Done, 2026-11-09.** `web_bake_test` passes in headless Edge on an NVIDIA GPU, with all 71 values read back as
   written.
   - **What the compute entry point copies,** as bits and in a fixed order:
     - `Globals`, its matrix element by element as `view_projection[r][c]`;
     - every field of `FrameConstants`, the imported `Light` and the array of two included;
     - both elements of the `StructuredBuffer<Light>`;
     - one `SampleLevel` of each texture: a `Sampler2D`, a `SamplerCube` and a `Texture2D` with its own sampler;
     - last, how many values it wrote.

     Every value written is distinct and nonzero, so a field read from the wrong offset cannot pass by chance. Texels
     are 0 or 255 per channel, so they sample back as exactly 0 or 1.
   - **Matrix order holds.** The CPU fills `Matrix4x4f` through `operator()(row, column)`, and the shader reads the
     same element at `[row][column]`. Row-major in Opal and row-major in Slang's layout agree through WGSL.
   - **The program uses the bake as the web Canvas will.** It builds the bind group layout entry by entry from
     `k_shader.bindings`, which covers each kind, the cube view dimension and the minimum binding sizes. It binds
     through the slots, and takes the entry point from `FindBakedEntryPoint`. The device setup is
     `web_window_sample`'s, without a surface.
   - **The runner** takes `--page`. Run the test with
     `run-web-platform-test.py <bin> --page web_bake_test.html --scales 1`. `web_platform_test` still passes through
     it, 61 checks.
   - **Three mutations of the generator,** each also turning off its `static_assert`s, fail the page:
     - **Dropping the gaps' padding fields.** `FrameConstants` loses its 12- and 8-byte gaps and comes out 20 bytes
       short, below the binding's minimum size, and WebGPU refuses the bind group.
     - **Dropping the trailing padding.** The same, for `Globals`.
     - **Moving the first padding field to the end of the struct.** The size is right, so WebGPU accepts the buffer.
       Exactly the 30 `FrameConstants` values after the gap read back wrong, and every other buffer passes. This one
       shows that the readback itself, not only WebGPU's size check, catches a misplaced field.

     The mutation runs built twice. builder's em++ header bug, found in step 4, would otherwise have compiled the page
     against the old header.

Not covered: a macOS host, since `builder.json` pins no Slang archive for it, and SPIR-V for Forge, which the format
enum leaves room for.

---

## Web Canvas

Second half of step 5 of the order, planned against `canvas-web` at `08b728e4` on 2026-11-09. The bake tool above
gives every built-in shader a `BakedShader` and typed slots. This section puts Canvas on WebGPU on top of them: the
resource classes, `Brush`, `DrawList` and the five renderers.

**Done when** the web build of `Rndr` includes Canvas, and the shape, grid, bitmap text, cube map and PBR renderers each
draw in a browser on a real GPU. A readback compared with values worked out on the CPU checks each one. The Canvas
API differs from the desktop's only where this section lists it. The desktop is unchanged, and `[canvas]` still passes
there.

What is there to build on:

- **`web_bake_test` already does the hard part once, by hand.** It builds a bind group layout entry by entry from
  `k_shader.bindings`, binds through the slots, takes entry points from `FindBakedEntryPoint` and reads a storage buffer
  back. Its device setup is `web_window_sample`'s: adapter and device in callbacks after `main` returned, with
  `AllowSpontaneous`.
- **The web build bakes the five shaders and reads none of them.** The rules refuse `canvas` off Windows, so no Canvas
  source compiles for the web, and only the sample and the test pages turn on `--use-port=emdawnwebgpu`.
- **Canvas is about 9.2k lines over OpenGL.**
  - **No resource takes a device.** `Buffer::Create`, `Texture::Create` and the rest reach whichever GL context is
    current, and `Context` allows one at a time through `g_context_exists`.
  - **`Brush` binds by name.** `SetUniform("mvp", value)` writes one field, packed into uniform buffers by the
    reflection `Shader` keeps. `SetTexture` and `SetBuffer` also take names.
  - **`DrawList` records and replays.** It holds commands that refer to meshes and brushes, and `Execute` replays
    them. A brush's values are therefore read at `Execute`, not when the draw is recorded.
- **The renderers.**
  - Shape, grid and cube map are small. Each has one brush and sets one or two uniforms.
  - Bitmap text reads a font file and keeps a glyph atlas texture.
  - PBR batches instances into a storage buffer per material, binds six textures with a dummy for each one missing,
    and loads models through assimp, which the web build leaves out.
- **`[canvas]` has 27 cases on the desktop.** They are a ready source of expected values, since they already work out
  on the CPU what a draw should produce.

Decided in this plan, open to change before step 2:

- **Same headers, a second implementation.**
  - WebGPU versions of the resource classes, `Brush` and `DrawList` live in `src/canvas/web/`, and the rules pick them
    on the web where they pick the OpenGL files on Windows.
  - Private members branch on `RNDR_WEB`. So do the few public differences listed below, which nothing on the desktop
    gains.
  - The renderers keep one source each, branching only where the shader is created, uniforms are set and the
    projection is built. Their geometry and batching are shared.
  - Step 7 of the order deletes the OpenGL side and the branches with it.
- **The page hands over the device, so `Context::CreateContext` stays synchronous.** A `--pre-js` that `Rndr` links on
  the web works as follows:
  - it takes a run dependency in `preRun`;
  - it requests the adapter and the device;
  - it releases the dependency;
  - so `main` starts with the device ready, on any page, builder's default included.

  The script leaves the device in `Module.preinitializedWebGPUDevice`. An `EM_JS` hands it to C++ through
  emdawnwebgpu's `WebGPU.importJsDevice(device, 0n)`, since `emscripten_webgpu_get_device` fails on wasm64. The script
  also listens for the device's uncaptured errors and its loss and sends them to the log, since a device imported this
  way has no error callback on the C side. Without WebGPU, `CreateContext` reports `FeatureNotSupported`. Step 1
  confirmed all of this.
- **One context, as on the desktop.** It owns the device, the queue and the surface on the window's canvas. Resources
  reach the device through it the way they reach the current GL context today, so no `Create` gains a parameter.
- **The canvas is configured as `rgba8unorm`**, which every browser accepts as a canvas format, rather than the
  preferred format, which is often `bgra8unorm` and has no `Format`. `SRGBA8` configures the same with an sRGB view
  format. The canvas has no depth, so the context keeps a depth texture of its own, sized with it.
- **`Shader::FromBaked(const BakedShader&, debug_name)`.** It builds the shader module, an explicit bind group layout
  per group and a pipeline layout, so bind groups exist before any pipeline does. The vertex layout comes from
  `vertex_inputs`. On the web it is the only way to create a shader: `FromSource` and the reflection by name do not
  exist there.
- **`Brush` sets through slots.**
  - `Set(UniformSlot<T>, const T&)` writes a whole struct, `Set(StorageSlot<T>, const Buffer&)` binds a buffer, and
    `Set(TextureSlot, const Texture&)` binds the view, with a sampler made from the texture's desc for the second half.
  - The brush owns one uniform buffer per uniform slot, written with `wgpuQueueWriteBuffer` at `Execute` when it
    changed, and one bind group per group, rebuilt when something bound in it changed.
  - Values are still read at `Execute`, as on the desktop.
  - A draw with a binding never set is skipped and logged, since WebGPU would refuse the whole pass.
  - The string setters do not exist on the web.
- **Pipelines are cached in the context.** The key is the shader, the fields of `BrushDesc` a pipeline holds, the
  mesh's vertex layout, and the target's formats and sample count. Viewport and scissor stay dynamic.
- **`DrawList::Execute` records one command encoder and submits it once.**
  - `SetRenderTarget` ends any open pass. The next draw or clear opens one, and a `Clear` before the first draw
    becomes its load operation.
  - A `Clear` after a draw ends the pass and starts a new one with that clear.
  - `Dispatch` runs in a compute pass between render passes. `BeginEvent` and `EndEvent` become debug groups.
- **Blits are render passes.** A baked fullscreen-triangle shader samples the source with the requested filter. A blit
  between same-sized textures of one format is `copyTextureToTexture`. Mip generation for `use_mips` uses the same
  shader, a level at a time, since WebGPU has no `generateMipmap`.
- **Readback is asynchronous.** `Texture::ReadAsync(mip_level, callback)` copies into a buffer, padding each row to
  256 bytes, maps it and strips the padding. `Read` reports `FeatureNotSupported` on the web.
- **The renderers project with y up and depth 0 to 1,** which is WebGPU's clip space. The OpenGL pair maps depth to
  -1 to 1, and the Vulkan pair turns the view upside down, so neither fits. Step 1 confirmed it, and
  `projections.hpp` gains a WebGPU pair.
- **The PBR shader samples every texture unconditionally and selects by flag.** This is the WGSL uniformity fix from
  probe step 1 of the bake. The shader file is shared, so the desktop gets the change too, and `[canvas]` covers it.
  Missing textures are bound to the dummy already, so the extra samples cost nothing new.
- **Refused on the web with `FeatureNotSupported`**, each logged with what to use instead:
  - `FillMode::Wireframe`, since WebGPU has no polygon mode;
  - `TextureWrap::Border` and `MirrorOnce`, which have no address mode;
  - `RGB8` and `SRGB8`, which have no format;
  - a sample count other than 1 or 4;
  - `TimestampQuery`;
  - a second context.
- **One test page, grown step by step.** `web_canvas_test`, from `test/web`, is run by `run-web-platform-test.py` with
  `--page` as `web_bake_test` is. It holds one case per behaviour: draw into a `RenderTarget`, read it back, compare
  with the CPU. It also exits 1 when the page found no WebGPU adapter, so a run without a GPU never passes.
  `[canvas]` itself moves into a browser in step 6 of the order, not here.

Steps:

1. **Probe by hand.** In a scratch page and program, settle what the later steps assume:
   - whether a `preRun` run dependency holds `main` back until the device arrives, and which of
     `emscripten_webgpu_get_device` and `WebGPU.importJsDevice` hands it over under wasm64;
   - whether the canvas takes `rgba8unorm` in Chromium on this machine, with an `rgba8unorm-srgb` view;
   - where a point drawn at NDC y = 1 lands in a texture read back, and whether `PerspectiveVulkan` renders the right
     way up;
   - whether the PBR fragment shader, sampled unconditionally, passes the browser's uniformity check and builds its
     pipeline;
   - which bindings need per-stage visibility. A writable storage buffer may not be visible to the vertex stage, so a
     table that marks everything visible everywhere breaks any shader that writes one.

   The findings go into this section, and nothing from the probe is committed.

   **Done, 2026-11-09.** A scratch program and page, built by hand with em++ as wasm64 in Debug and at `-O2`, ran in
   headless Edge on an NVIDIA GPU. All 16 checks passed in both builds. Findings:
   - **The device arrives before `main`.**
     - A `--pre-js` pushes a `preRun` function that calls `addRunDependency`, requests the adapter and the device,
       stores the device in `Module.preinitializedWebGPUDevice`, and calls `removeRunDependency`.
     - `main` starts about 0.2 ms after the device arrives, with the device already there.
     - Both functions are library symbols, so the link needs
       `-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$addRunDependency,$removeRunDependency`.
   - **`emscripten_webgpu_get_device` does not work on wasm64.** It passes its parent pointer as the Number `0` to
     `WebGPU.importJsDevice`, which wasm64 refuses with "Cannot convert 0 to a BigInt". The fix is an `EM_JS` returning
     `WebGPU.importJsDevice(device, 0n)`. It works in both builds, and the import gives a working device and queue.
   - **Errors need the script.** Only `wgpuAdapterRequestDevice` installs emdawnwebgpu's uncaptured error handler, so
     an imported device has none on the C side. A listener the script adds for `uncapturederror` received a deliberate
     error.
   - **The canvas takes `rgba8unorm`.** The probe created the surface from an instance of its own, not the one the
     device came from. It configured `rgba8unorm` with an `rgba8unorm-srgb` view format, got a current texture of that format,
     and cleared it through the sRGB view without a validation error. The context needs no adapter, so it never needs
     the surface capabilities.
   - **Clip space is y up with depth 0 to 1.**
     - A triangle covering NDC y from 0 to 1 filled texture rows 0 and 1 of 4.
     - One at depth -0.5 was clipped.
     - `PerspectiveVulkan` and `OrthographicVulkan` negate `elements[1][1]`, so on WebGPU they render upside down.
       `projections.hpp` gains a WebGPU pair.
   - **The uniformity fix works.**
     - The original PBR shader fails in the browser with "'textureSample' must only be called from uniform control
       flow".
     - A copy fixed as planned bakes, compiles and builds a render pipeline. It samples all six textures and computes
       the perturbed normal at the top of the fragment shader, then selects by flag. `PerturbNormal` also has to move
       up, since it calls `ddx` and `ddy`, which WGSL holds to the same rule.
   - **Visibility matters.** A bind group layout is refused when a read-write storage buffer, or a write-only storage
     texture, is visible to the vertex stage. A read-only storage buffer may be visible everywhere, and a read-write one
     to fragment and compute. Step 2 is needed.

   Not tried: a page without WebGPU, builder's default page, and Firefox. The `preRun` does not depend on the page,
   and the failure path is a null check.
2. **Stages in the binding table.** `BakedBinding` gains the stages that use it, from Slang's per-entry-point
   parameter usage, which closes the item the bake left open. Checked by `[shader-bake]` cases with a binding used by
   one stage, by two and by none. `web_bake_test` builds its layout from the new field, with a writable storage buffer
   seen only by the compute stage.

   **Done, 2026-11-09.**
   - **Where it comes from.** `CompileModule` asks the linked program for each entry point's metadata and calls
     `isParameterLocationUsed` at each binding's space and index. A WGSL binding is a descriptor table slot there.
     - `ShaderParameter::stages` holds a `ShaderStageBit` per stage, and `CompileResult::global_uniform_stages` holds
       the same for the bare globals' buffer.
     - A field of a uniform buffer has no binding of its own, so it keeps 0.
     - A `Sampler2D`'s sampler half has no location of its own and takes its texture's stages.
   - **In the table.** `BakedBinding::stages` comes last, written as `k_baked_stage_vertex`, `_fragment` and `_compute`
     ORed together, or `0`. A binding no stage uses keeps its entry, since Slang still gives it its place.
   - **Checked by a new `[shader-bake]` case.** Its table has:
     - a cbuffer read by vertex and fragment;
     - one read by nothing, with `0`;
     - a read-only storage buffer read by vertex and compute;
     - a writable one by compute alone;
     - a `Sampler2D` and the bare globals, read by fragment.

     The existing table expectations gained their stages.
   - **`web_bake_test`** sets each layout entry's visibility from the table, and still passes all 71 values.
     `out_values` comes out compute only.
   - **Three mutations fail.**
     - The compiler querying the wrong binding fails two `[shader-bake]` checks, and in the page WebGPU says the compute
       entry point is not in the bindings' visibility.
     - The generator writing every stage for every binding fails three checks, and WebGPU refuses the layout for a
       read-write storage buffer visible to the vertex stage.
     - The page using every stage instead of the table fails with the same refusal.
3. **Context and resources.**
   - `canvas` is allowed on the web, and `Rndr` takes the WebGPU port's flags and the `--pre-js` publicly.
   - On WebGPU: `Context`, `Buffer`, `Texture` with `ReadAsync`, `RenderTarget`, and `Mesh` without its VAO.

   Checked by the first cases of `web_canvas_test`:
   - a buffer round trip through a copy;
   - a texture upload read back, for each pixel format the web keeps, mip levels and layers included;
   - a render target cleared and read back.

   **Done, 2026-11-09.**
   - **Where the code went.**
     - `src/canvas/web/` has `context.cpp`, `buffer.cpp` and `texture.cpp`.
     - Its `device.cpp` holds the device the context imported, which resources reach through `Web::GetDevice`. It
       also holds the readback that both `ReadAsync`s use.
     - `pre.js` is the `--pre-js`.
     - `render-target.cpp` and `mesh.cpp` stay one file each and branch on `RNDR_WEB`, against this section's plan.
       Their GL is a few calls, and the rest, validation included, would otherwise be copied.
     - `Texture::FromFile` and `FromEquirectangular` moved to `texture-file.cpp`, which both builds compile. The
       `RNDR_CANVAS_CHECK` macros moved from `gl-result.hpp` to `check.hpp`, which includes no GL.
   - **The build.**
     - `canvas` defaults on for the web.
     - `Rndr` passes `--use-port=emdawnwebgpu` on as a public compile flag, and links it, `pre.js` and the run
       dependency functions.
     - `window_sample` and `text_rendering_sample` stay off on the web.
     - `trace.cpp`'s GPU events do nothing there yet.
     - emsdk's clang 24 calls the `__COUNTER__` in the trace macros an extension under `-Wpedantic`, so `trace.hpp`
       silences that warning where the compiler has it.
     - **builder does not relink when `pre.js` changes,** since a file named in `link_flags` is no input of the link.
       After editing it, touch a source of the program.
   - **What the headers gained on the web.**
     - `GetNativeHandle` returns `WGPUBuffer` and `WGPUTexture`.
     - `Texture::GetNativeView` is the sampled view, from `base_mip_level` to `max_mip_level`, and
       `GetNativeSampler` is the sampler made from the desc. So the texture, not the brush, owns its sampler.
     - `RenderTarget` has a view per attachment, one mip level of one layer, instead of a framebuffer handle.
     - `Mesh` gives its two buffers instead of a vertex array.
     - `Context` gives its device, its surface and its depth texture.
     - `Buffer::ReadAsync`, `Texture::ReadAsync` and `ReadLayerAsync` take an `Opal::Function` that is called once
       with the bytes or an error. A read refused when asked returns the error and never calls it.
   - **Refused beyond the list above.**
     - A buffer offset or update that is not a multiple of 4 bytes reports `InvalidArgument`.
     - `FeatureNotSupported` for:
       - pixel data copied into a depth texture;
       - a D24S8 texture read back;
       - a multi-sample array or cube map;
       - a multi-sample texture cloned;
       - an array or cube map attached as a whole.
     - A cube map with faces that are not square reports `InvalidArgument`.
     - A non-zero `lod_bias` is logged and ignored, since a WebGPU sampler has none.
   - **Not there yet.**
     - Levels above 0 of a texture with `use_mips` stay unwritten until step 5.
     - Canvas reports no WebGPU validation error itself, since WebGPU sends them later. `pre.js` sends each one to
       the console with an `rndr:` prefix, and the test page fails on such lines.
   - **`web_canvas_test`, 129 checks, passes in Debug and Release.** Each case runs under an error scope.
     - The context: refusals, the device imported a second time after the first context is destroyed, and `Resize`
       configuring the canvas and the depth texture. The canvas is `rgba8unorm` and clears through an sRGB view.
     - Buffers: an update after a clone, a 6-byte buffer, an update at an offset, and the refusals.
     - Textures: every pixel format the web keeps at 5x3, so that no row fills the 256 bytes a copy pads it to.
       Then four mip levels, with a region written over one, then array layers, then a cube map of RGBA16F, then a
       clone, and the refusals.
     - Render targets: two color formats and D32F cleared by a render pass the page records on the views, then read
       back. Also one mip level of one array layer and one cube face, with what is around them checked untouched.
     - Meshes: both buffers, a clone, and `Append` with `Upload`.
   - **Five mutations each fail it:**
     - the readback keeping the row padding;
     - an attachment view ignoring its layer;
     - `Update` ignoring the buffer's offset;
     - the canvas configured without the sRGB view format;
     - a texture write ignoring its layer.
   - `web_platform_test` and `web_bake_test` still pass with Canvas and `pre.js` in `Rndr`. The desktop suites pass
     in builder and CMake.
4. **Shader, Brush and DrawList.** `Shader::FromBaked`, the slot setters, the pipeline cache and `Execute` with
   viewports, scissors, clears and draws, indexed and instanced. A test shader in `test/shaders`, baked by the test
   page's module, draws into a render target. Cases:
   - a triangle's coverage;
   - a uniform color, a storage buffer read per instance and a sampled texture, each at known pixels;
   - each blend mode, depth test and write, and cull mode against a CPU result;
   - a draw with a missing binding, which is skipped and logged.

   A mutation that leaves the uniform buffer unwritten, and one that leaves the bind group stale after a texture
   changes, must each fail a case.

   **Done, 2026-11-09.**
   - **Shader.** `src/canvas/web/shader.cpp`. `FromBaked` makes:
     - the WGSL module;
     - a bind group layout per group, entry for entry from the binding table, with the stages of step 2 as
       visibility;
     - the pipeline layout over them.

     The vertex layout comes from `vertex_inputs`, mapped by name to an `Attrib` as the desktop maps reflection. The
     baked shader is referenced and must outlive the shader, which the generated constants do. `FromSource`,
     `GetParameters` and `FindParameter` do not exist on the web. A shader that is destroyed drops its pipelines from
     the cache, so that a later module at the same address cannot find them.
   - **Brush.** `src/canvas/web/brush.cpp`. `Set` takes a uniform, storage, texture or sampler slot, and checks that
     the slot's binding has that kind in the shader:
     - a uniform must be the size of the binding's struct;
     - a storage buffer must have `BufferUsage::Storage` and hold at least one element;
     - a texture must fit the binding's shape.

     A sampler is the texture's own, made from its desc in step 3, so the brush makes none.
     - Uniform buffers start zeroed, as unset uniforms read on the desktop. They are written at `Execute` when they
       changed.
     - A bind group is made again when any buffer, view or sampler it was made from is another one. Comparing
       handles also catches a texture that was replaced without a new `Set`.
     - The string setters, `Apply`, `UploadUniforms` and the uniform slot structs are desktop only.
     - `PrepareBindGroups` and `GetNativeBindGroup` are public on the web, for the draw list.
   - **The pipeline cache** lives with the device in `device.cpp` rather than as a `Context` member. Its key is
     compared byte for byte.
   - **`draw-list.cpp`** is shared for recording. `Execute`, `Blit` and `WriteTimestamp` are in
     `src/canvas/web/draw-list.cpp` on the web. There, until step 5, `Blit` and `Dispatch` log that they do not exist
     yet, and `WriteTimestamp` is refused.
   - **`Execute`** records one encoder and submits it once.
     - `SetRenderTarget` ends the pass and resets the viewport to the whole target. The desktop keeps the last
       viewport for a render target.
     - A clear ends any open pass and becomes the next pass's load operation. A clear with no draw after it gets a
       pass of its own.
     - `BeginEvent` and `EndEvent` end the pass and push and pop a debug group on the encoder.
     - The viewport and the brush's scissor are taken from the lower-left corner, as on the desktop, and turned
       into WebGPU's top-left ones.
     - A viewport outside the target is logged, and draws are skipped until the next one, since WebGPU refuses it.
       The scissor is cut to the target.
     - Depth with the test off neither tests nor writes, as in OpenGL.
     - The canvas is drawn through an sRGB view for `SRGBA8`, with the context's depth texture. The canvas is now
       also configured with `CopySrc`, so that a page can read it back.
   - **Skipped and logged:**
     - a draw with an unset storage, texture or sampler binding;
     - a draw in `FillMode::Wireframe`, which `SetFillMode` already logs.
   - **`web_canvas_test` grew to 157 checks** and passes in Debug at 1x and 2x and in Release. The cases draw with
     `test/shaders/web-canvas-test.slang`, which `WebCanvasTest` bakes. Each expected image is worked out from where
     pixel centers fall, and no edge passes through a center. The cases:
     - an indexed triangle in a uniform color;
     - three instances, each colored from a storage buffer;
     - a 2x2 texture sampled over the target, then another texture set on the same brush;
     - the four blend modes, a column each under a scissor, within 1;
     - depth that passes on one half and fails on the other, and a draw that tests without writing, with the depth
       read back;
     - the four cull and winding combinations;
     - a viewport and a scissor from the lower left;
     - a clear after a draw;
     - an unset binding and a wireframe brush, both skipped;
     - the `SRGBA8` canvas read back, within 1 of the sRGB encoding;
     - the slot refusals.

     WebGPU's front face agrees with OpenGL's, counter-clockwise in NDC with y up.
   - **Six mutations fail it:**
     - the uniform buffer never written;
     - the bind group kept after the texture changes;
     - the viewport taken from the top;
     - a clear joining the open pass;
     - depth written by a test-only brush;
     - the winding turned round.

     The first two are the two this step asked for.
   - `web_platform_test` and `web_bake_test` still pass, and so do the desktop suites in builder and CMake.
5. **Blits, mips and compute.**
   - `Blit` in all its overloads, with both filters, the canvas as destination included;
   - mip generation, compared level by level with a box filter on the CPU;
   - `Dispatch` and `ComputeList`, read back from a storage buffer.

   **Done, 2026-11-09.**
   - **The blitter.** `assets/shaders/canvas-blit.slang` is baked into `Rndr` on the web. One triangle covers the
     viewport, which is the destination region, and samples the source region at level 0.
     - `device.cpp` keeps its shader, a pipeline per destination format and a nearest and a linear sampler. All of
       them are released with the device.
     - `RecordBlit` records the pass, with a small uniform buffer and a bind group made for each blit.
   - **`Blit`.**
     - On the web, `Impl::BlitCommand` holds what each overload was given instead of a framebuffer handle:
       - a texture or a render target as the source;
       - a render target or the context as the destination.
     - Regions are from the lower-left corner, as on the desktop, and become rows from the top.
     - Regions of one size, with the source's format equal to the format of the destination's view, are a
       `copyTextureToTexture`. Anything else draws.
     - For an `SRGBA8` context the canvas is drawn through its sRGB view, as a draw is, and copied into raw.
     - `RenderTarget` gained `GetColorAttachmentMipLevel` and `GetColorAttachmentLayer` on the web, for the copy.
     - **Refused and logged:**
       - a region with no size, or outside its texture, which `glBlitFramebuffer` would clip;
       - a blit within one level of one layer;
       - a drawn blit from a 32-bit float source, which WebGPU filters only with an optional feature.
   - **Mip levels.** `Texture::Create` with `use_mips` and initial data makes every level of every layer from the one
     above, through the blitter with Linear. That is the average of four, as `glGenerateMipmap` gives.
     - 32-bit float formats are warned about and keep their levels unwritten.
     - Levels are made only from initial data, as on the desktop, where the upload is what is filtered.
   - **`Dispatch`** is a compute pass of its own.
     - It ends any open render pass and needs no barrier.
     - It takes its pipeline from a compute cache beside the render one, keyed by module.
     - A dispatch with a graphics brush, and a draw with a compute brush, are skipped and logged.
   - **`ComputeList` is left out:** it is declared and implemented on neither backend, and dispatches a shader with no
     way to bind anything. Compute goes through `DrawList::Dispatch` on both.
   - **`web_canvas_test` grew to 180 checks** and passes in Debug at 1x and 2x and in Release.
     - **Blits:**
       - a copy;
       - 4x4 to 8x8 with Nearest;
       - 8x8 to 4x4 with Linear against the average;
       - a region copied from the lower left to the upper right, and one stretched along the bottom, after a clear
         in the same list;
       - a render target as the source, copied and shrunk;
       - a texture stretched over the canvas and read back sRGB-encoded;
       - two refused regions.
     - **Mips:** each level of an RGBA8 and an SRGBA8 8x8 against a box filter worked out on the CPU, in linear
       light for sRGB, within 1, and layer 1 of an array.
     - **Compute:** `test/shaders/web-canvas-compute.slang` writes `input * 5 + index` for 128 threads between two
       draws, and the target shows the clear and both draws.
   - **Six mutations fail it:**
     - the source region counted from the top;
     - the copy landing at the lower-left y;
     - a drawn blit sampled upside down;
     - mips made with Nearest;
     - every layer's mips made from layer 0;
     - a dispatch opening its compute pass inside the open render pass.

     The last first passed, since its dispatch followed a clear with no pass open. The case now draws before the
     dispatch.
6. **Shape and grid renderers.** The two built-in renderers without textures, on the WebGPU projection. Cases draw a
   rectangle, a line, a circle and the grid's axis lines, and read back pixels inside, outside and on edges, with the
   expected values from the matching `[canvas]` cases.

   **Done, 2026-11-09.**
   - **The projection pair.** `PerspectiveWebGPU` and `OrthographicWebGPU` are in `projections.hpp`, on every
     platform. They are Vulkan's with y flipped back, so y points up and depth runs from 0 to 1.
     - A new desktop case, "The WebGPU projections keep y up and map depth to 0 to 1", checks where corners and planes
       land, and that only row 1 differs from Vulkan's.
     - `ProjectionCamera` with `ApiComplexity::Basic` builds this pair on the web, since Basic is Canvas.
   - **The renderers.** `shape-renderer.cpp` and `grid-renderer.cpp` are shared. They branch only where the shader is
     made, from `CanvasShape` and `CanvasGrid`, and where their uniforms are set, through the bake's slots.
     - The shape renderer projects with `OrthographicWebGPU` there.
     - The grid takes its view and projection from the caller, who passes the WebGPU pair.
   - **`[canvas]` had no values to borrow,** against this step's plan: its renderer case only creates each renderer.
     The expected images are worked out from pixel centers, as in step 4. Where a circle's chords or the grid's
     anti-aliased lines make a pixel depend on rounding, the comparison skips it, with a new `Image::DontCare`.
   - **Found: emdawnwebgpu's `wgpuCommandEncoderPushDebugGroup` throws on wasm64.**
     - The grid is the first draw in a debug group, and `Execute` died with "Cannot mix BigInt and other types".
     - Its `makeStringFromStringView` reads the length as a BigInt and adds it to the pointer, a Number.
     - Labels on descriptors go through the optional form, which does not, so nothing before tripped it.
     - The draw list now pushes the group from an `EM_JS`. Any other call that takes a plain `WGPUStringView` will need
       the same.
   - **The exception ended `main` silently:** emscripten reports it as a rejected promise, not as an error event.
     `web-canvas-test.html` now fails on an unhandled rejection too. `web-platform-test.html` and `web-bake-test.html`
     still do not.
   - **`web_canvas_test` grew to 186 checks** and passes in Debug at 1x and 2x and in Release.
     - The shapes go on the canvas, which `ShapeRenderer` projects over: a rectangle, a thick line, a triangle and a
       16-sided circle. Then the next frame after `BeginFrame` holds only its own rectangle.
     - The grid is seen from above with `OrthographicWebGPU`, 4 pixels to a unit. The test checks its blue Z and red
       X axes, and the clear between its lines, where the grid's alpha is 0.
     - **Later, 2026-11-15: the grid's shader was rewritten, and these cases with it.**
       - **The dark edges.** The old fragment wrote a line's soft edge as gray at full alpha, so every line had a dark
         edge, and a black band formed where the lines crowded together at the horizon.
       - **The aliasing.** The axes were hard-edged, and the lines kept their pattern at any distance, where it broke
         into moiré.
       - **The new shader** follows Ben Golus's "pristine grid":
         - a line has one color and puts its coverage in alpha;
         - a line thinner than a pixel is dimmed to match;
         - where a cell nears a pixel, the lines fade to their average;
         - the axes are anti-aliased the same way.
       - **The cases** work the fragment out on the CPU for every pixel, within 2. The near view, at 32 pixels a unit,
         holds both axes and a line each way, each wider than a pixel. The far view, at half a pixel a unit, has the
         lines at their uniform average.
       - **Mutations.** The old shader fails both views. Without the fade to the average, the far view fails.
       - `web_canvas_test` has 231 checks after this, and passes in Debug at 1x and 2x and in Release. `[canvas]` compiles
         the shader on OpenGL in both desktop builds.
     - **Then major lines.** Every tenth line is 0.04 wide. It is the same grid run again at ten times the spacing,
       and combined with the unit lines as one coverage over the other.
       - **Two more views, 233 checks.** One is near a major line each way, away from the axes. The other is at 20 units
         a pixel, where the major lines have faded to their average as well. In the far view, at half a pixel a unit,
         the major lines are 5 pixels apart and still lines.
       - **Mutation.** Leaving out the major lines fails all four views.
       - Passes in Debug at 1x and 2x and in Release. `[canvas]` passes in both desktop builds.
   - **Four mutations fail it:**
     - the orthographic pair keeping Vulkan's flip, which also fails the desktop case;
     - the grid's view and projection swapped;
     - `BeginFrame` keeping the last frame;
     - the debug group pushed through emdawnwebgpu again.
7. **Bitmap text and cube map renderers.** The font reaches the page through `--preload-file`, under the virtual
   `RNDR_CORE_ASSETS_DIR` of hard part 8. Cases render a known string and compare its coverage with the atlas, and
   sample each cube face by looking along each axis.

   **Done, 2026-11-15.**
   - **The renderers.** `bitmap-text-renderer.cpp` and `cubemap-renderer.cpp` are shared now, as shape and grid are.
     They branch where the shader is made, from `BitmapTextRender` and `CanvasCubemap`, and where the uniform and the
     texture are set, through the bake's slots.
     - The text projects with `OrthographicWebGPU`.
     - The cube map takes the inverse view-projection from the caller, of the WebGPU pair. A private `BindCubemap`
       holds the one branch its four binding sites share.
     - The text renderer no longer writes `atlas.png` on the web, where the file would only fill the in-memory file
       system. The desktop still writes it.
   - **Assets.**
     - On the web, `RNDR_CORE_ASSETS_DIR` is `/rndr-assets` in emscripten's in-memory file system.
     - `PreloadAssets(m, {...})` in the rules packs single files from `assets/` to the same path there.
       `web_canvas_test` packs the font, and `web_canvas_sample` packs the font and the sky.
     - Each file is one `--preload-file=<host>@<virtual>` argument. Passed as two, builder dropped the repeated flag,
       and the second path went to the link as an input.
     - The `.data` file is still untracked by builder, as its section below says. A changed asset does not link again.
   - **`web_canvas_test` grew to 204 checks** and passes in Debug at 1x and 2x and in Release.
     - **Text.**
       - A font that was not preloaded reports `FileNotFound`.
       - At 24 px, with one sample a texel, the test packs OpenSans as the renderer does, with stb_truetype. It then
         expects F and g on the canvas as their atlas rectangles copied one texel to a pixel. Each pixel is white over
         black at the texel's coverage, blended in linear light and stored as sRGB, within 2.
       - F shows a flip either way, and g reaches below the baseline. The positions have fractions, which the renderer
         floors.
       - The next frame after `BeginFrame` holds no text.
     - **Cube map.**
       - The cube map is 2x2 a face, nearest-filtered, with its own color per texel.
       - Each of the six views looks along an axis, with NDC spread 30 degrees across it. Every pixel is expected at
         the texel that the cube face table gives for its direction. WebGPU, OpenGL and Vulkan share that table, and
         `texture-file.cpp` fills faces by it too.
   - **Mutations.**
     - Three fail it:
       - the glyph quads' bottom texture coordinate replaced by the top;
       - the text brush without alpha blending;
       - the cube map's matrix transposed, which fails four of the six views.
     - Projecting the text with `OrthographicOpenGL` does not fail it, and should not: for z = 0 that matrix differs
       from WebGPU's only in depth, and both keep y up.
   - **The desktop is unchanged.** `[canvas]` passes, 27 cases, in builder's build and in CMake's `build/msvc-debug`.
8. **PBR renderer.** The uniformity fix, the renderer without its assimp loader, and a mesh built in code.
   - A cube under one directional light is compared at chosen pixels with the shading worked out on the CPU, unlit and
     lit.
   - Each texture flag is checked with a texture whose texel is known.
   - The desktop's `[canvas]` renderer case runs on the changed shader.

   **Done, 2026-11-15.**
   - **The shader.**
     - `canvas-pbr.slang` samples all six textures at the top of `FragmentMain`, and works out the perturbed normal
       there too, since its frame takes `ddx` and `ddy`. The flags then pick among the samples, outside any texture
       call.
     - The probe's copy built a pipeline. The real one now does on WebGPU, and still compiles and links on OpenGL.
   - **Found: the normal map's frame turned over on WebGPU.**
     - `CotangentFrame` builds the tangent and bitangent from `ddx` and `ddy` and drops the determinant. Dropping it
       leaves both of them following the sign of the screen's y.
     - OpenGL's `ddy` runs up and WebGPU's down. On the web both pointed the other way, and a normal map tilted
       toward +X turned toward -X.
     - The frame now multiplies both by the sign of the determinant, `dot(dp1, cross(dp2, n))`. That sign is +1 on
       OpenGL for a surface facing the camera, so the desktop is unchanged, and -1 on WebGPU, which undoes the flip.
   - **Found: `PerturbNormal` multiplied by the frame transposed.** Fixed in a commit of its own.
     - `float3x3(t, b, n)` takes its arguments as rows in Slang, where GLSL's `mat3` took them as columns.
       `mul(tbn, map)` therefore took the map into tangent space rather than out of it.
     - It was the same on both platforms, and the cube's axis-aligned frame hid it.
     - It is now `mul(map, tbn)`, which is `t * map.x + b * map.y + n * map.z`. Normal maps on the desktop change with
       it, the helmet's included.
     - **Two more cases, 230 checks.** A quad through `DrawMesh` covers the cube's face, with texture coordinates that
       are its position turned 30 degrees. Its frame is therefore (cos, -sin) and (sin, cos), and the same tilted
       normal is expected out of that frame, as normals and lit from +X.
     - Both cases fail with `mul(tbn, map)`: the normal's green reads 173 for 83, tilted up where it should tilt down.
       The cube's two cases pass either way.
     - Passes in Debug at 1x and 2x and in Release. `[canvas]` passes in both desktop builds. The helmet has not been
       looked at.
   - **The renderer.**
     - `pbr-renderer.cpp` is shared. It branches where the shader is made, from `CanvasPbr`, and where it binds:
       - the frame's constants upload whole as the bake's `FrameConstants`, rather than a field at a time;
       - the instances go through `k_instances`;
       - the six textures go through their slots.
     - `LoadModel` reports `FeatureNotSupported` without assimp, as it already did, so the web has the renderer
       without models.
     - **Found: the dummy texture was not white.** It was made from `Colors::k_white`'s four floats, 16 bytes, of
       which a 1x1 RGBA8 texture took the first 4 as (0, 0, 128, 63). It is now four bytes of 255. Nothing showed it,
       since the flags never select a dummy's sample.
   - **`web_canvas_test` grew to 225 checks** and passes in Debug at 1x and 2x and in Release. The cube, scaled by 1.2, is
     seen face-on through an orthographic projection from z = 5. Each pixel of its +Z face in a 16x16 target is
     compared with the shader's formulas worked out on the CPU, and black elsewhere.
     - **Unlit:** the albedo.
     - **Lit:** two directional lights and a point light, so that each light array is read past its first element
       and the point lights sit past `FrameConstants`' padding.
     - **One case per texture, each a 1x1 texel:**
       - the albedo texel rather than the color;
       - the opacity texel's alpha;
       - the emissive texel with no lights;
       - roughness and metalness from the green and blue;
       - ambient occlusion from the red;
       - a normal tilted 45 degrees toward +X, drawn as normals and then lit from +X.
     - **`LoadModel`** reports `FeatureNotSupported`.
     - **Tolerance:** 2 for lit pixels and 1 otherwise.
   - **Three mutations fail it:**
     - the determinant's sign dropped, which fails both normal cases;
     - the point lights left out of the constants, which fails the three cases with lights;
     - the shader as it was, whose pipeline WebGPU refuses with "'textureSample' must only be called from uniform
       control flow".
   - **Desktop:** `[canvas]` passes, 27 cases, in builder's build and in CMake's `build/msvc-debug`. Its renderer case
     compiles and links the changed shader on OpenGL. `window_sample` builds, but has not been looked at with the
     change.
   - **Other pages:** `web_platform_test` and `web_bake_test` still pass.
9. **Sample.** `web_canvas_sample`, from `samples/web-canvas`, draws all five renderers on one page and moves the
   camera with the input of step 4 of the order. Run by hand in a visible browser, as `web_window_sample` was.

   **Started ahead of steps 7 and 8, 2026-11-15,** with the two renderers there were. Step 7's two and step 8's PBR
   joined it the same day, so it draws all five.
   - **What it draws.**
     - Through a `FlyCamera`, whose Basic projection is the WebGPU pair:
       - the sky, `Panorama_Sky_04` made into a cube map with mip levels, under a view without its translation;
       - with PBR, under a sun and an orange point light that circles the scene:
         - a green cube that turns;
         - a sphere checkered with `default-texture.png`;
         - a row of five white spheres, from rough and dielectric to smooth and metal;
       - the grid.
     - Over them, the shape renderer draws a compass and one of each of its shapes. The compass is seen from above, x
       right and z down as the grid's axes run, with an arrow along the camera's heading. The circle in the row pulses,
       so a stalled frame loop shows.
     - The text renderer draws a title, the frame rate, the position and the speed on a dark panel, at 18 px times the
       device pixel ratio.
   - **Input.**
     - W, A, S and D move, and the arrow keys turn.
     - Dragging with any mouse button looks around.
     - The wheel scales the speed by 1.25 a notch, between 1 and 64.
     - Looking is a drag rather than Pointer Lock, since `Application` cannot tell the sample that Escape let go of the
       lock, and the mouse would then turn the camera without a button held.
   - **Its own module.** Rndr brings the WebGPU port, so `WebCanvasSample` passes no flags. `SamplesShared` is left
     out: `ExampleController` takes the mouse whenever it is enabled.
   - **The overlay scales by the device pixel ratio,** since `ShapeRenderer` draws in device pixels.
   - **Run in Claude's browser pane, 2026-11-15.**
     - At 60 fps.
     - A drag to the right and up turned the camera right and up.
     - W held for 1.5 s moved it along the compass's heading.
     - Three notches of the wheel took the speed from 8 to 16.
     - At 600 x 700 and a ratio of 2, the canvas reconfigured to 1200 x 1024 with the right aspect.
     - No console errors.
     - With the sky and the text, the sky stood upright, its clouds above the horizon and their reflection below as in
       the panorama, and turned with a drag. The text read cleanly on its panel.
     - With PBR:
       - the cube was lit on its faces toward the sun;
       - the checker wrapped the sphere twice;
       - the smooth metal spheres of the row showed highlights that the rough ones did not;
       - the sample kept up with the pane's `requestAnimationFrame`, 21 a second while the pane had no focus.

   **Done, 2026-11-29,** with the anti-aliasing and the environment cube map of 2026-11-16 in it.
   - **Run by hand in a visible window of the default browser:** all five renderers drawn, the input and a resize as
     above, no problems seen.
   - **Built against Opal `f22948e`,** the last commit with the web port and the API rndr is written for. `../opal` is
     0.12.0 now, which rndr does not compile against, and no tag holds `f22948e`, so the branch cannot pin a tag before
     it moves to 0.12.
   - **Built with `-Dassimp=false -Dktx=false`.** builder 0.7.0 decides a dependency's `"if"` once, for the web, where
     both are off, and the host configuration a web build adds, where they are on, then names a package never fetched:
     `unknown dependency 'assimp::Assimp'`.

Not covered:

- Firefox and Safari, a software adapter, and recovery from a lost device, which is logged and leaves the context
  invalid.
- ImGui, timestamps and wireframe, which wait for an application that needs them.
- Loading models on the web, which waits for assimp or a host-side conversion.

---

## Builder support

Step 2 of the order, before Opal. **Decided, 2026-11-01:** the web builds through builder first, not CMake. Read
against builder 0.4.1 on the same day, and step 1 ran on emscripten 6.0.13 by hand.

**Done when** `builder build --platform=web` builds a Catch2 program as wasm64, and `builder test --platform=web` runs
it under Node.

Android left a cross build to reuse: `--platform`, a configuration per architecture, a host configuration for tools,
and per-platform option defaults. What is missing:

1. **Probe by hand. Done, 2026-11-01.** emsdk 6.0.13 is at `F:\emsdk`, with clang 24, Node 24.19.0 and Python 3.13.3,
   not on `PATH` and not registered. What it settled:
   - Drive everything with `em++.exe` and `emar.exe`. `emcc` leaves C++ symbols undefined at link. On Windows these are
     launchers rather than `.bat` files, so cmd's 8191 character limit does not apply. `em++` costs 0.2 s a compile over
     calling emsdk's `clang++` directly, which is not worth repeating its internal flags for.
   - wasm64 is `-m64`, on compile and link. `-sMEMORY64` is deprecated and warns.
   - The launcher needs one thing of the environment: `EMSDK_PYTHON`, or a `python.exe` on `PATH`. With it the link
     works from an otherwise empty environment.
   - A link writes `name.js` and `name.wasm`, with `name.html` for an `.html` output and `name.data` with
     `--preload-file`. `-sSINGLE_FILE=1` gives one `.js`. Ninja tracks the `.wasm` as an implicit output, and deleting it
     relinks.
   - GCC depfiles, `@` response files, Ninja's `rspfile`, precompiled headers, `-fwasm-exceptions` and `-fno-exceptions`
     all work as they do for clang.
   - Node runs wasm64 without a flag, 24.19.0 and 24.16.0 alike, and a program's exit code comes through. Catch2 lists,
     passes and fails as it does natively, under wasm64 with exceptions.
   - A JUnit file written to MEMFS is lost with an exit code of 0. Under `-sNODERAWFS=1` it reaches the disk, absolute
     Windows paths included. `/tmp` then means the host's, which Windows does not have.
   - emscripten defines `__EMSCRIPTEN__`, `__wasm64__` and `__unix__` but not `__linux__`, and `long` is 64 bits.
   - System libraries build on first use into emsdk's cache, 328 MB so far, in seconds.

   Not tried: a browser, and WebGPU under wasm64.
2. **Platform and architecture. Done on builder's `web` branch, 2026-11-01.** `Platform::Web` and `Architecture::Wasm64` in the SDK's `rules.hpp`, `rules.cpp` and
   `rules-runner.cpp`, and `web` in the option defaults in `manifest.cpp`.
3. **Detection. Done on builder's `web` branch, 2026-11-01.** `FindEmscripten` reads `EMSDK` and nothing else, and
   `DetectEmscriptenToolchain` gives `em++`, `emar`, `-m64`, and emsdk's Python and Node from `.emscripten`. Actions run
   in a stripped environment, so `HostToolchain` gained an `environment` field holding `EMSDK_PYTHON`.
4. **Toolchain file. Done on builder's `web` branch, 2026-11-01.** `toolchains/emscripten.json` from `android.json`,
   without `-static-libstdc++` and the rpath, with `-fwasm-exceptions` as exceptions on, `-sALLOW_MEMORY_GROWTH=1` on
   every link, and the optimization level on the link as well as the compile, since emscripten optimizes there too.
   No `shared_library` or sanitizers.
5. **One cross path. Done on builder's `web` branch, 2026-11-01.** `--platform=web` works, `--arch` defaults to
   `wasm64`, and the configuration is `web-wasm64-debug`. Android and the web share one cross path, with a host
   configuration for tools, and `RunNinja` adds the toolchain's `environment` to the clean one.
6. **Several link outputs. Done on builder's `web` branch, 2026-11-01.** `executable_companions` in the toolchain file
   names what a link writes beside an executable, so Ninja tracks `name.wasm`. It is fixed per toolchain, so what a
   target's own link flags change is not covered: `--preload-file`'s `.data` and the assets behind it stay untracked,
   and `-sSINGLE_FILE=1` never writes the declared `.wasm`. Bundled assets (hard part 8) will need an answer.
7. **`builder test`. Done on builder's `web` branch, 2026-11-01.** `builder test --platform=web` starts a test as
   `node name.js`, with Node from `HostToolchain::runner`, and skips the host configuration. `test_link` in the
   toolchain file adds `-sENVIRONMENT=node`, `-sEXIT_RUNTIME=1`, `-sNODERAWFS=1` and `-sSTACK_SIZE=8MB` to test targets,
   so `--junit` works unchanged. A program for the browser gets none of them, and `builder run` still refuses the web:
   Node is not what such a program runs in.
8. **Tests, docs and a release. Done, 2026-11-01.** builder 0.5.0 is published to `setup-builder` for Windows, Linux
   and macOS, from builder's `web` branch, which is pushed and not merged to `main`. `setup-builder` needed no change,
   and Opal's `web` branch pins 0.5.0 in `builder.yml`. Its CI runs on `main` only, so that pin has not run there yet.
   The done-when above holds on the released binary, on Windows: a real Catch2 program ran under Node, with `--list`,
   `--filter`, `--junit` and exceptions. The `[emscripten]` tests skip on Linux and macOS, where no emsdk is installed.

Later: `--preload-file` from a module's `assets`, `builder run` in a browser with a local server, a packaged page,
and sanitizers.

---

## Opal port

Step 2 of the order, after builder. Read against `web` at `ef8a637` (0.11.0) on 2026-11-01. The plan below was worked
out from the source before anything compiled. Step 2 has since compiled it, and it held.

**Done when** `opal_test` passes as wasm64 under Node, the library builds as wasm64 with `OPAL_EXCEPTIONS=OFF`, which
is how rndr takes it, and a CI job keeps both true beside the existing Windows, Linux and macOS ones.

### Scope

| Area | On the web | Change |
|---|---|---|
| `defines.h` | No platform is defined | New `OPAL_PLATFORM_WEB`, which implies `OPAL_PLATFORM_POSIX` |
| Containers, math, JSON, hashing, `String`, RNG | Portable, and wasm64 keeps `sizeof(void*) == 8` | None expected |
| Hash table | No `__SSE2__`, so the scalar path | None. `-msimd128` is a later speed-up |
| `CpuPause` | No x86 or ARM, so it compiles to nothing | None |
| `MallocAllocator`, `time.cpp`, `logging.cpp` | POSIX path | None expected |
| `file-system.cpp` | POSIX path over MEMFS | None expected. Its tests decide |
| `SystemMemoryAllocator` | `mmap` and `mprotect` are emulated | Test first, see step 3 |
| `Mutex`, `ReadWriteMutex` | Emscripten's pthread stubs | None. `setkind_np` is already guarded by `__GLIBC__` |
| `ConditionVariable`, `Signal` | Linux branches, nothing can wake a wait | Single-thread behaviour, see step 2 |
| `atomic.cpp` | `membarrier` is Linux | Take the macOS branch: a plain fence |
| `thread.cpp` | Thread id, affinity and two more Linux branches | Carve-outs. `CreateThread` needs none |
| `paths.cpp` | `GetExecutablePath` reads `/proc/self/exe` | Returns an error |
| `process.cpp`, `socket.cpp` | Nothing to run them on | Out of the web build. rndr uses neither |

The platform macro changes from what was first planned. 0.11.0 added `OPAL_PLATFORM_POSIX`, so the web joins that
beside Linux and macOS, rather than posing as Linux the way Android does. Most platform `#if`s then work untouched,
and what is left is the 13 Linux-only branches in `atomic.cpp`, `condition-variable.cpp`, `paths.cpp`, `signal.cpp`
and `thread.cpp`. The header's `#error`s catch any branch that gets missed.

### Steps

Each step is a commit or a few on Opal's `web` branch.

1. **Toolchain.** Comes from the builder work above.
2. **The library compiles. Done on Opal's `web` branch, 2026-11-01.** Debug and Release, with and without exceptions,
   on emscripten 6.0.13 with builder 0.5.0. The plan held, with two additions: `LinearAllocator::Reset` lost a `virtual`
   that a `final` class cannot use, which clang 24's `-Wunnecessary-virtual-specifier` rejects, and `GetCpuInfo` reports
   one core. `ThreadPool::Create` returns `CreateThread`'s `OSFailure`, so it needs no change. None of it has run yet.
   - `opal.rules.cpp` leaves `process.cpp` and `socket.cpp` out for `Platform::Web`. `-m64` comes from the toolchain
     file, so a consumer cannot disagree.
   - Build with `builder build --platform=web`. Opal's strict warnings have not been read against emscripten, so
     expect to fix them here.
   - The native-storage `static_assert`s in `mutex.cpp`, `condition-variable.cpp` and `read-write-mutex.cpp` check
     the 64 byte buffers against wasm64's pthread types.
   - Single-thread behaviour, since a wait with no other thread can never end. `Signal::Wait` and
     `ConditionVariable::Wait` are a contract violation when they would block, and their timed forms time out at
     once. `CreateThread` already returns `OSFailure` when `pthread_create` fails, before it spins on the thread id.
3. **Allocator. Done on Opal's `web` branch, 2026-11-01.** `SystemMemoryAllocator` reserves with `mmap(PROT_NONE)`,
   commits with `mprotect`, and wasm memory has no such split. A probe under Node settled it, so nothing changes for
   the web: emscripten's `mmap` backs and zeroes the whole reservation at once, which costs nothing at the 1 MB default
   and is a real cost at scale, a 1 GiB reservation growing the heap to 1 GiB in 129 ms, and the heap never shrinks
   again. So a reservation on the web should be sized for what it will use. `mmap`'s result is now compared with
   `MAP_FAILED` rather than `nullptr`, which had hidden a failed reservation on every POSIX platform, with a test that
   fails without the fix on Linux. Two limits turned up, neither in Opal's way today:
   - The heap stops at 2 GiB, emscripten's default `MAXIMUM_MEMORY`, so wasm64 buys no room until a link raises it.
     Whether builder's toolchain file or rndr sets that is open.
   - A size past 2^53 aborts in emscripten's heap growth instead of failing, since it no longer fits a JS number.
4. **Tests under Node. Done on Opal's `web` branch, 2026-11-01.** `builder test --platform=web --exceptions` passes in
   Debug and Release on a Windows host: 1044 cases, 1031 passed and 13 skipped. `test_link` from the builder work
   supplies the link flags.
   - Tests link with `NODERAWFS`, so they see the real disk where a browser has MEMFS, and MEMFS is still unrun. On a
     Windows host `getcwd` then returns a `C:\` path, which `NormalizePath` reads as relative, since on POSIX it turns
     every `\` into `/`. A browser's working directory is `/`, so the library stays as it is: `file-system-test.cpp`
     works in `.` on the web, and the two cases of `paths-test.cpp` that need an absolute working directory skip on a
     Windows host only. They should run on a Linux host, which has not happened yet.
   - `process-test.cpp`, `socket-test.cpp`, `thread-test.cpp`, `executor-test.cpp` and `future-test.cpp` leave the web
     build, along with `opal_test_process_helper`.
   - `web-test.cpp` is new, and web only. It covers what those files would have: threads failing to start, one core,
     and `Signal` and `ConditionVariable` waits that time out at once or report a contract violation.
   - `allocator-test.cpp`, `atomic-test.cpp` and `small-block-allocator-test.cpp` start threads in parts of their
     cases. Those skip through `OPAL_SKIP_WITHOUT_THREADS`, 11 cases.
   - What failing tests found: `SetThreadName` needed a web branch, since emscripten has no `pthread_setname_np`.
     `Commit` no longer calls `mprotect` on the web, a stub that warned on every call. `assert-test.cpp` had a variable
     clang 24 rejects as set and never read, and `transform-test.cpp` compared a sine with `==`, which differs in the
     last bit between compile-time folding and wasm's libm. None were the MEMFS timestamps first guessed at.
5. **CI. Done on Opal's `web` branch, 2026-11-01.** A `web` job in `builder.yml`, Debug and Release on `ubuntu-24.04`,
   installs emsdk 6.0.13, runs the tests with `builder test --platform=web --exceptions` and builds without exceptions.
   The workflow now also runs on pushes to `web`. The first run passed all 23 jobs at `8788daa`, which also settled the
   builder 0.5.0 pin through `setup-builder`. On a Linux host 1033 of the 1044 cases pass and 11 skip, the thread ones,
   so the two `paths-test.cpp` cases that skip on a Windows host do run. Emscripten works on a Linux host untouched,
   with builder's launchers and its `.emscripten` lookup as written.
6. **Docs. Done on Opal's `web` branch, 2026-11-01.** `CLAUDE.md` in Opal has the web under Platforms: POSIX, single
   threaded, what is left out and why.

Then rndr's core goes through the same build, which is the second half of step 2 of the order. Fixes that turn out to
be general go to Opal's `main` as well, rather than waiting for the branch to merge.

### Left out on purpose

- wasm32. `String` stays as it is, per the wasm64 decision.
- Threads. `-pthread`, `emscripten_futex_wait` and a threaded test run come with web audio, if it comes.
- A browser test run. Node and Chrome share V8, and the headless browser arrives with `[canvas]`.

---

## Open questions

- Does any desktop project outside this repo, such as the video player, use Canvas or ImGui? If none does, OpenGL is
  deleted at cutover. If one does, the OpenGL Canvas is frozen until a replacement exists on Forge.
- Does rndr's web build stay builder only? CMake would need the bake tool as an external project, and CMake is due to
  be retired.
- Does the C++ API stay the public surface, or do pages need a JavaScript or TypeScript binding as well?
- Is Chrome and Firefox enough for good, or does Safari become a target? wasm64 leaves it out today. Unverified:
  current WebGPU support in Firefox and on Android browsers, which decides how far this reaches.

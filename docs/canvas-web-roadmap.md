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
- Python stays out of the build. The emscripten build cannot compile a host tool itself, so it comes in through
  `ExternalProject_Add` with the native compiler.
- It is not web specific. A SPIR-V target later would give Forge the same structs.

It generates a header and a `.cpp` per `.slang` into the build directory, not checked in, through
`rndr_bake_shader(target source)` beside `rndr_compile_shader`, with a depfile so an `#include`d Slang file triggers a
rebuild.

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

Unverified: no browser has validated that WGSL, matrices have not been checked on a GPU, and the inline shaders in
the grid, shape and cubemap renderers have not been tried. The spike below exists to answer this, and the rest of the
plan depends on the answer.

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

**Decided, 2026-10-31:** the first web build is wasm64 (`-sMEMORY64`). `String` packs its SSO flag and size into the
top bits of the allocator pointer and has `static_assert(sizeof(void*) == 8)`, so wasm32 fails nearly everywhere rndr
includes it. wasm32 is dealt with if it turns out to be needed.

What that costs:

- Safari, on macOS and iOS, does not run Memory64. Chrome has since 133 and Firefox since 134, so those two are the
  target for now.
- Whether `emdawnwebgpu`, the WebGPU binding emscripten uses, works under `MEMORY64` is not confirmed. Dawn has fixes
  for it, but no statement of support turned up. The spike has to run as wasm64.
- Unverified: `-sMEMORY64=2`, which as remembered lowers a wasm64 build to run on wasm32 engines. If it holds, it may
  reach Safari without changing `String`.

The rest of the port:

- `defines.h` knows only `_WIN32` and `__linux__`. Web defines `OPAL_PLATFORM_LINUX`, as Android does, plus a new
  `OPAL_PLATFORM_WEB` for the exceptions, rather than a third branch in every platform `#if`.
- `process.cpp` and `socket.cpp` stay out of the web build. rndr uses neither.
- `LinearAllocator` reserves with `mmap(PROT_NONE)` and commits later, and wasm memory has no such split. It needs a
  plain block or growing chunks on the web.
- `signal.cpp` calls `SYS_futex` directly, `atomic.cpp` uses `membarrier`, and `thread.cpp` uses `SYS_gettid` and
  affinity. All three need carve-outs, and `read-write-mutex.cpp` a look at `pthread_rwlockattr_setkind_np`, which is
  glibc only.
- `paths.cpp` reads `/proc/self/exe` for the executable path. rndr does not call that outside Forge.
- Needs no change: the hash table has a scalar fallback, and `file-system.cpp` is plain POSIX.
- Opal's suite runs under Node in CI, without the process and socket tests.

rndr itself needs `RNDR_WEB` in `definitions.hpp`, where `RNDR_DEBUG_BREAK` and the like branch, and link flags for
memory growth and a larger stack.

### 5. Core depends on Canvas

- `include/rndr/file.hpp` includes `rndr/canvas/renderers/pbr-renderer.hpp`.
- `src/projection-camera.cpp` includes `rndr/canvas/projections.hpp`.

Both have to leave Canvas whichever way the rest goes, or the desktop build cannot drop it.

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
2. Port Opal and rndr's core to emscripten, in CMake first, the way Android started.
3. Spike: one Slang shader through WGSL to a triangle in a browser, built as wasm64, with a readback that checks a
   row-major matrix arrives correct. Decides whether the plan stands.
4. `Application`, window and input on the web.
5. The bake tool, then the renderers on top of it with the `Brush` rework.
6. Tests in a headless browser.
7. Delete OpenGL, WGL and `glad`, and flip the build defaults.

---

## Open questions

- Does any desktop project outside this repo, such as the video player, use Canvas or ImGui? If none does, OpenGL is
  deleted at cutover. If one does, the OpenGL Canvas is frozen until a replacement exists on Forge.
- Is builder expected to target emscripten, or does the web stay CMake only for now, as Android has?
- Does the C++ API stay the public surface, or do pages need a JavaScript or TypeScript binding as well?
- Is Chrome and Firefox enough for good, or does Safari become a target? wasm64 leaves it out today. Unverified:
  current WebGPU support in Firefox and on Android browsers, which decides how far this reaches.

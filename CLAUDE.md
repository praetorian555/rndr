# rndr

Two rendering APIs live side by side: **Canvas** (OpenGL 4.5, high level, on by default) and **Forge**
(Vulkan, low level, off by default: `-Dforge=true`). Current work is on Forge.

`Opal::` is first-party — [praetorian555/opal](https://github.com/praetorian555/opal), followed on
its `main` branch in `builder.json`. The commit every build takes is recorded in `builder.lock.json`, which is
committed too; `builder update opal` moves it to the newest one. It is not a third-party dependency, and it is
not edited from this repo.

Read its source locally rather than on GitHub, which serves whatever `main` is today and not the commit
this build is pinned to. builder keeps it in its package cache under the recorded commit, so the directory
changes with the lock file (`BUILDER_CACHE_DIR` moves the cache when set):

    %LOCALAPPDATA%\builder\packages\git-<commit>    # Windows
    ~/.cache/builder/packages/git-<commit>          # Linux, WSL

Worth doing before relying on any `Opal::` behaviour that is not obvious from the call site — whether a
container's size constructor value-initializes, whether a move steals the buffer, what `GetData()` returns.
Guessing at those produces code that compiles and is wrong.

## Read before editing

- [docs/forge.md](docs/forge.md) — conventions that hold across all of `src/forge/`: the empty-state /
  `IsValid()` contract, and the error strategy. Nothing in Forge throws. Objects are built by a static
  `Create` returning `Opal::Expected<T, Rndr::ErrorCode>`, anything else fallible returns an `Expected` or an
  `ErrorCode`, and the detail goes to the log. Canvas reports the same way — see the error handling section
  of [docs/canvas.md](docs/canvas.md).

- [docs/audio.md](docs/audio.md) — `src/audio/` reports the same way and got there first. `Rndr::ErrorCode` is
  shared between the two, so a code added for one is visible to the other.

- [docs/forge-api-gaps.md](docs/forge-api-gaps.md) — what the Forge API cannot express yet, in the order
  to close it, each with what a caller does about it today and what closing it takes. Read it before adding
  a Forge feature, since the item is usually already there with its test sketched, and before writing a
  Forge sample, since it says which workaround the sample will need. The test items the third suite review
  left open are at the end.

## Building here

rndr builds with builder, the engine's own build system, from `builder.json` (options and pinned
dependencies) and `*.rules.cpp` files: `rndr.rules.cpp` for rndr itself, and `third-party/` for the
dependencies that ship no rules of their own. Options are given with `-D`; `builder options` lists them.

Forge is off by default, so a stock build compiles none of `src/forge/` and Forge changes appear to
build cleanly while being skipped entirely:

    builder build --build-dir=build/builder -Dforge=true -Dforge-validation=true
    build/builder/windows-debug/bin/rndr_test.exe

Always build with `forge-validation`. Without the validation layer a run proves nothing about correctness.
assimp is on by default; without it the Forge sample dies at mesh loading.

`-Dforge-vulkan-1-1=true` builds Forge on Vulkan 1.1 and the extensions 1.2 and 1.3 promoted, for MoltenVK -
see the Vulkan 1.1 section of [docs/forge.md](docs/forge.md). It lives in its own directory, `build/builder-vk11`.
A change to device creation, the commands Forge calls or the shader compiler is only checked once the `[forge]`
suite passes in both.

`-Dshared=true` builds rndr as `rndr.dll` or `librndr.so`, on Windows and Linux, and Opal as a library of its own beside it,
`Opal.dll` or `libOpal.so`. Everything else rndr links is inside rndr's, ImGui included. `rndr_test` and the samples then
link both; `rndr_bake` stays static. Keep it in its own directory, `build/builder-shared`. It needs a builder newer than
0.11.0, which cannot link a dependency's shared library. A package that depends on rndr sets `"shared": true` in its options
for rndr and lists `rndr::rndr` in the `shared_libraries` of each target, which brings Opal's library too. What rndr's
library exports is marked in the headers, and a missing mark fails only the link of a shared build:

- a class with a member defined in `src/` is `class RNDR_API Name`, and a free function defined there gets `RNDR_API`
  before its type, on a `friend` declaration too. `log.hpp` uses `RNDR_LOG_API`, and `shader-compiler.hpp` and
  `shader-bake.hpp` use `RNDR_SHADER_COMPILER_API`, since they are modules of their own;
- the header includes `rndr/export.h`, and one with an exported class wraps its content in `OPAL_START_EXPORTED_TYPES` /
  `OPAL_END_EXPORTED_TYPES`.

volk's function pointers are not exported. A program that calls `vkX` itself against the shared library compiles volk's
implementation and loads it, as `ForgeTest::LoadVulkanFunctions` does.

`--sanitize=address` instruments the build with AddressSanitizer. It is off by default; run with it after
touching lifetimes or raw memory, since a plain run passes over reads past the end of a buffer.

Linux builds in WSL with builder's Linux release, into `build/builder-linux`, with `--toolchain=gcc` or
`--toolchain=clang`. Point `VK_LAYER_PATH` and `LD_LIBRARY_PATH` at a Vulkan SDK there: the validation layer apt
ships is too old and fails Forge cases.

Android cross builds with `--platform=android`. There is no Slang on the device, so shaders are compiled to
SPIR-V on the host by slangc steps and packaged as assets. `rndr_test` is off there by default and needs
`--exceptions -Dtests=true`. adb, logcat, stack traces and the rest of running it on a phone are in
[docs/android-debugging.md](docs/android-debugging.md).

The emulator always runs from F:, never C: - launch it with `ANDROID_AVD_HOME='F:\Android\avd'` as in
[docs/android-debugging.md](docs/android-debugging.md#the-emulator). It wants 12 GB free where the AVD lives
and C: does not have it. When done with it, shut it down (`adb -e emu kill`) and confirm it is gone - no
`emulator` or `qemu-system-*` process left in `Get-Process` - before moving on. The kill leaves
`emulator -kill <pid> -sleep 20` watchdogs behind for up to 20 seconds; wait them out and check again.

The Android samples build as APKs, `modern_vulkan` and `android_video`, each with its manifest beside its source,
and run on a device or the emulator with `builder run`:

    builder run --platform=android --arch=x64 -Dforge=true -Dforge-validation=true modern_vulkan

The Forge practice samples are off unless `-Dforge-practice=true`, one program per file in `samples/forge-practice`,
named `practice_` and the file's stem with `_` for `-`. A new file there needs its line in `rndr.rules.cpp`.

## Tests

Catch2, single `rndr_test` binary, run a subset by tag:

    ./build/builder/windows-debug/bin/rndr_test.exe "[input]"

Tags in use: `[input]` `[window]` `[canvas]` `[mesh]` `[bitmap]` `[fps]` `[init]` `[forge]` `[forge-window]` `[audio]`
`[audio-device]` `[shader-compiler]` `[shader-bake]`. `[shader-compiler]` is `ShaderCompiler` alone and `[shader-bake]` the
bake tool's generator, both headless and without a GPU. They write their scratch shader files where `[forge]` writes its
own.

Catch2 aborts a test case by throwing and this binary has no exceptions, so `test/catch-no-exceptions.hpp`
replaces `SKIP` with one that records the same result and leaves by returning. It therefore only works in
the test case body - inside a helper or a lambda it returns from that, and no compiler will say so.
`REQUIRE` and `FAIL` keep the throw: too much of the suite asserts inside helpers that return a value, and
such a helper has nothing to return once the assertion fails. A failing assertion therefore ends the run
after reporting itself, and the cases after it do not run.

`[forge]` is headless and runs anywhere a Vulkan device exists. `[forge-window]` needs a window system
as well, opens an offscreen window and presents to it, and covers `Surface`, `SwapChain` and
`FrameContext`. Both skip rather than fail on a machine that cannot run them, so a run that found no
device looks like a run that passed - set `RNDR_TEST_REQUIRE_VULKAN=1` to make that a failure instead.

A Forge case builds its own context and device through `ForgeFixture` (`ForgeWindowFixture` in the windowed
file), skips through `IsForgeAvailable()` first, ends in a readback compared against a value worked out on
the CPU, and closes with `REQUIRE_NO_VALIDATION_ERROR` - `_AT_TEARDOWN` when it has to catch an object that
outlived the device. `ForgeTest::Unwrap` fails the case with the error code, so nothing checks `HasValue()`
by hand. Shaders are Slang source in a `constexpr const char*` beside the case, compiled through
`GetShaderCache()` so the per-section rerun does not recompile. A feature the machine may lack is probed and
skipped, never assumed. Catch2 re-runs the case body once per `SECTION`, so anything built above the
sections is built once per section.

`[audio]` is headless and deterministic: decoders and the mixer driven directly. `[audio-device]` opens the real
output endpoint and plays through it; it skips on a machine without one, and `RNDR_TEST_REQUIRE_AUDIO=1` makes that
a failure. Read [docs/audio.md](docs/audio.md) before touching `src/audio/` - the thread split and the clip-lifetime
rule are the whole design.

The web backend (`src/platform/web-*.cpp`) is not in `rndr_test`: `html5.h` needs a page, which Node does not have.
`web_platform_test` is a page of its own, run in headless Edge or Chrome, and exits 1 on a failed check:

    builder build web_platform_test --platform=web --build-dir=build/builder
    python test/web/run-web-platform-test.py build/builder/web-wasm64-debug/bin

`web_bake_test` runs the same way with `--page web_bake_test.html --scales 1`: it fills the buffers of
`test/shaders/bake-test.slang` from the structs `rndr_bake` generated and reads every field back from the GPU.
`web_canvas_test`, with `--page web_canvas_test.html --scales 1`, is the web Canvas: what it writes into buffers, textures
and render targets it reads back through `ReadAsync`. `builder run web_canvas_sample --platform=web` serves the
web Canvas sample, the renderers that exist on the web through a fly camera. On the web `RNDR_CORE_ASSETS_DIR` is
`/rndr-assets`, and a program reads only the files its module packs there with `PreloadAssets` in `rndr.rules.cpp`. Canvas is on by default for the web, and there `Rndr` links
`src/canvas/web/pre.js`, which builder does not relink for: touch a source after editing it.

To see the desktop Canvas without a screen, set `RNDR_SAMPLE_SCREENSHOT` to a PNG path and run `window_sample`: it draws
the scene offscreen, saves it there after 10 frames and exits, without ImGui. Screen captures of the GL window can come
back blank. Use the Release build, since the Debug one takes over a minute to load the sky and the helmet.

## Commits

`type(Scope): Sentence-case subject`, imperative, no trailing period — e.g.
`fix(Forge): Return descriptor sets to their pool`. Scopes are subsystems: `Forge`, `Canvas`, `Window`,
`builder`. A change to the tests alone is `test(Forge): Cover the bitmap upload path`; one that fixes what the
test found is `fix(Forge): ...` in its own commit.

Keep the body terse: a few lines on what changed and why, not a prose retelling of the diff. Do not cite
task or issue numbers — they go stale the moment the list they refer to is renumbered, and the commit has to
stand on its own. No `Co-Authored-By` or `Claude-Session` trailers.

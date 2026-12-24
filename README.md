# Render API in C++ #

## About ##

Rendering library that provides window and input management as well as a high-level API for GPU rendering. Currently, only __Windows__ platform and __OpenGL__ graphics API is supported.

Core features:

* __Canvas API__ High-level rendering abstraction with command-list based drawing, automatic shader reflection, and GPU resource management (shaders, textures, buffers, meshes, render targets). Shaders are written in Slang and cross-compiled to GLSL at runtime, so the backend only requires OpenGL 4.5.
* __Built-in Renderers__ PBR renderer with instanced batching, 2D shape renderer, bitmap text renderer, cubemap skybox renderer, and infinite grid renderer.
* __Input System__ Stack-based input context model with support for keyboard, mouse, gamepad, text input, combos, hold timers, and several local users with their own devices.
* __Audio__ WAV and OGG clips and streams fed while they play, a software mixer with volume, pan, pitch, looping and volume buses, played through WASAPI on Windows and AAudio on Android.
* __Window Management__ Native window creation and event handling.

## Building ##

rndr builds with [builder](https://github.com/praetorian555/builder) from `builder.json`, which pins every
dependency, and `rndr.rules.cpp`. Dependencies are downloaded once into builder's package cache.

	builder build --build-dir=build/builder -Dforge=true -Dforge-validation=true
	builder test --build-dir=build/builder -Dforge=true -Dforge-validation=true

`builder targets` lists what can be built, `builder options` the options and their values, and
`--platform=web` or `--platform=android` cross builds. `--sanitize=address` instruments the build with
AddressSanitizer. Runtime libraries rndr needs, such as Slang's, are copied next to the programs that use them.

The project has _.clang-format_ and _.clang-tidy_ files at its root for the tools of the same name.

## Build Configuration ##

Options are given to builder with `-D<name>=<true|false>`:

* __canvas__ The Canvas API, OpenGL 4.5 through WGL on Windows and WebGPU on the web. On by default there.
* __forge__ The Forge API, a lower level API on Vulkan. Default is off.
* __forge-validation__ The Vulkan validation layer in Forge. Needs the Vulkan SDK at run time on the desktop,
  and is packaged into the APK on Android. Default is off.
* __forge-vulkan-1-1__ Forge on Vulkan 1.1 and the extensions 1.2 and 1.3 promoted, for MoltenVK and older
  drivers. Default is off.
* __assimp__ Mesh and model loading through Assimp (`Forge::LoadMesh`, `Canvas::PbrRenderer::LoadModel`).
  Default is on, except on the web.
* __ktx__ KTX texture loading through KTX-Software; other formats still load through stb_image. Default is on,
  except on the web.
* __audio__ The audio system: `AudioClip`, `AudioSystem` and the WASAPI or AAudio device. On by default on
  Windows and Android, the platforms that have a device.
* __shared__ Build rndr and Opal as two shared libraries, `rndr.dll` and `Opal.dll`, or `librndr.so` and `libOpal.so`,
  instead of static ones, with the tests and samples linking them. Windows and Linux only, with a builder newer than
  0.11.0. Default is off.
* __tests__ The `rndr_test` program. Default is on, except on the web and Android.
* __samples__ The sample programs. Default is on.
* __forge-practice__ The Forge practice samples in `samples/forge-practice`, one program per exercise.
  Default is off.

## Documentation ##

* [Canvas API](docs/canvas.md) — High-level rendering API, GPU resources, and built-in renderers.
* [Input System](docs/input-system.md) — Stack-based input contexts, actions, bindings, and combos.
* [Audio](docs/audio.md) — Clips, streams, the mixer, buses, and the WASAPI and AAudio devices.
* [Hardware](docs/hardware.md) — Hardware and platform details.
* [Vulkan](docs/vulkan.md) — Vulkan backend notes.
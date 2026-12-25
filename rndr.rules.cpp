#include "builder/rules.hpp"

// rndr's build, with its options in builder.json. Sanitizers are builder's --sanitize=address. Targets are named
// with '_' where a file name has '-', since a target's name is a C++ identifier.

static bool RndrHasShaderCompiler(const Builder::Rules::ConfigurationInfo& c)
{
    // Slang ships no Android or web build, so there shaders are compiled on the host.
    return !c.platform.Is(Builder::Rules::Platform::Android) && !c.platform.Is(Builder::Rules::Platform::Web);
}

// The C++ mirror of a .slang file for a build with no shader compiler, written by rndr_bake: <stem>.baked.hpp on the
// module's include path and <stem>.baked.cpp compiled with it, in the namespace given. The depfile names every file the
// shader imports, and rndr_bake leaves an output it would not change alone, so restat rebuilds nothing after such an edit.
static void BakeShader(Builder::Rules::ModuleRules& m, std::string_view source, std::string_view namespace_name)
{
    const std::string_view file = source.substr(source.find_last_of('/') + 1);
    const std::string stem(file.substr(0, file.rfind('.')));
    m.Run("bake-" + stem, "rndr_bake")
        .Input(source)
        .Output(stem + ".baked.hpp", Builder::Rules::OutputKind::Header)
        .Output(stem + ".baked.cpp", Builder::Rules::OutputKind::Source)
        .Args({"{input}", "--namespace", namespace_name, "--output-dir", "{output_dir}", "--name", stem, "--depfile", "{depfile}"})
        .Depfile()
        .Restat();
}

// slangc's options for SPIR-V, which ShaderCompiler's session for SPIR-V matches (CreateSession in
// src/core/shader-compiler.cpp). Change one and the other follows; a [forge] case compares the two.
static std::vector<std::string> SlangcSpirvOptions(const Builder::Rules::TargetInfo& t)
{
    return {"-target", "spirv", "-profile", t.GetBool("forge-vulkan-1-1") ? "spirv_1_4" : "spirv_1_5", "-emit-spirv-directly",
            "-fvk-use-entrypoint-name", "-matrix-layout-row-major"};
}

// One entry point of a .slang file compiled to SPIR-V on the host, for Android, which has no Slang: <stem>.<entry point>.spv,
// packaged at the root of the APK's assets.
static void CompileSpirv(Builder::Rules::ModuleRules& m, const Builder::Rules::TargetInfo& t, std::string_view source,
                         std::string_view entry_point, std::string_view stage)
{
    const std::string_view file = source.substr(source.find_last_of('/') + 1);
    const std::string stem(file.substr(0, file.rfind('.')));
    Builder::Rules::StepRules& step = m.Run("spirv-" + stem + "-" + std::string(entry_point), "slang::Slangc")
                                          .Input(source)
                                          .Output(stem + "." + std::string(entry_point) + ".spv")
                                          .Args({"{input}"});
    for (const std::string& option : SlangcSpirvOptions(t))
    {
        step.Args({option});
    }
    step.Args({"-entry", entry_point, "-stage", stage, "-o", "{output}"});
}

// On the web RNDR_CORE_ASSETS_DIR names this directory of emscripten's in-memory file system, and a program packs the
// assets it reads into it with PreloadAssets. builder does not know the pack: a changed asset does not link again, and the
// .data file is not installed.
static constexpr const char* k_web_assets_dir = "/rndr-assets";

// Pack each file, relative to assets/, into the program's .data file at the same path under k_web_assets_dir. The flag and
// its value are one argument, since builder drops a repeated flag.
static void PreloadAssets(Builder::Rules::ModuleRules& m, std::initializer_list<std::string_view> files)
{
    for (const std::string_view file : files)
    {
        m.link_flags.push_back("--preload-file=" + BUILDER_HERE("assets") + "/" + std::string(file) + "@" + k_web_assets_dir + "/" +
                               std::string(file));
    }
}

// rndr_test: the suites the build has, with Catch2's macros replaced for a build without exceptions.
static void AddTestSuites(Builder::Rules::ModuleRules& m, const Builder::Rules::TargetInfo& t)
{
    const bool canvas = t.GetBool("canvas");
    const bool forge = t.GetBool("forge");
    const bool audio = t.GetBool("audio");
    const bool shader_compiler = RndrHasShaderCompiler(t);
    m.test_deps = {"Catch2", "RndrTestSupport"};
    m.test_sources.Add("test", {"base-test.cpp", "bitmap-test.cpp", "image-decode-test.cpp", "camera-test.cpp",
                                "frames-per-second-counter-test.cpp", "input-test.cpp", "window-test.cpp", "catch-no-exceptions.cpp"});
    if (canvas)
    {
        m.test_sources.Add("test/canvas", {"context-test.cpp", "buffer-test.cpp", "texture-test.cpp", "render-target-test.cpp",
                                           "shader-test.cpp", "mesh-test.cpp", "brush-test.cpp", "bitmap-test.cpp",
                                           "timestamp-query-test.cpp", "renderer-test.cpp"});
    }
    if ((canvas || forge) && shader_compiler)
    {
        m.test_sources.Add("test/shader-compiler-test.cpp");
        m.test_sources.Add("test/shader-bake-test.cpp");
    }
    if (forge)
    {
        m.test_sources.Add("test/forge", {"smoke-test.cpp", "window-test.cpp"});
        if (shader_compiler)
        {
            // The case that checks slangc and ShaderCompiler produce the same module, with the options CompileSpirv passes.
            m.DefineToolPath("RNDR_TEST_SLANGC", "slang::Slangc");
            std::string options;
            for (const std::string& option : SlangcSpirvOptions(t))
            {
                options += (options.empty() ? "" : " ") + option;
            }
            m.private_defines.push_back(Builder::Rules::DefineString("RNDR_TEST_SLANGC_OPTIONS", options));
        }
    }
    if (audio)
    {
        m.test_sources.Add("test/audio", {"audio-clip-test.cpp", "audio-mixer-test.cpp", "audio-stream-test.cpp", "audio-system-test.cpp"});
    }
}

// Every module starts strict, warnings as errors, with the few checks rndr turns back off: on GCC and Clang
// they fire on idioms used throughout, partially filled descriptors and i32 counts against Opal's u64 sizes.
// Vendored code opts out with Warnings::Off.
BUILDER_MODULE_DEFAULTS(m, t)
{
    m.warnings = Warnings::Strict;
    m.warnings_as_errors = true;
    if (t.toolchain.Is(Compiler::Msvc))
    {
        m.private_defines.push_back("UNICODE=1");
        m.private_compile_flags.push_back("/wd4201");
        return;
    }
    Append(m.private_compile_flags, {"-Wno-missing-field-initializers", "-Wno-sign-compare", "-Wno-sign-conversion"});
    if (t.toolchain.Is(Compiler::Clang))
    {
        Append(m.private_compile_flags, {"-Wno-gnu-anonymous-struct", "-Wno-nested-anon-types", "-Wno-dtor-name"});
    }
}

BUILDER_MODULE(Rndr, m, t)
{
    const bool windows = t.platform.Is(Platform::Windows);
    const bool web = t.platform.Is(Platform::Web);
    const bool canvas = t.GetBool("canvas");
    const bool forge = t.GetBool("forge");
    const bool audio = t.GetBool("audio");
    const bool shader_compiler = RndrHasShaderCompiler(t);
    if (canvas && !windows && !web)
    {
        m.Error("canvas needs Windows, where its context is WGL, or the web, where it is WebGPU");
    }

    if (t.GetBool("shared") && (web || t.platform.Is(Platform::Android)))
    {
        m.Error("shared needs Windows or Linux: the web has no shared libraries, and on Android an application's own library holds rndr");
    }

    m.cxx_standard = 20;
    m.export_macro = "RNDR_API";
    m.public_includes = {"include", "builder/include"};
    m.private_includes = {"src"};
    m.headers.AddDir("include", Recurse::Yes);
    m.public_deps = {"opal::Opal", "imgui::Imgui", "StbImage"};

    m.public_deps.push_back("RndrLog");
    m.sources.Add("src", {"time.cpp", "input-system.cpp", "input-source.cpp", "projection-camera.cpp", "file.cpp", "bitmap.cpp", "fly-camera.cpp",
                          "frames-per-second-counter.cpp", "trace.cpp", "projections.cpp", "application.cpp",
                          "platform-application.cpp", "pixel-format.cpp"});
    if ((canvas || forge) && shader_compiler)
    {
        m.public_deps.push_back("RndrShaderCompiler");
        // The shader cache hashes Slang's version into its keys.
        m.private_deps.push_back("slang::Slang");
    }
    if (canvas || forge)
    {
        m.sources.Add("src/core/shader-cache.cpp");
    }
    if (shader_compiler)
    {
        m.public_defines.push_back("RNDR_SHADER_COMPILER");
    }

    if (canvas)
    {
        // Shared by both: the render target and the mesh branch on RNDR_WEB, and the rest has nothing to branch on.
        m.sources.Add("src/canvas", {"render-target.cpp", "vertex-layout.cpp", "mesh.cpp", "texture-file.cpp", "bitmap.cpp", "draw-list.cpp",
                                     "shape-renderer.cpp", "grid-renderer.cpp", "bitmap-text-renderer.cpp", "cubemap-renderer.cpp",
                                     "pbr-renderer.cpp"});
        if (web)
        {
            // WebGPU.
            m.sources.Add("src/canvas/web",
                          {"device.cpp", "context.cpp", "buffer.cpp", "texture.cpp", "shader.cpp", "brush.cpp", "draw-list.cpp"});
            // Public: the Canvas headers include webgpu.h on the web, and every program that links Rndr needs the port.
            m.public_compile_flags.push_back("--use-port=emdawnwebgpu");
            // pre.js gets the device before main, holding main back with a run dependency, which the link otherwise
            // leaves out of the runtime.
            Append(m.link_flags, {"--use-port=emdawnwebgpu", "--pre-js", BUILDER_HERE("src/canvas/web/pre.js"),
                                  "-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$addRunDependency,$removeRunDependency"});
        }
        else
        {
            m.sources.Add("src/canvas", {"context.cpp", "buffer.cpp", "texture.cpp", "shader.cpp", "brush.cpp", "timestamp-query.cpp"});
            m.libs.push_back("opengl32.lib");
        }
        m.public_defines.push_back("RNDR_CANVAS");
        m.public_deps.push_back("StbTruetype");
    }

    if (audio)
    {
        m.sources.Add("src/audio", {"audio-clip.cpp", "audio-decoders.cpp", "audio-mixer.cpp", "audio-device.cpp", "audio-system.cpp"});
        m.public_defines.push_back("RNDR_AUDIO");
        m.public_deps.push_back("StbVorbis");
        if (windows)
        {
            // WASAPI through COM, and the audio thread registers with MMCSS.
            m.sources.Add("src/platform/windows-audio-device.cpp");
            Append(m.libs, {"Ole32.lib", "Avrt.lib"});
        }
        else if (t.platform.Is(Platform::Android))
        {
            m.sources.Add("src/platform/android-audio-device.cpp");
            m.libs.push_back("aaudio");
        }
    }

    if (windows)
    {
        m.sources.Add({"src/platform/windows-application.cpp", "src/platform/windows-gamepad.cpp", "src/platform/windows-window.cpp",
                       "src/imgui-system.cpp"});
        // glad is only reached from Canvas and the Win32 platform layer.
        m.public_deps.push_back("Glad");
        Append(m.libs, {"User32.lib", "Shcore.lib", "Xinput.lib"});
    }
    else if (t.platform.Is(Platform::Linux))
    {
        m.sources.Add("src/platform", {"linux-application.cpp", "linux-window.cpp"});
        m.private_deps.push_back("Xcb");
    }
    else if (t.platform.Is(Platform::Web))
    {
        m.sources.Add("src/platform", {"web-application.cpp", "web-window.cpp"});
        // The built-in shaders, baked for the web Canvas, which has no shader compiler.
        BakeShader(m, "assets/shaders/bitmap-text-render.slang", "Rndr::Canvas::Baked::BitmapTextRender");
        BakeShader(m, "assets/shaders/canvas-pbr.slang", "Rndr::Canvas::Baked::CanvasPbr");
        BakeShader(m, "assets/shaders/canvas-grid.slang", "Rndr::Canvas::Baked::CanvasGrid");
        BakeShader(m, "assets/shaders/canvas-shape.slang", "Rndr::Canvas::Baked::CanvasShape");
        BakeShader(m, "assets/shaders/canvas-cubemap.slang", "Rndr::Canvas::Baked::CanvasCubemap");
        // The web Canvas's own, for blits and mip levels, which WebGPU has no command for.
        BakeShader(m, "assets/shaders/canvas-blit.slang", "Rndr::Canvas::Baked::CanvasBlit");
    }
    else if (t.platform.Is(Platform::Android))
    {
        m.sources.Add("src/platform", {"android-application.cpp", "android-window.cpp", "android-jni.cpp"});
        // RndrActivity, which every APK that reaches rndr starts.
        m.java_sources.AddDir("src/platform/java", Recurse::Yes);
        m.public_deps.push_back("NativeAppGlue");
        // libnativewindow for the part of ANativeWindow libandroid does not export, ANativeWindow_setFrameRate.
        Append(m.libs, {"android", "nativewindow", "log"});
        // The minimum API is 29 and a few calls are newer; weak, they leave the library loadable where a guard skips them.
        m.private_defines.push_back("__ANDROID_UNAVAILABLE_SYMBOLS_ARE_WEAK__");
    }

    if (forge)
    {
        m.sources.Add("src/forge", {"graphics-context.cpp", "device.cpp", "physical-device.cpp", "swap-chain.cpp", "texture.cpp",
                                    "video.cpp", "buffer.cpp", "memory-info.cpp", "synchronization.cpp", "command-buffer.cpp",
                                    "render-pass.cpp", "synchronization2.cpp", "transfer.cpp", "debug.cpp", "query.cpp",
                                    "gpu-profiler.cpp", "frame-context.cpp", "descriptor-set.cpp", "shader.cpp", "mesh.cpp", "pipeline.cpp"});
        m.sources.Add("src", {"volk-implementation.cpp", "vma-implementation.cpp"});
        // The Vulkan headers and volk leak through Forge's public headers; VMA and SPIRV-Reflect do not.
        Append(m.public_deps, {"vulkan-headers::VulkanHeaders", "volk::Volk"});
        Append(m.private_deps, {"vma::Vma", "spirv-reflect::SpirvReflect"});
        Append(m.public_defines, {"RNDR_FORGE", "VK_NO_PROTOTYPES"});
        m.public_defines.push_back(windows                            ? "VK_USE_PLATFORM_WIN32_KHR"
                                   : t.platform.Is(Platform::Android) ? "VK_USE_PLATFORM_ANDROID_KHR"
                                                                      : "VK_USE_PLATFORM_XCB_KHR");
        // Public: whether the layer is there decides what a caller sees.
        if (t.GetBool("forge-validation"))
        {
            m.public_defines.push_back("RNDR_FORGE_VALIDATION");
            // The desktop's comes with the Vulkan SDK; an APK carries its own.
            if (t.platform.Is(Platform::Android))
            {
                m.private_deps.push_back("vulkan-validation-layers::ValidationLayer");
            }
        }
        // Public: it changes the SPIR-V ShaderCompiler emits and what Forge::k_vulkan_api_version says.
        if (t.GetBool("forge-vulkan-1-1"))
        {
            m.public_defines.push_back("RNDR_FORGE_VULKAN_1_1");
        }
    }

    if (t.GetBool("assimp"))
    {
        m.private_deps.push_back("assimp::Assimp");
        m.private_defines.push_back("RNDR_ASSIMP");
    }
    if (t.GetBool("ktx"))
    {
        m.private_deps.push_back("ktx::Ktx");
        m.private_defines.push_back("RNDR_KTX");
    }

    // The version builder.json gives.
    const std::string version(t.GetPackageVersion());
    Version parsed;
    if (!Parse(version, parsed))
    {
        m.Error("builder.json gives rndr no version");
    }
    m.public_defines.push_back("RNDR_VERSION_MAJOR=" + std::to_string(parsed.major));
    m.public_defines.push_back("RNDR_VERSION_MINOR=" + std::to_string(parsed.minor));
    m.public_defines.push_back("RNDR_VERSION_PATCH=" + std::to_string(parsed.patch));
    m.public_defines.push_back(DefineString("RNDR_VERSION_STRING", version));
    m.public_defines.push_back(DefineString("RNDR_VERSION_FULL", version));
    m.public_defines.push_back(DefineString("RNDR_CORE_ASSETS_DIR", web ? std::string(k_web_assets_dir) : BUILDER_HERE("assets")));

    if (!t.GetBool("shared"))
    {
        AddTestSuites(m, t);
    }
}

// The log, and the shader compiler with the bake's generator, apart from Rndr so that rndr_bake links them without it:
// the host configuration of a web build then builds none of Canvas, OpenGL or audio. Rndr has them as dependencies,
// so for everything else they are part of it.
BUILDER_MODULE(RndrLog, m, t)
{
    m.cxx_standard = 20;
    m.public_includes = {"include", "builder/include"};
    m.public_deps = {"opal::Opal"};
    m.export_macro = "RNDR_LOG_API";
    m.sources.Add("src/log.cpp");
}

BUILDER_MODULE(RndrShaderCompiler, m, t)
{
    m.export_macro = "RNDR_SHADER_COMPILER_API";
    m.public_deps = {"RndrLog"};
    m.private_deps = {"slang::Slang"};
    m.sources.Add("src/core", {"shader-compiler.cpp", "shader-bake.cpp"});
    // Public: it changes the SPIR-V the compiler emits, which its header's k_spirv_profile says.
    if (t.GetBool("forge-vulkan-1-1"))
    {
        m.public_defines.push_back("RNDR_FORGE_VULKAN_1_1");
    }
}

// rndr_bake, the host tool that bakes shaders.
BUILDER_MODULE(RndrBake, m, t)
{
    m.sources.Add("tools/bake/main.cpp");
    m.private_deps = {"RndrShaderCompiler"};
}

// test/shaders/bake-test.slang, baked; its cases use the generated structs and slots, so a layout that does not hold
// fails their compile.
BUILDER_MODULE(BakeTest, m, t)
{
    m.public_deps = {"Rndr"};
    BakeShader(m, "test/shaders/bake-test.slang", "Rndr::Test::Baked::BakeTest");
    m.test_deps = {"Catch2", "RndrTestSupport"};
    m.test_sources.Add("test/bake-test.cpp");
}

BUILDER_MODULE(RndrSharedSuite, m, t)
{
    m.private_deps = {"Rndr"};
    m.private_defines = {"RNDR_TEST_SHARED"};
    AddTestSuites(m, t);
    if (t.platform.Is(Platform::Windows))
    {
        m.libs.push_back("User32.lib");
    }
    if (t.GetBool("forge"))
    {
        m.test_sources.Add("test/forge/volk-implementation.cpp");
    }
}

BUILDER_MODULE(Glad, m, t)
{
    m.export_macro = "RNDR_GLAD_API";
    m.public_defines = {"GLAPI=RNDR_GLAD_API extern"};
    m.public_system_includes = {"extern/glad/include"};
    m.sources.Add("extern/glad/src/glad.c");
    m.sources.Add("extern/glad/src/glad_wgl.c");
    m.warnings = Warnings::Off;
}

BUILDER_MODULE(StbImage, m, t)
{
    m.export_macro = "RNDR_STB_IMAGE_API";
    m.public_defines = {"STBIDEF=RNDR_STB_IMAGE_API extern"};
    m.public_system_includes = {"extern/stb_image/include"};
    m.sources.Add("extern/stb_image/src/stb_image.cpp");
    m.warnings = Warnings::Off;
}

BUILDER_MODULE(StbVorbis, m, t)
{
    m.public_system_includes = {"extern/stb_vorbis/include"};
    m.sources.Add("extern/stb_vorbis/src/stb_vorbis.cpp");
    m.warnings = Warnings::Off;
}

// Included by the public bitmap-text-renderer.hpp.
BUILDER_MODULE(StbTruetype, m, t)
{
    m.public_includes = {"samples/extern/stb_truetype/include"};
    m.sources.Add("samples/extern/stb_truetype/src/stb_truetype.cpp");
    m.warnings = Warnings::Off;
}

// The NDK's glue between NativeActivity and a native thread, shipped as source. It defines ANativeActivity_onCreate,
// which nothing in the library refers to, so the shared library a NativeActivity loads keeps the symbol; a program run
// from a shell, such as rndr_test, leaves the glue and its android_main out.
BUILDER_MODULE(NativeAppGlue, m, t)
{
    const std::string glue = t.android_ndk + "/sources/android/native_app_glue";
    // Public: an application's android_main is handed an android_app and reads it through this header.
    m.public_system_includes = {glue};
    m.sources.Add(glue + "/android_native_app_glue.c");
    if (t.kind == TargetKind::SharedLibrary)
    {
        m.link_flags = {"-uANativeActivity_onCreate"};
    }
    Append(m.libs, {"android", "log"});
    m.warnings = Warnings::Off;
}

// The X11 windowing stack the Linux platform layer wraps: raw XCB, and libxkbcommon for keyboard
// translation. Their headers are in the system's include directory.
BUILDER_EXTERNAL(Xcb, e, t)
{
    e.libs = {"xcb", "xcb-randr", "xcb-xfixes", "xcb-xkb", "xkbcommon", "xkbcommon-x11"};
}

// Catch2's amalgamation, vendored. It leaves Catch::throw_exception to test/catch-no-exceptions.cpp,
// which a build without exceptions needs.
BUILDER_MODULE(Catch2, m, t)
{
    m.public_system_includes = {"extern/catch2/include", "extern/catch2/include/catch2"};
    m.public_defines = {"CATCH_CONFIG_DISABLE_EXCEPTIONS_CUSTOM_HANDLER"};
    m.sources.Add("extern/catch2/src/catch_amalgamated.cpp");
    m.warnings = Warnings::Off;
}

// The Catch2 macro replacements every suite includes, and what the window tests need on Linux: the
// clipboard cases talk to the X server as a second client, from a thread.
BUILDER_MODULE(RndrTestSupport, m, t)
{
    m.public_includes = {"test"};
    if (t.platform.Is(Platform::Linux))
    {
        m.public_deps = {"Xcb"};
        m.libs = {"pthread"};
    }
}

BUILDER_MODULE(SamplesShared, m, t)
{
    m.public_includes = {"samples/shared"};
    m.sources.Add("samples/shared/example-controller.cpp");
    m.public_deps = {"Rndr", "opal::Opal"};
    m.public_defines = {"RNDR_SAMPLES_SHADERS_DIR=\"" + BUILDER_HERE("samples/shared/shaders") + "\""};
}

BUILDER_MODULE(WindowSample, m, t)
{
    m.sources.Add("samples/window/window-sample.cpp");
    m.private_deps = {"SamplesShared", "imgui::Imgui"};
}

BUILDER_MODULE(TextRenderingSample, m, t)
{
    m.sources.Add("samples/text-rendering/text-rendering-sample.cpp");
    m.private_deps = {"SamplesShared", "imgui::Imgui"};
}

// On Android, a NativeActivity's library with the model and its shaders, compiled on the host, as assets.
BUILDER_MODULE(ModernVulkanSample, m, t)
{
    m.sources.Add("samples/modern-vulkan/modern-vulkan.cpp");
    m.private_deps = {"SamplesShared", "imgui::Imgui"};
    if (t.platform.Is(Platform::Android))
    {
        m.assets = {"assets/sample-models/Suzanne/glTF"};
        CompileSpirv(m, t, "assets/shaders/modern-vulkan.slang", "main_vertex", "vertex");
        CompileSpirv(m, t, "assets/shaders/modern-vulkan.slang", "main_fragment", "fragment");
    }
}

// Frames in Android hardware buffers, a test card and a clip MediaCodec decodes, drawn through a sampler YCbCr conversion.
BUILDER_MODULE(AndroidVideoSample, m, t)
{
    m.sources.Add("samples/android-video/android-video.cpp");
    m.private_deps = {"SamplesShared"};
    Append(m.libs, {"mediandk", "nativewindow"});
    CompileSpirv(m, t, "samples/android-video/android-video.slang", "main_vertex", "vertex");
    CompileSpirv(m, t, "samples/android-video/android-video.slang", "main_fragment", "fragment");
}

BUILDER_MODULE(VideoFrameSample, m, t)
{
    m.sources.Add("samples/video-frame/video-frame.cpp");
    m.private_deps = {"SamplesShared"};
}

BUILDER_MODULE(AudioSample, m, t)
{
    m.sources.Add("samples/audio/audio-sample.cpp");
    m.private_deps = {"SamplesShared"};
}

// One Forge practice sample, the file its target is named for: practice_01_array_squarer builds
// samples/forge-practice/01-array-squarer.cpp. RNDR_PRACTICE_DIR is where a sample keeps its Slang files.
BUILDER_MODULE(ForgePractice, m, t)
{
    std::string stem = t.name.substr(std::string_view("practice_").size());
    for (char& c : stem)
    {
        c = c == '_' ? '-' : c;
    }
    m.sources.Add("samples/forge-practice/" + stem + ".cpp");
    m.private_deps = {"SamplesShared", "imgui::Imgui"};
    m.private_defines.push_back(DefineString("RNDR_PRACTICE_DIR", BUILDER_HERE("samples/forge-practice")));
}

// WebGPU's C API comes from emscripten's emdawnwebgpu port, as for WebWindowSample.
BUILDER_MODULE(WebBakeTest, m, t)
{
    m.sources.Add("test/web/web-bake-test.cpp");
    m.private_deps = {"BakeTest"};
    m.private_compile_flags = {"--use-port=emdawnwebgpu"};
    m.link_flags = {"--use-port=emdawnwebgpu"};
}

// The web Canvas against values worked out on the CPU, on a real GPU. Rndr brings the WebGPU port, and the cases draw
// with a shader of their own, baked as the built-in ones are.
BUILDER_MODULE(WebCanvasTest, m, t)
{
    m.sources.Add("test/web/web-canvas-test.cpp");
    m.private_deps = {"Rndr"};
    BakeShader(m, "test/shaders/web-canvas-test.slang", "Rndr::Test::Baked::WebCanvasTest");
    BakeShader(m, "test/shaders/web-canvas-compute.slang", "Rndr::Test::Baked::WebCanvasCompute");
    PreloadAssets(m, {"OpenSans.ttf"});
}

BUILDER_MODULE(WebPlatformTest, m, t)
{
    m.sources.Add("test/web/web-platform-test.cpp");
    m.private_deps = {"Rndr"};
}

// WebGPU's C API comes from emscripten's emdawnwebgpu port, which the first compile fetches into the emsdk's cache.
BUILDER_MODULE(WebWindowSample, m, t)
{
    m.sources.Add("samples/web-window/web-window-sample.cpp");
    m.private_deps = {"Rndr"};
    m.private_compile_flags = {"--use-port=emdawnwebgpu"};
    m.link_flags = {"--use-port=emdawnwebgpu"};
}

// Canvas in a browser through the renderers. Rndr brings the WebGPU port.
BUILDER_MODULE(WebCanvasSample, m, t)
{
    m.sources.Add("samples/web-canvas/web-canvas-sample.cpp");
    m.private_deps = {"Rndr"};
    PreloadAssets(m, {"OpenSans.ttf", "Panorama_Sky_04-512x512.png", "default-texture.png"});
}

static void LinkSharedRndr(Builder::Rules::TargetRules& t, const Builder::Rules::ConfigurationInfo& c)
{
    if (c.GetBool("shared"))
    {
        t.shared_libraries = {"rndr"};
    }
}

BUILDER_TARGET(rndr, t, c)
{
    t.kind = TargetKind::StaticLibrary;
    t.modules = {"Rndr"};
    if (c.GetBool("shared"))
    {
        t.kind = TargetKind::SharedLibrary;
        t.shared_libraries = {"opal::Opal"};
    }
}

// Built wherever a shader compiler runs, which is where its steps run: for the host itself, or in the host
// configuration a web build adds.
BUILDER_TARGET(rndr_bake, t, c)
{
    t.modules = {"RndrBake"};
    t.enabled = RndrHasShaderCompiler(c);
}

BUILDER_TARGET(rndr_test, t, c)
{
    t.kind = TargetKind::Test;
    t.modules = {c.GetBool("shared") ? "RndrSharedSuite" : "Rndr"};
    LinkSharedRndr(t, c);
    if (RndrHasShaderCompiler(c))
    {
        t.modules.push_back("BakeTest");
    }
    t.test_framework = TestFramework::Catch2;
    t.enabled = c.GetBool("tests");
}

// The Canvas samples draw with the renderers and ImGui, which the web Canvas does not have yet.
BUILDER_TARGET(window_sample, t, c)
{
    t.modules = {"WindowSample"};
    LinkSharedRndr(t, c);
    t.enabled = c.GetBool("samples") && c.GetBool("canvas") && !c.platform.Is(Platform::Web);
}

BUILDER_TARGET(text_rendering_sample, t, c)
{
    t.modules = {"TextRenderingSample"};
    LinkSharedRndr(t, c);
    t.enabled = c.GetBool("samples") && c.GetBool("canvas") && !c.platform.Is(Platform::Web);
}

BUILDER_TARGET(modern_vulkan, t, c)
{
    t.modules = {"ModernVulkanSample"};
    if (c.platform.Is(Platform::Android))
    {
        t.kind = TargetKind::SharedLibrary;
        t.android = {"dev.rndr.modernvulkan", "samples/modern-vulkan/AndroidManifest.xml", 1, "1.0"};
    }
    LinkSharedRndr(t, c);
    t.enabled = c.GetBool("samples") && c.GetBool("forge");
}

BUILDER_TARGET(android_video, t, c)
{
    t.modules = {"AndroidVideoSample"};
    t.kind = TargetKind::SharedLibrary;
    t.android = {"dev.rndr.androidvideo", "samples/android-video/AndroidManifest.xml", 1, "1.0"};
    t.enabled = c.GetBool("samples") && c.GetBool("forge") && c.platform.Is(Platform::Android);
}

BUILDER_TARGET(video_frame, t, c)
{
    t.modules = {"VideoFrameSample"};
    LinkSharedRndr(t, c);
    t.enabled = c.GetBool("samples") && c.GetBool("forge") && !c.platform.Is(Platform::Android);
}

BUILDER_TARGET(audio_sample, t, c)
{
    t.modules = {"AudioSample"};
    LinkSharedRndr(t, c);
    t.enabled = c.GetBool("samples") && c.GetBool("audio");
}

// The Forge practice samples, exercises that are work in progress by design: off unless forge-practice asks for them,
// and desktop only. A new file in samples/forge-practice needs a line here.
#define RNDR_PRACTICE_SAMPLE(stem)                                                                                      \
    BUILDER_TARGET(practice_##stem, t, c)                                                                               \
    {                                                                                                                   \
        t.modules = {"ForgePractice"};                                                                                  \
        LinkSharedRndr(t, c);                                                                                           \
        t.enabled = c.GetBool("samples") && c.GetBool("forge") && c.GetBool("forge-practice") &&                        \
                    !c.platform.Is(Platform::Android) && !c.platform.Is(Platform::Web);                                 \
    }

RNDR_PRACTICE_SAMPLE(01_array_squarer)
RNDR_PRACTICE_SAMPLE(02_histogram_scan)
RNDR_PRACTICE_SAMPLE(03_mandelbrot)
RNDR_PRACTICE_SAMPLE(04_triangle)
RNDR_PRACTICE_SAMPLE(05_sprite_grid)
RNDR_PRACTICE_SAMPLE(06_split_screen)
RNDR_PRACTICE_SAMPLE(07_hdr_bloom)
RNDR_PRACTICE_SAMPLE(08_msaa)
RNDR_PRACTICE_SAMPLE(09_shadows)
RNDR_PRACTICE_SAMPLE(10_stencil_outline)
RNDR_PRACTICE_SAMPLE(11_deferred)
RNDR_PRACTICE_SAMPLE(12_particles)
RNDR_PRACTICE_SAMPLE(13_frustum_culling)
RNDR_PRACTICE_SAMPLE(14_hiz_culling)
RNDR_PRACTICE_SAMPLE(15_meshlets)
RNDR_PRACTICE_SAMPLE(16_visibility_buffer)
RNDR_PRACTICE_SAMPLE(s1_tessellated_terrain)
RNDR_PRACTICE_SAMPLE(s2_normals_visualizer)
RNDR_PRACTICE_SAMPLE(s3_half_kernel)

// The web backend in a browser, which rndr_test cannot cover since html5.h does not run under Node:
// test/web/run-web-platform-test.py runs the page in a headless browser.
BUILDER_TARGET(web_platform_test, t, c)
{
    t.modules = {"WebPlatformTest"};
    t.web.page = "test/web/web-platform-test.html";
    t.enabled = c.platform.Is(Platform::Web);
}

// What the bake generates, read back from a GPU: test/web/run-web-platform-test.py --page web_bake_test.html runs it.
BUILDER_TARGET(web_bake_test, t, c)
{
    t.modules = {"WebBakeTest"};
    t.web.page = "test/web/web-bake-test.html";
    t.enabled = c.platform.Is(Platform::Web);
}

// The web Canvas, read back from a GPU: test/web/run-web-platform-test.py --page web_canvas_test.html runs it.
BUILDER_TARGET(web_canvas_test, t, c)
{
    t.modules = {"WebCanvasTest"};
    t.web.page = "test/web/web-canvas-test.html";
    t.enabled = c.platform.Is(Platform::Web) && c.GetBool("canvas");
}

BUILDER_TARGET(web_window_sample, t, c)
{
    t.modules = {"WebWindowSample"};
    t.web.page = "samples/web-window/index.html";
    t.enabled = c.GetBool("samples") && c.platform.Is(Platform::Web);
}

BUILDER_TARGET(web_canvas_sample, t, c)
{
    t.modules = {"WebCanvasSample"};
    t.web.page = "samples/web-canvas/index.html";
    t.enabled = c.GetBool("samples") && c.GetBool("canvas") && c.platform.Is(Platform::Web);
}

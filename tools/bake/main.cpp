// rndr_bake: compiles a .slang file to WGSL and writes the C++ that mirrors it, for a build without a shader compiler.
//
//     rndr_bake <source.slang> --namespace <Ns::Name> --output-dir <dir> --name <stem> [--depfile <path>]
//
// Writes <dir>/<stem>.baked.hpp and <dir>/<stem>.baked.cpp, and leaves either untouched when its text would not
// change, so that a build step declared with restat rebuilds nothing after an edit that changes no output. The depfile
// lists every file the module read, imports included, in Makefile syntax. Errors go to the log and the exit code is 1.

#include <cstdio>
#include <string>
#include <string_view>

#include "opal/file-system.h"
#include "opal/paths.h"

#include "rndr/core/shader-bake.hpp"
#include "rndr/core/shader-compiler.hpp"
#include "rndr/log.hpp"

namespace
{

struct Arguments
{
    Opal::StringUtf8 source;
    Opal::StringUtf8 namespace_name;
    Opal::StringUtf8 output_dir;
    Opal::StringUtf8 name;
    Opal::StringUtf8 depfile;
};

bool ParseArguments(int argc, char** argv, Arguments& out)
{
    for (int i = 1; i < argc; ++i)
    {
        const std::string_view argument = argv[i];
        Opal::StringUtf8* value = nullptr;
        if (argument == "--namespace")
        {
            value = &out.namespace_name;
        }
        else if (argument == "--output-dir")
        {
            value = &out.output_dir;
        }
        else if (argument == "--name")
        {
            value = &out.name;
        }
        else if (argument == "--depfile")
        {
            value = &out.depfile;
        }
        else if (argument.starts_with("--") || !out.source.IsEmpty())
        {
            RNDR_LOG_ERROR("rndr_bake: unexpected argument '{}'", argv[i]);
            return false;
        }
        else
        {
            RNDR_LOG_IF_FAILED(out.source.Assign(argv[i]));
            continue;
        }
        if (i + 1 >= argc)
        {
            RNDR_LOG_ERROR("rndr_bake: {} needs a value", argv[i]);
            return false;
        }
        if (value->Assign(argv[++i]) != Opal::ErrorCode::Success)
        {
            RNDR_LOG_ERROR("rndr_bake: out of memory reading the arguments");
            return false;
        }
    }
    if (out.source.IsEmpty() || out.namespace_name.IsEmpty() || out.output_dir.IsEmpty() || out.name.IsEmpty())
    {
        RNDR_LOG_ERROR("usage: rndr_bake <source.slang> --namespace <Ns::Name> --output-dir <dir> --name <stem> [--depfile <path>]");
        return false;
    }
    return true;
}

/** Write the file unless it already holds exactly this text, which keeps its time stamp for restat. */
bool WriteIfChanged(const Opal::StringUtf8& path, const Opal::StringUtf8& text)
{
    if (Opal::Exists(path))
    {
        Opal::Expected<Opal::StringUtf8, Opal::ErrorCode> existing = Opal::ReadFileAsString(path);
        if (existing.HasValue() && existing.GetValue() == text)
        {
            return true;
        }
    }
    if (Opal::WriteStringToFile(path, text) != Opal::ErrorCode::Success)
    {
        RNDR_LOG_ERROR("rndr_bake: failed to write {}", *path);
        return false;
    }
    return true;
}

/** A path as a Makefile depfile names it: forward slashes, and spaces escaped. */
std::string DepfilePath(const Opal::StringUtf8& path)
{
    std::string out;
    for (const char c : std::string_view(path.GetData(), path.GetSize()))
    {
        if (c == '\\')
        {
            out += '/';
        }
        else if (c == ' ' || c == '#')
        {
            out += '\\';
            out += c;
        }
        else
        {
            out += c;
        }
    }
    return out;
}

Opal::StringUtf8 Joined(const Opal::StringUtf8& directory, const Opal::StringUtf8& name, const char* suffix)
{
    Opal::StringUtf8 file_name = name.Clone().GetValue();
    RNDR_LOG_IF_FAILED(file_name.Append(suffix));
    return Opal::Paths::Combine(*directory, *file_name).GetValue();
}

int Bake(const Arguments& arguments)
{
    using namespace Rndr;

    ShaderCompiler compiler;
    if (compiler.LoadModuleFromFile(arguments.source, ShaderOutputFormat::Wgsl) != ErrorCode::Success)
    {
        return 1;
    }
    Opal::Expected<CompileResult, ErrorCode> module = compiler.CompileModule();
    Opal::Expected<Opal::DynamicArray<EntryPointInfo>, ErrorCode> entry_points = compiler.DiscoverEntryPoints();
    Opal::Expected<Opal::DynamicArray<ShaderConstant>, ErrorCode> constants = compiler.DiscoverConstants();
    Opal::Expected<Opal::DynamicArray<Opal::StringUtf8>, ErrorCode> dependencies = compiler.GetDependencies();
    if (!module.HasValue() || !entry_points.HasValue() || !constants.HasValue() || !dependencies.HasValue())
    {
        return 1;
    }

    ShaderBakeOptions options;
    options.namespace_name = arguments.namespace_name.Clone().GetValue();
    options.header_include = arguments.name.Clone().GetValue();
    RNDR_LOG_IF_FAILED(options.header_include.Append(".baked.hpp"));
    options.source_path = arguments.source.Clone().GetValue();
    Opal::Expected<ShaderBakeOutput, ErrorCode> output =
        GenerateBakedShader(module.GetValue(), entry_points.GetValue(), constants.GetValue(), options);
    if (!output.HasValue())
    {
        return 1;
    }

    const Opal::StringUtf8 header_path = Joined(arguments.output_dir, arguments.name, ".baked.hpp");
    const Opal::StringUtf8 source_path = Joined(arguments.output_dir, arguments.name, ".baked.cpp");
    if (!WriteIfChanged(header_path, output.GetValue().header) || !WriteIfChanged(source_path, output.GetValue().source))
    {
        return 1;
    }

    if (!arguments.depfile.IsEmpty())
    {
        // One target: the header, the step's first output. Ninja reads only one from a depfile.
        std::string text = DepfilePath(header_path) + ":";
        for (const Opal::StringUtf8& dependency : dependencies.GetValue())
        {
            text += " \\\n  " + DepfilePath(dependency);
        }
        text += "\n";
        if (Opal::WriteStringToFile(arguments.depfile, Opal::StringViewUtf8(text.c_str(), text.size())) != Opal::ErrorCode::Success)
        {
            RNDR_LOG_ERROR("rndr_bake: failed to write {}", *arguments.depfile);
            return 1;
        }
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv)
{
    // Errors only: a bake that succeeds prints nothing, as a compiler does.
    Opal::Logger& logger = Opal::GetLogger();
    if (!logger.IsCategoryRegistered("Rndr"))
    {
        RNDR_LOG_IF_FAILED(logger.RegisterCategory("Rndr", Opal::LogLevel::Warning));
    }

    Arguments arguments;
    if (!ParseArguments(argc, argv, arguments))
    {
        return 1;
    }
    const int result = Bake(arguments);
    logger.Flush();
    return result;
}

#pragma once

#include "opal/container/dynamic-array.h"
#include "opal/container/expected.h"
#include "opal/container/string.h"

#include "rndr/core/shader-compiler.hpp"
#include "rndr/error-codes.hpp"

namespace Rndr
{

/** What the bake tool names and places, which the compiled module does not say. */
struct ShaderBakeOptions
{
    /** The namespace the generated code goes in, such as `Rndr::Canvas::Baked::CanvasPbr`. */
    Opal::StringUtf8 namespace_name;

    /** How the generated source includes the generated header, such as `canvas-pbr.baked.hpp`. */
    Opal::StringUtf8 header_include;

    /** The `.slang` file the module came from. Its file name goes in a comment, and the whole path in messages. */
    Opal::StringUtf8 source_path;
};

/** The text of the two files a bake writes. */
struct ShaderBakeOutput
{
    /** The structs, slots and constants, for any file that uses the shader. */
    Opal::StringUtf8 header;

    /** The code and binding table, as one BakedShader named k_shader. */
    Opal::StringUtf8 source;
};

/**
 * Generate the C++ that mirrors a module compiled by ShaderCompiler::CompileModule, for the bake tool.
 *
 * The header has a struct for each buffer's type, the bare globals' as `Globals`, with every gap filled by a padding
 * field and a static_assert on its size and on every field's offset. Each buffer, texture and sampler gets a slot
 * holding its binding, named `k_` and its name in snake case. The vertex inputs and the module's scalar static consts
 * become constants. The source holds a BakedShader with the code, the entry points and the binding table.
 *
 * The text depends on nothing but the arguments, so a rebake of an unchanged shader writes the same bytes.
 *
 * What the CPU cannot mirror without guessing is refused: a bool, a matrix other than float4x4, an array whose stride
 * is not its element's size, a struct whose size or field offsets differ where it is used twice, and a resource with
 * no layout this knows. Each refusal is logged with the file, line and field, and all of them are, not only the first.
 *
 * @return The two files, ErrorCode::ShaderCompilationError when something was refused, ErrorCode::InvalidArgument
 *         when the options name no namespace or header, or ErrorCode::OutOfMemory.
 */
[[nodiscard]] Opal::Expected<ShaderBakeOutput, ErrorCode> GenerateBakedShader(const CompileResult& module,
                                                                              const Opal::DynamicArray<EntryPointInfo>& entry_points,
                                                                              const Opal::DynamicArray<ShaderConstant>& constants,
                                                                              const ShaderBakeOptions& options);

}  // namespace Rndr

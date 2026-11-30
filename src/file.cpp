#include "rndr/file.hpp"

#include <climits>

#include "stb_image/stb_image.h"
#include "stb_image/stb_image_write.h"

#if RNDR_FORGE && defined(RNDR_KTX)
#include "ktx.h"
#include "ktxvulkan.h"
#endif

#include "opal/file-system.h"
#include "opal/paths.h"

#include "rndr/log.hpp"

namespace
{

FILE* OpenFile(const char* file_path, const char* mode)
{
#if RNDR_WINDOWS
    FILE* file = nullptr;
    fopen_s(&file, file_path, mode);
    return file;
#else
    return fopen(file_path, mode);
#endif
}

Opal::StringViewUtf8 SubView(Opal::StringViewUtf8 view, Rndr::u64 start, Rndr::u64 count)
{
    return Opal::StringViewUtf8(view.GetData() + start, count);
}

}  // namespace

Rndr::FileHandler::FileHandler(const char* file_path, const char* mode)
{
    m_file_handle = OpenFile(file_path, mode);
}

Rndr::FileHandler::~FileHandler()
{
    if (m_file_handle != 0)
    {
        fclose(m_file_handle);
    }
}

bool Rndr::FileHandler::IsValid() const
{
    return m_file_handle != 0;
}

bool Rndr::FileHandler::IsEOF() const
{
    return feof(m_file_handle) != 0;
}

bool Rndr::FileHandler::Read(void* buffer, size_t element_size, size_t element_count)
{
    const size_t read_elements = fread(buffer, element_size, element_count, m_file_handle);
    RNDR_ASSERT(read_elements == element_count, "Expected to read element_count elements!");
    return read_elements == element_count;
}

bool Rndr::FileHandler::Write(const void* buffer, size_t element_size, size_t element_count)
{
    const size_t written_elements = fwrite(buffer, element_size, element_count, m_file_handle);
    RNDR_ASSERT(written_elements == element_count, "Expected to write element_count elements!");
    return written_elements == element_count;
}

Opal::DynamicArray<Rndr::u8> Rndr::File::ReadEntireFile(Opal::StringViewUtf8 file_path)
{
    Opal::Expected<Opal::DynamicArray<u8>, Opal::ErrorCode> contents = Opal::ReadFileAsBytes(file_path);
    if (!contents.HasValue())
    {
        RNDR_LOG_ERROR("Failed to read file {}", file_path);
        return {};
    }
    return std::move(contents).GetValue();
}

Opal::StringUtf8 Rndr::File::ReadEntireTextFile(Opal::StringViewUtf8 file_path)
{
    Opal::Expected<Opal::StringUtf8, Opal::ErrorCode> contents = Opal::ReadFileAsString(file_path);
    if (!contents.HasValue())
    {
        RNDR_LOG_ERROR("Failed to read file {}", file_path);
        return {};
    }
    return std::move(contents).GetValue();
}

Opal::StringUtf8 Rndr::File::ReadShader(Opal::StringViewUtf8 ref_path, Opal::StringViewUtf8 shader_path)
{
    Opal::Expected<Opal::StringUtf8, Opal::ErrorCode> full_path_result = Opal::Paths::Combine(ref_path, shader_path);
    if (!full_path_result.HasValue())
    {
        RNDR_LOG_ERROR("Failed to combine shader path {} with {}", ref_path, shader_path);
        return {};
    }
    const Opal::StringUtf8 full_path = std::move(full_path_result).GetValue();
    if (!Opal::Exists(full_path))
    {
        RNDR_LOG_ERROR("Shader file {} does not exist!", full_path);
        return {};
    }

    Opal::StringUtf8 shader_contents = ReadEntireTextFile(full_path);
    if (shader_contents.IsEmpty())
    {
        RNDR_LOG_ERROR("Failed to read shader file {}!", full_path);
        return {};
    }

    static constexpr u8 k_bom[] = {0xEF, 0xBB, 0xBF};
    if (shader_contents.GetSize() > sizeof(k_bom) && memcmp(shader_contents.GetData(), k_bom, sizeof(k_bom)) == 0)
    {
        (void)shader_contents.Erase(0, 3);
    }

    while (true)
    {
        const Opal::Optional<u64> include_start = Opal::Find(shader_contents, "#include");
        if (!include_start.HasValue())
        {
            break;
        }

        const Opal::Optional<u64> include_end = Opal::Find(shader_contents, "\n", *include_start);
        const u64 include_length = (include_end.HasValue() ? *include_end : shader_contents.GetSize()) - *include_start;
        const Opal::StringViewUtf8 include_line = SubView(shader_contents, *include_start, include_length);
        const Opal::Optional<u64> quote_start = Opal::Find(include_line, '"');
        const Opal::Optional<u64> quote_end = Opal::ReverseFind(include_line, '"');
        const Opal::Optional<u64> bracket_start = Opal::Find(include_line, '<');
        const Opal::Optional<u64> bracket_end = Opal::ReverseFind(include_line, '>');
        Opal::StringViewUtf8 include_path;
        if (quote_start.HasValue() && *quote_end > *quote_start)
        {
            include_path = SubView(include_line, *quote_start + 1, *quote_end - *quote_start - 1);
        }
        else if (bracket_start.HasValue() && bracket_end.HasValue() && *bracket_end > *bracket_start)
        {
            include_path = SubView(include_line, *bracket_start + 1, *bracket_end - *bracket_start - 1);
        }
        else
        {
            RNDR_LOG_ERROR("Invalid include statement {}", include_line);
            return {};
        }
        const Opal::StringViewUtf8 parent_path = Opal::Paths::GetParentPath(full_path);
        RNDR_ASSERT(!parent_path.IsEmpty(), "Shader parent directory path is empty!");
        const Opal::StringUtf8 include_contents = ReadShader(parent_path, include_path);
        const u64 start = *include_start;
        if (!shader_contents.Erase(start, include_length).HasValue() ||
            !shader_contents.Insert(start, include_contents).HasValue())
        {
            RNDR_LOG_ERROR("Failed to splice include {} into shader {}", include_path, full_path);
            return {};
        }
    }

    return shader_contents;
}

void Rndr::File::PrintShader(Opal::StringViewUtf8 shader_contents)
{
    int line_number = 1;
    u64 line_start = 0;
    for (u64 i = 0; i < shader_contents.GetSize(); ++i)
    {
        if (shader_contents.GetData()[i] != '\n')
        {
            continue;
        }
        Opal::StringViewUtf8 line = SubView(shader_contents, line_start, i - line_start);
        if (!line.IsEmpty() && line.GetData()[line.GetSize() - 1] == '\r')
        {
            line = SubView(line, 0, line.GetSize() - 1);
        }
        RNDR_LOG_INFO("{}: {}", line_number, line);
        line_start = i + 1;
        line_number++;
    }
}

namespace
{
void AppendEncodedBytes(void* context, void* data, int size)
{
    auto* bytes = static_cast<Opal::DynamicArray<Rndr::u8>*>(context);
    const Rndr::u8* begin = static_cast<const Rndr::u8*>(data);
    if (bytes->Append(Opal::ArrayView<const Rndr::u8>(begin, static_cast<Rndr::u64>(size))) != Opal::ErrorCode::Success)
    {
        bytes->Clear();
    }
}
}  // namespace

bool Rndr::File::SaveImage(const Bitmap& bitmap, Opal::StringViewUtf8 file_path)
{
    Opal::DynamicArray<u8> encoded;
    int status = 0;
    const PixelFormat pixel_format = bitmap.GetPixelFormat();
    if (IsLowPrecisionFormat(pixel_format))
    {
        status = stbi_write_png_to_func(&AppendEncodedBytes, &encoded, bitmap.GetWidth(), bitmap.GetHeight(), bitmap.GetComponentCount(),
                                        bitmap.GetData(), static_cast<int>(bitmap.GetRowSize()));
    }
    else if (IsHighPrecisionFormat(pixel_format))
    {
        const f32* data = reinterpret_cast<const f32*>(bitmap.GetData());
        status = stbi_write_hdr_to_func(&AppendEncodedBytes, &encoded, bitmap.GetWidth(), bitmap.GetHeight(), bitmap.GetComponentCount(),
                                        data);
    }
    else
    {
        RNDR_LOG_ERROR("Unsupported pixel format for saving!");
        return false;
    }
    if (status != 1 || encoded.IsEmpty())
    {
        RNDR_LOG_ERROR("Failed to encode image {}", file_path);
        return false;
    }
    if (Opal::WriteBytesToFile(file_path, Opal::ArrayView<const u8>(encoded.GetData(), encoded.GetSize())) != Opal::ErrorCode::Success)
    {
        RNDR_LOG_ERROR("Failed to write image {}", file_path);
        return false;
    }
    return true;
}

#if RNDR_FORGE && defined(RNDR_KTX)
namespace
{
Rndr::PixelFormat VkFormatToPixelFormat(ktx_uint32_t vk_format)
{
    return static_cast<Rndr::PixelFormat>(vk_format);
}
}  // namespace
#endif

Opal::Expected<Rndr::Bitmap, Rndr::ErrorCode> Rndr::File::LoadImage(Opal::StringViewUtf8 file_path, bool flip_vertically,
                                                                    bool generate_mips)
{
    using ResultType = Opal::Expected<Rndr::Bitmap, Rndr::ErrorCode>;
    if (!Opal::Exists(file_path))
    {
        RNDR_LOG_ERROR("Image file does not exist: {}", file_path);
        return ResultType(ErrorCode::FileNotFound);
    }

    // Determine file extension.
    const Opal::StringViewUtf8 extension = Opal::Paths::GetExtension(file_path);

#if RNDR_FORGE && defined(RNDR_KTX)
    if (extension == ".ktx" || extension == ".ktx2")
    {
        const Opal::DynamicArray<u8> ktx_bytes = ReadEntireFile(file_path);
        ktxTexture* ktx_texture = nullptr;
        const KTX_error_code result =
            ktx_bytes.IsEmpty() ? KTX_FILE_READ_ERROR
                                : ktxTexture_CreateFromMemory(ktx_bytes.GetData(), ktx_bytes.GetSize(), KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT,
                                                              &ktx_texture);
        if (result != KTX_SUCCESS || ktx_texture == nullptr)
        {
            RNDR_LOG_ERROR("Failed to create ktx texture from file: {}", file_path);
            return ResultType(ErrorCode::CorruptData);
        }

        const ktx_uint32_t vk_format = ktxTexture_GetVkFormat(ktx_texture);
        const PixelFormat pixel_format = VkFormatToPixelFormat(vk_format);
        const i32 width = static_cast<i32>(ktx_texture->baseWidth);
        const i32 height = static_cast<i32>(ktx_texture->baseHeight);
        const i32 depth = static_cast<i32>(ktx_texture->baseDepth);
        const i32 mip_count = static_cast<i32>(ktx_texture->numLevels);
        u8* data = ktxTexture_GetData(ktx_texture);
        const u64 data_size = ktxTexture_GetDataSize(ktx_texture);

        ResultType bitmap_result = Bitmap::Create(width, height, depth, pixel_format, mip_count, {data, data_size});
        ktxTexture_Destroy(ktx_texture);
        if (!bitmap_result.HasValue())
        {
            return bitmap_result;
        }

        Bitmap bitmap = std::move(bitmap_result).GetValue();
        if (generate_mips && mip_count <= 1)
        {
            bitmap.GenerateMips();
        }

        return ResultType(std::move(bitmap));
    }
#endif

    const Opal::DynamicArray<u8> file_bytes = ReadEntireFile(file_path);
    if (file_bytes.GetSize() == 0)
    {
        RNDR_LOG_ERROR("Failed to read image {}", file_path);
        return ResultType(ErrorCode::CorruptData);
    }
    return DecodeImage({file_bytes.GetData(), file_bytes.GetSize()}, flip_vertically, generate_mips);
}

Opal::Expected<Rndr::Bitmap, Rndr::ErrorCode> Rndr::File::DecodeImage(Opal::ArrayView<const u8> file_bytes, bool flip_vertically,
                                                                      bool generate_mips)
{
    using ResultType = Opal::Expected<Rndr::Bitmap, Rndr::ErrorCode>;
    if (file_bytes.GetSize() == 0)
    {
        RNDR_LOG_ERROR("DecodeImage: no bytes to decode");
        return ResultType(ErrorCode::InvalidArgument);
    }
    if (file_bytes.GetSize() > static_cast<u64>(INT_MAX))
    {
        RNDR_LOG_ERROR("DecodeImage: {} bytes is more than the decoder reads", file_bytes.GetSize());
        return ResultType(ErrorCode::OutOfBounds);
    }
    const stbi_uc* bytes = file_bytes.GetData();
    const int byte_count = static_cast<int>(file_bytes.GetSize());

    // The header alone, so that a huge size is refused before anything is allocated for it.
    int width = 0;
    int height = 0;
    int channels_in_file = 0;
    if (stbi_info_from_memory(bytes, byte_count, &width, &height, &channels_in_file) == 0)
    {
        RNDR_LOG_ERROR("DecodeImage: not an image any decoder here reads: {}", stbi_failure_reason());
        return ResultType(ErrorCode::CorruptData);
    }
    if (width <= 0 || height <= 0 || width > k_max_image_dimension || height > k_max_image_dimension)
    {
        RNDR_LOG_ERROR("DecodeImage: a {}x{} image is larger than {} pixels a side", width, height, k_max_image_dimension);
        return ResultType(ErrorCode::OutOfBounds);
    }

    stbi_set_flip_vertically_on_load_thread(flip_vertically ? 1 : 0);
    constexpr int k_desired_channels = 4;
    PixelFormat pixel_format = PixelFormat::Undefined;
    u8* pixel_data = nullptr;
    u64 data_size = 0;
    if (stbi_is_hdr_from_memory(bytes, byte_count) > 0)
    {
        f32* data = stbi_loadf_from_memory(bytes, byte_count, &width, &height, &channels_in_file, k_desired_channels);
        if (data == nullptr)
        {
            RNDR_LOG_ERROR("DecodeImage: failed to decode an HDR image: {}", stbi_failure_reason());
            return ResultType(ErrorCode::CorruptData);
        }
        pixel_data = reinterpret_cast<u8*>(data);
        pixel_format = PixelFormat::R32G32B32A32_SFLOAT;
        data_size = static_cast<u64>(width) * height * k_desired_channels * sizeof(f32);
    }
    else if (stbi_is_16_bit_from_memory(bytes, byte_count) > 0)
    {
        u16* data = stbi_load_16_from_memory(bytes, byte_count, &width, &height, &channels_in_file, k_desired_channels);
        if (data == nullptr)
        {
            RNDR_LOG_ERROR("DecodeImage: failed to decode a 16-bit image: {}", stbi_failure_reason());
            return ResultType(ErrorCode::CorruptData);
        }
        pixel_data = reinterpret_cast<u8*>(data);
        pixel_format = PixelFormat::R16G16B16A16_UNORM;
        data_size = static_cast<u64>(width) * height * k_desired_channels * sizeof(u16);
    }
    else
    {
        u8* data = stbi_load_from_memory(bytes, byte_count, &width, &height, &channels_in_file, k_desired_channels);
        if (data == nullptr)
        {
            RNDR_LOG_ERROR("DecodeImage: failed to decode an image: {}", stbi_failure_reason());
            return ResultType(ErrorCode::CorruptData);
        }
        pixel_data = data;
        pixel_format = PixelFormat::R8G8B8A8_SRGB;
        data_size = static_cast<u64>(width) * height * k_desired_channels * sizeof(u8);
    }

    ResultType bitmap_result = Bitmap::Create(width, height, 1, pixel_format, 1, {pixel_data, data_size});
    stbi_image_free(pixel_data);
    if (!bitmap_result.HasValue())
    {
        return bitmap_result;
    }

    Bitmap bitmap = std::move(bitmap_result).GetValue();
    if (generate_mips)
    {
        bitmap.GenerateMips();
    }

    return ResultType(std::move(bitmap));
}


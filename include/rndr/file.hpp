#pragma once

#include <cstdio>

#include "opal/container/array-view.h"
#include "opal/container/dynamic-array.h"
#include "opal/container/expected.h"
#include "opal/container/string.h"

#include "rndr/bitmap.hpp"
#include "rndr/export.h"

#if RNDR_AUDIO
#include "rndr/audio/audio-clip.hpp"
#include "rndr/audio/audio-types.hpp"
#endif

OPAL_START_EXPORTED_TYPES

namespace Rndr
{

class RNDR_API FileHandler
{
public:
    FileHandler(const char* file_path, const char* mode);
    ~FileHandler();

    FileHandler(const FileHandler&) = delete;
    FileHandler& operator=(const FileHandler&) = delete;

    FileHandler(FileHandler&&) = delete;
    FileHandler&& operator=(FileHandler&&) = delete;

    [[nodiscard]] bool IsValid() const;
    [[nodiscard]] bool IsEOF() const;

    bool Read(void* buffer, size_t element_size, size_t element_count);
    bool Write(const void* buffer, size_t element_size, size_t element_count);

private:
    FILE* m_file_handle = nullptr;
};

namespace File
{

/**
 * Reads the contents of the entire file in the binary form.
 *
 * @param file_path Absolute or relative path to the file on the disc.
 *
 * @return Returns a valid ByteArray object containing the file contents.
 */
[[nodiscard]] RNDR_API Opal::DynamicArray<u8> ReadEntireFile(Opal::StringViewUtf8 file_path);

/**
 * Reads the contents of the entire file in the text form.
 *
 * @param file_path Absolute or relative path to the file on the disc.
 *
 * @return Returns a valid String object containing the text representing the file contents.
 */
[[nodiscard]] RNDR_API Opal::StringUtf8 ReadEntireTextFile(Opal::StringViewUtf8 file_path);

/**
 * Reads the contents of the text file that contains a shader. The function will also resolve the includes
 * in the shader file.
 *
 * @param ref_path Reference path compared to which both shader_path and include paths will be resolved.
 * @param shader_path Path relative to the ref_path to the shader file.
 *
 * @return Returns a valid String object containing the text representing the shader contents. Returns empty string in case of an error.
 */
[[nodiscard]] RNDR_API Opal::StringUtf8 ReadShader(Opal::StringViewUtf8 ref_path, Opal::StringViewUtf8 shader_path);

/**
 * Prints the shader contents to the console.
 *
 * @param shader_contents String containing the shader contents.
 */
RNDR_API void PrintShader(Opal::StringViewUtf8 shader_contents);

/**
 * Save bitmap to the disc. The data is stored from top to bottom, left to right, row by row.
 *
 * @param bitmap Image in the CPU memory to save to the disc.
 * @param file_path Absolute or relative path to the file on the disc. Should include both the file
 * name and extension. Extension is used to figure out the format.
 *
 * @return Returns true in case of a success, false otherwise.
 */
RNDR_API bool SaveImage(const Bitmap& bitmap, Opal::StringViewUtf8 file_path);

/**
 * Load an image from a file. Supports PNG, JPEG (via stbi) and KTX/KTX2 (via libktx).
 * For PNG/JPEG, the channel bit depth is auto-detected (8-bit, 16-bit, or 32-bit HDR) and the
 * image is always loaded as RGBA. For KTX files, the format is read from the file metadata.
 *
 * @param file_path Absolute or relative path to the image file.
 * @param flip_vertically If true, the image will be flipped vertically. Only applies to PNG/JPEG.
 * @param generate_mips If true, mip maps will be generated. For KTX files, mips are not generated
 * if they are already present in the file.
 *
 * @return The bitmap, or ErrorCode::FileNotFound when the path names nothing, or ErrorCode::CorruptData for
 * a file no loader here could decode. The reason is logged at error level.
 */
[[nodiscard]] RNDR_API Opal::Expected<Bitmap, ErrorCode> LoadImage(Opal::StringViewUtf8 file_path, bool flip_vertically,
                                                                   bool generate_mips);

/** The widest and the tallest image DecodeImage decodes, in pixels. */
inline constexpr i32 k_max_image_dimension = 16384;

/**
 * Decode an image that is already in memory: PNG, JPEG, BMP, TGA or Radiance HDR, through stbi, which is built without its
 * GIF, PSD, PIC and PNM decoders. What LoadImage calls for everything but KTX once it has read the file. The header is read first, and an image wider or
 * taller than k_max_image_dimension is refused before its pixels are allocated. The channel bit depth is auto-detected
 * (8-bit, 16-bit, or 32-bit HDR) and the image is always decoded as RGBA. Safe to call from any thread.
 *
 * @param file_bytes The whole file image.
 * @param flip_vertically If true, the image will be flipped vertically.
 * @param generate_mips If true, mip maps will be generated.
 *
 * @return The bitmap, or ErrorCode::InvalidArgument for no bytes, ErrorCode::OutOfBounds for more bytes than the decoder
 * reads (2 GiB) or an image larger than k_max_image_dimension, or ErrorCode::CorruptData for bytes no decoder here could
 * decode. The reason is logged at error level.
 */
[[nodiscard]] RNDR_API Opal::Expected<Bitmap, ErrorCode> DecodeImage(Opal::ArrayView<const u8> file_bytes, bool flip_vertically,
                                                                     bool generate_mips);

#if RNDR_AUDIO
/**
 * Load an audio clip from a file. The extension picks the decoder: .wav or .ogg (Vorbis). Mono and stereo only.
 *
 * @param file_path Absolute or relative path to the audio file.
 * @return The clip, or ErrorCode::FileNotFound when the path names nothing, ErrorCode::UnsupportedFormat for an
 *         extension or a layout no decoder here handles, or ErrorCode::CorruptData for a file that is not what it
 *         claims to be. The reason is logged at error level.
 */
[[nodiscard]] RNDR_API Opal::Expected<AudioClip, ErrorCode> LoadAudioClip(const Opal::StringUtf8& file_path);

/**
 * Decode an audio file that is already in memory. What LoadAudioClip calls once it has read the file; exposed so a
 * decoder can be exercised without touching the disk.
 *
 * @param file_bytes The whole file image.
 * @param format Which decoder to run.
 * @return The clip, or ErrorCode::CorruptData when the bytes are not a well-formed file of that format, or
 *         ErrorCode::UnsupportedFormat for a layout the decoder does not handle (more than two channels, an
 *         unusual bit depth, a compressed WAV).
 */
[[nodiscard]] RNDR_API Opal::Expected<AudioClip, ErrorCode> DecodeAudioClip(Opal::ArrayView<const u8> file_bytes, AudioFileFormat format);
#endif

}  // namespace File

}  // namespace Rndr

OPAL_END_EXPORTED_TYPES

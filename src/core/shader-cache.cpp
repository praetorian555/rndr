#include "rndr/core/shader-cache.hpp"

#include <cstring>

#include "opal/file-system.h"
#include "opal/hash.h"
#include "opal/paths.h"

#if RNDR_SHADER_COMPILER
#include "slang.h"
#endif

#include "rndr/log.hpp"

namespace
{
/**
 * The blob on disk. Every field of the key is written out and compared on the way back in, so a file whose
 * name collides with another key, or one left behind by a different Slang, reads as a miss rather than as
 * the wrong shader.
 */
constexpr Rndr::u32 k_magic = 0x43535221;  // "!RSC"
constexpr Rndr::u32 k_version = 1;

/** Names the compiler that filled a cache directory, for a build that has none of its own to ask. */
constexpr const char* k_build_tag_file_name = "build-tag";

Opal::StringUtf8 GetBuildTagPath(const Opal::StringUtf8& directory)
{
    Opal::Expected<Opal::StringUtf8, Opal::ErrorCode> path = Opal::Paths::Combine(directory, k_build_tag_file_name);
    return path.HasValue() ? std::move(path).GetValue() : Opal::StringUtf8();
}

/** Appends the bytes of a POD value, which is how every length in the blob is written. */
template <typename T>
Opal::ErrorCode Append(Opal::DynamicArray<Rndr::u8>& out, const T& value)
{
    return out.Append(Opal::ArrayView<const Rndr::u8>(reinterpret_cast<const Rndr::u8*>(&value), sizeof(T)));
}

Opal::ErrorCode AppendString(Opal::DynamicArray<Rndr::u8>& out, const Opal::StringUtf8& value)
{
    OPAL_TRY(Append(out, value.GetSize()));
    return out.Append(Opal::ArrayView<const Rndr::u8>(reinterpret_cast<const Rndr::u8*>(value.GetData()), value.GetSize()));
}

/** Reads a POD value, or reports that the blob ended first. */
template <typename T>
bool Read(Opal::ArrayView<const Rndr::u8> blob, Rndr::u64& cursor, T& out_value)
{
    if (cursor + sizeof(T) > blob.GetSize())
    {
        return false;
    }
    memcpy(&out_value, blob.GetData() + cursor, sizeof(T));
    cursor += sizeof(T);
    return true;
}

bool ReadString(Opal::ArrayView<const Rndr::u8> blob, Rndr::u64& cursor, Opal::StringUtf8& out_value)
{
    Rndr::u64 size = 0;
    if (!Read(blob, cursor, size))
    {
        return false;
    }
    if (cursor + size > blob.GetSize())
    {
        return false;
    }
    if (out_value.Assign(Opal::StringViewUtf8(reinterpret_cast<const char*>(blob.GetData() + cursor), size)) != Opal::ErrorCode::Success)
    {
        return false;
    }
    cursor += size;
    return true;
}
}  // namespace

Rndr::ShaderCacheKey Rndr::ShaderCacheKey::Make(Opal::StringViewUtf8 source, Opal::StringViewUtf8 entry_point,
                                                ShaderOutputFormat format)
{
    ShaderCacheKey key;
    key.source = source.ToString().GetValue();
    key.entry_point = entry_point.ToString().GetValue();
    key.format = format;
#if RNDR_SHADER_COMPILER
    const char* build_tag = spGetBuildTagString();
    RNDR_LOG_IF_FAILED(key.build_tag.Assign(build_tag != nullptr ? build_tag : ""));
    if (format == ShaderOutputFormat::SpirV)
    {
        RNDR_LOG_IF_FAILED(key.build_tag.Append("/"));
        RNDR_LOG_IF_FAILED(key.build_tag.Append(k_spirv_profile));
    }
#endif
    // Without a compiler the tag stays empty and matches no entry a compiler wrote, so every lookup misses.
    return key;
}

Rndr::u64 Rndr::ShaderCacheKey::GetHash() const
{
    u64 hash = Opal::Hash::CalcRawArray(reinterpret_cast<const u8*>(source.GetData()), source.GetSize());
    hash = Opal::Hash::CalcRawArray(reinterpret_cast<const u8*>(entry_point.GetData()), entry_point.GetSize(), hash);
    hash = Opal::Hash::CalcRawArray(reinterpret_cast<const u8*>(build_tag.GetData()), build_tag.GetSize(), hash);
    const auto format_value = static_cast<u8>(format);
    return Opal::Hash::CalcRawArray(&format_value, sizeof(format_value), hash);
}

bool Rndr::ShaderCacheKey::operator==(const ShaderCacheKey& other) const
{
    return format == other.format && entry_point == other.entry_point && build_tag == other.build_tag && source == other.source;
}

Rndr::ShaderCache::ShaderCache(Opal::StringViewUtf8 directory)
{
    Opal::Expected<Opal::StringUtf8, Opal::ErrorCode> directory_copy = directory.ToString();
    if (!directory_copy.HasValue())
    {
        RNDR_LOG_ERROR("Out of memory for the shader cache directory, so the cache stays in memory");
        return;
    }
    m_directory = std::move(directory_copy).GetValue();
    if (m_directory.IsEmpty())
    {
        return;
    }
    if (Opal::Exists(m_directory))
    {
        const Opal::StringUtf8 tag_path = GetBuildTagPath(m_directory);
        if (!tag_path.IsEmpty() && Opal::Exists(tag_path))
        {
            Opal::Expected<Opal::DynamicArray<u8>, Opal::ErrorCode> tag = Opal::ReadFileAsBytes(tag_path);
            if (tag.HasValue())
            {
                RNDR_LOG_IF_FAILED(m_directory_build_tag.Assign(
                    Opal::StringViewUtf8(reinterpret_cast<const char*>(tag.GetValue().GetData()), tag.GetValue().GetSize())));
            }
        }
        return;
    }
    if (Opal::CreateDirectory(m_directory) != Opal::ErrorCode::Success)
    {
        // A cache that cannot be written is not a reason to fail a shader compile. Drop to memory only and
        // say so once, rather than reporting the same failure on every Store.
        RNDR_LOG_WARNING("Could not create the shader cache directory {}, caching in memory only.", m_directory.GetData());
        m_directory = Opal::StringUtf8();
    }
}

Rndr::ShaderCacheKey Rndr::ShaderCache::MakeKey(Opal::StringViewUtf8 source, Opal::StringViewUtf8 entry_point,
                                                ShaderOutputFormat format) const
{
    ShaderCacheKey key = ShaderCacheKey::Make(source, entry_point, format);
#if !RNDR_SHADER_COMPILER
    key.build_tag = m_directory_build_tag.Clone().GetValue();
#endif
    return key;
}

Opal::StringUtf8 Rndr::ShaderCache::GetFilePath(const ShaderCacheKey& key) const
{
    if (m_directory.IsEmpty())
    {
        return {};
    }
    char name[32] = {};
    snprintf(name, sizeof(name), "%016llx.rsc", key.GetHash());
    Opal::Expected<Opal::StringUtf8, Opal::ErrorCode> path = Opal::Paths::Combine(m_directory, Opal::StringViewUtf8(name));
    return path.HasValue() ? std::move(path).GetValue() : Opal::StringUtf8();
}

Opal::ErrorCode Rndr::ShaderCache::AddEntry(u64 hash, const ShaderCacheKey& key, const Opal::DynamicArray<u8>& code) const
{
    Entry entry;
    entry.hash = hash;
    OPAL_TRY_LET(entry.key, key.Clone());
    OPAL_TRY_LET(entry.code, code.Clone());
    return m_entries.PushBack(std::move(entry));
}

Opal::DynamicArray<Rndr::u8> Rndr::ShaderCache::Find(const ShaderCacheKey& key) const
{
    const u64 hash = key.GetHash();
    for (i32 i = 0; i < m_entries.GetSize(); ++i)
    {
        if (m_entries[i]->hash == hash && m_entries[i]->key == key)
        {
            Opal::Expected<Opal::DynamicArray<u8>, Opal::ErrorCode> code = m_entries[i]->code.Clone();
            if (!code.HasValue())
            {
                ++m_misses;
                return {};
            }
            ++m_hits;
            return std::move(code).GetValue();
        }
    }

    const Opal::StringUtf8 path = GetFilePath(key);
    if (path.IsEmpty() || !Opal::Exists(path))
    {
        ++m_misses;
        return {};
    }
    Opal::Expected<Opal::DynamicArray<u8>, Opal::ErrorCode> blob = Opal::ReadFileAsBytes(path);
    if (!blob.HasValue())
    {
        ++m_misses;
        return {};
    }

    // Everything below is a way for the file to be wrong, and every one of them means the same thing: no
    // entry, compile it. Nothing here reports an error, because nothing here is one.
    const Opal::ArrayView<const u8> bytes(blob.GetValue().GetData(), blob.GetValue().GetSize());
    u64 cursor = 0;
    u32 magic = 0;
    u32 version = 0;
    if (!Read(bytes, cursor, magic) || magic != k_magic || !Read(bytes, cursor, version) || version != k_version)
    {
        ++m_misses;
        return {};
    }
    ShaderCacheKey stored;
    u8 format_value = 0;
    if (!ReadString(bytes, cursor, stored.source) || !ReadString(bytes, cursor, stored.entry_point) ||
        !ReadString(bytes, cursor, stored.build_tag) || !Read(bytes, cursor, format_value))
    {
        ++m_misses;
        return {};
    }
    stored.format = static_cast<ShaderOutputFormat>(format_value);
    u64 code_size = 0;
    if (!Read(bytes, cursor, code_size) || cursor + code_size != bytes.GetSize())
    {
        ++m_misses;
        return {};
    }
    // The whole point of writing the key out: this is what makes a hit a fact rather than a hash collision.
    if (!(stored == key))
    {
        ++m_misses;
        return {};
    }

    Opal::Expected<Opal::DynamicArray<u8>, Opal::ErrorCode> code = Opal::DynamicArray<u8>::Create(bytes.GetData() + cursor, code_size);
    if (!code.HasValue())
    {
        ++m_misses;
        return {};
    }
    // Promote it, so a second lookup in this process does not read the file again.
    (void)AddEntry(hash, key, code.GetValue());
    ++m_hits;
    return std::move(code).GetValue();
}

void Rndr::ShaderCache::Store(const ShaderCacheKey& key, Opal::ArrayView<const u8> code)
{
    const u64 hash = key.GetHash();
    Opal::Expected<Opal::DynamicArray<u8>, Opal::ErrorCode> owned_result = Opal::DynamicArray<u8>::Create(code.GetData(), code.GetSize());
    if (!owned_result.HasValue())
    {
        RNDR_LOG_ERROR("Out of memory storing {} bytes of shader code in the cache", code.GetSize());
        return;
    }
    const Opal::DynamicArray<u8>& owned = owned_result.GetValue();
    for (i32 i = 0; i < m_entries.GetSize(); ++i)
    {
        if (m_entries[i]->hash == hash && m_entries[i]->key == key)
        {
            Opal::Expected<Opal::DynamicArray<u8>, Opal::ErrorCode> replacement = owned.Clone();
            if (replacement.HasValue())
            {
                m_entries[i]->code = std::move(replacement).GetValue();
            }
            return;
        }
    }
    (void)AddEntry(hash, key, owned);

    const Opal::StringUtf8 path = GetFilePath(key);
    if (path.IsEmpty())
    {
        return;
    }
    Opal::DynamicArray<u8> blob;
    const auto serialize = [&]() -> Opal::ErrorCode
    {
        OPAL_TRY(Append(blob, k_magic));
        OPAL_TRY(Append(blob, k_version));
        OPAL_TRY(AppendString(blob, key.source));
        OPAL_TRY(AppendString(blob, key.entry_point));
        OPAL_TRY(AppendString(blob, key.build_tag));
        OPAL_TRY(Append(blob, static_cast<u8>(key.format)));
        OPAL_TRY(Append(blob, owned.GetSize()));
        return blob.Append(Opal::ArrayView<const u8>(owned.GetData(), owned.GetSize()));
    };
    if (serialize() != Opal::ErrorCode::Success)
    {
        RNDR_LOG_WARNING("Out of memory writing the shader cache entry {}.", path);
        return;
    }
    if (Opal::WriteBytesToFile(path, {blob.GetData(), blob.GetSize()}) != Opal::ErrorCode::Success)
    {
        // The memory tier already has it, so this run is unaffected. Worth a word, since a cache that never
        // writes looks exactly like one that is working until somebody times a second run.
        RNDR_LOG_WARNING("Could not write the shader cache entry {}.", path.GetData());
        return;
    }
    const Opal::StringUtf8 tag_path = GetBuildTagPath(m_directory);
    if (key.build_tag.IsEmpty() || (key.build_tag == m_directory_build_tag && Opal::Exists(tag_path)))
    {
        return;
    }
    const Opal::ArrayView<const u8> tag(reinterpret_cast<const u8*>(key.build_tag.GetData()), key.build_tag.GetSize());
    if (tag_path.IsEmpty() || Opal::WriteBytesToFile(tag_path, tag) != Opal::ErrorCode::Success)
    {
        RNDR_LOG_WARNING("Could not write the shader cache build tag into {}.", m_directory.GetData());
        return;
    }
    m_directory_build_tag = key.build_tag.Clone().GetValue();
}

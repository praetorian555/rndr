#pragma once

#include "volk.h"

#include "opal/clonable-base.h"
#include "opal/container/array-view.h"
#include "opal/container/dynamic-array.h"
#include "opal/container/expected.h"
#include "opal/container/hash-map.h"
#include "opal/container/ref.h"
#include "opal/enum-flags.h"
#include "opal/variant.h"

#include "rndr/error-codes.hpp"
#include "rndr/export.h"
#include "rndr/forge/forward.hpp"
#include "rndr/forge/types.hpp"
#include "rndr/graphics-types.hpp"
#include "rndr/types.hpp"

OPAL_START_EXPORTED_TYPES

namespace Rndr::Forge
{

/**
 * What a binding is allowed beyond the plain case, where every descriptor is written once before the set is
 * bound and none of them changes afterwards. Mirrors VkDescriptorBindingFlagBits.
 *
 * Each of these needs the matching DeviceFeatures field, which the layout checks rather than leaving it to
 * the validation layer.
 */
enum class DescriptorBindingFlagBits : u8
{
    None = 0,
    /** Descriptors may be written while the set is bound, even while the device is using it. */
    UpdateAfterBind = 1,
    /** Descriptors no pending command buffer uses may be written while the set is bound and that work is pending. */
    UpdateUnusedWhilePending = 2,
    /** Not every descriptor has to be written. The shader is only allowed to read the ones that were. */
    PartiallyBound = 4,
    /**
     * The length of this binding is chosen when a set is allocated rather than when the layout is created,
     * with descriptor_count as the upper bound. Only the last binding of a layout may have it.
     */
    VariableDescriptorCount = 8
};
OPAL_ENUM_CLASS_FLAGS(DescriptorBindingFlagBits);

struct RNDR_API DescriptorPoolDesc : Opal::ClonableBase<DescriptorPoolDesc>
{
    Opal::DynamicArray<Opal::Pair<DescriptorType, u32>> descriptor_types;
    u32 max_sets = 1;
    /**
     * A pool that sets with DescriptorBindingFlagBits::UpdateAfterBind bindings can be allocated from. Needs the
     * device created with DeviceFeatures::update_after_bind_descriptors, and is refused without it. Off by
     * default: such a pool counts against the separate update after bind limits, which a pool holding
     * ordinary sets has no use for.
     */
    bool use_update_after_bind = false;
    /**
     * Allow individual sets to be returned to the pool when they are destroyed. Off by default, since a pool that is
     * reset or destroyed as a whole is both cheaper and the common case.
     */
    bool free_individual_sets = false;

    // DescriptorPoolDesc(Opal::DynamicArray<Opal::Pair<DescriptorType, u32>> in_descriptor_types, u32 in_max_sets,
    //                            bool in_use_update_after_bind)
    //     : descriptor_types(std::move(in_descriptor_types)), max_sets(in_max_sets), use_update_after_bind(in_use_update_after_bind)
    // {
    // }
    //
    OPAL_CLONE_FIELDS(descriptor_types, max_sets, use_update_after_bind, free_individual_sets);

    ErrorCode Add(DescriptorType descriptor_type, u32 max_size);
};

struct RNDR_API DescriptorSetLayoutDesc : Opal::ClonableBase<DescriptorSetLayoutDesc>
{
    struct Binding : Opal::ClonableBase<Binding>
    {
        /** The index the shader declares this binding at. Indices may skip values and arrive in any order. */
        u32 binding = 0;
        /**
         * What the shader calls this binding, filled in from reflection when the layout was given `shaders`
         * and empty otherwise. Not something to write by hand - a name typed here that the shader does not
         * use would be the very mistake keying by name is meant to remove. DescriptorSet::Update takes it.
         */
        Opal::StringUtf8 name;
        DescriptorType descriptor_type = DescriptorType::CombinedImageSampler;
        u32 descriptor_count = 1;
        ShaderTypeBits shader_types = ShaderTypeBits::AllGraphics;
        /** What this binding is allowed beyond writing every descriptor once before the set is bound. */
        DescriptorBindingFlagBits flags = DescriptorBindingFlagBits::None;
        /**
         * Samplers baked into the layout, one per descriptor, for DescriptorType::Sampler and
         * DescriptorType::CombinedImageSampler only. The sampler of such a binding cannot be written by
         * DescriptorSet::Update, and every Sampler listed here has to outlive the layout and every set allocated
         * from it.
         */
        Opal::DynamicArray<Opal::Ref<const Sampler>> immutable_samplers;
        OPAL_CLONE_FIELDS(binding, name, descriptor_type, descriptor_count, shader_types, flags, immutable_samplers);
    };
    Opal::DynamicArray<Binding> bindings;

    /**
     * The shaders this layout is meant to match. Optional: left empty, the layout is built exactly as it is
     * written, which is what it did before there was anything to check it against.
     *
     * Given them, every binding is checked against what those shaders declare in `set_index` - the kind, the
     * count, and the stages that read it - and each one is given the name the shader uses, which is what
     * lets DescriptorSet::Update take a name. A binding either side declares and the other does not is refused.
     * Only the shaders themselves are read, so they need not outlive the layout.
     */
    Opal::DynamicArray<Opal::Ref<const Shader>> shaders;

    /** Which descriptor set of those shaders this layout is. Only read when `shaders` is not empty. */
    u32 set_index = 0;

    OPAL_CLONE_FIELDS(bindings, shaders, set_index);

    ErrorCode AddBinding(u32 binding, DescriptorType descriptor_type, u32 descriptor_count, ShaderTypeBits shader_types,
                         Opal::ArrayView<const Opal::Ref<const Sampler>> immutable_samplers = {},
                         DescriptorBindingFlagBits flags = DescriptorBindingFlagBits::None);
};

struct RNDR_API DescriptorSetUpdateBinding
{
    struct BufferInfo : Opal::ClonableBase<BufferInfo>
    {
        Opal::Ref<const Buffer> buffer;
        u64 offset = 0;
        /** Bytes visible to the shader, starting at offset. k_whole_buffer covers the rest of the buffer. */
        u64 size = k_whole_buffer;
        OPAL_CLONE_FIELDS(buffer, offset, size);
    };
    struct TextureInfo : Opal::ClonableBase<TextureInfo>
    {
        Opal::Ref<const Sampler> sampler;
        /** The texture whose own view is written. Ignored when `view` is set. */
        Opal::Ref<const Texture> texture;
        ImageLayout texture_layout = ImageLayout::ShaderReadOnly;
        /** A view of a texture to write in place of the texture's own view - one level, one layer, a cube. */
        Opal::Ref<const TextureView> view;
        OPAL_CLONE_FIELDS(sampler, texture, texture_layout, view);
    };

    DescriptorType descriptor_type = DescriptorType::CombinedImageSampler;
    u32 binding = 0;
    /** Which descriptor of the binding to write, for a binding that is an array of them. */
    u32 array_element = 0;
    Opal::Variant<BufferInfo, TextureInfo> resource_info;

    DescriptorSetUpdateBinding Clone(Opal::AllocatorBase* allocator = nullptr) const;
};

class RNDR_API DescriptorPool
{
public:
    DescriptorPool() = default;
    ~DescriptorPool();

    /**
     * @param desc How many descriptors of each kind the pool holds, and how many sets it hands out.
     * @return The pool, ErrorCode::InvalidArgument for a desc naming no descriptors or asking for update after bind
     *         on a device without DeviceFeatures::update_after_bind_descriptors, or whatever the failing creation
     *         maps to.
     */
    [[nodiscard]] static Opal::Expected<DescriptorPool, ErrorCode> Create(const Device& device, const DescriptorPoolDesc& desc = {});

    DescriptorPool(const DescriptorPool&) = delete;
    DescriptorPool& operator=(const DescriptorPool&) = delete;
    DescriptorPool(DescriptorPool&& other) noexcept;
    DescriptorPool& operator=(DescriptorPool&& other) noexcept;

    void Destroy();

    /**
     * Return every set allocated from this pool to it in one call, without touching the pool itself. Every
     * DescriptorSet that came out of this pool is invalid afterwards and must not be destroyed or bound, which makes
     * this the recycle-per-frame counterpart to allocating and freeing sets one by one.
     */
    ErrorCode Reset();

    [[nodiscard]] bool IsValid() const { return m_pool != VK_NULL_HANDLE; }
    [[nodiscard]] VkDescriptorPool GetNativeDescriptorPool() const { return m_pool; }
    [[nodiscard]] const DescriptorPoolDesc& GetDesc() const { return m_desc; }
    [[nodiscard]] VkDevice GetNativeDevice() const;

private:
    Opal::Ref<const Device> m_device;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    DescriptorPoolDesc m_desc;
};

class RNDR_API DescriptorSetLayout
{
public:
    DescriptorSetLayout() = default;
    ~DescriptorSetLayout();

    /**
     * @param desc The bindings, and optionally the shaders they are checked against.
     * @return The layout, ErrorCode::InvalidArgument when a binding disagrees with the shaders or asks for a
     *         flag the device was not created with, or whatever the failing creation maps to.
     */
    [[nodiscard]] static Opal::Expected<DescriptorSetLayout, ErrorCode> Create(const Device& device,
                                                                               const DescriptorSetLayoutDesc& desc = {});

    DescriptorSetLayout(const DescriptorSetLayout&) = delete;
    DescriptorSetLayout& operator=(const DescriptorSetLayout&) = delete;
    DescriptorSetLayout(DescriptorSetLayout&& other) noexcept;
    DescriptorSetLayout& operator=(DescriptorSetLayout&& other) noexcept;

    void Destroy();

    [[nodiscard]] bool IsValid() const { return m_layout != VK_NULL_HANDLE; }
    [[nodiscard]] VkDescriptorSetLayout GetNativeDescriptorSetLayout() const { return m_layout; }
    [[nodiscard]] const DescriptorSetLayoutDesc& GetDesc() const { return m_desc; }

private:
    Opal::Ref<const Device> m_device;
    VkDescriptorSetLayout m_layout = VK_NULL_HANDLE;
    DescriptorSetLayoutDesc m_desc;
};

class RNDR_API DescriptorSet
{
public:
    DescriptorSet() = default;

    /**
     * Allocate one set of that layout out of that pool.
     *
     * @param variable_descriptor_count How many descriptors the variable-count binding of the layout gets.
     *        Zero for a layout that has none.
     * @return The set, ErrorCode::InvalidArgument when the layout and the pool disagree about update after
     *         bind or the count does not fit its binding, or whatever the failing allocation maps to.
     */
    [[nodiscard]] static Opal::Expected<DescriptorSet, ErrorCode> Create(const DescriptorPool& pool, const DescriptorSetLayout& layout,
                                                                         u32 variable_descriptor_count = 0);

    ~DescriptorSet();

    DescriptorSet(const DescriptorSet&) = delete;
    DescriptorSet& operator=(const DescriptorSet&) = delete;
    DescriptorSet(DescriptorSet&& other) noexcept;
    DescriptorSet& operator=(DescriptorSet&& other) noexcept;

    /**
     * Return the set to the pool it was allocated from, when that pool was created with
     * DescriptorPoolDesc::free_individual_sets. Otherwise only the handle is dropped and the memory stays with the
     * pool until it is reset or destroyed.
     */
    void Destroy();

    [[nodiscard]] bool IsValid() const { return m_set != VK_NULL_HANDLE; }
    [[nodiscard]] VkDescriptorSet GetNativeDescriptorSet() const { return m_set; }

    /**
     * Write several descriptors as one call, which is what a set with more than one binding to fill wants -
     * the single-resource overloads below are one vkUpdateDescriptorSets each.
     * @param updates What to write. Each names its own binding and descriptor type.
     */
    ErrorCode Update(Opal::ArrayView<const DescriptorSetUpdateBinding> updates);

    /**
     * Write one texture into a binding. The descriptor type comes from the layout the set was allocated from,
     * so it is not something a call site can disagree with the shader about.
     * @param binding Index the layout declares. A binding the layout does not have is refused.
     * @param texture Texture to write. Its view is what the shader reads.
     * @param sampler Sampler to write beside it. Ignored by Vulkan when the binding has immutable samplers.
     * @param texture_layout Layout the texture will be in when the shader reads it.
     * @param array_element Which descriptor of the binding to write, for a binding that is an array.
     */
    ErrorCode Update(u32 binding, const Texture& texture, const Sampler& sampler, ImageLayout texture_layout = ImageLayout::ShaderReadOnly,
                     u32 array_element = 0);

    /**
     * Write a view of a texture into a binding, the way the overload above writes the texture's own view.
     * @param texture_layout Layout the range the view covers will be in when the shader reads it.
     */
    ErrorCode Update(u32 binding, const TextureView& view, const Sampler& sampler, ImageLayout texture_layout = ImageLayout::ShaderReadOnly,
                     u32 array_element = 0);

    /**
     * Write one buffer into a binding. The descriptor type - constant or storage - comes from the layout, as
     * above.
     * @param binding Index the layout declares. A binding the layout does not have is refused.
     * @param buffer Buffer to write.
     * @param offset Byte offset the shader sees as the start of the range.
     * @param size Bytes visible from offset on. k_whole_buffer is the rest of the buffer.
     * @param array_element Which descriptor of the binding to write, for a binding that is an array.
     */
    ErrorCode Update(u32 binding, const Buffer& buffer, u64 offset = 0, u64 size = k_whole_buffer, u32 array_element = 0);

    /**
     * Write one texture into the binding the shader calls `name`, which is the same call as above with the
     * index looked up rather than typed. Reading as Update("albedo_texture", ...) is the point: a binding
     * index is a number that can be wrong in a way nothing reads back, and a name cannot.
     * @param name What the shader calls the binding. A name it does not use is refused, as is any name at all
     *             when the layout was built without `shaders` and so carries none.
     */
    ErrorCode Update(const Opal::StringUtf8& name, const Texture& texture, const Sampler& sampler,
                     ImageLayout texture_layout = ImageLayout::ShaderReadOnly, u32 array_element = 0);

    /** Write a view of a texture into the binding the shader calls `name`, as above. */
    ErrorCode Update(const Opal::StringUtf8& name, const TextureView& view, const Sampler& sampler,
                     ImageLayout texture_layout = ImageLayout::ShaderReadOnly, u32 array_element = 0);

    /** Write one buffer into the binding the shader calls `name`, as above. */
    ErrorCode Update(const Opal::StringUtf8& name, const Buffer& buffer, u64 offset = 0, u64 size = k_whole_buffer, u32 array_element = 0);

    /**
     * The index of the binding the shader calls `name`, which is what the two overloads above look up.
     * Refuses a name no binding carries, and says so plainly when the layout carries no names at all.
     */
    [[nodiscard]] Opal::Expected<u32, ErrorCode> GetBindingIndex(const Opal::StringUtf8& name) const;

    /**
     * Descriptor type the layout declared for a binding. Reports when the layout has no such binding, which is
     * what the Update overloads above call to fill in the type they do not take.
     */
    [[nodiscard]] Opal::Expected<DescriptorType, ErrorCode> GetBindingDescriptorType(u32 binding) const;

private:
    /** What one binding of the layout holds, which is all the Update overloads need to know about it. */
    struct BindingInfo
    {
        u32 binding = 0;
        DescriptorType descriptor_type = DescriptorType::CombinedImageSampler;
        /**
         * How many descriptors this binding actually holds in this set, which is what an array_element has to
         * stay below. The count the layout declared, except on the binding that was allocated with a variable
         * count, where it is the smaller number the set was allocated with.
         */
        u32 descriptor_count = 1;
        /** What the shader calls it, when the layout was built with the shaders that declare it. */
        Opal::StringUtf8 name;
        /** Whether the layout bakes its samplers in, which a write then cannot replace. */
        bool has_immutable_samplers = false;
        /** The YCbCr conversion its immutable sampler reads through, which a view written into it has to carry too. */
        VkSamplerYcbcrConversion conversion = VK_NULL_HANDLE;
    };

    /** The binding of that index, reporting the way every other lookup here does when there is none. */
    [[nodiscard]] Opal::Expected<const BindingInfo&, ErrorCode> FindBinding(u32 binding) const;

    VkDevice m_device = VK_NULL_HANDLE;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    Opal::Ref<const DescriptorPool> m_pool;
    /**
     * What each binding of the layout holds. Copied rather than referenced: Vulkan lets a layout be destroyed
     * while sets allocated from it live on, and holding a reference would quietly take that away.
     */
    Opal::DynamicArray<BindingInfo> m_binding_types;
};

}  // namespace Rndr::Forge

OPAL_END_EXPORTED_TYPES

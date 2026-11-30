// The layouts rndr_bake generated for test/shaders/bake-test.slang, checked on a real GPU. The program fills the
// shader's buffers from the generated structs and its textures with one texel each, runs the compute entry point,
// which copies every field it reads into a storage buffer of u32, and compares that with what it wrote. A field whose
// offset differs between C++ and WGSL comes back as another field's bits. The bind group layout is built from the
// baked binding table and the bind group through the slots, as the web Canvas will.
//
// web-bake-test.html prints each line to the page and, with ?report, to run-web-platform-test.py --page.

#include <cstdio>
#include <cstring>

#include <webgpu/webgpu.h>

#include "opal/assert.h"
#include "opal/container/dynamic-array.h"

#include "bake-test.baked.hpp"

namespace
{

namespace Baked = Rndr::Test::Baked::BakeTest;
using Rndr::u32;

// One texel per texture, each a color whose channels are 0 or 255 so that they sample back as exactly 0.0 or 1.0.
constexpr unsigned char k_albedo_texel[4] = {255, 0, 255, 255};
constexpr unsigned char k_sky_texel[4] = {0, 255, 0, 255};
constexpr unsigned char k_detail_texel[4] = {0, 0, 255, 0};

/** What the CPU wrote, in the order the compute entry point copies it, as bits. */
struct Expected
{
    Opal::DynamicArray<u32> values;
    Opal::DynamicArray<const char*> names;

    void Add(const char* name, u32 bits)
    {
        OPAL_VERIFY(values.PushBack(bits) == Opal::ErrorCode::Success, "Out of memory");
        OPAL_VERIFY(names.PushBack(name) == Opal::ErrorCode::Success, "Out of memory");
    }

    void Add(const char* name, float value)
    {
        u32 bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        Add(name, bits);
    }

    void Add(const char* name, const Rndr::Vector4f& value)
    {
        Add(name, value.x);
        Add(name, value.y);
        Add(name, value.z);
        Add(name, value.w);
    }

    void Add(const char* name, const Baked::Light& light)
    {
        Add(name, light.color);
        Add(name, light.intensity);
    }

    void AddTexel(const char* name, const unsigned char (&texel)[4])
    {
        for (const unsigned char channel : texel)
        {
            Add(name, channel == 255 ? 1.0f : 0.0f);
        }
    }
};

/** A value no other field has, and that no padding byte left at zero reads as. */
float Distinct(u32 index)
{
    return 1.0f + static_cast<float>(index) * 0.25f;
}

Baked::Light MakeLight(u32 first)
{
    Baked::Light light{};
    light.color = Rndr::Vector4f(Distinct(first), Distinct(first + 1), Distinct(first + 2), Distinct(first + 3));
    light.intensity = Distinct(first + 4);
    return light;
}

WGPUStringView View(const char* text)
{
    return WGPUStringView{text, WGPU_STRLEN};
}

void PrintMessage(const char* prefix, WGPUStringView message)
{
    std::printf("FAIL %s: %.*s\n", prefix, static_cast<int>(message.length == WGPU_STRLEN ? 512 : message.length),
                message.data != nullptr ? message.data : "");
}

class BakeTest
{
public:
    void Start()
    {
        FillValues();
        m_instance = wgpuCreateInstance(nullptr);
        WGPURequestAdapterCallbackInfo callback = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
        callback.mode = WGPUCallbackMode_AllowSpontaneous;
        callback.callback = &OnAdapter;
        callback.userdata1 = this;
        wgpuInstanceRequestAdapter(m_instance, nullptr, callback);
    }

private:
    /** The structs as the CPU fills them, and the bits the GPU must copy back, in the shader's order. */
    void FillValues()
    {
        u32 next = 0;
        for (u32 r = 0; r < 4; ++r)
        {
            for (u32 c = 0; c < 4; ++c)
            {
                m_globals.view_projection(r, c) = Distinct(next++);
                m_expected.Add("Globals.view_projection[r][c]", m_globals.view_projection(r, c));
            }
        }
        m_globals.exposure = Distinct(next++);
        m_expected.Add("Globals.exposure", m_globals.exposure);

        m_frame.before = Distinct(next++);
        m_expected.Add("FrameConstants.before", m_frame.before);
        m_frame.after_gap = Rndr::Vector4f(Distinct(next), Distinct(next + 1), Distinct(next + 2), Distinct(next + 3));
        next += 4;
        m_expected.Add("FrameConstants.after_gap", m_frame.after_gap);
        m_frame.position = Rndr::Vector3f(Distinct(next), Distinct(next + 1), Distinct(next + 2));
        next += 3;
        m_expected.Add("FrameConstants.position", m_frame.position.x);
        m_expected.Add("FrameConstants.position", m_frame.position.y);
        m_expected.Add("FrameConstants.position", m_frame.position.z);
        m_frame.right_after = Distinct(next++);
        m_expected.Add("FrameConstants.right_after", m_frame.right_after);
        m_frame.cell = Opal::Vector2<Rndr::i32>(-7, 9);
        m_expected.Add("FrameConstants.cell", static_cast<u32>(m_frame.cell.x));
        m_expected.Add("FrameConstants.cell", static_cast<u32>(m_frame.cell.y));
        m_frame.mask = Opal::Vector4<u32>(101u, 102u, 103u, 104u);
        m_expected.Add("FrameConstants.mask", m_frame.mask.x);
        m_expected.Add("FrameConstants.mask", m_frame.mask.y);
        m_expected.Add("FrameConstants.mask", m_frame.mask.z);
        m_expected.Add("FrameConstants.mask", m_frame.mask.w);
        m_frame.light = MakeLight(next);
        next += 5;
        m_expected.Add("FrameConstants.light", m_frame.light);
        m_frame.lights[0] = MakeLight(next);
        next += 5;
        m_expected.Add("FrameConstants.lights[0]", m_frame.lights[0]);
        m_frame.lights[1] = MakeLight(next);
        next += 5;
        m_expected.Add("FrameConstants.lights[1]", m_frame.lights[1]);
        m_frame.tail = Distinct(next++);
        m_expected.Add("FrameConstants.tail", m_frame.tail);

        m_light_list[0] = MakeLight(next);
        next += 5;
        m_expected.Add("light_list[0]", m_light_list[0]);
        m_light_list[1] = MakeLight(next);
        next += 5;
        m_expected.Add("light_list[1]", m_light_list[1]);

        m_expected.AddTexel("albedo", k_albedo_texel);
        m_expected.AddTexel("sky", k_sky_texel);
        m_expected.AddTexel("detail", k_detail_texel);

        m_expected.Add("the count of values copied", static_cast<u32>(m_expected.values.GetSize()));
    }

    static void OnAdapter(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, void* userdata, void*)
    {
        auto* test = static_cast<BakeTest*>(userdata);
        if (status != WGPURequestAdapterStatus_Success)
        {
            PrintMessage("no WebGPU adapter", message);
            test->Finish();
            return;
        }
        test->m_adapter = adapter;
        WGPUDeviceDescriptor device_desc = WGPU_DEVICE_DESCRIPTOR_INIT;
        device_desc.uncapturedErrorCallbackInfo.callback = [](WGPUDevice const*, WGPUErrorType, WGPUStringView error, void* data, void*)
        {
            PrintMessage("WebGPU error", error);
            ++static_cast<BakeTest*>(data)->m_failed;
        };
        device_desc.uncapturedErrorCallbackInfo.userdata1 = test;
        WGPURequestDeviceCallbackInfo callback = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
        callback.mode = WGPUCallbackMode_AllowSpontaneous;
        callback.callback = &OnDevice;
        callback.userdata1 = test;
        wgpuAdapterRequestDevice(adapter, &device_desc, callback);
    }

    static void OnDevice(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message, void* userdata, void*)
    {
        auto* test = static_cast<BakeTest*>(userdata);
        if (status != WGPURequestDeviceStatus_Success)
        {
            PrintMessage("no WebGPU device", message);
            test->Finish();
            return;
        }
        test->m_device = device;
        test->m_queue = wgpuDeviceGetQueue(device);
        test->Run();
    }

    WGPUBuffer CreateBuffer(const char* label, Rndr::u64 size, WGPUBufferUsage usage)
    {
        WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
        desc.label = View(label);
        desc.size = size;
        desc.usage = usage;
        return wgpuDeviceCreateBuffer(m_device, &desc);
    }

    /** A 1x1 texture of one texel, with layer_count layers of it: 6 for a cube. */
    WGPUTextureView CreateTexture(const unsigned char (&texel)[4], u32 layer_count, WGPUTextureViewDimension dimension)
    {
        WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
        desc.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
        desc.size = WGPUExtent3D{1, 1, layer_count};
        desc.format = WGPUTextureFormat_RGBA8Unorm;
        WGPUTexture texture = wgpuDeviceCreateTexture(m_device, &desc);
        OPAL_VERIFY(m_textures.PushBack(texture) == Opal::ErrorCode::Success, "Out of memory");

        unsigned char data[6 * 4];
        for (u32 layer = 0; layer < layer_count; ++layer)
        {
            std::memcpy(data + layer * 4, texel, 4);
        }
        WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        destination.texture = texture;
        WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
        layout.bytesPerRow = 4;
        layout.rowsPerImage = 1;
        const WGPUExtent3D size{1, 1, layer_count};
        wgpuQueueWriteTexture(m_queue, &destination, data, layer_count * 4, &layout, &size);

        WGPUTextureViewDescriptor view_desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
        view_desc.dimension = dimension;
        view_desc.arrayLayerCount = layer_count;
        WGPUTextureView view = wgpuTextureCreateView(texture, &view_desc);
        OPAL_VERIFY(m_views.PushBack(view) == Opal::ErrorCode::Success, "Out of memory");
        return view;
    }

    static WGPUShaderStage Visibility(u32 stages)
    {
        WGPUShaderStage visibility = WGPUShaderStage_None;
        if ((stages & Rndr::k_baked_stage_vertex) != 0)
        {
            visibility |= WGPUShaderStage_Vertex;
        }
        if ((stages & Rndr::k_baked_stage_fragment) != 0)
        {
            visibility |= WGPUShaderStage_Fragment;
        }
        if ((stages & Rndr::k_baked_stage_compute) != 0)
        {
            visibility |= WGPUShaderStage_Compute;
        }
        return visibility;
    }

    /** The bind group layout, entry for entry from the binding table rndr_bake wrote. */
    WGPUBindGroupLayout CreateLayout()
    {
        Opal::DynamicArray<WGPUBindGroupLayoutEntry> entries;
        for (Rndr::u64 i = 0; i < Baked::k_shader.binding_count; ++i)
        {
            const Rndr::BakedBinding& binding = Baked::k_shader.bindings[i];
            WGPUBindGroupLayoutEntry entry = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
            entry.binding = binding.binding;
            // The stages the table gives, not every stage: WebGPU refuses a writable storage buffer, out_values here,
            // that the vertex stage can see. The compute entry point reads every binding, so each one includes it.
            entry.visibility = Visibility(binding.stages);
            switch (binding.kind)
            {
                case Rndr::BakedBindingKind::UniformBuffer:
                    entry.buffer.type = WGPUBufferBindingType_Uniform;
                    entry.buffer.minBindingSize = binding.min_size;
                    break;
                case Rndr::BakedBindingKind::ReadOnlyStorageBuffer:
                    entry.buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
                    entry.buffer.minBindingSize = binding.min_size;
                    break;
                case Rndr::BakedBindingKind::StorageBuffer:
                    entry.buffer.type = WGPUBufferBindingType_Storage;
                    entry.buffer.minBindingSize = binding.min_size;
                    break;
                case Rndr::BakedBindingKind::Texture:
                    entry.texture.sampleType = WGPUTextureSampleType_Float;
                    entry.texture.viewDimension = binding.texture_shape == Rndr::BakedTextureShape::TextureCube ? WGPUTextureViewDimension_Cube
                                                                                                                  : WGPUTextureViewDimension_2D;
                    break;
                case Rndr::BakedBindingKind::Sampler:
                    entry.sampler.type = WGPUSamplerBindingType_Filtering;
                    break;
            }
            OPAL_VERIFY(entries.PushBack(entry) == Opal::ErrorCode::Success, "Out of memory");
        }
        WGPUBindGroupLayoutDescriptor desc = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
        desc.entryCount = entries.GetSize();
        desc.entries = entries.GetData();
        return wgpuDeviceCreateBindGroupLayout(m_device, &desc);
    }

    static WGPUBindGroupEntry BufferEntry(u32 binding, WGPUBuffer buffer, Rndr::u64 size)
    {
        WGPUBindGroupEntry entry = WGPU_BIND_GROUP_ENTRY_INIT;
        entry.binding = binding;
        entry.buffer = buffer;
        entry.size = size;
        return entry;
    }

    static WGPUBindGroupEntry ViewEntry(u32 binding, WGPUTextureView view)
    {
        WGPUBindGroupEntry entry = WGPU_BIND_GROUP_ENTRY_INIT;
        entry.binding = binding;
        entry.textureView = view;
        return entry;
    }

    static WGPUBindGroupEntry SamplerEntry(u32 binding, WGPUSampler sampler)
    {
        WGPUBindGroupEntry entry = WGPU_BIND_GROUP_ENTRY_INIT;
        entry.binding = binding;
        entry.sampler = sampler;
        return entry;
    }

    void Run()
    {
        const Rndr::u64 out_size = m_expected.values.GetSize() * sizeof(u32);
        WGPUBuffer globals = CreateBuffer("Globals", sizeof(m_globals), WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
        WGPUBuffer frame = CreateBuffer("FrameConstants", sizeof(m_frame), WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
        WGPUBuffer light_list = CreateBuffer("light_list", sizeof(m_light_list), WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst);
        WGPUBuffer out_values = CreateBuffer("out_values", out_size, WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc);
        m_readback = CreateBuffer("readback", out_size, WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst);
        OPAL_VERIFY(m_buffers.PushBack(globals) == Opal::ErrorCode::Success, "Out of memory");
        OPAL_VERIFY(m_buffers.PushBack(frame) == Opal::ErrorCode::Success, "Out of memory");
        OPAL_VERIFY(m_buffers.PushBack(light_list) == Opal::ErrorCode::Success, "Out of memory");
        OPAL_VERIFY(m_buffers.PushBack(out_values) == Opal::ErrorCode::Success, "Out of memory");
        wgpuQueueWriteBuffer(m_queue, globals, 0, &m_globals, sizeof(m_globals));
        wgpuQueueWriteBuffer(m_queue, frame, 0, &m_frame, sizeof(m_frame));
        wgpuQueueWriteBuffer(m_queue, light_list, 0, m_light_list, sizeof(m_light_list));

        WGPUTextureView albedo = CreateTexture(k_albedo_texel, 1, WGPUTextureViewDimension_2D);
        WGPUTextureView sky = CreateTexture(k_sky_texel, 6, WGPUTextureViewDimension_Cube);
        WGPUTextureView detail = CreateTexture(k_detail_texel, 1, WGPUTextureViewDimension_2D);
        WGPUSamplerDescriptor sampler_desc = WGPU_SAMPLER_DESCRIPTOR_INIT;
        m_sampler = wgpuDeviceCreateSampler(m_device, &sampler_desc);

        WGPUShaderSourceWGSL wgsl = WGPU_SHADER_SOURCE_WGSL_INIT;
        wgsl.code = WGPUStringView{Baked::k_shader.code, Baked::k_shader.code_size};
        WGPUShaderModuleDescriptor module_desc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
        module_desc.nextInChain = &wgsl.chain;
        m_module = wgpuDeviceCreateShaderModule(m_device, &module_desc);

        m_layout = CreateLayout();
        WGPUPipelineLayoutDescriptor pipeline_layout_desc = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
        pipeline_layout_desc.bindGroupLayoutCount = 1;
        pipeline_layout_desc.bindGroupLayouts = &m_layout;
        m_pipeline_layout = wgpuDeviceCreatePipelineLayout(m_device, &pipeline_layout_desc);
        WGPUComputePipelineDescriptor pipeline_desc = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        pipeline_desc.layout = m_pipeline_layout;
        pipeline_desc.compute.module = m_module;
        pipeline_desc.compute.entryPoint = View(Rndr::FindBakedEntryPoint(Baked::k_shader, Rndr::BakedStage::Compute));
        m_pipeline = wgpuDeviceCreateComputePipeline(m_device, &pipeline_desc);

        // Through the slots, as the web Canvas binds.
        const WGPUBindGroupEntry entries[] = {
            BufferEntry(Baked::k_globals.binding, globals, sizeof(m_globals)),
            BufferEntry(Baked::k_frame_constants.binding, frame, sizeof(m_frame)),
            BufferEntry(Baked::k_light_list.binding, light_list, sizeof(m_light_list)),
            BufferEntry(Baked::k_out_values.binding, out_values, out_size),
            ViewEntry(Baked::k_albedo.texture_binding, albedo),
            SamplerEntry(Baked::k_albedo.sampler_binding, m_sampler),
            ViewEntry(Baked::k_sky.texture_binding, sky),
            SamplerEntry(Baked::k_sky.sampler_binding, m_sampler),
            ViewEntry(Baked::k_detail.texture_binding, detail),
            SamplerEntry(Baked::k_detail_sampler.binding, m_sampler),
        };
        WGPUBindGroupDescriptor group_desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
        group_desc.layout = m_layout;
        group_desc.entryCount = sizeof(entries) / sizeof(entries[0]);
        group_desc.entries = entries;
        m_group = wgpuDeviceCreateBindGroup(m_device, &group_desc);

        WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(m_device, nullptr);
        WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(encoder, nullptr);
        wgpuComputePassEncoderSetPipeline(pass, m_pipeline);
        wgpuComputePassEncoderSetBindGroup(pass, 0, m_group, 0, nullptr);
        wgpuComputePassEncoderDispatchWorkgroups(pass, 1, 1, 1);
        wgpuComputePassEncoderEnd(pass);
        wgpuCommandEncoderCopyBufferToBuffer(encoder, out_values, 0, m_readback, 0, out_size);
        WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
        wgpuQueueSubmit(m_queue, 1, &commands);
        wgpuCommandBufferRelease(commands);
        wgpuComputePassEncoderRelease(pass);
        wgpuCommandEncoderRelease(encoder);

        WGPUBufferMapCallbackInfo callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
        callback.mode = WGPUCallbackMode_AllowSpontaneous;
        callback.callback = &OnMapped;
        callback.userdata1 = this;
        wgpuBufferMapAsync(m_readback, WGPUMapMode_Read, 0, out_size, callback);
    }

    static void OnMapped(WGPUMapAsyncStatus status, WGPUStringView message, void* userdata, void*)
    {
        auto* test = static_cast<BakeTest*>(userdata);
        if (status != WGPUMapAsyncStatus_Success)
        {
            PrintMessage("mapping the readback buffer", message);
            ++test->m_failed;
            test->Finish();
            return;
        }
        test->Compare();
        test->Finish();
    }

    void Compare()
    {
        const Rndr::u64 count = m_expected.values.GetSize();
        const auto* actual = static_cast<const u32*>(wgpuBufferGetConstMappedRange(m_readback, 0, count * sizeof(u32)));
        for (Rndr::u64 i = 0; i < count; ++i)
        {
            const bool ok = actual != nullptr && actual[i] == *m_expected.values[i];
            float wrote = 0.0f;
            float read = 0.0f;
            std::memcpy(&wrote, &*m_expected.values[i], sizeof(wrote));
            if (actual != nullptr)
            {
                std::memcpy(&read, &actual[i], sizeof(read));
            }
            std::printf("%s value %llu, %s [wrote 0x%08x (%g), read 0x%08x (%g)]\n", ok ? "PASS" : "FAIL", static_cast<unsigned long long>(i),
                        *m_expected.names[i], *m_expected.values[i], static_cast<double>(wrote), actual != nullptr ? actual[i] : 0u,
                        static_cast<double>(read));
            if (ok)
            {
                ++m_passed;
            }
            else
            {
                ++m_failed;
            }
        }
        wgpuBufferUnmap(m_readback);
    }

    void Finish()
    {
        std::printf("DONE %u passed, %u failed\n", m_passed, m_failed);
    }

    Baked::Globals m_globals{};
    Baked::FrameConstants m_frame{};
    Baked::Light m_light_list[2]{};
    Expected m_expected;

    WGPUInstance m_instance = nullptr;
    WGPUAdapter m_adapter = nullptr;
    WGPUDevice m_device = nullptr;
    WGPUQueue m_queue = nullptr;
    WGPUShaderModule m_module = nullptr;
    WGPUBindGroupLayout m_layout = nullptr;
    WGPUPipelineLayout m_pipeline_layout = nullptr;
    WGPUComputePipeline m_pipeline = nullptr;
    WGPUBindGroup m_group = nullptr;
    WGPUSampler m_sampler = nullptr;
    WGPUBuffer m_readback = nullptr;
    Opal::DynamicArray<WGPUBuffer> m_buffers;
    Opal::DynamicArray<WGPUTexture> m_textures;
    Opal::DynamicArray<WGPUTextureView> m_views;
    u32 m_passed = 0;
    u32 m_failed = 0;
};

}  // namespace

int main()
{
    // Lives as long as the page: the callbacks that run the test arrive after main has returned.
    static BakeTest test;
    test.Start();
    return 0;
}

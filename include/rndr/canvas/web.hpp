#pragma once

// What the web Canvas adds to the public headers: WebGPU objects held one reference at a time, and the callback an
// asynchronous read hands its bytes to. Only the web build includes this; its WebGPU C API is emscripten's emdawnwebgpu
// port, whose flags Rndr passes on to everything that links it.

#include <webgpu/webgpu.h>

#include "opal/container/dynamic-array.h"
#include "opal/container/expected.h"
#include "opal/container/function.h"

#include "rndr/error-codes.hpp"
#include "rndr/types.hpp"

namespace Rndr::Canvas
{

/** One reference to a WebGPU object. Moving hands it over, and destroying the holder releases it. */
template <typename T, void (*k_release)(T)>
class WebHandle
{
public:
    WebHandle() = default;
    explicit WebHandle(T handle) : m_handle(handle) {}
    ~WebHandle() { Reset(); }

    WebHandle(const WebHandle&) = delete;
    WebHandle& operator=(const WebHandle&) = delete;
    WebHandle(WebHandle&& other) noexcept : m_handle(other.m_handle) { other.m_handle = nullptr; }
    WebHandle& operator=(WebHandle&& other) noexcept
    {
        if (this != &other)
        {
            Reset(other.m_handle);
            other.m_handle = nullptr;
        }
        return *this;
    }

    /** Release the object held, if any, and hold @p handle instead. */
    void Reset(T handle = nullptr)
    {
        if (m_handle != nullptr)
        {
            k_release(m_handle);
        }
        m_handle = handle;
    }

    [[nodiscard]] T Get() const { return m_handle; }
    [[nodiscard]] bool IsValid() const { return m_handle != nullptr; }

private:
    T m_handle = nullptr;
};

using WebInstance = WebHandle<WGPUInstance, &wgpuInstanceRelease>;
using WebDevice = WebHandle<WGPUDevice, &wgpuDeviceRelease>;
using WebQueue = WebHandle<WGPUQueue, &wgpuQueueRelease>;
using WebSurface = WebHandle<WGPUSurface, &wgpuSurfaceRelease>;
using WebBuffer = WebHandle<WGPUBuffer, &wgpuBufferRelease>;
using WebTexture = WebHandle<WGPUTexture, &wgpuTextureRelease>;
using WebTextureView = WebHandle<WGPUTextureView, &wgpuTextureViewRelease>;
using WebSampler = WebHandle<WGPUSampler, &wgpuSamplerRelease>;
using WebShaderModule = WebHandle<WGPUShaderModule, &wgpuShaderModuleRelease>;
using WebBindGroupLayout = WebHandle<WGPUBindGroupLayout, &wgpuBindGroupLayoutRelease>;
using WebPipelineLayout = WebHandle<WGPUPipelineLayout, &wgpuPipelineLayoutRelease>;
using WebBindGroup = WebHandle<WGPUBindGroup, &wgpuBindGroupRelease>;
using WebRenderPipeline = WebHandle<WGPURenderPipeline, &wgpuRenderPipelineRelease>;
using WebComputePipeline = WebHandle<WGPUComputePipeline, &wgpuComputePipelineRelease>;

/** What an asynchronous read delivers: the bytes, tightly packed, or what went wrong on the GPU's side. */
using ReadResult = Opal::Expected<Opal::DynamicArray<u8>, ErrorCode>;

/**
 * Called once with the result of an asynchronous read, from the browser's event loop after the GPU finished the copy.
 * A read that reported an error when it was asked for never calls it.
 */
using ReadCallback = Opal::Function<void(ReadResult), 64>;

}  // namespace Rndr::Canvas

# Forge (Vulkan) API

Forge is the lower level of the two rendering APIs in this repository. It is a thin, owning wrapper over
Vulkan: every type holds one Vulkan handle, is move-only, and releases the handle in its destructor.

This document covers the conventions that hold across the whole API: how long objects live and what they
hold on to, what a frame looks like, how data gets to the device and back, and how failures are reported.

---

## The empty state

Every type has a default constructor that produces an *empty* object: it holds no Vulkan handle, owns
nothing, and its destructor does nothing. This exists so the types can live in containers and as members
that are filled in later - `Opal::DynamicArray<Fence>`, the depth texture of a swap chain - not as a
two-phase initialization step. There is no method to call on an empty object to fill it in; assign a created
one over it instead.

Everything else is built by a static `Create` that hands back `Opal::Expected<T, ErrorCode>`, so an object
that exists is one that was created successfully. A constructor cannot report anything without throwing, and
Forge does not throw - see the error handling section below.

`IsValid()` reports whether an object holds a handle. Every type has it, and it always answers the same
question: false for a default-constructed object, false after `Destroy()`, false for the source of a move,
true otherwise.

A method that reports answers `ErrorCode::InvalidArgument` on an empty object. The accessors do not: they
return null handles and dereference references that are not there, so `IsValid()` is still the guard rather
than a Vulkan handle comparison at the call site.

`Destroy()` is idempotent and is what the destructor calls, so releasing early is always safe.

---

## Object lifetimes

Every object owns its handle and releases it in its destructor. Nothing is reference counted, and there is
no deferred deletion queue: when a `Buffer` goes out of scope, its memory is freed right there.

An object does *not* own what it was created from. It keeps a reference - the device, the pool a descriptor
set came from, the queue a command buffer was allocated on - and that reference does not keep the other
object alive. Everything therefore has to outlive what was created from it. Declaring objects in the order
they are created gives that for free, since C++ destroys them in reverse:

```cpp
GraphicsContext context{...};       // destroyed last
Device device{...};
Buffer buffer{device, ...};         // destroyed first
```

The references that are easy to miss:

- Every resource holds the `Device`, and the device holds the `GraphicsContext` that made its instance.
- `DescriptorSet` holds its `DescriptorPool`, and a set is invalid once the pool is reset or destroyed.
- `TextureView` holds the `Texture` it was taken from, and reads that texture's tracked layouts rather than
  keeping any of its own. A view written into a descriptor set has to outlive every use of the set, the
  same as a texture.
- `CommandBuffer` holds the `DeviceQueue` whose command pool it came from.
- `SwapChain` holds the `Surface`, which holds the window.
- `FrameContext` holds the swap chain and both queues.
- The samplers baked into a `DescriptorSetLayoutDesc::Binding` are held by reference and have to outlive the
  layout and every set allocated from it.

### A device before any window

Everything a swap chain needs is decided at device creation - the present queue's family and the
swap chain extension - and the usual way to decide both is the surface in `DeviceDesc::surface`.
That couples the device to a window: surface needs window, window needs the platform layer, so an
application that wants its device first - an engine whose UI library will create the windows -
cannot name one.

`DeviceDesc::enable_presentation` breaks the coupling. It asks for the present queue and the
extension without a surface: the family comes from the platform's surface-free query
(`vkGetPhysicalDeviceWin32PresentationSupportKHR` on Windows; on Linux the XCB query needs a
window's connection, so the graphics family stands in), and whether that family can present to a
*particular* surface is verified when a swap chain is created over one - `SwapChain` checks
`vkGetPhysicalDeviceSurfaceSupportKHR` against the device's present family either way, which also
covers a second window whose surface the device never saw. A surface in the desc answers the same
question more precisely and wins when both are given.

`Device::CanPresentTo` is that check on its own, for a surface that arrives after the device. It is
the `vkGetPhysicalDeviceSurfaceSupportKHR` the swap chain runs anyway, so nothing has to call it -
what it buys is the failure landing where the window is created rather than at the first swap chain,
which is the difference between "this window cannot be presented to" and a swap chain that will not
build. A device created without presentation answers false rather than failing.

The device presents to no surface of its own, and there is nothing to switch between windows: a
surface belongs to the `SwapChain` built over it, and one device drives as many swap chains as there
are windows - a `Surface`, a `SwapChain` and a `FrameContext` each, all on the same queues.

### More than one context

`GraphicsContext` is the one object that is not only its own. Forge dispatches through volk, which keeps a
single set of function pointers for the whole process: `volkInitialize` loads them and `volkFinalize` nulls
them and unloads the library. Neither counts its callers, so Forge counts the contexts and only the last one
out tears volk down. Destroying a second context no longer takes the first one down with it.

What is left is `volkLoadInstance`, which points the global instance *and* device tables at whichever
instance was created most recently. Two live contexts therefore share one table, and the older one
dispatches through the newer one's instance. It works, because the loader's entry points are trampolines
that dispatch on the handle they are given, but it is not something to rely on. Creating a second context
while one is live logs a warning saying so. Prefer one context per process; the reason to want a second is
usually a second *device*, which one context makes as many of as you like.

### Waiting before destroying

The other half of a lifetime is the device. Releasing an object the device is still reading is a use after
free that no validation layer catches reliably, so work has to be finished first:

- Per frame, that is what the fence of the frame is for; `FrameContext` already waits on it before it reuses
  a slot.
- At shutdown, `Device::WaitForAll()` waits for everything, and `DeviceQueue::WaitIdle()` for one queue.
  `FrameContext::Destroy()` calls the first one itself, so an application that uses one only has to make
  sure its own resources outlive the frame context.

### Moves

Every type is move-only. A move transfers the handle and everything that goes with it, and leaves the source
empty - `IsValid()` false, destructor does nothing. Moving is cheap and always safe; the source is simply
not usable afterwards.

Two cases are worth knowing because they are not obvious. Moving a `Device` re-points the queues it owns
back at the new object, since each queue holds a reference to its device. Moving a `Buffer` carries its
mapped pointer, so the mapping follows the object rather than staying with the corpse.

### What the swap chain owns

`SwapChain` owns its textures, and `Recreate()` replaces all of them. Anything cached about it - a view,
the texture count, the extent - is stale afterwards. That is why acquire and present report
`SwapChainStatus::OutOfDate` on the value side rather than as an error: it is a signal to drop what was
cached, not a failure.
Applications using `FrameContext` do not see this at all, since it re-reads what it needs each frame.

The swap chain also remembers which texture it handed out. `AcquireTexture` records it,
`GetCurrentColorTexture()` hands it back, and `Present` takes no index because the swap chain already knows
which one it is - so an index never has to be threaded through a frame. `HasAcquiredTexture()` is true only
between the two, and asking for the texture outside that pair reports rather than returning a stale one.

A depth texture is optional: `SwapChainDesc::use_depth` is on by default, and a swap chain made without one
has an empty depth texture. Ask `HasDepth()`, and leave `RenderingDesc::depth_attachment` absent when it
answers false - an attachment that is present and names no texture is refused, since absent is what "no
depth" is spelled as.

What was presented can be read back, but only when the swap chain was asked for it.
`SwapChainDesc::allow_readback` adds `TransferSource` to the color textures, and it is off by default -
a frame that only presents has no use for the usage, and it can cost the driver a compression path. A
surface that does not offer it is refused rather than handing back textures whose desc claims a usage their
images do not have. The windowed tests are what it exists for; copy the swap chain texture inside the
frame that drew it rather than reading it after the present, which races the presentation engine.

### When a present reaches the display

A swap chain can say when each present it made reached the display: the moment the first pixel of the presented
texture went out to it, on the clock `Opal::GetSeconds` reads. A video player shows each picture that much early, and
anything that wants to know how far behind its frames are can ask the same. It comes from `VK_EXT_present_timing`,
which `DeviceFeatures::present_timing` enables along with `VK_KHR_present_id2` and `VK_KHR_calibrated_timestamps`. Like
every feature it is turned on wherever it is supported, but only on a device that presents and on an instance with
`VK_KHR_get_surface_capabilities2`, which the context takes wherever the loader offers it
(`GraphicsContext::HasSurfaceCapabilities2`).

- A swap chain is timed when the device has the feature and its surface reports the stage, first pixel out or, where
  that is missing, first pixel visible. `HasPresentTiming` says whether it is, settled again each time the swap chain is
  made.
- Each present gets an id, counted from 1 over the swap chain's life; `GetLastPresentId` gives the last one.
  `TakePresentTimes` hands out the times of the presents reported since the last call, oldest first, each with its id,
  so a caller pairs them with whatever it remembered about the frame. A present the display never shows is never
  reported.
- The times are reported in one of the swap chain's time domains. One the host's clock reads -
  QueryPerformanceCounter on Windows, `CLOCK_MONOTONIC` elsewhere - is taken as it is. The NVIDIA driver offers only
  the swap chain's own, in nanoseconds, so it is read against the host's clock with `vkGetCalibratedTimestampsKHR`,
  once when it is chosen and again each second, which keeps the drift between the two below what a frame cares about.
- The presentation engine keeps a report until it is taken, in a queue of sixteen. `Present` takes what is there
  before each present, so a caller that never asks still never fills it. A window that is never scanned out, kept
  hidden or covered, never has its presents reported; once sixteen wait, presents go out untimed until reports come
  again, rather than failing with `VK_ERROR_PRESENT_TIMING_QUEUE_FULL_EXT`.

On the desktop's RTX 5060 Ti a window on a 60 Hz and on a 75 Hz monitor measured about six refreshes from a tick to
the first pixel out, through FIFO and the desktop compositor. Present timing can also ask for a present to be shown at
a time (`presentAtAbsoluteTime`, `presentAtRelativeTime`); Forge does not use that.

---

## The frame loop

`FrameContext` owns the parts of a frame that are the same in every application: a fence, a command buffer
and a texture-ready semaphore per frame in flight, a render-finished semaphore per swap chain texture, and the
order in which acquire, submit and present have to happen.

```cpp
auto frame_context_result = FrameContext::Create(device, swap_chain, graphics_queue, present_queue,
                                                {.frames_in_flight = 2});
...
FrameContext frame_context = std::move(frame_context_result.GetValue());

while (!window->IsClosed())
{
    application->ProcessSystemEvents();

    auto begin_status = frame_context.BeginFrame();
    if (!begin_status.HasValue() || begin_status.GetValue() != SwapChainStatus::Success)
    {
        continue;  // the swap chain was rebuilt, or no texture came free in time; nothing was recorded
    }

    CommandBuffer& command_buffer = frame_context.GetCommandBuffer().GetValue();
    Texture& color_texture = frame_context.GetColorTexture().GetValue();
    // The preset reads the layout off the texture, so what that reported rides through the command.
    command_buffer.CmdTextureBarrier(TextureBarrier::ToColorAttachment(color_texture));
    command_buffer.CmdBeginRendering({.render_area_extent = frame_context.GetRenderSize(),
                                     .color_attachments = {{.texture = color_texture, ...}}});
    ...
    command_buffer.CmdEndRendering();

    frame_context.EndFrame();
}
```

`BeginFrame` waits for the slot this frame is about to reuse, acquires a texture, and begins the command
buffer, so what comes back is already recording. `EndFrame` transitions the texture to `Present`, ends the
command buffer, submits it against the right semaphores, and presents.

Every recorded command reports, and a refused one has already said why in the log, so a loop that means to
render regardless leaves the codes alone. A loop that acts on them keeps the first one instead.

Resizing and minimizing are ordinary outcomes rather than errors. `BeginFrame` answering `OutOfDate` means
the swap chain has already been rebuilt, nothing was recorded, the fence of that slot was not reset and the
frame index did not advance - there is nothing to undo, so the loop just continues. `NotReady` is skipped
the same way: no texture came free within `SwapChainDesc::acquire_timeout`, which is forever unless the
swap chain was made with a shorter one, and the swap chain itself is unchanged. A window with no client
area, as while minimized, has no swap chain at all; `swap_chain.IsValid()` says so, and an application that
does not want to spin should idle for a frame.

Anything the application keeps one of per frame in flight - a uniform buffer, a descriptor set - is indexed
by `frame_context.GetFrameIndex()`. `EndFrame` moves the texture to `ImageLayout::Present` from whatever
layout the frame left it in, which the texture tracks, and leaves a frame that already made that transition
alone.

Work that happens once rather than per frame - uploading a mesh, generating mips - does not belong in this
loop. `ImmediateSubmit` from `rndr/forge/transfer.hpp` records, submits and waits in one call.

---

## Getting data in and out

Where a buffer's memory lives is decided by `BufferDesc::host_access`, and it decides which way of filling
the buffer works:

- `HostAccess::SequentialWrite`, the default, is memory the host writes and never reads. `Buffer::Update`
  writes into it directly. Reading it back is possible in principle and slow enough to be a bug, so
  `Buffer::Read` refuses such a buffer with `ErrorCode::InvalidArgument`.
- `HostAccess::Random` is cached memory. Both `Update` and `Read` work, which is what a readback wants.
- `HostAccess::None` may land in memory the host cannot map at all, which is the fastest for the device.
  `Update` and `Read` both refuse it, and the buffer is filled and read through the staging helpers instead.

`host_access` is a request, not a placement. The allocator weighs it against the buffer's usage and what the
device has: `SequentialWrite` on a buffer the device also reads prefers device local memory the host can map,
which is the BAR window on a discrete GPU, and falls back to system memory when there is none or it is full;
`Random` prefers cached system memory. `Buffer::GetMemoryInfo` and `Texture::GetMemoryInfo` say where an
allocation actually landed - the `MemoryPropertyBits` of its memory type, the type and heap index, and the size
of the heap, which is what tells a 256 MB BAR window from resizable BAR. Both are empty for an object with no
allocation of its own, such as a texture wrapping a swap chain image.

Where the fallback is not acceptable, `BufferDesc::require_device_local` makes device local memory a requirement:
creation fails with `ErrorCode::FeatureNotSupported` on a device that has none the buffer can use, and with
`ErrorCode::OutOfMemory` when the heap is full, rather than landing in system memory. Combined with host access it
asks for the BAR window, which is how a caller finds out whether writing straight into VRAM is possible here or
the staging path is needed.

`UploadToBuffer`, `ReadBackBuffer` and `ReadBackTexture` in `rndr/forge/transfer.hpp` do the staging buffer,
the copy, the submit and the wait. They block, which is what setup code wants and what a frame does not.

Non-coherent memory is handled underneath: `Update` flushes and `Read` invalidates, so a write is visible to
the device when it returns and a read sees what the device wrote. Fences carry the rest - waiting on the
fence of a submit makes everything that submit wrote available to the host, so no extra barrier is needed
before reading a buffer the device just filled.

A texture is filled from a `Bitmap` by the `Texture::Create` overload that takes one, which uploads every mip
level the bitmap carries, or generates the whole chain from level zero when asked. `CommandBuffer::CmdGenerateMips` does the same for a
texture that was filled some other way.

---

## Video frames

A decoded video frame is YCbCr in planes, not RGB: NV12 is a full size plane of luma and a half size plane of chroma
pairs, P010 the same with 10 bits in each 16-bit sample, and I420 keeps the two chroma components in planes of their
own. Forge holds such a frame as one texture of a multi-planar `PixelFormat` - `G8_B8R8_2PLANE_420_UNORM`,
`G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16` or `G8_B8_R8_3PLANE_420_UNORM` - and a shader reads it as RGB through a
`SamplerYcbcrConversion`. Vulkan numbers these formats past what `PixelFormat`'s 16 bits hold, so they sit at their
Vulkan value less 1000155000 and `ToVkFormat` puts them back; `GetPlaneCount`, `GetPlaneFormat` and
`GetPlaneDivisor` describe their planes.

The device has to be created with `DeviceFeatures::sampler_ycbcr_conversion`. What a format allows beyond that - which
chroma siting, whether chroma can be rebuilt linearly, how many descriptors one binding of it takes from a pool -
varies by device, and `PhysicalDevice::GetYcbcrFormatSupport` says.

Filling a frame is a copy per plane. A `BufferTextureCopyRegion` names its plane with `ImageAspectBits::Plane0`,
`Plane1` or `Plane2`, and its extent and buffer size are measured in that plane: the chroma plane of a 1920x1080 NV12
frame is 960x540 texels of `R8G8_UNORM`. A copy that names no plane, or one the format does not have, is refused.
Barriers name the whole texture as usual and move every plane together.

Reading it takes three objects that carry the same conversion:

```cpp
const auto conversion = SamplerYcbcrConversion::Create(device, {.format = PixelFormat::G8_B8R8_2PLANE_420_UNORM,
                                                               .model = YcbcrModel::Bt709,
                                                               .range = YcbcrRange::Narrow});
const auto sampler = Sampler::Create(device, {.address_mode_u = ImageAddressMode::Clamp, /* v and w too */}, conversion.GetValue());
const auto view = TextureView::Create(device, frame, conversion.GetValue());
layout_desc.AddBinding(0, DescriptorType::CombinedImageSampler, 1, ShaderTypeBits::Fragment, {&immutable_sampler, 1});
```

The rules Vulkan attaches to them are checked up front, each refused with `ErrorCode::InvalidArgument` and a log line
that names it:

- **The texture.** Two dimensional, one mip level, one layer, one sample, an even width and height, and used only to be
  sampled or copied. It gets no view of its own, since Vulkan allows one only with a conversion; `GetNativeImageView`
  is null, and the plain `TextureView::Create` refuses it.
- **The conversion.** Only for a YCbCr format, and only with siting, filter and reconstruction the format allows.
- **The sampler.** Every address mode `Clamp`, no anisotropy, no comparison or reduction, and `min_filter` and
  `mag_filter` equal to the conversion's `chroma_filter` unless the format allows a separate reconstruction filter.
- **The binding.** A sampler with a conversion is only taken as an immutable sampler of a `CombinedImageSampler`
  binding, so the layout and the pipelines built on it are made for one conversion; a stream with another matrix or
  range needs its own. `DescriptorSet::Update` refuses a conversion sampler written into a binding without one, and a
  view whose conversion is not the one the binding's immutable sampler carries.

The conversion yields R'G'B' still gamma encoded, the way the video carries it. Written to a UNORM target that is what
the display wants; an sRGB target would encode it a second time. HDR content - BT.2020 with the PQ or HLG curve - still
needs tone mapping after the conversion. `samples/video-frame` draws one frame this way in each of the three formats,
Space switching between them.

### Android hardware buffers

On Android a video frame arrives in an `AHardwareBuffer`: `AMediaCodec` decodes into the surface of an `AImageReader`,
and each `AImage` the reader hands out is a buffer the GPU samples where the decoder wrote it. Forge imports such a
buffer as a texture without copying it. The device is created with `DeviceFeatures::android_hardware_buffer`, which
turns on `VK_ANDROID_external_memory_android_hardware_buffer` and `VK_EXT_queue_family_foreign` (what they build on is
core in 1.1), and with `sampler_ycbcr_conversion` for anything but an RGB buffer. Off Android the feature is never
supported.

`GetHardwareBufferProperties` asks the driver about a buffer before it is imported. A buffer is in a format Vulkan
has a name for - `PixelFormat` then says which - or, as a decoder's output usually is, in an *external format*: a
64-bit value only the driver understands. The properties give both, what the format allows a conversion
(`ExternalFormat::support`, read from the buffer's format features rather than from the device), and a conversion
desc with the matrix, the range and the chroma siting the driver suggests. The decoder knows the stream's colour
better than the driver guesses it: the colour standard and range in `AMediaCodec`'s output format override the
suggestion where they are given.

```cpp
const HardwareBufferProperties properties = GetHardwareBufferProperties(device, buffer).GetValue();
SamplerYcbcrConversionDesc desc = properties.suggested_conversion;  // format Undefined, external_format set
const auto conversion = SamplerYcbcrConversion::Create(device, desc);
const auto sampler = Sampler::Create(device, {.min_filter = desc.chroma_filter, .mag_filter = desc.chroma_filter, /* Clamp */}, conversion.GetValue());
const auto texture = Texture::Create(device, buffer);
const auto view = TextureView::Create(device, texture.GetValue(), conversion.GetValue());
```

`Texture::Create` from a buffer creates the image with the external memory flags - with `PixelFormat::Undefined` and
the external format chained when only the driver knows the format - and imports the buffer's memory into a dedicated
allocation of its own, outside VMA. The usage is `Sampled` alone, so copies and barriers into other layouts are
refused the way they are for any texture without the usage. An external-format texture, like a YCbCr one, has no view
of its own, and `GetExternalFormat` says which value it was imported with. A conversion over an external format takes
`format = PixelFormat::Undefined` and `external_format` from the properties, applies the component swizzle the
driver gives, and is checked against the buffer's format features; a view checks that its conversion is for the
texture's external format, and a sampler that its filters are what that format allows. That last one matters more
here than on the desktop: an external format often allows no linear filtering at all
(`YcbcrFormatSupport::linear_filter`), and a sampler whose min, mag or mip filter is `Linear` - `SamplerDesc`'s
default - then breaks a rule Vulkan only checks at draw time. The suggested conversion's chroma filter is linear only
where both linear filters are allowed. Where the buffer's format has a name, the import is checked against what the
device reports it can import; an external format has no such query.

The rest of what was said of a YCbCr frame holds: the sampler goes into the layout as an immutable sampler, so the
layout and the pipeline are built for one external format and one colour. A stream keeps one external format for its
frames, but a new decoder, or a stream that changes resolution, can hand out another, and then they are built again.
Vulkan has no query for how many descriptors a combined image sampler of an external format takes, so a pool is sized
for three per descriptor, which covers a format of up to three planes.

**Lifetime.** The texture holds a reference to the buffer through Vulkan for as long as it lives, but nothing in it
keeps the decoder from writing into that buffer again: the `AImage` it came in is kept until a fence says the GPU has
finished every frame that read it, and only then deleted, which gives the buffer back to the reader. A decoder cycles
through a fixed set of buffers - more than the reader's image count: seventeen on the emulator for a reader of six -
so importing each once and keeping the texture, the view and the descriptor set by buffer is what a player does, with
room for more buffers than it expects; Forge does not cache. A cached buffer is kept with a reference of the caller's own
(`AHardwareBuffer_acquire`), so that its pointer is not reused for another buffer while it is a key.

**Ownership.** The decoder writes the buffer outside Vulkan, so each frame that samples it acquires it from
`k_foreign_queue_family` first and releases it back after: `TextureBarrier::AcquireFromForeign(texture, queue)` before
the pass, `TextureBarrier::ReleaseToForeign(texture, queue)` after it. The acquire's old layout is `Undefined`
whatever the texture tracks, since the writer leaves it in no layout Vulkan knows; coming from the foreign family that
keeps the contents rather than discarding them, which the test card below checks. A barrier naming the foreign family
on a device without the feature is refused.

`samples/android-video` draws both kinds: a test card the CPU writes into a YUV buffer of its own
(`AHARDWAREBUFFER_FORMAT_Y8Cb8Cr8_420`, the picture `samples/video-frame` draws), and a clip pushed to the app's
external files directory, decoded by `AMediaCodec` into an `AImageReader` and played in a loop; a tap switches between
them. It builds as an APK beside `modern_vulkan`, debuggable with the validation layer:

    builder run --platform=android --arch=x64 -Dforge=true -Dforge-validation=true android_video   # the emulator; --arch=arm64 for a phone
    adb push clip.mkv /sdcard/Android/data/dev.rndr.androidvideo/files/clip.mkv
    adb shell am start -n dev.rndr.androidvideo/dev.rndr.RndrActivity

Checked on the emulator (API 36, `-gpu host` on an RTX 5060 Ti) on 2026-10-14: the test card and an H.264 clip both
draw right, the clip paced at its 30 frames a second, each of its buffers imported once, through a background and a
return. Both kinds of buffer come as `AHARDWAREBUFFER_FORMAT_Y8Cb8Cr8_420` in an external format (`YV12`'s fourcc).
The validation layer reports `VUID-VkImportAndroidHardwareBufferInfoANDROID-buffer-09863` - import not supported - for
every import, and nothing else. The driver reports importing `G8_B8R8_2PLANE_420_UNORM` from such a buffer as
supported, and the frames import and draw, so the report looks like the layer's own query rather than the import; a
phone is what settles it.

---

## Video decode

Forge decodes video through Vulkan Video on a decode queue: it wraps the objects and commands, and checks what Vulkan
requires of them. Reading a codec's bitstream is the caller's - parameter sets and slice headers arrive already parsed,
as the `StdVideo*` structures Vulkan defines - and so is deciding which reference picture goes in which slot. H.264,
H.265 and AV1 each have their session parameters and their part of the decode command.

**The device.** `DeviceDesc::use_decode_queue` takes a decode queue and `decode_codecs` names the codecs it has to
decode, all on one family: the video extensions and one per codec are enabled with it, and a device whose decode queues
cannot is passed over by `SelectPhysicalDevice`. `PhysicalDevice::GetVideoCodecOperations` says what each family decodes.

**What a profile decodes.** A `VideoProfile` is the codec, its profile (`profile_idc` for H.264 and H.265, `seq_profile`
for AV1), the bit depth and, for AV1 alone, whether the device applies film grain (`film_grain`, Vulkan's
`filmGrainSupport`); a device may offer an AV1 profile with film grain and without, and everything made for one is made
for it and not the other. `GetVideoDecodeCapabilities` answers for one: the picture sizes, the reference slots, the bitstream alignments,
the formats reference and output pictures can have, and whether the output is written into the reference picture image
(`dpb_and_output_coincide`) or into an image of its own (`dpb_and_output_distinct`).

**Resources.** A bitstream buffer has `BufferUsageBits::VideoDecodeSource`, reference picture textures
`TextureUsageBits::VideoDecodeDpb` and output textures `VideoDecodeDestination`, each with `video_profile` set to the
stream's - Vulkan creates them for a profile. A decode reads and writes pictures through views with that usage in
`TextureViewDesc::usage`; such a view of a YCbCr texture is not sampled and needs no conversion. Sampling the output
afterwards is the conversion sampler of the section above. Each reference picture is a texture of its own, since a YCbCr
texture has one layer. `TextureBarrier::ToVideoDecodeDestination` and `ToVideoDecodeDpb` move textures into the decode
layouts, and `PipelineStageBits::VideoDecode` with `VideoDecodeRead` and `VideoDecodeWrite` name the decode in a barrier.

**Session and parameters.** A `VideoSession` holds the decoder's state for one stream, in memory the device asks for and
Forge binds; its desc is refused when it asks for more than the capabilities allow. `VideoSessionParameters::CreateH264`
keeps the stream's SPS and PPS, and `AddH264` takes those a stream brings later; `CreateH265` and `AddH265` do the same with
VPS, SPS and PPS. A set is given once: a changed set needs parameters of their own. An H.264 set is named by its id, an
H.265 SPS by its VPS id and its own and an H.265 PPS by those and its own, as Vulkan keys them. `CreateAv1` keeps an AV1
stream's one sequence header, with the colour config it points at and the timing info when it says there is one; it is
refused when its profile, bit depth or chroma format is not the session's, which decodes 4:2:0 only. AV1 parameters take
nothing after they are made - Vulkan does not update them (`VUID-vkUpdateVideoSessionParametersKHR-videoSessionParameters-09260`),
so `AddH264` and `AddH265` refuse them - and a new sequence header needs parameters of its own. An AV1 coding scope cannot
go without its parameters, even to reset the session.

**Decoding.** On a command buffer of the decode queue, `CmdBeginVideoCoding` opens a scope over the session, the
parameters and every reference slot its decodes touch; `CmdResetVideoCoding` resets the session, which its first scope
has to; `CmdDecodeVideo` decodes one picture from a bitstream range into an output, keeping it in a setup slot when
later pictures refer to it; `CmdEndVideoCoding` closes the scope. `VideoDecodeDesc::slice_offsets` says where each H.264
slice or H.265 slice segment starts, and the codec's picture information and each slot's reference information go beside
it (`h264_picture` and `h264_reference`, `h265_picture` and `h265_reference`, `av1_picture` and `av1_reference`). An H.265
picture's reference picture set names DPB slots, so each slot in `RefPicSetStCurrBefore`, `RefPicSetStCurrAfter` and
`RefPicSetLtCurr` has to be one of the decode's references, which `CmdDecodeVideo` checks.

An AV1 decode has no slices. `av1_frame_header_offset` is where its frame header OBU starts in the bitstream range, and
`av1_tile_offsets` and `av1_tile_sizes` where each tile starts and how long it is, all inside the range. Its seven
references, LAST_FRAME to ALTREF_FRAME, are named by slot in `av1_reference_name_slots`, -1 for one the frame does not
use; each slot named is one of `references`, and each of `references` is named, as Vulkan requires both ways. Several names
may share a slot, since several of AV1's eight reference frames can be one picture. `av1_picture` points at the frame
header's structures - the tile info with its four arrays, the quantization, the loop filter and the global motion always,
the segmentation when it is enabled, the film grain when `apply_grain` is set, CDEF and loop restoration when the sequence
header enables them - and `CmdDecodeVideo` refuses a picture without one it needs, or with no tile columns or rows or more
than 64 of either. It copies them all into the command buffer, the tile info's arrays included, for the reason the NVIDIA
notes below give, so what the caller passed may go as soon as the call returns. A picture that applies film grain needs a
profile with `film_grain`, and is written to an output apart from its setup slot, which keeps the picture without the
grain for the frames that refer to it: Vulkan requires that (`VUID-vkCmdDecodeVideoKHR-pDecodeInfo-09249`) and allows it
on a device whose output otherwise coincides with the slot (`-07141`), which is all NVIDIA offers for AV1, with film grain
or without. A decode outside a scope, on a queue that does not
decode the codec, from a buffer or a range that breaks the session's rules, or with more references than it takes, is
refused. The decoded picture moves to the graphics queue by a queue family ownership transfer: a barrier with
`source_queue_family` and `destination_queue_family` set, recorded on both queues. Read or copy it there: on NVIDIA's
616.56 driver, copying a decoded picture to a buffer on the decode queue crashes the driver at submit, though the family
reports transfer support and the validation layer has nothing to say.

**Whether a decode succeeded.** A device decodes whatever bitstream it is given without a Vulkan error, so the answer
comes from a status query. A `VideoStatusQueryPool` is made for the session's profile, on a device whose decode queue
reports result status (`PhysicalDevice::SupportsQueryResultStatus`); `CmdResetQueryPool` resets it outside a coding scope,
`VideoDecodeDesc::status_query_pool` and `status_query` name the query a decode writes into, and `GetStatus` or
`TryGetStatus` read back `Complete`, `Error` or, before the device is done, `NotReady`. A pool for another profile, or a
query past the pool, is refused. On NVIDIA's 616.56 driver the query says less than it could: a buffer of zeros decoded as
an IDR picture comes back `Complete`, the driver printing `GP or MB timer timeout occurred` to the console, and so do
pictures decoded from the wrong references.

A device writes the decoded picture either into an output texture of its own (`dpb_and_output_distinct`) or into the
reference picture's slot (`dpb_and_output_coincide`, the only mode NVIDIA offers for H.264). In the second, every
picture needs a slot, its output view is the slot's view with both decode usages, and a picture nothing refers to frees
its slot once it has been read.

**What the NVIDIA driver does differently.** Three things on the 616.56 driver, none of which the validation layer
reports:

- It reads the structures of `vkCmdDecodeVideoKHR` - the picture information, the slice offsets, the reference slots and
  their `StdVideoDecodeH264ReferenceInfo` - again when the command buffer is submitted, where Vulkan lets them go when the
  call returns. Released memory that has been reused crashes it inside the submit (`nvoglv64.dll`, a read of address 0)
  or gives a wrong picture, after a few dozen to a few hundred pictures and at a different one each run. So
  `CmdDecodeVideo` copies what it hands Vulkan into the command buffer, which keeps it until the buffer is recorded again,
  reset or freed - the same lifetime as the framebuffers of its passes. The validation layer, when it wraps handles,
  hands the driver copies of its own, released as the call returns; `GraphicsContext::Create` turns that off through
  `VK_EXT_layer_settings` (`unique_handles`), and warns when the layer does not offer the extension.
- It builds the initial H.264 reference lists from `StdVideoDecodeH264ReferenceInfo::FrameNum` as given, without
  FrameNumWrap: once `frame_num` wraps, a reference from before the wrap sorts above the newer ones and the picture comes
  out wrong. It does wrap the value when it applies `ref_pic_list_modification`. A short-term reference handed over as
  FrameNumWrap plus MaxFrameNum - the `frame_num` after the wrap, MaxFrameNum more before it - decodes right on this driver
  and on one that wraps the value itself.
- It does not decode an H.264 picture with a long-term reference among its references: the output is a copy of the first
  picture of its reference list, and the status query still says `Complete`. What the reference carries makes no
  difference - its `FrameNum`, its place in the references, how its slot was set up - only
  `used_for_long_term_reference` does. FFmpeg's Vulkan decoder fails the same conformance streams (MR1_BT_A, MR2_TANDBERG_E,
  MR4_TANDBERG_C) on the same pictures, while the same hardware through NVDEC decodes MR1_BT_A and MR2_TANDBERG_E bit for
  bit, so it is the Vulkan driver and not the decoder. Long-term references are rare outside conferencing streams; x264
  does not write them unless asked. H.265's long-term references decode right on the same driver.

What is not there yet: reference pictures as layers of one texture, and AV1's inline session parameters, which
`VK_KHR_video_maintenance2` allows in place of parameters made again for each new sequence header.

---

## Parameters and references

References at the API surface are plain C++ references. `Opal::Ref` appears only where a reference has to be
*stored*: as a member, as a field of a desc, or as the element type of a container, none of which can hold a
plain reference.

- An argument the call only reads is `const T&`. An argument the call mutates, or submits work to, is `T&` -
  `SwapChain::Present` takes `DeviceQueue&` because `DeviceQueue::Submit` is non-const.
- A constructor that keeps a reference to its argument still takes `const T&`; that it stores an
  `Opal::Ref<const T>` internally is an implementation detail, and every Forge constructor already takes its
  device this way.
- A range of objects is `Opal::ArrayView<const T>`, by value. `ArrayView` is already a view, so a reference to
  one buys nothing, and `const` on the element type says the call does not write through it. When the range is
  of objects rather than values, the element type is `Opal::Ref<const T>`, since an array of references is not
  a thing - `CommandBuffer::CmdBindDescriptorSets` and `Pipeline::CreatePipelineLayout` both look like this.
- A getter that hands back an object the callee owns returns `T&`, not `Opal::Ref<T>`. Where the object may
  be absent - `Device::GetQueue` on a device created without that family - it is
  `Opal::Expected<T&, ErrorCode>`, which is Opal's own shape for a reference that may not be there.

`Opal::Ref` is move-only, so taking one by value forces every call site to write `.Clone()` for a reference
that is only read during the call. That is what this convention removes.

---

## How much Vulkan is visible

Forge is a wrapper, not a passthrough. Everything a desc asks for is named in Forge's own vocabulary -
`BufferUsageBits`, `TextureUsageBits`, `SampleCount`, `PresentMode`, `ColorSpace`, `TextureDimension`,
`TextureViewType` - so filling one in never requires reaching for a `Vk` enum.

That vocabulary is split across two headers by what the type describes, not by who uses it:

- `rndr/forge/types.hpp`, namespace `Rndr::Forge`, holds the types that are Vulkan concepts: `ImageLayout`,
  `ImageAspectBits`, `ImageSubresourceRange`, `PipelineStageBits`, `PipelineStageAccessBits` and the usage
  masks above. An OpenGL renderer has no use for them.
- `rndr/graphics-types.hpp`, namespace `Rndr`, keeps what any graphics API would recognize - `PixelFormat`,
  `ShaderTypeBits`, `IndexSize`, `Comparator`, `BlendFactor`, `SamplerDesc` - and is shared with Canvas.

The values of the flag enums mirror the Vulkan values they map to, so translating a mask is a cast. The
plain enums are translated by a `ToVk*` switch in the source file that needs them, which is why a value with
no Vulkan counterpart cannot be cast into one by accident.

Vulkan is still visible in two deliberate places. `GetNative*()` on every type hands out the raw handle,
which is the escape hatch for anything Forge does not wrap yet. `Surface::GetSwapChainSupportDetails` and
the queue family queries on `PhysicalDevice` return what Vulkan reported, since they exist to inspect the
driver rather than to describe an object.

`DeviceFeatures` is the same idea applied to device creation. Its fields are named for what they do rather
than for the Vulkan version that introduced them, and Forge maps each one onto whichever feature structure
Vulkan keeps it in and chains those itself. A caller never sees `VkPhysicalDeviceVulkan12Features`, never
keeps a `pNext` chain alive, and never has to know that buffer device addresses arrived in 1.2 while
descriptor indexing arrived in the same release by a different name.

A field set in `DeviceDesc::features` is a requirement. `SelectPhysicalDevice` passes over a device that lacks
it, and `Device::Create` refuses one with the field named in the log. Every field is unrequired by default but
`buffer_device_address` and `sampler_anisotropy`, which nearly every program uses. Where a design needs several
together, a preset builds them out of the same fields: `BindlessFeatures()` requires what a bindless table
needs, and a caller adds to it or stops requiring one.

Everything not required is turned on anyway wherever the device supports it, because
`DeviceDesc::enable_supported_features` is on by default. Vulkan only lets a feature be enabled when the device
is created, and enabling one costs nothing at run time, so leaving a supported feature off would only move the
failure to the pipeline, sampler or command that needed it - which is where every Forge guard reports it. A
caller creates the device once, and asks `Device::GetEnabledFeatures()`, which is what the guards ask, before relying
on a field it did not require; `GetDesc().features` keeps what was required. A field left false in the desc
therefore means "not required", not "keep off".

Turning the flag off gives a device with exactly the fields named. The test suite does that in
`MakeHeadlessDeviceDesc` and `ForgeFixture`, since a case about a refusal needs the feature off on a machine
that has it; a program would do it only for a driver that misbehaves with a feature it reports.

### Vulkan 1.3, or 1.1 and extensions

Forge asks for Vulkan 1.3 and turns away a device that reports less. Configured with
`-Dforge-vulkan-1-1=true`, it takes a 1.1 device too, and takes what it relies on from 1.2 and 1.3 from the
extensions those releases promoted: `VK_KHR_spirv_1_4` (with `VK_KHR_shader_float_controls`) always,
`VK_KHR_timeline_semaphore` when the device has it (below), `VK_KHR_dynamic_rendering` (with the `VK_KHR_depth_stencil_resolve` and `VK_KHR_create_renderpass2` it needs)
or else render passes, `VK_KHR_synchronization2` or else the commands it replaced (both below),
`VK_KHR_format_feature_flags2` when the device
has it, and for each
`DeviceFeatures` field from 1.2 the extension that carries it, only when it is asked for. That is what MoltenVK
offers, and what drivers that stopped at 1.1 offer when they are recent enough. `Forge::k_vulkan_api_version` says
which build this is. The API and its behaviour are the same in both, and nothing in either depends on the other,
so the one choice is made when rndr is configured.

**The version a device is used at decides the path, in the 1.1 build.** Vulkan uses a device at the lower of the
instance's version and its own (`PhysicalDevice::GetApiVersion`), and a driver need not list an extension its version
made core - the Android emulator's 1.3 device on an NVIDIA host lists neither `VK_KHR_spirv_1_4` nor
`VK_KHR_create_renderpass2`. So the instance is created at the newest version the loader offers, up to 1.3
(`GraphicsContextDesc::max_api_version` caps it), and a device used at 1.3 is driven exactly as the default build
drives it: the version feature structures chained, none of the promoted extensions asked for, the core commands
called (`SelectPromotedCommands`, `src/forge/promoted-commands.hpp`), and `UsesRenderPasses`,
`HasSynchronization2`, `HasTimelineSemaphores` and the storage image format answers at their 1.3 values. Everything
below applies to a device used below 1.3. volk keeps one set of command pointers for the process, so with two
devices on two paths the one created last decides which commands are called, as with every other volk pointer.

- `FeatureChain` in `src/forge/device.cpp` chains `VkPhysicalDeviceVulkan12Features` and its siblings on 1.3, and
  on 1.1 the extension structures, copying between them and the version structures so that the checks and error
  messages are written once.
- The core 1.2 and 1.3 commands resolve to nothing on a 1.1 device, so after `volkLoadInstance` the 1.1 build
  points volk's pointers for them at the extension commands (`AliasPromotedCommands` in
  `src/forge/graphics-context.cpp`). The core names are aliases of the extension ones in the headers, so no call
  site changes.
- Shaders are compiled to SPIR-V 1.4 instead of 1.5; `ShaderCompiler` and `RNDR_SLANGC_OPTIONS` both follow the flag
  through `k_spirv_profile`. 1.3 is what 1.1 takes without an extension, but Slang writes an 8-bit specialization
  constant's conversion as an `OpSpecConstantOp UConvert`, which SPIR-V only allows from 1.4, and mesh shaders need
  1.4 anyway. The profile is part of every SPIR-V shader cache key, so the two builds can share a cache directory.
- `VK_KHR_format_feature_flags2` is what lets a shader read or write a storage image without naming its format,
  which is what Slang emits for a `RWTexture`; 1.3 has it without asking. About 43% of the Android devices the
  database lists lack it, and on those the 1.1 build turns on the original `shaderStorageImageReadWithoutFormat` and
  `shaderStorageImageWriteWithoutFormat` features instead, wherever the device has them - not the caller's to ask for,
  since on 1.3 it is not either. `Device::CanReadStorageImagesWithoutFormat` and `CanWriteStorageImagesWithoutFormat`
  say what came of it, and where the device has neither, `Shader` creation refuses a module declaring the capability
  with `ErrorCode::FeatureNotSupported` rather than leaving it to the validation layer; giving the image a format in the
  shader is the way round it.
- A device without `VK_KHR_dynamic_rendering` - about 43% of the Android devices the Vulkan hardware database lists
  - is taken all the same, as long as it has `VK_KHR_create_renderpass2`, and records every pass as a render pass
  instead (`Device::UsesRenderPasses`). Nothing a caller writes changes:
  - `CmdBeginRendering` checks the desc exactly as before, then records a render pass of one subpass and a
    framebuffer made for this recording, which the command buffer destroys when it is next begun, reset or freed.
    Every attachment keeps the layout its texture tracks before, during and after the pass, so the pass moves no
    layout and the barriers around it synchronize it as they do a dynamic pass. An aspect of a depth stencil
    texture the pass does not name is loaded and stored, since a dynamic pass leaves it alone.
  - Render passes are made once per shape and kept by the device (`src/forge/render-pass.cpp`).
  - A graphics pipeline is built against the render pass its formats, sample count and view mask describe. Two render
    passes of one subpass are compatible whatever they resolve into, so that one serves every pass it is drawn in.
  - Depth and stencil resolve needs `VK_KHR_depth_stencil_resolve`; without it the device reports no resolve modes
    and such a pass is refused, as it would be on a device that cannot resolve. Depth and stencil in two layouts are
    refused too, since a render pass on 1.1 takes one for both. `dynamic_rendering_local_read` is never supported.
- A device without `VK_KHR_synchronization2` (about 10% of those Android devices) is taken too, and
  `Device::HasSynchronization2` says so. Forge builds the synchronization2 structures either way, and three wrappers
  in `src/forge/synchronization2.cpp` record them as what synchronization2 replaced:
  - A dependency becomes one `vkCmdPipelineBarrier` per barrier, since the original takes one pair of stage masks for
    the whole call and a barrier each keeps every barrier's stages rather than widening them all to the union.
  - The stages synchronization2 added fold into the ones they are parts of - Copy, Blit, Resolve and Clear into
    Transfer, IndexInput and VertexAttributeInput into VertexInput, PreRasterizationShaders into the shader stages
    before rasterization the device enabled - and no stage at all becomes the top of the pipe as a source and the
    bottom as a destination. The split shader reads and writes fold back into ShaderRead and ShaderWrite.
  - A submit becomes `vkQueueSubmit`, the timeline values in a `VkTimelineSemaphoreSubmitInfo`. Its signals happen
    once the batch is done rather than at the stages the submit named: later, never wrong.
  - A timestamp is written at the latest original stage its stage folds into.
- A device without `VK_KHR_timeline_semaphore` (about 10% of those Android devices) is taken as well, and
  `Device::HasTimelineSemaphores` says so. Timelines are part of the API rather than of how Forge records, so there is
  nothing to translate them into: `Semaphore::Create` refuses `SemaphoreType::Timeline` there with
  `ErrorCode::FeatureNotSupported`, and every host side call needs such a semaphore to begin with. `FrameContext`,
  which paces its frames with a timeline, takes a fence per frame in flight instead - waited on as a frame begins,
  reset and signalled with the submit as it ends - so a frame loop behaves the same on either device.
- The fallbacks are tested by running the suite under the SDK's profiles layer with the extensions hidden and
  `RNDR_TEST_EXTENSION_PATH=1`, which caps the test contexts at 1.1 so a 1.3 device takes the extension path at all,
  `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_profiles` and `VK_KHRONOS_PROFILES_EXCLUDE_DEVICE_EXTENSIONS=` any of
  `VK_KHR_dynamic_rendering`, `VK_KHR_synchronization2`, `VK_KHR_timeline_semaphore` and
  `VK_KHR_format_feature_flags2`, with
  `RNDR_TEST_EXPECT_RENDER_PASSES=1`, `RNDR_TEST_EXPECT_NO_SYNCHRONIZATION2=1` and
  `RNDR_TEST_EXPECT_NO_TIMELINE_SEMAPHORES=1` for the ones hidden, so that a run where the layer did not take fails
  instead of passing on the extensions. The validation layer Forge enables sits above the profiles one, so
  it checks what is recorded against the device as the layer shows it. The Linux 1.1 CI job does this.
- A queue family's flags are read with the ones Vulkan implies added (`AddImpliedQueueFlags`): a family that can do
  graphics or compute can do transfer, and a driver may leave `VK_QUEUE_TRANSFER_BIT` out of it. Adreno 618's
  one family says graphics, compute and sparse binding only, and taken literally it has no graphics queue.
- With validation, `VK_EXT_debug_utils` counts as available when the validation layer provides it, not only when
  the implementation does. On a phone the layer packaged with the app is what brings it; the driver of a Galaxy
  A71 has none.
- `shader_output_layer` is never supported in the 1.1 build, whatever version the device is used at. `VK_EXT_shader_viewport_index_layer` would carry it,
  but Slang (2026.10) writes `SV_RenderTargetArrayIndex` from a vertex stage with the `ShaderLayer` capability,
  which SPIR-V only has from 1.5, whatever version it is asked for, so no module compiled for it would load.

### Image or texture

Vulkan says image where Forge says texture, and one word for one thing is what keeps the API searchable:
finding everything that touches a texture is one grep, not two.

**Anything that takes, holds or hands out a `Forge::Texture` says texture.** `TextureBarrier` and its
presets, `CmdTextureBarrier`, `CmdCopyBufferToTexture`, `CmdCopyTextureToBuffer`, `CmdCopyTexture`,
`CmdBlitTexture`, `CmdResolveTexture` and their region types, `DescriptorSetUpdateBinding::TextureInfo`, and the whole swap chain
surface - `AcquireTexture` returning an `AcquiredTexture`, `GetCurrentColorTexture`, `GetColorTexture`,
`GetDepthTexture`, `HasAcquiredTexture`, `GetCurrentTextureIndex`.

**A name says image only where it mirrors something Vulkan named.** That is `ImageLayout`,
`ImageAspectBits`, `ImageSubresourceRange` and `ImageSubresourceLayers`, which mirror the `Vk` types of
those names; the `DescriptorType` values `SampledImage`, `CombinedImageSampler` and `StorageImage`, which
mirror `VkDescriptorType`; and `Texture::GetNativeImage()` and `GetNativeImageView()`, which are named after
the `VkImage` and `VkImageView` they hand out. `Rndr::ImageFilter` and `Rndr::ImageAddressMode` are not
Forge types at all - they live in `rndr/graphics-types.hpp` and are shared with Canvas.

So a call site that mentions an image is either reaching for a layout, a descriptor type or a raw handle.
Anything else is a texture.

---

## Error handling

Nothing in Forge throws. Three rules, in the order they are applied.

### Failures are return values

Anything that went wrong comes back as a `Rndr::ErrorCode`, and the detail goes to the log at error level.
A call that produces something hands back `Opal::Expected<T, ErrorCode>`; a call that produces nothing hands
back the code itself, `ErrorCode::Success` when it worked. Checking it is the caller's choice: a call that
does something - creates, records, submits, waits, uploads, updates - is not `[[nodiscard]]`, since the log
already names what failed and why, and a caller with nothing to fall back on should not have to say so on
every line. `[[nodiscard]]` is kept where the returned value is the only thing the call is for, so dropping
it is always a mistake: getters and pure queries - `Get*`, `Is*`, `Find*`, the barrier presets - every `Create`
and `Shader::From*`, whose object is gone the moment it is dropped, and `TryWait`, whose answer is the point of
the timeout.

A failing `VkResult` becomes the code `VkResultToErrorCode` maps it to, and the log line carries the result
and the name of the Vulkan function it came from - so the code stays small enough to switch on while nothing
about the failure is lost. Misuse of the API is reported the same way: `ErrorCode::InvalidArgument` for a
value that names nothing or a desc that asks for what this device cannot do, `ErrorCode::OutOfBounds` for a
range that does not fit.

This is the same convention `src/audio/` and Canvas use, and the one Opal's own containers use -
`DynamicArray::Create`, `TryAt`, `Opal::FileSystem` - which is where it came from.

Creation goes through a static `Create` rather than a constructor, since a constructor has no way to report
without throwing. `Create` builds into a local object and hands it back, so a step that gives up part way
leaves through that object's destructor with everything already released. The rule is worth knowing when
adding a step to one of these: a new check placed after a `vkCreate*` call needs nothing around it, as long
as what the call produced went into the object being built.

Two things do not report. `SetDebugName` is best effort - a name that could not be set changes nothing a
caller would act on - and the accessors on an empty object are undefined rather than checked, which is what
`IsValid()` is the guard for.

`ShaderCompiler` used to be the exception to this, and is no longer: it reports an `ErrorCode` like
everything else, and `Shader::FromSourceInMemory` passes on what it reported instead of catching. Its
`LoadModule` answers a code, and `DiscoverEntryPoints`, `CompileEntryPoint`, `FindSingleEntryPoint` and
`MergeParameters` answer an `Expected`.

### Nothing throws, and the build says so

"Nothing throws" is a claim about the whole program rather than about Forge's own code, because Forge calls
Opal underneath. Opal keeps the same rule: no constructor allocates, so a container is filled through `Create`,
`Append` or `Assign`, and running out of memory comes back as `ErrorCode::OutOfMemory` like any other failure.
A broken contract, such as `GetValue` on an `Expected` that holds an error, goes to Opal's contract violation
handler, which prints and ends the program rather than unwinding.

So there is no exception to catch anywhere in Rndr, and `try` and `catch` do not appear in the library. builder
builds without exceptions unless `--exceptions` is given.

### Expected outcomes are values, not errors

Not everything Vulkan reports as an error is one. A swap chain that no longer matches its surface is the
normal consequence of the user resizing the window, so `SwapChain::AcquireTexture` and `SwapChain::Present`
carry `SwapChainStatus::OutOfDate` on the *value* side of their `Expected` and the caller skips a frame.
`VK_ERROR_OUT_OF_DATE_KHR` never leaves the swap chain as an error code.

A timeout is the same shape. `Fence::TryWait` answers `Expected<bool, ErrorCode>`: false means the fence was
not signalled in time, which is the one thing the timeout parameter exists for, and only a failed wait is an
error. An acquire that runs out of `SwapChainDesc::acquire_timeout` answers `SwapChainStatus::NotReady` the
same way, beside `OutOfDate`.

The same applies to queries whose answer may legitimately be "there is none". A device with no queue family
matching a set of flags is not a broken device, so `PhysicalDevice::GetQueueFamilyIndex` returns an
`Opal::Optional<u32>`. Inventing a code to describe the absence would add no information the caller did not
already have.

Use `Opal::Optional` when the outcome is present-or-absent, a dedicated status enum when there are more than
two outcomes or when the caller has to react differently to each, and an `ErrorCode` only for what actually
went wrong.

### Never log and return a default

A function that logs an error and returns an empty container hands back a value the caller cannot tell from
a legitimately empty result. An `Expected` keeps the two apart by construction, which is what makes
`RNDR_RETURN_ON_FAIL` unnecessary here rather than forbidden: `RNDR_FORGE_CHECK` and
`RNDR_FORGE_VK_CHECK` carry a code out of the call that reported it, and neither can be mistaken for a
value.

`EnumeratePhysicalDevices` is worth following through, because it lands on the other side of the previous
rule. An empty list there would be a legitimate answer in the sense that nothing went wrong - the machine
simply has no Vulkan capable device - but it is not an *outcome the caller can act on*. Every caller either
indexes the first element or hands the list to `SelectPhysicalDevice`, so an empty one is a check every one
of them has to remember and none of them did. It reports `ErrorCode::NoGraphicsDevice` instead, separate
from the code that means the enumeration itself failed.

The test that distinguishes the two rules is not "did something go wrong" but "is there more than one thing
the caller might reasonably do next". A device with no queue family matching some flags leaves the caller a
real choice - fall back to another family, or give up - so `GetQueueFamilyIndex` returns an `Opal::Optional`.
A machine with no device at all leaves no choice, so it is an error code.

### What this means for callers

Setup is a chain of `Create` calls, each of which can report. An application that has nothing to fall back on
writes one helper that unwraps or stops, and uses it throughout - `modern-vulkan` calls its two `Require` and
`RequireOk`, and the tests have `ForgeTest::Unwrap`, which fails the case with the code. One helper beats a
check per line, and the log already says which call failed and why.

The frame loop needs no error handling beyond the `SwapChainStatus` it already has to react to. Every
recorded command reports, and a loop that means to render regardless simply does not look.

---

## Barriers

A barrier says which work has to finish before which other work may start, and for a texture it also says
what the texture is about to be used for. Forge spells both sides the same way: the stages that must finish
and the access they made, then the stages that must not start and the access they will make.

`TextureBarrier` has a preset for each of the standard transitions - `ToColorAttachment`,
`ToDepthStencilAttachment`, `ToShaderRead`, `ToTransferSource`, `ToTransferDestination`, `ToPresent`, and
`To` for a layout that is not known while writing the call. Each picks the stages and the access from what
the texture is about to be used for, and derives the source side from the layout it is coming from.
`BufferBarrier::WriteThenRead` and `::ReadThenWrite` cover the two orderings a buffer needs.

### The texture remembers its layout

Vulkan makes the current layout of an image the caller's bookkeeping: neither the driver nor the validation
layer catches a plausible-but-wrong `oldLayout`, and `VK_IMAGE_LAYOUT_UNDEFINED` is always accepted because
it means "throw the contents away". Forge does that bookkeeping instead. `Texture` keeps one layout per
(mip level, array layer), starting at `Undefined` the way a freshly created image does, and `CmdBarriers`
writes the new layout back over the range every texture barrier covered.

So the short form of each named preset takes the source layout off the texture:

```cpp
command_buffer.CmdTransition(texture, ImageLayout::ShaderReadOnly);      // the whole transition
command_buffer.CmdTextureBarrier(TextureBarrier::ToShaderRead(texture)); // the same, with the stages spelled out
```

`GetCurrentLayout()` answers for the whole texture and reports when the levels disagree, which is what mip
generation leaves behind halfway through; `GetCurrentLayout(mip_level, array_layer)` answers for one of
them. The commands that need a layout without changing it - `CmdCopyTexture`, `CmdBlitTexture`,
`CmdCopyBufferToTexture`, `CmdCopyTextureToBuffer`, `CmdGenerateMips`, `ReadBackTexture` - read it the same
way, for exactly the levels their regions name, and refuse it when it is not one the role allows. That last
check is the one the old API could not make.

A preset that has to read the layout can therefore fail, and hands back `Expected<TextureBarrier, ErrorCode>`
where the long form given the old layout hands back the barrier itself. `CmdTextureBarrier` takes either, so
both spellings read the same at a call site and what the read reported comes out of the command.

`CmdBeginRendering` is the same thing at the other end of the frame. A `RenderingAttachmentDesc` names the
texture it draws into rather than an image view, so the layout it is rendered in is read off that texture
instead of being written out beside it - and the role decides which layouts are allowed: `ColorAttachment`
or `General` for a colour attachment, `DepthStencilAttachment`, `DepthStencilReadOnly` or `General` for the
depth and stencil ones. Anything else is refused, `Undefined` included, which is a texture no barrier has
moved into place yet. The layer rejects an undefined attachment layout too; what it cannot reject is a layout that
is legal and not the one the barriers actually left the texture in, and that is the case this removes.

The clear value is the same idea one field over. `clear_value` is an
`Opal::Variant<Vector4f, DepthStencilClearValue>` rather than the union `VkClearValue` is, so it remembers
which kind was written and a colour clear on a depth attachment is refused at `CmdBeginRendering` instead of
clearing to whatever the first two floats of that vector mean as a depth and a stencil - the one attachment
misuse the layer cannot catch either, since it is handed the same union. Only a `Clear` load operation reads
it, so an attachment that loads or discards leaves the default alone whichever role it plays.

The long form of each preset, the one that is told the old layout, stays for the two cases the tracker
cannot answer: a barrier over part of a texture whose range is narrowed after the preset built it, and a
deliberate discard, which is `ImageLayout::Undefined` and is now something a call site has to say out loud.

`To` is the exception with no short form. It is spelled `To(texture, old_layout, new_layout)`, so a short
`To(texture, new_layout)` would put the destination in the slot the source occupies in the long one, and
dropping an argument would compile into the opposite of what was meant. `CmdTransition` is its short form.

**This is record-time bookkeeping, not execution-time.** It is correct exactly while one thread records
command buffers in the order they will execute. It lies when two command buffers that touch the same texture
are recorded interleaved, and `CommandBuffer::Reset()` does not roll it back - the recorded barriers go, the
layouts they set stay. Swap chain textures are the one case Forge cannot observe, so `AcquireTexture` resets
the texture it hands out to `Undefined`, which is what the specification says about a re-acquired image and
what a frame that clears it wants anyway.

`PipelineStageAccessBits` offers two ways to name an access, and the difference matters:

- `Read` and `Write` are any read and any write. They are correct beside every stage, which is what makes
  them the right thing to reach for in a barrier written by hand - an access that does not match its stage
  is invalid, and this pair never can be.
- The named bits - `ColorAttachmentWrite`, `TransferRead`, `ShaderSampledRead` and the rest - say which read
  or which write, which lets a driver leave everything else alone. Forge's own presets use these, because a
  preset knows exactly what the texture is for. Reach for them by hand once the coarse pair shows up in a
  profile, not before.

`CmdBarriers` takes barriers of all three kinds and issues them as one dependency, which is cheaper than one
call per kind. Every other `Cmd*Barrier` is that call with the other groups left empty.

Two things a barrier can carry that most do not need. `source_queue_family` and `destination_queue_family`
transfer ownership between queue families, as two barriers naming the same pair: a release on the source
queue and an acquire on the destination one. Both default to `k_ignored_queue_family`, which means no
transfer. `Barriers::flags` can mark a dependency by-region, which is only valid inside a render pass.

---

## Specialization constants

A specialization constant is a value the shader declares and the pipeline decides, folded in when the
pipeline is built. One SPIR-V module becomes several pipelines that differ in a light count, a tile size or
a feature toggle, without recompiling the shader or reaching for a preprocessor.

```slang
[SpecializationConstant]
const int RED_LEVEL = 64;
```

```cpp
GraphicsPipelineDesc desc;
desc.vertex_shader = vertex_shader;
desc.fragment_shader = fragment_shader;
desc.specialization.PushBack({.name = "RED_LEVEL", .value = 200});
```

Values are keyed by **name**, not by the numeric id Vulkan uses. That is the whole reason the names are
resolved through reflection: the specification says a `constantID` matching no constant in the shader *"does
not affect the behavior of the pipeline"* - so a mistyped number does nothing, in silence, and the pipeline
renders with the default while the caller believes it does not. A name no stage of the pipeline declares is
refused instead.

A constant left unnamed keeps the default the shader gave it. A value whose type does not match the declared
one is refused rather than coerced, an integer into a float included. So is one name given a value twice,
which would become two map entries sharing a `constantID` - not allowed within one `VkSpecializationInfo`.

A compute shader's workgroup size can be one too: `[numthreads(GROUP_SIZE, 1, 1)]` over a
`[SpecializationConstant]` compiles to the `LocalSizeId` execution mode, which needs the device created with
`DeviceFeatures::maintenance4`; without it the layer refuses the shader module. The dispatch that follows has
to divide by the same size, so read both from one value on the CPU side.

`Shader::GetSpecializationConstants()` says what a module declares - name, id, type, default and the bytes it
occupies - so what can be specialized is answerable without reading the shader source. A constant narrower
than 32 bits is reported as `Int32` or `UInt32`, so a caller writes a plain integer for it; `byte_size` keeps
the declared width, which is what the map entry has to carry, and a value too wide for it is refused rather
than truncated.

These are applied at pipeline creation and do not change the SPIR-V, so nothing about them affects how a
shader is compiled or cached.

Slang spells the declaration `[SpecializationConstant]`, which lets it assign the ids, or
`[vk::constant_id(N)]` to pin one. Both reflect identically here.

---

## Shader reflection

A `Shader` reads its SPIR-V once when it is created and keeps what reflection found: the specialization
constants above, and what the entry point reads from a vertex buffer, through a descriptor, and from a push
constant block.

```cpp
shader.GetInputs();                   // location, format, name
shader.GetBindings();                 // set, binding, kind, count, name
shader.GetPushConstants();            // offset, size
shader.GetSpecializationConstants();  // id, type, default, byte size
```

All of it is scoped to the entry point, not to the module. A Slang file holding a vertex and a fragment
entry point reports each of them what it alone reads - the vertex stage of the sample declares no
descriptors at all, and the module-wide view would have handed it the fragment stage's two.

### What it is used for

`VertexInputDesc::FromShader(vertex_shader)` builds one binding holding every attribute the shader reads,
in location order. Reflection has the location and the format of each; it does not have the offset or the
stride, which describe the vertex struct on the CPU side and appear nowhere in the SPIR-V, so this packs
the attributes tightly and takes the total as the stride. **That is an assumption**, true of a plain struct
whose members are declared in the order the shader reads them. A vertex buffer laid out any other way needs
the desc written by hand.

`PushConstantRangesFromShaders({shaders, count})` returns the ranges the shaders read, with a block declared
by two stages merged into one range naming both.

`DescriptorSetLayoutDesc::shaders` does not build a layout - bindings are still written by hand, since only
the caller knows about immutable samplers, bindless flags and arrays sized past what the shader indexes.
What naming the shaders does is check the layout against them and hand each binding the name the shader
uses:

```cpp
layout_desc.shaders = {vertex_shader, fragment_shader};
layout_desc.AddBinding(0, DescriptorType::CombinedImageSampler, 1, ShaderTypeBits::Fragment);
...
descriptor_set.Update("albedo_texture", albedo_texture, albedo_sampler);
```

### What is checked, and what cannot be

Building a graphics pipeline always checks the vertex input and the push constant ranges against the
shaders, however the desc was written. A layout checks its bindings only when it was given `shaders`.
These are refused:

- a location the vertex shader reads that no attribute feeds;
- an attribute whose numeric class is not what the shader reads it as, an integer against a float. Component
  counts are left alone on purpose - Vulkan pads a shorter attribute and drops the tail of a longer one;
- a push constant block no supplied range covers, including the case of no range at all;
- a binding declared as a different kind than the shader reads, sized for fewer descriptors than the shader
  indexes, or whose stages leave out a stage that reads it;
- a binding the shaders read that the layout never declared.

One thing is deliberately **not** refused: a vertex attribute at a location the shader declares nothing at,
or a layout binding no shader reads. Both are tempting and both are impossible to get right. A shader input
or a descriptor that nothing reads is optimised out of the SPIR-V, so reflection cannot tell a stale entry
apart from one feeding a member this entry point happens to ignore - the sample binds a metallic roughness
texture its fragment shader does not sample yet. Such a binding keeps an empty name and stays out of the
by-name lookup, which is all it costs.

`Update` by name is only as good as the names, so a layout built without `shaders` carries none, and asking
it for one says so rather than guessing.

---

## Shader compilation and the cache

Slang is the whole of Forge's startup cost. Compiling the sample's two entry points takes seconds;
everything built out of the result - the shader module, the pipeline, the reflection - takes milliseconds.

Two things make that cheaper and neither is on by accident.

**The Slang global session is shared.** `slang::createGlobalSession` loads Slang's core module and costs
about 650 ms in a debug build. It used to run once per compile. There is now one per process, created on
first use, and nothing about the compiler's behaviour changes with it. Not synchronized: nothing in Rndr
compiles shaders off the main thread.

**`ShaderCache` keeps the compiled code**, in memory for as long as the object lives and, when it was given
a directory, on disk for as long as the files do:

```cpp
Rndr::ShaderCache shader_cache{Opal::StringUtf8(RNDR_CORE_ASSETS_DIR "/../build/shader-cache")};
const auto shader = Forge::Shader::FromSource(device, path, {.entry_point = "main_vertex", .cache = shader_cache});
```

The cache belongs to the application, not to Forge - a `ShaderDesc` without one compiles every time, exactly
as before. It has to outlive the shaders that fill it to be worth anything, which is why it is not something
`Device` hands out.

A hit never creates a Slang session at all. Even the compiler version in the key comes from
`spGetBuildTagString`, a free function, so a warm run of the sample does not load Slang.

### What a hit means

A wrong hit is the only failure worth worrying about: it hands back a shader that is not the source being
read, which is a debugging session nobody enjoys. So the key holds **the source text whole**, the entry
point, the output format and the Slang build tag, and a lookup compares all four byte for byte. The hash
only names the file and narrows the search - a collision costs a recompile, never a wrong answer.

Everything that can go wrong with a blob means the same thing and takes the same path: no entry, compile it.
A missing file, one that does not parse, one truncated by a half-finished write, one written by a different
Slang. `Find` reports nothing at all.

One thing to know before changing the compiler: the cache is exact because `LoadModule` passes no
`searchPaths` to Slang, so the source string it is handed is the whole input. Adding search paths would let
a module pull in a file the key never sees, and the key would go on claiming hits for a source that changed
underneath it. There is a comment saying so where the paths would go.

---

## Debugging

Build with `-Dforge-validation=true` and the validation layer is enabled whenever it is installed, with its handle
wrapping off (see [Video decode](#video-decode) for why). Its messages are logged, and the context also keeps them:

```cpp
if (context.GetDebugMessageCount(DebugMessageSeverity::Error, DebugMessageTypeBits::Validation) != 0)
{
    for (const DebugMessage& message : context.GetDebugMessages()) { ... }
}
```

Ask for `DebugMessageTypeBits::Validation` rather than for every type. The loader reports its own problems
through the same callback at error severity - a layer manifest that some other application left behind on
the machine is a common one - and none of that says anything about this code. `ClearDebugMessages()` starts
a fresh stretch, for measuring one piece of work rather than the whole run.

Info messages are counted but not stored, since the loader emits thousands of them, and the stored warnings
and errors are capped by `GraphicsContextDesc::max_stored_debug_messages`.

The log has the same problem and its own answer: `GraphicsContextDesc::logged_message_types` says which
types are written out, and it is every type by default because a loader that cannot load a driver says so as
a `General` message and there is nowhere else to hear it. A program reading its own log for its own mistakes
- the test suite is one, building a context per case - narrows it to `Validation`, and the manifests of
other applications stop arriving. Only the log is filtered; `GetDebugMessages` and `GetDebugMessageCount`
answer for every type either way.

`SetDebugName` from `rndr/forge/debug.hpp` names any object, and both the messages and a capture use the
name in place of the handle. `DebugMessage::objects` carries the names of what a message is about, which the
layer hands over beside the text rather than inside it. Naming does nothing in a build without the debug
utils extension, so call sites never have to ask first.

One thing the layer cannot save anyone from: work that breaks the specification is undefined behaviour once
it is submitted, whatever the layer said about it. A command that the layer rejects at record time should be
thrown away rather than submitted - the driver may take the process down some time later, far from the
cause.

### Labelled regions

A name says what a resource is; a label says what a stretch of work is. `CommandBuffer::CmdBeginDebugLabel`
and `CmdEndDebugLabel` bracket a region of the command stream, which a capture shows as one collapsible
entry in place of the loose commands inside it, and `CmdInsertDebugLabel` marks a single point.
`ScopedDebugLabel` from `rndr/forge/debug.hpp` is the pair as a scope, so an early return cannot leave a
region open:

```cpp
{
    ScopedDebugLabel forward_pass(command_buffer, "forward pass", {0.2f, 0.6f, 1.0f, 1.0f});
    command_buffer.CmdBeginRendering(...);
    ...
    command_buffer.CmdEndRendering();
}
```

Regions nest, and every one has to be closed. The colour is a hint and nothing more: Vulkan gives it no
meaning, the validation layer never reads it, and a tool is free to ignore it - RenderDoc tints the row with
it, which is enough to tell two passes apart at a glance.

Like naming, labelling is a no-op in a build without the debug utils extension. All three commands ask the
same question, so a build without it skips both halves of a region rather than one.

Every one of these takes the name as a `const char*` or as an `Opal::StringUtf8`, and a label written into the
source wants the first: Vulkan takes a `const char*` here, so it converts nothing, where a `StringUtf8` built
from a literal at the call site is a copy and, past the 23 characters that fit inline, an allocation - both
paid before the extension is even known to be there.

#### The GPU event macros

`RNDR_GPU_EVENT_SCOPED` and the `RNDR_GPU_EVENT_BEGIN` / `RNDR_GPU_EVENT_END` pair from `rndr/trace.hpp` are
the same regions spelled so that Canvas and Forge code can both reach for them. They are the backend-agnostic
name for the thing; `ScopedDebugLabel` is the Forge one, and the reason to keep using it directly is the
colour, which OpenGL has no counterpart for and the macros therefore do not carry.

Which backend a call means is decided by its arguments, since OpenGL pushes onto the context current on the
thread while Vulkan has to be told which command buffer to record into:

```cpp
RNDR_GPU_EVENT_SCOPED("shadow pass");                  // Canvas
RNDR_GPU_EVENT_SCOPED(command_buffer, "shadow pass");  // Forge
```

A build with both APIs has both forms, and nothing has to say which it means - the call site already knows,
because the command buffer is either in scope or the concept does not exist there.

These annotate; they do not measure. What the device spent is `TimestampQueryPool` below, and
`RNDR_GPU_PROFILE_SCOPE`, further down, is a region that does both.

---

## GPU timing

`TimestampQueryPool` in `rndr/forge/query.hpp` owns a pool of timestamps, and
`CommandBuffer::CmdWriteTimestamp` writes the device's tick counter into one of them. The difference between
two ticks is what the device spent between those points, which is what the CPU side of a frame cannot tell
you - `Opal::GetSeconds()` around a frame measures how long submitting took, not how long the work did.

```cpp
TimestampQueryPool timer(device, {.query_count = 2});

command_buffer.CmdResetQueryPool(timer);
command_buffer.CmdWriteTimestamp(timer, 0, PipelineStageBits::PipelineStart);
...
command_buffer.CmdWriteTimestamp(timer, 1, PipelineStageBits::PipelineEnd);

// Once the fence of that submit has been waited on.
f64 gpu_milliseconds = 0.0;
if (timer.TryGetElapsedMilliseconds(0, 1, gpu_milliseconds)) { ... }
```

A pool holds **undefined values until it is reset**, and reading one that never was is undefined rather than
empty - the validation layer says so. `CmdResetQueryPool` works on every device;
`TimestampQueryPool::Reset` does it from the host and needs `DeviceFeatures::host_query_reset`.

`timestampValidBits` and `timestampPeriod` are handled inside: ticks come back masked to the bits the queue
family actually writes, and the elapsed helpers apply the device's nanoseconds per tick. The period is also
the resolution floor, so on a device reporting tens of nanoseconds per tick a sub-microsecond measurement is
noise. Ticks belong to the timeline of one queue family, so a tick from a graphics queue and one from an
async compute queue are not comparable without `DeviceFeatures::calibrated_timestamps`.

### What a pair of timestamps measures

`CmdWriteTimestamp` is a marker in the command stream, not a timer around a scope. The tick is written once
every *previously submitted* command has reached the stage the call names, and which stage that is decides
what the pair means:

- **A span** - `PipelineStart` then `PipelineEnd`. The first waits for nothing and fires as the device
  reaches it; the second waits for everything before it to finish. The difference is wall time on the queue
  across that stretch, which is what a frame or a pass wants. Bracketing a *single draw* this way does not
  give that draw's cost: the GPU overlaps work, and the span swallows whatever neighbouring work was still
  in flight.
- **One operation on its own** - `PipelineEnd` on both sides. The write in front drains everything before
  it, so the difference covers the operation between them and nothing else. The drain is the price: an
  operation measured with no overlap is not what it costs inside a real frame, where it would run alongside
  its neighbours. Both numbers are true, and they answer different questions.

### Reading without stalling

A result is not there when the command buffer is submitted, only when the device has run that far. Blocking
on the frame that recorded it throws away the frames in flight, so keep one pool per frame in flight, write
into the pool of the current frame, and read the pool whose fence has already been waited on:

```cpp
frame_context.BeginFrame();                       // waited on the fence of this slot
TimestampQueryPool& timer = timers[frame_context.GetFrameIndex()];
timer.TryGetElapsedMilliseconds(0, 1, gpu_ms);    // the frame from frames_in_flight ago
command_buffer.CmdResetQueryPool(timer);          // only now is it safe to throw those away
```

The measurement lags by the number of frames in flight and costs nothing. `GetResults` and
`GetElapsedMilliseconds` are the blocking pair, for setup and for tests; `TryGet*` returning false means the
device has not reached those queries yet, which is what the first frames of a per-frame pool look like.

### Timed scopes

`GpuProfiler` in `rndr/forge/gpu-profiler.hpp` does the bookkeeping above for a whole frame: one pool per frame in
flight, nested scopes by name, and the results of the last frame the device finished. One profiler serves one queue
family, and `RNDR_GPU_PROFILE_SCOPE` times everything recorded until the end of the C++ scope it stands in.

```cpp
GpuProfiler profiler = GpuProfiler::Create(device, {.frames_in_flight = 2, .name = "Graphics"}).GetValue();

frame_context.BeginFrame();                       // waited on the fence of this slot
CommandBuffer& commands = frame_context.GetCommandBuffer().GetValue();
profiler.BeginFrame(commands, frame_context.GetFrameIndex(), frame_number);
{
    RNDR_GPU_PROFILE_SCOPE(commands, "frame");
    {
        RNDR_GPU_PROFILE_SCOPE(commands, "shadows");
        ...
    }
    RNDR_GPU_PROFILE_SCOPE(commands, "lighting");
    ...
}
profiler.EndFrame(commands);
frame_context.EndFrame();

for (const GpuScopeTiming& scope : profiler.GetLastFrame().scopes) { ... }
```

- **`BeginFrame` takes a slot whose last submit has finished**, which is what waiting on the slot's fence gives, and
  is recorded outside rendering, since it resets the slot's pool. It reads what that slot measured the last time
  round, without waiting, so `GetLastFrame` lags by the number of frames in flight and names the frame it belongs to.
  Until a first frame is back, `is_available` is false.
- **Scopes are listed in recording order**, each with the index of its parent, or `GpuScopeTiming::k_no_parent`.
  `start_milliseconds` counts from the start of the first scope. Each scope is a *span* in the sense above, so
  neighbours overlap and the children of a scope do not add up to it.
- **The scope is also a debug label**, so one macro names the pass in RenderDoc and in the timings. On a command
  buffer no profiler has begun, the label is all it records.
- **`max_scopes_per_frame` is fixed at creation**, up to 32768. A scope past it keeps its label, gets no time, and is counted in
  `dropped_scope_count`. A frame allocates nothing.
- **A frame that is begun and not ended is dropped**, and a frame may be skipped altogether. A frame that is ended has
  to be submitted, since `BeginFrame` reads its pool the next time the slot comes round.
- A profiler is recorded into from one thread and one command buffer per frame, and stays where it is between
  `BeginFrame` and `EndFrame`. An async compute queue takes a profiler of its own with
  `.queue_family = QueueFamily::AsyncCompute`. A queue family that writes no timestamps makes `Create` report
  `FeatureNotSupported`.
- A scope cannot open inside multiview rendering, where one timestamp takes a query per view.

### GPU scopes in Tracy

Built with `-Dopal::profiler=tracy`, a profiler sends each finished frame to Tracy as zones on a timeline of its own,
named by `GpuProfilerDesc::name`, beside the CPU zones Opal's markers make. Nothing more is called for it. A viewer may
connect at any time and connect again; a frame recorded before it connected is not sent.

The device's clock is placed on the CPU's timeline with `DeviceFeatures::calibrated_timestamps`, which is
`VK_KHR_calibrated_timestamps`, or `VK_EXT_calibrated_timestamps` on a device with only that name, and is turned on
wherever it is supported. The two clocks are read together once per frame, so drift between them does not build up. On
a device without the feature the timings above work as they do anywhere, nothing goes to Tracy, and the log says so once
per profiler.

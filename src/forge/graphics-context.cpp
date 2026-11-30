#include "rndr/forge/graphics-context.hpp"

#include "rndr/definitions.hpp"

#if RNDR_WINDOWS
#include "rndr/platform/windows-header.hpp"
#endif

#include <mutex>

#include "opal/container/dynamic-array.h"

#include "rndr/forge/vulkan-result.hpp"
#include "rndr/log.hpp"

#include "promoted-commands.hpp"

namespace
{
/**
 * volk keeps one set of function pointers for the whole process: volkInitialize loads them and volkFinalize
 * nulls them and unloads the library. Neither counts its callers, so a second context calling volkFinalize
 * on the way out used to null the pointers a live context was still calling through - a jump to address zero
 * on its next Vulkan call. Count the contexts here instead, so that only the last one out tears volk down.
 *
 * What this does not fix is volkLoadInstance: it points the global instance and device tables at whichever
 * instance was created last, so two live contexts share one table and the older one dispatches through the
 * newer one's instance. Ending that means per-object tables - volkLoadDeviceTable and friends - rather than
 * a counter, so a second live context is warned about below instead.
 */
std::mutex g_volk_mutex;
Rndr::i32 g_volk_users = 0;

/** Load volk if this is the first context, and count this one in. Reports without counting if the load fails. */
Rndr::ErrorCode AcquireVolk()
{
    const std::lock_guard<std::mutex> lock(g_volk_mutex);
    if (g_volk_users == 0)
    {
        const VkResult result = volkInitialize();
        if (result != VK_SUCCESS)
        {
            RNDR_LOG_ERROR("Forge: {} failed: {}", "volkInitialize", Rndr::Forge::VkResultToString(result));
            return Rndr::Forge::VkResultToErrorCode(result);
        }
    }
    else
    {
        RNDR_LOG_WARNING(
            "A second Forge::GraphicsContext is live. volk dispatches through one set of function pointers for the "
            "whole process, and creating this instance repointed them, so the older context now calls through this "
            "one's instance.");
    }
    ++g_volk_users;
    return Rndr::ErrorCode::Success;
}

/** Count this context out, and unload volk once none are left. */
void ReleaseVolk()
{
    const std::lock_guard<std::mutex> lock(g_volk_mutex);
    if (g_volk_users > 0 && --g_volk_users == 0)
    {
        volkFinalize();
    }
}

#if defined(RNDR_FORGE_VULKAN_1_1)
/** The 1.2 and 1.3 commands Forge calls, as either the core commands or the extension commands they were promoted from. */
struct PromotedCommands
{
    PFN_vkWaitSemaphores wait_semaphores = nullptr;
    PFN_vkSignalSemaphore signal_semaphore = nullptr;
    PFN_vkGetSemaphoreCounterValue get_semaphore_counter_value = nullptr;
    PFN_vkCmdPipelineBarrier2 cmd_pipeline_barrier2 = nullptr;
    PFN_vkQueueSubmit2 queue_submit2 = nullptr;
    PFN_vkCmdWriteTimestamp2 cmd_write_timestamp2 = nullptr;
    PFN_vkCmdBeginRendering cmd_begin_rendering = nullptr;
    PFN_vkCmdEndRendering cmd_end_rendering = nullptr;
    PFN_vkCreateRenderPass2 create_render_pass2 = nullptr;
    PFN_vkGetBufferDeviceAddress get_buffer_device_address = nullptr;
    PFN_vkResetQueryPool reset_query_pool = nullptr;
    PFN_vkCmdDrawIndirectCount cmd_draw_indirect_count = nullptr;
    PFN_vkCmdDrawIndexedIndirectCount cmd_draw_indexed_indirect_count = nullptr;
};

// Both sets volkLoadInstance loaded, kept so SelectPromotedCommands can switch between them.
PromotedCommands g_core_commands;
PromotedCommands g_extension_commands;

/**
 * Keeps both sets of pointers volkLoadInstance loaded. The core names are aliases of the extension ones and take the
 * same arguments in the same types, so every call site in Forge stays as it is whichever set is selected.
 */
void CapturePromotedCommands()
{
    g_core_commands = {vkWaitSemaphores,         vkSignalSemaphore,    vkGetSemaphoreCounterValue, vkCmdPipelineBarrier2,
                       vkQueueSubmit2,           vkCmdWriteTimestamp2, vkCmdBeginRendering,        vkCmdEndRendering,
                       vkCreateRenderPass2,      vkGetBufferDeviceAddress, vkResetQueryPool,       vkCmdDrawIndirectCount,
                       vkCmdDrawIndexedIndirectCount};
    g_extension_commands = {vkWaitSemaphoresKHR,         vkSignalSemaphoreKHR,  vkGetSemaphoreCounterValueKHR,
                            vkCmdPipelineBarrier2KHR,    vkQueueSubmit2KHR,     vkCmdWriteTimestamp2KHR,
                            vkCmdBeginRenderingKHR,      vkCmdEndRenderingKHR,  vkCreateRenderPass2KHR,
                            vkGetBufferDeviceAddressKHR, vkResetQueryPoolEXT,   vkCmdDrawIndirectCountKHR,
                            vkCmdDrawIndexedIndirectCountKHR};
}

/** The newest instance version the loader offers, major and minor only; 1.0 for a loader too old to say. */
Rndr::u32 GetLoaderApiVersion()
{
    Rndr::u32 version = VK_API_VERSION_1_0;
    if (vkEnumerateInstanceVersion != nullptr && vkEnumerateInstanceVersion(&version) != VK_SUCCESS)
    {
        version = VK_API_VERSION_1_0;
    }
    return VK_MAKE_API_VERSION(0, VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version), 0);
}
#endif

/**
 * Holds the count for the length of Create. A context that gives up part way through never reaches its
 * destructor, so without this the count it took would never be given back.
 */
struct VolkUse
{
    bool committed = false;
    Rndr::ErrorCode status = Rndr::ErrorCode::Success;

    VolkUse() { status = AcquireVolk(); }
    ~VolkUse()
    {
        if (!committed && status == Rndr::ErrorCode::Success)
        {
            ReleaseVolk();
        }
    }

    VolkUse(const VolkUse&) = delete;
    VolkUse& operator=(const VolkUse&) = delete;
};

VkResult CreateDebugUtilsMessengerEXT(VkInstance instance, const VkDebugUtilsMessengerCreateInfoEXT* create_info,
                                      const VkAllocationCallbacks* allocator, VkDebugUtilsMessengerEXT* debug_messenger)
{
    auto func = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
    if (func != nullptr)
    {
        return func(instance, create_info, allocator, debug_messenger);
    }
    return VK_ERROR_EXTENSION_NOT_PRESENT;
}

VKAPI_ATTR VkBool32 VKAPI_CALL DebugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types,
                                             const VkDebugUtilsMessengerCallbackDataEXT* callback_data, void* user_data)
{
    using namespace Rndr::Forge;
    auto* log = static_cast<DebugMessageLog*>(user_data);
    // The values of DebugMessageTypeBits mirror VkDebugUtilsMessageTypeFlagBitsEXT, so the mask translates as
    // a cast, except for the bits of later extensions this does not name.
    const auto forge_types = static_cast<DebugMessageTypeBits>(types) & DebugMessageTypeBits::All;

    // Which types are worth writing down is the caller's to say, and a context that collects nothing has
    // nowhere to have said it, so it gets the default: everything.
    const DebugMessageTypeBits logged_types = log != nullptr ? log->logged_types : DebugMessageTypeBits::All;
    const bool is_logged = !!(forge_types & logged_types);

    DebugMessageSeverity forge_severity = DebugMessageSeverity::Info;
    if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0)
    {
        forge_severity = DebugMessageSeverity::Error;
        if (is_logged)
        {
            RNDR_LOG_ERROR("[Vulkan Validation] {}", callback_data->pMessage);
        }
    }
    else if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) != 0)
    {
        forge_severity = DebugMessageSeverity::Warning;
        if (is_logged)
        {
            RNDR_LOG_WARNING("[Vulkan Validation] {}", callback_data->pMessage);
        }
    }
    else if (is_logged)
    {
        RNDR_LOG_INFO("[Vulkan Validation] {}", callback_data->pMessage);
    }

    if (log == nullptr)
    {
        return VK_FALSE;
    }
    for (Rndr::i32 type_index = 0; type_index < 3; ++type_index)
    {
        const auto type_bit = static_cast<DebugMessageTypeBits>(1 << type_index);
        if (!!(forge_types & type_bit))
        {
            ++log->counts[static_cast<Rndr::i32>(forge_severity)][type_index];
        }
    }
    if (forge_severity == DebugMessageSeverity::Info)
    {
        // Only the count is kept. A long run reports thousands of these and none of them says anything went
        // wrong, so storing them would grow without bound to no purpose.
        return VK_FALSE;
    }
    if (log->messages.GetSize() < static_cast<Rndr::i32>(log->max_stored_messages))
    {
        // The names of the objects a message is about are handed over beside the text rather than inside it,
        // so a message about "shadow map" reads as one only if they are collected here.
        Opal::StringUtf8 objects;
        for (Rndr::u32 object_index = 0; object_index < callback_data->objectCount; ++object_index)
        {
            const char* object_name = callback_data->pObjects[object_index].pObjectName;
            if (object_name == nullptr)
            {
                continue;
            }
            if (!objects.IsEmpty())
            {
                RNDR_LOG_IF_FAILED(objects.Append(", "));
            }
            RNDR_LOG_IF_FAILED(objects.Append(object_name));
        }
        DebugMessage message{.severity = forge_severity, .types = forge_types, .objects = Opal::Move(objects)};
        RNDR_LOG_IF_FAILED(message.text.Assign(callback_data->pMessage));
        RNDR_LOG_IF_FAILED(log->messages.PushBack(Opal::Move(message)));
    }
    return VK_FALSE;
}

VkDebugUtilsMessengerCreateInfoEXT MakeDebugMessengerCreateInfo()
{
    VkDebugUtilsMessengerCreateInfoEXT debug_create_info{};
    debug_create_info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    debug_create_info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                        VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debug_create_info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                    VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    debug_create_info.pfnUserCallback = DebugCallback;
    debug_create_info.pUserData = nullptr;
    return debug_create_info;
}

constexpr const char* k_validation_layer_name = "VK_LAYER_KHRONOS_validation";

#if defined(RNDR_FORGE_VALIDATION)
/**
 * Check whether the validation layer is installed on this machine. It ships with the Vulkan SDK, so a build with
 * RNDR_FORGE_VALIDATION still has to cope with it being missing at run time.
 */
/**
 * The instance extensions a layer provides, which the implementation's own list leaves out: on a phone the
 * validation layer packaged with the app is what brings VK_EXT_debug_utils, and the driver does not have it.
 */
Opal::DynamicArray<VkExtensionProperties> GetLayerInstanceExtensions(const char* layer_name)
{
    Rndr::u32 count = 0;
    if (vkEnumerateInstanceExtensionProperties(layer_name, &count, nullptr) != VK_SUCCESS || count == 0)
    {
        return {};
    }
    Opal::DynamicArray<VkExtensionProperties> extensions = Opal::DynamicArray<VkExtensionProperties>::Create(count).GetValue();
    if (vkEnumerateInstanceExtensionProperties(layer_name, &count, extensions.GetData()) != VK_SUCCESS)
    {
        return {};
    }
    RNDR_LOG_IF_FAILED(extensions.Resize(count));
    return extensions;
}

bool IsValidationLayerAvailable()
{
    Rndr::u32 layer_count = 0;
    if (vkEnumerateInstanceLayerProperties(&layer_count, nullptr) != VK_SUCCESS || layer_count == 0)
    {
        return false;
    }
    Opal::DynamicArray<VkLayerProperties> layers = Opal::DynamicArray<VkLayerProperties>::Create(layer_count).GetValue();
    if (vkEnumerateInstanceLayerProperties(&layer_count, layers.GetData()) != VK_SUCCESS)
    {
        return false;
    }
    for (const VkLayerProperties& layer : layers)
    {
        if (strcmp(layer.layerName, k_validation_layer_name) == 0)
        {
            return true;
        }
    }
    return false;
}
#endif
}  // namespace

Opal::Expected<Rndr::Forge::GraphicsContext, Rndr::ErrorCode> Rndr::Forge::GraphicsContext::Create(const GraphicsContextDesc& desc)
{
    using Result = Opal::Expected<GraphicsContext, ErrorCode>;

    // Handed over to the destructor on the last line of this function, and given back by the guard on any
    // path out of here that gives up before then.
    VolkUse volk_use;
    if (volk_use.status != ErrorCode::Success)
    {
        return Result(volk_use.status);
    }

    GraphicsContext context;
    OPAL_TRY_LET(context.m_desc, desc.Clone());

    bool use_validation_layer = false;
#if defined(RNDR_FORGE_VALIDATION)
    use_validation_layer = IsValidationLayerAvailable();
    if (!use_validation_layer)
    {
        RNDR_LOG_WARNING("Vulkan validation layer requested but {} is not installed, continuing without it!", k_validation_layer_name);
    }
#endif

    // Check if all the requested instance extensions are supported
    Opal::DynamicArray<const char*> required_extensions = GetRequiredInstanceExtensions(desc, use_validation_layer);
    Opal::DynamicArray<VkExtensionProperties> supported_extensions = GetSupportedInstanceExtensions();
    bool use_layer_settings = false;
#if defined(RNDR_FORGE_VALIDATION)
    // The layer is enabled below, so what it provides is as good as what the implementation does.
    if (use_validation_layer)
    {
        for (const VkExtensionProperties& extension : GetLayerInstanceExtensions(k_validation_layer_name))
        {
            OPAL_TRY(supported_extensions.PushBack(extension));
            if (strcmp(extension.extensionName, VK_EXT_LAYER_SETTINGS_EXTENSION_NAME) == 0)
            {
                use_layer_settings = true;
                OPAL_TRY(required_extensions.PushBack(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME));
            }
        }
        if (!use_layer_settings)
        {
            RNDR_LOG_WARNING("Forge: the validation layer has no {}, so it wraps handles, and a video decode can crash the NVIDIA driver",
                             VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
        }
    }
#endif
    for (const char* required_extension_name : required_extensions)
    {
        bool is_found = false;
        for (const VkExtensionProperties& supported_extension : supported_extensions)
        {
            if (strcmp(required_extension_name, supported_extension.extensionName) == 0)
            {
                is_found = true;
                break;
            }
        }
        if (!is_found)
        {
            RNDR_LOG_ERROR("Forge: instance extension {} is not supported", required_extension_name);
            return Result(ErrorCode::FeatureNotSupported);
        }
    }
    // Taken where it is offered: present timing builds on it, and nothing else changes with it.
    bool is_requested = false;
    for (const char* required_extension_name : required_extensions)
    {
        is_requested = is_requested || strcmp(required_extension_name, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME) == 0;
    }
    bool is_offered = false;
    for (const VkExtensionProperties& supported_extension : supported_extensions)
    {
        is_offered = is_offered || strcmp(supported_extension.extensionName, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME) == 0;
    }
    if (is_offered && !is_requested)
    {
        OPAL_TRY(required_extensions.PushBack(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME));
    }
    context.m_surface_capabilities2_enabled = is_requested || is_offered;

    // Creation of instance
    VkApplicationInfo app_info{};
    app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app_info.pApplicationName = "Rndr Forge API";
    app_info.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    app_info.pEngineName = "RNDR";
    app_info.engineVersion = VK_MAKE_VERSION(1, 0, 0);
#if defined(RNDR_FORGE_VULKAN_1_1)
    // The newest version the loader and the desc allow, up to 1.3 and never below 1.1: a device is used at the lower of
    // this and its own version, and one that reaches 1.3 is then driven as the default build drives it.
    u32 api_version = GetLoaderApiVersion();
    api_version = api_version < VK_API_VERSION_1_3 ? api_version : VK_API_VERSION_1_3;
    if (context.m_desc.max_api_version != 0 && context.m_desc.max_api_version < api_version)
    {
        api_version = context.m_desc.max_api_version;
    }
    api_version = api_version > k_vulkan_api_version ? api_version : k_vulkan_api_version;
    context.m_api_version = VK_MAKE_API_VERSION(0, VK_API_VERSION_MAJOR(api_version), VK_API_VERSION_MINOR(api_version), 0);
#else
    context.m_api_version = k_vulkan_api_version;
#endif
    app_info.apiVersion = context.m_api_version;
    VkInstanceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create_info.pApplicationInfo = &app_info;
    create_info.enabledExtensionCount = static_cast<u32>(required_extensions.GetSize());
    create_info.ppEnabledExtensionNames = required_extensions.GetData();
    create_info.enabledLayerCount = 0;

    // The messenger below only covers the lifetime of the instance, so chaining a second one into the create info is
    // what makes the messages of vkCreateInstance and vkDestroyInstance visible.
    VkDebugUtilsMessengerCreateInfoEXT debug_create_info = MakeDebugMessengerCreateInfo();
    const bool collect_debug_messages = context.m_desc.collect_debug_messages || use_validation_layer;
    context.m_debug_utils_enabled = collect_debug_messages;
    if (collect_debug_messages)
    {
        context.m_debug_log = Opal::MakeShared<DebugMessageLog>(Opal::GetDefaultAllocator());
        if (!context.m_debug_log.IsValid())
        {
            return Result(ErrorCode::OutOfMemory);
        }
        context.m_debug_log->max_stored_messages = context.m_desc.max_stored_debug_messages;
        context.m_debug_log->logged_types = context.m_desc.logged_message_types;
        // The callback is handed the log rather than the context, since the context can be moved afterwards
        // and there is no way to update this pointer once the messenger exists.
        debug_create_info.pUserData = context.m_debug_log.Get();
        create_info.pNext = &debug_create_info;
    }
    if (use_validation_layer)
    {
        create_info.enabledLayerCount = 1;
        create_info.ppEnabledLayerNames = &k_validation_layer_name;
    }
    // The validation layer hands the driver each command's own structures rather than copies with its handles in.
    const VkBool32 unique_handles = VK_FALSE;
    const VkLayerSettingEXT unique_handles_setting{.pLayerName = k_validation_layer_name,
                                                   .pSettingName = "unique_handles",
                                                   .type = VK_LAYER_SETTING_TYPE_BOOL32_EXT,
                                                   .valueCount = 1,
                                                   .pValues = &unique_handles};
    VkLayerSettingsCreateInfoEXT layer_settings{
        .sType = VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT, .settingCount = 1, .pSettings = &unique_handles_setting};
    if (use_layer_settings)
    {
        layer_settings.pNext = create_info.pNext;
        create_info.pNext = &layer_settings;
    }

    VkResult result = vkCreateInstance(&create_info, nullptr, &context.m_instance);
    if (result != VK_SUCCESS)
    {
        RNDR_LOG_ERROR("Forge: {} failed: {}", "vkCreateInstance", VkResultToString(result));
        return Result(VkResultToErrorCode(result));
    }
    volkLoadInstance(context.m_instance);
#if defined(RNDR_FORGE_VULKAN_1_1)
    CapturePromotedCommands();
    SelectPromotedCommands(false);
#endif

    // Creation of debug messanger
    if (collect_debug_messages)
    {
        result = CreateDebugUtilsMessengerEXT(context.m_instance, &debug_create_info, nullptr, &context.m_debug_messenger);
        if (result != VK_SUCCESS)
        {
            // The instance above is released here rather than by context's destructor, which goes through
            // Destroy() and would give the volk count back as well - the guard takes that on its way out.
            vkDestroyInstance(context.m_instance, nullptr);
            context.m_instance = VK_NULL_HANDLE;
            RNDR_LOG_ERROR("Forge: {} failed: {}", "vkCreateDebugUtilsMessengerEXT", VkResultToString(result));
            return Result(VkResultToErrorCode(result));
        }
    }
    if (use_validation_layer)
    {
        RNDR_LOG_INFO("Vulkan validation layer enabled.");
    }
    // Past every way out, so the count this context holds is now the destructor's to give back.
    volk_use.committed = true;
    return Result(std::move(context));
}

Rndr::Forge::GraphicsContext::~GraphicsContext()
{
    Destroy();
}

void DestroyDebugUtilsMessengerEXT(VkInstance instance, VkDebugUtilsMessengerEXT debug_messenger, const VkAllocationCallbacks* allocator)
{
    auto func = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
    if (func != nullptr)
    {
        func(instance, debug_messenger, allocator);
    }
}

Rndr::Forge::GraphicsContext::GraphicsContext(Rndr::Forge::GraphicsContext&& other) noexcept
    : m_desc(Opal::Move(other.m_desc)),
      m_instance(other.m_instance),
      m_api_version(other.m_api_version),
      m_debug_messenger(other.m_debug_messenger),
      m_debug_log(Opal::Move(other.m_debug_log)),
      m_debug_utils_enabled(other.m_debug_utils_enabled),
      m_surface_capabilities2_enabled(other.m_surface_capabilities2_enabled)
{
    other.m_instance = VK_NULL_HANDLE;
    other.m_api_version = 0;
    other.m_debug_messenger = VK_NULL_HANDLE;
    other.m_desc = {};
    other.m_debug_log = {};
    other.m_debug_utils_enabled = false;
    other.m_surface_capabilities2_enabled = false;
}

Rndr::Forge::GraphicsContext& Rndr::Forge::GraphicsContext::operator=(Rndr::Forge::GraphicsContext&& other) noexcept
{
    if (this == &other)
    {
        return *this;
    }
    Destroy();

    m_instance = other.m_instance;
    m_api_version = other.m_api_version;
    m_debug_messenger = other.m_debug_messenger;
    m_desc = Opal::Move(other.m_desc);
    m_debug_log = Opal::Move(other.m_debug_log);
    m_debug_utils_enabled = other.m_debug_utils_enabled;
    m_surface_capabilities2_enabled = other.m_surface_capabilities2_enabled;

    other.m_instance = VK_NULL_HANDLE;
    other.m_api_version = 0;
    other.m_debug_messenger = VK_NULL_HANDLE;
    other.m_desc = {};
    other.m_debug_log = {};
    other.m_debug_utils_enabled = false;
    other.m_surface_capabilities2_enabled = false;

    return *this;
}

Opal::ArrayView<const Rndr::Forge::DebugMessage> Rndr::Forge::GraphicsContext::GetDebugMessages() const
{
    if (!m_debug_log.IsValid())
    {
        return {};
    }
    return {m_debug_log->messages.GetData(), m_debug_log->messages.GetSize()};
}

Opal::Expected<Rndr::u32, Rndr::ErrorCode> Rndr::Forge::GraphicsContext::GetDebugMessageCount(DebugMessageSeverity severity,
                                                                                              DebugMessageTypeBits types) const
{
    using Result = Opal::Expected<u32, ErrorCode>;

    if (severity != DebugMessageSeverity::Info && severity != DebugMessageSeverity::Warning && severity != DebugMessageSeverity::Error)
    {
        RNDR_LOG_ERROR("Forge: GetDebugMessageCount was given a severity that is none of the three: {}", static_cast<u32>(severity));
        return Result(ErrorCode::InvalidArgument);
    }
    if (!m_debug_log.IsValid())
    {
        return Result(0u);
    }
    u32 count = 0;
    for (i32 type_index = 0; type_index < 3; ++type_index)
    {
        const auto type_bit = static_cast<DebugMessageTypeBits>(1 << type_index);
        if (!!(types & type_bit))
        {
            count += m_debug_log->counts[static_cast<i32>(severity)][type_index];
        }
    }
    return Result(count);
}

void Rndr::Forge::GraphicsContext::ClearDebugMessages()
{
    if (!m_debug_log.IsValid())
    {
        return;
    }
    m_debug_log->messages.Clear();
    for (i32 severity_index = 0; severity_index < 3; ++severity_index)
    {
        for (i32 type_index = 0; type_index < 3; ++type_index)
        {
            m_debug_log->counts[severity_index][type_index] = 0;
        }
    }
}

void Rndr::Forge::GraphicsContext::Destroy()
{
    if (m_debug_messenger != VK_NULL_HANDLE)
    {
        DestroyDebugUtilsMessengerEXT(m_instance, m_debug_messenger, nullptr);
        m_debug_messenger = VK_NULL_HANDLE;
    }
    if (m_instance != VK_NULL_HANDLE)
    {
        vkDestroyInstance(m_instance, nullptr);
        m_instance = VK_NULL_HANDLE;
        // Holding an instance is what says this context counted itself in: a moved-from or empty one has none
        // and must not give back a count it never took.
        ReleaseVolk();
    }
}

Opal::DynamicArray<const char*> Rndr::Forge::GraphicsContext::GetRequiredInstanceExtensions(const Rndr::Forge::GraphicsContextDesc& desc,
                                                                                            bool use_validation_layer)
{
    Opal::DynamicArray<const char*> required_extension_names;
    if (desc.required_instance_extensions.GetSize() > 0)
    {
        RNDR_LOG_IF_FAILED(required_extension_names.Resize(desc.required_instance_extensions.GetSize()));
        for (int i = 0; i < desc.required_instance_extensions.GetSize(); ++i)
        {
            *required_extension_names[i] = desc.required_instance_extensions[i]->GetData();
        }
    }
    // We need this extension if we want to display the image to the display
    RNDR_LOG_IF_FAILED(required_extension_names.PushBack(VK_KHR_SURFACE_EXTENSION_NAME));
#if RNDR_WINDOWS
    // We need it if we want to display the image to the display on Windows
    RNDR_LOG_IF_FAILED(required_extension_names.PushBack(VK_KHR_WIN32_SURFACE_EXTENSION_NAME));
#elif RNDR_ANDROID
    RNDR_LOG_IF_FAILED(required_extension_names.PushBack(VK_KHR_ANDROID_SURFACE_EXTENSION_NAME));
#elif RNDR_LINUX
    // Same on Linux, where the window system is X11 reached through XCB
    RNDR_LOG_IF_FAILED(required_extension_names.PushBack(VK_KHR_XCB_SURFACE_EXTENSION_NAME));
#endif
    // The validation layer has nowhere to report to without the debug messenger, so it pulls in the extension itself.
    if (desc.collect_debug_messages || use_validation_layer)
    {
        RNDR_LOG_IF_FAILED(required_extension_names.PushBack(VK_EXT_DEBUG_UTILS_EXTENSION_NAME));
    }
    return required_extension_names;
}

Opal::DynamicArray<VkExtensionProperties> Rndr::Forge::GraphicsContext::GetSupportedInstanceExtensions()
{
    u32 count = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);

    Opal::DynamicArray<VkExtensionProperties> extensions;
    if (count == 0)
    {
        return extensions;
    }
    RNDR_LOG_IF_FAILED(extensions.Resize(count));
    vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.GetData());
    return extensions;
}

Opal::Expected<Opal::DynamicArray<Rndr::Forge::PhysicalDevice>, Rndr::ErrorCode> Rndr::Forge::GraphicsContext::EnumeratePhysicalDevices()
    const
{
    using Result = Opal::Expected<Opal::DynamicArray<PhysicalDevice>, ErrorCode>;

    u32 gpu_count = 0;
    RNDR_FORGE_VK_CHECK_EXPECTED(vkEnumeratePhysicalDevices(m_instance, &gpu_count, nullptr), "vkEnumeratePhysicalDevices", Result);

    // A machine with no Vulkan capable device reports that rather than handing back an empty list. Every
    // caller of this either indexes the first element or hands the list to SelectPhysicalDevice, and there is
    // nothing useful either can do with nothing - an empty list is a result every caller has to check for and
    // none of them did, which makes it an out of bounds read waiting for the one machine that has no device.
    //
    // Distinct from the codes above it, which say the enumeration itself failed. This one says it succeeded
    // and found nothing.
    if (gpu_count == 0)
    {
        RNDR_LOG_ERROR("Forge: this machine has no Vulkan capable physical device");
        return Result(ErrorCode::NoGraphicsDevice);
    }

    OPAL_TRY_LET(Opal::DynamicArray<VkPhysicalDevice> physical_devices, Opal::DynamicArray<VkPhysicalDevice>::Create(gpu_count));
    RNDR_FORGE_VK_CHECK_EXPECTED(vkEnumeratePhysicalDevices(m_instance, &gpu_count, physical_devices.GetData()),
                                 "vkEnumeratePhysicalDevices", Result);

    Opal::DynamicArray<PhysicalDevice> gpu_list;
    for (const VkPhysicalDevice& device : physical_devices)
    {
        Opal::Expected<PhysicalDevice, ErrorCode> physical_device = PhysicalDevice::Create(device, m_api_version);
        if (!physical_device.HasValue())
        {
            return Result(physical_device.GetError());
        }
        OPAL_TRY(gpu_list.PushBack(std::move(physical_device.GetValue())));
    }
    return Result(std::move(gpu_list));
}

#if defined(RNDR_FORGE_VULKAN_1_1)
void Rndr::Forge::SelectPromotedCommands(bool use_core)
{
    const PromotedCommands& commands = use_core ? g_core_commands : g_extension_commands;
    vkWaitSemaphores = commands.wait_semaphores;
    vkSignalSemaphore = commands.signal_semaphore;
    vkGetSemaphoreCounterValue = commands.get_semaphore_counter_value;
    vkCmdPipelineBarrier2 = commands.cmd_pipeline_barrier2;
    vkQueueSubmit2 = commands.queue_submit2;
    vkCmdWriteTimestamp2 = commands.cmd_write_timestamp2;
    vkCmdBeginRendering = commands.cmd_begin_rendering;
    vkCmdEndRendering = commands.cmd_end_rendering;
    vkCreateRenderPass2 = commands.create_render_pass2;
    vkGetBufferDeviceAddress = commands.get_buffer_device_address;
    vkResetQueryPool = commands.reset_query_pool;
    vkCmdDrawIndirectCount = commands.cmd_draw_indirect_count;
    vkCmdDrawIndexedIndirectCount = commands.cmd_draw_indexed_indirect_count;
}
#endif

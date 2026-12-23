#pragma once

#include <cstdlib>

#include <catch2/catch2.hpp>

#include "catch-no-exceptions.hpp"

#include "opal/container/expected.h"
#include "opal/container/string.h"
#include "opal/file-system.h"
#include "opal/logging.h"

#include "rndr/error-codes.hpp"
#include "rndr/forge/debug.hpp"
#include "rndr/forge/graphics-context.hpp"
#include "rndr/types.hpp"

/**
 * What the two Forge test files share: the validation report, the assertion built on it, and the
 * environment flag that turns a skipped run into a failing one. Everything else about a fixture differs
 * between them - the headless file builds a device and nothing more, the windowed one an application, a
 * window and a surface first - so the fixtures themselves stay where they are used.
 */
namespace ForgeTest
{

/**
 * Registers the log category that RNDR_LOG_* writes through, so the validation layer's report reaches the
 * console of a test run.
 *
 * Nothing else in a test binary does it. `Rndr::Application` registers the category and is the only thing
 * that does, so the messages were printed only by the runs that happened to build one first - a full run,
 * or one of the windowed suites - and a run of `[forge]` on its own collected the same messages and printed
 * none of them. The assertions never depended on this, since the fixture reads what the debug callback
 * collected rather than what was logged, but a person reading a failure did.
 *
 * At `Warning`, not the `Verbose` an application asks for: what a test run wants is what the layer objects
 * to, and the rest is the loader naming every ICD and layer file it opens, once per fixture. This runs
 * before main and `Rndr::Application` leaves a category that is already registered alone, so the level here
 * is the one a full run gets too.
 */
/**
 * What every context in the two test files is built with: the messages collected so the assertions can read
 * them, and only the ones about this code written to the log.
 *
 * The loader reports a layer manifest that some other application left on the machine at error severity,
 * once for every instance, and a suite that builds one per case turns that into hundreds of lines around
 * the two that matter. Those are General messages, so naming the other two types leaves them out of the
 * log. Nothing is left out of the counts or the storage, which is where the assertions look.
 */
inline bool RegisterLogCategory()
{
    Opal::Logger& logger = Opal::GetLogger();
    if (!logger.IsCategoryRegistered("Rndr"))
    {
        (void)logger.RegisterCategory("Rndr", Opal::LogLevel::Warning);
    }
    return true;
}

inline const bool g_log_category_registered = RegisterLogCategory();

/**
 * What the validation layer reported, as text, so a failure names the problem instead of only counting it.
 * Validation messages only: the loader reports a layer manifest that some other application left behind at
 * error severity, which says nothing about this code. Always empty in a build without RNDR_FORGE_VALIDATION,
 * where there is no layer to report anything.
 */
inline Opal::StringUtf8 CollectValidationErrors(const Rndr::Forge::GraphicsContext& context)
{
    using namespace Rndr;
    Opal::StringUtf8 report;
    for (const Forge::DebugMessage& message : context.GetDebugMessages())
    {
        if (message.severity == Forge::DebugMessageSeverity::Error && !!(message.types & Forge::DebugMessageTypeBits::Validation))
        {
            (void)report.Append(message.text);
            if (!message.objects.IsEmpty())
            {
                (void)report.Append(" [objects: ");
                (void)report.Append(message.objects);
                (void)report.Append("]");
            }
            (void)report.Append("\n");
        }
    }
    return report;
}

inline Rndr::u32 CountValidationErrors(const Rndr::Forge::GraphicsContext& context)
{
    using namespace Rndr;
    // Error and Validation are both real severities, so this only ever holds a count.
    return context.GetDebugMessageCount(Forge::DebugMessageSeverity::Error, Forge::DebugMessageTypeBits::Validation).GetValue();
}

inline void LoadVulkanFunctions([[maybe_unused]] const Rndr::Forge::GraphicsContext& context)
{
#if defined(RNDR_TEST_SHARED)
    if (volkGetLoadedInstance() == VK_NULL_HANDLE)
    {
        REQUIRE(volkInitialize() == VK_SUCCESS);
    }
    volkLoadInstance(context.GetInstance());
#endif
}

/**
 * The value a Forge call reported, failing the case with the code when it reported one instead. Everything
 * that is not itself about a failure goes through this, so an unexpected code names itself where it happened
 * rather than becoming a crash on the line after.
 */
template <typename T>
T Unwrap(Opal::Expected<T, Rndr::ErrorCode>&& result)
{
    const Rndr::u32 code = static_cast<Rndr::u32>(result.GetErrorOr(Rndr::ErrorCode::Success));
    INFO("Forge reported error code " << code);
    REQUIRE(result.HasValue());
    return std::move(result).GetValue();
}

/**
 * Whether an environment variable is set to anything but "0". _dupenv_s rather than getenv, which MSVC
 * deprecates and this build turns into an error.
 */
inline bool IsEnvironmentFlagSet(const char* name)
{
    bool is_set = false;
#if defined(_MSC_VER)
    char* value = nullptr;
    size_t size = 0;
    if (_dupenv_s(&value, &size, name) == 0 && value != nullptr)
    {
        is_set = value[0] != '0';
        free(value);
    }
#else
    const char* value = std::getenv(name);
    is_set = value != nullptr && value[0] != '0';
#endif
    return is_set;
}

/**
 * The desc every case builds its context from. RNDR_TEST_EXTENSION_PATH caps a RNDR_FORGE_VULKAN_1_1 build's instance at
 * 1.1, so a device that reaches 1.3 still goes through the extensions - the runs that hide extensions under the
 * profiles layer set it, or they would test the 1.3 path instead of the fallbacks.
 */
inline Rndr::Forge::GraphicsContextDesc TestContextDesc()
{
    Rndr::Forge::GraphicsContextDesc desc{
        .collect_debug_messages = true,
        .logged_message_types = Rndr::Forge::DebugMessageTypeBits::Validation | Rndr::Forge::DebugMessageTypeBits::Performance};
    if (IsEnvironmentFlagSet("RNDR_TEST_EXTENSION_PATH"))
    {
        desc.max_api_version = VK_API_VERSION_1_1;
    }
    return desc;
}

/**
 * Where the suite keeps what it writes and reads back: the shader cache and the scratch files. RNDR_TEST_DATA_DIR
 * when it is set, and the build directory beside the checkout otherwise. On a device the checkout's path means
 * nothing, so `adb shell` points the variable at what was pushed.
 * @param name A directory under the data directory.
 */
inline Opal::StringUtf8 GetTestDataPath(const char* name)
{
    Opal::StringUtf8 root;
#if defined(_MSC_VER)
    char* value = nullptr;
    size_t size = 0;
    if (_dupenv_s(&value, &size, "RNDR_TEST_DATA_DIR") == 0 && value != nullptr)
    {
        REQUIRE(root.Assign(value) == Opal::ErrorCode::Success);
        free(value);
    }
#else
    const char* value = std::getenv("RNDR_TEST_DATA_DIR");
    if (value != nullptr)
    {
        REQUIRE(root.Assign(value) == Opal::ErrorCode::Success);
    }
#endif
    if (root.IsEmpty())
    {
        REQUIRE(root.Assign(RNDR_CORE_ASSETS_DIR "/../build") == Opal::ErrorCode::Success);
    }
    // A checkout built elsewhere, such as CI's, has no build directory, and a directory is only made inside one that
    // exists. Already there is the ordinary case and not a failure, so the code is dropped rather than checked.
    (void)Opal::CreateDirectory(root);
    REQUIRE(root.Append("/") == Opal::ErrorCode::Success);
    REQUIRE(root.Append(name) == Opal::ErrorCode::Success);
    return root;
}

}  // namespace ForgeTest

/**
 * Fails the test with the text of the messages when the validation layer reported an error through this
 * context. For a case that builds its own context rather than a fixture.
 */
#define REQUIRE_NO_VALIDATION_ERROR_IN(context)                                                 \
    do                                                                                          \
    {                                                                                           \
        const Opal::StringUtf8 validation_errors = ForgeTest::CollectValidationErrors(context); \
        INFO(*validation_errors);                                                               \
        REQUIRE(ForgeTest::CountValidationErrors(context) == 0);                                \
    } while (false)

/** The same for a fixture, which is a context with a device on it. */
#define REQUIRE_NO_VALIDATION_ERROR(fixture) REQUIRE_NO_VALIDATION_ERROR_IN((fixture).context)

/**
 * The same check, with the device released first, so that an object nobody destroyed is named rather than
 * outliving the last assertion. Everything the case built on the device has to be gone before this.
 */
#define REQUIRE_NO_VALIDATION_ERROR_AT_TEARDOWN(fixture) \
    do                                                   \
    {                                                    \
        (fixture).DestroyDevice();                       \
        REQUIRE_NO_VALIDATION_ERROR(fixture);            \
    } while (false)

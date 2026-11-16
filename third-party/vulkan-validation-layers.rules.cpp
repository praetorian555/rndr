#include "builder/rules.hpp"

// Khronos's validation layer for Android, one library per ABI under its directory. The loader takes it from a
// debuggable app's own libraries, so it is packaged into the APK beside the app's.
BUILDER_EXTERNAL(ValidationLayer, e, t)
{
    const std::string_view abi = t.architecture == Architecture::Arm64 ? "arm64-v8a" : "x86_64";
    e.runtime_deps = {std::string(abi) + "/libVkLayer_khronos_validation.so"};
}

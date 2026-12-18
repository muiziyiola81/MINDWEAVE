#include "mindweave/foundation/project_metadata.hpp"

#if defined(__has_include)
#if __has_include("mindweave/foundation/build_config.hpp")
#include "mindweave/foundation/build_config.hpp"
#define MINDWEAVE_HAS_GENERATED_BUILD_CONFIG 1
#endif
#endif

namespace mindweave::foundation {

std::string SemanticVersion::to_string() const {
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
}

ProjectMetadata project_metadata() noexcept {
#ifdef MINDWEAVE_HAS_GENERATED_BUILD_CONFIG
    constexpr std::string_view kName = build_config::project_name;
    constexpr std::string_view kDescription = build_config::project_description;
    constexpr std::string_view kBuildType = build_config::build_type;
    constexpr bool kCmakeConfigured = true;
    constexpr SemanticVersion kVersion{
        static_cast<std::uint32_t>(build_config::version_major),
        static_cast<std::uint32_t>(build_config::version_minor),
        static_cast<std::uint32_t>(build_config::version_patch),
    };
#else
    constexpr std::string_view kName = "MINDWEAVE";
    constexpr std::string_view kDescription =
        "Universal intelligent organisational computing ecosystem";
    constexpr std::string_view kBuildType = "Standalone";
    constexpr bool kCmakeConfigured = false;
    constexpr SemanticVersion kVersion = project_version();
#endif

    return ProjectMetadata{
        .name = kName,
        .version = kVersion,
        .description = kDescription,
        .cpp_standard = is_cpp20_or_later() ? std::string_view{"C++20"} : std::string_view{"Pre-C++20"},
        .cpp_standard_macro = active_cpp_standard_macro(),
        .platform = detect_platform(),
        .compiler = detect_compiler(),
        .architecture = detect_architecture(),
        .build_type = kBuildType,
        .cmake_configured = kCmakeConfigured,
    };
}

} // namespace mindweave::foundation

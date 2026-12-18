#pragma once

#include "mindweave/foundation/platform.hpp"

#include <compare>
#include <cstdint>
#include <string>
#include <string_view>

namespace mindweave::foundation {

struct SemanticVersion {
    std::uint32_t major{0};
    std::uint32_t minor{0};
    std::uint32_t patch{0};

    [[nodiscard]] constexpr auto operator<=>(const SemanticVersion&) const noexcept = default;

    [[nodiscard]] std::string to_string() const;
};

struct ProjectMetadata {
    std::string_view name;
    SemanticVersion version;
    std::string_view description;
    std::string_view cpp_standard;
    long cpp_standard_macro{0};
    TargetPlatform platform{TargetPlatform::Unknown};
    CompilerKind compiler{CompilerKind::Unknown};
    Architecture architecture{Architecture::Unknown};
    std::string_view build_type;
    bool cmake_configured{false};
};

[[nodiscard]] constexpr SemanticVersion project_version() noexcept {
    return SemanticVersion{0U, 2U, 0U};
}

[[nodiscard]] constexpr long active_cpp_standard_macro() noexcept {
#if defined(_MSVC_LANG)
    return _MSVC_LANG;
#else
    return __cplusplus;
#endif
}

[[nodiscard]] constexpr bool is_cpp20_or_later() noexcept {
    return active_cpp_standard_macro() >= 202002L;
}

[[nodiscard]] ProjectMetadata project_metadata() noexcept;

} // namespace mindweave::foundation

#pragma once

#include <string_view>

namespace mindweave::foundation {

enum class TargetPlatform {
    Windows,
    Linux,
    Unknown
};

enum class CompilerKind {
    MSVC,
    GCC,
    Clang,
    Unknown
};

enum class Architecture {
    X86_64,
    ARM64,
    X86,
    Unknown
};

[[nodiscard]] constexpr TargetPlatform detect_platform() noexcept {
#if defined(_WIN32) || defined(MINDWEAVE_PLATFORM_WINDOWS)
    return TargetPlatform::Windows;
#elif defined(__linux__) || defined(MINDWEAVE_PLATFORM_LINUX)
    return TargetPlatform::Linux;
#else
    return TargetPlatform::Unknown;
#endif
}

[[nodiscard]] constexpr CompilerKind detect_compiler() noexcept {
#if defined(_MSC_VER) && !defined(__clang__)
    return CompilerKind::MSVC;
#elif defined(__clang__)
    return CompilerKind::Clang;
#elif defined(__GNUC__)
    return CompilerKind::GCC;
#else
    return CompilerKind::Unknown;
#endif
}

[[nodiscard]] constexpr Architecture detect_architecture() noexcept {
#if defined(__x86_64__) || defined(_M_X64)
    return Architecture::X86_64;
#elif defined(__aarch64__) || defined(_M_ARM64)
    return Architecture::ARM64;
#elif defined(__i386__) || defined(_M_IX86)
    return Architecture::X86;
#else
    return Architecture::Unknown;
#endif
}

[[nodiscard]] constexpr bool is_supported_initial_platform(TargetPlatform platform) noexcept {
    return platform == TargetPlatform::Windows || platform == TargetPlatform::Linux;
}

[[nodiscard]] constexpr std::string_view to_string(TargetPlatform platform) noexcept {
    switch (platform) {
        case TargetPlatform::Windows:
            return "Windows";
        case TargetPlatform::Linux:
            return "Linux";
        case TargetPlatform::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

[[nodiscard]] constexpr std::string_view to_string(CompilerKind compiler) noexcept {
    switch (compiler) {
        case CompilerKind::MSVC:
            return "MSVC";
        case CompilerKind::GCC:
            return "GCC";
        case CompilerKind::Clang:
            return "Clang";
        case CompilerKind::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

[[nodiscard]] constexpr std::string_view to_string(Architecture arch) noexcept {
    switch (arch) {
        case Architecture::X86_64:
            return "x86_64";
        case Architecture::ARM64:
            return "arm64";
        case Architecture::X86:
            return "x86";
        case Architecture::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

} // namespace mindweave::foundation

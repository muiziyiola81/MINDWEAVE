#include "mindweave/foundation/platform.hpp"
#include "mindweave/foundation/project_metadata.hpp"
#include "test_runner.hpp"

#include <string>
#include <string_view>

namespace {

using mindweave::foundation::Architecture;
using mindweave::foundation::CompilerKind;
using mindweave::foundation::SemanticVersion;
using mindweave::foundation::TargetPlatform;

MW_TEST(semantic_version_formatting_and_ordering) {
    constexpr SemanticVersion v0_1_0{0U, 1U, 0U};
    constexpr SemanticVersion v0_2_0{0U, 2U, 0U};
    constexpr SemanticVersion v1_0_0{1U, 0U, 0U};

    MW_EXPECT_EQ(v0_1_0.to_string(), std::string{"0.1.0"});
    MW_EXPECT_TRUE(v0_2_0 == mindweave::foundation::project_version());
    MW_EXPECT_TRUE(v0_1_0 < v0_2_0);
    MW_EXPECT_TRUE(v0_2_0 < v1_0_0);
    MW_EXPECT_NE(v0_1_0, v0_2_0);
}

MW_TEST(project_metadata_matches_mindweave_identity) {
    const auto meta = mindweave::foundation::project_metadata();

    MW_EXPECT_EQ(meta.name, std::string_view{"MINDWEAVE"});
    MW_EXPECT_EQ(meta.version.major, 0U);
    MW_EXPECT_EQ(meta.version.minor, 2U);
    MW_EXPECT_EQ(meta.version.patch, 0U);
    MW_EXPECT_EQ(meta.version.to_string(), std::string{"0.2.0"});
    MW_EXPECT_TRUE(!meta.description.empty());
    MW_EXPECT_EQ(meta.cpp_standard, std::string_view{"C++20"});
    MW_EXPECT_TRUE(meta.cpp_standard_macro >= 202002L);
    MW_EXPECT_TRUE(mindweave::foundation::is_cpp20_or_later());
}

MW_TEST(platform_and_compiler_detection_is_valid) {
    const auto meta = mindweave::foundation::project_metadata();

    MW_EXPECT_TRUE(mindweave::foundation::is_supported_initial_platform(meta.platform));
    MW_EXPECT_NE(meta.platform, TargetPlatform::Unknown);
    MW_EXPECT_NE(meta.compiler, CompilerKind::Unknown);
    MW_EXPECT_NE(mindweave::foundation::to_string(meta.platform), std::string_view{"Unknown"});
    MW_EXPECT_NE(mindweave::foundation::to_string(meta.compiler), std::string_view{"Unknown"});

    // Ensure architecture enum string mapping produces a non-empty label
    MW_EXPECT_TRUE(!mindweave::foundation::to_string(Architecture::X86_64).empty());
    MW_EXPECT_TRUE(!mindweave::foundation::to_string(Architecture::ARM64).empty());
}

} // namespace

int main() {
    return mindweave::test::run_all_tests();
}

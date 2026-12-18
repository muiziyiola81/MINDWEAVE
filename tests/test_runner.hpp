#pragma once

#include <exception>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace mindweave::test {

struct TestCase {
    std::string name;
    void (*fn)();
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> cases;
    return cases;
}

inline int register_test(const char* name, void (*fn)()) {
    registry().push_back(TestCase{name, fn});
    return 0;
}

class AssertionFailure final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

template <typename Lhs, typename Rhs>
void expect_eq(
    const Lhs& lhs,
    const Rhs& rhs,
    const char* lhs_expr,
    const char* rhs_expr,
    const char* file,
    int line
) {
    if (!(lhs == rhs)) {
        std::ostringstream oss;
        oss << file << ":" << line << ": Expected (" << lhs_expr << " == " << rhs_expr << ")";
        throw AssertionFailure(oss.str());
    }
}

template <typename Lhs, typename Rhs>
void expect_ne(
    const Lhs& lhs,
    const Rhs& rhs,
    const char* lhs_expr,
    const char* rhs_expr,
    const char* file,
    int line
) {
    if (!(lhs != rhs)) {
        std::ostringstream oss;
        oss << file << ":" << line << ": Expected (" << lhs_expr << " != " << rhs_expr << ")";
        throw AssertionFailure(oss.str());
    }
}

inline void expect_true(bool condition, const char* expr, const char* file, int line) {
    if (!condition) {
        std::ostringstream oss;
        oss << file << ":" << line << ": Expected true for (" << expr << ")";
        throw AssertionFailure(oss.str());
    }
}

inline int run_all_tests() {
    int passed = 0;
    int failed = 0;

    for (const auto& test : registry()) {
        try {
            test.fn();
            std::cout << "[PASS] " << test.name << "\n";
            ++passed;
        } catch (const std::exception& ex) {
            std::cerr << "[FAIL] " << test.name << " - " << ex.what() << "\n";
            ++failed;
        } catch (...) {
            std::cerr << "[FAIL] " << test.name << " - unknown exception\n";
            ++failed;
        }
    }

    std::cout << "Summary: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}

} // namespace mindweave::test

#define MW_CONCAT_IMPL(a, b) a##b
#define MW_CONCAT(a, b) MW_CONCAT_IMPL(a, b)

#define MW_TEST(test_name)                                                             \
    static void test_name();                                                           \
    static const int MW_CONCAT(mw_test_reg_, test_name) =                              \
        ::mindweave::test::register_test(#test_name, &test_name);                      \
    static void test_name()

#define MW_EXPECT_TRUE(cond) \
    ::mindweave::test::expect_true(static_cast<bool>(cond), #cond, __FILE__, __LINE__)

#define MW_EXPECT_EQ(lhs, rhs) \
    ::mindweave::test::expect_eq((lhs), (rhs), #lhs, #rhs, __FILE__, __LINE__)

#define MW_EXPECT_NE(lhs, rhs) \
    ::mindweave::test::expect_ne((lhs), (rhs), #lhs, #rhs, __FILE__, __LINE__)

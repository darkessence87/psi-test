#pragma once

#include <cmath>
#include <cstdio>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <source_location>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "psi_test.h"

// Every check below
//  - knows where it was written: a failure starts with "<file>:<line>: Failure";
//  - returns a detail::Check, so text can be added to the report of a failure:
//        EXPECT_EQ(a, b) << "after " << n << " steps";
//  - EXPECT_* goes on with the test, ASSERT_* leaves it.
// The last parameter (`where`) is filled in by the compiler: do not pass it.

namespace psi::test {

using Where = std::source_location;

namespace detail {
inline std::string ptr_to_str(const void *p) noexcept
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%p", p);
    return std::string(buf);
}

inline std::string narrow(std::basic_string_view<char8_t> text)
{
    return std::string(reinterpret_cast<const char *>(text.data()), text.size());
}

/// @return a passed check if @p ok, a failed one with the message that @p message makes otherwise.
template <typename MakeMessage>
inline Check verdict(bool ok, MakeMessage &&message, bool is_assert, const Where &where)
{
    if (ok) {
        return Check();
    }
    return Check(message(), is_assert, where);
}

/// The value of a failed EXPECT_TRUE / EXPECT_FALSE, as it was always printed: a number as it is.
template <typename T>
inline std::string truth_text(const T &value)
{
    if constexpr (std::is_arithmetic_v<T>) {
        return std::to_string(value);
    } else {
        return static_cast<bool>(value) ? "true" : "false";
    }
}

inline Check check_expr(bool value, const char *expression, bool is_assert, const Where &where = Where::current())
{
    return verdict(
        value,
        [&] { return std::string("[PSI-TEST] ") + (is_assert ? "REQUIRE(" : "CHECK(") + expression + ") is false"; },
        is_assert,
        where);
}

/// @return true if the exception is of type X (or of a type derived from it).
template <typename X>
inline bool is_exception(const std::exception_ptr &thrown)
{
    try {
        std::rethrow_exception(thrown);
    } catch (const X &) {
        return true;
    } catch (...) {
        return false;
    }
}

/// @return what() of the exception; empty if it is not a std::exception.
inline std::string what_of(const std::exception_ptr &thrown)
{
    try {
        std::rethrow_exception(thrown);
    } catch (const std::exception &e) {
        return std::string(": ") + e.what();
    } catch (...) {
        return {};
    }
}

// A failed ASSERT_* inside a checked statement is not "an exception of the statement": it still
// ends the test. Its exception comes out of a destructor (of detail::Check), and such a one must
// not be looked at through catch (...) with std::current_exception() or `throw;`: that breaks
// AddressSanitizer on Windows. So it has a handler of its own, and what ends the test is a new
// exception thrown outside of any handler.
[[noreturn]] inline void assertion_inside_statement()
{
    throw AssertionFailure("[PSI-TEST] an assertion failed inside the checked statement");
}

template <typename E, typename Fn>
inline Check check_throw(Fn &&fn, const char *statement, const char *type, bool is_assert, const Where &where = Where::current())
{
    const std::string what = std::string("[PSI-TEST] `") + statement + "` MUST throw " + type;
    bool assertion_failed = false;
    std::exception_ptr thrown;
    try {
        fn();
    } catch (const AssertionFailure &) {
        assertion_failed = true;
    } catch (...) {
        thrown = std::current_exception();
    }

    if (assertion_failed) {
        if (std::is_same_v<E, AssertionFailure>) {
            return Check();
        }
        assertion_inside_statement();
    }
    if (!thrown) {
        return Check(what + ", but it threw nothing", is_assert, where);
    }
    if (is_exception<E>(thrown)) {
        return Check();
    }
    if (is_exception<std::exception>(thrown)) {
        return Check(what + ", but it threw another exception" + what_of(thrown), is_assert, where);
    }
    return Check(what + ", but it threw something else", is_assert, where);
}

template <typename Fn>
inline Check check_any_throw(Fn &&fn, const char *statement, bool is_assert, const Where &where = Where::current())
{
    try {
        fn();
    } catch (...) {
        return Check();
    }
    return Check(std::string("[PSI-TEST] `") + statement + "` MUST throw, but it threw nothing", is_assert, where);
}

template <typename Fn>
inline Check check_no_throw(Fn &&fn, const char *statement, bool is_assert, const Where &where = Where::current())
{
    const std::string what = std::string("[PSI-TEST] `") + statement + "` MUST NOT throw";
    bool assertion_failed = false;
    std::exception_ptr thrown;
    try {
        fn();
    } catch (const AssertionFailure &) {
        assertion_failed = true;
    } catch (...) {
        thrown = std::current_exception();
    }

    if (assertion_failed) {
        assertion_inside_statement();
    }
    if (!thrown) {
        return Check();
    }
    if (is_exception<std::exception>(thrown)) {
        return Check(what + ", but it threw" + what_of(thrown), is_assert, where);
    }
    return Check(what + ", but it threw an exception of unknown type", is_assert, where);
}

template <typename T1, typename T2, typename T3>
inline Check check_near(T1 a, T2 b, T3 max_difference, bool is_assert, const Where &where)
{
    const auto left = static_cast<long double>(a);
    const auto right = static_cast<long double>(b);
    const long double difference = std::fabs(left - right);
    // Written so that a NaN on either side fails.
    return verdict(
        difference <= static_cast<long double>(max_difference),
        [&] {
            std::ostringstream text;
            text << "[PSI-TEST] arg1 (" << left << ") MUST be within " << static_cast<long double>(max_difference)
                 << " of arg2 (" << right << "), the difference is " << difference;
            return text.str();
        },
        is_assert,
        where);
}
} // namespace detail

enum class ComparisonOperation : uint8_t
{
    Equal,
    Greater,
    GreaterOrEqual,
    Less,
    LessOrEqual,
};

template <typename T>
concept non_bool_integral = std::integral<T> && !std::same_as<T, bool>;

template <typename T>
concept bool_integral = std::integral<T> && std::same_as<T, bool>;

template <typename T>
concept arithmetic = std::is_arithmetic_v<T>;

template <typename T1, typename T2>
    requires non_bool_integral<std::remove_cvref_t<T1>> && non_bool_integral<std::remove_cvref_t<T2>>
inline detail::Check COMPARE(T1 &&arg1,
                             T2 &&arg2,
                             ComparisonOperation op,
                             bool is_assert = false,
                             const Where &where = Where::current())
{
    bool res = false;
    const char *must = "";

    switch (op) {
    case ComparisonOperation::Equal:
        res = std::cmp_equal(arg1, arg2);
        must = "equal to";
        break;
    case ComparisonOperation::Greater:
        res = std::cmp_greater(arg1, arg2);
        must = "greater than";
        break;
    case ComparisonOperation::GreaterOrEqual:
        res = std::cmp_greater_equal(arg1, arg2);
        must = "greater than or equal to";
        break;
    case ComparisonOperation::Less:
        res = std::cmp_less(arg1, arg2);
        must = "less than";
        break;
    case ComparisonOperation::LessOrEqual:
        res = std::cmp_less_equal(arg1, arg2);
        must = "less than or equal to";
        break;
    }

    return detail::verdict(
        res,
        [&] {
            return "[PSI-TEST] arg1 (" + std::to_string(arg1) + ") MUST be " + must + " arg2 (" + std::to_string(arg2) + ")";
        },
        is_assert,
        where);
}

// ---------------------------------------------------------------------------------------------
// true / false
// ---------------------------------------------------------------------------------------------

template <typename T>
inline detail::Check EXPECT_TRUE(const T &arg, const Where &where = Where::current())
{
    return detail::verdict(static_cast<bool>(arg), [&] { return detail::truth_text(arg) + " not TRUE"; }, false, where);
}

template <typename T>
inline detail::Check EXPECT_FALSE(const T &arg, const Where &where = Where::current())
{
    return detail::verdict(!static_cast<bool>(arg), [&] { return detail::truth_text(arg) + " not FALSE"; }, false, where);
}

template <typename T>
inline detail::Check ASSERT_TRUE(const T &arg, const Where &where = Where::current())
{
    return detail::verdict(static_cast<bool>(arg), [&] { return detail::truth_text(arg) + " not TRUE"; }, true, where);
}

template <typename T>
inline detail::Check ASSERT_FALSE(const T &arg, const Where &where = Where::current())
{
    return detail::verdict(!static_cast<bool>(arg), [&] { return detail::truth_text(arg) + " not FALSE"; }, true, where);
}

// ---------------------------------------------------------------------------------------------
// equal
// ---------------------------------------------------------------------------------------------

template <typename T1, typename T2>
    requires non_bool_integral<std::remove_cvref_t<T1>> && non_bool_integral<std::remove_cvref_t<T2>>
inline detail::Check EXPECT_EQ(T1 &&arg1, T2 &&arg2, const Where &where = Where::current())
{
    return COMPARE(std::forward<T1>(arg1), std::forward<T2>(arg2), ComparisonOperation::Equal, false, where);
}

template <typename T1, typename T2>
    requires non_bool_integral<std::remove_cvref_t<T1>> && non_bool_integral<std::remove_cvref_t<T2>>
inline detail::Check ASSERT_EQ(T1 &&arg1, T2 &&arg2, const Where &where = Where::current())
{
    return COMPARE(std::forward<T1>(arg1), std::forward<T2>(arg2), ComparisonOperation::Equal, true, where);
}

template <typename T1, typename T2>
    requires bool_integral<std::remove_cvref_t<T1>> && bool_integral<std::remove_cvref_t<T2>>
inline detail::Check EXPECT_EQ(T1 &&a1, T2 &&a2, const Where &where = Where::current())
{
    return detail::verdict(
        a1 == a2,
        [&] { return std::string(a1 ? "true" : "false") + " not equal to " + (a2 ? "true" : "false"); },
        false,
        where);
}

template <typename T1, typename T2>
    requires bool_integral<std::remove_cvref_t<T1>> && bool_integral<std::remove_cvref_t<T2>>
inline detail::Check ASSERT_EQ(T1 &&a1, T2 &&a2, const Where &where = Where::current())
{
    return detail::verdict(
        a1 == a2,
        [&] { return std::string(a1 ? "true" : "false") + " not equal to " + (a2 ? "true" : "false"); },
        true,
        where);
}

template <typename T1, typename T2>
    requires std::is_pointer_v<std::remove_cvref_t<T1>>
             && (std::is_pointer_v<std::remove_cvref_t<T2>> || std::same_as<std::remove_cvref_t<T2>, std::nullptr_t>)
inline detail::Check EXPECT_EQ(T1 ptr1, T2 ptr2, const Where &where = Where::current())
{
    return detail::verdict(
        ptr1 == ptr2,
        [&] {
            const void *p1 = ptr1;
            const void *p2 = ptr2;
            return detail::ptr_to_str(p1) + " not equal to " + detail::ptr_to_str(p2);
        },
        false,
        where);
}

template <typename T1, typename T2>
    requires std::convertible_to<T1, std::string_view> && std::convertible_to<T2, std::string_view>
inline detail::Check EXPECT_EQ(T1 &&s1, T2 &&s2, const Where &where = Where::current())
{
    return detail::verdict(
        std::string_view {s1} == std::string_view {s2},
        [&] { return std::string(std::string_view(s1)) + " not equal to " + std::string(std::string_view(s2)); },
        false,
        where);
}

template <typename T1, typename T2>
    requires std::convertible_to<T1, std::string_view> && std::convertible_to<T2, std::string_view>
inline detail::Check ASSERT_EQ(T1 &&s1, T2 &&s2, const Where &where = Where::current())
{
    return detail::verdict(
        std::string_view {s1} == std::string_view {s2},
        [&] { return std::string(std::string_view(s1)) + " not equal to " + std::string(std::string_view(s2)); },
        true,
        where);
}

template <typename T1, typename T2>
    requires std::convertible_to<T1, std::string_view> && std::convertible_to<T2, std::string_view>
inline detail::Check EXPECT_CONTAINS(T1 &&haystack, T2 &&needle, const Where &where = Where::current())
{
    const std::string_view h {haystack};
    const std::string_view n {needle};
    return detail::verdict(
        h.find(n) != std::string_view::npos,
        [&] { return std::string("\"") + std::string(h) + "\" does not contain \"" + std::string(n) + "\""; },
        false,
        where);
}

template <typename T1, typename T2>
    requires std::convertible_to<T1, std::string_view> && std::convertible_to<T2, std::string_view>
inline detail::Check ASSERT_CONTAINS(T1 &&haystack, T2 &&needle, const Where &where = Where::current())
{
    const std::string_view h {haystack};
    const std::string_view n {needle};
    return detail::verdict(
        h.find(n) != std::string_view::npos,
        [&] { return std::string("\"") + std::string(h) + "\" does not contain \"" + std::string(n) + "\""; },
        true,
        where);
}

template <typename T1, typename T2>
    requires std::convertible_to<T1, std::basic_string_view<char8_t>>
             && std::convertible_to<T2, std::basic_string_view<char8_t>>
inline detail::Check EXPECT_EQ(T1 &&a, T2 &&b, const Where &where = Where::current())
{
    const std::basic_string_view<char8_t> left {a};
    const std::basic_string_view<char8_t> right {b};
    return detail::verdict(
        left == right,
        [&] { return detail::narrow(left) + " not equal to " + detail::narrow(right); },
        false,
        where);
}

template <typename T1, typename T2>
    requires std::convertible_to<T1, std::wstring_view> && std::convertible_to<T2, std::wstring_view>
inline detail::Check EXPECT_EQ(const T1 &a, const T2 &b, const Where &where = Where::current())
{
    if (std::wstring_view {a} == std::wstring_view {b}) {
        return detail::Check();
    }
    return detail::Check(std::wstring(std::wstring_view {a}) + L" not equal to " + std::wstring(std::wstring_view {b}),
                         false,
                         where);
}

template <typename T1, typename T2>
    requires std::convertible_to<T1, std::wstring_view> && std::convertible_to<T2, std::wstring_view>
inline detail::Check ASSERT_EQ(T1 &&s1, T2 &&s2, const Where &where = Where::current())
{
    if (std::wstring_view {s1} == std::wstring_view {s2}) {
        return detail::Check();
    }
    return detail::Check(std::wstring(std::wstring_view {s1}) + L" not equal to " + std::wstring(std::wstring_view {s2}),
                         true,
                         where);
}

template <typename T1, typename T2>
    requires std::floating_point<std::remove_cvref_t<T1>> && std::floating_point<std::remove_cvref_t<T2>>
inline detail::Check EXPECT_EQ(T1 &&arg1, T2 &&arg2, const Where &where = Where::current())
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wfloat-equal"
    const bool equal = arg1 == arg2;
#pragma clang diagnostic pop
    return detail::verdict(
        equal,
        [&] { return std::to_string(arg1) + " not equal to " + std::to_string(arg2); },
        false,
        where);
}

template <typename T1, typename T2>
    requires std::equality_comparable_with<T1, T2>
inline detail::Check EXPECT_EQ(const std::vector<T1> &a, const std::vector<T2> &b, const Where &where = Where::current())
{
    if (a.size() != b.size()) {
        return detail::Check(std::string("std::vector<T1> and std::vector<T2> sizes are not equal"), false, where);
    }

    // Each element that differs is a failure of its own, reported at the place of this check.
    for (size_t i = 0; i < a.size(); ++i) {
        EXPECT_EQ(a[i], b[i], where) << "(element " << i << " of the vectors)";
    }
    return detail::Check();
}

template <typename K1, typename V1, typename K2, typename V2>
    requires std::equality_comparable_with<K1, K2> && std::equality_comparable_with<V1, V2>
inline detail::Check EXPECT_EQ(const std::map<K1, V1> &a, const std::map<K2, V2> &b, const Where &where = Where::current())
{
    if (a.size() != b.size()) {
        return detail::Check(std::string("std::map<K1, V1> and std::map<K2, V2> sizes are not equal"), false, where);
    }

    auto it1 = a.begin();
    auto it2 = b.begin();
    for (size_t i = 0; it1 != a.end() && it2 != b.end(); ++i) {
        EXPECT_EQ(it1->first, it2->first, where) << "(key " << i << " of the maps)";
        EXPECT_EQ(it1->second, it2->second, where) << "(value " << i << " of the maps)";
        ++it1;
        ++it2;
    }
    return detail::Check();
}

// ---------------------------------------------------------------------------------------------
// not equal
// ---------------------------------------------------------------------------------------------

template <typename T1, typename T2>
    requires std::is_pointer_v<std::remove_cvref_t<T1>>
             && (std::is_pointer_v<std::remove_cvref_t<T2>> || std::same_as<std::remove_cvref_t<T2>, std::nullptr_t>)
inline detail::Check EXPECT_NE(T1 ptr1, T2 ptr2, const Where &where = Where::current())
{
    return detail::verdict(
        ptr1 != ptr2,
        [&] {
            const void *p1 = ptr1;
            const void *p2 = ptr2;
            return detail::ptr_to_str(p1) + " MUST NOT be equal to " + detail::ptr_to_str(p2);
        },
        false,
        where);
}

template <typename T1, typename T2>
inline detail::Check EXPECT_NE(const std::shared_ptr<T1> &ptr1,
                               const std::shared_ptr<T2> &ptr2,
                               const Where &where = Where::current())
{
    return detail::verdict(
        ptr1 != ptr2,
        [&] {
            const void *p1 = ptr1.get();
            const void *p2 = ptr2.get();
            return detail::ptr_to_str(p1) + " MUST NOT be equal to " + detail::ptr_to_str(p2);
        },
        false,
        where);
}

template <typename T>
inline detail::Check EXPECT_NE(const std::shared_ptr<T> &ptr, std::nullptr_t, const Where &where = Where::current())
{
    return detail::verdict(
        ptr != nullptr,
        [&] {
            const void *p = ptr.get();
            return detail::ptr_to_str(p) + " not equal to nullptr";
        },
        false,
        where);
}

template <typename T>
inline detail::Check EXPECT_NE(std::nullptr_t, const std::shared_ptr<T> &ptr, const Where &where = Where::current())
{
    return EXPECT_NE(ptr, nullptr, where);
}

template <typename T1, typename T2>
    requires non_bool_integral<std::remove_cvref_t<T1>> && non_bool_integral<std::remove_cvref_t<T2>>
inline detail::Check EXPECT_NE(T1 &&arg1, T2 &&arg2, const Where &where = Where::current())
{
    return detail::verdict(
        !std::cmp_equal(arg1, arg2),
        [&] {
            return "[PSI-TEST] arg1 (" + std::to_string(arg1) + ") MUST NOT be equal to arg2 (" + std::to_string(arg2) + ")";
        },
        false,
        where);
}

template <typename T1, typename T2>
    requires std::convertible_to<T1, std::string_view> && std::convertible_to<T2, std::string_view>
             && (!std::is_pointer_v<std::remove_cvref_t<T1>> || !std::is_pointer_v<std::remove_cvref_t<T2>>)
inline detail::Check EXPECT_NE(T1 &&s1, T2 &&s2, const Where &where = Where::current())
{
    return detail::verdict(
        std::string_view {s1} != std::string_view {s2},
        [&] { return "[PSI-TEST] both strings are \"" + std::string(std::string_view(s1)) + "\", they MUST differ"; },
        false,
        where);
}

// ---------------------------------------------------------------------------------------------
// order
// ---------------------------------------------------------------------------------------------

// Two template parameters, like EXPECT_LE: with one, EXPECT_GE(x, 3) for an lvalue x did not compile.
template <typename T1, typename T2>
    requires std::integral<std::remove_cvref_t<T1>> && std::integral<std::remove_cvref_t<T2>>
inline detail::Check EXPECT_GE(T1 &&arg1, T2 &&arg2, const Where &where = Where::current())
{
    return COMPARE(std::forward<T1>(arg1), std::forward<T2>(arg2), ComparisonOperation::GreaterOrEqual, false, where);
}

template <typename T1, typename T2>
    requires std::integral<std::remove_cvref_t<T1>> && std::integral<std::remove_cvref_t<T2>>
inline detail::Check ASSERT_GE(T1 &&arg1, T2 &&arg2, const Where &where = Where::current())
{
    return COMPARE(std::forward<T1>(arg1), std::forward<T2>(arg2), ComparisonOperation::GreaterOrEqual, true, where);
}

template <typename T1, typename T2>
    requires std::integral<std::remove_cvref_t<T1>> && std::integral<std::remove_cvref_t<T2>>
inline detail::Check EXPECT_LE(T1 &&arg1, T2 &&arg2, const Where &where = Where::current())
{
    return COMPARE(std::forward<T1>(arg1), std::forward<T2>(arg2), ComparisonOperation::LessOrEqual, false, where);
}

template <typename T1, typename T2>
    requires std::integral<std::remove_cvref_t<T1>> && std::integral<std::remove_cvref_t<T2>>
inline detail::Check EXPECT_GT(T1 &&arg1, T2 &&arg2, const Where &where = Where::current())
{
    return COMPARE(std::forward<T1>(arg1), std::forward<T2>(arg2), ComparisonOperation::Greater, false, where);
}

template <typename T1, typename T2>
    requires std::integral<std::remove_cvref_t<T1>> && std::integral<std::remove_cvref_t<T2>>
inline detail::Check EXPECT_LT(T1 &&arg1, T2 &&arg2, const Where &where = Where::current())
{
    return COMPARE(std::forward<T1>(arg1), std::forward<T2>(arg2), ComparisonOperation::Less, false, where);
}

// ---------------------------------------------------------------------------------------------
// near
// ---------------------------------------------------------------------------------------------

/// Passes if |arg1 - arg2| <= max_difference. A NaN on either side fails.
template <arithmetic T1, arithmetic T2, arithmetic T3>
inline detail::Check EXPECT_NEAR(T1 arg1, T2 arg2, T3 max_difference, const Where &where = Where::current())
{
    return detail::check_near(arg1, arg2, max_difference, false, where);
}

template <arithmetic T1, arithmetic T2, arithmetic T3>
inline detail::Check ASSERT_NEAR(T1 arg1, T2 arg2, T3 max_difference, const Where &where = Where::current())
{
    return detail::check_near(arg1, arg2, max_difference, true, where);
}

// ---------------------------------------------------------------------------------------------
// mocks
// ---------------------------------------------------------------------------------------------

template <typename R, typename... Args>
inline FnExpectation<R, Args...> &EXPECT_CALL(std::shared_ptr<MockedFn<std::function<R(Args...)>>> fn,
                                              int expected_calls_number)
{
    auto exp = std::make_shared<FnExpectation<R, Args...>>(expected_calls_number, fn);
    auto exp_ptr = exp.get();
    if (auto ptr = TestLib::fn_expectations()) {
        ptr->emplace_back(std::move(exp));
    }
    return *exp_ptr;
}

// Defined in psi_mock.cpp: declared `inline` here it could not be linked from any other file.
void MOCK_VERIFY_EXPECTATIONS();

} // namespace psi::test

// ---------------------------------------------------------------------------------------------
// Checks that need the text of what they check: macros (so they need no `using namespace`).
// ---------------------------------------------------------------------------------------------

/// A failure shows the expression as it is written: "CHECK(a.size() == b.size()) is false".
/// PSI_CHECK goes on with the test, PSI_REQUIRE leaves it. Text can be added with <<.
#define PSI_CHECK(expression) ::psi::test::detail::check_expr(static_cast<bool>(expression), #expression, false)
#define PSI_REQUIRE(expression) ::psi::test::detail::check_expr(static_cast<bool>(expression), #expression, true)

// The short names, unless something else in the program already uses them.
#ifndef CHECK
#define CHECK(expression) PSI_CHECK(expression)
#endif
#ifndef REQUIRE
#define REQUIRE(expression) PSI_REQUIRE(expression)
#endif

/// The statement must throw an exception of the type (or of a type derived from it).
#define EXPECT_THROW(statement, exception_type)                                                                        \
    ::psi::test::detail::check_throw<exception_type>([&]() { statement; }, #statement, #exception_type, false)
#define ASSERT_THROW(statement, exception_type)                                                                        \
    ::psi::test::detail::check_throw<exception_type>([&]() { statement; }, #statement, #exception_type, true)

/// The statement must throw, whatever it is.
#define EXPECT_ANY_THROW(statement) ::psi::test::detail::check_any_throw([&]() { statement; }, #statement, false)
#define ASSERT_ANY_THROW(statement) ::psi::test::detail::check_any_throw([&]() { statement; }, #statement, true)

/// The statement must not throw; the report of a failure shows what() of the exception.
#define EXPECT_NO_THROW(statement) ::psi::test::detail::check_no_throw([&]() { statement; }, #statement, false)
#define ASSERT_NO_THROW(statement) ::psi::test::detail::check_no_throw([&]() { statement; }, #statement, true)

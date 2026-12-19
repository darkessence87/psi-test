#pragma once

// Tests of the framework itself: failure paths, the runner and the command line.
//
// The cases that must FAIL live in the DISABLED_SelfTest group, so a normal run skips them
// (the summary lists them as disabled). The Runner tests run them through a nested
// TestLib::run() with an explicit filter and check its result and output.

#include "psi/test/TestHelper.h"
#include "psi/test/psi_mock.h"

#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace psi::test {

namespace selftest {

inline bool g_reached_after_assert = false;
inline int g_asserts_thrown = 0;

/// The buffer std::cout (std::wcout) writes through in this program: it passes everything on to the
/// real one, or keeps it as text while an OutputCapture is alive.
///
/// It is put in place once, before main() (see g_capture_installed), and stays there. Putting a
/// buffer in and taking it out for every capture is not safe while another thread writes to the
/// stream (the psi-logger writer thread prints its records to std::cout): on Windows a write locks
/// the stream's buffer before it and unlocks the stream's buffer after it, so a buffer changed in
/// between leaves the first one locked for ever, and the next write to it never returns.
template <typename CharT>
class SwitchBuf : public std::basic_streambuf<CharT>
{
    using Base = std::basic_streambuf<CharT>;

public:
    static SwitchBuf &instance()
    {
        static auto *buf = new SwitchBuf(); // never destroyed: the stream uses it until the process ends
        return *buf;
    }

    /// Puts this buffer into the stream. Called once, while the program has one thread.
    void install(std::basic_ostream<CharT> &stream)
    {
        m_real = stream.rdbuf(this);
    }

    void startCapture()
    {
        std::lock_guard lock(m_mtx);
        m_text.clear();
        ++m_captures; // a capture inside another one starts the text anew, and the outer one goes on after it
    }

    void stopCapture()
    {
        std::lock_guard lock(m_mtx);
        --m_captures;
    }

    std::basic_string<CharT> text() const
    {
        std::lock_guard lock(m_mtx);
        return m_text;
    }

protected:
    typename Base::int_type overflow(typename Base::int_type ch) override
    {
        if (Base::traits_type::eq_int_type(ch, Base::traits_type::eof())) {
            return Base::traits_type::not_eof(ch);
        }
        std::lock_guard lock(m_mtx);
        if (m_captures > 0) {
            m_text.push_back(Base::traits_type::to_char_type(ch));
            return ch;
        }
        return m_real ? m_real->sputc(Base::traits_type::to_char_type(ch)) : ch;
    }

    std::streamsize xsputn(const CharT *s, std::streamsize n) override
    {
        std::lock_guard lock(m_mtx);
        if (m_captures > 0) {
            m_text.append(s, static_cast<size_t>(n));
            return n;
        }
        return m_real ? m_real->sputn(s, n) : n;
    }

    int sync() override
    {
        std::lock_guard lock(m_mtx);
        return (m_captures > 0 || !m_real) ? 0 : m_real->pubsync();
    }

private:
    mutable std::mutex m_mtx;
    Base *m_real = nullptr;
    int m_captures = 0;
    std::basic_string<CharT> m_text;
};

/// Puts the switching buffers into std::cout and std::wcout before main() starts.
inline const bool g_capture_installed = []() {
    SwitchBuf<char>::instance().install(std::cout);
    SwitchBuf<wchar_t>::instance().install(std::wcout);
    return true;
}();

/// Captures std::cout and std::wcout while alive.
class OutputCapture
{
public:
    OutputCapture()
    {
        SwitchBuf<char>::instance().startCapture();
        SwitchBuf<wchar_t>::instance().startCapture();
    }

    ~OutputCapture()
    {
        SwitchBuf<char>::instance().stopCapture();
        SwitchBuf<wchar_t>::instance().stopCapture();
    }

    OutputCapture(const OutputCapture &) = delete;
    OutputCapture &operator=(const OutputCapture &) = delete;

    std::string out() const
    {
        return SwitchBuf<char>::instance().text();
    }

    std::wstring wout() const
    {
        return SwitchBuf<wchar_t>::instance().text();
    }
};

struct NestedRun {
    int failed = 0;
    std::string out;
    std::wstring wout;
};

inline NestedRun run_nested(const std::string &filter, bool also_run_disabled = false)
{
    OutputCapture capture;
    NestedRun r;
    r.failed = TestLib::run(TestLib::CmdOptions {.filter = filter, .color = false, .also_run_disabled = also_run_disabled});
    r.out = capture.out();
    r.wout = capture.wout();
    return r;
}

inline size_t count_of(const std::string &text, const std::string &what)
{
    size_t n = 0;
    for (auto pos = text.find(what); pos != std::string::npos; pos = text.find(what, pos + 1)) {
        ++n;
    }
    return n;
}

} // namespace selftest

// ----------------------------------------------------------------------------
// Cases that must fail (run only through the Runner tests below)
// ----------------------------------------------------------------------------

TEST(DISABLED_SelfTest, passes) {}

TEST(DISABLED_SelfTest, passes_too) {}

TEST(DISABLED_SelfTest, integral_comparisons_fail)
{
    int one = 1;
    EXPECT_EQ(one, 2);
    EXPECT_LE(3, one);
    EXPECT_GE(one, 3);
    COMPARE(1, 2, ComparisonOperation::Greater);
    COMPARE(2, 1, ComparisonOperation::Less);
}

TEST(DISABLED_SelfTest, bool_checks_fail)
{
    EXPECT_EQ(true, false);
    EXPECT_TRUE(false);
    EXPECT_FALSE(true);
}

TEST(DISABLED_SelfTest, value_checks_fail)
{
    int x = 0;
    int y = 0;
    EXPECT_EQ(&x, &y);
    EXPECT_NE(&x, &x);
    auto sp = std::make_shared<int>(1);
    std::shared_ptr<int> empty;
    EXPECT_NE(sp, sp);
    EXPECT_NE(empty, nullptr);
    EXPECT_NE(nullptr, empty);
    EXPECT_EQ(std::string("abc"), std::string("abd"));
    EXPECT_CONTAINS(std::string("haystack"), std::string("needle"));
    EXPECT_EQ(std::u8string(u8"a"), std::u8string(u8"b"));
    EXPECT_EQ(1.5, 2.5);
}

TEST(DISABLED_SelfTest, wide_string_check_fails)
{
    EXPECT_EQ(std::wstring(L"left"), std::wstring(L"right"));
}

TEST(DISABLED_SelfTest, container_checks_fail)
{
    EXPECT_EQ(std::vector<int> {1, 2}, std::vector<int> {1});
    EXPECT_EQ(std::vector<int> {1, 2}, std::vector<int> {1, 3});
    EXPECT_EQ(std::map<int, int> {{1, 1}}, std::map<int, int> {});
    EXPECT_EQ(std::map<int, int> {{1, 1}}, std::map<int, int> {{1, 2}});
}

TEST(DISABLED_SelfTest, assert_stops_the_test)
{
    selftest::g_reached_after_assert = false;
    ASSERT_TRUE(false);
    selftest::g_reached_after_assert = true;
}

TEST(DISABLED_SelfTest, every_assert_throws)
{
    selftest::g_asserts_thrown = 0;
    auto expect_throw = [](auto &&fn) {
        try {
            fn();
        } catch (const AssertionFailure &) {
            ++selftest::g_asserts_thrown;
        }
    };
    expect_throw([] { ASSERT_FALSE(true); });
    expect_throw([] { ASSERT_EQ(1, 2); });
    expect_throw([] { ASSERT_EQ(true, false); });
    expect_throw([] { ASSERT_EQ(std::string("a"), std::string("b")); });
    expect_throw([] { ASSERT_EQ(std::wstring(L"a"), std::wstring(L"b")); });
    expect_throw([] { ASSERT_GE(1, 2); });
}

TEST(DISABLED_SelfTest, throws_std_exception)
{
    throw std::logic_error("boom from the code under test");
}

TEST(DISABLED_SelfTest, throws_unknown)
{
    throw 42;
}

TEST(DISABLED_SelfTest, mock_call_count_mismatch)
{
    auto mock = MockedFn<std::function<void(int)>>::create();
    EXPECT_CALL(mock, 2);
    mock->fn()(1);
}

TEST(DISABLED_SelfTest, mock_args_mismatch)
{
    auto counted = MockedFn<std::function<void(int)>>::create();
    EXPECT_CALL(counted, 1).WithArgs(1).WithArgs(2); // two expected calls listed, one made
    counted->fn()(1);

    auto mismatched = MockedFn<std::function<void(int)>>::create();
    EXPECT_CALL(mismatched, 1).WithArgs(7);
    mismatched->fn()(8);
}

TEST(DISABLED_SelfTest, mock_arg_contains_fails)
{
    auto mock = MockedFn<std::function<void(int, std::string)>>::create();
    EXPECT_CALL(mock, 1).WithArgContains(0, "x").WithArgContains(1, "needle");
    mock->fn()(1, "haystack");
}

// ----------------------------------------------------------------------------
// Runner
// ----------------------------------------------------------------------------

TEST(Runner, failing_checks_fail_the_test_and_report_why)
{
    const auto r = selftest::run_nested("DISABLED_SelfTest.integral_comparisons_fail:DISABLED_SelfTest.bool_checks_fail");
    EXPECT_EQ(r.failed, 2);
    EXPECT_CONTAINS(r.out, std::string("arg1 (1) MUST be equal to arg2 (2)"));
    EXPECT_CONTAINS(r.out, std::string("arg1 (3) MUST be less than or equal to arg2 (1)"));
    EXPECT_CONTAINS(r.out, std::string("arg1 (1) MUST be greater than or equal to arg2 (3)"));
    EXPECT_CONTAINS(r.out, std::string("arg1 (1) MUST be greater than arg2 (2)"));
    EXPECT_CONTAINS(r.out, std::string("arg1 (2) MUST be less than arg2 (1)"));
    EXPECT_CONTAINS(r.out, std::string("true not equal to false"));
    EXPECT_CONTAINS(r.out, std::string("0 not TRUE"));
    EXPECT_CONTAINS(r.out, std::string("1 not FALSE"));
    EXPECT_CONTAINS(r.out, std::string("[  FAILED  ] 2 tests, listed below:"));
    EXPECT_CONTAINS(r.out, std::string("2 FAILED TESTS"));
}

TEST(Runner, value_and_container_checks_report_failures)
{
    const auto r = selftest::run_nested("DISABLED_SelfTest.value_checks_fail:DISABLED_SelfTest.container_checks_fail:"
                                        "DISABLED_SelfTest.wide_string_check_fails");
    EXPECT_EQ(r.failed, 3);
    EXPECT_CONTAINS(r.out, std::string("abc not equal to abd"));
    EXPECT_CONTAINS(r.out, std::string("\"haystack\" does not contain \"needle\""));
    EXPECT_CONTAINS(r.out, std::string("a not equal to b"));
    EXPECT_CONTAINS(r.out, std::string("not equal to nullptr"));
    EXPECT_CONTAINS(r.out, std::string("1.500000 not equal to 2.500000"));
    EXPECT_CONTAINS(r.out, std::string("std::vector<T1> and std::vector<T2> sizes are not equal"));
    EXPECT_CONTAINS(r.out, std::string("arg1 (2) MUST be equal to arg2 (3)"));
    EXPECT_CONTAINS(r.out, std::string("std::map<K1, V1> and std::map<K2, V2> sizes are not equal"));
    EXPECT_CONTAINS(r.out, std::string("arg1 (1) MUST be equal to arg2 (2)"));
    EXPECT_TRUE(r.wout.find(L"left not equal to right") != std::wstring::npos);
}

TEST(Runner, failed_assert_stops_only_its_test)
{
    // Used to terminate the whole run: the assertion's exception was not caught.
    const auto r = selftest::run_nested("DISABLED_SelfTest.assert_stops_the_test:DISABLED_SelfTest.passes");
    EXPECT_EQ(r.failed, 1);
    EXPECT_FALSE(selftest::g_reached_after_assert);
    EXPECT_CONTAINS(r.out, std::string("[  FAILED  ] DISABLED_SelfTest.assert_stops_the_test"));
    EXPECT_CONTAINS(r.out, std::string("[       OK ] DISABLED_SelfTest.passes"));
}

TEST(Runner, every_assert_variant_throws_assertion_failure)
{
    const auto r = selftest::run_nested("DISABLED_SelfTest.every_assert_throws");
    EXPECT_EQ(r.failed, 1);
    EXPECT_EQ(selftest::g_asserts_thrown, 6);
}

TEST(Runner, exception_from_a_test_fails_only_that_test)
{
    const auto r = selftest::run_nested(
        "DISABLED_SelfTest.throws_std_exception:DISABLED_SelfTest.throws_unknown:DISABLED_SelfTest.passes");
    EXPECT_EQ(r.failed, 2);
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] uncaught exception: boom from the code under test"));
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] uncaught exception of unknown type"));
    EXPECT_CONTAINS(r.out, std::string("[       OK ] DISABLED_SelfTest.passes"));
}

TEST(Runner, mock_expectation_failures)
{
    const auto r = selftest::run_nested("DISABLED_SelfTest.mock_call_count_mismatch:DISABLED_SelfTest.mock_args_mismatch:"
                                        "DISABLED_SelfTest.mock_arg_contains_fails");
    EXPECT_EQ(r.failed, 3);
    EXPECT_CONTAINS(r.out, std::string("m_expected_calls (2) MUST be equal to m_function.m_calls_count (1)"));
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] Args count mismatch"));
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] Args mismatch at call 0"));
    EXPECT_CONTAINS(r.out, std::string("WithArgContains: arg 0 is not a string"));
    EXPECT_CONTAINS(r.out, std::string("WithArgContains: \"haystack\" does not contain \"needle\""));
}

TEST(Runner, outer_test_state_survives_a_nested_run)
{
    // After a nested run the outer test is current again: its checks still count.
    auto mock = MockedFn<std::function<void()>>::create();
    EXPECT_CALL(mock, 1);
    selftest::run_nested("DISABLED_SelfTest.passes");
    EXPECT_TRUE(TestLib::current_running_test() != nullptr);
    mock->fn()();
}

// ----------------------------------------------------------------------------
// Filter
// ----------------------------------------------------------------------------

TEST(Filter, wildcard_does_not_run_disabled_tests)
{
    const auto r = selftest::run_nested("DISABLED_SelfTest.*");
    EXPECT_EQ(r.failed, 0);
    EXPECT_CONTAINS(r.out, std::string("Running 0 tests from 0 test suites."));
    EXPECT_CONTAINS(r.out, std::string("DISABLED TESTS"));
}

TEST(Filter, exact_name_runs_a_disabled_test)
{
    const auto r = selftest::run_nested("DISABLED_SelfTest.passes");
    EXPECT_EQ(r.failed, 0);
    EXPECT_CONTAINS(r.out, std::string("Running 1 test from 1 test suite."));
    EXPECT_CONTAINS(r.out, std::string("[  PASSED  ] 1 test."));
}

TEST(Filter, globs_and_negative_patterns)
{
    // "?" and a trailing "*"; also_run_disabled lets wildcards select disabled tests.
    auto r = selftest::run_nested("DISABLED_SelfTes?.pass*", true);
    EXPECT_EQ(r.failed, 0);
    EXPECT_CONTAINS(r.out, std::string("Running 2 tests from 1 test suite."));

    // Negative patterns after '-' (documented in --help, previously not implemented).
    r = selftest::run_nested("DISABLED_SelfTest.pass*-*too", true);
    EXPECT_CONTAINS(r.out, std::string("Running 1 test from 1 test suite."));
    EXPECT_CONTAINS(r.out, std::string("DISABLED_SelfTest.passes"));
    EXPECT_EQ(selftest::count_of(r.out, "passes_too"), size_t(0));

    // Empty pieces between ':' are ignored; '*' in the middle.
    r = selftest::run_nested("::DISABLED_*.*es_too:", true);
    EXPECT_CONTAINS(r.out, std::string("Running 1 test from 1 test suite."));
    EXPECT_CONTAINS(r.out, std::string("DISABLED_SelfTest.passes_too"));

    // A trailing '*' may match nothing.
    r = selftest::run_nested("DISABLED_SelfTest.passes*-*too", true);
    EXPECT_CONTAINS(r.out, std::string("Running 1 test from 1 test suite."));

    // Nothing matches.
    r = selftest::run_nested("NoSuchGroup.*");
    EXPECT_CONTAINS(r.out, std::string("Running 0 tests from 0 test suites."));
}

TEST(Filter, list_tests_prints_groups_and_names)
{
    selftest::OutputCapture capture;
    const int rc = TestLib::run(TestLib::CmdOptions {.list_tests = true});
    const auto out = capture.out();
    EXPECT_EQ(rc, 0);
    EXPECT_CONTAINS(out, std::string("DISABLED_SelfTest.\n  passes\n"));
    EXPECT_CONTAINS(out, std::string("Filter.\n"));
}

TEST(Filter, run_with_filter_string)
{
    selftest::OutputCapture capture;
    EXPECT_EQ(TestLib::run(std::string("DISABLED_SelfTest.passes_too")), 0);
    // Colour is on here (the default): the status and the name are separated by escape codes.
    EXPECT_CONTAINS(capture.out(), std::string("[       OK ]"));
    EXPECT_CONTAINS(capture.out(), std::string(" DISABLED_SelfTest.passes_too ("));
}

// ----------------------------------------------------------------------------
// Command line
// ----------------------------------------------------------------------------

namespace selftest {
inline TestLib::CmdOptions parse(std::vector<std::string> args)
{
    args.insert(args.begin(), "test.exe");
    std::vector<char *> argv;
    for (auto &a : args) {
        argv.push_back(a.data());
    }
    return TestLib::parse_args(std::span<char *>(argv.data(), argv.size()));
}
} // namespace selftest

TEST(CommandLine, defaults)
{
    const auto o = selftest::parse({});
    EXPECT_EQ(o.filter, std::string(""));
    EXPECT_FALSE(o.list_tests);
    EXPECT_TRUE(o.color);
    EXPECT_FALSE(o.also_run_disabled);
}

TEST(CommandLine, gtest_options)
{
    const auto o = selftest::parse(
        {"--gtest_list_tests", "--gtest_also_run_disabled_tests", "--gtest_color=no", "--gtest_filter=A.*:B.c"});
    EXPECT_TRUE(o.list_tests);
    EXPECT_TRUE(o.also_run_disabled);
    EXPECT_FALSE(o.color);
    EXPECT_EQ(o.filter, std::string("A.*:B.c"));

    EXPECT_TRUE(selftest::parse({"--gtest_color=yes"}).color);
    EXPECT_EQ(selftest::parse({"--gtest_filter=*"}).filter, std::string(""));
}

TEST(CommandLine, filter_options)
{
    EXPECT_EQ(selftest::parse({"--filter=X.y"}).filter, std::string("X.y"));
    EXPECT_EQ(selftest::parse({"--filter", "X.z"}).filter, std::string("X.z"));
    // "--filter" without a value and unknown options are ignored.
    EXPECT_EQ(selftest::parse({"--unknown", "--filter"}).filter, std::string(""));
}

// ----------------------------------------------------------------------------
// Expectation helpers
// ----------------------------------------------------------------------------

TEST(Expectations, verify_helpers_keep_passing_expectations)
{
    auto mock = MockedFn<std::function<void(int)>>::create();
    EXPECT_CALL(mock, 1).WithArgs(3);
    mock->fn()(3);
    TestLib::verify_and_clear_expectations();

    auto mock2 = MockedFn<std::function<void(std::string)>>::create();
    EXPECT_CALL(mock2, 1).WithArgContains(0, "ell");
    mock2->fn()("hello");
    TestLib::verify_expectations();
    MOCK_VERIFY_EXPECTATIONS();
}

TEST(TestHelper, time_functions_report)
{
    selftest::OutputCapture capture;
    int calls = 0;
    TestHelper::timeFn("us", [&] { ++calls; }, 2);
    TestHelper::timeFn_nano("ns", [&] { ++calls; }, 3);
    EXPECT_EQ(calls, 5);
    EXPECT_CONTAINS(capture.out(), std::string("[us] average fn() us: "));
    EXPECT_CONTAINS(capture.out(), std::string("[ns] average fn() ns: "));
}

} // namespace psi::test

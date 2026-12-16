#pragma once

// Tests of what a check reports (the place, the added text), of the checks that take an
// expression or a statement, of fixtures, of parameterized tests and of the JUnit report.
//
// As in psi_runner_tests.h, the cases that must FAIL are in DISABLED_ groups and are run by the
// tests below through a nested TestLib::run().

#include "psi_runner_tests.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <thread>

namespace psi::test {

namespace selftest {
inline int g_failure_line = 0;
inline bool g_reached_after_require = false;

[[noreturn]] inline void throws_runtime_error()
{
    throw std::runtime_error("boom");
}

inline void throws_nothing() {}

/// Counts what a fixture goes through.
namespace FixtureLog {
inline int constructed = 0;
inline int set_up = 0;
inline int torn_down = 0;
inline int destroyed = 0;

inline void reset()
{
    constructed = set_up = torn_down = destroyed = 0;
}
} // namespace FixtureLog

inline std::string read_file(const std::filesystem::path &path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
} // namespace selftest

// ----------------------------------------------------------------------------
// Cases that must fail
// ----------------------------------------------------------------------------

TEST(DISABLED_SelfTest, failure_has_a_place_and_added_text)
{
    const int left = 41;
    selftest::g_failure_line = __LINE__ + 1;
    EXPECT_TRUE(false) << "left in the queue: " << left << ", expected none";
    EXPECT_EQ(1, 2) << "second note";
    EXPECT_EQ(std::wstring(L"wide"), std::wstring(L"other")) << "third note";
}

TEST(DISABLED_SelfTest, expression_checks_fail)
{
    const int a = 1;
    const std::vector<int> v {1, 2, 3};
    CHECK(a == 2) << "a is " << a;
    PSI_CHECK(v.size() > 5 && a < 0);
    selftest::g_reached_after_require = false;
    REQUIRE(v.empty());
    selftest::g_reached_after_require = true;
}

TEST(DISABLED_SelfTest, near_checks_fail)
{
    EXPECT_NEAR(1.0, 1.5, 0.1);
    EXPECT_NEAR(10, 14, 3);
    EXPECT_NEAR(std::numeric_limits<double>::quiet_NaN(), 1.0, 100.0) << "a NaN is near nothing";
}

TEST(DISABLED_SelfTest, throw_checks_fail)
{
    EXPECT_THROW(selftest::throws_nothing(), std::runtime_error);
    EXPECT_THROW(throw std::logic_error("wrong kind"), std::runtime_error) << "note on a throw check";
    EXPECT_THROW(throw 42, std::runtime_error);
    EXPECT_ANY_THROW(selftest::throws_nothing());
    EXPECT_NO_THROW(selftest::throws_runtime_error());
    EXPECT_NO_THROW(throw 42);
}

TEST(DISABLED_SelfTest, assert_throw_stops_the_test)
{
    selftest::g_reached_after_require = false;
    ASSERT_NO_THROW(selftest::throws_runtime_error());
    selftest::g_reached_after_require = true;
}

TEST(DISABLED_SelfTest, assert_inside_a_checked_statement_stops_the_test)
{
    selftest::g_reached_after_require = false;
    EXPECT_NO_THROW(ASSERT_TRUE(false));
    selftest::g_reached_after_require = true;
}

TEST(DISABLED_SelfTest, assert_inside_a_throw_check_stops_the_test)
{
    selftest::g_reached_after_require = false;
    EXPECT_THROW(ASSERT_EQ(1, 2), std::logic_error);
    selftest::g_reached_after_require = true;
}

TEST(DISABLED_SelfTest, not_equal_and_order_checks_fail)
{
    EXPECT_NE(3, 3);
    EXPECT_NE(std::string("same"), std::string("same"));
    EXPECT_GT(1, 2);
    EXPECT_LT(2, 1);
}

TEST(DISABLED_SelfTest, hangs)
{
    // Only for a run with --timeout-ms (it ends the process, so no test here runs it).
    std::this_thread::sleep_for(std::chrono::seconds(3));
}

struct DISABLED_FixtureSelfTest {
    DISABLED_FixtureSelfTest()
    {
        ++selftest::FixtureLog::constructed;
    }
    ~DISABLED_FixtureSelfTest()
    {
        ++selftest::FixtureLog::destroyed;
    }
    void SetUp()
    {
        ++selftest::FixtureLog::set_up;
        value = 7;
    }
    void TearDown()
    {
        ++selftest::FixtureLog::torn_down;
    }
    int value = 0;
};

TEST_F(DISABLED_FixtureSelfTest, body_sees_what_set_up_made)
{
    EXPECT_EQ(value, 7);
    value = 8; // the next test gets a fixture of its own
}

TEST_F(DISABLED_FixtureSelfTest, failed_assert_still_tears_down)
{
    EXPECT_EQ(value, 7);
    ASSERT_TRUE(false);
}

TEST_F(DISABLED_FixtureSelfTest, exception_still_tears_down)
{
    throw std::runtime_error("from a fixture test");
}

TEST_PARAM(DISABLED_ParamSelfTest, odd_values_pass, int, 1, 2, 3, 5)
{
    EXPECT_EQ(param % 2, 1);
}

// ----------------------------------------------------------------------------
// Checks
// ----------------------------------------------------------------------------

TEST(Checks, failure_reports_file_line_and_added_text)
{
    const auto r = selftest::run_nested("DISABLED_SelfTest.failure_has_a_place_and_added_text");
    EXPECT_EQ(r.failed, 1);
    EXPECT_CONTAINS(r.out, "psi_checks_tests.h:" + std::to_string(selftest::g_failure_line) + ": Failure\n0 not TRUE\n"
                               + "left in the queue: 41, expected none\n");
    EXPECT_CONTAINS(r.out, "psi_checks_tests.h:" + std::to_string(selftest::g_failure_line + 1) + ": Failure\n"
                               + "[PSI-TEST] arg1 (1) MUST be equal to arg2 (2)\nsecond note\n");
    EXPECT_CONTAINS(r.out, "psi_checks_tests.h:" + std::to_string(selftest::g_failure_line + 2) + ": Failure\n");
    EXPECT_CONTAINS(r.out, std::string("third note\n"));
    EXPECT_TRUE(r.wout.find(L"wide not equal to other") != std::wstring::npos);
}

TEST(Checks, passed_check_takes_added_text_and_prints_nothing)
{
    selftest::OutputCapture capture;
    int built = 0;
    const auto note = [&built]() {
        ++built;
        return std::string("note");
    };
    EXPECT_TRUE(true) << "never shown";
    EXPECT_EQ(2, 2) << note();
    ASSERT_EQ(std::string("a"), std::string("a")) << 1 << 2.5 << 'c';
    EXPECT_TRUE(EXPECT_TRUE(true).passed());
    EXPECT_EQ(capture.out(), std::string(""));
    EXPECT_EQ(built, 1); // the arguments of << are evaluated; only their formatting is skipped
}

TEST(Checks, checks_take_what_converts_to_bool)
{
    const auto owned = std::make_unique<int>(1);
    const std::optional<int> some = 3;
    const std::optional<int> none;
    int number = 0;
    EXPECT_TRUE(owned);
    EXPECT_TRUE(some);
    EXPECT_FALSE(none);
    EXPECT_TRUE(&number);
    EXPECT_FALSE(number);
}

TEST(Checks, expression_checks_show_the_expression)
{
    const auto r = selftest::run_nested("DISABLED_SelfTest.expression_checks_fail");
    EXPECT_EQ(r.failed, 1);
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] CHECK(a == 2) is false\na is 1\n"));
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] CHECK(v.size() > 5 && a < 0) is false"));
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] REQUIRE(v.empty()) is false"));
    EXPECT_FALSE(selftest::g_reached_after_require);

    CHECK(1 + 1 == 2) << "not shown";
    REQUIRE(!r.out.empty());
}

TEST(Checks, near)
{
    EXPECT_NEAR(1.0, 1.05, 0.1);
    EXPECT_NEAR(1.0f, 0.95, 0.1L);
    EXPECT_NEAR(10, 12, 2);
    EXPECT_NEAR(-1.0, 1.0, 2.0);
    ASSERT_NEAR(3.14159, 3.14, 0.01);

    const auto r = selftest::run_nested("DISABLED_SelfTest.near_checks_fail");
    EXPECT_EQ(r.failed, 1);
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] arg1 (1) MUST be within 0.1 of arg2 (1.5), the difference is 0.5"));
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] arg1 (10) MUST be within 3 of arg2 (14), the difference is 4"));
    EXPECT_CONTAINS(r.out, std::string("a NaN is near nothing"));
    EXPECT_EQ(selftest::count_of(r.out, ": Failure"), size_t(3));
}

TEST(Checks, throw_and_no_throw)
{
    EXPECT_THROW(selftest::throws_runtime_error(), std::runtime_error);
    EXPECT_THROW(selftest::throws_runtime_error(), std::exception); // a base of what is thrown
    EXPECT_THROW(throw 42, int);
    EXPECT_ANY_THROW(throw 42);
    EXPECT_NO_THROW(selftest::throws_nothing());
    ASSERT_THROW(selftest::throws_runtime_error(), std::runtime_error);
    ASSERT_ANY_THROW(selftest::throws_runtime_error());
    ASSERT_NO_THROW(selftest::throws_nothing());

    int calls = 0;
    EXPECT_NO_THROW(++calls; ++calls);
    EXPECT_EQ(calls, 2);

    auto r = selftest::run_nested("DISABLED_SelfTest.throw_checks_fail");
    EXPECT_EQ(r.failed, 1);
    EXPECT_CONTAINS(r.out, std::string("`selftest::throws_nothing()` MUST throw std::runtime_error, but it threw nothing"));
    EXPECT_CONTAINS(r.out, std::string("MUST throw std::runtime_error, but it threw another exception: wrong kind\n"
                                       "note on a throw check"));
    EXPECT_CONTAINS(r.out, std::string("`throw 42` MUST throw std::runtime_error, but it threw something else"));
    EXPECT_CONTAINS(r.out, std::string("`selftest::throws_nothing()` MUST throw, but it threw nothing"));
    EXPECT_CONTAINS(r.out, std::string("`selftest::throws_runtime_error()` MUST NOT throw, but it threw: boom"));
    EXPECT_CONTAINS(r.out, std::string("`throw 42` MUST NOT throw, but it threw an exception of unknown type"));
    EXPECT_EQ(selftest::count_of(r.out, ": Failure"), size_t(6));

    r = selftest::run_nested("DISABLED_SelfTest.assert_throw_stops_the_test");
    EXPECT_EQ(r.failed, 1);
    EXPECT_FALSE(selftest::g_reached_after_require);

    // a failed ASSERT_* inside the statement is not "an exception of the statement": it ends the test
    for (const char *name : {"DISABLED_SelfTest.assert_inside_a_checked_statement_stops_the_test",
                             "DISABLED_SelfTest.assert_inside_a_throw_check_stops_the_test"}) {
        r = selftest::run_nested(name);
        EXPECT_EQ(r.failed, 1);
        EXPECT_FALSE(selftest::g_reached_after_require);
        EXPECT_EQ(selftest::count_of(r.out, ": Failure"), size_t(1));
    }
}

TEST(Checks, not_equal_and_order)
{
    EXPECT_NE(1, 2);
    EXPECT_NE(std::string("a"), std::string("b"));
    EXPECT_GT(2, 1);
    EXPECT_LT(1u, 2);

    const auto r = selftest::run_nested("DISABLED_SelfTest.not_equal_and_order_checks_fail");
    EXPECT_EQ(r.failed, 1);
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] arg1 (3) MUST NOT be equal to arg2 (3)"));
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] both strings are \"same\", they MUST differ"));
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] arg1 (1) MUST be greater than arg2 (2)"));
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] arg1 (2) MUST be less than arg2 (1)"));
}

// ----------------------------------------------------------------------------
// Fixtures
// ----------------------------------------------------------------------------

struct FixtureTest : Test {
    std::vector<int> values;
    bool set_up_ran = false;

protected:
    void SetUp() override
    {
        values = {1, 2, 3};
        set_up_ran = true;
    }
    int sum() const
    {
        int total = 0;
        for (const int v : values) {
            total += v;
        }
        return total;
    }
};

TEST_F(FixtureTest, body_uses_the_members_of_the_fixture)
{
    EXPECT_TRUE(set_up_ran);
    EXPECT_EQ(sum(), 6); // protected members too
    values.push_back(4);
}

TEST_F(FixtureTest, each_test_gets_a_fixture_of_its_own)
{
    EXPECT_EQ(values.size(), size_t(3));
}

/// A fixture needs neither a base class nor SetUp() or TearDown().
struct PlainFixture {
    int answer = 42;
};

TEST_F(PlainFixture, class_without_set_up_is_a_fixture_too)
{
    EXPECT_EQ(answer, 42);
}

TEST(Fixtures, life_of_a_fixture)
{
    selftest::FixtureLog::reset();
    auto r = selftest::run_nested("DISABLED_FixtureSelfTest.body_sees_what_set_up_made");
    EXPECT_EQ(r.failed, 0);
    EXPECT_EQ(selftest::FixtureLog::constructed, 1);
    EXPECT_EQ(selftest::FixtureLog::set_up, 1);
    EXPECT_EQ(selftest::FixtureLog::torn_down, 1);
    EXPECT_EQ(selftest::FixtureLog::destroyed, 1);

    // TearDown() and the destructor run after a failed ASSERT_* and after an exception as well.
    selftest::FixtureLog::reset();
    r = selftest::run_nested("DISABLED_FixtureSelfTest.*", true);
    EXPECT_EQ(r.failed, 2);
    EXPECT_CONTAINS(r.out, std::string("Running 3 tests from 1 test suite."));
    EXPECT_CONTAINS(r.out, std::string("[       OK ] DISABLED_FixtureSelfTest.body_sees_what_set_up_made"));
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] uncaught exception: from a fixture test"));
    EXPECT_EQ(selftest::FixtureLog::constructed, 3);
    EXPECT_EQ(selftest::FixtureLog::set_up, 3);
    EXPECT_EQ(selftest::FixtureLog::torn_down, 3);
    EXPECT_EQ(selftest::FixtureLog::destroyed, 3);
}

// ----------------------------------------------------------------------------
// Parameterized tests
// ----------------------------------------------------------------------------

namespace selftest {
inline int g_param_sum = 0;
inline std::vector<std::string> g_param_texts;
} // namespace selftest

TEST_PARAM(Parameterized, body_runs_once_per_value, int, 1, 10, 100)
{
    selftest::g_param_sum += param;
}

TEST_PARAM(Parameterized, value_of_any_copyable_type, std::string, "alpha", "", "gamma delta")
{
    selftest::g_param_texts.push_back(param);
}

TEST(Parameterized, zz_every_value_was_run)
{
    // The tests of a group run in the order they are written, so this one comes last.
    EXPECT_EQ(selftest::g_param_sum, 111);
    EXPECT_EQ(selftest::g_param_texts, (std::vector<std::string> {"alpha", "", "gamma delta"}));
}

TEST(Parameterized, failed_value_is_named_and_shown)
{
    const auto r = selftest::run_nested("DISABLED_ParamSelfTest.*", true);
    EXPECT_EQ(r.failed, 1);
    EXPECT_CONTAINS(r.out, std::string("Running 4 tests from 1 test suite."));
    EXPECT_CONTAINS(r.out, std::string("[       OK ] DISABLED_ParamSelfTest.odd_values_pass/0"));
    EXPECT_CONTAINS(r.out, std::string("[PSI-TEST] the parameter of this test: 2"));
    EXPECT_CONTAINS(r.out, std::string("[  FAILED  ] DISABLED_ParamSelfTest.odd_values_pass/1"));
    EXPECT_CONTAINS(r.out, std::string("[       OK ] DISABLED_ParamSelfTest.odd_values_pass/3"));

    // One value can be chosen by its name.
    const auto one = selftest::run_nested("DISABLED_ParamSelfTest.odd_values_pass/2");
    EXPECT_EQ(one.failed, 0);
    EXPECT_CONTAINS(one.out, std::string("Running 1 test from 1 test suite."));
}

// ----------------------------------------------------------------------------
// JUnit report, command line
// ----------------------------------------------------------------------------

TEST(Report, junit_file_lists_tests_and_failures)
{
    const auto file = std::filesystem::temp_directory_path() / "psi_test_selftest_report.xml";
    {
        selftest::OutputCapture capture;
        const int failed = TestLib::run(TestLib::CmdOptions {
            .filter = "DISABLED_SelfTest.passes:DISABLED_SelfTest.failure_has_a_place_and_added_text:"
                      "DISABLED_SelfTest.throws_std_exception:DISABLED_ParamSelfTest.odd_values_pass/0",
            .color = false,
            .junit_file = file.string()});
        EXPECT_EQ(failed, 2);
    }

    const auto xml = selftest::read_file(file);
    EXPECT_CONTAINS(xml, std::string("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<testsuites tests=\"4\" failures=\"2\" "
                                     "errors=\"0\" skipped=\"0\" disabled=\"0\" time=\""));
    EXPECT_CONTAINS(xml, std::string("<testsuite name=\"DISABLED_SelfTest\" tests=\"3\" failures=\"2\" errors=\"0\" "
                                     "skipped=\"0\" time=\""));
    EXPECT_CONTAINS(xml, std::string("<testsuite name=\"DISABLED_ParamSelfTest\" tests=\"1\" failures=\"0\""));
    EXPECT_CONTAINS(xml, std::string("<testcase name=\"passes\" classname=\"DISABLED_SelfTest\" time=\""));
    EXPECT_CONTAINS(xml, std::string("<testcase name=\"odd_values_pass/0\" classname=\"DISABLED_ParamSelfTest\""));
    // a failed check: the message, then the place and the whole text
    EXPECT_CONTAINS(xml, std::string("<failure message=\"0 not TRUE\" type=\"failure\">"));
    EXPECT_CONTAINS(xml, "psi_checks_tests.h:" + std::to_string(selftest::g_failure_line)
                             + "&#10;0 not TRUE&#10;left in the queue: 41, expected none</failure>");
    EXPECT_CONTAINS(xml, std::string("<failure message=\"wide not equal to other\""));
    // a failure without a place
    EXPECT_CONTAINS(xml, std::string("<failure message=\"[PSI-TEST] uncaught exception: boom from the code under test\" "
                                     "type=\"failure\">[PSI-TEST] uncaught exception: boom from the code under test"
                                     "</failure>"));
    EXPECT_EQ(selftest::count_of(xml, "<failure "), size_t(4));
    EXPECT_EQ(selftest::count_of(xml, "</testsuite>"), size_t(2));
    EXPECT_CONTAINS(xml, std::string("</testsuites>\n"));

    std::error_code ignored;
    std::filesystem::remove(file, ignored);
}

TEST(Report, junit_escapes_what_xml_cannot_hold)
{
    const auto file = std::filesystem::temp_directory_path() / "psi_test_selftest_escape.xml";
    {
        selftest::OutputCapture capture;
        TestLib::run(TestLib::CmdOptions {.filter = "DISABLED_SelfTest.value_checks_fail", .color = false, .junit_file = file.string()});
    }
    const auto xml = selftest::read_file(file);
    EXPECT_CONTAINS(xml, std::string("&quot;haystack&quot; does not contain &quot;needle&quot;"));
    EXPECT_EQ(selftest::count_of(xml, "\"haystack\""), size_t(0));

    std::error_code ignored;
    std::filesystem::remove(file, ignored);
}

TEST(CommandLine, timeout_and_report_options)
{
    auto o = selftest::parse({});
    EXPECT_EQ(o.timeout_ms, 0);
    EXPECT_EQ(o.junit_file, std::string(""));

    o = selftest::parse({"--timeout-ms=250", "--junit=a.xml"});
    EXPECT_EQ(o.timeout_ms, 250);
    EXPECT_EQ(o.junit_file, std::string("a.xml"));

    o = selftest::parse({"--timeout-ms", "300", "--junit", "dir/b.xml"});
    EXPECT_EQ(o.timeout_ms, 300);
    EXPECT_EQ(o.junit_file, std::string("dir/b.xml"));

    EXPECT_EQ(selftest::parse({"--gtest_output=xml:c.xml"}).junit_file, std::string("c.xml"));
    // without a value they are ignored
    EXPECT_EQ(selftest::parse({"--junit"}).junit_file, std::string(""));
    EXPECT_EQ(selftest::parse({"--timeout-ms"}).timeout_ms, 0);
}

TEST(Report, timeout_that_is_not_reached_changes_nothing)
{
    selftest::OutputCapture capture;
    const int failed = TestLib::run(
        TestLib::CmdOptions {.filter = "DISABLED_SelfTest.passes:DISABLED_SelfTest.passes_too", .color = false, .timeout_ms = 60000});
    EXPECT_EQ(failed, 0);
    EXPECT_CONTAINS(capture.out(), std::string("[  PASSED  ] 2 tests."));
}

} // namespace psi::test

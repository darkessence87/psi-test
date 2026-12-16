
#pragma once

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <exception>
#include <optional>
#include <source_location>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace psi::test {

struct IFnExpectation {
    IFnExpectation() = default;
    virtual ~IFnExpectation() = default;
    IFnExpectation(const IFnExpectation &) = delete;
    IFnExpectation &operator=(const IFnExpectation &) = delete;
    virtual void verify() const = 0;
    virtual void reset() = 0;
};

template <typename C>
struct MockedFn;

template <typename C>
struct TestFn;

template <typename R, typename... Args>
struct TestFn<std::function<R(Args...)>> {
    TestFn() = default;
    virtual ~TestFn() = default;
    TestFn(const TestFn &) = default;
    TestFn &operator=(const TestFn &) = default;

    using Fn = std::function<R(Args...)>;

    static std::shared_ptr<MockedFn<std::function<R(Args...)>>> create()
    {
        return std::make_shared<MockedFn<std::function<R(Args...)>>>();
    }

    Fn fn() const
    {
        return [this](Args &&...args) -> R { return f(std::forward<Args>(args)...); };
    }

private:
    virtual R f(Args &&...) const = 0;
};

using FnExpectationsList = std::vector<std::shared_ptr<IFnExpectation>>;

/// @brief Thrown by a failed ASSERT_* to leave the test body; the runner catches it.
struct AssertionFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct TestLib {
    static void init();
    static void destroy();
    static int run();
    static int run(const std::string &filter);
    static FnExpectationsList *fn_expectations();
    static void verify_expectations();
    static void verify_and_clear_expectations();

    struct TestFailure {
        /// Where the failed check is; empty and 0 for a failure without a place (an exception, a mock).
        std::string m_file;
        int m_line = 0;
        /// What was reported, the text added with << included.
        std::string m_message;
    };
    struct TestResult {
        std::string m_test_name;
        bool m_is_failed = false;
        std::vector<TestFailure> m_failures;
        /// false for a test that did not get its turn (the run was ended by a timeout).
        bool m_ran = false;
        bool m_timed_out = false;
        long long m_time_ms = 0;
    };
    struct TestCase {
        std::string m_test_group;
        std::string m_test_name;
        std::function<void()> m_fn;
        FnExpectationsList m_fn_expectations;
        TestResult m_test_result = {};
        void fail_test(const std::string &msg, bool is_assert = false);
        void fail_test(const std::wstring &msg, bool is_assert = false);
    };

    /**
     * @brief Report a failed check of the test that runs now: prints "<file>:<line>: Failure", the
     *        message and @p extra (the text added with <<), and fails the test.
     *
     * Does nothing when no test runs. Does not throw: a failed ASSERT_* leaves the test from the
     * destructor of its detail::Check.
     */
    static void report_failure(const std::string &message,
                               const std::wstring &wide_message,
                               const std::string &extra,
                               const std::source_location &where);
    static void add_test(const TestCase &tc);
    static TestCase *current_running_test();
    /// Prints a line the way the framework prints its own (to std::cout).
    static void print(const std::string &line);

    struct CmdOptions {
        std::string filter;
        bool list_tests = false;
        bool color = true;
        bool also_run_disabled = false;
        /// Longest time one test may take; 0 = no limit. A test that takes longer cannot be stopped,
        /// so the run ends there: the test is reported, the report file is written, exit code 124.
        int timeout_ms = 0;
        /// File for a report in the JUnit XML format; empty = none.
        std::string junit_file;
    };

    /// Exit code of a run that was ended by a test timeout.
    static constexpr int TIMEOUT_EXIT_CODE = 124;

    static int run(const CmdOptions &opts);
    static CmdOptions parse_args(std::span<char *> argv);

private:
    struct Tests {
        using TestsHolder = std::deque<std::vector<TestCase>>;
        // Group name -> position in m_tests_list. An index, not an iterator: deque::emplace_back
        // invalidates every iterator, and with ~100 groups stored iterators pointed to freed memory.
        using TestsIndices = std::map<std::string, size_t>;
        TestsHolder m_tests_list;
        TestsIndices m_tests_indices;
        size_t m_total_tests_number = 0;
        size_t m_disabled_count = 0;
    };

    static Tests get_filtered_tests(const std::string &filter, bool also_run_disabled = false);
    static void verify_expectations(TestCase &tc);
    static void verify_and_clear_expectations(TestCase &tc);
    static void write_junit(const Tests &tests, const std::string &file, long long total_ms);

private:
    static Tests &tests();
    static TestCase *m_current_running_test;
};

template <typename R, typename... Args>
struct FnExpectation : public IFnExpectation {
    using Fn = MockedFn<std::function<R(Args...)>>;

    FnExpectation(int expected_calls, std::shared_ptr<Fn> fn)
        : m_expected_calls(expected_calls)
        , m_function(fn)
    {
    }

    ~FnExpectation() override
    {
        verify();
    }

    FnExpectation &WithArgs(Args... args)
    {
        m_expected_calls_args.push_back(std::make_tuple(std::decay_t<Args>(args)...));
        return *this;
    }

    FnExpectation &WithArgContains(size_t arg_index, std::string_view substring)
    {
        m_arg_contains_checks.emplace_back(arg_index, std::string(substring));
        return *this;
    }

    void verify() const override
    {
        if (!m_function) {
            return;
        }

        auto test = TestLib::current_running_test();
        if (!test) {
            return;
        }

        if (!m_expected_calls_args.empty()) {
            if (m_function->m_calls.size() != m_expected_calls_args.size()) {
                test->fail_test("[PSI-TEST] Args count mismatch");
            } else {
                for (size_t i = 0; i < m_expected_calls_args.size(); ++i) {
                    if (m_function->m_calls[i] != m_expected_calls_args[i]) {
                        test->fail_test("[PSI-TEST] Args mismatch at call " + std::to_string(i));
                    }
                }
            }
        }

        if (!m_arg_contains_checks.empty()) {
            for (size_t call_i = 0; call_i < m_function->m_calls.size(); ++call_i) {
                for (const auto &[arg_index, substring] : m_arg_contains_checks) {
                    const auto str = get_string_arg(m_function->m_calls[call_i], arg_index);
                    if (!str.has_value()) {
                        test->fail_test("[PSI-TEST] WithArgContains: arg " + std::to_string(arg_index) + " is not a string");
                    } else if (str->find(substring) == std::string::npos) {
                        test->fail_test("[PSI-TEST] WithArgContains: \"" + *str + "\" does not contain \"" + substring + "\"");
                    }
                }
            }
        }

        if (m_expected_calls != m_function->m_calls_count) {
            test->fail_test("[PSI-TEST] m_expected_calls (" + std::to_string(m_expected_calls) +
                            ") MUST be equal to m_function.m_calls_count (" + std::to_string(m_function->m_calls_count) + ")");
        }
    }

    void reset() override
    {
        if (m_function) {
            m_function->m_calls_count = 0;
            m_function->m_calls.clear();
        }
        m_function.reset();
    }

private:
    template <typename Tuple>
    static std::optional<std::string> get_string_arg(const Tuple &t, size_t index)
    {
        std::optional<std::string> result;
        size_t i = 0;
        std::apply(
            [&](const auto &...args) {
                auto check = [&](const auto &arg) {
                    if (i == index) {
                        if constexpr (std::convertible_to<std::decay_t<decltype(arg)>, std::string_view>) {
                            result = std::string(std::string_view(arg));
                        }
                    }
                    ++i;
                };
                (check(args), ...);
            },
            t);
        return result;
    }

    int m_expected_calls = 0;
    std::shared_ptr<Fn> m_function;
    std::vector<std::tuple<std::decay_t<Args>...>> m_expected_calls_args;
    std::vector<std::pair<size_t, std::string>> m_arg_contains_checks;
};

template <typename R, typename... Args>
struct MockedFn<std::function<R(Args...)>> : TestFn<std::function<R(Args...)>> {
    int get_calls_count() const
    {
        return m_calls_count;
    }

private:
    R f(Args &&...args) const override
    {
        ++m_calls_count;
        m_calls.emplace_back(std::forward<Args>(args)...);
        return R {};
    }

private:
    mutable int m_calls_count = 0;
    mutable std::vector<std::tuple<std::decay_t<Args>...>> m_calls;

    friend FnExpectation<R, Args...>;
};

namespace detail {

/**
 * @brief The result of a check: what EXPECT_* and ASSERT_* return.
 *
 * A failed check is reported when this object goes away, at the end of the statement, so text
 * can be added to it first:
 *
 *   EXPECT_TRUE(queue.empty()) << "left in the queue: " << queue.size();
 *
 * A failed ASSERT_* then leaves the test by throwing AssertionFailure.
 */
class Check final
{
public:
    /// The check passed.
    Check() = default;

    /// The check failed.
    Check(std::string message, bool is_assert, const std::source_location &where)
        : m_failed(true)
        , m_is_assert(is_assert)
        , m_message(std::move(message))
        , m_where(where)
    {
    }

    Check(std::wstring message, bool is_assert, const std::source_location &where)
        : m_failed(true)
        , m_is_assert(is_assert)
        , m_wide_message(std::move(message))
        , m_where(where)
    {
    }

    Check(const Check &) = delete;
    Check &operator=(const Check &) = delete;

    ~Check() noexcept(false)
    {
        if (!m_failed) {
            return;
        }
        TestLib::report_failure(m_message, m_wide_message, m_extra ? m_extra->str() : std::string {}, m_where);
        // Not while another exception is on its way: that one already ends the test.
        if (m_is_assert && TestLib::current_running_test() != nullptr && std::uncaught_exceptions() == 0) {
            throw AssertionFailure(m_message.empty() ? "[PSI-TEST] assertion failed" : m_message);
        }
    }

    /// Text for the report of a failed check; costs nothing when the check passed.
    template <typename T>
    Check &operator<<(const T &value)
    {
        if (m_failed) {
            if (!m_extra) {
                m_extra = std::make_unique<std::ostringstream>();
            }
            *m_extra << value;
        }
        return *this;
    }

    bool passed() const
    {
        return !m_failed;
    }

private:
    bool m_failed = false;
    bool m_is_assert = false;
    std::string m_message;
    std::wstring m_wide_message;
    std::source_location m_where;
    std::unique_ptr<std::ostringstream> m_extra;
};

/**
 * @brief Runs a function when the scope is left, also when it is left by an exception.
 *
 * What the function throws goes on from a scope that is left normally; while another exception
 * is on its way it is dropped (two exceptions at once would end the program).
 */
template <typename Fn>
class AtExit final
{
public:
    explicit AtExit(Fn fn)
        : m_fn(std::move(fn))
        , m_thrown(std::uncaught_exceptions())
    {
    }

    AtExit(const AtExit &) = delete;
    AtExit &operator=(const AtExit &) = delete;

    ~AtExit() noexcept(false)
    {
        if (std::uncaught_exceptions() == m_thrown) {
            m_fn();
            return;
        }
        try {
            m_fn();
        } catch (...) { // NOLINT: see above
        }
    }

private:
    Fn m_fn;
    int m_thrown;
};

/// Adds one test per value: "<name>/0", "<name>/1", ... A failed one also prints its value.
template <typename P>
void add_param_tests(const std::string &group, const std::string &name, void (*fn)(const P &), std::vector<P> values)
{
    for (size_t i = 0; i < values.size(); ++i) {
        auto body = [fn, value = values[i]]() {
            const auto print_value = [&value]() {
                if constexpr (requires(std::ostream &os, const P &p) { os << p; }) {
                    std::ostringstream text;
                    text << "[PSI-TEST] the parameter of this test: " << value;
                    TestLib::print(text.str());
                }
            };
            // Printed when the body is left, also by a failed ASSERT_* or an exception.
            const AtExit print_if_failed([&print_value, thrown = std::uncaught_exceptions()]() {
                auto *test = TestLib::current_running_test();
                if (std::uncaught_exceptions() > thrown || (test && test->m_test_result.m_is_failed)) {
                    print_value();
                }
            });
            fn(value);
        };
        TestLib::add_test({group, name + "/" + std::to_string(i), std::move(body), {}});
    }
}

} // namespace detail

/// Optional base of a fixture, for those who like SetUp() and TearDown() declared (see TEST_F).
struct Test {
    Test() = default;
    virtual ~Test() = default;
    Test(const Test &) = delete;
    Test &operator=(const Test &) = delete;

protected:
    virtual void SetUp() {}
    virtual void TearDown() {}
};

#define TEST(test_group, test_name)                                                                                    \
    static void test_group##_##test_name##_impl();                                                                     \
    namespace {                                                                                                        \
    struct test_group##_##test_name##_registrar {                                                                      \
        test_group##_##test_name##_registrar()                                                                         \
        {                                                                                                              \
            psi::test::TestLib::add_test({#test_group, #test_name, &test_group##_##test_name##_impl, {}});             \
        }                                                                                                              \
    };                                                                                                                 \
    static test_group##_##test_name##_registrar test_group##_##test_name##_registrar_instance;                         \
    }                                                                                                                  \
    static void test_group##_##test_name##_impl()

/**
 * A test with a fixture: the body is a member function of a class derived from @p fixture, so it
 * uses the members of the fixture (public and protected) directly. Each test gets a fixture object
 * of its own: constructor, SetUp() if the fixture has one, the body, TearDown() if it has one (also
 * after a failed ASSERT_* or an exception), destructor. Any default-constructible class will do.
 *
 *   struct QueueTest { Queue q; void SetUp() { q.push(1); } };
 *   TEST_F(QueueTest, pops_what_was_pushed) { EXPECT_EQ(q.pop(), 1); }
 */
#define TEST_F(fixture, test_name)                                                                                     \
    namespace {                                                                                                        \
    struct fixture##_##test_name##_fixture final : fixture {                                                           \
        void psi_test_body();                                                                                          \
        template <typename Self>                                                                                       \
        static void psi_set_up(Self &self)                                                                             \
        {                                                                                                              \
            if constexpr (requires { self.SetUp(); }) {                                                                \
                self.SetUp();                                                                                          \
            }                                                                                                          \
        }                                                                                                              \
        template <typename Self>                                                                                       \
        static void psi_tear_down(Self &self)                                                                          \
        {                                                                                                              \
            if constexpr (requires { self.TearDown(); }) {                                                             \
                self.TearDown();                                                                                       \
            }                                                                                                          \
        }                                                                                                              \
        static void psi_run()                                                                                          \
        {                                                                                                              \
            fixture##_##test_name##_fixture self;                                                                      \
            psi_set_up(self);                                                                                          \
            const psi::test::detail::AtExit tear_down([&self]() { psi_tear_down(self); });                             \
            self.psi_test_body();                                                                                      \
        }                                                                                                              \
    };                                                                                                                 \
    struct fixture##_##test_name##_registrar {                                                                         \
        fixture##_##test_name##_registrar()                                                                            \
        {                                                                                                              \
            psi::test::TestLib::add_test({#fixture, #test_name, &fixture##_##test_name##_fixture::psi_run, {}});       \
        }                                                                                                              \
    };                                                                                                                 \
    static fixture##_##test_name##_registrar fixture##_##test_name##_registrar_instance;                               \
    }                                                                                                                  \
    void fixture##_##test_name##_fixture::psi_test_body()

/**
 * A test that runs once per value: the body gets the value as `param`. The tests are named
 * "<test_name>/0", "<test_name>/1", ... in the order of the values; a failed one prints its value.
 * @p param_type must not contain a comma (use an alias for std::pair<int, int> and the like).
 *
 *   TEST_PARAM(Parser, rejects_bad_input, std::string, "", "{", "[1,")
 *   {
 *       EXPECT_FALSE(parse(param).has_value());
 *   }
 */
#define TEST_PARAM(test_group, test_name, param_type, ...)                                                             \
    static void test_group##_##test_name##_impl(const param_type &param);                                              \
    namespace {                                                                                                        \
    struct test_group##_##test_name##_registrar {                                                                      \
        test_group##_##test_name##_registrar()                                                                         \
        {                                                                                                              \
            psi::test::detail::add_param_tests<param_type>(#test_group, #test_name, &test_group##_##test_name##_impl,  \
                                                           std::vector<param_type> {__VA_ARGS__});                     \
        }                                                                                                              \
    };                                                                                                                 \
    static test_group##_##test_name##_registrar test_group##_##test_name##_registrar_instance;                         \
    }                                                                                                                  \
    static void test_group##_##test_name##_impl([[maybe_unused]] const param_type &param)

} // namespace psi::test

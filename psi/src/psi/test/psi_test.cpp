
#include "psi/test/psi_test.h"

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <exception>
#include <format>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

namespace psi::test {

static bool s_use_color = true;

struct Color {
    explicit Color(const std::string &code)
    {
        if (s_use_color) std::cout << code;
    }
    ~Color()
    {
        if (s_use_color) std::cout << "\033[0m";
    }
};

[[nodiscard]] inline Color GREEN()
{
    return Color("\033[32m");
}

[[nodiscard]] inline Color RED()
{
    return Color("\033[31m");
}

TestLib::TestCase *TestLib::m_current_running_test = nullptr;

TestLib::Tests &TestLib::tests()
{
    static Tests* instance = new Tests();
    return *instance;
}

void TestLib::init()
{
#ifdef _MSC_VER
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TestLib::destroy()
{
    m_current_running_test = nullptr;
    fn_expectations()->clear();
    auto &t = tests();
    t.m_tests_list.clear();
    t.m_tests_indices.clear();
    t.m_total_tests_number = 0;
    t.m_disabled_count = 0;
}

int TestLib::run()
{
    return run(CmdOptions{});
}

int TestLib::run(const std::string &filter)
{
    CmdOptions opts;
    opts.filter = filter;
    return run(opts);
}

void TestLib::verify_expectations()
{
    if (auto test = current_running_test()) {
        for (const auto &exp : test->m_fn_expectations) {
            exp->verify();
        }
    }
}

void TestLib::verify_and_clear_expectations()
{
    if (auto test = current_running_test()) {
        for (const auto &exp : test->m_fn_expectations) {
            exp->verify();
            exp->reset();
        }
        test->m_fn_expectations.clear();
    }
}

void TestLib::verify_expectations(TestCase &tc)
{
    for (const auto &exp : tc.m_fn_expectations) {
        exp->verify();
    }
}

void TestLib::verify_and_clear_expectations(TestCase &tc)
{
    for (const auto &exp : tc.m_fn_expectations) {
        exp->verify();
        exp->reset();
    }

    tc.m_fn_expectations.clear();
}

FnExpectationsList *TestLib::fn_expectations()
{
    if (!m_current_running_test) {
        static FnExpectationsList *s_list = new FnExpectationsList();
        return s_list;
    }
    return &m_current_running_test->m_fn_expectations;
}

void TestLib::add_test(const TestCase &tc)
{
    auto &tests_ref = tests();

    if (auto it = tests_ref.m_tests_indices.find(tc.m_test_group); it != tests_ref.m_tests_indices.end()) {
        tests_ref.m_tests_list[it->second].emplace_back(tc);
        ++tests_ref.m_total_tests_number;
        return;
    }

    tests_ref.m_tests_indices.emplace(tc.m_test_group, tests_ref.m_tests_list.size());
    tests_ref.m_tests_list.emplace_back(std::vector<TestCase> {tc});
    ++tests_ref.m_total_tests_number;
}

TestLib::TestCase *TestLib::current_running_test()
{
    return m_current_running_test;
}

// Glob match: '*' matches any sequence, '?' any single character.
static bool glob_match(std::string_view pattern, std::string_view text)
{
    size_t p = 0;
    size_t t = 0;
    size_t star = std::string_view::npos;
    size_t star_text = 0;
    while (t < text.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            star_text = t;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            t = ++star_text;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') {
        ++p;
    }
    return p == pattern.size();
}

static std::vector<std::string> split_patterns(std::string_view sv)
{
    std::vector<std::string> patterns;
    while (!sv.empty()) {
        const auto pos = sv.find(':');
        if (pos != 0) {
            patterns.emplace_back(sv.substr(0, pos));
        }
        if (pos == std::string_view::npos) {
            break;
        }
        sv.remove_prefix(pos + 1);
    }
    return patterns;
}

// gtest-style filter: "POSITIVE[:POSITIVE...][-NEGATIVE[:NEGATIVE...]]", patterns are globs on "Group.Name".
struct TestFilter {
    std::vector<std::string> positive;
    std::vector<std::string> negative;

    explicit TestFilter(std::string_view filter)
    {
        const auto dash = filter.find('-');
        positive = split_patterns(filter.substr(0, dash));
        if (dash != std::string_view::npos) {
            negative = split_patterns(filter.substr(dash + 1));
        }
        if (positive.empty()) {
            positive.emplace_back("*");
        }
    }

    bool matches(const std::string &full_name) const
    {
        for (const auto &pat : negative) {
            if (glob_match(pat, full_name)) {
                return false;
            }
        }
        for (const auto &pat : positive) {
            if (glob_match(pat, full_name)) {
                return true;
            }
        }
        return false;
    }

    // A disabled test runs only when a positive pattern without wildcards names it.
    bool selects_explicitly(const std::string &full_name) const
    {
        for (const auto &pat : positive) {
            if (pat.find_first_of("*?") == std::string::npos && pat == full_name) {
                return true;
            }
        }
        return false;
    }
};

// Plural suffix as a string_view: an empty one carries no pointer, so std::format reads nothing.
// (With "" literals, clang-cl ASan in release reports a global-buffer-overflow: the linker folds
// identical literals across TUs and the folded "" can land in another global's redzone.)
static std::string_view plural(size_t n, std::string_view suffix = "s")
{
    return n != 1 ? suffix : std::string_view {};
}

static bool is_disabled_test(const std::string &group, const std::string &name)
{
    return name.starts_with("DISABLED_") || group.starts_with("DISABLED_");
}

TestLib::Tests TestLib::get_filtered_tests(const std::string &filter, bool also_run_disabled)
{
    auto &tests_ref = tests();
    const TestFilter test_filter(filter);

    TestLib::Tests result;

    for (const auto &[group, index] : tests_ref.m_tests_indices) {
        for (const auto &tc : tests_ref.m_tests_list[index]) {
            const std::string full_name = tc.m_test_group + "." + tc.m_test_name;
            if (!test_filter.matches(full_name)) {
                continue;
            }
            if (is_disabled_test(tc.m_test_group, tc.m_test_name) && !also_run_disabled
                && !test_filter.selects_explicitly(full_name)) {
                ++result.m_disabled_count;
                continue;
            }
            if (auto it = result.m_tests_indices.find(tc.m_test_group); it != result.m_tests_indices.end()) {
                result.m_tests_list[it->second].emplace_back(tc);
            } else {
                result.m_tests_indices.emplace(tc.m_test_group, result.m_tests_list.size());
                result.m_tests_list.emplace_back(std::vector<TestCase> {tc});
            }
            ++result.m_total_tests_number;
        }
    }

    return result;
}

namespace {
/// Checks may fail on other threads than the one that runs the test.
std::mutex &failures_mutex()
{
    static auto *mtx = new std::mutex(); // never destroyed: used until the very end of the process
    return *mtx;
}

std::string narrow(const std::wstring &text)
{
    std::string result;
    result.reserve(text.size());
    for (const wchar_t c : text) {
        result.push_back(static_cast<unsigned long>(c) < 128 ? static_cast<char>(c) : '?');
    }
    return result;
}

void record_failure(TestLib::TestCase &test, std::string file, int line, std::string message)
{
    std::lock_guard<std::mutex> lock(failures_mutex());
    test.m_test_result.m_is_failed = true;
    test.m_test_result.m_failures.push_back({std::move(file), line, std::move(message)});
}
} // namespace

void TestLib::TestCase::fail_test(const std::string &msg, bool is_assert)
{
    record_failure(*this, {}, 0, msg);
    std::cout << msg << std::endl;
    if (is_assert) {
        throw AssertionFailure(msg);
    }
}

void TestLib::TestCase::fail_test(const std::wstring &msg, bool is_assert)
{
    record_failure(*this, {}, 0, narrow(msg));
    std::wcout << msg << std::endl;
    if (is_assert) {
        throw AssertionFailure("[PSI-TEST] wide-string assertion failed");
    }
}

void TestLib::print(const std::string &line)
{
    std::cout << line << std::endl;
}

void TestLib::report_failure(const std::string &message,
                             const std::wstring &wide_message,
                             const std::string &extra,
                             const std::source_location &where)
{
    auto *test = current_running_test();
    if (!test) {
        return;
    }

    const std::string file = where.file_name();
    const int line = static_cast<int>(where.line());
    std::string text = wide_message.empty() ? message : narrow(wide_message);
    if (!extra.empty()) {
        text += "\n" + extra;
    }
    record_failure(*test, file, line, text);

    // "<file>:<line>:" is what editors and CI logs turn into a link.
    std::cout << file << ":" << line << ": Failure" << std::endl;
    if (wide_message.empty()) {
        std::cout << message << std::endl;
    } else {
        std::wcout << wide_message << std::endl;
    }
    if (!extra.empty()) {
        std::cout << extra << std::endl;
    }
}

/// @return the number @p text starts with; 0 if it starts with none.
static int to_int(std::string_view text)
{
    int value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9' || value > 100000000) {
            break;
        }
        value = value * 10 + (c - '0');
    }
    return value;
}

TestLib::CmdOptions TestLib::parse_args(std::span<char *> argv)
{
    CmdOptions opts {};

    for (size_t i = 1; i < argv.size(); ++i) {
        std::string_view arg = argv[i];

        if (arg == "--help" || arg == "-h") {
            std::cout << "This program contains tests written using Google's C++ testing framework.\n"
                         "Run this program with the name of the test you want to run.\n\n"
                         "  --gtest_list_tests\n"
                         "    List the names of all tests instead of running them.\n"
                         "  --gtest_filter=POSITIVE_PATTERNS[-NEGATIVE_PATTERNS]\n"
                         "    Run only tests whose name matches a positive pattern.\n"
                         "  --gtest_also_run_disabled_tests\n"
                         "    Run tests prefixed with DISABLED_ that are skipped by default.\n"
                         "  --gtest_color=(yes|no|auto)\n"
                         "    Enable/disable colored output.\n"
                         "  --timeout-ms=MILLISECONDS\n"
                         "    The longest one test may take. A test that takes longer ends the run:\n"
                         "    it is reported as failed and the exit code is 124.\n"
                         "  --junit=FILE (also --gtest_output=xml:FILE)\n"
                         "    Write a report in the JUnit XML format.\n";
            std::exit(0);
        } else if (arg == "--gtest_list_tests") {
            opts.list_tests = true;
        } else if (arg == "--gtest_also_run_disabled_tests") {
            opts.also_run_disabled = true;
        } else if (arg.starts_with("--gtest_color=")) {
            opts.color = (arg.substr(14) != "no");
        } else if (arg.starts_with("--gtest_filter=")) {
            std::string gf(arg.substr(15));
            if (gf == "*") {
                opts.filter = "";
            } else {
                opts.filter = gf; // pass through as-is: "Group.*", "Group.Name", "A.B:C.D"
            }
        } else if (arg.starts_with("--filter=")) {
            opts.filter = std::string(arg.substr(9));
        } else if (arg == "--filter" && i + 1 < argv.size()) {
            opts.filter = argv[++i];
        } else if (arg.starts_with("--timeout-ms=")) {
            opts.timeout_ms = to_int(arg.substr(13));
        } else if (arg == "--timeout-ms" && i + 1 < argv.size()) {
            opts.timeout_ms = to_int(argv[++i]);
        } else if (arg.starts_with("--junit=")) {
            opts.junit_file = std::string(arg.substr(8));
        } else if (arg == "--junit" && i + 1 < argv.size()) {
            opts.junit_file = argv[++i];
        } else if (arg.starts_with("--gtest_output=xml:")) {
            opts.junit_file = std::string(arg.substr(19));
        }
    }

    return opts;
}

namespace {
std::string xml_escape(std::string_view text)
{
    std::string result;
    result.reserve(text.size());
    for (const char c : text) {
        switch (c) {
        case '&':
            result += "&amp;";
            break;
        case '<':
            result += "&lt;";
            break;
        case '>':
            result += "&gt;";
            break;
        case '"':
            result += "&quot;";
            break;
        case '\n':
            result += "&#10;";
            break;
        default:
            // The other control characters are not allowed in XML at all.
            result.push_back(static_cast<unsigned char>(c) < 0x20 && c != '\t' ? ' ' : c);
        }
    }
    return result;
}

std::string seconds(long long ms)
{
    return std::format("{}.{:03}", ms / 1000, ms % 1000);
}

/**
 * @brief Ends the run when a test takes longer than it may.
 *
 * A thread that hangs cannot be stopped from outside, so there is no going on to the next test:
 * the test is reported, the report file is written and the process exits at once (no
 * destructors: they may wait for the very thing that hangs).
 */
class Watchdog final
{
public:
    Watchdog(int timeout_ms, std::function<void()> on_timeout)
        : m_timeout(timeout_ms)
        , m_on_timeout(std::move(on_timeout))
        , m_thread([this]() { watch(); })
    {
    }

    ~Watchdog()
    {
        {
            std::lock_guard<std::mutex> lock(m_mtx);
            m_stop = true;
        }
        m_cv.notify_all();
        m_thread.join();
    }

    Watchdog(const Watchdog &) = delete;
    Watchdog &operator=(const Watchdog &) = delete;

    void test_started()
    {
        {
            std::lock_guard<std::mutex> lock(m_mtx);
            m_deadline = std::chrono::steady_clock::now() + m_timeout;
            m_armed = true;
            ++m_test;
        }
        m_cv.notify_all();
    }

    void test_finished()
    {
        std::lock_guard<std::mutex> lock(m_mtx);
        m_armed = false;
    }

private:
    void watch()
    {
        std::unique_lock<std::mutex> lock(m_mtx);
        while (!m_stop) {
            if (!m_armed) {
                m_cv.wait(lock, [this] { return m_stop || m_armed; });
                continue;
            }
            const auto test = m_test;
            const auto deadline = m_deadline;
            m_cv.wait_until(lock, deadline, [&] { return m_stop || !m_armed || m_test != test; });
            if (!m_stop && m_armed && m_test == test && std::chrono::steady_clock::now() >= deadline) {
                lock.unlock();
                m_on_timeout(); // does not return
                return;
            }
        }
    }

    const std::chrono::milliseconds m_timeout;
    const std::function<void()> m_on_timeout;
    std::mutex m_mtx;
    std::condition_variable m_cv;
    std::chrono::steady_clock::time_point m_deadline;
    bool m_armed = false;
    bool m_stop = false;
    unsigned long long m_test = 0;
    std::thread m_thread;
};
} // namespace

void TestLib::write_junit(const Tests &tests, const std::string &file, long long total_ms)
{
    std::lock_guard<std::mutex> lock(failures_mutex());

    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) {
        std::cout << "[PSI-TEST] could not write the JUnit report to " << file << std::endl;
        return;
    }

    size_t failures = 0;
    size_t skipped = 0;
    for (const auto &group : tests.m_tests_list) {
        for (const auto &tc : group) {
            failures += tc.m_test_result.m_is_failed ? 1 : 0;
            skipped += tc.m_test_result.m_ran ? 0 : 1;
        }
    }

    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out << std::format("<testsuites tests=\"{}\" failures=\"{}\" errors=\"0\" skipped=\"{}\" disabled=\"{}\" time=\"{}\">\n",
                       tests.m_total_tests_number,
                       failures,
                       skipped,
                       tests.m_disabled_count,
                       seconds(total_ms));
    for (const auto &[name, index] : tests.m_tests_indices) {
        const auto &group = tests.m_tests_list[index];
        size_t group_failures = 0;
        size_t group_skipped = 0;
        long long group_ms = 0;
        for (const auto &tc : group) {
            group_failures += tc.m_test_result.m_is_failed ? 1 : 0;
            group_skipped += tc.m_test_result.m_ran ? 0 : 1;
            group_ms += tc.m_test_result.m_time_ms;
        }
        out << std::format("  <testsuite name=\"{}\" tests=\"{}\" failures=\"{}\" errors=\"0\" skipped=\"{}\" time=\"{}\">\n",
                           xml_escape(name),
                           group.size(),
                           group_failures,
                           group_skipped,
                           seconds(group_ms));
        for (const auto &tc : group) {
            const auto &result = tc.m_test_result;
            out << std::format("    <testcase name=\"{}\" classname=\"{}\" time=\"{}\"",
                               xml_escape(tc.m_test_name),
                               xml_escape(tc.m_test_group),
                               seconds(result.m_time_ms));
            if (!result.m_ran) {
                out << ">\n      <skipped message=\"not run: the run was ended by a test timeout\"/>\n    </testcase>\n";
                continue;
            }
            if (!result.m_is_failed) {
                out << "/>\n";
                continue;
            }
            out << ">\n";
            for (const auto &failure : result.m_failures) {
                const auto first_line = failure.m_message.substr(0, failure.m_message.find('\n'));
                const std::string where =
                    failure.m_file.empty() ? std::string {} : std::format("{}:{}\n", failure.m_file, failure.m_line);
                out << std::format("      <failure message=\"{}\" type=\"{}\">{}</failure>\n",
                                   xml_escape(first_line),
                                   result.m_timed_out ? "timeout" : "failure",
                                   xml_escape(where + failure.m_message));
            }
            if (result.m_failures.empty()) {
                out << "      <failure message=\"failed\" type=\"failure\"></failure>\n";
            }
            out << "    </testcase>\n";
        }
        out << "  </testsuite>\n";
    }
    out << "</testsuites>\n";
}

int TestLib::run(const CmdOptions &opts)
{
    // Re-entrant: a test may run other tests (the framework's own tests do); the outer test
    // and the colour setting are restored on return.
    struct RestoreState {
        TestCase *test = m_current_running_test;
        bool use_color = s_use_color;
        RestoreState() = default;
        RestoreState(const RestoreState &) = delete;
        RestoreState &operator=(const RestoreState &) = delete;
        ~RestoreState()
        {
            m_current_running_test = test;
            s_use_color = use_color;
        }
    } restore_state;

    s_use_color = opts.color;
    if (opts.list_tests) {
        const auto &tests_ref = tests();
        for (const auto &test_idx : tests_ref.m_tests_indices) {
            std::cout << test_idx.first << ".\n";
            for (const auto &tc : tests_ref.m_tests_list[test_idx.second]) {
                std::cout << "  " << tc.m_test_name << "\n";
            }
        }
        return 0;
    }

    int failed = 0;

    {
        auto c = GREEN();
        std::cout << "[==========]";
    }
    auto filtered = get_filtered_tests(opts.filter, opts.also_run_disabled);
    std::cout << std::format(" Running {} test{} from {} test suite{}.",
                             filtered.m_total_tests_number,
                             plural(filtered.m_total_tests_number),
                             filtered.m_tests_list.size(),
                             plural(filtered.m_tests_list.size()))
              << std::endl;
    const auto total_start = std::chrono::high_resolution_clock::now();

    // A test that takes too long ends the run (see Watchdog).
    std::unique_ptr<Watchdog> watchdog;
    if (opts.timeout_ms > 0) {
        watchdog = std::make_unique<Watchdog>(opts.timeout_ms, [&]() {
            const auto now = std::chrono::high_resolution_clock::now();
            if (auto *test = m_current_running_test) {
                record_failure(*test,
                               {},
                               0,
                               std::format("[PSI-TEST] the test took longer than {} ms: the run is ended", opts.timeout_ms));
                {
                    std::lock_guard<std::mutex> lock(failures_mutex());
                    test->m_test_result.m_timed_out = true;
                    test->m_test_result.m_ran = true;
                    test->m_test_result.m_time_ms = opts.timeout_ms;
                }
                {
                    auto c = RED();
                    std::cout << "[  TIMEOUT ]";
                }
                std::cout << std::format(" {}.{} (longer than {} ms)", test->m_test_group, test->m_test_name, opts.timeout_ms)
                          << std::endl;
            }
            std::cout << std::format("[PSI-TEST] the run is ended: a test that hangs cannot be stopped, the tests after "
                                     "it were not run. Exit code {}.",
                                     TIMEOUT_EXIT_CODE)
                      << std::endl;
            if (!opts.junit_file.empty()) {
                write_junit(filtered,
                            opts.junit_file,
                            std::chrono::duration_cast<std::chrono::milliseconds>(now - total_start).count());
            }
            std::cout.flush();
            std::_Exit(TIMEOUT_EXIT_CODE);
        });
    }
    for (const auto &test_idx : filtered.m_tests_indices) {
        {
            auto c = GREEN();
            std::cout << "[----------]";
        }
        std::cout << std::format(" {} test{} from {}",
                                 filtered.m_tests_list[test_idx.second].size(),
                                 plural(filtered.m_tests_list[test_idx.second].size()),
                                 test_idx.first) << std::endl;
        auto &test_group = filtered.m_tests_list[test_idx.second];
        const auto tg_start = std::chrono::high_resolution_clock::now();
        for (auto &test_case : test_group) {
            {
                auto c = GREEN();
                std::cout << "[ RUN      ]";
            }
            std::cout << std::format(" {}.{}", test_case.m_test_group, test_case.m_test_name) << std::endl;
            m_current_running_test = &test_case;

            const auto tc_start = std::chrono::high_resolution_clock::now();
            if (watchdog) {
                watchdog->test_started();
            }
            // A failed ASSERT_* throws to leave the test; any other exception from the code under
            // test fails only this test too. Uncaught, either one used to terminate the whole run.
            try {
                test_case.m_fn();
            } catch (const AssertionFailure &) {
                // already reported by fail_test()
            } catch (const std::exception &e) {
                test_case.fail_test(std::string("[PSI-TEST] uncaught exception: ") + e.what());
            } catch (...) {
                test_case.fail_test(std::string("[PSI-TEST] uncaught exception of unknown type"));
            }
            const auto tc_end = std::chrono::high_resolution_clock::now();
            if (watchdog) {
                watchdog->test_finished();
            }
            const auto tc_time = std::chrono::duration_cast<std::chrono::milliseconds>(tc_end - tc_start).count();
            test_case.m_test_result.m_ran = true;
            test_case.m_test_result.m_time_ms = tc_time;
            verify_and_clear_expectations(test_case);
            m_current_running_test = nullptr;

            const auto is_failed = test_case.m_test_result.m_is_failed;
            if (is_failed) {
                ++failed;
                auto c = RED();
                std::cout << "[  FAILED  ]";
            } else {
                auto c = GREEN();
                std::cout << "[       OK ]";
            }
            std::cout << std::format(" {}.{} ({} ms)", test_case.m_test_group, test_case.m_test_name, tc_time) << std::endl;
        }
        const auto tg_end = std::chrono::high_resolution_clock::now();
        const auto tg_time = std::chrono::duration_cast<std::chrono::milliseconds>(tg_end - tg_start).count();
        {
            auto c = GREEN();
            std::cout << "[----------]";
        }
        std::cout << std::format(" {} test{} from {} ({} ms total)",
                                 test_group.size(),
                                 plural(test_group.size()),
                                 test_idx.first, tg_time)
                  << std::endl
                  << std::endl;
    }
    const auto total_end = std::chrono::high_resolution_clock::now();
    const auto total_time = std::chrono::duration_cast<std::chrono::milliseconds>(total_end - total_start).count();
    watchdog.reset();
    if (!opts.junit_file.empty()) {
        write_junit(filtered, opts.junit_file, total_time);
    }
    {
        auto c = GREEN();
        std::cout << "[==========]";
    }
    std::cout << std::format(" {} test{} from {} test suite{} ran. ({} ms total)",
                             filtered.m_total_tests_number,
                             plural(filtered.m_total_tests_number),
                             filtered.m_tests_list.size(),
                             plural(filtered.m_tests_list.size()),
                             total_time)
              << std::endl;
    if (failed == 0) {
        auto c = GREEN();
        std::cout << std::format("[  PASSED  ] {} test{}.\n", filtered.m_total_tests_number,
                                 plural(filtered.m_total_tests_number));
    } else {
        {
            auto c = RED();
            std::cout << std::format("[  FAILED  ] {} test{}, listed below:\n", failed,
                                     plural(static_cast<size_t>(failed)));
        }
        for (const auto &test_idx : filtered.m_tests_indices) {
            for (const auto &tc : filtered.m_tests_list[test_idx.second]) {
                if (tc.m_test_result.m_is_failed) {
                    auto c = RED();
                    std::cout << std::format("[  FAILED  ] {}.{}\n", tc.m_test_group, tc.m_test_name);
                }
            }
        }
        std::cout << std::format("\n {} FAILED TEST{}\n", failed, plural(static_cast<size_t>(failed), "S"));
    }
    if (filtered.m_disabled_count > 0) {
        std::cout << std::format("  YOU HAVE {} DISABLED TEST{}\n",
                                 filtered.m_disabled_count,
                                 plural(filtered.m_disabled_count, "S"));
    }

    return failed;
}

} // namespace psi::test


#include "psi/test/psi_test.h"

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

#include <chrono>
#include <exception>
#include <format>
#include <iostream>
#include <string_view>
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
    return run(CmdOptions{.filter = filter});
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

void TestLib::TestCase::fail_test(const std::string &msg, bool is_assert)
{
    m_test_result.m_is_failed = true;
    std::cout << msg << std::endl;
    if (is_assert) {
        throw AssertionFailure(msg);
    }
}

void TestLib::TestCase::fail_test(const std::wstring &msg, bool is_assert)
{
    m_test_result.m_is_failed = true;
    std::wcout << msg << std::endl;
    if (is_assert) {
        throw AssertionFailure("[PSI-TEST] wide-string assertion failed");
    }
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
                         "    Enable/disable colored output.\n";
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
        }
    }

    return opts;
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
            const auto tc_time = std::chrono::duration_cast<std::chrono::milliseconds>(tc_end - tc_start).count();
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

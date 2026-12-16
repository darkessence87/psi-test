# Description

A lightweight, dependency-free C++ test framework with a GTest-compatible command-line interface.

### TestLib

The main test runner. Drive it from your `EntryPoint.cpp`:

```cpp
#include "psi/test/psi_test.h"

int main(int argc, char **argv)
{
    psi::test::TestLib::init();
    const auto opts = psi::test::TestLib::parse_args({argv, static_cast<size_t>(argc)});
    return psi::test::TestLib::run(opts);
}
```

### TEST macro

```cpp
TEST(GroupName, TestName)
{
    EXPECT_EQ(1, 1);
}
```

Tests prefixed with `DISABLED_` in their name are skipped unless `--gtest_also_run_disabled_tests` is passed.

### Fixtures: TEST_F

The body of the test is a member function of a class derived from the fixture, so it uses the
fixture's members directly. Every test gets a fixture object of its own: constructor, `SetUp()`
if the fixture has one, the body, `TearDown()` if it has one (also after a failed `ASSERT_*` or an
exception), destructor. Any default-constructible class is a fixture; `psi::test::Test` is an
optional base with virtual `SetUp()` and `TearDown()`.

```cpp
struct QueueTest {
    Queue queue;
    void SetUp() { queue.push(1); }
};

TEST_F(QueueTest, pops_what_was_pushed)
{
    EXPECT_EQ(queue.pop(), 1);
}
```

### Parameterized tests: TEST_PARAM

The body runs once per value and gets it as `param`. The tests are named `Name/0`, `Name/1`, ...
(so one value can be chosen with the filter); a failed one prints its value.

```cpp
TEST_PARAM(Parser, rejects_bad_input, std::string, "", "{", "[1,")
{
    EXPECT_FALSE(parse(param).has_value());
}
```

The type must not contain a comma: use an alias for `std::pair<int, int>` and the like.

### Assertions

`#include "psi/test/psi_mock.h"`. `EXPECT_*` records a failure and goes on with the test,
`ASSERT_*` leaves the test.

| Check | Fails if |
|---|---|
| `EXPECT_EQ(a, b)`, `ASSERT_EQ(a, b)` | `a != b` (integers, bools, strings, pointers, floating point; `EXPECT_EQ` also vectors and maps) |
| `EXPECT_NE(a, b)` | `a == b` (integers, strings, pointers, `shared_ptr`) |
| `EXPECT_GT`, `EXPECT_GE`, `EXPECT_LT`, `EXPECT_LE`, `ASSERT_GE` | the integers are not in that order |
| `EXPECT_NEAR(a, b, eps)`, `ASSERT_NEAR(a, b, eps)` | `|a - b| > eps`, or one of them is a NaN |
| `EXPECT_TRUE(x)`, `ASSERT_TRUE(x)` | `x` is false (anything that converts to `bool`) |
| `EXPECT_FALSE(x)`, `ASSERT_FALSE(x)` | `x` is true |
| `EXPECT_CONTAINS(haystack, needle)`, `ASSERT_CONTAINS` | the substring is not found |
| `CHECK(expression)`, `REQUIRE(expression)` | the expression is false; the report shows the expression as it is written |
| `EXPECT_THROW(statement, Type)`, `ASSERT_THROW` | the statement does not throw `Type` (or a type derived from it) |
| `EXPECT_ANY_THROW(statement)`, `ASSERT_ANY_THROW` | the statement throws nothing |
| `EXPECT_NO_THROW(statement)`, `ASSERT_NO_THROW` | the statement throws; the report shows `what()` |

`CHECK` goes on with the test, `REQUIRE` leaves it. If something else in the program already
defines `CHECK` or `REQUIRE`, use `PSI_CHECK` and `PSI_REQUIRE`.

Every failure starts with the place of the check, and text can be added to any check with `<<`
(it is formatted only if the check fails):

```cpp
EXPECT_EQ(queue.size(), 0) << "left after " << steps << " steps";
CHECK(a.size() == b.size() && !a.empty());
```

```
/src/tests/QueueTests.cpp:42: Failure
[PSI-TEST] arg1 (3) MUST be equal to arg2 (0)
left after 17 steps
/src/tests/QueueTests.cpp:43: Failure
[PSI-TEST] CHECK(a.size() == b.size() && !a.empty()) is false
```

### Mocking

```cpp
#include "psi/test/psi_mock.h"

// Declare a mock for std::function<int(double)>
auto fn = psi::test::MockedFn<std::function<int(double)>>::create();

// Expect exactly 2 calls, with specific arguments
EXPECT_CALL(fn, 2).WithArgs(10.0).WithArgs(12.0);

auto f = fn->fn(); // get a callable wrapper
f(10.0);
f(12.0);
```

### TestHelper

Timing utilities for microbenchmarks:

```cpp
psi::test::TestHelper::timeFn("label", []{ /* ... */ }, 1000);      // prints average µs
psi::test::TestHelper::timeFn_nano("label", []{ /* ... */ }, 1000); // prints average ns
```

### Command-line options

| Flag | Description |
|---|---|
| `--gtest_filter=PATTERN` | Run only matching tests (e.g. `Group.*`, `A.B:C.D`, `Group.*-Group.Slow*`) |
| `--gtest_list_tests` | Print all test names and exit |
| `--gtest_also_run_disabled_tests` | Include `DISABLED_` tests |
| `--gtest_color=(yes\|no\|auto)` | Enable / disable coloured output |
| `--filter=PATTERN` | Shorthand filter flag |
| `--timeout-ms=N` | The longest one test may take (see below) |
| `--junit=FILE` | Write a report in the JUnit XML format (also `--gtest_output=xml:FILE`) |

**Timeout.** A thread that hangs cannot be stopped from outside, so a test that takes longer than
`--timeout-ms` ends the run: the test is reported (`[  TIMEOUT ] Group.Name`), the JUnit report is
written with that test as failed, and the process exits at once with code 124. The tests after it
are not run. The exit code of a run without a timeout is the number of failed tests.

**JUnit report.** One `<testsuite>` per group, one `<testcase>` per test with its time; a failed
test has a `<failure>` per failed check with the message, the file and the line.

# Usage examples
* [1 Mock examples](https://github.com/darkessence87/psi-test/blob/master/psi/examples/1_TestExamples.cpp)

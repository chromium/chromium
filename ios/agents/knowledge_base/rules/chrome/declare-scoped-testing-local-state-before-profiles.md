---
name: ios/declare-scoped-testing-local-state-before-profiles
description: Declare IOSChromeScopedTestingLocalState before TestProfileIOS or TestProfileManagerIOS in //ios/chrome unit tests
rubric: safety
severity: blocking
citations:
  - path: ios/chrome/browser/shared/model/profile/README.md
    heading: '`LocalState`'
    quote: It must be declared before the first `TestProfileIOS` or `TestProfileManagerIOS` so that `LocalState` is initialized before profiles are created and outlives their destruction.
---

**Rule.** In `//ios/chrome` unit test fixtures that use
`IOSChromeScopedTestingLocalState`, declare it before the first `TestProfileIOS`
or `TestProfileManagerIOS` member.

**Why.** C++ constructs members in declaration order and destroys them in
reverse order. Declaring `IOSChromeScopedTestingLocalState` first ensures
`LocalState` is initialized before profile creation (`TestProfileManagerIOS`
enforces this with a `CHECK`) and outlives profile and `KeyedService` teardown.
See `ios/chrome/browser/shared/model/profile/README.md#localstate`.

## Examples

Bad:

```cpp
// Bad: TestProfileIOS declared before IOSChromeScopedTestingLocalState.
class FooTest : public PlatformTest {
 protected:
  void SetUp() override { profile_ = TestProfileIOS::Builder().Build(); }

  std::unique_ptr<TestProfileIOS> profile_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
};
```

Good:

```cpp
// Good: IOSChromeScopedTestingLocalState declared before TestProfileIOS.
class FooTest : public PlatformTest {
 protected:
  void SetUp() override { profile_ = TestProfileIOS::Builder().Build(); }

  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
};
```

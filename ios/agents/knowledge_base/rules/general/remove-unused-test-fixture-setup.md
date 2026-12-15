---
name: ios/remove-unused-test-fixture-setup
description: Omit unused TaskEnvironment, AddTestingFactory, and ScopedFeatureList setup from test fixtures
rubric: readability
severity: should_fix
citations:
  - path: docs/threading_and_tasks_testing.md
    heading: Task Environments
    quote: In order to **unit test** a component which post tasks, you'll need to bring up the task environment in the scope of your test (or test fixture).
---

**Rule.** Omit unused `TaskEnvironment`, `AddTestingFactory`, and
`ScopedFeatureList` setup from test fixtures. Instantiate a `TaskEnvironment`
(including `SingleThreadTaskEnvironment` and `WebTaskEnvironment`) only when the
test or the code it exercises posts tasks, runs timers or a `base::RunLoop`, or
uses `web::WebThread`. Remove an `AddTestingFactory` registration, and any fake
only it uses, when neither the test nor the code it exercises resolves that
service. Remove `ScopedFeatureList` members that are never initialized, empty
initializations like `InitWithFeatures({}, {})`, and the `scoped_feature_list.h`
include once nothing else needs it.

**Why.** Test fixture setup documents the runtime environment a test depends on,
such as task runners, keyed services, and feature overrides. Clang does not warn
about unused members of these types because their constructors and destructors
are non-trivial. Unused `TaskEnvironment` instances and empty
`ScopedFeatureList` initializations also mutate global test state by installing
task runners or replacing the global `FeatureList`. For task environments, see
`docs/threading_and_tasks_testing.md#task-environments`.

## Examples

Bad:

```cpp
// Variant 1: Empty `ScopedFeatureList` initialization after flag cleanup.
class FooParserTest : public PlatformTest {
 protected:
  FooParserTest() {
    feature_list_.InitWithFeatures(/*enabled_features=*/{},
                                   /*disabled_features=*/{});
  }

  base::test::ScopedFeatureList feature_list_;
  FooParser parser_;
};

// Variant 2: Testing factory registered for a service nothing resolves.
class FooServiceTest : public PlatformTest {
 protected:
  FooServiceTest() {
    TestProfileIOS::Builder builder;
    // `FooService` does not depend on `BarService`, and no test resolves it.
    builder.AddTestingFactory(BarServiceFactory::GetInstance(),
                              BarServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();
    service_ = FooServiceFactory::GetForProfile(profile_.get());
  }

  web::WebTaskEnvironment task_environment_;  // Required by `TestProfileIOS`.
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<FooService> service_ = nullptr;
};

// Variant 3: `TaskEnvironment` for synchronous code that posts no tasks.
class FooFormatterTest : public PlatformTest {
 protected:
  base::test::TaskEnvironment task_environment_;
  FooFormatter formatter_;
};
```

Good:

```cpp
// Variant 1: Omit the feature list and its empty initialization.
class FooParserTest : public PlatformTest {
 protected:
  FooParser parser_;
};

// Variant 2: Omit the testing factory that nothing resolves.
class FooServiceTest : public PlatformTest {
 protected:
  FooServiceTest() {
    profile_ = TestProfileIOS::Builder().Build();
    service_ = FooServiceFactory::GetForProfile(profile_.get());
  }

  web::WebTaskEnvironment task_environment_;  // Required by `TestProfileIOS`.
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<FooService> service_ = nullptr;
};

// Variant 3: Omit the task environment when nothing under test needs one.
class FooFormatterTest : public PlatformTest {
 protected:
  FooFormatter formatter_;
};
```

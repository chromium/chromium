// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/model/autocomplete_controller_observer_bridge.h"

#import <memory>

#import "base/test/task_environment.h"
#import "components/omnibox/browser/autocomplete_controller.h"
#import "components/omnibox/browser/autocomplete_controller_config.h"
#import "components/omnibox/browser/autocomplete_input.h"
#import "components/omnibox/browser/fake_autocomplete_provider_client.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

@interface FakeAutocompleteControllerObserver
    : NSObject <AutocompleteControllerObserver>

@property(nonatomic, assign) int didStartCount;

@end

@implementation FakeAutocompleteControllerObserver

- (void)autocompleteController:(AutocompleteController*)controller
             didStartWithInput:(const AutocompleteInput&)input {
  self.didStartCount++;
}

@end

namespace {

// Creates an `AutocompleteController` with no providers for testing.
std::unique_ptr<AutocompleteController> CreateAutocompleteController() {
  return std::make_unique<AutocompleteController>(
      std::make_unique<FakeAutocompleteProviderClient>(),
      AutocompleteControllerConfig{.provider_types = 0});
}

class AutocompleteControllerObserverBridgeTest : public PlatformTest {
 protected:
  base::test::TaskEnvironment task_environment_;
};

// Tests that destroying the bridge automatically unregisters it from the
// `AutocompleteController` so subsequent notifications and controller
// destruction do not crash on a dangling observer.
TEST_F(AutocompleteControllerObserverBridgeTest,
       DestroyingBridgeUnregistersObserver) {
  std::unique_ptr<AutocompleteController> controller =
      CreateAutocompleteController();
  FakeAutocompleteControllerObserver* observer =
      [[FakeAutocompleteControllerObserver alloc] init];
  auto bridge = std::make_unique<AutocompleteControllerObserverBridge>(
      observer, controller.get());

  controller->Start(AutocompleteInput());
  ASSERT_EQ(observer.didStartCount, 1);

  bridge.reset();
  controller->Start(AutocompleteInput());
  controller.reset();

  EXPECT_EQ(observer.didStartCount, 1);
}

// Tests that destroying the `AutocompleteController` before the bridge resets
// the bridge's scoped observation cleanly without UAF on bridge destruction.
TEST_F(AutocompleteControllerObserverBridgeTest,
       DestroyingControllerResetsBridgeObservation) {
  std::unique_ptr<AutocompleteController> controller =
      CreateAutocompleteController();
  FakeAutocompleteControllerObserver* observer =
      [[FakeAutocompleteControllerObserver alloc] init];
  auto bridge = std::make_unique<AutocompleteControllerObserverBridge>(
      observer, controller.get());

  controller->Start(AutocompleteInput());
  ASSERT_EQ(observer.didStartCount, 1);

  controller.reset();
  bridge.reset();

  EXPECT_EQ(observer.didStartCount, 1);
}

// Tests that constructing and destroying the bridge with a null
// `AutocompleteController` does not register an observation or crash.
TEST_F(AutocompleteControllerObserverBridgeTest,
       ConstructingWithNullControllerIsSafelyIgnored) {
  FakeAutocompleteControllerObserver* observer =
      [[FakeAutocompleteControllerObserver alloc] init];

  auto bridge = std::make_unique<AutocompleteControllerObserverBridge>(
      observer, /*controller=*/nullptr);
  bridge.reset();

  EXPECT_EQ(observer.didStartCount, 0);
}

}  // namespace

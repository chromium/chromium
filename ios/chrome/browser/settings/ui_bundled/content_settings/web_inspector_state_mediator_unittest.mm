// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/content_settings/web_inspector_state_mediator.h"

#import "base/values.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/testing_pref_service.h"
#import "ios/chrome/browser/settings/ui_bundled/content_settings/web_inspector_state_consumer.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

class WebInspectorStateMediatorTest : public PlatformTest {
 protected:
  WebInspectorStateMediatorTest() = default;

  void SetUp() override {
    PlatformTest::SetUp();
    prefs_ = std::make_unique<TestingPrefServiceSimple>();
    prefs_->registry()->RegisterBooleanPref(prefs::kWebInspectorEnabled,
                                            /*default_value=*/false);
    mediator_ = [[WebInspectorStateMediator alloc]
        initWithUserPrefService:prefs_.get()];

    // Check that the consumer is correctly updated when set.
    consumer_ = OCMProtocolMock(@protocol(WebInspectorStateConsumer));
    OCMExpect([consumer_ setWebInspectorEnabled:NO managedByPolicy:NO]);
    mediator_.consumer = consumer_;
    EXPECT_OCMOCK_VERIFY(consumer_);
  }

  void TearDown() override {
    [mediator_ disconnect];
    PlatformTest::TearDown();
  }

  web::WebTaskEnvironment task_env_;
  std::unique_ptr<TestingPrefServiceSimple> prefs_;
  WebInspectorStateMediator* mediator_;
  OCMockObject<WebInspectorStateConsumer>* consumer_;
};

// Tests that the pref and the mediator are playing nicely together.
TEST_F(WebInspectorStateMediatorTest, TestPref) {
  // Check that the consumer is correctly updated when the pref is changed.
  OCMExpect([consumer_ setWebInspectorEnabled:YES managedByPolicy:NO]);
  prefs_->SetBoolean(prefs::kWebInspectorEnabled, true);
  EXPECT_OCMOCK_VERIFY(consumer_);

  // Check that the pref is correctly updated when the mediator is asked.
  OCMExpect([consumer_ setWebInspectorEnabled:NO managedByPolicy:NO]);
  [mediator_ didEnableWebInspector:NO];
  EXPECT_FALSE(prefs_->GetBoolean(prefs::kWebInspectorEnabled));
  EXPECT_OCMOCK_VERIFY(consumer_);
}

// Tests that the mediator reports managed state and ignores user writes while
// `kWebInspectorEnabled` is managed by enterprise policy.
TEST_F(WebInspectorStateMediatorTest, TestManagedPref) {
  OCMExpect([consumer_ setWebInspectorEnabled:NO managedByPolicy:YES]);
  prefs_->SetManagedPref(prefs::kWebInspectorEnabled, base::Value(false));
  EXPECT_OCMOCK_VERIFY(consumer_);

  // Attempting to enable while managed should be ignored: no user value is
  // written.
  [mediator_ didEnableWebInspector:YES];
  EXPECT_FALSE(prefs_->GetUserPref(prefs::kWebInspectorEnabled));

  // Removing the managed pref restores user control.
  OCMExpect([consumer_ setWebInspectorEnabled:NO managedByPolicy:NO]);
  prefs_->RemoveManagedPref(prefs::kWebInspectorEnabled);
  EXPECT_OCMOCK_VERIFY(consumer_);
}

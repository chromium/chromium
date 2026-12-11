// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/feature_engagement/internal/once_condition_validator.h"

#include <memory>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "components/feature_engagement/internal/editable_configuration.h"
#include "components/feature_engagement/internal/event_model.h"
#include "components/feature_engagement/internal/multiple_event_model_provider.h"
#include "components/feature_engagement/internal/never_availability_model.h"
#include "components/feature_engagement/internal/noop_display_lock_controller.h"
#include "components/feature_engagement/internal/proto/feature_event.pb.h"
#include "components/feature_engagement/internal/single_event_model_provider.h"
#include "components/feature_engagement/internal/test/test_time_provider.h"
#include "components/feature_engagement/public/configuration.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace feature_engagement {

namespace {

BASE_FEATURE(kOnceTestFeatureFoo,
             "test_foo",
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kOnceTestFeatureBar,
             "test_bar",
             base::FEATURE_DISABLED_BY_DEFAULT);

FeatureConfig kValidFeatureConfig;
FeatureConfig kInvalidFeatureConfig;

// An EventModel that is easily configurable at runtime.
class OnceTestEventModel : public EventModel {
 public:
  OnceTestEventModel() : ready_(false) { kValidFeatureConfig.valid = true; }

  void Initialize(OnModelInitializationFinished callback,
                  uint32_t current_day) override {}

  bool IsReady() const override { return ready_; }

  void SetIsReady(bool ready) { ready_ = ready; }

  const Event* GetEvent(const std::string& event_name) const override {
    return nullptr;
  }

  uint32_t GetEventCount(const std::string& event_name,
                         uint32_t current_day,
                         uint32_t window_size) const override {
    return 0;
  }

  void IncrementEvent(const std::string& event_name, uint32_t day) override {}

  void ClearEvent(const std::string& event_name) override {}

  void IncrementSnooze(const std::string& event_name,
                       uint32_t day,
                       base::Time time) override {
    last_snooze_timestamp_ = time;
  }

  void DismissSnooze(const std::string& event_name) override {
    snooze_dismissed_ = true;
  }

  void SetSnoozeCount(uint32_t count) { snooze_count_ = count; }

  base::Time GetLastSnoozeTimestamp(
      const std::string& event_name) const override {
    return last_snooze_timestamp_;
  }

  uint32_t GetSnoozeCount(const std::string& event_name,
                          uint32_t window,
                          uint32_t current_day) const override {
    return snooze_count_;
  }

  bool IsSnoozeDismissed(const std::string& event_name) const override {
    return snooze_dismissed_;
  }

 private:
  bool ready_;
  bool snooze_dismissed_ = false;
  uint32_t snooze_count_ = 0;
  base::Time last_snooze_timestamp_;
};

class OnceConditionValidatorTest : public ::testing::Test {
 public:
  OnceConditionValidatorTest() {
    auto event_model = std::make_unique<OnceTestEventModel>();
    // By default, event model should be ready.
    event_model->SetIsReady(true);
    event_model_ = event_model.get();
    event_model_provider_ =
        std::make_unique<SingleEventModelProvider>(std::move(event_model));
  }

  OnceConditionValidatorTest(const OnceConditionValidatorTest&) = delete;
  OnceConditionValidatorTest& operator=(const OnceConditionValidatorTest&) =
      delete;

 protected:
  EditableConfiguration configuration_;
  std::unique_ptr<SingleEventModelProvider> event_model_provider_;
  raw_ptr<OnceTestEventModel> event_model_ = nullptr;
  NeverAvailabilityModel availability_model_;
  NoopDisplayLockController display_lock_controller_;
  OnceConditionValidator validator_;
  TestTimeProvider time_provider_;
};

}  // namespace

TEST_F(OnceConditionValidatorTest, EnabledFeatureShouldTriggerOnce) {
  // Only the first call to MeetsConditions() should lead to enlightenment.
  EXPECT_TRUE(validator_
                  .MeetsConditions(kOnceTestFeatureFoo, kValidFeatureConfig, {},
                                   *event_model_provider_, availability_model_,
                                   display_lock_controller_, nullptr,
                                   time_provider_)
                  .NoErrors());
  validator_.NotifyIsShowing(kOnceTestFeatureFoo, FeatureConfig(), {""});
  ConditionValidator::Result result = validator_.MeetsConditions(
      kOnceTestFeatureFoo, kValidFeatureConfig, {}, *event_model_provider_,
      availability_model_, display_lock_controller_, nullptr, time_provider_);
  EXPECT_FALSE(result.NoErrors());
  EXPECT_FALSE(result.session_rate_ok);
  EXPECT_FALSE(result.trigger_ok);
}

TEST_F(OnceConditionValidatorTest,
       BothEnabledAndDisabledFeaturesShouldTrigger) {
  // Only the kOnceTestFeatureFoo feature should lead to enlightenment, since
  // kOnceTestFeatureBar is disabled. Ordering disabled feature first to ensure
  // this captures a different behavior than the
  // OnlyOneFeatureShouldTriggerPerSession test below.
  EXPECT_TRUE(validator_
                  .MeetsConditions(kOnceTestFeatureBar, kValidFeatureConfig, {},
                                   *event_model_provider_, availability_model_,
                                   display_lock_controller_, nullptr,
                                   time_provider_)
                  .NoErrors());
  EXPECT_TRUE(validator_
                  .MeetsConditions(kOnceTestFeatureFoo, kValidFeatureConfig, {},
                                   *event_model_provider_, availability_model_,
                                   display_lock_controller_, nullptr,
                                   time_provider_)
                  .NoErrors());
}

TEST_F(OnceConditionValidatorTest, StillTriggerWhenAllFeaturesDisabled) {
  // No features should get to show enlightenment.
  EXPECT_TRUE(validator_
                  .MeetsConditions(kOnceTestFeatureFoo, kValidFeatureConfig, {},
                                   *event_model_provider_, availability_model_,
                                   display_lock_controller_, nullptr,
                                   time_provider_)
                  .NoErrors());
  EXPECT_TRUE(validator_
                  .MeetsConditions(kOnceTestFeatureBar, kValidFeatureConfig, {},
                                   *event_model_provider_, availability_model_,
                                   display_lock_controller_, nullptr,
                                   time_provider_)
                  .NoErrors());
}

TEST_F(OnceConditionValidatorTest, OnlyTriggerWhenModelIsReady) {
  event_model_->SetIsReady(false);
  ConditionValidator::Result result = validator_.MeetsConditions(
      kOnceTestFeatureFoo, kValidFeatureConfig, {}, *event_model_provider_,
      availability_model_, display_lock_controller_, nullptr, time_provider_);
  EXPECT_FALSE(result.NoErrors());
  EXPECT_FALSE(result.event_model_ready_ok);

  event_model_->SetIsReady(true);
  EXPECT_TRUE(validator_
                  .MeetsConditions(kOnceTestFeatureFoo, kValidFeatureConfig, {},
                                   *event_model_provider_, availability_model_,
                                   display_lock_controller_, nullptr,
                                   time_provider_)
                  .NoErrors());
}

TEST_F(OnceConditionValidatorTest, OnlyTriggerIfNothingElseIsShowing) {
  validator_.NotifyIsShowing(kOnceTestFeatureBar, FeatureConfig(), {""});
  ConditionValidator::Result result = validator_.MeetsConditions(
      kOnceTestFeatureFoo, kValidFeatureConfig, {}, *event_model_provider_,
      availability_model_, display_lock_controller_, nullptr, time_provider_);
  EXPECT_FALSE(result.NoErrors());
  EXPECT_FALSE(result.currently_showing_ok);

  validator_.NotifyDismissed(kOnceTestFeatureBar);
  EXPECT_TRUE(validator_
                  .MeetsConditions(kOnceTestFeatureFoo, kValidFeatureConfig, {},
                                   *event_model_provider_, availability_model_,
                                   display_lock_controller_, nullptr,
                                   time_provider_)
                  .NoErrors());
}

TEST_F(OnceConditionValidatorTest,
       AlsoTriggerWhenSomethingElseIsShowingForTesting) {
  validator_.AllowMultipleFeaturesForTesting(true);
  validator_.NotifyIsShowing(kOnceTestFeatureBar, FeatureConfig(), {""});
  ConditionValidator::Result result = validator_.MeetsConditions(
      kOnceTestFeatureFoo, kValidFeatureConfig, {}, *event_model_provider_,
      availability_model_, display_lock_controller_, nullptr, time_provider_);
  EXPECT_TRUE(result.NoErrors());

  validator_.NotifyDismissed(kOnceTestFeatureBar);
  EXPECT_TRUE(validator_
                  .MeetsConditions(kOnceTestFeatureFoo, kValidFeatureConfig, {},
                                   *event_model_provider_, availability_model_,
                                   display_lock_controller_, nullptr,
                                   time_provider_)
                  .NoErrors());
}

TEST_F(OnceConditionValidatorTest, PriorityNotificationBlocksOtherIPHs) {
  validator_.SetPriorityNotification("test_bar");
  ConditionValidator::Result result = validator_.MeetsConditions(
      kOnceTestFeatureFoo, kValidFeatureConfig, {}, *event_model_provider_,
      availability_model_, display_lock_controller_, nullptr, time_provider_);
  EXPECT_FALSE(result.NoErrors());
  EXPECT_FALSE(result.priority_notification_ok);

  validator_.SetPriorityNotification(std::nullopt);
  EXPECT_TRUE(validator_
                  .MeetsConditions(kOnceTestFeatureFoo, kValidFeatureConfig, {},
                                   *event_model_provider_, availability_model_,
                                   display_lock_controller_, nullptr,
                                   time_provider_)
                  .NoErrors());
}

TEST_F(OnceConditionValidatorTest, DoNotTriggerForInvalidConfig) {
  ConditionValidator::Result result = validator_.MeetsConditions(
      kOnceTestFeatureFoo, kInvalidFeatureConfig, {}, *event_model_provider_,
      availability_model_, display_lock_controller_, nullptr, time_provider_);
  EXPECT_FALSE(result.NoErrors());
  EXPECT_FALSE(result.config_ok);

  EXPECT_TRUE(validator_
                  .MeetsConditions(kOnceTestFeatureFoo, kValidFeatureConfig, {},
                                   *event_model_provider_, availability_model_,
                                   display_lock_controller_, nullptr,
                                   time_provider_)
                  .NoErrors());
}

TEST_F(OnceConditionValidatorTest,
       EnabledFeatureShouldTriggerAgainAfterSessionReset) {
  // Only the first call to MeetsConditions() should lead to enlightenment.
  EXPECT_TRUE(validator_
                  .MeetsConditions(kOnceTestFeatureFoo, kValidFeatureConfig, {},
                                   *event_model_provider_, availability_model_,
                                   display_lock_controller_, nullptr,
                                   time_provider_)
                  .NoErrors());
  validator_.NotifyIsShowing(kOnceTestFeatureFoo, FeatureConfig(), {""});
  validator_.NotifyDismissed(kOnceTestFeatureFoo);

  // Do not show before session reset.
  ConditionValidator::Result result = validator_.MeetsConditions(
      kOnceTestFeatureFoo, kValidFeatureConfig, {}, *event_model_provider_,
      availability_model_, display_lock_controller_, nullptr, time_provider_);
  EXPECT_FALSE(result.NoErrors());
  EXPECT_FALSE(result.session_rate_ok);
  EXPECT_FALSE(result.trigger_ok);

  // Reset the session.
  validator_.ResetSession();

  // Can show again after session reset.
  result = validator_.MeetsConditions(
      kOnceTestFeatureFoo, kValidFeatureConfig, {}, *event_model_provider_,
      availability_model_, display_lock_controller_, nullptr, time_provider_);
  EXPECT_TRUE(result.NoErrors());
  EXPECT_TRUE(result.session_rate_ok);
  EXPECT_TRUE(result.trigger_ok);
  validator_.NotifyIsShowing(kOnceTestFeatureFoo, FeatureConfig(), {""});
  validator_.NotifyDismissed(kOnceTestFeatureFoo);

  // The second call should fail.
  result = validator_.MeetsConditions(
      kOnceTestFeatureFoo, kValidFeatureConfig, {}, *event_model_provider_,
      availability_model_, display_lock_controller_, nullptr, time_provider_);
  EXPECT_FALSE(result.NoErrors());
  EXPECT_FALSE(result.session_rate_ok);
  EXPECT_FALSE(result.trigger_ok);
}

// Tests that snooze checks in `OnceConditionValidator` read from the model
// selected by `config.trigger`'s resolved `StorageType`.
TEST_F(OnceConditionValidatorTest, SnoozeChecksUseTriggerEventStorageType) {
  auto profile_model_owned = std::make_unique<OnceTestEventModel>();
  auto device_model_owned = std::make_unique<OnceTestEventModel>();
  OnceTestEventModel* profile_model = profile_model_owned.get();
  OnceTestEventModel* device_model = device_model_owned.get();
  profile_model->SetIsReady(true);
  device_model->SetIsReady(true);

  MultipleEventModelProvider multi_provider(std::move(profile_model_owned),
                                            std::move(device_model_owned));

  FeatureConfig config;
  config.valid = true;
  config.storage_type = StorageType::PROFILE;
  config.snooze_params.max_limit = 3;
  config.snooze_params.snooze_interval = 7;
  config.trigger = EventConfig("trigger", Comparator(ANY, 0), 10, 10);

  // Dismiss snooze only in device storage; profile storage remains clean.
  device_model->DismissSnooze(config.trigger.name);

  // Unset `trigger.storage_type` inherits `PROFILE` from `FeatureConfig`.
  ConditionValidator::Result result = validator_.MeetsConditions(
      kOnceTestFeatureFoo, config, {}, multi_provider, availability_model_,
      display_lock_controller_, nullptr, time_provider_);
  EXPECT_TRUE(result.NoErrors());
  EXPECT_TRUE(result.snooze_expiration_ok);
  EXPECT_TRUE(result.should_show_snooze);

  // Overriding `trigger.storage_type` to `DEVICE` reads the dismissed snooze.
  config.trigger.storage_type = StorageType::DEVICE;
  result = validator_.MeetsConditions(
      kOnceTestFeatureFoo, config, {}, multi_provider, availability_model_,
      display_lock_controller_, nullptr, time_provider_);
  EXPECT_FALSE(result.NoErrors());
  EXPECT_FALSE(result.snooze_expiration_ok);
  EXPECT_FALSE(result.should_show_snooze);

  // Flipping `FeatureConfig` to `DEVICE` and overriding `trigger` to `PROFILE`
  // reads the clean profile model again.
  config.storage_type = StorageType::DEVICE;
  config.trigger.storage_type = StorageType::PROFILE;
  result = validator_.MeetsConditions(
      kOnceTestFeatureFoo, config, {}, multi_provider, availability_model_,
      display_lock_controller_, nullptr, time_provider_);
  EXPECT_TRUE(result.NoErrors());
  EXPECT_TRUE(result.snooze_expiration_ok);
  EXPECT_TRUE(result.should_show_snooze);

  // Exceeding `max_limit` in profile storage suppresses `should_show_snooze`.
  profile_model->SetSnoozeCount(3);
  result = validator_.MeetsConditions(
      kOnceTestFeatureFoo, config, {}, multi_provider, availability_model_,
      display_lock_controller_, nullptr, time_provider_);
  EXPECT_TRUE(result.NoErrors());
  EXPECT_FALSE(result.should_show_snooze);
}

}  // namespace feature_engagement

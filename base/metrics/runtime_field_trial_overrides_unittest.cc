// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/metrics/runtime_field_trial_overrides.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/simple_thread.h"
#include "base/types/pass_key.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace variations {
class VariationsService {
 public:
  static base::PassKey<VariationsService> CreatePassKeyForTesting() {
    return base::PassKey<VariationsService>();
  }
};
}  // namespace variations

namespace base {

namespace {

const RuntimeFieldTrialInfo* FindOverride(
    const flat_map<std::string, std::unique_ptr<RuntimeFieldTrialInfo>>&
        overrides,
    std::string_view trial_name) {
  auto it = overrides.find(trial_name);
  return it == overrides.end() ? nullptr : it->second.get();
}

std::unique_ptr<RuntimeFieldTrialInfo> MakeRuntimeOverride(
    std::string trial_name,
    std::string group_name,
    FieldTrialParams params = {},
    const FieldTrial* overridden_trial = nullptr) {
  return std::make_unique<RuntimeFieldTrialInfo>(
      std::move(trial_name), std::move(group_name), std::move(params),
      overridden_trial);
}

}  // namespace

class RuntimeFieldTrialOverridesTest : public ::testing::Test {
 public:
  class MockObserver : public RuntimeFieldTrialOverrides::Observer {
   public:
    void OnRuntimeFieldTrialOverride(
        const RuntimeFieldTrialInfo& override_info,
        std::string_view previous_override_trial_name) override {
      last_trial_name = override_info.trial_name();
      last_group_name = override_info.group_name();
      last_overridden_trial = override_info.overridden_trial();
      last_previous_override_trial_name =
          std::string(previous_override_trial_name);
      call_count++;
    }

    std::string last_trial_name;
    std::string last_group_name;
    raw_ptr<const FieldTrial> last_overridden_trial = nullptr;
    std::string last_previous_override_trial_name;
    int call_count = 0;

    void OnRuntimeFieldTrialOverrideActivated(
        const RuntimeFieldTrialInfo& override_info) override {
      last_activated_trial_name = override_info.trial_name();
      activated_call_count++;
    }

    void OnRuntimeFieldTrialOverridesApplied() override {
      applied_batch_count++;
    }

    std::string last_activated_trial_name;
    int activated_call_count = 0;
    int applied_batch_count = 0;
  };

  void TearDown() override {
    RuntimeFieldTrialOverrides::GetInstance()->ResetForTesting();
  }
};

using RuntimeFieldTrialOverridesDeathTest = RuntimeFieldTrialOverridesTest;

TEST_F(RuntimeFieldTrialOverridesTest, ApplyAndGetOverrides) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Trial", "Group", base::FieldTrialParams(), nullptr),
      ""));

  auto* override_info = FindOverride(overrides->GetRuntimeOverrides(), "Trial");
  ASSERT_TRUE(override_info != nullptr);
  EXPECT_EQ(override_info->trial_name(), "Trial");
  EXPECT_EQ(override_info->group_name(), "Group");
  EXPECT_EQ(override_info->overridden_trial(), nullptr);
}

TEST_F(RuntimeFieldTrialOverridesTest, ApplyWithPreviousOverride) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  FieldTrial* trial = FieldTrialList::CreateFieldTrial("Trial", "Group");

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Killswitch50Pct", "Disabled50", base::FieldTrialParams(), trial),
      ""));
  auto* override_info =
      FindOverride(overrides->GetRuntimeOverrides(), "Killswitch50Pct");
  ASSERT_TRUE(override_info != nullptr);
  EXPECT_EQ(override_info->trial_name(), "Killswitch50Pct");
  EXPECT_EQ(override_info->group_name(), "Disabled50");
  EXPECT_EQ(override_info->overridden_trial(), trial);

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Killswitch100Pct", "Disabled100", base::FieldTrialParams(), trial),
      "Killswitch50Pct"));

  // The previous override should be removed.
  EXPECT_FALSE(FindOverride(overrides->GetRuntimeOverrides(),
                            "Killswitch50Pct") != nullptr);
  EXPECT_EQ(overrides->GetRuntimeOverrides().size(), 1);

  override_info =
      FindOverride(overrides->GetRuntimeOverrides(), "Killswitch100Pct");
  ASSERT_TRUE(override_info != nullptr);
  EXPECT_EQ(override_info->trial_name(), "Killswitch100Pct");
  EXPECT_EQ(override_info->group_name(), "Disabled100");
  EXPECT_EQ(override_info->overridden_trial(), trial);
}

TEST_F(RuntimeFieldTrialOverridesTest,
       ApplyWithSameTrialNameAsPreviousOverride) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Killswitch", "Disabled50Pct", base::FieldTrialParams(), nullptr),
      ""));
  EXPECT_TRUE(FindOverride(overrides->GetRuntimeOverrides(), "Killswitch") !=
              nullptr);

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Killswitch", "Disabled100Pct", base::FieldTrialParams(), nullptr),
      "Killswitch"));

  auto* override_info =
      FindOverride(overrides->GetRuntimeOverrides(), "Killswitch");
  ASSERT_TRUE(override_info != nullptr);
  EXPECT_EQ(override_info->trial_name(), "Killswitch");
  EXPECT_EQ(override_info->group_name(), "Disabled100Pct");
  EXPECT_EQ(override_info->overridden_trial(), nullptr);
  EXPECT_EQ(overrides->GetRuntimeOverrides().size(), 1);
}

TEST_F(RuntimeFieldTrialOverridesTest, ObserverNotification) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  MockObserver observer;
  overrides->AddObserver(&observer);

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "ObsTrial1", "ObsGroup1", base::FieldTrialParams(), nullptr),
      ""));
  EXPECT_EQ(observer.call_count, 1);
  EXPECT_EQ(observer.last_trial_name, "ObsTrial1");
  EXPECT_EQ(observer.last_group_name, "ObsGroup1");
  EXPECT_EQ(observer.last_overridden_trial, nullptr);
  EXPECT_EQ(observer.last_previous_override_trial_name, "");

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "ObsTrial2", "ObsGroup2", base::FieldTrialParams(), nullptr),
      "ObsTrial1"));
  EXPECT_EQ(observer.call_count, 2);
  EXPECT_EQ(observer.last_trial_name, "ObsTrial2");
  EXPECT_EQ(observer.last_group_name, "ObsGroup2");
  EXPECT_EQ(observer.last_overridden_trial, nullptr);
  EXPECT_EQ(observer.last_previous_override_trial_name, "ObsTrial1");

  overrides->RemoveObserver(&observer);
}

TEST_F(RuntimeFieldTrialOverridesTest,
       ApplyFailsWhenPreviousOverrideDoesNotExist) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  MockObserver observer;
  overrides->AddObserver(&observer);

  EXPECT_FALSE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Killswitch", "Disabled", base::FieldTrialParams(), nullptr),
      "NonExistentTrial"));

  EXPECT_TRUE(overrides->GetRuntimeOverrides().empty());
  EXPECT_EQ(observer.call_count, 0);

  overrides->RemoveObserver(&observer);
}

TEST_F(RuntimeFieldTrialOverridesTest,
       ApplyFailsWhenPreviousOverrideHasDifferentOverriddenTrial) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  FieldTrial* trial1 = FieldTrialList::CreateFieldTrial("Trial1", "Group1");
  FieldTrial* trial2 = FieldTrialList::CreateFieldTrial("Trial2", "Group2");

  MockObserver observer;
  overrides->AddObserver(&observer);

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Killswitch1", "Disabled1", base::FieldTrialParams(), trial1),
      ""));
  EXPECT_EQ(observer.call_count, 1);

  // Attempt to apply a replacement override but with a different overridden
  // trial.
  EXPECT_FALSE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Killswitch2", "Disabled2", base::FieldTrialParams(), trial2),
      "Killswitch1"));

  // The previous override should still be present, and the new one should not
  // be added.
  EXPECT_EQ(overrides->GetRuntimeOverrides().size(), 1);
  auto* override_info =
      FindOverride(overrides->GetRuntimeOverrides(), "Killswitch1");
  ASSERT_TRUE(override_info != nullptr);
  EXPECT_EQ(override_info->trial_name(), "Killswitch1");
  EXPECT_EQ(override_info->group_name(), "Disabled1");
  EXPECT_EQ(override_info->overridden_trial(), trial1);

  EXPECT_FALSE(FindOverride(overrides->GetRuntimeOverrides(), "Killswitch2") !=
               nullptr);
  EXPECT_EQ(observer.call_count, 1);

  overrides->RemoveObserver(&observer);
}

TEST_F(RuntimeFieldTrialOverridesTest, ApplyFailsWhenTrialNameAlreadyExists) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  FieldTrial* trial1 = FieldTrialList::CreateFieldTrial("Trial1", "Group1");
  FieldTrial* trial2 = FieldTrialList::CreateFieldTrial("Trial2", "Group2");

  MockObserver observer;
  overrides->AddObserver(&observer);

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Killswitch", "Disabled1", base::FieldTrialParams(), trial1),
      ""));
  EXPECT_EQ(observer.call_count, 1);

  // Attempt to apply another override with the same trial name but without
  // specifying it as the previous override (i.e. a collision).
  EXPECT_FALSE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Killswitch", "Disabled2", base::FieldTrialParams(), trial2),
      ""));

  // The existing override should remain unmodified.
  EXPECT_EQ(overrides->GetRuntimeOverrides().size(), 1);
  auto* override_info =
      FindOverride(overrides->GetRuntimeOverrides(), "Killswitch");
  ASSERT_TRUE(override_info != nullptr);
  EXPECT_EQ(override_info->trial_name(), "Killswitch");
  EXPECT_EQ(override_info->group_name(), "Disabled1");
  EXPECT_EQ(override_info->overridden_trial(), trial1);

  EXPECT_EQ(observer.call_count, 1);

  overrides->RemoveObserver(&observer);
}

// Verifies that a failed call does not remove the previous override. The new
// override's name collides with an existing override that is not the one being
// replaced, so the call must fail and leave both existing overrides in place.
TEST_F(RuntimeFieldTrialOverridesTest,
       ApplyFailsOnNameCollisionWithoutRemovingPreviousOverride) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "KillswitchA", "DisabledA", base::FieldTrialParams(), nullptr),
      ""));
  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "KillswitchB", "DisabledB", base::FieldTrialParams(), nullptr),
      ""));
  RuntimeFieldTrialInfo* override_a =
      overrides->GetRuntimeOverride("KillswitchA");
  const RuntimeFieldTrialInfo* override_b =
      overrides->GetRuntimeOverride("KillswitchB");
  ASSERT_NE(override_a, nullptr);
  ASSERT_NE(override_b, nullptr);

  MockObserver observer;
  overrides->AddObserver(&observer);

  // Attempt to replace "KillswitchA" with an override named "KillswitchB",
  // which already exists.
  EXPECT_FALSE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "KillswitchB", "DisabledB2", base::FieldTrialParams(), nullptr),
      "KillswitchA"));

  // Both existing overrides should remain, as the same objects.
  EXPECT_EQ(overrides->GetRuntimeOverrides().size(), 2u);
  ASSERT_EQ(overrides->GetRuntimeOverride("KillswitchA"), override_a);
  ASSERT_EQ(overrides->GetRuntimeOverride("KillswitchB"), override_b);
  EXPECT_EQ(override_a->group_name(), "DisabledA");
  EXPECT_EQ(override_b->group_name(), "DisabledB");
  EXPECT_EQ(observer.call_count, 0);

  // The previous override should also remain registered for activation.
  override_a->Activate();
  EXPECT_EQ(observer.activated_call_count, 1);
  EXPECT_EQ(observer.last_activated_trial_name, "KillswitchA");

  overrides->RemoveObserver(&observer);
}

// Verifies that observers receive the previous override's name even when the
// caller passes a view of the name stored in the previous override, which is
// destroyed while the new override is applied. Relies on sanitizers (e.g. ASan)
// to catch a use-after-free if the view is not copied before erasure.
TEST_F(RuntimeFieldTrialOverridesTest,
       PreviousOverrideNameMayPointIntoPreviousOverride) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Killswitch50Pct", "Disabled50", base::FieldTrialParams(), nullptr),
      ""));
  const RuntimeFieldTrialInfo* previous_override =
      overrides->GetRuntimeOverride("Killswitch50Pct");
  ASSERT_NE(previous_override, nullptr);

  MockObserver observer;
  overrides->AddObserver(&observer);

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Killswitch100Pct", "Disabled100", base::FieldTrialParams(), nullptr),
      previous_override->trial_name()));

  EXPECT_EQ(observer.call_count, 1);
  EXPECT_EQ(observer.last_previous_override_trial_name, "Killswitch50Pct");

  overrides->RemoveObserver(&observer);
}

// Verifies that an observer applying an override from within
// `OnRuntimeFieldTrialOverride()` is caught by a CHECK.
TEST_F(RuntimeFieldTrialOverridesDeathTest,
       ApplyFromOverrideCallbackIsNotAllowed) {
  class ApplyingObserver : public RuntimeFieldTrialOverrides::Observer {
   public:
    void OnRuntimeFieldTrialOverride(
        const RuntimeFieldTrialInfo& override_info,
        std::string_view previous_override_trial_name) override {
      RuntimeFieldTrialOverrides::GetInstance()->ApplyRuntimeOverride(
          variations::VariationsService::CreatePassKeyForTesting(),
          std::make_unique<base::RuntimeFieldTrialInfo>(
              "NestedTrial", "NestedGroup", base::FieldTrialParams(), nullptr),
          "");
    }
  };

  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  ApplyingObserver observer;
  overrides->AddObserver(&observer);

  EXPECT_CHECK_DEATH_WITH(
      overrides->ApplyRuntimeOverride(
          pass_key,
          std::make_unique<base::RuntimeFieldTrialInfo>(
              "Trial", "Group", base::FieldTrialParams(), nullptr),
          ""),
      "!is_notifying_observers_");

  overrides->RemoveObserver(&observer);
}

// Verifies that applying an override from
// `OnRuntimeFieldTrialOverrideActivated()` is caught by a CHECK, including
// after a nested notification has completed within that callback.
TEST_F(RuntimeFieldTrialOverridesDeathTest,
       ApplyAfterNestedNotificationIsNotAllowed) {
  class NestedActivatingObserver : public RuntimeFieldTrialOverrides::Observer {
   public:
    void OnRuntimeFieldTrialOverride(
        const RuntimeFieldTrialInfo& override_info,
        std::string_view previous_override_trial_name) override {}

    void OnRuntimeFieldTrialOverrideActivated(
        const RuntimeFieldTrialInfo& override_info) override {
      if (override_info.trial_name() != "OuterTrial") {
        return;
      }
      auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
      // Activating another override notifies observers again, nested inside
      // this callback. That nested notification has completed by the time
      // `Activate()` returns.
      RuntimeFieldTrialInfo* inner_info =
          overrides->GetRuntimeOverride("InnerTrial");
      ASSERT_NE(inner_info, nullptr);
      inner_info->Activate();

      // Observers are still being notified about "OuterTrial".
      overrides->ApplyRuntimeOverride(
          variations::VariationsService::CreatePassKeyForTesting(),
          std::make_unique<base::RuntimeFieldTrialInfo>(
              "NewTrial", "NewGroup", base::FieldTrialParams(), nullptr),
          "");
    }
  };

  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "OuterTrial", "OuterGroup", base::FieldTrialParams(), nullptr),
      ""));
  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "InnerTrial", "InnerGroup", base::FieldTrialParams(), nullptr),
      ""));
  RuntimeFieldTrialInfo* outer_info =
      overrides->GetRuntimeOverride("OuterTrial");
  ASSERT_NE(outer_info, nullptr);

  NestedActivatingObserver observer;
  overrides->AddObserver(&observer);

  EXPECT_CHECK_DEATH_WITH(outer_info->Activate(), "!is_notifying_observers_");

  overrides->RemoveObserver(&observer);
}

TEST_F(RuntimeFieldTrialOverridesTest, GetRuntimeOverride) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  // Initially, looking up a trial should return nullptr.
  EXPECT_FALSE(overrides->GetRuntimeOverride("Trial") != nullptr);

  // Apply override.
  FieldTrial* trial =
      FieldTrialList::CreateFieldTrial("OriginalTrial", "OriginalGroup");
  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Trial", "Group", base::FieldTrialParams(), trial),
      ""));

  // It should now return the override info.
  auto* override_info = overrides->GetRuntimeOverride("Trial");
  ASSERT_TRUE(override_info != nullptr);
  EXPECT_EQ(override_info->trial_name(), "Trial");
  EXPECT_EQ(override_info->group_name(), "Group");
  EXPECT_EQ(override_info->overridden_trial(), trial);

  // Looking up a different trial name should still return nullptr.
  EXPECT_FALSE(overrides->GetRuntimeOverride("OtherTrial") != nullptr);
}

TEST_F(RuntimeFieldTrialOverridesTest, IsFieldTrialOverridden) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  FieldTrial* trial1 = FieldTrialList::CreateFieldTrial("Trial1", "Group1");
  FieldTrial* trial2 = FieldTrialList::CreateFieldTrial("Trial2", "Group2");

  // Initially, neither trial is overridden.
  EXPECT_FALSE(overrides->IsFieldTrialOverridden(*trial1));
  EXPECT_FALSE(overrides->IsFieldTrialOverridden(*trial2));

  // Apply override for trial1.
  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "OverrideTrial1", "Group1", base::FieldTrialParams(), trial1),
      ""));

  // trial1 should be overridden, trial2 should not.
  EXPECT_TRUE(overrides->IsFieldTrialOverridden(*trial1));
  EXPECT_FALSE(overrides->IsFieldTrialOverridden(*trial2));
}

TEST_F(RuntimeFieldTrialOverridesTest, Activation) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  MockObserver observer;
  overrides->AddObserver(&observer);

  FieldTrial* trial = FieldTrialList::CreateFieldTrial("Trial", "Group");

  // Activating an unregistered RuntimeFieldTrialInfo marks it active locally
  // without notifying observers.
  RuntimeFieldTrialInfo unregistered_info("UnregisteredTrial",
                                          "UnregisteredGroup",
                                          base::FieldTrialParams(), trial);
  EXPECT_FALSE(unregistered_info.is_active());
  unregistered_info.Activate();
  EXPECT_TRUE(unregistered_info.is_active());
  EXPECT_EQ(observer.activated_call_count, 0);

  // Apply an override (starts inactive).
  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "OverrideTrial", "OverrideGroup", base::FieldTrialParams(), trial),
      /*previous_override_trial_name=*/""));

  EXPECT_EQ(observer.call_count, 1);
  EXPECT_EQ(observer.activated_call_count, 0);
  EXPECT_FALSE(overrides->IsRuntimeOverrideActive("OverrideTrial"));

  auto* override_info = overrides->GetRuntimeOverride("OverrideTrial");
  ASSERT_TRUE(override_info != nullptr);
  EXPECT_FALSE(override_info->is_active());

  // Activating the trial marks it active and notifies observers.
  override_info->Activate();
  EXPECT_TRUE(override_info->is_active());
  EXPECT_TRUE(overrides->IsRuntimeOverrideActive("OverrideTrial"));
  EXPECT_EQ(observer.activated_call_count, 1);
  EXPECT_EQ(observer.last_activated_trial_name, "OverrideTrial");

  // Activating again is a no-op and doesn't re-notify observers.
  override_info->Activate();
  EXPECT_EQ(observer.activated_call_count, 1);

  // Applying another override after activation notification completes should
  // succeed.
  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "OverrideTrial2", "OverrideGroup2", base::FieldTrialParams(),
          nullptr),
      /*previous_override_trial_name=*/""));
  EXPECT_NE(overrides->GetRuntimeOverride("OverrideTrial2"), nullptr);

  overrides->RemoveObserver(&observer);
}

TEST_F(RuntimeFieldTrialOverridesTest, ReentrantObserverActivation) {
  class RecordingObserver : public RuntimeFieldTrialOverrides::Observer {
   public:
    RecordingObserver(std::string_view name, std::vector<std::string>* events)
        : name_(name), events_(events) {}

    void OnRuntimeFieldTrialOverride(
        const RuntimeFieldTrialInfo& override_info,
        std::string_view previous_override_trial_name) override {
      events_->push_back(std::string(name_) +
                         ":Override:" + override_info.trial_name());
    }

    void OnRuntimeFieldTrialOverrideActivated(
        const RuntimeFieldTrialInfo& override_info) override {
      events_->push_back(std::string(name_) +
                         ":Activated:" + override_info.trial_name());
    }

   private:
    std::string name_;
    raw_ptr<std::vector<std::string>> events_;
  };

  class ActivatingObserver : public RecordingObserver {
   public:
    using RecordingObserver::RecordingObserver;

    void OnRuntimeFieldTrialOverride(
        const RuntimeFieldTrialInfo& override_info,
        std::string_view previous_override_trial_name) override {
      RecordingObserver::OnRuntimeFieldTrialOverride(
          override_info, previous_override_trial_name);
      if (override_info.trial_name() == "OverrideTrial3") {
        // Activate the newly applied override itself from within
        // OnRuntimeFieldTrialOverride(). Its
        // OnRuntimeFieldTrialOverrideActivated notification should be deferred
        // until all observers have received OnRuntimeFieldTrialOverride().
        RuntimeFieldTrialInfo* self_info =
            RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
                "OverrideTrial3");
        ASSERT_NE(self_info, nullptr);
        self_info->Activate();

        // Also re-entrantly activate a different, already-registered runtime
        // field trial ("OverrideTrial1") from within
        // OnRuntimeFieldTrialOverride().
        RuntimeFieldTrialInfo* other_info =
            RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
                "OverrideTrial1");
        ASSERT_NE(other_info, nullptr);
        other_info->Activate();
      }
    }

    void OnRuntimeFieldTrialOverrideActivated(
        const RuntimeFieldTrialInfo& override_info) override {
      RecordingObserver::OnRuntimeFieldTrialOverrideActivated(override_info);
      // Re-entrantly activate another runtime field trial ("OverrideTrial2")
      // from within OnRuntimeFieldTrialOverrideActivated().
      if (override_info.trial_name() == "OverrideTrial1") {
        RuntimeFieldTrialInfo* other_info =
            RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverride(
                "OverrideTrial2");
        ASSERT_NE(other_info, nullptr);
        other_info->Activate();
      }
    }
  };

  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  FieldTrial* trial1 = FieldTrialList::CreateFieldTrial("Trial1", "Group1");
  FieldTrial* trial2 = FieldTrialList::CreateFieldTrial("Trial2", "Group2");
  FieldTrial* trial3 = FieldTrialList::CreateFieldTrial("Trial3", "Group3");

  // Register OverrideTrial1 and OverrideTrial2 first (both start inactive).
  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "OverrideTrial1", "OverrideGroup1", base::FieldTrialParams(), trial1),
      /*previous_override_trial_name=*/""));
  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "OverrideTrial2", "OverrideGroup2", base::FieldTrialParams(), trial2),
      /*previous_override_trial_name=*/""));
  EXPECT_FALSE(overrides->IsRuntimeOverrideActive("OverrideTrial1"));
  EXPECT_FALSE(overrides->IsRuntimeOverrideActive("OverrideTrial2"));

  std::vector<std::string> events;
  ActivatingObserver observer1("Observer1", &events);
  RecordingObserver observer2("Observer2", &events);
  overrides->AddObserver(&observer1);
  overrides->AddObserver(&observer2);

  // Applying OverrideTrial3 triggers OnRuntimeFieldTrialOverride, which
  // activates OverrideTrial3 (deferred until after the
  // OnRuntimeFieldTrialOverride loop) and OverrideTrial1 (whose
  // OnRuntimeFieldTrialOverrideActivated in turn activates OverrideTrial2).
  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "OverrideTrial3", "OverrideGroup3", base::FieldTrialParams(), trial3),
      /*previous_override_trial_name=*/""));

  EXPECT_TRUE(overrides->IsRuntimeOverrideActive("OverrideTrial1"));
  EXPECT_TRUE(overrides->IsRuntimeOverrideActive("OverrideTrial2"));
  EXPECT_TRUE(overrides->IsRuntimeOverrideActive("OverrideTrial3"));
  EXPECT_THAT(
      events,
      ::testing::ElementsAre(
          // Observer1 receives OverrideTrial3's override notification and
          // activates OverrideTrial3 (deferred) and OverrideTrial1 (immediate).
          "Observer1:Override:OverrideTrial3",
          // OverrideTrial1's activation immediately notifies Observer1, which
          // re-entrantly activates OverrideTrial2.
          "Observer1:Activated:OverrideTrial1",
          // OverrideTrial2's nested activation notifies both observers.
          "Observer1:Activated:OverrideTrial2",
          "Observer2:Activated:OverrideTrial2",
          // Unwinding back to OverrideTrial1's activation notifies Observer2.
          "Observer2:Activated:OverrideTrial1",
          // Unwinding back to OverrideTrial3's override notification notifies
          // Observer2 before OverrideTrial3's activation notification fires.
          "Observer2:Override:OverrideTrial3",
          // Now that all observers have received OnRuntimeFieldTrialOverride
          // for OverrideTrial3, its deferred activation notification fires.
          "Observer1:Activated:OverrideTrial3",
          "Observer2:Activated:OverrideTrial3"));

  overrides->RemoveObserver(&observer2);
  overrides->RemoveObserver(&observer1);
}

TEST_F(RuntimeFieldTrialOverridesTest, IsTrialNameOverridden) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  FieldTrial* startup_trial =
      FieldTrialList::CreateFieldTrial("StartupTrial", "Control");
  ASSERT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<RuntimeFieldTrialInfo>(
          "KillTrial", "Disabled", FieldTrialParams(), startup_trial),
      ""));
  EXPECT_TRUE(overrides->IsFieldTrialOverridden(*startup_trial));
  EXPECT_TRUE(overrides->IsTrialNameOverridden("StartupTrial"));
  EXPECT_FALSE(overrides->IsTrialNameOverridden("KillTrial"));
  EXPECT_FALSE(overrides->IsTrialNameOverridden("UnrelatedTrial"));

  FieldTrial* same_name_trial =
      FieldTrialList::CreateFieldTrial("SameNameTrial", "Control");
  ASSERT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<RuntimeFieldTrialInfo>(
          "SameNameTrial", "Disabled", FieldTrialParams(), same_name_trial),
      ""));
  EXPECT_TRUE(overrides->IsTrialNameOverridden("SameNameTrial"));

  // Standalone overrides have no overridden startup trial and must not match
  // their own name or an empty query.
  ASSERT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<RuntimeFieldTrialInfo>("StandaloneKill", "Disabled",
                                              FieldTrialParams(), nullptr),
      ""));
  EXPECT_FALSE(overrides->IsTrialNameOverridden("StandaloneKill"));
  EXPECT_FALSE(overrides->IsTrialNameOverridden(""));
}

TEST_F(RuntimeFieldTrialOverridesTest, AppliedGenerationIdWriteOnce) {
  RuntimeFieldTrialInfo info("GenTrial", "GroupA", FieldTrialParams(), nullptr);
  EXPECT_EQ(info.applied_generation_id(), 0u);
  EXPECT_CHECK_DEATH(info.set_applied_generation_id(0u));
  info.set_applied_generation_id(3u);
  EXPECT_EQ(info.applied_generation_id(), 3u);
  EXPECT_CHECK_DEATH(info.set_applied_generation_id(4u));
}

namespace {

class RunCallbackThread final : public SimpleThread {
 public:
  explicit RunCallbackThread(OnceClosure callback)
      : SimpleThread("RunCallbackThread"), callback_(std::move(callback)) {}
  RunCallbackThread(const RunCallbackThread&) = delete;
  RunCallbackThread& operator=(const RunCallbackThread&) = delete;

 private:
  void Run() override { std::move(callback_).Run(); }

  OnceClosure callback_;
};

void RunOnBackgroundThread(OnceClosure callback) {
  RunCallbackThread thread(std::move(callback));
  thread.Start();
  thread.Join();
}

}  // namespace

TEST_F(RuntimeFieldTrialOverridesDeathTest, OffSequenceAccessCheckFails) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Trial", "Group", base::FieldTrialParams(), nullptr),
      ""));

  EXPECT_CHECK_DEATH_WITH(
      {
        RunOnBackgroundThread(BindLambdaForTesting(
            [&] { (void)overrides->GetRuntimeOverrides(); }));
      },
      "CalledOnValidSequence");
  EXPECT_CHECK_DEATH_WITH(
      {
        RunOnBackgroundThread(BindLambdaForTesting(
            [&] { (void)overrides->GetRuntimeOverride("Trial"); }));
      },
      "CalledOnValidSequence");
  EXPECT_CHECK_DEATH_WITH(
      {
        RunOnBackgroundThread(BindLambdaForTesting(
            [&] { (void)overrides->IsRuntimeOverrideActive("Trial"); }));
      },
      "CalledOnValidSequence");
  EXPECT_CHECK_DEATH_WITH(
      {
        RunOnBackgroundThread(BindLambdaForTesting(
            [&] { (void)overrides->IsTrialNameOverridden("Trial"); }));
      },
      "CalledOnValidSequence");
  EXPECT_CHECK_DEATH_WITH(
      {
        RunOnBackgroundThread(BindLambdaForTesting([&] {
          overrides->ApplyRuntimeOverride(
              pass_key,
              std::make_unique<base::RuntimeFieldTrialInfo>(
                  "OtherTrial", "OtherGroup", base::FieldTrialParams(),
                  nullptr),
              "");
        }));
      },
      "CalledOnValidSequence");
}

TEST_F(RuntimeFieldTrialOverridesDeathTest, InfoOffSequenceAccessCheckFails) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();

  EXPECT_TRUE(overrides->ApplyRuntimeOverride(
      pass_key,
      std::make_unique<base::RuntimeFieldTrialInfo>(
          "Trial", "Group", base::FieldTrialParams(), nullptr),
      ""));
  RuntimeFieldTrialInfo* override_info = overrides->GetRuntimeOverride("Trial");
  ASSERT_NE(override_info, nullptr);

  EXPECT_CHECK_DEATH_WITH(
      {
        RunOnBackgroundThread(
            BindLambdaForTesting([&] { override_info->Activate(); }));
      },
      "CalledOnValidSequence");
  EXPECT_CHECK_DEATH_WITH(
      {
        RunOnBackgroundThread(
            BindLambdaForTesting([&] { (void)override_info->is_active(); }));
      },
      "CalledOnValidSequence");
  EXPECT_CHECK_DEATH_WITH(
      {
        RunOnBackgroundThread(
            BindLambdaForTesting([&] { (void)override_info->trial_name(); }));
      },
      "CalledOnValidSequence");
  EXPECT_CHECK_DEATH_WITH(
      {
        RunOnBackgroundThread(BindLambdaForTesting(
            [&] { (void)override_info->applied_generation_id(); }));
      },
      "CalledOnValidSequence");
  EXPECT_CHECK_DEATH_WITH(
      {
        RunOnBackgroundThread(BindLambdaForTesting(
            [&] { override_info->set_applied_generation_id(1u); }));
      },
      "CalledOnValidSequence");

  // Also verify unregistered RuntimeFieldTrialInfo::Activate() and destructor
  // check sequence.
  RuntimeFieldTrialInfo unregistered_info("UnregisteredTrial",
                                          "UnregisteredGroup",
                                          base::FieldTrialParams(), nullptr);
  EXPECT_CHECK_DEATH_WITH(
      {
        RunOnBackgroundThread(
            BindLambdaForTesting([&] { unregistered_info.Activate(); }));
      },
      "CalledOnValidSequence");
  EXPECT_CHECK_DEATH_WITH(
      {
        auto heap_info = std::make_unique<RuntimeFieldTrialInfo>(
            "HeapTrial", "HeapGroup", base::FieldTrialParams(), nullptr);
        RunOnBackgroundThread(BindLambdaForTesting([&] { heap_info.reset(); }));
      },
      "CalledOnValidSequence");
}

TEST_F(RuntimeFieldTrialOverridesTest,
       ScopedBatchCoalescesOverridesAndActivations) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  MockObserver observer;
  overrides->AddObserver(&observer);

  EXPECT_FALSE(overrides->IsApplyingOverrides());
  {
    auto batch = overrides->CreateOverrideBatchForTesting();
    EXPECT_TRUE(overrides->IsApplyingOverrides());

    EXPECT_TRUE(overrides->ApplyRuntimeOverrideForTesting(
        MakeRuntimeOverride("BatchTrial1", "Group1")));
    EXPECT_TRUE(overrides->ApplyRuntimeOverrideForTesting(
        MakeRuntimeOverride("BatchTrial2", "Group2")));
    EXPECT_EQ(observer.call_count, 2);
    // Deferred until `batch` exits.
    EXPECT_EQ(observer.applied_batch_count, 0);

    // Activating an override inside the open batch stays coalesced.
    overrides->GetRuntimeOverride("BatchTrial1")->Activate();
    EXPECT_EQ(observer.activated_call_count, 1);
    EXPECT_EQ(observer.applied_batch_count, 0);
  }
  EXPECT_FALSE(overrides->IsApplyingOverrides());
  EXPECT_EQ(observer.applied_batch_count, 1);

  // An empty batch scope does not fire `OnRuntimeFieldTrialOverridesApplied()`.
  {
    auto empty_batch = overrides->CreateOverrideBatchForTesting();
    EXPECT_TRUE(overrides->IsApplyingOverrides());
  }
  EXPECT_FALSE(overrides->IsApplyingOverrides());
  EXPECT_EQ(observer.applied_batch_count, 1);

  // An activation-only batch scope fires
  // `OnRuntimeFieldTrialOverridesApplied()` once on exit even without an
  // `ApplyRuntimeOverride()` call.
  {
    auto activation_batch = overrides->CreateOverrideBatchForTesting();
    overrides->GetRuntimeOverride("BatchTrial2")->Activate();
    EXPECT_EQ(observer.activated_call_count, 2);
    EXPECT_EQ(observer.applied_batch_count, 1);
  }
  EXPECT_EQ(observer.applied_batch_count, 2);

  overrides->RemoveObserver(&observer);
}

TEST_F(RuntimeFieldTrialOverridesTest, UnbatchedApplyNotifiesOverridesApplied) {
  class StateCheckingObserver : public RuntimeFieldTrialOverrides::Observer {
   public:
    void OnRuntimeFieldTrialOverride(
        const RuntimeFieldTrialInfo& override_info,
        std::string_view previous_override_trial_name) override {
      override_states_.push_back(
          RuntimeFieldTrialOverrides::GetInstance()->IsApplyingOverrides());
    }

    void OnRuntimeFieldTrialOverrideActivated(
        const RuntimeFieldTrialInfo& override_info) override {
      activated_states_.push_back(
          RuntimeFieldTrialOverrides::GetInstance()->IsApplyingOverrides());
    }

    void OnRuntimeFieldTrialOverridesApplied() override {
      applied_states_.push_back(
          RuntimeFieldTrialOverrides::GetInstance()->IsApplyingOverrides());
    }

    std::vector<bool> override_states_;
    std::vector<bool> activated_states_;
    std::vector<bool> applied_states_;
  };

  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  StateCheckingObserver observer;
  overrides->AddObserver(&observer);

  auto active_override = MakeRuntimeOverride("UnbatchedTrial", "Group1");
  active_override->Activate();
  EXPECT_TRUE(
      overrides->ApplyRuntimeOverrideForTesting(std::move(active_override)));
  EXPECT_THAT(observer.override_states_, testing::ElementsAre(true));
  EXPECT_THAT(observer.activated_states_, testing::ElementsAre(true));
  EXPECT_THAT(observer.applied_states_, testing::ElementsAre(false));
  EXPECT_FALSE(overrides->IsApplyingOverrides());

  // Standalone activation outside a batch does not set
  // `IsApplyingOverrides()` or trigger
  // `OnRuntimeFieldTrialOverridesApplied()`.
  ASSERT_TRUE(overrides->ApplyRuntimeOverrideForTesting(
      MakeRuntimeOverride("StandaloneTrial", "Group2")));
  EXPECT_EQ(observer.applied_states_.size(), 2u);
  overrides->GetRuntimeOverride("StandaloneTrial")->Activate();
  EXPECT_THAT(observer.activated_states_, testing::ElementsAre(true, false));
  EXPECT_EQ(observer.applied_states_.size(), 2u);

  // Rejected calls (missing previous override or name collision) do not fire
  // `OnRuntimeFieldTrialOverridesApplied()` either unbatched or in a batch.
  EXPECT_FALSE(overrides->ApplyRuntimeOverrideForTesting(
      MakeRuntimeOverride("Rejected1", "Group"), "MissingPrevious"));
  EXPECT_FALSE(overrides->ApplyRuntimeOverrideForTesting(
      MakeRuntimeOverride("UnbatchedTrial", "Collision")));
  {
    auto batch = overrides->CreateOverrideBatchForTesting();
    EXPECT_FALSE(overrides->ApplyRuntimeOverrideForTesting(
        MakeRuntimeOverride("Rejected2", "Group"), "MissingPrevious"));
    EXPECT_FALSE(overrides->ApplyRuntimeOverrideForTesting(
        MakeRuntimeOverride("UnbatchedTrial", "Collision")));
  }
  EXPECT_EQ(observer.applied_states_.size(), 2u);

  overrides->RemoveObserver(&observer);
}

TEST_F(RuntimeFieldTrialOverridesDeathTest, NestedOverrideBatchIsNotAllowed) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  auto outer_batch = overrides->CreateOverrideBatchForTesting();
  EXPECT_CHECK_DEATH(
      { auto inner_batch = overrides->CreateOverrideBatchForTesting(); });
}

TEST_F(RuntimeFieldTrialOverridesDeathTest,
       CreateOverrideBatchFromObserverIsNotAllowed) {
  class BatchOpeningObserver : public RuntimeFieldTrialOverrides::Observer {
   public:
    void OnRuntimeFieldTrialOverride(
        const RuntimeFieldTrialInfo& override_info,
        std::string_view previous_override_trial_name) override {
      auto batch = RuntimeFieldTrialOverrides::GetInstance()
                       ->CreateOverrideBatchForTesting();
    }
  };

  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  BatchOpeningObserver observer;
  overrides->AddObserver(&observer);

  EXPECT_CHECK_DEATH_WITH(overrides->ApplyRuntimeOverrideForTesting(
                              MakeRuntimeOverride("Trial", "Group")),
                          "!is_notifying_observers_");

  overrides->RemoveObserver(&observer);
}

TEST_F(RuntimeFieldTrialOverridesTest,
       ApplyRuntimeOverridesForChildProcess_CumulativeEvictionAndActivation) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
  MockObserver observer;
  overrides->AddObserver(&observer);

  FieldTrial* startup_a = FieldTrialList::CreateFieldTrial("StartupA", "G0");

  // Gen 1: install TrialA (inactive) and TrialB (active).
  std::vector<std::unique_ptr<RuntimeFieldTrialInfo>> gen1;
  gen1.push_back(MakeRuntimeOverride("TrialA", "GroupA1", {}, startup_a));
  auto trial_b = MakeRuntimeOverride("TrialB", "GroupB1");
  trial_b->Activate();
  gen1.push_back(std::move(trial_b));
  overrides->ApplyRuntimeOverridesForChildProcessForTesting(
      gen1, flat_set<std::string_view>{"TrialA", "TrialB"});
  EXPECT_EQ(observer.call_count, 2);
  EXPECT_EQ(observer.activated_call_count, 1);
  EXPECT_EQ(observer.applied_batch_count, 1);

  // Gen 2: pure eviction of TrialB + in-place activation of unchanged TrialA.
  RuntimeFieldTrialInfo* existing_a = overrides->GetRuntimeOverride("TrialA");
  ASSERT_NE(existing_a, nullptr);
  std::vector<RuntimeFieldTrialInfo*> to_activate = {existing_a};
  overrides->ApplyRuntimeOverridesForChildProcessForTesting(
      {}, flat_set<std::string_view>{"TrialA"}, to_activate);
  EXPECT_EQ(overrides->GetRuntimeOverride("TrialB"), nullptr);
  EXPECT_TRUE(overrides->IsRuntimeOverrideActive("TrialA"));
  EXPECT_EQ(observer.call_count, 2);
  EXPECT_EQ(observer.activated_call_count, 2);
  EXPECT_EQ(observer.applied_batch_count, 2);

  // Re-activating an already-active kept entry does not fire a spurious batch
  // notification.
  overrides->ApplyRuntimeOverridesForChildProcessForTesting(
      {}, flat_set<std::string_view>{"TrialA"}, to_activate);
  EXPECT_EQ(observer.applied_batch_count, 2);

  // Gen 3: pure eviction of TrialA (empty overrides, empty activations) still
  // fires OnRuntimeFieldTrialOverridesApplied() so observers rebuild state.
  overrides->ApplyRuntimeOverridesForChildProcessForTesting({}, {});
  EXPECT_TRUE(overrides->GetRuntimeOverrides().empty());
  EXPECT_EQ(observer.applied_batch_count, 3);

  // Gen 4: no-op empty snapshot fires nothing.
  overrides->ApplyRuntimeOverridesForChildProcessForTesting({}, {});
  EXPECT_EQ(observer.applied_batch_count, 3);

  overrides->RemoveObserver(&observer);
}

TEST_F(RuntimeFieldTrialOverridesTest,
       ApplyRuntimeOverridesForChildProcess_RetiredNameReuseLineage) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();

  FieldTrial* startup_a = FieldTrialList::CreateFieldTrial("StartupA", "G0");
  FieldTrial* startup_b = FieldTrialList::CreateFieldTrial("StartupB", "G0");

  // Gen 1: `KillX` overrides `StartupA`; `KillZ` overrides `StartupB`.
  std::vector<std::unique_ptr<RuntimeFieldTrialInfo>> gen1;
  gen1.push_back(MakeRuntimeOverride("KillX", "G1", {}, startup_a));
  gen1.push_back(MakeRuntimeOverride("KillZ", "G1", {}, startup_b));
  overrides->ApplyRuntimeOverridesForChildProcessForTesting(
      gen1, flat_set<std::string_view>{"KillX", "KillZ"});

  class LineageObserver : public RuntimeFieldTrialOverrides::Observer {
   public:
    void OnRuntimeFieldTrialOverride(
        const RuntimeFieldTrialInfo& info,
        std::string_view previous_override_trial_name) override {
      events_.push_back("override:" + info.trial_name() + "<-" +
                        std::string(previous_override_trial_name));
    }
    void OnRuntimeFieldTrialOverrideActivated(
        const RuntimeFieldTrialInfo& info) override {
      events_.push_back("activate:" + info.trial_name());
    }
    std::vector<std::string> events_;
  } observer;
  overrides->AddObserver(&observer);

  // Jump straight to Gen 3 where `KillY` replaced `KillX` on `StartupA` and
  // retired name `KillX` was reused (and pre-activated) to replace `KillZ` on
  // `StartupB`.
  auto reused = MakeRuntimeOverride("KillX", "G3", {}, startup_b);
  reused->Activate();
  std::vector<std::unique_ptr<RuntimeFieldTrialInfo>> gen3;
  gen3.push_back(std::move(reused));
  gen3.push_back(MakeRuntimeOverride("KillY", "G3", {}, startup_a));
  overrides->ApplyRuntimeOverridesForChildProcessForTesting(
      gen3, flat_set<std::string_view>{"KillX", "KillY"});
  overrides->RemoveObserver(&observer);

  EXPECT_THAT(observer.events_,
              testing::ElementsAre("override:KillX<-KillZ",
                                   "override:KillY<-KillX", "activate:KillX"));
}

TEST_F(RuntimeFieldTrialOverridesTest,
       ApplyRuntimeOverridesForChildProcess_StandaloneReplacementLineage) {
  auto* overrides = RuntimeFieldTrialOverrides::GetInstance();

  std::vector<std::unique_ptr<RuntimeFieldTrialInfo>> gen1;
  gen1.push_back(MakeRuntimeOverride("StandaloneA", "G1"));
  overrides->ApplyRuntimeOverridesForChildProcessForTesting(
      gen1, flat_set<std::string_view>{"StandaloneA"});

  class LineageObserver : public RuntimeFieldTrialOverrides::Observer {
   public:
    // RuntimeFieldTrialOverrides::Observer:
    void OnRuntimeFieldTrialOverride(
        const RuntimeFieldTrialInfo& info,
        std::string_view previous_override_trial_name) override {
      events_.push_back("override:" + info.trial_name() + "<-" +
                        std::string(previous_override_trial_name));
    }
    void OnRuntimeFieldTrialOverridesApplied() override { ++applied_batches_; }
    std::vector<std::string> events_;
    int applied_batches_ = 0;
  } observer;
  overrides->AddObserver(&observer);

  // Same-name standalone replacement preserves `previous_override_trial_name`.
  std::vector<std::unique_ptr<RuntimeFieldTrialInfo>> gen2;
  gen2.push_back(MakeRuntimeOverride("StandaloneA", "G2"));
  overrides->ApplyRuntimeOverridesForChildProcessForTesting(
      gen2, flat_set<std::string_view>{"StandaloneA"});

  // Cross-name standalone replacement passes an empty previous name while
  // evicting `StandaloneA` and still notifying
  // `OnRuntimeFieldTrialOverridesApplied()`.
  std::vector<std::unique_ptr<RuntimeFieldTrialInfo>> gen3;
  gen3.push_back(MakeRuntimeOverride("StandaloneB", "G3"));
  overrides->ApplyRuntimeOverridesForChildProcessForTesting(
      gen3, flat_set<std::string_view>{"StandaloneB"});
  overrides->RemoveObserver(&observer);

  EXPECT_EQ(overrides->GetRuntimeOverride("StandaloneA"), nullptr);
  ASSERT_NE(overrides->GetRuntimeOverride("StandaloneB"), nullptr);
  EXPECT_EQ(overrides->GetRuntimeOverride("StandaloneB")->group_name(), "G3");
  EXPECT_THAT(observer.events_,
              testing::ElementsAre("override:StandaloneA<-StandaloneA",
                                   "override:StandaloneB<-"));
  EXPECT_EQ(observer.applied_batches_, 2);
}

BASE_RUNTIME_MUTABLE_FEATURE(kRuntimeOverrideEvictionCheckFeature,
                             FEATURE_DISABLED_BY_DEFAULT);

TEST_F(RuntimeFieldTrialOverridesDeathTest,
       ApplyRuntimeOverride_ChecksNoDanglingFeatureRef) {
  EXPECT_CHECK_DEATH_WITH(
      {
        auto feature_list = std::make_unique<FeatureList>();
        feature_list->EnableRuntimeMutability(
            kRuntimeOverrideEvictionCheckFeature, DoNothing());
        test::ScopedFeatureList scoped_feature_list;
        scoped_feature_list.InitWithFeatureList(std::move(feature_list));
        ScopedClosureRunner reset_overrides(BindOnce([]() {
          RuntimeFieldTrialOverrides::GetInstance()->ResetForTesting();
        }));

        auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
        auto info = MakeRuntimeOverride("BoundTrial", "Enabled");
        test::ScopedFeatureList::UpdateRuntimeMutableFeatureStateForTesting(
            info.get(), kRuntimeOverrideEvictionCheckFeature.name,
            FeatureList::OVERRIDE_ENABLE_FEATURE);
        ASSERT_TRUE(overrides->ApplyRuntimeOverrideForTesting(std::move(info)));

        // Replacing `BoundTrial` while `kRuntimeOverrideEvictionCheckFeature`
        // still points to it must crash via `CHECK` rather than leaving a
        // dangling ref.
        overrides->ApplyRuntimeOverrideForTesting(
            MakeRuntimeOverride("BoundTrial", "Disabled"), "BoundTrial");
      },
      "Cannot evict RuntimeFieldTrialInfo");
}

TEST_F(RuntimeFieldTrialOverridesDeathTest,
       ApplyRuntimeOverridesForChildProcess_ChecksNoDanglingFeatureRef) {
  EXPECT_CHECK_DEATH_WITH(
      {
        auto feature_list = std::make_unique<FeatureList>();
        feature_list->EnableRuntimeMutability(
            kRuntimeOverrideEvictionCheckFeature, DoNothing());
        test::ScopedFeatureList scoped_feature_list;
        scoped_feature_list.InitWithFeatureList(std::move(feature_list));
        ScopedClosureRunner reset_overrides(BindOnce([]() {
          RuntimeFieldTrialOverrides::GetInstance()->ResetForTesting();
        }));

        auto info = MakeRuntimeOverride("BoundTrial", "Enabled");
        test::ScopedFeatureList::UpdateRuntimeMutableFeatureStateForTesting(
            info.get(), kRuntimeOverrideEvictionCheckFeature.name,
            FeatureList::OVERRIDE_ENABLE_FEATURE);
        std::vector<std::unique_ptr<RuntimeFieldTrialInfo>> gen1;
        gen1.push_back(std::move(info));
        auto* overrides = RuntimeFieldTrialOverrides::GetInstance();
        overrides->ApplyRuntimeOverridesForChildProcessForTesting(
            gen1, flat_set<std::string_view>{"BoundTrial"});

        // Evicting `BoundTrial` while `kRuntimeOverrideEvictionCheckFeature`
        // still points to it must crash via `CHECK` rather than leaving a
        // dangling ref.
        overrides->ApplyRuntimeOverridesForChildProcessForTesting({}, {});
      },
      "Cannot evict RuntimeFieldTrialInfo");
}

}  // namespace base

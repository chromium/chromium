// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/debug/field_trials_handler_base.h"

#include <memory>
#include <optional>
#include <string>

#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/prefs/testing_pref_service.h"
#include "components/variations/field_trial_internals_utils.h"
#include "components/variations/hashing.h"
#include "components/variations/pref_names.h"
#include "components/variations/service/test_variations_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace metrics {
namespace {

class RecordingDelegate : public FieldTrialsHandlerBase::Delegate {
 public:
  void ResolvePageCallback(const base::ValueView callback_id,
                           const base::ValueView response) override {
    last_response_ = response.ToValue();
    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

  void WaitForCallback() {
    if (last_response_.has_value()) {
      return;
    }
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  const std::optional<base::Value>& last_response() const {
    return last_response_;
  }

 private:
  std::optional<base::Value> last_response_;
  base::OnceClosure quit_closure_;
};

class FieldTrialsHandlerBaseTest : public testing::Test {
 protected:
  FieldTrialsHandlerBaseTest() {
    variations::TestVariationsService::RegisterPrefs(prefs_.registry());
    metrics_state_manager_ = metrics::MetricsStateManager::Create(
        &prefs_, &enabled_state_provider_, std::wstring(), base::FilePath());
    variations_service_ = std::make_unique<variations::TestVariationsService>(
        &prefs_, metrics_state_manager_.get());
  }

  std::unique_ptr<FieldTrialsHandlerBase> CreateHandler(bool can_modify) {
    return std::make_unique<FieldTrialsHandlerBase>(
        &delegate_, variations_service_.get(), &prefs_, /*show_names=*/true,
        can_modify);
  }

  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple prefs_;
  metrics::TestEnabledStateProvider enabled_state_provider_{false, false};
  std::unique_ptr<metrics::MetricsStateManager> metrics_state_manager_;
  RecordingDelegate delegate_;
  std::unique_ptr<variations::TestVariationsService> variations_service_;
};

TEST_F(FieldTrialsHandlerBaseTest, ReadOnlyFetchStateDoesNotModifyLocalState) {
  auto handler = CreateHandler(/*can_modify=*/false);

  // Pre-populate forced trial prefs in Local State as if another user/owner
  // had configured them.
  const base::Time initial_expiration = base::Time::Now() + base::Days(1);
  prefs_.SetString(variations::prefs::kVariationsForcedFieldTrials,
                   "ExistingTrial/ExistingGroup/");
  prefs_.SetTime(variations::prefs::kVariationsForcedTrialExpiration,
                 initial_expiration);
  prefs_.SetInteger(variations::prefs::kVariationsForcedTrialStarts, 1);

  handler->HandleFetchState(base::Value("fetch-1"));
  delegate_.WaitForCallback();

  ASSERT_TRUE(delegate_.last_response().has_value());
  ASSERT_TRUE(delegate_.last_response()->is_dict());
  const base::DictValue& dict = delegate_.last_response()->GetDict();
  EXPECT_EQ(dict.FindBool("restartRequired"), std::optional<bool>(false));

  // Local State must remain untouched by a read-only fetch.
  EXPECT_EQ(prefs_.GetString(variations::prefs::kVariationsForcedFieldTrials),
            "ExistingTrial/ExistingGroup/");
  EXPECT_EQ(prefs_.GetTime(variations::prefs::kVariationsForcedTrialExpiration),
            initial_expiration);
  EXPECT_EQ(prefs_.GetInteger(variations::prefs::kVariationsForcedTrialStarts),
            1);
}

TEST_F(FieldTrialsHandlerBaseTest,
       ReadOnlySetEnrollStateBeforeFetchIsRejected) {
  auto handler = CreateHandler(/*can_modify=*/false);
  handler->HandleSetEnrollState(base::Value("set-1"),
                                variations::HashNameAsHexString("Trial"),
                                variations::HashNameAsHexString("Group"),
                                /*enabled=*/true);
  delegate_.WaitForCallback();

  ASSERT_TRUE(delegate_.last_response().has_value());
  EXPECT_EQ(delegate_.last_response()->GetIfBool(), std::optional<bool>(false));
  EXPECT_TRUE(prefs_.GetString(variations::prefs::kVariationsForcedFieldTrials)
                  .empty());
}

TEST_F(FieldTrialsHandlerBaseTest, ModifiableFetchStateRefreshesLocalState) {
  auto handler = CreateHandler(/*can_modify=*/true);
  // Pre-populate an expired forced-trial pref; a modifiable fetch should clear
  // the expired expiration pref via RefreshAndGetFieldTrialOverrides().
  prefs_.SetTime(variations::prefs::kVariationsForcedTrialExpiration,
                 base::Time::Now() - base::Days(1));

  handler->HandleFetchState(base::Value("fetch-1"));
  delegate_.WaitForCallback();

  ASSERT_TRUE(delegate_.last_response().has_value());
  ASSERT_TRUE(delegate_.last_response()->is_dict());
  EXPECT_TRUE(
      prefs_.GetTime(variations::prefs::kVariationsForcedTrialExpiration)
          .is_null());
}

}  // namespace
}  // namespace metrics

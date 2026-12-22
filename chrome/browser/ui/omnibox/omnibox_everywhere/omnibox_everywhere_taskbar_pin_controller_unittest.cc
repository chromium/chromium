// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_taskbar_pin_controller.h"

#include <memory>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/mock_callback.h"
#include "base/test/test_future.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_prefs.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace omnibox_everywhere {
namespace {

using base::test::RunOnceCallback;
using testing::StrictMock;

using Controller = OmniboxEverywhereTaskbarPinController;

class FakeDelegate : public Controller::Delegate {
 public:
  void SetTaskbarPinModalOpen(bool open) override { modal_open_ = open; }

  void OnTaskbarPinSucceeded() override {
    modal_open_ = false;
    ++succeeded_count_;
  }

  bool modal_open() const { return modal_open_; }
  int succeeded_count() const { return succeeded_count_; }

 private:
  bool modal_open_ = false;
  int succeeded_count_ = 0;
};

class OmniboxEverywhereTaskbarPinControllerTest : public testing::Test {
 public:
  OmniboxEverywhereTaskbarPinControllerTest() {
    prefs::RegisterLocalStatePrefs(local_state_.registry());
    // Default to persistent mode regardless of host OS.
    local_state_.SetBoolean(prefs::kOmniboxEverywhereEphemeralModel, false);
    CreateController();
  }

 protected:
  void CreateController() {
    state_subscription_ = {};
    controller_ = std::make_unique<Controller>(
        local_state_, should_offer_.Get(), pin_.Get(), &delegate_);
    state_subscription_ =
        controller_->RegisterStateChangedCallback(state_changed_.Get());
  }

  void CompleteQueries(int count) {
    for (int i = 0; i < count; ++i) {
      controller_->OnQueryCompleted();
    }
  }

  // Runs an eligibility check that the OS answers synchronously with `true`.
  void CheckEligibilityAndExpectOffer() {
    EXPECT_CALL(should_offer_, Run).WillOnce(RunOnceCallback<0>(true));
    EXPECT_CALL(state_changed_, Run(TaskbarPinNudgeState::kOffer));
    controller_->MaybeCheckEligibility();
    testing::Mock::VerifyAndClearExpectations(&should_offer_);
    testing::Mock::VerifyAndClearExpectations(&state_changed_);
    ASSERT_EQ(TaskbarPinNudgeState::kOffer, controller_->state());
  }

  void ReachOfferState() {
    CompleteQueries(Controller::kInitialQueryThreshold);
    CheckEligibilityAndExpectOffer();
  }

  // Clicks "Pin" and hands the pending OS confirmation to `pin_result`.
  void ClickPin(base::OnceCallback<void(bool)>* pin_result,
                base::test::TestFuture<bool>* caller_result) {
    EXPECT_CALL(pin_, Run).WillOnce(MoveArg<0>(pin_result));
    EXPECT_CALL(state_changed_, Run(TaskbarPinNudgeState::kHidden));
    controller_->OnPinClicked(caller_result->GetCallback());
    testing::Mock::VerifyAndClearExpectations(&pin_);
    testing::Mock::VerifyAndClearExpectations(&state_changed_);
    ASSERT_EQ(TaskbarPinNudgeState::kHidden, controller_->state());
  }

  int GetQueryCount() const {
    return local_state_.GetInteger(prefs::kTaskbarPinNudgeQueryCount);
  }

  int GetIgnoreCount() const {
    return local_state_.GetInteger(prefs::kTaskbarPinNudgeIgnoreCount);
  }

  TestingPrefServiceSimple local_state_;
  FakeDelegate delegate_;
  StrictMock<base::MockRepeatingCallback<void(base::OnceCallback<void(bool)>)>>
      should_offer_;
  StrictMock<base::MockRepeatingCallback<void(base::OnceCallback<void(bool)>)>>
      pin_;
  StrictMock<base::MockRepeatingCallback<void(TaskbarPinNudgeState)>>
      state_changed_;
  std::unique_ptr<Controller> controller_;
  base::CallbackListSubscription state_subscription_;
};

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       OffersOnceInitialQueryThresholdIsReached) {
  EXPECT_EQ(TaskbarPinNudgeState::kHidden, controller_->state());

  // Below the threshold the OS is not consulted.
  CompleteQueries(Controller::kInitialQueryThreshold - 1);
  controller_->MaybeCheckEligibility();
  EXPECT_EQ(TaskbarPinNudgeState::kHidden, controller_->state());

  CompleteQueries(1);
  EXPECT_EQ(Controller::kInitialQueryThreshold, GetQueryCount());
  CheckEligibilityAndExpectOffer();
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       QueriesStopCountingAtThresholdAndDoNotCheckEligibility) {
  CompleteQueries(Controller::kInitialQueryThreshold + 3);

  EXPECT_EQ(Controller::kInitialQueryThreshold, GetQueryCount());
  EXPECT_EQ(TaskbarPinNudgeState::kHidden, controller_->state());
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       SkipsQueriesAndNudgeInEphemeralMode) {
  local_state_.SetBoolean(prefs::kOmniboxEverywhereEphemeralModel, true);

  CompleteQueries(Controller::kInitialQueryThreshold);
  controller_->MaybeCheckEligibility();

  EXPECT_EQ(0, GetQueryCount());
  EXPECT_EQ(TaskbarPinNudgeState::kHidden, controller_->state());
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       OsIneligibleSuppressesForChromeSessionWithoutPersistingDismissed) {
  CompleteQueries(Controller::kInitialQueryThreshold);

  EXPECT_CALL(should_offer_, Run).WillOnce(RunOnceCallback<0>(false));
  controller_->MaybeCheckEligibility();
  testing::Mock::VerifyAndClearExpectations(&should_offer_);
  EXPECT_EQ(TaskbarPinNudgeState::kHidden, controller_->state());
  EXPECT_FALSE(local_state_.GetBoolean(prefs::kTaskbarPinNudgeDismissed));

  // Later sessions in the same Chrome session do not ask the OS again.
  controller_->EndSession();
  controller_->MaybeCheckEligibility();
  EXPECT_EQ(TaskbarPinNudgeState::kHidden, controller_->state());

  // A new Chrome session (new controller) can re-evaluate eligibility.
  CreateController();
  CheckEligibilityAndExpectOffer();
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       OsIsAskedAgainOnceNudgeBecomesDueAgain) {
  CompleteQueries(Controller::kInitialQueryThreshold);

  EXPECT_CALL(should_offer_, Run).WillOnce(RunOnceCallback<0>(false));
  controller_->MaybeCheckEligibility();
  testing::Mock::VerifyAndClearExpectations(&should_offer_);

  // The preferences are reset, so the nudge is no longer due.
  prefs::ResetLocalStatePrefs(&local_state_);
  local_state_.SetBoolean(prefs::kOmniboxEverywhereEphemeralModel, false);
  controller_->MaybeCheckEligibility();

  CompleteQueries(Controller::kInitialQueryThreshold);
  CheckEligibilityAndExpectOffer();
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       EndSessionHidesUnseenOfferWithoutCountingIgnore) {
  ReachOfferState();

  // E.g. FRE was blocking or the widget stayed in its resting state, so no
  // impression was recorded.
  EXPECT_CALL(state_changed_, Run(TaskbarPinNudgeState::kHidden));
  controller_->EndSession();
  testing::Mock::VerifyAndClearExpectations(&state_changed_);
  EXPECT_EQ(0, GetIgnoreCount());

  // The next session asks the OS again before offering.
  CheckEligibilityAndExpectOffer();
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       EndSessionCancelsInFlightEligibilityCheck) {
  CompleteQueries(Controller::kInitialQueryThreshold);

  base::OnceCallback<void(bool)> pending_result;
  EXPECT_CALL(should_offer_, Run).WillOnce(MoveArg<0>(&pending_result));
  controller_->MaybeCheckEligibility();
  testing::Mock::VerifyAndClearExpectations(&should_offer_);
  ASSERT_TRUE(pending_result);

  // A second request while the first is in flight does not ask again.
  controller_->MaybeCheckEligibility();

  controller_->EndSession();
  std::move(pending_result).Run(true);
  EXPECT_EQ(TaskbarPinNudgeState::kHidden, controller_->state());

  // The late result was dropped rather than cached.
  CheckEligibilityAndExpectOffer();
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       IgnoredOfferIsRepromptedOnceAfterCooldown) {
  ReachOfferState();

  // First impression ignored on session end (e.g. demote/minimize/close).
  EXPECT_TRUE(controller_->RecordImpression());
  EXPECT_CALL(state_changed_, Run(TaskbarPinNudgeState::kHidden));
  controller_->EndSession();
  testing::Mock::VerifyAndClearExpectations(&state_changed_);
  EXPECT_EQ(1, GetIgnoreCount());
  EXPECT_EQ(0, GetQueryCount());
  EXPECT_FALSE(local_state_.GetBoolean(prefs::kTaskbarPinNudgeDismissed));

  // Still in cooldown one query short of it.
  CompleteQueries(Controller::kRepromptQueryCooldown - 1);
  controller_->MaybeCheckEligibility();
  EXPECT_EQ(TaskbarPinNudgeState::kHidden, controller_->state());

  CompleteQueries(1);
  EXPECT_EQ(Controller::kRepromptQueryCooldown, GetQueryCount());
  CheckEligibilityAndExpectOffer();

  // Ignoring the re-prompt retires the nudge.
  EXPECT_TRUE(controller_->RecordImpression());
  EXPECT_CALL(state_changed_, Run(TaskbarPinNudgeState::kHidden));
  controller_->EndSession();
  testing::Mock::VerifyAndClearExpectations(&state_changed_);
  EXPECT_EQ(Controller::kMaxIgnoreCount, GetIgnoreCount());

  CompleteQueries(2 * Controller::kRepromptQueryCooldown);
  controller_->MaybeCheckEligibility();
  EXPECT_EQ(0, GetQueryCount());
  EXPECT_EQ(TaskbarPinNudgeState::kHidden, controller_->state());
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       QuerySubmittedWhileSeenOfferIsShowingCountsAsIgnore) {
  ReachOfferState();
  EXPECT_TRUE(controller_->RecordImpression());

  EXPECT_CALL(state_changed_, Run(TaskbarPinNudgeState::kHidden));
  CompleteQueries(1);
  testing::Mock::VerifyAndClearExpectations(&state_changed_);
  EXPECT_EQ(1, GetIgnoreCount());
  // The ignoring query does not count toward the cooldown.
  EXPECT_EQ(0, GetQueryCount());
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       RecordImpressionWithoutOfferIsNotRecorded) {
  EXPECT_FALSE(controller_->RecordImpression());

  controller_->EndSession();
  EXPECT_EQ(0, GetIgnoreCount());
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       DismissFromOfferNeverOffersAgain) {
  ReachOfferState();

  EXPECT_CALL(state_changed_, Run(TaskbarPinNudgeState::kHidden));
  controller_->OnDismissClicked();
  testing::Mock::VerifyAndClearExpectations(&state_changed_);
  EXPECT_TRUE(local_state_.GetBoolean(prefs::kTaskbarPinNudgeDismissed));

  CompleteQueries(2 * Controller::kRepromptQueryCooldown);
  controller_->MaybeCheckEligibility();
  EXPECT_EQ(TaskbarPinNudgeState::kHidden, controller_->state());
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       PinClickWithoutOfferReturnsFalse) {
  base::test::TestFuture<bool> result;
  controller_->OnPinClicked(result.GetCallback());
  EXPECT_FALSE(result.Take());
  EXPECT_FALSE(delegate_.modal_open());
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       PinSuccessNotifiesDelegateAndResolvesCallbackTrue) {
  ReachOfferState();
  EXPECT_TRUE(controller_->RecordImpression());

  base::OnceCallback<void(bool)> pin_result;
  base::test::TestFuture<bool> caller_result;
  ClickPin(&pin_result, &caller_result);
  EXPECT_TRUE(delegate_.modal_open());
  EXPECT_TRUE(local_state_.GetBoolean(prefs::kTaskbarPinNudgeDismissed));

  // Duplicate click while pending returns false without starting a second flow.
  base::test::TestFuture<bool> duplicate_result;
  controller_->OnPinClicked(duplicate_result.GetCallback());
  EXPECT_FALSE(duplicate_result.Take());

  std::move(pin_result).Run(true);
  EXPECT_TRUE(caller_result.Take());
  EXPECT_FALSE(delegate_.modal_open());
  EXPECT_EQ(1, delegate_.succeeded_count());
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       PinDeclineOrFailureDismissesPermanentlyAndReleasesModal) {
  ReachOfferState();
  base::OnceCallback<void(bool)> pin_result;
  base::test::TestFuture<bool> caller_result;
  ClickPin(&pin_result, &caller_result);
  EXPECT_TRUE(delegate_.modal_open());

  std::move(pin_result).Run(false);
  EXPECT_FALSE(caller_result.Take());
  EXPECT_FALSE(delegate_.modal_open());
  EXPECT_EQ(0, delegate_.succeeded_count());
  EXPECT_TRUE(local_state_.GetBoolean(prefs::kTaskbarPinNudgeDismissed));

  // Never re-prompts after decline.
  CompleteQueries(2 * Controller::kRepromptQueryCooldown);
  controller_->MaybeCheckEligibility();
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       DismissWhilePendingCancelsFlowAndIgnoresLateCallback) {
  ReachOfferState();
  base::OnceCallback<void(bool)> pin_result;
  base::test::TestFuture<bool> caller_result;
  ClickPin(&pin_result, &caller_result);
  EXPECT_TRUE(delegate_.modal_open());

  controller_->OnDismissClicked();
  EXPECT_FALSE(caller_result.Take());
  EXPECT_FALSE(delegate_.modal_open());
  EXPECT_TRUE(local_state_.GetBoolean(prefs::kTaskbarPinNudgeDismissed));

  // Late OS success callback must be ignored.
  std::move(pin_result).Run(true);
  EXPECT_EQ(TaskbarPinNudgeState::kHidden, controller_->state());
  EXPECT_EQ(0, delegate_.succeeded_count());
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       EndSessionWhilePendingCancelsFlowAndIgnoresLateCallback) {
  ReachOfferState();
  base::OnceCallback<void(bool)> pin_result;
  base::test::TestFuture<bool> caller_result;
  ClickPin(&pin_result, &caller_result);
  EXPECT_TRUE(delegate_.modal_open());

  controller_->EndSession();
  EXPECT_FALSE(caller_result.Take());
  EXPECT_FALSE(delegate_.modal_open());
  EXPECT_TRUE(local_state_.GetBoolean(prefs::kTaskbarPinNudgeDismissed));

  std::move(pin_result).Run(true);
  EXPECT_EQ(TaskbarPinNudgeState::kHidden, controller_->state());
  EXPECT_EQ(0, delegate_.succeeded_count());
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       QueryCompletedWhilePendingCancelsFlowAndIgnoresLateCallback) {
  ReachOfferState();
  base::OnceCallback<void(bool)> pin_result;
  base::test::TestFuture<bool> caller_result;
  ClickPin(&pin_result, &caller_result);
  EXPECT_TRUE(delegate_.modal_open());

  CompleteQueries(1);
  EXPECT_FALSE(caller_result.Take());
  EXPECT_FALSE(delegate_.modal_open());
  EXPECT_TRUE(local_state_.GetBoolean(prefs::kTaskbarPinNudgeDismissed));

  std::move(pin_result).Run(true);
  EXPECT_EQ(TaskbarPinNudgeState::kHidden, controller_->state());
  EXPECT_EQ(0, delegate_.succeeded_count());
}

TEST_F(OmniboxEverywhereTaskbarPinControllerTest,
       DestroyingWhilePendingReleasesModalAndResolvesCallbackFalse) {
  ReachOfferState();
  base::OnceCallback<void(bool)> pin_result;
  base::test::TestFuture<bool> caller_result;
  ClickPin(&pin_result, &caller_result);
  ASSERT_TRUE(delegate_.modal_open());

  controller_.reset();
  EXPECT_FALSE(delegate_.modal_open());
  EXPECT_FALSE(caller_result.Take());
}

}  // namespace
}  // namespace omnibox_everywhere

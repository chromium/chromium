// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_taskbar_pin_controller.h"

#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_prefs.h"
#include "components/prefs/pref_service.h"

namespace omnibox_everywhere {

OmniboxEverywhereTaskbarPinController::OmniboxEverywhereTaskbarPinController(
    PrefService& local_state,
    AsyncBoolCallback should_offer_callback,
    AsyncBoolCallback pin_callback,
    Delegate* delegate)
    : local_state_(local_state),
      should_offer_callback_(std::move(should_offer_callback)),
      pin_callback_(std::move(pin_callback)),
      delegate_(delegate) {}

OmniboxEverywhereTaskbarPinController::
    ~OmniboxEverywhereTaskbarPinController() {
  CancelPendingPin();
}

bool OmniboxEverywhereTaskbarPinController::IsPersistentMode() const {
  // TODO(crbug.com/575412280): Handle ephemeral mode changing while Chrome is
  // running.
  return !local_state_->GetBoolean(prefs::kOmniboxEverywhereEphemeralModel);
}

bool OmniboxEverywhereTaskbarPinController::IsRetired() const {
  return local_state_->GetBoolean(prefs::kTaskbarPinNudgeDismissed) ||
         local_state_->GetInteger(prefs::kTaskbarPinNudgeIgnoreCount) >=
             kMaxIgnoreCount;
}

bool OmniboxEverywhereTaskbarPinController::IsPrefEligible() const {
  if (!IsPersistentMode() || IsRetired()) {
    return false;
  }
  const int threshold =
      local_state_->GetInteger(prefs::kTaskbarPinNudgeIgnoreCount) == 0
          ? kInitialQueryThreshold
          : kRepromptQueryCooldown;
  return local_state_->GetInteger(prefs::kTaskbarPinNudgeQueryCount) >=
         threshold;
}

void OmniboxEverywhereTaskbarPinController::OnQueryCompleted() {
  if (!IsPersistentMode()) {
    return;
  }

  if (!pin_request_.IsCancelled()) {
    CancelPendingPin();
    return;
  }

  if (IsRetired()) {
    return;
  }

  if (state_ == TaskbarPinNudgeState::kOffer &&
      std::exchange(impression_recorded_in_session_, false)) {
    RecordIgnore();
    SetState(TaskbarPinNudgeState::kHidden);
    return;
  }

  // Counting past the threshold would only write Local State on every query
  // for users the OS never lets us prompt.
  if (!IsPrefEligible()) {
    local_state_->SetInteger(
        prefs::kTaskbarPinNudgeQueryCount,
        local_state_->GetInteger(prefs::kTaskbarPinNudgeQueryCount) + 1);
  }
}

void OmniboxEverywhereTaskbarPinController::MaybeCheckEligibility() {
  if (!IsPrefEligible()) {
    // The OS answer is only cached for the current run-up to an offer, so
    // that a new one (e.g. after the preferences are reset) asks again.
    os_ineligible_ = false;
    return;
  }
  if (state_ != TaskbarPinNudgeState::kHidden || os_ineligible_ ||
      !should_offer_check_.IsCancelled() || !should_offer_callback_) {
    return;
  }

  should_offer_check_.Reset(base::BindOnce(
      &OmniboxEverywhereTaskbarPinController::OnShouldOfferResult,
      base::Unretained(this)));
  should_offer_callback_.Run(should_offer_check_.callback());
}

bool OmniboxEverywhereTaskbarPinController::RecordImpression() {
  if (state_ != TaskbarPinNudgeState::kOffer) {
    return false;
  }
  impression_recorded_in_session_ = true;
  return true;
}

void OmniboxEverywhereTaskbarPinController::OnPinClicked(
    base::OnceCallback<void(bool)> callback) {
  if (state_ != TaskbarPinNudgeState::kOffer || !pin_callback_ ||
      !pin_request_.IsCancelled()) {
    std::move(callback).Run(false);
    return;
  }

  impression_recorded_in_session_ = false;
  // Retire the nudge once the user engages the CTA and sees the OS prompt.
  local_state_->SetBoolean(prefs::kTaskbarPinNudgeDismissed, true);
  SetState(TaskbarPinNudgeState::kHidden);

  pending_pin_callback_ = std::move(callback);
  if (delegate_) {
    delegate_->SetTaskbarPinModalOpen(true);
  }

  pin_request_.Reset(
      base::BindOnce(&OmniboxEverywhereTaskbarPinController::OnPinResult,
                     base::Unretained(this)));
  pin_callback_.Run(pin_request_.callback());
}

void OmniboxEverywhereTaskbarPinController::OnDismissClicked() {
  if (state_ == TaskbarPinNudgeState::kHidden && pin_request_.IsCancelled()) {
    return;
  }

  should_offer_check_.Cancel();
  impression_recorded_in_session_ = false;
  local_state_->SetBoolean(prefs::kTaskbarPinNudgeDismissed, true);
  SetState(TaskbarPinNudgeState::kHidden);
  CancelPendingPin();
}

void OmniboxEverywhereTaskbarPinController::EndSession() {
  // A result that arrives after the session ended must not show the offer,
  // and the next session re-checks in case the user pinned Omnibox Everywhere
  // manually in the meantime.
  should_offer_check_.Cancel();
  CancelPendingPin();
  if (state_ == TaskbarPinNudgeState::kOffer) {
    if (std::exchange(impression_recorded_in_session_, false)) {
      RecordIgnore();
    }
    SetState(TaskbarPinNudgeState::kHidden);
  }
}

base::CallbackListSubscription
OmniboxEverywhereTaskbarPinController::RegisterStateChangedCallback(
    base::RepeatingCallback<void(TaskbarPinNudgeState)> callback) {
  return state_changed_callbacks_.Add(std::move(callback));
}

void OmniboxEverywhereTaskbarPinController::SetState(
    TaskbarPinNudgeState new_state) {
  if (state_ == new_state) {
    return;
  }
  state_ = new_state;
  state_changed_callbacks_.Notify(state_);
}

void OmniboxEverywhereTaskbarPinController::RecordIgnore() {
  should_offer_check_.Cancel();
  local_state_->SetInteger(
      prefs::kTaskbarPinNudgeIgnoreCount,
      local_state_->GetInteger(prefs::kTaskbarPinNudgeIgnoreCount) + 1);
  // Restart the count so that it measures the re-prompt cooldown.
  local_state_->SetInteger(prefs::kTaskbarPinNudgeQueryCount, 0);
}

void OmniboxEverywhereTaskbarPinController::CancelPendingPin() {
  if (pin_request_.IsCancelled()) {
    return;
  }
  // Chrome cannot close the Windows pin toast once shown; it stays visible
  // independently, and any late OS result is dropped.
  pin_request_.Cancel();
  auto callback = std::move(pending_pin_callback_);
  if (delegate_) {
    delegate_->SetTaskbarPinModalOpen(false);
  }
  if (callback) {
    std::move(callback).Run(false);
  }
}

void OmniboxEverywhereTaskbarPinController::OnShouldOfferResult(
    bool should_offer) {
  if (!should_offer) {
    os_ineligible_ = true;
    return;
  }
  if (state_ == TaskbarPinNudgeState::kHidden && IsPrefEligible()) {
    SetState(TaskbarPinNudgeState::kOffer);
  }
}

void OmniboxEverywhereTaskbarPinController::OnPinResult(bool pinned) {
  pin_request_.Cancel();
  auto callback = std::move(pending_pin_callback_);

  if (delegate_) {
    if (pinned) {
      delegate_->OnTaskbarPinSucceeded();
    } else {
      delegate_->SetTaskbarPinModalOpen(false);
    }
  }

  if (callback) {
    std::move(callback).Run(pinned);
  }
}

}  // namespace omnibox_everywhere

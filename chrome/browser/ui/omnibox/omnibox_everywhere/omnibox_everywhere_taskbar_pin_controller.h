// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_TASKBAR_PIN_CONTROLLER_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_TASKBAR_PIN_CONTROLLER_H_

#include "base/callback_list.h"
#include "base/cancelable_callback.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"

class PrefService;

namespace omnibox_everywhere {

// Visual state of the Windows taskbar pinning nudge chin.
enum class TaskbarPinNudgeState {
  kHidden = 0,
  kOffer = 1,
};

// Manages the query-count triggers, OS eligibility caching, and ignore
// cooldown for the Omnibox Everywhere Windows taskbar pinning nudge.
class OmniboxEverywhereTaskbarPinController {
 public:
  // Queries the user must complete before the nudge is first offered.
  static constexpr int kInitialQueryThreshold = 2;
  // Queries the user must complete after ignoring an offer before the nudge
  // is offered again.
  static constexpr int kRepromptQueryCooldown = 10;
  // Offers the user can ignore before the nudge is never offered again.
  static constexpr int kMaxIgnoreCount = 2;

  using ShouldOfferCallback =
      base::RepeatingCallback<void(base::OnceCallback<void(bool)>)>;

  // `local_state` must outlive this controller.
  OmniboxEverywhereTaskbarPinController(
      PrefService& local_state,
      ShouldOfferCallback should_offer_callback);
  OmniboxEverywhereTaskbarPinController(
      const OmniboxEverywhereTaskbarPinController&) = delete;
  OmniboxEverywhereTaskbarPinController& operator=(
      const OmniboxEverywhereTaskbarPinController&) = delete;
  ~OmniboxEverywhereTaskbarPinController();

  TaskbarPinNudgeState state() const { return state_; }

  // Records a successful query completion in persistent mode. A query
  // submitted while a seen offer is showing counts as ignoring that offer.
  void OnQueryCompleted();

  // Starts the asynchronous OS pin eligibility check if Local State
  // preferences indicate the nudge is due and the OS has not already ruled it
  // out in this Chrome session. Called when a session starts.
  void MaybeCheckEligibility();

  // Records that the nudge offer was visibly rendered in the current active
  // session. Only an offer with a recorded impression counts as ignored when
  // the session ends. Returns false if no offer is showing.
  bool RecordImpression();

  // Permanently dismisses the nudge after the user clicks "X".
  void OnDismissClicked();

  // Ends the current active session (called when the widget demotes,
  // minimizes, closes, or is destroyed). Hides the offer, and records an
  // ignore if it was shown without interaction.
  void EndSession();

  // Registers a callback notified whenever `state()` changes.
  base::CallbackListSubscription RegisterStateChangedCallback(
      base::RepeatingCallback<void(TaskbarPinNudgeState)> callback);

 private:
  bool IsPersistentMode() const;
  // Whether the nudge was dismissed or ignored too often to ever be offered.
  bool IsRetired() const;
  bool IsPrefEligible() const;
  void SetState(TaskbarPinNudgeState new_state);
  void RecordIgnore();
  void OnShouldOfferResult(bool should_offer);

  const raw_ref<PrefService> local_state_;
  ShouldOfferCallback should_offer_callback_;

  TaskbarPinNudgeState state_ = TaskbarPinNudgeState::kHidden;
  // Set when the OS reports that pinning cannot be offered (e.g. already
  // pinned), which is not expected to change while Chrome is running. Cleared
  // whenever the preferences say the nudge is not due.
  bool os_ineligible_ = false;
  bool impression_recorded_in_session_ = false;
  // Pending while an OS eligibility check is in flight.
  base::CancelableOnceCallback<void(bool)> should_offer_check_;

  base::RepeatingCallbackList<void(TaskbarPinNudgeState)>
      state_changed_callbacks_;
};

}  // namespace omnibox_everywhere

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_TASKBAR_PIN_CONTROLLER_H_

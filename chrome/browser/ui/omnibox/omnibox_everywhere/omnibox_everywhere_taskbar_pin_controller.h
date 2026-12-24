// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_TASKBAR_PIN_CONTROLLER_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_TASKBAR_PIN_CONTROLLER_H_

#include "base/callback_list.h"
#include "base/cancelable_callback.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"

class PrefService;

namespace omnibox_everywhere {

// Visual state of the Windows taskbar pinning nudge chin.
enum class TaskbarPinNudgeState {
  kHidden = 0,
  kOffer = 1,
};

// Manages the query-count triggers, OS eligibility caching, ignore cooldown,
// and Windows taskbar pin request for the Omnibox Everywhere taskbar pinning
// nudge. Owned by the process-global `OmniboxEverywhereController`.
class OmniboxEverywhereTaskbarPinController {
 public:
  // Queries the user must complete before the nudge is first offered.
  static constexpr int kInitialQueryThreshold = 2;
  // Queries the user must complete after ignoring an offer before the nudge
  // is offered again.
  static constexpr int kRepromptQueryCooldown = 10;
  // Offers the user can ignore before the nudge is never offered again.
  static constexpr int kMaxIgnoreCount = 2;

  // Implemented by the hosting UI to manage modal state and widget activation
  // while the Windows taskbar pin confirmation flow is active.
  class Delegate {
   public:
    Delegate() = default;
    Delegate(const Delegate&) = delete;
    Delegate& operator=(const Delegate&) = delete;
    virtual ~Delegate() = default;

    // Acquires or releases the non-input-blocking modal guard while the
    // Windows taskbar pin notification toast is active.
    virtual void SetTaskbarPinModalOpen(bool open) = 0;

    // Releases the modal guard and re-activates the widget after a successful
    // pin so the "Pinned!" confirmation stays visible.
    virtual void OnTaskbarPinSucceeded() = 0;
  };

  using AsyncBoolCallback =
      base::RepeatingCallback<void(base::OnceCallback<void(bool)>)>;

  // `local_state` must outlive this controller. `delegate` may be null; if
  // non-null, it must outlive this controller.
  OmniboxEverywhereTaskbarPinController(PrefService& local_state,
                                        AsyncBoolCallback should_offer_callback,
                                        AsyncBoolCallback pin_callback,
                                        Delegate* delegate);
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

  // Starts the OS taskbar pin confirmation flow after the user clicks "Pin",
  // invoking `callback` with whether the pin succeeded (or `false` if no offer
  // is active or the pending request is cancelled).
  void OnPinClicked(base::OnceCallback<void(bool)> callback);

  // Permanently dismisses the nudge after the user clicks "X".
  void OnDismissClicked();

  // Ends the current active session (called when the widget demotes,
  // minimizes, closes, or is destroyed). Hides the nudge, records an ignore
  // if the offer was shown without interaction, and cancels a pending pin.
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
  // Abandons an in-flight pin request, releasing the modal guard and resolving
  // `pending_pin_callback_` with `false`.
  void CancelPendingPin();
  void OnShouldOfferResult(bool should_offer);
  void OnPinResult(bool pinned);

  const raw_ref<PrefService> local_state_;
  AsyncBoolCallback should_offer_callback_;
  AsyncBoolCallback pin_callback_;
  const raw_ptr<Delegate> delegate_;

  TaskbarPinNudgeState state_ = TaskbarPinNudgeState::kHidden;
  // Set when the OS reports that pinning cannot be offered (e.g. already
  // pinned), which is not expected to change while Chrome is running. Cleared
  // whenever the preferences say the nudge is not due.
  bool os_ineligible_ = false;
  bool impression_recorded_in_session_ = false;
  // Pending while an OS eligibility check is in flight.
  base::CancelableOnceCallback<void(bool)> should_offer_check_;
  // Pending while the OS pin confirmation is in flight (also tracks whether
  // the taskbar pin modal guard is held).
  base::CancelableOnceCallback<void(bool)> pin_request_;
  base::OnceCallback<void(bool)> pending_pin_callback_;

  base::RepeatingCallbackList<void(TaskbarPinNudgeState)>
      state_changed_callbacks_;
};

}  // namespace omnibox_everywhere

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_TASKBAR_PIN_CONTROLLER_H_

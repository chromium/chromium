// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIGNIN_PROMOS_CROSS_DEVICE_SIGNIN_QR_PROMO_BUBBLE_CONTROLLER_H_
#define CHROME_BROWSER_UI_SIGNIN_PROMOS_CROSS_DEVICE_SIGNIN_QR_PROMO_BUBBLE_CONTROLLER_H_

#include <optional>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#include "chrome/browser/ui/autofill/bubble_controller_base.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class SigninViewController;

namespace content {
class WebContents;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

// Lightweight tab-scoped `autofill::BubbleControllerBase` adapter for post-save
// cross-device sign-in QR code promo bubbles, owned by `tabs::TabFeatures`.
// Registering the promo with `autofill::BubbleManager` lets lower-priority
// Autofill/Wallet bubbles queue behind the QR promo instead of opening on top
// of it, and lets higher-priority prompts preempt it cleanly while ensuring the
// promo itself is never queued or re-shown (`CanBeReshown() == false`).
class CrossDeviceSigninQrPromoBubbleController
    : public autofill::BubbleControllerBase {
 public:
  DECLARE_USER_DATA(CrossDeviceSigninQrPromoBubbleController);

  explicit CrossDeviceSigninQrPromoBubbleController(tabs::TabInterface& tab);
  CrossDeviceSigninQrPromoBubbleController(
      const CrossDeviceSigninQrPromoBubbleController&) = delete;
  CrossDeviceSigninQrPromoBubbleController& operator=(
      const CrossDeviceSigninQrPromoBubbleController&) = delete;
  ~CrossDeviceSigninQrPromoBubbleController() override;

  static CrossDeviceSigninQrPromoBubbleController* From(
      tabs::TabInterface* tab);
  static CrossDeviceSigninQrPromoBubbleController* FromWebContents(
      content::WebContents* web_contents);

  // Evaluates eligibility for `entry_point` (recording `ShouldShowResult`
  // metrics, including in the control arm) and, if eligible, runs
  // `prepare_to_show_callback` (if non-null) and requests
  // `autofill::BubbleManager` to show the QR code promo bubble. `entry_point`
  // must be a post-save entry point whose save bubble is managed by
  // `autofill::BubbleManager` (e.g. `kPasswordSave`, but not `kBookmarkSave`
  // since bookmark bubbles are not managed by `autofill::BubbleManager`).
  //
  // Callers replacing their own currently active `BubbleManager` bubble (e.g. a
  // save bubble) should pass it as `replaced_bubble` along with a
  // `prepare_to_show_callback` that synchronously calls
  // `BubbleManager::OnBubbleHiddenByController(...,
  // /*show_next_bubble=*/false)` before returning, so `BubbleManager` hands the
  // slot directly to this promo without popping queued bubbles in between or
  // re-queueing the finished save bubble.
  //
  // If another `BubbleManager` bubble (other than `replaced_bubble`) is
  // currently active on the tab, returns false before evaluating eligibility,
  // so that no `ShouldShowResult` metrics are recorded for a promo that cannot
  // show and an unrelated active lower-priority bubble (such as
  // `kOfferNotification`) is not preempted.
  //
  // Returns true if the QR code promo bubble was opened, or false if
  // ineligible, disabled, on an inactive tab, blocked by another active
  // `BubbleManager` bubble, or rejected by `BubbleManager`.
  bool MaybeShow(
      CrossDeviceSigninPromoEntryPoint entry_point,
      base::OnceClosure prepare_to_show_callback = base::NullCallback(),
      const autofill::BubbleControllerBase* replaced_bubble = nullptr);

  // autofill::BubbleControllerBase:
  void ShowBubble() override;
  void HideBubble(bool initiated_by_bubble_manager) override;
  void OnBubbleDiscarded() override;
  autofill::BubbleType GetBubbleType() const override;
  bool IsShowingBubble() const override;
  bool IsMouseHovered() const override;
  bool CanBeReshown() const override;
  bool ShouldReshowOnTabVisible() const override;
  base::WeakPtr<autofill::BubbleControllerBase> GetBubbleControllerBaseWeakPtr()
      override;

 private:
  void OnQrBubbleClosed();
  void NotifyBubbleManagerHidden(bool show_next_bubble);

  const raw_ref<tabs::TabInterface> tab_;

  // Populated only for the synchronous duration of `RequestShowController()` ->
  // `ShowBubble()`.
  std::optional<CrossDeviceSigninPromoEntryPoint> pending_entry_point_;
  // View controller where the currently active QR bubble was opened.
  base::WeakPtr<SigninViewController> showing_signin_view_controller_;
  bool is_showing_ = false;
  // True while `ShowBubble()` is opening the QR bubble, i.e. while
  // `BubbleManager::RequestShowController()` is still on the stack.
  bool in_show_bubble_ = false;
  // Set when the promo fails to open or closes synchronously inside
  // `ShowBubble()`, so `MaybeShow()` notifies `BubbleManager` once
  // `RequestShowController()` returns instead of re-entrantly.
  bool notify_hidden_after_show_ = false;

  ui::ScopedUnownedUserData<CrossDeviceSigninQrPromoBubbleController>
      scoped_unowned_user_data_;

  // Invalidated when this controller initiates a hide so the deferred
  // `DeleteSoon()` close callback does not double-notify `BubbleManager`.
  base::WeakPtrFactory<CrossDeviceSigninQrPromoBubbleController>
      active_bubble_weak_factory_{this};
  base::WeakPtrFactory<CrossDeviceSigninQrPromoBubbleController>
      weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_SIGNIN_PROMOS_CROSS_DEVICE_SIGNIN_QR_PROMO_BUBBLE_CONTROLLER_H_

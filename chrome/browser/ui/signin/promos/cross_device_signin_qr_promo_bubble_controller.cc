// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/signin/promos/cross_device_signin_qr_promo_bubble_controller.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "base/types/pass_key.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/autofill/bubble_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

namespace {

// Returns whether `entry_point` is a post-save entry point whose save bubble is
// managed by `autofill::BubbleManager`. Bookmark bubbles are not managed by
// `autofill::BubbleManager`, so `kBookmarkSave` shows its promo directly.
bool IsBubbleManagerPostSaveEntryPoint(
    CrossDeviceSigninPromoEntryPoint entry_point) {
  switch (entry_point) {
    case CrossDeviceSigninPromoEntryPoint::kPasswordSave:
    case CrossDeviceSigninPromoEntryPoint::kAddressSave:
    case CrossDeviceSigninPromoEntryPoint::kPaymentSave:
      return true;
    case CrossDeviceSigninPromoEntryPoint::kBookmarkSave:
    case CrossDeviceSigninPromoEntryPoint::kProfileMenu:
    case CrossDeviceSigninPromoEntryPoint::kHistoryPage:
    case CrossDeviceSigninPromoEntryPoint::kSendTabToSelf:
    case CrossDeviceSigninPromoEntryPoint::kWhatsNewPage:
    case CrossDeviceSigninPromoEntryPoint::kForeignTabs:
    case CrossDeviceSigninPromoEntryPoint::kOtherDeviceTabsMenu:
    case CrossDeviceSigninPromoEntryPoint::kTabsFromOtherDevicesSidePanel:
      return false;
  }
  NOTREACHED();
}

}  // namespace

DEFINE_USER_DATA(CrossDeviceSigninQrPromoBubbleController);

CrossDeviceSigninQrPromoBubbleController::
    CrossDeviceSigninQrPromoBubbleController(tabs::TabInterface& tab)
    : tab_(tab),
      scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {}

CrossDeviceSigninQrPromoBubbleController::
    ~CrossDeviceSigninQrPromoBubbleController() {
  if (is_showing_) {
    active_bubble_weak_factory_.InvalidateWeakPtrs();
    is_showing_ = false;
    if (base::WeakPtr<SigninViewController> signin_view_controller =
            std::move(showing_signin_view_controller_)) {
      signin_view_controller->CloseCrossDeviceSigninQrBubble();
    }
    NotifyBubbleManagerHidden(/*show_next_bubble=*/false);
  }
}

// static
CrossDeviceSigninQrPromoBubbleController*
CrossDeviceSigninQrPromoBubbleController::From(tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

// static
CrossDeviceSigninQrPromoBubbleController*
CrossDeviceSigninQrPromoBubbleController::FromWebContents(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return nullptr;
  }
  return From(tabs::TabInterface::MaybeGetFromContents(web_contents));
}

bool CrossDeviceSigninQrPromoBubbleController::MaybeShow(
    CrossDeviceSigninPromoEntryPoint entry_point,
    base::OnceClosure prepare_to_show_callback,
    const autofill::BubbleControllerBase* replaced_bubble) {
  CHECK(IsBubbleManagerPostSaveEntryPoint(entry_point));
  if (is_showing_ || !tab_->IsActivated()) {
    return false;
  }
  if (autofill::BubbleManager* const manager =
          autofill::BubbleManager::GetForTab(&tab_.get())) {
    const autofill::BubbleControllerBase* active_bubble =
        manager->GetActiveBubble();
    if (active_bubble && active_bubble != replaced_bubble) {
      return false;
    }
  }
  BrowserWindowInterface* const browser = tab_->GetBrowserWindowInterface();
  Profile* const profile = browser ? browser->GetProfile() : nullptr;
  if (!profile) {
    return false;
  }
  if (!CanShowCrossDeviceSigninQrPromo(entry_point, profile)) {
    return false;
  }

  base::WeakPtr<CrossDeviceSigninQrPromoBubbleController> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  if (prepare_to_show_callback) {
    std::move(prepare_to_show_callback).Run();
    if (!weak_this) {
      return false;
    }
  }

  pending_entry_point_ = entry_point;
  notify_hidden_after_show_ = false;
  if (autofill::BubbleManager* const manager =
          autofill::BubbleManager::GetForTab(&tab_.get())) {
    // `CanBeReshown()` is false, so `BubbleManager` only calls `ShowBubble()`
    // synchronously from here.
    manager->RequestShowController(*this, /*force_show=*/false);
    if (!weak_this) {
      return false;
    }
    pending_entry_point_.reset();
    if (std::exchange(notify_hidden_after_show_, false)) {
      // The promo failed to open or closed synchronously inside `ShowBubble()`.
      // Notify `BubbleManager` now that `RequestShowController()` has returned,
      // so it can show the next queued bubble.
      NotifyBubbleManagerHidden(/*show_next_bubble=*/true);
      if (!weak_this) {
        return false;
      }
    }
  } else {
    ShowBubble();
    if (!weak_this) {
      return false;
    }
    pending_entry_point_.reset();
    notify_hidden_after_show_ = false;
  }
  return is_showing_;
}

void CrossDeviceSigninQrPromoBubbleController::ShowBubble() {
  if (!pending_entry_point_.has_value()) {
    return;
  }
  const CrossDeviceSigninPromoEntryPoint entry_point =
      *std::exchange(pending_entry_point_, std::nullopt);
  BrowserWindowInterface* const browser = tab_->GetBrowserWindowInterface();
  if (!browser) {
    notify_hidden_after_show_ = true;
    return;
  }

  SigninViewController* const signin_view_controller =
      SigninViewController::From(browser);
  is_showing_ = true;
  showing_signin_view_controller_ =
      signin_view_controller ? signin_view_controller->AsWeakPtr() : nullptr;
  base::WeakPtr<CrossDeviceSigninQrPromoBubbleController> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  in_show_bubble_ = true;
  const bool opened = OpenCrossDeviceSigninQrPromoForAutofillBubble(
      base::PassKey<CrossDeviceSigninQrPromoBubbleController>(), browser,
      entry_point, /*promo_will_show_callback=*/base::OnceClosure(),
      base::BindOnce(
          &CrossDeviceSigninQrPromoBubbleController::OnQrBubbleClosed,
          active_bubble_weak_factory_.GetWeakPtr()));
  if (!weak_this) {
    return;
  }
  in_show_bubble_ = false;
  if (!opened) {
    active_bubble_weak_factory_.InvalidateWeakPtrs();
    is_showing_ = false;
    showing_signin_view_controller_.reset();
    notify_hidden_after_show_ = true;
  }
}

void CrossDeviceSigninQrPromoBubbleController::HideBubble(
    bool initiated_by_bubble_manager) {
  if (!is_showing_) {
    return;
  }
  is_showing_ = false;
  active_bubble_weak_factory_.InvalidateWeakPtrs();
  base::WeakPtr<CrossDeviceSigninQrPromoBubbleController> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  if (base::WeakPtr<SigninViewController> signin_view_controller =
          std::move(showing_signin_view_controller_)) {
    signin_view_controller->CloseCrossDeviceSigninQrBubble();
    if (!weak_this) {
      return;
    }
  }
  if (in_show_bubble_) {
    // Defer notifying `BubbleManager` until `RequestShowController()` returns.
    // A hide initiated by `BubbleManager` needs no notification.
    if (!initiated_by_bubble_manager) {
      notify_hidden_after_show_ = true;
    }
    return;
  }
  NotifyBubbleManagerHidden(
      /*show_next_bubble=*/!initiated_by_bubble_manager);
}

void CrossDeviceSigninQrPromoBubbleController::OnBubbleDiscarded() {
  pending_entry_point_.reset();
}

autofill::BubbleType CrossDeviceSigninQrPromoBubbleController::GetBubbleType()
    const {
  return autofill::BubbleType::kCrossDeviceSigninPromo;
}

bool CrossDeviceSigninQrPromoBubbleController::IsShowingBubble() const {
  return is_showing_;
}

bool CrossDeviceSigninQrPromoBubbleController::IsMouseHovered() const {
  return is_showing_ && showing_signin_view_controller_ &&
         showing_signin_view_controller_->IsCrossDeviceSigninQrBubbleHovered();
}

bool CrossDeviceSigninQrPromoBubbleController::CanBeReshown() const {
  return false;
}

bool CrossDeviceSigninQrPromoBubbleController::ShouldReshowOnTabVisible()
    const {
  return false;
}

base::WeakPtr<autofill::BubbleControllerBase>
CrossDeviceSigninQrPromoBubbleController::GetBubbleControllerBaseWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void CrossDeviceSigninQrPromoBubbleController::OnQrBubbleClosed() {
  is_showing_ = false;
  showing_signin_view_controller_.reset();
  active_bubble_weak_factory_.InvalidateWeakPtrs();
  if (in_show_bubble_) {
    // Closed synchronously while opening: defer notifying `BubbleManager` until
    // `RequestShowController()` returns.
    notify_hidden_after_show_ = true;
    return;
  }
  NotifyBubbleManagerHidden(/*show_next_bubble=*/true);
}

void CrossDeviceSigninQrPromoBubbleController::NotifyBubbleManagerHidden(
    bool show_next_bubble) {
  if (autofill::BubbleManager* manager =
          autofill::BubbleManager::GetForTab(&tab_.get())) {
    manager->OnBubbleHiddenByController(*this, show_next_bubble);
  }
}

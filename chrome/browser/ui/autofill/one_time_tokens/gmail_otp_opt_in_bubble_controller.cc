// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/one_time_tokens/gmail_otp_opt_in_bubble_controller.h"

#include <memory>
#include <utility>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/autofill/autofill_bubble_base.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/views/autofill/one_time_tokens/gmail_otp_opt_in_bubble_view.h"
#include "chrome/browser/ui/views/bubble_anchor_util_views.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/location_bar/location_bar_bubble_delegate_view.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/gmail_otp_opt_in_result.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"

namespace autofill {

namespace {

void FinishWithResult(GmailOtpOptInBubbleController::ResultCallback callback,
                      GmailOtpOptInResult result) {
  if (callback) {
    base::UmaHistogramEnumeration("OneTimeTokens.Gmail.OptIn.BubbleResult",
                                  result);
    std::move(callback).Run(result);
  }
}

AutofillBubbleBase* CreateGmailOtpOptInBubbleView(
    content::WebContents* web_contents,
    GmailOtpOptInBubbleController* controller) {
  if (!web_contents) {
    return nullptr;
  }
  ToolbarButtonProvider* toolbar_button_provider = ToolbarButtonProvider::From(
      controller->tab().GetBrowserWindowInterface());
  if (!toolbar_button_provider) {
    return nullptr;
  }
  views::BubbleAnchor anchor =
      toolbar_button_provider->GetBubbleAnchor(kActionGmailOtpOptIn);
  auto bubble_view = std::make_unique<GmailOtpOptInBubbleView>(
      anchor, web_contents, controller);
  if (!bubble_anchor_util::IsHighlightable(anchor)) {
    bubble_view->SetHighlightedElement(kPageActionGmailOtpOptInElementId);
  }
  GmailOtpOptInBubbleView* const ptr = bubble_view.get();
  views::BubbleDialogDelegateView::CreateBubble(std::move(bubble_view));
  ptr->ShowForReason(LocationBarBubbleDelegateView::AUTOMATIC);
  return ptr;
}

}  // namespace

DEFINE_USER_DATA(GmailOtpOptInBubbleController);

GmailOtpOptInBubbleController::GmailOtpOptInBubbleController(
    tabs::TabInterface* tab)
    : AutofillBubbleControllerBase(
          tab,
          PageActionConfig{.action_id = kActionGmailOtpOptIn,
                           .should_manage_visibility = true,
                           .should_sync_bubble_showing_state = true}),
      scoped_unowned_user_data_(CHECK_DEREF(tab).GetUnownedUserDataHost(),
                                *this),
      bubble_view_factory_(
          base::BindRepeating(&CreateGmailOtpOptInBubbleView)) {}

GmailOtpOptInBubbleController::~GmailOtpOptInBubbleController() {
  cancel_weak_ptr_factory_.InvalidateWeakPtrs();
  FinishWithResult(std::move(callback_), GmailOtpOptInResult::kDiscarded);
  if (IsShowingBubble()) {
    DoNotShowNextQueuedBubbleGuard guard = DoNotShowNextQueuedBubble();
    HideBubble(/*initiated_by_bubble_manager=*/false);
  }
}

// static
GmailOtpOptInBubbleController* GmailOtpOptInBubbleController::From(
    tabs::TabInterface& tab) {
  return Get(tab.GetUnownedUserDataHost());
}

base::OnceClosure GmailOtpOptInBubbleController::SetUpAndShowBubble(
    const std::u16string& account_email,
    ResultCallback callback) {
  if (!IsBubbleManagerEnabled() || IsShowingBubble() || !MaySetUpBubble()) {
    FinishWithResult(std::move(callback), GmailOtpOptInResult::kDiscarded);
    return base::NullCallback();
  }
  cancel_weak_ptr_factory_.InvalidateWeakPtrs();
  account_email_ = account_email;
  callback_ = std::move(callback);
  base::OnceClosure cancel_callback =
      base::BindOnce(&GmailOtpOptInBubbleController::CancelBubbleRequest,
                     cancel_weak_ptr_factory_.GetWeakPtr());
  QueueOrShowBubble(/*force_show=*/false);
  return cancel_callback;
}

void GmailOtpOptInBubbleController::OnBubbleClosed(GmailOtpOptInResult result) {
  ResetBubbleViewAndInformBubbleManager();
  UpdatePageActionIcon();

  // If the bubble is going to be reshown (e.g., because the user is switching
  // tabs or a higher-priority bubble preempted it), do not run the callback
  // yet.
  if (!MaySetUpBubble()) {
    return;
  }

  cancel_weak_ptr_factory_.InvalidateWeakPtrs();
  FinishWithResult(std::move(callback_), result);
}

void GmailOtpOptInBubbleController::OnLearnMoreLinkClicked() {
  base::UmaHistogramBoolean("OneTimeTokens.Gmail.OptIn.LearnMoreClicked", true);
}

void GmailOtpOptInBubbleController::SetBubbleViewFactoryForTesting(
    BubbleViewFactory factory) {
  bubble_view_factory_ = std::move(factory);
}

void GmailOtpOptInBubbleController::SetAccountEmailForTesting(
    const std::u16string& account_email) {
  account_email_ = account_email;
}

base::WeakPtr<GmailOtpOptInBubbleController>
GmailOtpOptInBubbleController::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void GmailOtpOptInBubbleController::OnBubbleDiscarded() {
  cancel_weak_ptr_factory_.InvalidateWeakPtrs();
  FinishWithResult(std::move(callback_), GmailOtpOptInResult::kDiscarded);
}

BubbleType GmailOtpOptInBubbleController::GetBubbleType() const {
  return BubbleType::kGmailOtpOptIn;
}

bool GmailOtpOptInBubbleController::ShouldReshowOnTabVisible() const {
  // Preserve the opt-in bubble in the queue when the tab is hidden (e.g. if the
  // user switches tabs or clicks the "Learn more" link to open settings in a
  // new tab) so it reappears when returning to the tab.
  return true;
}

base::WeakPtr<BubbleControllerBase>
GmailOtpOptInBubbleController::GetBubbleControllerBaseWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

AutofillBubbleBase* GmailOtpOptInBubbleController::DoShowBubble() {
  return bubble_view_factory_.Run(web_contents(), this);
}

void GmailOtpOptInBubbleController::CancelBubbleRequest() {
  cancel_weak_ptr_factory_.InvalidateWeakPtrs();
  ResultCallback callback = std::move(callback_);
  if (IsShowingBubble()) {
    HideBubble(/*initiated_by_bubble_manager=*/false);
  } else {
    RemovePendingBubble();
  }
  FinishWithResult(std::move(callback), GmailOtpOptInResult::kDiscarded);
}

}  // namespace autofill

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/email_verifier/email_verification_popup_controller.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/ui/autofill/email_verifier/email_verification_popup_view.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/dom/keycode_converter.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/widget/widget.h"

namespace autofill {

namespace {

using EmailVerificationPermissionUiStatus =
    AutofillClient::EmailVerificationPermissionUiStatus;

EmailVerificationPermissionUiStatus MapReasonToStatus(
    SuggestionHidingReason reason) {
  switch (reason) {
    case SuggestionHidingReason::kUserAborted:
    case SuggestionHidingReason::kFocusChanged:
    case SuggestionHidingReason::kEndEditing:
      return EmailVerificationPermissionUiStatus::kUserAborted;
    case SuggestionHidingReason::kTabGone:
      return EmailVerificationPermissionUiStatus::kTabGone;
    case SuggestionHidingReason::kWidgetChanged:
      return EmailVerificationPermissionUiStatus::kWidgetChanged;
    case SuggestionHidingReason::kOverlappingWithAnotherPrompt:
    case SuggestionHidingReason::kOverlappingWithPictureInPictureWindow:
    case SuggestionHidingReason::kOverlappingWithPasswordGenerationPopup:
    case SuggestionHidingReason::kOverlappingWithTouchToFillSurface:
    case SuggestionHidingReason::kOverlappingWithAutofillContextMenu:
    case SuggestionHidingReason::kOverlappingWithHtmlFormPopup:
    case SuggestionHidingReason::kContextMenuOpened:
    case SuggestionHidingReason::kHtmlFormPopupOpened:
      return EmailVerificationPermissionUiStatus::kOverlappingPrompt;
    case SuggestionHidingReason::kAcceptSuggestion:
    case SuggestionHidingReason::kAttachInterstitialPage:
    case SuggestionHidingReason::kContentAreaMoved:
    case SuggestionHidingReason::kNoSuggestions:
    case SuggestionHidingReason::kRendererEvent:
    case SuggestionHidingReason::kStaleData:
    case SuggestionHidingReason::kViewDestroyed:
    case SuggestionHidingReason::kInsufficientSpace:
    case SuggestionHidingReason::kElementOutsideOfContentArea:
    case SuggestionHidingReason::kMouseLocked:
    case SuggestionHidingReason::kNoFrameHasFocus:
    case SuggestionHidingReason::kExpandedSuggestionCollapsedSubPopup:
    case SuggestionHidingReason::kFieldValueChanged:
    case SuggestionHidingReason::kFadeTimerExpired:
    case SuggestionHidingReason::kSearchBarFocusLost:
    case SuggestionHidingReason::kHiddenByCaller:
      return EmailVerificationPermissionUiStatus::kOther;
  }
}

}  // namespace

EmailVerificationPopupController::EmailVerificationPopupController(
    content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents) {}

EmailVerificationPopupController::~EmailVerificationPopupController() {
  Dismiss();
}

void EmailVerificationPopupController::Show(
    const gfx::RectF& element_bounds,
    const url::Origin& issuer_origin,
    const gfx::Image& issuer_logo,
    const std::u16string& email,
    base::OnceCallback<
        void(AutofillClient::EmailVerificationPermissionUiStatus)> callback,
    base::OnceClosure on_dismissed,
    base::RepeatingClosure on_settings_link_clicked) {
  if (!web_contents()) {
    std::move(callback).Run(EmailVerificationPermissionUiStatus::kOther);
    return;
  }

  if (is_loading_) {
    std::move(callback).Run(
        EmailVerificationPermissionUiStatus::kOverlappingPrompt);
    return;
  }

  if (view_) {
    HideImpl(EmailVerificationPermissionUiStatus::kOther);
    CHECK(!view_);
    CHECK(!is_loading_);
  }

  element_bounds_ = element_bounds;
  callback_ = std::move(callback);
  on_dismissed_ = std::move(on_dismissed);
  on_settings_link_clicked_ = std::move(on_settings_link_clicked);

  auto on_view_decision = base::BindOnce(
      [](base::WeakPtr<EmailVerificationPopupController> self, bool confirmed) {
        if (!self) {
          return;
        }
        if (confirmed) {
          self->OnConfirm();
        } else {
          self->OnCancel();
        }
      },
      GetWeakPtr());

  base::RepeatingClosure on_view_settings_link = base::BindRepeating(
      &EmailVerificationPopupController::OnSettingsLinkClicked, GetWeakPtr());

  views::Widget* parent_widget =
      views::Widget::GetTopLevelWidgetForNativeView(container_view());

  base::WeakPtr<EmailVerificationPopupView> view =
      view_factory_for_testing_
          ? view_factory_for_testing_.Run(
                GetWeakPtr(), parent_widget, issuer_origin, issuer_logo, email,
                std::move(on_view_decision), std::move(on_view_settings_link))
          : EmailVerificationPopupView::Show(
                GetWeakPtr(), parent_widget, issuer_origin, issuer_logo, email,
                std::move(on_view_decision), std::move(on_view_settings_link));
  if (!view || !callback_) {
    if (view) {
      view->Hide();
    }
    HideImpl(EmailVerificationPermissionUiStatus::kOther);
    return;
  }
  view_ = std::move(view);

  content::RenderFrameHost* rfh = web_contents()->GetFocusedFrame();
  popup_hide_helper_.emplace(
      web_contents(),
      rfh ? rfh->GetGlobalId() : content::GlobalRenderFrameHostId(),
      AutofillPopupHideHelper::HidingParams{
          .hide_on_web_contents_lost_focus = false,
      },
      /*hiding_callback=*/
      base::BindRepeating(&EmailVerificationPopupController::Hide,
                          base::Unretained(this)),
      /*pip_detection_callback=*/
      base::BindRepeating(
          &EmailVerificationPopupController::OverlapsWithPictureInPictureWindow,
          base::Unretained(this)));
}

// `Hide(reason)` is invoked by `AutofillPopupHideHelper` when window, focus,
// or web contents events occur.
// While actively waiting for the email verification response (`is_loading_`):
// - Transient page and window interactions (such as clicking outside, field
//   focus changes, text editing ending, scrolling, or window resizes) are
//   suppressed so that the in-button spinner remains visible while token
//   retrieval is in flight. The popup will be explicitly dismissed via
//   `Dismiss()` by `EmailVerificationController` once token retrieval
//   completes and the minimum loading display duration has elapsed.
// - Fatal events where the tab, web contents, or view is torn down or navigated
//   (`kTabGone`, `kAttachInterstitialPage`, `kViewDestroyed`) are NOT
//   suppressed and proceed immediately to `HideImpl()` to tear down the popup.
void EmailVerificationPopupController::Hide(SuggestionHidingReason reason) {
  if (is_loading_) {
    switch (reason) {
      // Fatal events: proceed to teardown the popup immediately.
      case SuggestionHidingReason::kTabGone:
      case SuggestionHidingReason::kAttachInterstitialPage:
      case SuggestionHidingReason::kViewDestroyed:
        break;

      // Transient or non-fatal events: suppressed so that the in-button spinner
      // remains visible while token retrieval is in flight.
      case SuggestionHidingReason::kAcceptSuggestion:
      case SuggestionHidingReason::kContextMenuOpened:
      case SuggestionHidingReason::kContentAreaMoved:
      case SuggestionHidingReason::kElementOutsideOfContentArea:
      case SuggestionHidingReason::kEndEditing:
      case SuggestionHidingReason::kExpandedSuggestionCollapsedSubPopup:
      case SuggestionHidingReason::kFadeTimerExpired:
      case SuggestionHidingReason::kFieldValueChanged:
      case SuggestionHidingReason::kFocusChanged:
      case SuggestionHidingReason::kHiddenByCaller:
      case SuggestionHidingReason::kHtmlFormPopupOpened:
      case SuggestionHidingReason::kInsufficientSpace:
      case SuggestionHidingReason::kMouseLocked:
      case SuggestionHidingReason::kNoFrameHasFocus:
      case SuggestionHidingReason::kNoSuggestions:
      case SuggestionHidingReason::kOverlappingWithAnotherPrompt:
      case SuggestionHidingReason::kOverlappingWithAutofillContextMenu:
      case SuggestionHidingReason::kOverlappingWithHtmlFormPopup:
      case SuggestionHidingReason::kOverlappingWithPasswordGenerationPopup:
      case SuggestionHidingReason::kOverlappingWithPictureInPictureWindow:
      case SuggestionHidingReason::kOverlappingWithTouchToFillSurface:
      case SuggestionHidingReason::kRendererEvent:
      case SuggestionHidingReason::kSearchBarFocusLost:
      case SuggestionHidingReason::kStaleData:
      case SuggestionHidingReason::kUserAborted:
      case SuggestionHidingReason::kWidgetChanged:
        return;
    }
  }
  HideImpl(MapReasonToStatus(reason));
}

void EmailVerificationPopupController::Dismiss() {
  HideImpl(EmailVerificationPermissionUiStatus::kOther);
}

bool EmailVerificationPopupController::HasFocus() const {
  return view_ && view_->IsActive();
}

void EmailVerificationPopupController::ViewDestroyed() {
  view_ = nullptr;
  // If the view is destroyed directly without `Hide()` being called first (e.g.
  // under rare platform-specific native close flows), log it separately.
  HideImpl(EmailVerificationPermissionUiStatus::kViewDestroyedDirectly);
}

gfx::NativeView EmailVerificationPopupController::container_view() const {
  return web_contents() ? web_contents()->GetContentNativeView()
                        : gfx::NativeView();
}

content::WebContents* EmailVerificationPopupController::GetWebContents() const {
  return web_contents();
}

const gfx::RectF& EmailVerificationPopupController::element_bounds() const {
  return element_bounds_;
}

PopupAnchorType EmailVerificationPopupController::anchor_type() const {
  return PopupAnchorType::kField;
}

base::i18n::TextDirection
EmailVerificationPopupController::GetElementTextDirection() const {
  return base::i18n::TextDirection::UNKNOWN_DIRECTION;
}

void EmailVerificationPopupController::DidGetUserInteraction(
    const blink::WebInputEvent& event) {
  if (!view_ || is_loading_) {
    return;
  }
  if (blink::WebInputEvent::IsKeyboardEventType(event.GetType())) {
    const auto& key_event = static_cast<const blink::WebKeyboardEvent&>(event);
    // Ignore non-Escape browser shortcuts (such as Alt+Shift+A or F6 to focus
    // the popup) and standalone modifier keys from those chords. Escape
    // (`IDC_CLOSE_FIND_OR_STOP`) still dismisses the popup.
    if ((key_event.is_browser_shortcut &&
         key_event.windows_key_code != ui::VKEY_ESCAPE) ||
        ui::KeycodeConverter::IsDomKeyForModifier(
            ui::DomKey(key_event.dom_key))) {
      return;
    }
  }
  HideImpl(EmailVerificationPermissionUiStatus::kUserAborted);
}

void EmailVerificationPopupController::OnWebContentsLostFocus(
    content::RenderWidgetHost* render_widget_host) {
  if (!view_ || is_loading_) {
    return;
  }
  // `hide_on_web_contents_lost_focus` is false so activating the popup does not
  // dismiss it. Defer the focus check until activation settles. Dismiss the
  // popup if focus moved elsewhere (e.g., browser chrome or another app).
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &EmailVerificationPopupController::HideOnFocusLostIfInactive,
          GetWeakPtr()));
}

void EmailVerificationPopupController::HideOnFocusLostIfInactive() {
  if (view_ && !is_loading_ && !HasFocus()) {
    Hide(SuggestionHidingReason::kFocusChanged);
  }
}

void EmailVerificationPopupController::HideImpl(
    AutofillClient::EmailVerificationPermissionUiStatus status) {
  is_loading_ = false;
  base::OnceCallback<void(AutofillClient::EmailVerificationPermissionUiStatus)>
      callback = std::move(callback_);
  base::OnceClosure on_dismissed = std::move(on_dismissed_);
  on_settings_link_clicked_.Reset();
  popup_hide_helper_.reset();
  weak_ptr_factory_.InvalidateWeakPtrs();
  if (base::WeakPtr<EmailVerificationPopupView> view =
          std::exchange(view_, nullptr)) {
    view->Hide();
  }

  if (callback) {
    std::move(callback).Run(status);
  }

  if (on_dismissed) {
    std::move(on_dismissed).Run();
  }
}

bool EmailVerificationPopupController::OverlapsWithPictureInPictureWindow()
    const {
  return view_ && view_->OverlapsWithPictureInPictureWindow();
}

void EmailVerificationPopupController::OnConfirm() {
  // Prevent re-entrancy if the verify button is pressed multiple times.
  if (is_loading_) {
    return;
  }
  is_loading_ = true;

  // Transition the popup view to the loading state, displaying the circular
  // animated spinner in the verify button and disabling the cancel button.
  if (view_) {
    view_->ShowLoadingState();
  }

  // Notify the delegate/controller immediately that the user granted permission
  // so it can initiate background token retrieval and track the loading
  // duration in parallel with the loading animation.
  if (callback_) {
    std::move(callback_).Run(EmailVerificationPermissionUiStatus::kAllowed);
  }
}

void EmailVerificationPopupController::OnCancel() {
  HideImpl(EmailVerificationPermissionUiStatus::kDeclined);
}

void EmailVerificationPopupController::OnSettingsLinkClicked() {
  CHECK(on_settings_link_clicked_);
  // TODO(crbug.com/590890540): Preserve the prompt across opening Settings and
  // record settings-link click metrics.
  on_settings_link_clicked_.Run();
}

}  // namespace autofill

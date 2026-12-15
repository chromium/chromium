// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_AUTOFILL_EMAIL_VERIFIER_EMAIL_VERIFICATION_POPUP_CONTROLLER_H_
#define CHROME_BROWSER_UI_AUTOFILL_EMAIL_VERIFIER_EMAIL_VERIFICATION_POPUP_CONTROLLER_H_

#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/autofill/autofill_popup_hide_helper.h"
#include "chrome/browser/ui/autofill/autofill_popup_view_delegate.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/ui/popup_open_enums.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/gfx/geometry/rect_f.h"
#include "url/origin.h"

namespace views {
class Widget;
}  // namespace views

namespace content {
class RenderWidgetHost;
class WebContents;
}  // namespace content

namespace gfx {
class Image;
}  // namespace gfx

namespace autofill {

class EmailVerificationPopupView;

// Controller for the email verification popup. It manages the lifecycle of
// the popup widget and handles the user's decision.
class EmailVerificationPopupController : public AutofillPopupViewDelegate,
                                         public content::WebContentsObserver {
 public:
  explicit EmailVerificationPopupController(content::WebContents* web_contents);
  EmailVerificationPopupController(const EmailVerificationPopupController&) =
      delete;
  EmailVerificationPopupController& operator=(
      const EmailVerificationPopupController&) = delete;
  ~EmailVerificationPopupController() override;

  // Shows the email verification popup anchored to the element bounds.
  // `issuer_logo` is shown in the popup header if the view can use it; see
  // `EmailVerificationPopupView::Show()`.
  // `callback` is invoked with the permission UI decision or dismissal status
  // (`AutofillClient::EmailVerificationPermissionUiStatus`).
  void Show(const gfx::RectF& element_bounds,
            const url::Origin& issuer_origin,
            const gfx::Image& issuer_logo,
            const std::u16string& email,
            base::OnceCallback<void(
                AutofillClient::EmailVerificationPermissionUiStatus)> callback,
            base::OnceClosure on_dismissed,
            base::RepeatingClosure on_settings_link_clicked);

  // AutofillPopupViewDelegate:
  void Hide(SuggestionHidingReason reason) override;
  void ViewDestroyed() override;
  gfx::NativeView container_view() const override;
  content::WebContents* GetWebContents() const override;
  const gfx::RectF& element_bounds() const override;
  PopupAnchorType anchor_type() const override;
  base::i18n::TextDirection GetElementTextDirection() const override;

  // content::WebContentsObserver:
  void DidGetUserInteraction(const blink::WebInputEvent& event) override;
  void OnWebContentsLostFocus(
      content::RenderWidgetHost* render_widget_host) override;

  // Immediately closes the popup view and cleans up controller state. Called by
  // EmailVerificationController when the popup should be dismissed. If the
  // popup was still awaiting a user decision, resolves `callback_` with
  // `kOther`.
  void Dismiss();

  bool is_loading() const { return is_loading_; }

  // Returns whether the popup is showing and has focus, i.e. whether its
  // widget is active.
  bool HasFocus() const;

  base::WeakPtr<EmailVerificationPopupController> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  using ViewFactoryForTesting =
      base::RepeatingCallback<base::WeakPtr<EmailVerificationPopupView>(
          base::WeakPtr<EmailVerificationPopupController> delegate,
          views::Widget* parent_widget,
          const url::Origin& issuer_origin,
          const gfx::Image& issuer_logo,
          const std::u16string& email,
          base::OnceCallback<void(bool)> callback,
          base::RepeatingClosure on_settings_link_clicked)>;

  void set_view_factory_for_testing(ViewFactoryForTesting factory) {
    view_factory_for_testing_ = std::move(factory);
  }

 private:
  void OnConfirm();
  void OnCancel();
  void OnSettingsLinkClicked();
  void HideOnFocusLostIfInactive();
  void HideImpl(AutofillClient::EmailVerificationPermissionUiStatus status);
  bool OverlapsWithPictureInPictureWindow() const;

  // Whether the popup is in the loading state waiting for token response.
  bool is_loading_ = false;

  // The bounds of the element that triggered the popup.
  gfx::RectF element_bounds_;

  // The callback to invoke with the user's decision.
  base::OnceCallback<void(AutofillClient::EmailVerificationPermissionUiStatus)>
      callback_;

  // Callback to notify the caller when the popup is dismissed or closed.
  base::OnceClosure on_dismissed_;

  // Callback invoked when the user clicks the settings link.
  base::RepeatingClosure on_settings_link_clicked_;

  // The view representing the popup.
  base::WeakPtr<EmailVerificationPopupView> view_;

  // Helper to handle hiding the popup on various events.
  std::optional<AutofillPopupHideHelper> popup_hide_helper_;

  // Factory function used to create the view in tests.
  ViewFactoryForTesting view_factory_for_testing_;

  // Invalidated in `HideImpl()` to detach any active popup view or decision
  // callback when the popup closes.
  base::WeakPtrFactory<EmailVerificationPopupController> weak_ptr_factory_{
      this};
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_AUTOFILL_EMAIL_VERIFIER_EMAIL_VERIFICATION_POPUP_CONTROLLER_H_

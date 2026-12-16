// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_PASSWORDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_PASSWORDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_VIEW_H_

#include <memory>
#include <optional>
#include <string>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/cancelable_task_tracker.h"
#include "chrome/browser/ui/passwords/remote_actor_manual_entry_dialog_controller.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/origin.h"

namespace content {
class WebContents;
}  // namespace content

namespace favicon_base {
struct FaviconRawBitmapResult;
}  // namespace favicon_base

namespace tabs {
class TabDialogManager;
}  // namespace tabs

namespace views {
class ImageView;
class Label;
class Textfield;
class ToggleButton;
class ToggleImageButton;
}  // namespace views

// Standalone Chrome Desktop modal dialog allowing a user to manually enter a
// username and password for a target site and optionally save the credential
// to Google Password Manager.
class RemoteActorManualEntryDialogView : public views::DialogDelegate {
 public:
  struct Params {
    Params();
    Params(Params&&) noexcept;
    Params& operator=(Params&&) noexcept;
    Params(const Params&) = delete;
    Params& operator=(const Params&) = delete;
    ~Params();

    // Non-opaque HTTPS target site origin (formatted for display and used for
    // favicon lookup).
    url::Origin target_origin;
    // Signed-in account email displayed in the footer ("Save to Google
    // Password Manager for <email>"). If empty, displays a generic fallback.
    std::u16string account_email;
    // Initial state of the "Save to GPM" toggle. When `std::nullopt`, the
    // entire "Save to GPM" footer chin is hidden and submit returns
    // `save_to_gpm = false`.
    std::optional<bool> default_save_to_gpm;
  };

  using ResultCallback = password_manager::
      RemoteActorManualEntryDialogController::OnResultCallback;

  // Creates and shows the tab-scoped modal dialog attached to `web_contents`.
  // Returns nullptr without invoking `callback` if `web_contents` is not a
  // regular tab that can currently show modal UI (e.g., while a tab is being
  // dragged or another tab-modal dialog is open). The caller owns the returned
  // dialog (which owns its `views::Widget` via `CLIENT_OWNS_WIDGET`);
  // destroying it closes the dialog.
  static std::unique_ptr<RemoteActorManualEntryDialogView> Show(
      content::WebContents* web_contents,
      Params params,
      ResultCallback callback);

  // `web_contents` may be nullptr (e.g., in unit tests, in which case no site
  // favicon is requested) and is not retained past construction.
  RemoteActorManualEntryDialogView(content::WebContents* web_contents,
                                   Params params,
                                   ResultCallback callback);
  RemoteActorManualEntryDialogView(const RemoteActorManualEntryDialogView&) =
      delete;
  RemoteActorManualEntryDialogView& operator=(
      const RemoteActorManualEntryDialogView&) = delete;
  ~RemoteActorManualEntryDialogView() override;

  // Detaches the owning controller by dropping the result callback prior to
  // synchronous destruction.
  void DetachController();

  // Attaches `widget` (owned via `CLIENT_OWNS_WIDGET`) and installs
  // `MakeCloseSynchronous()` for tests that construct the dialog directly.
  void AttachWidgetForTesting(std::unique_ptr<views::Widget> widget);

  // views::DialogDelegate:
  views::View* GetInitiallyFocusedView() override;
  bool ShouldAllowKeyEventsDuringInputProtection() const override;

  views::Widget* widget_for_testing() { return widget_.get(); }
  views::Textfield* username_textfield_for_testing() {
    return username_textfield_;
  }
  views::Textfield* password_textfield_for_testing() {
    return password_textfield_;
  }
  views::ToggleImageButton* reveal_password_button_for_testing() {
    return reveal_password_button_;
  }
  views::ToggleButton* save_to_gpm_toggle_for_testing() {
    return save_to_gpm_toggle_;
  }
  views::Label* site_domain_label_for_testing() { return site_domain_label_; }
  views::Label* footer_label_for_testing() { return footer_label_; }

 private:
  void ShowTabScopedDialog(tabs::TabDialogManager* manager);
  void AttachWidget(std::unique_ptr<views::Widget> widget);
  bool CanAccept() const;
  void OnWidgetClosed(views::Widget::ClosedReason reason);
  void ResetViewPointers();
  void BuildHeader(views::View* parent, const std::u16string& site_domain);
  void BuildForm(views::View* parent);
  std::unique_ptr<views::ToggleImageButton> CreateRevealPasswordButton();
  std::unique_ptr<views::View> CreateFooterView(
      const std::u16string& account_email,
      bool default_save_to_gpm);
  void RequestSiteFavicon(content::WebContents* web_contents,
                          const url::Origin& target_origin);
  void OnFaviconReady(const favicon_base::FaviconRawBitmapResult& result);
  void UpdateFieldValidationAndAcceptButton();
  void TogglePasswordVisibility();
  void NotifyResult(
      password_manager::RemoteActorManualEntryDialogController::DialogOutcome
          result);

  ResultCallback callback_;
  bool are_passwords_revealed_ = false;
  raw_ptr<views::ImageView> site_favicon_view_ = nullptr;
  raw_ptr<views::Label> site_domain_label_ = nullptr;
  raw_ptr<views::Textfield> username_textfield_ = nullptr;
  raw_ptr<views::Textfield> password_textfield_ = nullptr;
  raw_ptr<views::ToggleImageButton> reveal_password_button_ = nullptr;
  raw_ptr<views::Label> footer_label_ = nullptr;
  raw_ptr<views::ToggleButton> save_to_gpm_toggle_ = nullptr;
  base::CallbackListSubscription username_text_changed_subscription_;
  base::CallbackListSubscription password_text_changed_subscription_;

  base::CancelableTaskTracker favicon_tracker_;
  std::unique_ptr<views::Widget> widget_;
  base::WeakPtrFactory<RemoteActorManualEntryDialogView> weak_ptr_factory_{
      this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_PASSWORDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_VIEW_H_

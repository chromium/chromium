// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_PASSWORDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_CONTROLLER_H_
#define CHROME_BROWSER_UI_PASSWORDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_CONTROLLER_H_

#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "components/password_manager/core/browser/password_string.h"
#include "url/origin.h"

namespace content {
class WebContents;
}  // namespace content

class RemoteActorManualEntryDialogView;

namespace password_manager {

// Result submitted by the user from the browser-process manual credential
// entry dialog.
struct RemoteActorManualEntryDialogResult {
  RemoteActorManualEntryDialogResult();
  RemoteActorManualEntryDialogResult(
      RemoteActorManualEntryDialogResult&&) noexcept;
  RemoteActorManualEntryDialogResult& operator=(
      RemoteActorManualEntryDialogResult&&) noexcept;
  RemoteActorManualEntryDialogResult(
      const RemoteActorManualEntryDialogResult&) = delete;
  RemoteActorManualEntryDialogResult& operator=(
      const RemoteActorManualEntryDialogResult&) = delete;
  ~RemoteActorManualEntryDialogResult();

  std::u16string username;
  PasswordString password;
  // Final state of the "Save to GPM" toggle in Chrome's native dialog, or
  // false when the toggle is hidden.
  bool save_to_gpm = false;
};

// Reason a manual credential entry dialog closed without submitting a
// credential.
enum class RemoteActorManualEntryDialogDismissReason {
  // The user cancelled or dismissed the dialog (or it was torn down while
  // open).
  kCancelled,
  // The dialog could not be shown (e.g. null WebContents or missing
  // TabDialogManager / host widget).
  kFailedToShow,
};

// Controller for the browser-process dialog allowing a user to manually enter
// a credential for a target site and share it with a remote actor.
//
// Plaintext credentials are collected strictly inside browser-process UI and
// never cross back into the renderer process.
class RemoteActorManualEntryDialogController {
 public:
  // Outcome of the manual entry dialog: either the user-submitted credential
  // (plus save preference) or the dismiss reason if closed without submitting.
  using DialogOutcome =
      base::expected<RemoteActorManualEntryDialogResult,
                     RemoteActorManualEntryDialogDismissReason>;
  using OnResultCallback = base::OnceCallback<void(DialogOutcome)>;

  // `web_contents` may be nullptr in tests; when non-null, a weak reference is
  // retained. `target_origin` must be a non-opaque HTTPS origin.
  // `default_save_to_gpm` controls the "Save to GPM" footer toggle:
  // `std::nullopt` hides the toggle completely, while `true`/`false` shows it
  // initialized ON/OFF.
  RemoteActorManualEntryDialogController(
      content::WebContents* web_contents,
      url::Origin target_origin,
      std::optional<bool> default_save_to_gpm,
      OnResultCallback callback);
  RemoteActorManualEntryDialogController(
      const RemoteActorManualEntryDialogController&) = delete;
  RemoteActorManualEntryDialogController& operator=(
      const RemoteActorManualEntryDialogController&) = delete;
  virtual ~RemoteActorManualEntryDialogController();

  // Shows the Desktop Views manual credential entry dialog.
  virtual void Show();

  const url::Origin& target_origin() const { return target_origin_; }
  std::optional<bool> default_save_to_gpm() const {
    return default_save_to_gpm_;
  }

  RemoteActorManualEntryDialogView* view_for_testing() { return view_.get(); }

 protected:
  void Complete(DialogOutcome result);

 private:
  void OnDialogResult(DialogOutcome result);

  base::WeakPtr<content::WebContents> web_contents_;
  url::Origin target_origin_;
  // Initial state of the "Save to GPM" toggle, or `std::nullopt` when the
  // toggle and footer are hidden.
  std::optional<bool> default_save_to_gpm_;
  OnResultCallback callback_;
  bool show_called_ = false;
  std::unique_ptr<RemoteActorManualEntryDialogView> view_;
  base::WeakPtrFactory<RemoteActorManualEntryDialogController>
      weak_ptr_factory_{this};
};

}  // namespace password_manager

#endif  // CHROME_BROWSER_UI_PASSWORDS_REMOTE_ACTOR_MANUAL_ENTRY_DIALOG_CONTROLLER_H_

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_MANUAL_AUTH_FLOW_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_MANUAL_AUTH_FLOW_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/passwords/remote_actor_manual_entry_dialog_controller.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_manual_authentication_result.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "url/origin.h"

class Profile;

namespace content {
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace password_manager {

class PasswordStoreInterface;
class RemoteActorCredentialSavingController;

// Encapsulates a single Desktop `RequestAgentManualAuthentication` flow:
// checking the user's "Never saved" list, showing the browser-process manual
// credential entry dialog, and uploading/saving the submitted credential.
class RemoteActorManualAuthFlow {
 public:
  // Factory callback type used to create the manual authentication dialog.
  using DialogFactory = base::RepeatingCallback<
      std::unique_ptr<RemoteActorManualEntryDialogController>(
          content::WebContents* web_contents,
          const url::Origin& target_origin,
          std::optional<bool> default_save_to_gpm,
          RemoteActorManualEntryDialogController::OnResultCallback callback)>;
  using ResultCallback =
      base::OnceCallback<void(RemoteActorManualAuthenticationResult)>;

  static DialogFactory CreateDefaultDialogFactory();

  // Checks profile availability, enterprise actor policy, account identity
  // (collapsing OTR / signed-out / mismatch into `kAccountMismatch`), and
  // per-profile `PasswordManagerBlocklist` in the anti-oracle ordering
  // required by `RequestAgentManualAuthentication`. `target_origin` must not
  // be opaque. Returns `std::nullopt` when access is allowed.
  static std::optional<RemoteActorManualAuthenticationResult>
  CheckAccessAndPolicy(Profile* profile,
                       RemoteActorType actor_type,
                       std::string_view gaia_id,
                       const url::Origin& target_origin);

  // `render_frame_host` must outlive this instance, and `dialog_factory` must
  // be non-null.
  RemoteActorManualAuthFlow(content::RenderFrameHost& render_frame_host,
                            DialogFactory dialog_factory);
  RemoteActorManualAuthFlow(const RemoteActorManualAuthFlow&) = delete;
  RemoteActorManualAuthFlow& operator=(const RemoteActorManualAuthFlow&) =
      delete;
  ~RemoteActorManualAuthFlow();

  // Starts the manual authentication flow. Must be called at most once, after
  // Mojo preconditions, user activation, tab visibility, and
  // `CheckAccessAndPolicy()` have succeeded.
  void Start(RemoteActorType actor_type,
             std::string gaia_id,
             url::Origin target_origin,
             std::string task_id,
             bool default_save_to_gpm,
             ResultCallback callback);

  // Returns true once the user has submitted the dialog and the saving
  // controller is uploading or saving the credential.
  bool HasInFlightSave() const;

  bool IsActive() const;

 private:
  struct Request;
  class NeverSavedChecker;

  void OnNeverSavedChecked(Request request,
                           const PasswordStoreInterface* queried_store,
                           bool is_never_saved);
  void ShowDialog(content::WebContents* web_contents,
                  Request request,
                  std::optional<bool> initial_save_to_gpm);
  void OnDialogResult(
      Request request,
      RemoteActorManualEntryDialogController::DialogOutcome dialog_result);
  void OnSaveCompleted(ResultCallback callback,
                       std::string gaia_id,
                       bool caller_default_save_to_gpm,
                       std::optional<bool> initial_save_to_gpm,
                       bool submitted_save_to_gpm,
                       RemoteActorCredentialSavingResult result);
  void Finish(ResultCallback callback,
              RemoteActorManualAuthenticationResult result);

  const raw_ref<content::RenderFrameHost> render_frame_host_;
  DialogFactory dialog_factory_;
  bool has_started_ = false;
  // Set while a started flow has not yet logged its terminal outcome; cleared
  // in `Finish()` so destruction before completion logs `kCancelled` once.
  std::optional<RemoteActorType> active_actor_type_;
  std::unique_ptr<NeverSavedChecker> never_saved_checker_;
  std::unique_ptr<RemoteActorManualEntryDialogController> dialog_controller_;
  std::unique_ptr<RemoteActorCredentialSavingController> save_controller_;

  // Must stay last so pending child callbacks are invalidated before the
  // controllers and lookup helper are destroyed.
  base::WeakPtrFactory<RemoteActorManualAuthFlow> weak_ptr_factory_{this};
};

}  // namespace password_manager

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_MANUAL_AUTH_FLOW_H_

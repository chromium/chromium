// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_ALL_PASSWORDS_BOTTOM_SHEET_CONTROLLER_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_ALL_PASSWORDS_BOTTOM_SHEET_CONTROLLER_H_

#include <vector>

#include "base/barrier_callback.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "base/types/pass_key.h"
#include "base/types/strong_alias.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-forward.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_store/password_store_backend_error.h"
#include "components/password_manager/core/browser/password_store/password_store_consumer.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "ui/gfx/native_ui_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace password_manager {
class PasswordManagerClient;
class PasswordManagerDriver;
}  // namespace password_manager

namespace safe_browsing {
class PasswordReuseDetectionManagerClient;
}

namespace content {
class WebContents;
}  // namespace content

class AllPasswordsBottomSheetView;
class Profile;

// This class gets credentials and creates AllPasswordsBottomSheetView.
class AllPasswordsBottomSheetController
    : public password_manager::PasswordStoreConsumer {
 public:
  using RequestsToFillPassword =
      base::StrongAlias<struct RequestsToFillPasswordTag, bool>;

  // No-op constructor for tests.
  AllPasswordsBottomSheetController(
      base::PassKey<class AllPasswordsBottomSheetControllerTest>,
      content::WebContents* web_contents,
      std::unique_ptr<AllPasswordsBottomSheetView> view,
      base::WeakPtr<password_manager::PasswordManagerDriver> driver,
      password_manager::PasswordStoreInterface* profile_store,
      password_manager::PasswordStoreInterface* account_store,
      base::OnceCallback<void()> dismissal_callback,
      autofill::mojom::FocusedFieldType focused_field_type,
      password_manager::PasswordManagerClient* client,
      safe_browsing::PasswordReuseDetectionManagerClient*
          password_reuse_detection_manager_client);

  AllPasswordsBottomSheetController(
      content::WebContents* web_contents,
      password_manager::PasswordStoreInterface* profile_store,
      password_manager::PasswordStoreInterface* account_store,
      base::OnceCallback<void()> dismissal_callback,
      autofill::mojom::FocusedFieldType focused_field_type);
  ~AllPasswordsBottomSheetController() override;
  AllPasswordsBottomSheetController(const AllPasswordsBottomSheetController&) =
      delete;
  AllPasswordsBottomSheetController& operator=(
      const AllPasswordsBottomSheetController&) = delete;

  // Returns true if `driver` is non-null, active, supported, committed to
  // `expected_origin` with a valid cryptographic URL, `is_secure_site` is true
  // (the main frame's committed security level is SECURE), and `client` allows
  // filling.
  static bool CanFillTargetFrame(
      password_manager::PasswordManagerDriver* driver,
      const password_manager::PasswordManagerClient& client,
      const url::Origin& expected_origin,
      bool is_secure_site);

  // PasswordStoreConsumer:
  void OnGetPasswordStoreResultsOrErrorFrom(
      password_manager::PasswordStoreInterface* store,
      base::expected<std::vector<password_manager::StoredCredential>,
                     password_manager::PasswordStoreBackendError>
          results_or_error) override;

  // Instructs AllPasswordsBottomSheetView to show the credentials to the user.
  void Show();

  // Informs the controller that the user has made a selection.
  void OnCredentialSelected(const std::u16string username,
                            const std::u16string password,
                            RequestsToFillPassword requests_to_fill_password);

  // The Profile associated with the displayed web contents.
  Profile* GetProfile();

  // The web page view containing the focused field.
  gfx::NativeView GetNativeView();

  // Called from the view when the user dismisses the BottomSheet
  // consumes |dismissal_callback|.
  void OnDismiss();

  // Returns the URL of `frame_origin_`.
  GURL GetFrameOriginUrl();

 private:
  // Called when the biometric re-auth completes. |password| is the password
  // to be filled and |auth_succeded| is the authentication result.
  void OnReauthCompleted(const std::u16string& password, bool auth_succeeded);

  // Fills the password into the focused field.
  void FillPassword(const std::u16string& password);

  // Returns true if `driver_` is still valid, active on `frame_origin_`, and
  // the page/client still allow filling.
  bool IsTargetFrameFillable() const;

  void OnResultFromAllStoresReceived(
      std::vector<std::vector<password_manager::PasswordForm>> results);

  // The controller takes |view_| ownership.
  std::unique_ptr<AllPasswordsBottomSheetView> view_;

  // This controller doesn't take |web_contents_| ownership.
  // This controller is attached to this |web_contents_| lifetime. It will be
  // destroyed if |web_contents_| is destroyed.
  raw_ptr<content::WebContents> web_contents_ = nullptr;

  // The controller doesn't take |store_| ownership.
  raw_ptr<password_manager::PasswordStoreInterface> profile_store_;
  raw_ptr<password_manager::PasswordStoreInterface> account_store_;

  // Allows to aggregate GetAllLogins results from multiple stores.
  base::RepeatingCallback<void(std::vector<password_manager::PasswordForm>)>
      on_password_forms_received_barrier_callback_;

  // A callback method will be consumed when the user dismisses the BottomSheet.
  base::OnceCallback<void()> dismissal_callback_;

  // Either |driver_| is created and owned by this controller or received in
  // constructor specified for tests.
  base::WeakPtr<password_manager::PasswordManagerDriver> driver_;

  // Authenticator used to trigger a biometric re-auth before password filling.
  std::unique_ptr<device_reauth::DeviceAuthenticator> authenticator_;

  // The type of field on which the user is focused, e.g. PASSWORD.
  autofill::mojom::FocusedFieldType focused_field_type_;

  // The PasswordManagerClient associated with the current |web_contents_|.
  // Used to get a pointer to a BiometricAuthenticator.
  raw_ptr<password_manager::PasswordManagerClient> client_ = nullptr;

  // The passwordReuseDetectionManagerClient associated with the current
  // |web_contents_|. Used to tell `PasswordReuseDetectionManager` that a
  // password has been reused.
  raw_ptr<safe_browsing::PasswordReuseDetectionManagerClient>
      password_reuse_detection_manager_client_ = nullptr;

  // The origin of the frame at the time this controller was created.
  url::Origin frame_origin_;

  base::WeakPtrFactory<AllPasswordsBottomSheetController> weak_ptr_factory_{
      this};
};

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_ALL_PASSWORDS_BOTTOM_SHEET_CONTROLLER_H_

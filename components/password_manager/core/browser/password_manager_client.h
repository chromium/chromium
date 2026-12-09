// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_MANAGER_CLIENT_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_MANAGER_CLIENT_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/types/optional_ref.h"
#include "base/types/strong_alias.h"
#include "build/build_config.h"
#include "components/autofill/core/common/language_code.h"
#include "components/autofill/core/common/password_generation_util.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/password_manager/core/browser/credentials_filter.h"
#include "components/password_manager/core/browser/hsts_query.h"
#include "components/password_manager/core/browser/http_auth_manager.h"
#include "components/password_manager/core/browser/leak_detection_dialog_utils.h"
#include "components/password_manager/core/browser/manage_passwords_referrer.h"
#include "components/password_manager/core/browser/password_cross_domain_confirmation_popup_controller.h"
#include "components/password_manager/core/browser/password_store/actionable_error.h"
#include "components/password_manager/core/browser/password_store/password_store_backend_error.h"
#include "components/password_manager/core/browser/undo_password_change_controller.h"
#include "components/password_manager/core/browser/webauthn_credentials_delegate.h"
#include "components/profile_metrics/browser_profile_type.h"
#include "components/safe_browsing/buildflags.h"
#include "net/cert/cert_status_flags.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || \
    BUILDFLAG(IS_CHROMEOS)
#include "base/i18n/rtl.h"
#include "components/password_manager/core/browser/password_cross_domain_confirmation_popup_controller.h"
#include "ui/gfx/geometry/rect_f.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) ||
        // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_ANDROID)
#include "components/password_manager/core/browser/first_cct_page_load_passwords_ukm_recorder.h"
#endif  // BUILDFLAG(IS_ANDROID)

class PrefService;

namespace affiliations {
class AffiliationService;
}  // namespace affiliations

namespace autofill {
class AutofillCrowdsourcingManager;
class LogManager;
}  // namespace autofill

namespace favicon {
class FaviconService;
}

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace signin {
class IdentityManager;
}  // namespace signin

namespace signin_metrics {
enum class AccessPoint;
}  // namespace signin_metrics

namespace syncer {
class SyncService;
}  // namespace syncer

namespace trusted_vault {
enum class TrustedVaultUserActionTriggerForUMA;
}  // namespace trusted_vault

namespace url {
class Origin;
}

class GURL;

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE) || BUILDFLAG(IS_IOS)
namespace safe_browsing {
class PasswordProtectionService;
}
#endif

namespace device_reauth {
class DeviceAuthAvailabilityChecker;
class DeviceAuthenticator;
}  // namespace device_reauth

namespace version_info {
enum class Channel;
}

namespace webauthn {
#if BUILDFLAG(IS_ANDROID)
class WebAuthnCredManDelegate;
#endif  // BUILDFLAG(IS_ANDROID)
}  // namespace webauthn

namespace metrics {
class ProfileMetricsService;
}  // namespace metrics

namespace password_manager {

class FieldInfoManager;
#if BUILDFLAG(IS_ANDROID)
class FirstCctPageLoadPasswordsUkmRecorder;
#endif  // BUILDFLAG(IS_ANDROID)
class HttpAuthManager;
enum class LeakDetectionInitiator;
class OtpManager;
class PasswordChangeServiceInterface;
class PasswordFeatureManager;
class PasswordFormManagerForUI;
class PasswordManagerDriver;
class PasswordManagerInterface;
class PasswordManagerMetricsRecorder;
class PasswordRequirementsService;
class PasswordReuseManager;
class PasswordStoreInterface;
class WebAuthnCredentialsDelegate;
struct StoredCredential;
struct PasswordForm;

enum class ErrorMessageFlowType { kSaveFlow, kFillFlow };

// An abstraction of operations that depend on the embedders (e.g. Chrome)
// environment. PasswordManagerClient is instantiated once per WebContents.
// Main frame w.r.t WebContents refers to the primary main frame so usages of
// main frame here are also referring to the primary main frame.
class PasswordManagerClient {
 public:
  using CredentialsCallback = base::OnceCallback<void(const PasswordForm*)>;
  using ReauthSucceeded = base::StrongAlias<class ReauthSucceededTag, bool>;

  PasswordManagerClient() = default;

  PasswordManagerClient(const PasswordManagerClient&) = delete;
  PasswordManagerClient& operator=(const PasswordManagerClient&) = delete;

  virtual ~PasswordManagerClient() = default;

  // Convenience helper that calls the 2-argument version with std::nullopt.
  // TODO(crbug.com/523735038): Clean up the helper and remove the `url`
  // fallback parameter from the 2-argument version.
  bool IsSavingAndFillingEnabled(const url::Origin& origin) const;

  // Is saving new data for password autofill and filling of saved data enabled
  // for the current profile and page? For example, saving is disabled in
  // Incognito mode. `origin` describes the origin to save the password for.
  //
  // Opaque origins (e.g., sandboxed iframes or data URLs) are blocked from
  // saving and filling for security reasons.
  // For an interim period, this behavior is gated by a kill-switch
  // (`kBlockOpaqueOriginPasswordFilling`). During that period, continue to
  // pass `url` if `url != origin.GetURL()`.
  virtual bool IsSavingAndFillingEnabled(
      const url::Origin& origin,
      base::optional_ref<const GURL> url) const;

  // Checks if filling is enabled on the current page.
  // Convenience helper that calls the 2-argument version with std::nullopt.
  // TODO(crbug.com/523735038): Clean up the helper and remove the `url`
  // fallback parameter from the 2-argument version.
  bool IsFillingEnabled(const url::Origin& origin) const;

  // Checks if filling is enabled on the current page. Filling is disabled in
  // the presence of SSL errors or untrusted active content on a page. `origin`
  // describes the origin to fill the password for.
  //
  // Opaque origins (e.g., sandboxed iframes or data URLs) are blocked from
  // filling for security reasons.
  // For an interim period, this behavior is gated by a kill-switch
  // (`kPasswordBlockOpaqueOrigins`). During that period, continue to pass `url`
  // if `url != origin.GetURL()`.
  //
  // TODO(crbug.com/40685327): This method's name is misleading as it also
  // determines whether saving prompts should be shown.
  virtual bool IsFillingEnabled(const url::Origin& origin,
                                base::optional_ref<const GURL> url) const;

  // Checks if the field was last filled with an OTP.
  virtual bool IsFieldFilledWithOtp(autofill::FormGlobalId form_id,
                                    autofill::FieldGlobalId field_id);

  // Checks if the auto sign-in functionality is enabled.
  virtual bool IsAutoSignInEnabled() const;

  // Informs the embedder of a password form that can be saved or updated in
  // password store if the user allows it. The embedder is not required to
  // prompt the user if it decides that this form doesn't need to be saved or
  // updated. Returns true if the prompt was indeed displayed.
  // There are 3 different cases when |update_password| == true:
  // 1.A change password form was submitted and the user has only one stored
  // credential. Then form_to_save.GetPendingCredentials() should correspond to
  // the unique element from |form_to_save.best_matches_|.
  // 2.A change password form was submitted and the user has more than one
  // stored credential. Then we shouldn't expect anything from
  // form_to_save.GetPendingCredentials() except correct origin, since we don't
  // know which credentials should be updated.
  // 3.A sign-in password form was submitted with a password different from
  // the stored one. In this case form_to_save.IsPasswordOverridden() == true
  // and form_to_save.GetPendingCredentials() should correspond to the
  // credential that was overidden.
  virtual bool PromptUserToSaveOrUpdatePassword(
      std::unique_ptr<PasswordFormManagerForUI> form_to_save,
      bool is_update) = 0;

  // Informs the embedder that the user can move the given |form_to_move| to
  // their account store.
  virtual void PromptUserToMovePasswordToAccount(
      std::unique_ptr<PasswordFormManagerForUI> form_to_move) = 0;

  // Informs the embedder that the user started typing a password and a password
  // prompt should be available on click on the omnibox icon.
  virtual void ShowManualFallbackForSaving(
      std::unique_ptr<PasswordFormManagerForUI> form_to_save,
      bool has_generated_password,
      bool is_update) = 0;

  // Informs the embedder that the user cleared the password field and the
  // fallback for password saving should be not available.
  virtual void HideManualFallbackForSaving() = 0;

  // Informs the embedder that the focus changed to a different input in the
  // same frame (e.g. tabbed from email to password field).
  virtual void FocusedInputChanged(
      PasswordManagerDriver* driver,
      autofill::FieldRendererId focused_field_id,
      autofill::mojom::FocusedFieldType focused_field_type) = 0;

  // Informs the embedder of a password forms that the user should choose from.
  // Returns true if the prompt is indeed displayed. If the prompt is not
  // displayed, returns false and does not call |callback|.
  // |callback| should be invoked with the chosen form.
  virtual bool PromptUserToChooseCredentials(
      std::vector<std::unique_ptr<PasswordForm>> local_forms,
      const url::Origin& origin,
      CredentialsCallback callback) = 0;

#if BUILDFLAG(IS_ANDROID)
  // Shows the error message that suggests the user to sign in to "save" or
  // "use" passwords, depending on the |flow_type|. If the |error_type|
  // indicates that signing in again won't help, the message won't be shown.
  virtual void ShowPasswordManagerErrorMessage(
      ErrorMessageFlowType flow_type,
      password_manager::PasswordStoreBackendErrorType error_type);

  // Instructs the client to show a keyboard replacing surface UI (e.g.
  // TouchToFill).
  virtual void ShowKeyboardReplacingSurface(
      PasswordManagerDriver* driver,
      const autofill::PasswordSuggestionRequest& request);
#endif

  // Checks whether user re-authentication should be triggered before password
  // filling.
  virtual bool IsReauthBeforeFillingRequired(
      device_reauth::DeviceAuthAvailabilityChecker* checker);

  // TODO(crbug.com/568405852): Remove with `kDeviceReauthRefactor`.
  virtual bool IsReauthBeforeFillingRequiredLegacy(
      device_reauth::DeviceAuthenticator* authenticator);

  // Creates a `DeviceAuthAvailabilityChecker`, or returns null if device auth
  // isn't supported on this platform (e.g. Linux).
  virtual std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker>
  GetDeviceAuthAvailabilityChecker();

  // Creates a `DeviceAuthenticator`, or returns null if device auth isn't
  // supported on this platform (e.g. Linux).
  virtual std::unique_ptr<device_reauth::DeviceAuthenticator>
  GetDeviceAuthenticator();

  // Informs the embedder that the user has requested to generate a
  // password in the focused password field.
  virtual void GeneratePassword(
      autofill::password_generation::PasswordGenerationType type);

  // Informs the embedder that automatic signing in just happened. The form
  // returned to the site is |local_forms[0]|. |local_forms| contains all the
  // local credentials for the site. |origin| is a URL of the site the user was
  // auto signed in to.
  virtual void NotifyUserAutoSignin(
      std::vector<std::unique_ptr<PasswordForm>> local_forms,
      const url::Origin& origin) = 0;

  // Inform the embedder that automatic signin would have happened if the user
  // had been through the first-run experience to ensure their opt-in. |form|
  // contains the PasswordForm that would have been delivered.
  virtual void NotifyUserCouldBeAutoSignedIn(
      std::unique_ptr<PasswordForm> form) = 0;

  // Inform the embedder that the user signed in with a saved credential.
  // |submitted_manager| contains the form used and allows to move credentials.
  virtual void NotifySuccessfulLoginWithExistingPassword(
      std::unique_ptr<password_manager::PasswordFormManagerForUI>
          submitted_manager) = 0;

  // Informs that a successful login has just happened.
  // TODO(crbug.com/40215916): Remove when the TimeToSuccessfulLogin metric is
  // deprecated.
  virtual void NotifyOnSuccessfulLogin(
      const std::u16string& submitted_username) {}

  // Informs that that Keychain is not available.
  virtual void NotifyKeychainError() = 0;

  // Informs that a credential filled by Touch To Fill can be submitted.
  // TODO(crbug.com/40215916): Remove when the TimeToSuccessfulLogin metric is
  // deprecated.
  virtual void StartSubmissionTrackingAfterTouchToFill(
      const std::u16string& filled_username) {}

  // Informs that a successful submission didn't happen after Touch To Fill
  // (e.g. a submission failed, a user edited an input field manually).
  // TODO(crbug.com/40215916): Remove when the TimeToSuccessfulLogin metric is
  // deprecated.
  virtual void ResetSubmissionTrackingAfterTouchToFill() {}

  // True if there is a Password Change ongoing in the tab.
  virtual bool IsPasswordChangeOngoing() = 0;

  // Inform the embedder that the site called 'store()'.
  virtual void NotifyStorePasswordCalled() = 0;

  // Update the CredentialCache used to display fetched credentials in the UI.
  // Currently only implemented on Android.
  virtual void UpdateCredentialCache(
      const url::Origin& origin,
      base::span<const PasswordForm> best_matches,
      bool is_blocklisted,
      std::optional<PasswordStoreBackendError> backend_error);

  // Called when a password is saved in an automated fashion. Embedder may
  // inform the user that this save has occurred.
  virtual void AutomaticPasswordSave(
      std::unique_ptr<PasswordFormManagerForUI> saved_form_manager,
      bool is_update_confirmation) = 0;

  // Called when a password is autofilled. |best_matches| contains the
  // PasswordForm into which a password was filled: the client may choose to
  // save this to the PasswordStore, for example. |origin| is the origin of the
  // form into which a password was filled. |federated_matches| are the stored
  // federated matches relevant to the filled form, this argument may be empty.
  // They are never filled, but might be needed in the UI, for example. Default
  // implementation is a noop. |was_autofilled_on_pageload| contains information
  // if password form was autofilled on pageload.
  virtual void PasswordWasAutofilled(
      base::span<const StoredCredential> best_matches,
      const url::Origin& origin,
      base::span<const StoredCredential> federated_matches,
      bool was_autofilled_on_pageload);

  // Sends username/password from |preferred_match| for filling in the http auth
  // prompt.
  virtual void AutofillHttpAuth(const PasswordForm& preferred_match,
                                const PasswordFormManagerForUI* form_manager);

  // Informs the embedder that user credentials were leaked.
  virtual void NotifyUserCredentialsWereLeaked(LeakedPasswordDetails details);

  // Gets prefs associated with this embedder.
  virtual PrefService* GetPrefs() const = 0;

  // Returns the ProfileMetricsService associated with this client.
  virtual metrics::ProfileMetricsService* GetProfileMetricsService() = 0;

  // Gets local state prefs.
  virtual PrefService* GetLocalStatePrefs() const = 0;

  // Gets the sync service associated with this client.
  virtual const syncer::SyncService* GetSyncService() const = 0;

  // Returns the current sync or trusted vault error state that requires user
  // action, or ActionableError::kNoError if there is none.
  virtual ActionableError GetActionableError() const;

  // Starts trusted vault key retrieval for the primary account. `trigger`
  // specifies the UI surface that initiated the flow for UMA metrics tracking.
  // The default implementation is a no-op (e.g. on Android where retrieval is
  // platform-mediated).
  virtual void StartTrustedVaultKeyRetrieval(
      trusted_vault::TrustedVaultUserActionTriggerForUMA trigger);

  // Opens the UI allowing the user to enter their custom sync passphrase to
  // decrypt synced data. The default implementation is a no-op.
  virtual void StartSyncPassphraseDecryption();

  // Gets the affiliation service associated with this client.
  virtual affiliations::AffiliationService* GetAffiliationService() = 0;

  // Returns the profile PasswordStore associated with this instance.
  virtual PasswordStoreInterface* GetProfilePasswordStore() const = 0;

  // Returns the account PasswordStore associated with this instance.
  virtual PasswordStoreInterface* GetAccountPasswordStore() const = 0;

  // Returns the PasswordReuseManager associated with this instance.
  virtual PasswordReuseManager* GetPasswordReuseManager() const = 0;

  // Returns the PasswordChangeServiceInterface associated with this instance.
  virtual PasswordChangeServiceInterface* GetPasswordChangeService() const = 0;

  // Returns true if last navigation page had HTTP error i.e 5XX or 4XX
  virtual bool WasLastNavigationHTTPError() const;

  // Obtains the cert status for the main frame.
  // The WebContents only has a primary main frame, so MainFrame here refers to
  // the primary main frame.
  virtual net::CertStatus GetMainFrameCertStatus() const;

  // Shows the dialog where the user can accept or decline the global autosignin
  // setting as a first run experience.
  virtual void PromptUserToEnableAutosignin();

  // If this browsing session should not be persisted.
  virtual bool IsOffTheRecord() const;

  // Returns the profile type of the session.
  virtual profile_metrics::BrowserProfileType GetProfileType() const;

  // Returns the PasswordManager associated with this client. The non-const
  // version calls the const one.
  PasswordManagerInterface* GetPasswordManager();
  virtual const PasswordManagerInterface* GetPasswordManager() const;

  // Returns the PasswordFeatureManager associated with this client. The
  // non-const version calls the const one.
  PasswordFeatureManager* GetPasswordFeatureManager();
  virtual const PasswordFeatureManager* GetPasswordFeatureManager() const;

  // Returns the HttpAuthManager associated with this client.
  virtual HttpAuthManager* GetHttpAuthManager();

  // Returns the OtpManager associated with this client.
  virtual OtpManager* GetOtpManager();

  // Returns the AutofillCrowdsourcingManager for votes uploading.
  virtual autofill::AutofillCrowdsourcingManager*
  GetAutofillCrowdsourcingManager();

  // Returns true if the main frame URL has a secure origin.
  // The WebContents only has a primary main frame, so MainFrame here refers to
  // the primary main frame.
  virtual bool IsCommittedMainFrameSecure() const;

  // Returns the committed main frame URL.
  virtual const GURL& GetLastCommittedURL() const = 0;

  // Returns last committed origin of the main frame.
  virtual url::Origin GetLastCommittedOrigin() const = 0;

  // Use this to filter credentials before handling them in password manager.
  virtual const CredentialsFilter* GetStoreResultFilter() const = 0;

  // Returns a LogManager instance (for chrome://password-manager-internals).
  // Note that the return value may change over the lifetime of a
  // PasswordManagerClient from null to non-null, so callers should not store
  // the result of this function, but call GetCurrentLogManager() again instead.
  // - May return null if logging is disabled (but a non null return value does
  // not guarantee that logging is enabled).
  // - May return null for platforms that don't support this.
  virtual autofill::LogManager* GetCurrentLogManager();

  // Record that we saw a password field on this page.
  virtual void AnnotateNavigationEntry(bool has_password_field);

  // Returns the current best guess as to the page's display language.
  virtual autofill::LanguageCode GetPageLanguage() const;

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE) || BUILDFLAG(IS_IOS)
  // Return the PasswordProtectionService associated with this instance.
  virtual safe_browsing::PasswordProtectionService*
  GetPasswordProtectionService() const = 0;
#endif

  // Triggers a survey to ask the user about their experience regarding
  // personalization features in Chrome. When triggering happens, the survey
  // dialog will be displayed with a 5s delay. This survey should be triggered
  // after form submissions. `filling_assistance` should be a human-readable
  // string that is sent to the server in addition to the survey answers (PSD).
  virtual void TriggerPersonalizationAndTrustSurvey(
      std::string_view filling_assistance);

#if defined(ON_FOCUS_PING_ENABLED) && BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  // Checks the safe browsing reputation of the webpage when the
  // user focuses on a username/password field. This is used for reporting
  // only, and won't trigger a warning.
  virtual void CheckSafeBrowsingReputation(const GURL& form_action,
                                           const GURL& frame_url) = 0;
#endif

  // If the feature is enabled send an event to the enterprise reporting
  // connector server indicating that the user signed in to a website.
  virtual void MaybeReportEnterpriseLoginEvent(
      const GURL& url,
      bool is_federated,
      const url::SchemeHostPort& federated_origin,
      const std::u16string& login_user_name) const {}

  // If the feature is enabled send an event to the enterprise reporting
  // connector server indicating that the user has some leaked credentials.
  // |identities| contains the (url, username) pairs for each leaked identity.
  virtual void MaybeReportEnterprisePasswordBreachEvent(
      const std::vector<std::pair<GURL, std::u16string>>& identities) const {}

  // Gets a ukm::SourceId that is associated with the WebContents object
  // and its last committed main frame navigation.
  virtual ukm::SourceId GetUkmSourceId() = 0;

  // Gets a metrics recorder for the currently committed navigation.
  // As PasswordManagerMetricsRecorder submits metrics on destruction, a new
  // instance will be returned for each committed navigation. A caller must not
  // hold on to the pointer. This method returns a nullptr if the client
  // does not support metrics recording.
  virtual PasswordManagerMetricsRecorder* GetMetricsRecorder() = 0;

#if BUILDFLAG(IS_ANDROID)
  // Returns a metrics recorder created specifically for the first CCT page
  // load. This can return nullptr if the current tab is not a CCT, or if
  // the user already navigated away from the first page.
  // It records metrics on destruction, which happens on the first navigation
  // away from the first loaded page. Callers should  not hold on to the
  // pointer.
  virtual FirstCctPageLoadPasswordsUkmRecorder*
  GetFirstCctPageLoadUkmRecorder() = 0;

  // Signals that a password form eligible for saving was submitted. Note that
  // this gets called for form submissions that might not necessarily be
  // successful logins.
  virtual void PotentialSaveFormSubmitted() = 0;
#endif
  // Gets the PasswordRequirementsService associated with the client. It is
  // valid that this method returns a nullptr if the PasswordRequirementsService
  // has not been implemented for a specific platform or the context is an
  // incognito context. Callers should guard against this.
  virtual PasswordRequirementsService* GetPasswordRequirementsService();

  // Returns the favicon service used to retrieve icons for an origin.
  virtual favicon::FaviconService* GetFaviconService();

  // Returns the identity manager for profile.
  virtual signin::IdentityManager* GetIdentityManager() = 0;
  virtual const signin::IdentityManager* GetIdentityManager() const = 0;

  // Returns the field info manager for profile.
  virtual password_manager::FieldInfoManager* GetFieldInfoManager() const;

  // Returns a pointer to the URLLoaderFactory owned by the storage partition of
  // the current profile.
  virtual scoped_refptr<network::SharedURLLoaderFactory>
  GetURLLoaderFactory() = 0;

  // Returns a pointer to the NetworkContext owned by the storage partition of
  // the current profile.
  virtual network::mojom::NetworkContext* GetNetworkContext() const;

  // Causes all live PasswordFormManager objects to query the password store
  // again. Results in updating the fill information on the page.
  virtual void UpdateFormManagers() {}

  // Causes a navigation to the manage passwords page.
  virtual void NavigateToManagePasswordsPage(ManagePasswordsReferrer referrer) {
  }

#if BUILDFLAG(IS_ANDROID)
  virtual void NavigateToManagePasskeysPage(ManagePasswordsReferrer referrer) {}
#endif

  virtual bool IsIsolationForPasswordSitesEnabled() const = 0;

  // Returns true if the current page is to the new tab page.
  virtual bool IsNewTabPage() const = 0;

  // Returns true if the current page is eligible for inline passkey QR code
  // sign-in (i.e. a primary Chrome sign-in page).
  virtual bool IsPageEligibleForInlineQrCodeSignin() const;

  // Returns the WebAuthnCredentialsDelegate for the given driver, if available.
  virtual WebAuthnCredentialsDelegate* GetWebAuthnCredentialsDelegateForDriver(
      PasswordManagerDriver* driver);

#if BUILDFLAG(IS_ANDROID)
  // Returns the WebAuthnCredManDelegate for the driver.
  virtual webauthn::WebAuthnCredManDelegate*
  GetWebAuthnCredManDelegateForDriver(PasswordManagerDriver* driver);

  // Marks all credentials that have been loaded for this page and have been
  // received via the password sharing feature as notified.
  virtual void MarkSharedCredentialsAsNotified(const url::Origin& origin);
#endif  // BUILDFLAG(IS_ANDROID)

  // Returns the Chrome channel for the installation.
  virtual version_info::Channel GetChannel() const;

  // Refreshes password manager settings stored in prefs.
  virtual void RefreshPasswordManagerSettingsIfNeeded() const;

  virtual void TriggerSignIn(signin_metrics::AccessPoint access_point) const;

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || \
    BUILDFLAG(IS_CHROMEOS)
  // Shows the bubble with the details of the `form`.
  virtual void OpenPasswordDetailsBubble(
      const password_manager::PasswordForm& form) = 0;

  // Possibly shows a promo priming the user to engage with password saving,
  // based on the current URL.
  virtual void MaybeShowSavePasswordPrimingPromo(const url::Origin& origin) = 0;

#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) ||
        // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_IOS)
  // Creates and show the cross domain confirmation popup.
  virtual std::unique_ptr<PasswordCrossDomainConfirmationPopupController>
  ShowCrossDomainConfirmationPopup(const gfx::RectF& element_bounds,
                                   base::i18n::TextDirection text_direction,
                                   const GURL& domain,
                                   const std::u16string& password_hostname,
                                   bool show_warning_text,
                                   base::OnceClosure confirmation_callback) = 0;
#endif  // !BUILDFLAG(IS_IOS)

  virtual password_manager::LeakDetectionInitiator GetLeakDetectionInitiator();

  virtual UndoPasswordChangeController* GetUndoPasswordChangeController();

  // Returns true if an actor task is actively actuating on the tab/web state.
  virtual bool IsActorTaskActive() const;

  // Returns true if an actor task is associated with the tab/web state,
  // including when paused or interrupted.
  virtual bool HasActorTaskOnTab() const;

  // Notifies the client that a password fill event occurred.
  virtual void OnPasswordFilled(PasswordManagerDriver* driver);
};

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_MANAGER_CLIENT_H_

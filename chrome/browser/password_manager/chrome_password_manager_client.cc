// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/chrome_password_manager_client.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/types/optional_util.h"
#include "base/uuid.h"
#include "base/values.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/affiliations/affiliation_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/critical_actions/critical_action_factory.h"
#include "chrome/browser/device_reauth/chrome_device_authenticator_factory.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/history/history_tab_helper.h"
#include "chrome/browser/metrics/profile_metrics_service_factory.h"
#include "chrome/browser/password_manager/chrome_password_change_service.h"
#include "chrome/browser/password_manager/chrome_webauthn_credentials_delegate.h"
#include "chrome/browser/password_manager/chrome_webauthn_credentials_delegate_factory.h"
#include "chrome/browser/password_manager/factories/account_password_store_factory.h"
#include "chrome/browser/password_manager/factories/field_info_manager_factory.h"
#include "chrome/browser/password_manager/factories/password_manager_settings_service_factory.h"
#include "chrome/browser/password_manager/factories/password_reuse_manager_factory.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/browser/password_manager/password_change_service_factory.h"
#include "chrome/browser/password_manager/password_manager_critical_action_logger.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/ssl/stateful_ssl_host_state_delegate_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/browser/ui/hats/hats_service.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/browser/ui/passwords/password_cross_domain_confirmation_popup_controller_impl.h"
#include "chrome/browser/ui/passwords/password_generation_popup_controller_impl.h"
#include "chrome/browser/ui/passwords/passwords_client_ui_delegate.h"
#include "chrome/browser/ui/passwords/passwords_model_delegate.h"
#include "chrome/browser/ui/passwords/ui_utils.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/webauthn/authenticator_request_window.h"
#include "chrome/common/channel_info.h"
#include "chrome/grit/generated_resources.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/content/browser/renderer_data_validation.h"
#include "components/autofill/content/browser/renderer_forms_from_browser_form.h"
#include "components/autofill/core/browser/autofill_server_prediction.h"
#include "components/autofill/core/browser/foundations/scoped_autofill_managers_observation.h"
#include "components/autofill/core/browser/integrators/password_manager/password_manager_autofill_helper_delegate.h"
#include "components/autofill/core/browser/logging/log_manager.h"
#include "components/autofill/core/browser/logging/log_router.h"
#include "components/autofill/core/common/autofill_util.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/autofill/core/common/password_generation_util.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/browsing_data/content/browsing_data_helper.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/critical_actions/core/browser/critical_action_service.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/no_state_prefetch/browser/no_state_prefetch_contents.h"
#include "components/password_manager/content/browser/bad_message.h"
#include "components/password_manager/content/browser/content_password_manager_driver.h"
#include "components/password_manager/content/browser/content_password_manager_driver_factory.h"
#include "components/password_manager/content/browser/content_password_manager_util.h"
#include "components/password_manager/content/browser/form_meta_data.h"
#include "components/password_manager/content/browser/password_manager_log_router_factory.h"
#include "components/password_manager/content/browser/password_requirements_service_factory.h"
#include "components/password_manager/core/browser/browser_save_password_progress_logger.h"
#include "components/password_manager/core/browser/credential_manager_impl.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/hsts_query.h"
#include "components/password_manager/core/browser/http_auth_manager.h"
#include "components/password_manager/core/browser/http_auth_manager_impl.h"
#include "components/password_manager/core/browser/leak_detection_dialog_utils.h"
#include "components/password_manager/core/browser/passkey_credential.h"
#include "components/password_manager/core/browser/password_bubble_experiment.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_manager_for_ui.h"
#include "components/password_manager/core/browser/password_manager_blocklist_policy.h"
#include "components/password_manager/core/browser/password_manager_constants.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_manager_setting.h"
#include "components/password_manager/core/browser/password_manager_settings_service.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_requirements_service.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_backend_error.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_store/password_store_util.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/password_sync_util.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/policy/core/browser/url_list/url_blocklist_manager.h"
#include "components/prefs/pref_service.h"
#include "components/profile_metrics/browser_profile_type.h"
#include "components/safe_browsing/buildflags.h"
#include "components/security_interstitials/content/stateful_ssl_host_state_delegate.h"
#include "components/sessions/content/content_record_password_state.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/site_isolation/site_isolation_policy.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/tabs/public/tab_interface.h"
#include "components/translate/core/browser/translate_manager.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/ssl_host_state_delegate.h"
#include "content/public/browser/ssl_status.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/url_constants.h"
#include "extensions/buildflags/buildflags.h"
#include "net/base/url_util.h"
#include "net/cert/cert_status_flags.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "chrome/browser/safe_browsing/advanced_protection/advanced_protection_status_manager.h"
#include "chrome/browser/safe_browsing/advanced_protection/advanced_protection_status_manager_factory.h"
#include "chrome/browser/safe_browsing/password_protection/chrome_password_protection_service.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/android/tab_web_contents_delegate_android.h"
#include "chrome/browser/keyboard_accessory/android/manual_filling_controller.h"
#include "chrome/browser/keyboard_accessory/android/password_accessory_controller.h"
#include "chrome/browser/password_manager/android/account_chooser_dialog_android.h"
#include "chrome/browser/password_manager/android/auto_signin_first_run_dialog_android.h"
#include "chrome/browser/password_manager/android/auto_signin_prompt_controller.h"
#include "chrome/browser/password_manager/android/cred_man_controller.h"
#include "chrome/browser/password_manager/android/credential_leak_controller_android.h"
#include "chrome/browser/password_manager/android/first_cct_page_load_marker.h"
#include "chrome/browser/password_manager/android/grouped_affiliations/acknowledge_grouped_credential_sheet_bridge.h"
#include "chrome/browser/password_manager/android/grouped_affiliations/acknowledge_grouped_credential_sheet_controller.h"
#include "chrome/browser/password_manager/android/password_checkup_launcher_helper_impl.h"
#include "chrome/browser/password_manager/android/password_generation_controller.h"
#include "chrome/browser/password_manager/android/password_manager_error_message_helper_bridge_impl.h"
#include "chrome/browser/password_manager/android/password_manager_launcher_android.h"
#include "chrome/browser/password_manager/android/password_manager_ui_util_android.h"
#include "chrome/browser/touch_to_fill/password_manager/password_generation/android/touch_to_fill_password_generation_controller.h"
#include "chrome/browser/touch_to_fill/password_manager/touch_to_fill_password_manager_credential_delegate.h"  // nogncheck
#include "chrome/browser/touch_to_fill/password_manager/touch_to_fill_password_manager_view.h"
#include "components/password_manager/content/browser/keyboard_replacing_surface_visibility_controller_impl.h"
#include "components/password_manager/core/browser/credential_cache.h"
#include "components/password_manager/core/browser/password_credential_filler_impl.h"
#include "components/webauthn/android/webauthn_cred_man_delegate.h"
#include "components/webauthn/android/webauthn_cred_man_delegate_factory.h"
#include "ui/android/window_android.h"
#else  // BUILDFLAG(IS_ANDROID)
#include "chrome/browser/password_manager/factories/password_counter_factory.h"
#include "chrome/browser/sync/sync_ui_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "components/password_manager/core/browser/password_counter.h"
#include "components/policy/core/common/features.h"
#include "components/trusted_vault/trusted_vault_client.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/autofill/autofill_suggestion_controller_utils.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/password_manager/core/browser/password_suggestion_generator.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/common/constants.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
#include "chrome/browser/enterprise/connectors/reporting/event_initiator_utils.h"
#include "chrome/browser/enterprise/connectors/reporting/reporting_event_router_factory.h"
#include "components/enterprise/connectors/core/reporting_event_router.h"
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/dice_tab_helper.h"
#include "chrome/browser/signin/dice_web_signin_interceptor_factory.h"
#endif

#if BUILDFLAG(IS_ANDROID)
using password_manager::CredentialCache;
using password_manager::PasswordCredentialFillerImpl;
#endif

using autofill::TransformToRootCoordinates;
using autofill::mojom::FocusedFieldType;
using autofill::password_generation::PasswordGenerationType;
using password_manager::BadMessageReason;
using password_manager::CheckFrameActiveAndNotPrerendering;
using password_manager::ContentPasswordManagerDriverFactory;
using password_manager::FieldInfoManager;
using password_manager::PasswordForm;
using password_manager::PasswordManagerClientHelper;
using password_manager::PasswordManagerDriver;
using password_manager::PasswordManagerMetricsRecorder;
using password_manager::PasswordManagerSetting;
using password_manager::PasswordManagerSettingsService;
using password_manager::PasswordStoreBackendError;
using password_manager::metrics_util::PasswordType;
using sessions::SerializedNavigationEntry;

// Shorten the name to spare line breaks. The code provides enough context
// already.
using Logger = autofill::SavePasswordProgressLogger;

namespace {

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
constexpr char kPasswordBreachEntryTrigger[] = "PASSWORD_ENTRY";
#endif

// Returns true if `origin` is cryptographic and its host either had a TLS
// certificate error allow exception granted or honored in this session, or
// currently has an active certificate allow exception in `storage_partition`.
bool HasCertErrorForOrigin(StatefulSSLHostStateDelegate& ssl_delegate,
                           content::StoragePartition* storage_partition,
                           const url::Origin& origin) {
  return GURL::SchemeIsCryptographic(origin.scheme()) &&
         (ssl_delegate.HadCertAllowExceptionInSession(origin.host(),
                                                      storage_partition) ||
          ssl_delegate.HasCertAllowException(origin.host(), storage_partition));
}

// Returns true if either the primary main frame's origin or the target `origin`
// is cryptographic and is associated with a TLS certificate error allow
// exception (active, or granted/honored earlier in this session). This covers
// documents such as same-origin `blob:` or `about:blank` that inherit an HTTPS
// origin without carrying the original `NavigationEntry`'s
// `SSLStatus::cert_status`, as well as subframes and same-session popups whose
// host had a certificate error exception.
bool HasHostCertErrorState(content::WebContents& web_contents,
                           Profile& profile,
                           const url::Origin& origin) {
  if (!base::FeatureList::IsEnabled(
          password_manager::features::kPasswordBlockCertErrorExceptions)) {
    return false;
  }
  StatefulSSLHostStateDelegate* ssl_delegate =
      StatefulSSLHostStateDelegateFactory::GetForProfile(&profile);
  if (!ssl_delegate) {
    return false;
  }
  content::RenderFrameHost* main_frame = web_contents.GetPrimaryMainFrame();
  content::StoragePartition* storage_partition =
      main_frame->GetStoragePartition();
  return HasCertErrorForOrigin(*ssl_delegate, storage_partition,
                               main_frame->GetLastCommittedOrigin()) ||
         HasCertErrorForOrigin(*ssl_delegate, storage_partition, origin);
}

// Returns true if the last committed primary main-frame page ran active
// content that makes it unsafe to release credentials: content loaded with
// certificate errors, or mixed content allowed by a user site setting.
//
// Also queries `SSLHostStateDelegate` directly because same-origin `blob:` and
// `about:blank` documents inherit the HTTPS origin without `SSLManager`
// copying `RAN_CONTENT_WITH_CERT_ERRORS` onto their `NavigationEntry`.
bool DidMainFrameRunUnsafeContent(content::WebContents& web_contents,
                                  Profile& profile) {
  if (!base::FeatureList::IsEnabled(
          password_manager::features::kPasswordBlockInsecureContent)) {
    return false;
  }
  const url::Origin& origin =
      web_contents.GetPrimaryMainFrame()->GetLastCommittedOrigin();
  if (!GURL::SchemeIsCryptographic(origin.scheme())) {
    return false;
  }
  content::NavigationEntry* entry =
      web_contents.GetController().GetLastCommittedEntry();
  const int content_status = entry ? entry->GetSSL().content_status : 0;
  content::SSLHostStateDelegate* ssl_delegate =
      profile.GetSSLHostStateDelegate();

  const bool ran_content_with_cert_errors =
      (content_status & content::SSLStatus::RAN_CONTENT_WITH_CERT_ERRORS) ||
      (ssl_delegate &&
       ssl_delegate->DidHostRunInsecureContent(
           origin.host(), content::SSLHostStateDelegate::CERT_ERRORS_CONTENT));
  if (ran_content_with_cert_errors) {
    return true;
  }

  const bool ran_mixed_content =
      (content_status & content::SSLStatus::RAN_INSECURE_CONTENT) ||
      (ssl_delegate &&
       ssl_delegate->DidHostRunInsecureContent(
           origin.host(), content::SSLHostStateDelegate::MIXED_CONTENT));
  if (!ran_mixed_content) {
    return false;
  }

  // Block mixed content only when allowed by the user's site setting, keeping
  // administrator policy (InsecureContentAllowedForUrls) and local-network
  // WebSockets working.
  content_settings::SettingInfo info;
  const ContentSetting setting =
      CHECK_DEREF(HostContentSettingsMapFactory::GetForProfile(&profile))
          .GetContentSetting(origin.GetURL(), GURL(),
                             ContentSettingsType::MIXEDSCRIPT, &info);
  return setting == CONTENT_SETTING_ALLOW &&
         info.source == content_settings::SettingSource::kUser;
}

}  // namespace

// static
void ChromePasswordManagerClient::CreateForWebContents(
    content::WebContents* contents) {
  if (FromWebContents(contents)) {
    return;
  }

  contents->SetUserData(
      UserDataKey(),
      base::WrapUnique(new ChromePasswordManagerClient(contents)));
}

// static
void ChromePasswordManagerClient::BindPasswordGenerationDriver(
    mojo::PendingAssociatedReceiver<autofill::mojom::PasswordGenerationDriver>
        receiver,
    content::RenderFrameHost* rfh) {
  // [spec] https://wicg.github.io/anonymous-iframe/#spec-autofill
  if (rfh->IsCredentialless()) {
    return;
  }
  auto* web_contents = content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents) {
    return;
  }
  auto* tab_helper = ChromePasswordManagerClient::FromWebContents(web_contents);
  if (!tab_helper) {
    return;
  }
  // The `PasswordGenerationDriver` handlers that use a driver `CHECK` that
  // `rfh` has a `ContentPasswordManagerDriver`. Drop the binding if the factory
  // refuses to create one (e.g. PDF renderer processes or unsupported fenced
  // frames).
  if (!password_manager::ContentPasswordManagerDriver::GetForRenderFrameHost(
          rfh)) {
    return;
  }
  tab_helper->password_generation_driver_receivers_.Bind(rfh,
                                                         std::move(receiver));
}

ChromePasswordManagerClient::~ChromePasswordManagerClient() = default;

bool ChromePasswordManagerClient::IsSavingAndFillingEnabled(
    const url::Origin& origin,
    base::optional_ref<const GURL> url) const {
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kEnableAutomation)) {
    // Disable the password saving UI for automated tests. It obscures the
    // page, and there is no API to access (or dismiss) UI bubbles/infobars.
    return false;
  }
  password_manager::PasswordManagerSettingsService* settings_service =
      PasswordManagerSettingsServiceFactory::GetForProfile(GetProfile());
  return settings_service &&
         settings_service->IsSettingEnabled(
             PasswordManagerSetting::kOfferToSavePasswords) &&
         !IsOffTheRecord() && IsFillingEnabled(origin, url);
}

bool ChromePasswordManagerClient::IsFillingEnabled(
    const url::Origin& origin,
    base::optional_ref<const GURL> url) const {
  if (origin.opaque() &&
      base::FeatureList::IsEnabled(
          password_manager::features::kPasswordBlockOpaqueOrigins)) {
    return false;
  }

  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  // Guest profiles don't have PasswordStore at all, so filling should be
  // disabled for them.
  if (!profile || profile->IsGuestSession()) {
    return false;
  }

  // Filling is impossible if password store in unavailable.
  if (!GetProfilePasswordStore()) {
    return false;
  }

  const bool ssl_errors =
      net::IsCertStatusError(GetMainFrameCertStatus()) ||
      HasHostCertErrorState(*web_contents(), *profile, origin);
  // Evaluated before `IsPasswordManagementEnabledForCurrentPage()`, which must
  // stay last in the `return` expressions below due to its Safe Browsing
  // delayed-warning observer side effect.
  const bool ran_unsafe_content =
      DidMainFrameRunUnsafeContent(*web_contents(), *profile);
  autofill::LogManager* log_manager = GetOrCreateLogManager();
  if (log_manager && log_manager->IsLoggingActive()) {
    password_manager::BrowserSavePasswordProgressLogger logger(log_manager);
    logger.LogBoolean(Logger::STRING_SSL_ERRORS_PRESENT, ssl_errors);
  }

  if (url && !base::FeatureList::IsEnabled(
                 password_manager::features::kPasswordBlockOpaqueOrigins)) {
    return !ssl_errors && !ran_unsafe_content &&
           IsPasswordManagementEnabledForCurrentPage(*url);
  }
  return !ssl_errors && !ran_unsafe_content &&
         IsPasswordManagementEnabledForCurrentPage(origin.GetURL());
}

bool ChromePasswordManagerClient::IsFieldFilledWithOtp(
    autofill::FormGlobalId form_id,
    autofill::FieldGlobalId field_id) {
  auto* autofill_client =
      autofill::ContentAutofillClient::FromWebContents(web_contents());
  if (!autofill_client) {
    return false;
  }
  auto* helper = autofill_client->GetPasswordManagerAutofillHelper();
  if (!helper) {
    return false;
  }
  return helper->IsFieldFilledWithOtp(form_id, field_id);
}

bool ChromePasswordManagerClient::IsAutoSignInEnabled() const {
#if BUILDFLAG(IS_ANDROID)
  if (base::android::device_info::is_automotive()) {
    return false;
  }
#endif
  password_manager::PasswordManagerSettingsService* settings_service =
      PasswordManagerSettingsServiceFactory::GetForProfile(GetProfile());
  return settings_service && settings_service->IsSettingEnabled(
                                 PasswordManagerSetting::kAutoSignIn);
}

void ChromePasswordManagerClient::TriggerPersonalizationAndTrustSurvey(
    std::string_view filling_assistance) {
  if (filling_assistance.empty()) {
    return;
  }

  HatsService* hats_service = HatsServiceFactory::GetForProfile(
      GetProfile(), /*create_if_necessary=*/true);
  if (!hats_service) {
    return;
  }

  hats_service->LaunchDelayedSurveyForWebContents(
      kHatsSurveyTriggerAutofillPersonalizationAndTrustPasswordFilled,
      web_contents(),
      /*timeout_ms=*/5000, /*product_specific_bits_data=*/{},
      {{"Filling assistance", std::string(filling_assistance)}});
}

bool ChromePasswordManagerClient::PromptUserToSaveOrUpdatePassword(
    std::unique_ptr<password_manager::PasswordFormManagerForUI> form_to_save,
    bool update_password) {
#if BUILDFLAG(IS_ANDROID)
  // The metrics are only relevant for cases in which the CCT doesn't have time
  // to show a prompt.
  cct_saving_metrics_recorder_bridge_.reset();
#endif
  // The save password infobar and the password bubble prompt in case of
  // "webby" URLs and do not prompt in case of "non-webby" URLS (e.g. file://).
  if (!CanShowBubbleOnURL(web_contents()->GetLastCommittedURL())) {
    return false;
  }
#if BUILDFLAG(IS_ANDROID)
  if (form_to_save->IsBlocklisted()) {
    autofill::LogManager* log_manager = GetCurrentLogManager();
    if (log_manager && log_manager->IsLoggingActive()) {
      password_manager::BrowserSavePasswordProgressLogger logger(log_manager);
      logger.LogMessage(Logger::STRING_SAVING_BLOCKLISTED_EXPLICITLY);
    }
    return false;
  }

  save_update_password_message_delegate_.DisplaySaveUpdatePasswordPrompt(
      web_contents(), std::move(form_to_save), update_password, this);
#else
  PasswordsClientUIDelegate* manage_passwords_ui_controller =
      PasswordsClientUIDelegateFromWebContents(web_contents());
  if (!manage_passwords_ui_controller) {
    return false;
  }
  if (update_password) {
    manage_passwords_ui_controller->OnUpdatePasswordSubmitted(
        std::move(form_to_save));
  } else {
    manage_passwords_ui_controller->OnPasswordSubmitted(
        std::move(form_to_save));
  }
#endif
  return true;
}

void ChromePasswordManagerClient::PromptUserToMovePasswordToAccount(
    std::unique_ptr<password_manager::PasswordFormManagerForUI> form_to_move) {
#if !BUILDFLAG(IS_ANDROID)
  PasswordsClientUIDelegate* manage_passwords_ui_controller =
      PasswordsClientUIDelegateFromWebContents(web_contents());
  if (manage_passwords_ui_controller) {
    manage_passwords_ui_controller->OnShowMoveToAccountBubble(
        std::move(form_to_move));
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ChromePasswordManagerClient::ShowManualFallbackForSaving(
    std::unique_ptr<password_manager::PasswordFormManagerForUI> form_to_save,
    bool has_generated_password,
    bool is_update) {
#if !BUILDFLAG(IS_ANDROID)
  if (!CanShowBubbleOnURL(web_contents()->GetLastCommittedURL())) {
    return;
  }

  PasswordsClientUIDelegate* manage_passwords_ui_controller =
      PasswordsClientUIDelegateFromWebContents(web_contents());
  // There may be no UI controller for ChromeOS login page
  // (see crbug.com/41349753).
  if (manage_passwords_ui_controller) {
    manage_passwords_ui_controller->OnShowManualFallbackForSaving(
        std::move(form_to_save), has_generated_password, is_update);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ChromePasswordManagerClient::HideManualFallbackForSaving() {
#if !BUILDFLAG(IS_ANDROID)
  if (!CanShowBubbleOnURL(web_contents()->GetLastCommittedURL())) {
    return;
  }

  PasswordsClientUIDelegate* manage_passwords_ui_controller =
      PasswordsClientUIDelegateFromWebContents(web_contents());
  // There may be no UI controller for ChromeOS login page
  // (see crbug.com/41349753).
  if (manage_passwords_ui_controller) {
    manage_passwords_ui_controller->OnHideManualFallbackForSaving();
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ChromePasswordManagerClient::FocusedInputChanged(
    PasswordManagerDriver* driver,
    autofill::FieldRendererId focused_field_id,
    autofill::mojom::FocusedFieldType focused_field_type) {
#if BUILDFLAG(IS_ANDROID)
  // If there was a timer waiting for passkeys before showing a bottom sheet,
  // cancel it because the original element is no longer focused.
  wait_for_passkeys_timer_.Stop();

  password_manager::ContentPasswordManagerDriver* content_driver =
      static_cast<password_manager::ContentPasswordManagerDriver*>(driver);
  if (!ShouldAcceptFocusEvent(web_contents(), content_driver,
                              focused_field_type)) {
    return;
  }

  // Suppress keyboard accessory if password store is not available.
  if (GetProfilePasswordStore() == nullptr) {
    return;
  }
  ManualFillingController::GetOrCreate(web_contents())
      ->NotifyFocusedInputChanged(
          {autofill::LocalFrameToken(
               content_driver->render_frame_host()->GetFrameToken().value()),
           focused_field_id},
          focused_field_type);
  GetOrCreatePasswordAccessory()->UpdateCredManReentryUi(focused_field_type);

  if (!content_driver->CanShowAutofillUi()) {
    return;
  }

  // Allow to manually generate password if the field parser suggests the field
  // is a password field.
  bool manual_generation_enabled_on_field =
      (focused_field_type ==
           autofill::mojom::FocusedFieldType::kFillablePasswordField ||
       (autofill::IsFillable(focused_field_type) &&
        content_driver->IsPasswordFieldForPasswordManager(focused_field_id,
                                                          std::nullopt)));

  if (web_contents()->GetFocusedFrame()) {
    GetOrCreatePasswordAccessory()->RefreshSuggestionsForField(
        focused_field_type, manual_generation_enabled_on_field);
  }

  PasswordGenerationController::GetOrCreate(web_contents())
      ->FocusedInputChanged(/*is_field_eligible_for_generation=*/
                            manual_generation_enabled_on_field,
                            content_driver->AsWeakPtrImpl());
#endif  // BUILDFLAG(IS_ANDROID)
}

bool ChromePasswordManagerClient::PromptUserToChooseCredentials(
    std::vector<std::unique_ptr<PasswordForm>> local_forms,
    const url::Origin& origin,
    CredentialsCallback callback) {
  // Set up an intercept callback if the prompt is zero-clickable (e.g. just one
  // form provided).
  CredentialsCallback intercept = base::BindOnce(
      &PasswordManagerClientHelper::OnCredentialsChosen,
      base::Unretained(&helper_), std::move(callback), local_forms.size() == 1);
#if BUILDFLAG(IS_ANDROID)
  // Deletes itself on the event from Java counterpart, when user interacts with
  // dialog.
  AccountChooserDialogAndroid* acccount_chooser_dialog =
      new AccountChooserDialogAndroid(web_contents(), /*client=*/this,
                                      std::move(local_forms), origin,
                                      std::move(intercept));
  return acccount_chooser_dialog->ShowDialog();
#else
  PasswordsClientUIDelegate* manage_passwords_ui_controller =
      PasswordsClientUIDelegateFromWebContents(web_contents());
  if (!manage_passwords_ui_controller) {
    return false;
  }
  return manage_passwords_ui_controller->OnChooseCredentials(
      std::move(local_forms), origin, std::move(intercept));
#endif
}

#if BUILDFLAG(IS_ANDROID)
void ChromePasswordManagerClient::ShowPasswordManagerErrorMessage(
    password_manager::ErrorMessageFlowType flow_type,
    password_manager::PasswordStoreBackendErrorType error_type) {
  if (!password_manager_error_message_delegate_) {
    password_manager_error_message_delegate_ =
        std::make_unique<PasswordManagerErrorMessageDelegate>(
            std::make_unique<PasswordManagerErrorMessageHelperBridgeImpl>());
    password_manager_error_message_delegate_->MaybeDisplayErrorMessage(
        web_contents(), GetPrefs(), flow_type, error_type,
        base::BindOnce(&ChromePasswordManagerClient::ResetErrorMessageDelegate,
                       base::Unretained(this)));
  }
}

password_manager::CredManController::PasskeyDelayCallback
ChromePasswordManagerClient::GetPasskeyDelayCallback(
    base::OnceClosure continue_closure) {
  return base::BindOnce(
      [](base::WeakPtr<ChromePasswordManagerClient> client,
         base::OnceClosure continue_closure,
         base::OnceCallback<void(base::OnceClosure)>
             request_notification_callback) {
        if (client && !client->wait_for_passkeys_timer_.IsRunning()) {
          // The callback has to be split because there are two ways for this
          // to resolve:
          // 1. It times out, in which case the closure passed to the
          //    `timer_` fires, resuming the attempt to show the sheet.
          // 2. Passkeys become available before the timer expires.
          //    In this case the second callback gets invoked, and cancels
          //    the timer.
          auto split_closures =
              base::SplitOnceCallback(std::move(continue_closure));

          client->wait_for_passkeys_timer_.Start(
              FROM_HERE,
              base::Milliseconds(password_manager::features::
                                     kDelaySuggestionsOnAutofocusTimeout.Get()),
              std::move(split_closures.first));

          // If passkeys become available before the timer expires, this
          // closure checks if the timer is still running. If so, it triggers
          // the bottom sheet to show, and cancels the timer so there won't
          // be a second attempt to show it.
          base::OnceClosure passkeys_available_callback = base::BindOnce(
              [](base::WeakPtr<ChromePasswordManagerClient> client,
                 base::OnceClosure continue_closure) {
                if (!client) {
                  return;
                }
                if (client->wait_for_passkeys_timer_.IsRunning()) {
                  client->wait_for_passkeys_timer_.Stop();
                  std::move(continue_closure).Run();
                }
              },
              client, std::move(split_closures.second));

          std::move(request_notification_callback)
              .Run(std::move(passkeys_available_callback));
        }
      },
      weak_ptr_factory_.GetWeakPtr(), std::move(continue_closure));
}

void ChromePasswordManagerClient::ShowKeyboardReplacingSurface(
    password_manager::PasswordManagerDriver* driver,
    const autofill::PasswordSuggestionRequest& request) {
  password_manager::ContentPasswordManagerDriver* content_driver =
      static_cast<password_manager::ContentPasswordManagerDriver*>(driver);

  if (keyboard_replacing_surface_visibility_controller_ &&
      !keyboard_replacing_surface_visibility_controller_->CanBeShown()) {
    if (!keyboard_replacing_surface_visibility_controller_->IsVisible()) {
      content_driver->GetPasswordAutofillManager()->ShowSuggestions(
          request.field);
    }
    return;
  }

  password_manager::CredManController::PasskeyDelayCallback delay_callback;
  if (base::FeatureList::IsEnabled(
          password_manager::features::
              kDelaySuggestionsOnAutofocusWaitingForPasskeys) &&
      request.field.trigger_source ==
          autofill::AutofillSuggestionTriggerSource::
              kPasswordManagerProcessedFocusedField) {
    // A null PasskeyDelayCallback is bound to `continue_closure` to prevent
    // it from delaying again, even if the passkey list has not yet arrived.
    auto continue_closure = base::BindOnce(
        &ChromePasswordManagerClient::ContinueShowKeyboardReplacingSurface,
        weak_ptr_factory_.GetWeakPtr(), driver->AsWeakPtr(), request,
        password_manager::CredManController::PasskeyDelayCallback());
    delay_callback = GetPasskeyDelayCallback(std::move(continue_closure));
  } else if (wait_for_passkeys_timer_.IsRunning()) {
    // If there was an attempt to show the new surface with a different trigger
    // source while waiting for passkey enumeration, stop the timer and
    // proceed without waiting.
    wait_for_passkeys_timer_.Stop();
  }

  ContinueShowKeyboardReplacingSurface(driver->AsWeakPtr(), request,
                                       std::move(delay_callback));
}

void ChromePasswordManagerClient::ContinueShowKeyboardReplacingSurface(
    base::WeakPtr<password_manager::PasswordManagerDriver> weak_driver,
    const autofill::PasswordSuggestionRequest& request,
    password_manager::CredManController::PasskeyDelayCallback delay_callback) {
  if (!weak_driver || !weak_driver->CanShowAutofillUi()) {
    return;
  }

  // The visibility controller is lazily created when showing a surface. If
  // already created, intentionally re-check whether the surface can still be
  // shown to prevent outdated sheets or overwriting an active surface.
  if (keyboard_replacing_surface_visibility_controller_ &&
      !keyboard_replacing_surface_visibility_controller_->CanBeShown()) {
    return;
  }

  // The delay callback gets split because one instance has to be passed to the
  // CredMan controller. If CredMan will not be used, that instance is destroyed
  // without being called.
  auto split_delay_callback =
      base::SplitOnceCallback(std::move(delay_callback));
  password_manager::ContentPasswordManagerDriver* driver =
      static_cast<password_manager::ContentPasswordManagerDriver*>(
          weak_driver.get());
  if (GetOrCreateCredManController()->Show(
          GetWebAuthnCredManDelegateForDriver(weak_driver.get()),
          std::make_unique<PasswordCredentialFillerImpl>(weak_driver, request),
          driver->AsWeakPtrImpl(), request.field.show_webauthn_credentials,
          std::move(split_delay_callback.first))) {
    return;
  }

  auto* webauthn_delegate = GetWebAuthnCredentialsDelegateForDriver(driver);
  base::span<const password_manager::PasskeyCredential> passkeys;
  bool should_show_hybrid_option = false;
  if (webauthn_delegate) {
    webauthn_delegate->NotifyForPasskeysDisplay();
    base::expected<const std::vector<password_manager::PasskeyCredential>*,
                   ChromeWebAuthnCredentialsDelegate::PasskeysUnavailableReason>
        maybe_passkeys = webauthn_delegate->GetPasskeys();
    if (maybe_passkeys.has_value()) {
      passkeys = *maybe_passkeys.value();
      should_show_hybrid_option =
          webauthn_delegate->IsSecurityKeyOrHybridFlowAvailable();
    } else if (!split_delay_callback.second.is_null() &&
               maybe_passkeys.error() ==
                   password_manager::WebAuthnCredentialsDelegate::
                       PasskeysUnavailableReason::kNotReceived) {
      base::OnceCallback<void(base::OnceClosure)> notification_callback =
          base::BindOnce(&password_manager::WebAuthnCredentialsDelegate::
                             RequestNotificationWhenPasskeysReady,
                         webauthn_delegate->AsWeakPtr());

      std::move(split_delay_callback.second)
          .Run(std::move(notification_callback));
      return;
    }
  }

  const PasswordForm* form_to_fill = password_manager_.GetParsedObservedForm(
      driver, request.field.element_id.renderer_id);
  auto ttf_password_manager_credential_delegate =
      std::make_unique<TouchToFillPasswordManagerCredentialDelegate>(
          this, GetDeviceAuthenticator(), webauthn_delegate->AsWeakPtr(),
          std::make_unique<PasswordCredentialFillerImpl>(weak_driver, request),
          form_to_fill, request.field.element_id.renderer_id,
          TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
              should_show_hybrid_option));

  base::span<const password_manager::UiCredential> password_credentials =
      credential_cache_.GetCredentialStore(driver->GetLastCommittedOrigin())
          .GetCredentials();
  std::vector<TouchToFillPasswordManagerView::Credential> credentials;
  credentials.reserve(password_credentials.size() + passkeys.size());
  credentials.insert(credentials.end(), passkeys.begin(), passkeys.end());
  credentials.insert(credentials.end(), password_credentials.begin(),
                     password_credentials.end());

  TouchToFillPasswordManagerController* ttf_controller =
      GetOrCreateTouchToFillPasswordManagerController();
  ttf_controller->InitData(std::move(credentials), driver->AsWeakPtrImpl());
  if (!ttf_controller->Show(std::move(ttf_password_manager_credential_delegate),
                            GetWebAuthnCredManDelegateForDriver(driver))) {
    driver->GetPasswordAutofillManager()->ShowSuggestions(request.field);
  }
}
#endif

bool ChromePasswordManagerClient::IsReauthBeforeFillingRequired(
    device_reauth::DeviceAuthAvailabilityChecker* checker) {
  return IsReauthBeforeFillingRequiredImpl(checker);
}

bool ChromePasswordManagerClient::IsReauthBeforeFillingRequiredLegacy(
    device_reauth::DeviceAuthenticator* authenticator) {
  return IsReauthBeforeFillingRequiredImpl(authenticator);
}

std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker>
ChromePasswordManagerClient::GetDeviceAuthAvailabilityChecker() {
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_CHROMEOS)
  return ChromeDeviceAuthenticatorFactory::CreateAvailabilityChecker();
#else
  return nullptr;
#endif
}

std::unique_ptr<device_reauth::DeviceAuthenticator>
ChromePasswordManagerClient::GetDeviceAuthenticator() {
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_CHROMEOS)
  device_reauth::DeviceAuthParams params(
      base::Seconds(60), device_reauth::DeviceAuthSource::kPasswordManager);

  return ChromeDeviceAuthenticatorFactory::GetForProfile(
      GetProfile(), web_contents()->GetTopLevelNativeWindow(), params);
#else
  return nullptr;
#endif
}

void ChromePasswordManagerClient::GeneratePassword(
    PasswordGenerationType type) {
#if BUILDFLAG(IS_ANDROID)
  PasswordGenerationController* generation_controller =
      PasswordGenerationController::GetIfExisting(web_contents());
  base::WeakPtr<PasswordManagerDriver> driver =
      generation_controller->GetActiveFrameDriver();
  if (!driver) {
    return;
  }
  password_manager::ContentPasswordManagerDriver* content_driver =
      static_cast<password_manager::ContentPasswordManagerDriver*>(
          driver.get());
#else
  password_manager::ContentPasswordManagerDriver* content_driver =
      password_manager::ContentPasswordManagerDriver::GetForRenderFrameHost(
          web_contents()->GetFocusedFrame());
  if (!content_driver) {
    return;
  }
#endif
  // Using unretained pointer is safe because |this| outlives
  // ContentPasswordManagerDriver that holds the connection.
  content_driver->GeneratePassword(base::BindOnce(
      &ChromePasswordManagerClient::GenerationResultAvailable,
      base::Unretained(this), type, content_driver->AsWeakPtrImpl()));
}

void ChromePasswordManagerClient::NotifyUserAutoSignin(
    std::vector<std::unique_ptr<PasswordForm>> local_forms,
    const url::Origin& origin) {
  CHECK(!local_forms.empty(), base::NotFatalUntil::M163);
  helper_.NotifyUserAutoSignin();
#if BUILDFLAG(IS_ANDROID)
  ShowAutoSigninPrompt(web_contents(), local_forms[0]->username_value);
#else
  PasswordsClientUIDelegate* manage_passwords_ui_controller =
      PasswordsClientUIDelegateFromWebContents(web_contents());
  if (manage_passwords_ui_controller) {
    manage_passwords_ui_controller->OnAutoSignin(std::move(local_forms),
                                                 origin);
  }
#endif
}

void ChromePasswordManagerClient::NotifyUserCouldBeAutoSignedIn(
    std::unique_ptr<PasswordForm> form) {
  helper_.NotifyUserCouldBeAutoSignedIn(std::move(form));
}

void ChromePasswordManagerClient::NotifySuccessfulLoginWithExistingPassword(
    std::unique_ptr<password_manager::PasswordFormManagerForUI>
        submitted_manager) {
  helper_.NotifySuccessfulLoginWithExistingPassword(
      std::move(submitted_manager));
}

void ChromePasswordManagerClient::NotifyStorePasswordCalled() {
  helper_.NotifyStorePasswordCalled();
  was_store_ever_called_ = true;
}

bool ChromePasswordManagerClient::IsPasswordChangeOngoing() {
  ChromePasswordChangeService* password_change_service =
      PasswordChangeServiceFactory::GetForProfile(GetProfile());
  if (!password_change_service) {
    return false;
  }

  return password_change_service->GetPasswordChangeDelegate(web_contents()) !=
         nullptr;
}

void ChromePasswordManagerClient::NotifyOnSuccessfulLogin(
    const std::u16string& submitted_username) {
#if BUILDFLAG(IS_ANDROID)
  if (!username_filled_by_touch_to_fill_) {
    return;
  }

  base::TimeDelta delta =
      base::Time::Now() - username_filled_by_touch_to_fill_->second;
  // Filter out unrelated logins.
  if (delta < base::Minutes(1) &&
      username_filled_by_touch_to_fill_->first == submitted_username) {
    UmaHistogramMediumTimes("PasswordManager.TouchToFill.TimeToSuccessfulLogin",
                            delta);
    ukm::builders::TouchToFill_TimeToSuccessfulLogin(GetUkmSourceId())
        .SetTimeToSuccessfulLogin(
            ukm::GetExponentialBucketMinForUserTiming(delta.InMilliseconds()))
        .Record(ukm::UkmRecorder::Get());

    base::UmaHistogramBoolean(
        "PasswordManager.TouchToFill.SuccessfulSubmissionWasObserved", true);
    username_filled_by_touch_to_fill_.reset();
  } else {
    ResetSubmissionTrackingAfterTouchToFill();
  }

#endif  // BUILDFLAG(IS_ANDROID)
}

#if BUILDFLAG(IS_ANDROID)
void ChromePasswordManagerClient::StartSubmissionTrackingAfterTouchToFill(
    const std::u16string& filled_username) {
  username_filled_by_touch_to_fill_ =
      std::make_pair(filled_username, base::Time::Now());
}

void ChromePasswordManagerClient::ResetSubmissionTrackingAfterTouchToFill() {
  if (username_filled_by_touch_to_fill_.has_value()) {
    base::UmaHistogramBoolean(
        "PasswordManager.TouchToFill.SuccessfulSubmissionWasObserved", false);
    username_filled_by_touch_to_fill_.reset();
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

void ChromePasswordManagerClient::UpdateCredentialCache(
    const url::Origin& origin,
    base::span<const PasswordForm> best_matches,
    bool is_blocklisted,
    std::optional<PasswordStoreBackendError> backend_error) {
#if BUILDFLAG(IS_ANDROID)
  credential_cache_.SaveCredentialsAndBlocklistedForOrigin(
      best_matches, CredentialCache::IsOriginBlocklisted(is_blocklisted),
      backend_error, origin);

#endif
}

void ChromePasswordManagerClient::AutomaticPasswordSave(
    std::unique_ptr<password_manager::PasswordFormManagerForUI> saved_form,
    bool is_update_confirmation) {
#if BUILDFLAG(IS_ANDROID)
  generated_password_saved_message_delegate_.ShowPrompt(web_contents(),
                                                        std::move(saved_form));
#else
  PasswordsClientUIDelegate* manage_passwords_ui_controller =
      PasswordsClientUIDelegateFromWebContents(web_contents());
  if (manage_passwords_ui_controller) {
    manage_passwords_ui_controller->OnAutomaticPasswordSave(
        std::move(saved_form), is_update_confirmation);
  }
#endif
}

void ChromePasswordManagerClient::PasswordWasAutofilled(
    base::span<const password_manager::StoredCredential> best_matches,
    const url::Origin& origin,
    base::span<const password_manager::StoredCredential> federated_matches,
    bool was_autofilled_on_pageload) {
#if !BUILDFLAG(IS_ANDROID)
  PasswordsClientUIDelegate* manage_passwords_ui_controller =
      PasswordsClientUIDelegateFromWebContents(web_contents());
  if (!manage_passwords_ui_controller) {
    return;
  }
  manage_passwords_ui_controller->OnPasswordAutofilled(best_matches, origin,
                                                       federated_matches);
#endif
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  if (was_autofilled_on_pageload &&
      !IsAuthenticatorRequestWindowUrl(GetLastCommittedURL()) &&
      password_manager_util::
          ShouldShowBiometricAuthenticationBeforeFillingPromo(this)) {
    manage_passwords_ui_controller->OnBiometricAuthenticationForFilling(
        GetPrefs());
  }
#endif
}

void ChromePasswordManagerClient::AutofillHttpAuth(
    const PasswordForm& preferred_match,
    const password_manager::PasswordFormManagerForUI* form_manager) {
  if (web_contents()->GetVisibility() == content::Visibility::HIDDEN) {
    // Do not autofill credentials if current tab is not visible.
    return;
  }

  CHECK(!form_manager->GetBestMatches().empty());

  // Make a copy of best matches as form_manager is not guaranteed to outlive
  // authentication.
  std::vector<password_manager::StoredCredential> best_matches = base::ToVector(
      form_manager->GetBestMatches(), &password_manager::CloneStoredCredential);

  httpauth_manager_.Autofill(
      preferred_match, form_manager,
      base::BindOnce(&ChromePasswordManagerClient::PasswordWasAutofilled,
                     weak_ptr_factory_.GetWeakPtr(), std::move(best_matches),
                     url::Origin::Create(form_manager->GetURL()),
                     std::vector<password_manager::StoredCredential>(),
                     /*was_autofilled_on_pageload=*/false));
}

void ChromePasswordManagerClient::NotifyUserCredentialsWereLeaked(
    password_manager::LeakedPasswordDetails details) {
#if BUILDFLAG(IS_ANDROID)
  // Do not show the window-scoped modal dialog for a hidden or occluded tab.
  if (web_contents()->GetVisibility() != content::Visibility::VISIBLE) {
    return;
  }
  ui::WindowAndroid* window_android = web_contents()->GetTopLevelNativeWindow();
  if (!window_android) {
    return;
  }
  auto metrics_recorder = std::make_unique<
      password_manager::metrics_util::LeakDialogMetricsRecorder>(
      web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId(),
      password_manager::GetLeakDialogType(details.leak_type));
  const syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(GetProfile());
  // If the leaked credential is stored in the account store, the user should be
  // able to access password check for the account from the leak detection
  // dialog that is about to be shown. If the leaked credential is stored only
  // in the local store, password check for local should be accessible from the
  // dialog.
  std::string account =
      details.in_account_store &&
              password_manager::sync_util::HasChosenToSyncPasswords(
                  sync_service)
          ? sync_service->GetAccountInfo().email
          : "";
  (new CredentialLeakControllerAndroid(
       details.leak_type, details.credentials.url,
       details.credentials.username_value, GetProfile(), window_android,
       std::make_unique<PasswordCheckupLauncherHelperImpl>(),
       std::move(metrics_recorder), std::move(account)))
      ->ShowDialog();
#else   // !BUILDFLAG(IS_ANDROID)
  PasswordsClientUIDelegate* manage_passwords_ui_controller =
      PasswordsClientUIDelegateFromWebContents(web_contents());
  if (manage_passwords_ui_controller) {
    manage_passwords_ui_controller->OnCredentialLeak(std::move(details));
  }
#endif  // BUILDFLAG(IS_ANDROID)
}

void ChromePasswordManagerClient::NotifyKeychainError() {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  PasswordsClientUIDelegate* manage_passwords_ui_controller =
      PasswordsClientUIDelegateFromWebContents(web_contents());
  if (manage_passwords_ui_controller) {
    manage_passwords_ui_controller->OnKeychainError();
  }
#endif
}

PrefService* ChromePasswordManagerClient::GetPrefs() const {
  return GetProfile()->GetPrefs();
}

metrics::ProfileMetricsService*
ChromePasswordManagerClient::GetProfileMetricsService() {
  return ProfileMetricsServiceFactory::GetForProfile(GetProfile());
}

PrefService* ChromePasswordManagerClient::GetLocalStatePrefs() const {
  return g_browser_process->local_state();
}

const syncer::SyncService* ChromePasswordManagerClient::GetSyncService() const {
  if (SyncServiceFactory::HasSyncService(GetProfile())) {
    return SyncServiceFactory::GetForProfile(GetProfile());
  }
  return nullptr;
}

password_manager::ActionableError
ChromePasswordManagerClient::GetActionableError() const {
  return password_manager::GetActionableErrorFromPasswordStores(
      GetAccountPasswordStore(), GetProfilePasswordStore());
}

affiliations::AffiliationService*
ChromePasswordManagerClient::GetAffiliationService() {
  return AffiliationServiceFactory::GetForProfile(GetProfile());
}

password_manager::PasswordStoreInterface*
ChromePasswordManagerClient::GetProfilePasswordStore() const {
  // Always use EXPLICIT_ACCESS as the password manager checks IsOffTheRecord
  // itself when it shouldn't access the PasswordStore.
  return ProfilePasswordStoreFactory::GetForProfile(
             GetProfile(), ServiceAccessType::EXPLICIT_ACCESS)
      .get();
}

password_manager::PasswordStoreInterface*
ChromePasswordManagerClient::GetAccountPasswordStore() const {
  // Always use EXPLICIT_ACCESS as the password manager checks IsOffTheRecord
  // itself when it shouldn't access the PasswordStore.
  return AccountPasswordStoreFactory::GetForProfile(
             GetProfile(), ServiceAccessType::EXPLICIT_ACCESS)
      .get();
}

password_manager::PasswordReuseManager*
ChromePasswordManagerClient::GetPasswordReuseManager() const {
  return PasswordReuseManagerFactory::GetForProfile(GetProfile());
}

password_manager::PasswordChangeServiceInterface*
ChromePasswordManagerClient::GetPasswordChangeService() const {
  return PasswordChangeServiceFactory::GetForProfile(GetProfile());
}

bool ChromePasswordManagerClient::WasLastNavigationHTTPError() const {
  CHECK(web_contents(), base::NotFatalUntil::M163);

  std::unique_ptr<password_manager::BrowserSavePasswordProgressLogger> logger;
  autofill::LogManager* log_manager = GetOrCreateLogManager();
  if (log_manager && log_manager->IsLoggingActive()) {
    logger =
        std::make_unique<password_manager::BrowserSavePasswordProgressLogger>(
            log_manager);
    logger->LogMessage(Logger::STRING_WAS_LAST_NAVIGATION_HTTP_ERROR_METHOD);
  }

  content::NavigationEntry* entry =
      web_contents()->GetController().GetVisibleEntry();
  if (!entry) {
    return false;
  }
  int http_status_code = entry->GetHttpStatusCode();

  if (logger) {
    logger->LogNumber(Logger::STRING_HTTP_STATUS_CODE, http_status_code);
  }

  if (http_status_code >= 400 && http_status_code < 600) {
    return true;
  }
  return false;
}

net::CertStatus ChromePasswordManagerClient::GetMainFrameCertStatus() const {
  content::NavigationEntry* entry =
      web_contents()->GetController().GetLastCommittedEntry();
  if (!entry) {
    return 0;
  }
  return entry->GetSSL().cert_status;
}

void ChromePasswordManagerClient::PromptUserToEnableAutosignin() {
#if BUILDFLAG(IS_ANDROID)
  // Dialog is deleted by the Java counterpart after user interacts with it.
  AutoSigninFirstRunDialogAndroid* auto_signin_first_run_dialog =
      new AutoSigninFirstRunDialogAndroid(web_contents());
  auto_signin_first_run_dialog->ShowDialog();
#else
  PasswordsClientUIDelegate* manage_passwords_ui_controller =
      PasswordsClientUIDelegateFromWebContents(web_contents());
  if (manage_passwords_ui_controller) {
    manage_passwords_ui_controller->OnPromptEnableAutoSignin();
  }
#endif
}

bool ChromePasswordManagerClient::IsOffTheRecord() const {
  return web_contents()->GetBrowserContext()->IsOffTheRecord();
}

profile_metrics::BrowserProfileType
ChromePasswordManagerClient::GetProfileType() const {
  content::BrowserContext* browser_context =
      web_contents()->GetBrowserContext();
  return profile_metrics::GetBrowserProfileType(browser_context);
}

const password_manager::PasswordManagerInterface*
ChromePasswordManagerClient::GetPasswordManager() const {
  return &password_manager_;
}

const password_manager::PasswordFeatureManager*
ChromePasswordManagerClient::GetPasswordFeatureManager() const {
  return &password_feature_manager_;
}

password_manager::HttpAuthManager*
ChromePasswordManagerClient::GetHttpAuthManager() {
  return &httpauth_manager_;
}

autofill::AutofillCrowdsourcingManager*
ChromePasswordManagerClient::GetAutofillCrowdsourcingManager() {
  if (auto* client =
          autofill::ContentAutofillClient::FromWebContents(web_contents())) {
    return &client->GetCrowdsourcingManager();
  }
  return nullptr;
}

bool ChromePasswordManagerClient::IsCommittedMainFrameSecure() const {
  return network::IsOriginPotentiallyTrustworthy(
      web_contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin());
}

const GURL& ChromePasswordManagerClient::GetLastCommittedURL() const {
  return web_contents()->GetLastCommittedURL();
}

url::Origin ChromePasswordManagerClient::GetLastCommittedOrigin() const {
  CHECK(web_contents(), base::NotFatalUntil::M163);
  return web_contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin();
}
const password_manager::CredentialsFilter*
ChromePasswordManagerClient::GetStoreResultFilter() const {
  return &credentials_filter_;
}

autofill::LogManager* ChromePasswordManagerClient::GetCurrentLogManager() {
  return GetOrCreateLogManager();
}

autofill::LogManager* ChromePasswordManagerClient::GetOrCreateLogManager()
    const {
  if (!log_manager_ && log_router_ && log_router_->HasReceivers()) {
    ContentPasswordManagerDriverFactory* driver_factory = GetDriverFactory();
    log_manager_ = autofill::LogManager::Create(
        log_router_, base::BindRepeating(&ContentPasswordManagerDriverFactory::
                                             RequestSendLoggingAvailability,
                                         base::Unretained(driver_factory)));
    driver_factory->RequestSendLoggingAvailability();
  }
  return log_manager_.get();
}

void ChromePasswordManagerClient::AnnotateNavigationEntry(
    bool has_password_field) {
  content::NavigationEntry* entry =
      web_contents()->GetController().GetLastCommittedEntry();
  if (!entry) {
    return;
  }

  SerializedNavigationEntry::PasswordState old_state =
      sessions::GetPasswordStateFromNavigation(entry);

  SerializedNavigationEntry::PasswordState new_state =
      (has_password_field ? SerializedNavigationEntry::HAS_PASSWORD_FIELD
                          : SerializedNavigationEntry::NO_PASSWORD_FIELD);

  if (new_state > old_state) {
    SetPasswordStateInNavigation(new_state, entry);
    if (HistoryTabHelper* history_tab_helper =
            HistoryTabHelper::FromWebContents(web_contents())) {
      history_tab_helper->OnPasswordStateUpdated(new_state);
    }
  }
}

autofill::LanguageCode ChromePasswordManagerClient::GetPageLanguage() const {
  auto* translate_manager =
      ChromeTranslateClient::GetManagerFromWebContents(web_contents());
  if (translate_manager) {
    return autofill::LanguageCode(
        translate_manager->GetLanguageState()->source_language());
  }
  return autofill::LanguageCode();
}

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
safe_browsing::PasswordProtectionService*
ChromePasswordManagerClient::GetPasswordProtectionService() const {
  return safe_browsing::ChromePasswordProtectionService::
      GetPasswordProtectionService(GetProfile());
}
#endif

#if defined(ON_FOCUS_PING_ENABLED) && BUILDFLAG(SAFE_BROWSING_AVAILABLE)
void ChromePasswordManagerClient::CheckSafeBrowsingReputation(
    const GURL& form_action,
    const GURL& frame_url) {
  safe_browsing::PasswordProtectionService* pps =
      GetPasswordProtectionService();
  if (pps) {
    pps->MaybeStartPasswordFieldOnFocusRequest(
        web_contents(), web_contents()->GetLastCommittedURL(), form_action,
        frame_url);
  }
}
#endif  // defined(ON_FOCUS_PING_ENABLED) && BUILDFLAG(SAFE_BROWSING_AVAILABLE)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
void ChromePasswordManagerClient::MaybeReportEnterpriseLoginEvent(
    const GURL& url,
    bool is_federated,
    const url::SchemeHostPort& federated_origin,
    const std::u16string& login_user_name) const {
  enterprise_connectors::ReportingEventRouter* router =
      enterprise_connectors::ReportingEventRouterFactory::GetForBrowserContext(
          GetProfile());
  if (!router) {
    return;
  }

  // The router is responsible for checking if the reporting of this event type
  // is enabled by the admin.
  router->OnLoginEvent(
      url, is_federated, federated_origin, login_user_name,
      enterprise_connectors::GetActiveEventInitiatorInfo(web_contents()));
}

void ChromePasswordManagerClient::MaybeReportEnterprisePasswordBreachEvent(
    const std::vector<std::pair<GURL, std::u16string>>& identities) const {
  enterprise_connectors::ReportingEventRouter* router =
      enterprise_connectors::ReportingEventRouterFactory::GetForBrowserContext(
          GetProfile());
  if (!router) {
    return;
  }

  // The router is responsible for checking if the reporting of this event type
  // is enabled by the admin.
  router->OnPasswordBreach(kPasswordBreachEntryTrigger, identities);
}
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) ||  BUILDFLAG(IS_ANDROID)

ukm::SourceId ChromePasswordManagerClient::GetUkmSourceId() {
  return web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
}

PasswordManagerMetricsRecorder*
ChromePasswordManagerClient::GetMetricsRecorder() {
  if (!metrics_recorder_) {
    metrics_recorder_.emplace(GetUkmSourceId());
  }
  return base::OptionalToPtr(metrics_recorder_);
}

#if BUILDFLAG(IS_ANDROID)
password_manager::FirstCctPageLoadPasswordsUkmRecorder*
ChromePasswordManagerClient::GetFirstCctPageLoadUkmRecorder() {
  if (first_cct_page_load_metrics_recorder_) {
    return first_cct_page_load_metrics_recorder_.get();
  }
  return nullptr;
}

void ChromePasswordManagerClient::PotentialSaveFormSubmitted() {
  TabAndroid* tab_android = TabAndroid::FromWebContents(web_contents());
  if (!tab_android || !tab_android->IsCustomTab()) {
    return;
  }
  // If the recorder existed already, it means that the session it was
  // recording was not the latest form submission in the tab so it wouldn't
  // have been recording metrics anyway.Its intended that we destroy and
  // recreate a new recorder here.
  cct_saving_metrics_recorder_bridge_ =
      CctPasswordSavingMetricsRecorderBridge::MaybeCreate(web_contents());
  if (cct_saving_metrics_recorder_bridge_) {
    cct_saving_metrics_recorder_bridge_->OnPotentialSaveFormSubmitted();
  }
}
#endif

password_manager::PasswordRequirementsService*
ChromePasswordManagerClient::GetPasswordRequirementsService() {
  return password_manager::PasswordRequirementsServiceFactory::
      GetForBrowserContext(
          Profile::FromBrowserContext(web_contents()->GetBrowserContext()));
}

favicon::FaviconService* ChromePasswordManagerClient::GetFaviconService() {
  return FaviconServiceFactory::GetForProfile(
      GetProfile(), ServiceAccessType::EXPLICIT_ACCESS);
}

signin::IdentityManager* ChromePasswordManagerClient::GetIdentityManager() {
  return IdentityManagerFactory::GetForProfile(
      GetProfile()->GetOriginalProfile());
}

const signin::IdentityManager* ChromePasswordManagerClient::GetIdentityManager()
    const {
  return IdentityManagerFactory::GetForProfile(
      GetProfile()->GetOriginalProfile());
}

FieldInfoManager* ChromePasswordManagerClient::GetFieldInfoManager() const {
  return FieldInfoManagerFactory::GetForProfile(GetProfile());
}

scoped_refptr<network::SharedURLLoaderFactory>
ChromePasswordManagerClient::GetURLLoaderFactory() {
  return GetProfile()
      ->GetDefaultStoragePartition()
      ->GetURLLoaderFactoryForBrowserProcess();
}

network::mojom::NetworkContext* ChromePasswordManagerClient::GetNetworkContext()
    const {
  return GetProfile()->GetDefaultStoragePartition()->GetNetworkContext();
}

void ChromePasswordManagerClient::UpdateFormManagers() {
  password_manager_.UpdateFormManagers();
}

void ChromePasswordManagerClient::NavigateToManagePasswordsPage(
    password_manager::ManagePasswordsReferrer referrer) {
#if BUILDFLAG(IS_ANDROID)
  password_manager_launcher::ShowPasswordSettings(web_contents(), referrer,
                                                  /*manage_passkeys=*/false);
#else
  auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents());
  BrowserWindowInterface* browser =
      tab ? tab->GetBrowserWindowInterface() : nullptr;
  if (!browser) {
    browser = GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser();
  }
  ::NavigateToManagePasswordsPage(browser, referrer);
#endif
}

void ChromePasswordManagerClient::OnPasswordFilled(
    password_manager::PasswordManagerDriver* driver) {
  if (critical_action_logger_) {
    critical_action_logger_->MaybeLogCriticalAction(
        critical_actions::ActionType::kGooglePasswordManager, driver);
  }
}

#if BUILDFLAG(IS_ANDROID)
void ChromePasswordManagerClient::NavigateToManagePasskeysPage(
    password_manager::ManagePasswordsReferrer referrer) {
  password_manager_launcher::ShowPasswordSettings(web_contents(), referrer,
                                                  /*manage_passkeys=*/true);
}
#endif

bool ChromePasswordManagerClient::IsIsolationForPasswordSitesEnabled() const {
  // TODO(crbug.com/41401202): Move the following function (and the feature) to
  // the password component. Then remove IsIsolationForPasswordsSitesEnabled()
  // from the PasswordManagerClient interface.
  return site_isolation::SiteIsolationPolicy::
      IsIsolationForPasswordSitesEnabled();
}

bool ChromePasswordManagerClient::IsNewTabPage() const {
  const GURL& url = GetLastCommittedURL();
  return search::IsNewTabPageOrigin(url) || search::IsNewTabOrigin(url);
}

bool ChromePasswordManagerClient::IsPageEligibleForInlineQrCodeSignin() const {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  DiceTabHelper* tab_helper = DiceTabHelper::FromWebContents(web_contents());
  return tab_helper && tab_helper->IsPrimaryChromeSigninPage();
#else
  return false;
#endif
}

password_manager::WebAuthnCredentialsDelegate*
ChromePasswordManagerClient::GetWebAuthnCredentialsDelegateForDriver(
    PasswordManagerDriver* driver) {
  auto* frame_host =
      static_cast<password_manager::ContentPasswordManagerDriver*>(driver)
          ->render_frame_host();
  return ChromeWebAuthnCredentialsDelegateFactory::GetFactory(web_contents())
      ->GetDelegateForFrame(frame_host);
}

#if BUILDFLAG(IS_ANDROID)
webauthn::WebAuthnCredManDelegate*
ChromePasswordManagerClient::GetWebAuthnCredManDelegateForDriver(
    PasswordManagerDriver* driver) {
  auto* frame_host =
      static_cast<password_manager::ContentPasswordManagerDriver*>(driver)
          ->render_frame_host();
  return webauthn::WebAuthnCredManDelegateFactory::GetFactory(web_contents())
      ->GetRequestDelegate(frame_host);
}

void ChromePasswordManagerClient::MarkSharedCredentialsAsNotified(
    const url::Origin& origin) {
  for (const PasswordForm& form : credential_cache_.GetCredentialStore(origin)
                                      .GetUnnotifiedSharedCredentials()) {
    // Make a non-const copy so we can modify it.
    password_manager::PasswordForm updatedForm = form;
    updatedForm.sharing_notification_displayed = true;
    if (updatedForm.IsUsingAccountStore()) {
      GetAccountPasswordStore()->UpdateLogin(
          password_manager::FromPasswordForm(std::move(updatedForm)));
    } else {
      GetProfilePasswordStore()->UpdateLogin(
          password_manager::FromPasswordForm(std::move(updatedForm)));
    }
  }
}

#endif  // BUILDFLAG(IS_ANDROID)

version_info::Channel ChromePasswordManagerClient::GetChannel() const {
  return chrome::GetChannel();
}

void ChromePasswordManagerClient::RefreshPasswordManagerSettingsIfNeeded()
    const {
#if BUILDFLAG(IS_ANDROID)
  if (PasswordManagerSettingsService* settings_service =
          PasswordManagerSettingsServiceFactory::GetForProfile(GetProfile())) {
    settings_service->RequestSettingsFromBackend();
  }
#endif
}

#if !BUILDFLAG(IS_ANDROID)
void ChromePasswordManagerClient::OpenPasswordDetailsBubble(
    const PasswordForm& form) {
  PasswordsClientUIDelegate* manage_passwords_ui_controller =
      PasswordsClientUIDelegateFromWebContents(web_contents());
  if (manage_passwords_ui_controller) {
    manage_passwords_ui_controller->OnOpenPasswordDetailsBubble(form);
  }
}

void ChromePasswordManagerClient::StartTrustedVaultKeyRetrieval(
    trusted_vault::TrustedVaultUserActionTriggerForUMA trigger) {
  if (BrowserWindowInterface* browser = GetRegularBrowserWindow()) {
    OpenTabForSyncKeyRetrieval(browser, trigger);
  }
}

void ChromePasswordManagerClient::StartSyncPassphraseDecryption() {
  if (BrowserWindowInterface* browser = GetRegularBrowserWindow()) {
    ShowSyncPassphraseDialogAndDecryptData(*browser);
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

std::unique_ptr<
    password_manager::PasswordCrossDomainConfirmationPopupController>
ChromePasswordManagerClient::ShowCrossDomainConfirmationPopup(
    const gfx::RectF& element_bounds,
    base::i18n::TextDirection text_direction,
    const GURL& domain,
    const std::u16string& password_hostname,
    bool show_warning_text,
    base::OnceClosure confirmation_callback) {
#if BUILDFLAG(IS_ANDROID)
  auto controller =
      cross_domain_confirmation_popup_factory_for_testing_
          ? cross_domain_confirmation_popup_factory_for_testing_.Run()
          : std::make_unique<AcknowledgeGroupedCredentialSheetController>();
  controller->ShowAcknowledgeSheet(
      GetDisplayOrigin(url::Origin::Create(domain)),
      base::UTF16ToUTF8(password_hostname),
      web_contents()->GetTopLevelNativeWindow(),
      base::BindOnce(
          [](base::OnceClosure confirmation_callback,
             AcknowledgeGroupedCredentialSheetBridge::DismissReason
                 dismiss_reason) {
            if (dismiss_reason != AcknowledgeGroupedCredentialSheetBridge::
                                      DismissReason::kAccept) {
              return;
            }
            std::move(confirmation_callback).Run();
          },
          std::move(confirmation_callback)));
  return controller;
#else
  gfx::Rect client_area = web_contents()->GetContainerBounds();
  gfx::RectF element_bounds_in_screen_space =
      element_bounds + client_area.OffsetFromOrigin();
  auto controller =
      cross_domain_confirmation_popup_factory_for_testing_
          ? cross_domain_confirmation_popup_factory_for_testing_.Run()
          : std::make_unique<
                PasswordCrossDomainConfirmationPopupControllerImpl>(
                web_contents());

  controller->Show(element_bounds_in_screen_space, text_direction, domain,
                   password_hostname, std::move(confirmation_callback),
                   show_warning_text);

  return controller;
#endif  // BUILDFLAG(IS_ANDROID)
}

void ChromePasswordManagerClient::TriggerSignIn(
    signin_metrics::AccessPoint access_point) const {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  signin_ui_util::ShowReauthForPrimaryAccountWithAuthError(GetProfile(),
                                                           access_point);
#endif
}

void ChromePasswordManagerClient::AutomaticGenerationAvailable(
    const autofill::password_generation::PasswordGenerationUIData& ui_data) {
  content::RenderFrameHost& rfh =
      password_generation_driver_receivers_.CurrentTargetFrame();
  if (!password_manager::bad_message::CheckChildProcessSecurityPolicyForURL(
          &rfh, ui_data.form_data.url(),
          BadMessageReason::
              CPMD_BAD_ORIGIN_AUTOMATIC_GENERATION_STATUS_CHANGED)) {
    return;
  }
  if (!CheckFrameActiveAndNotPrerendering(&rfh)) {
    return;
  }
  password_manager::ContentPasswordManagerDriver* driver =
      password_manager::ContentPasswordManagerDriver::GetForRenderFrameHost(
          &rfh);
  // This method is called over Mojo via a RenderFrameHostReceiverSet; the
  // current target frame must be live and have a driver (verified in
  // `BindPasswordGenerationDriver()`).
  CHECK(driver);
  // This guards against possibility that generation was available on page load
  // but later became unavailable due to inability to save passwords.
  if (!driver->GetPasswordGenerationHelper() ||
      !driver->GetPasswordGenerationHelper()->IsGenerationEnabled(
          /*log_debug_data*/ false)) {
    return;
  }

  autofill::FieldGlobalId field_id =
      autofill::FieldGlobalId(autofill::LocalFrameToken(*rfh.GetFrameToken()),
                              ui_data.generation_element_id);

#if BUILDFLAG(IS_ANDROID)
  if (!ShouldAcceptFocusEvent(web_contents(), driver,
                              FocusedFieldType::kFillablePasswordField)) {
    return;
  }

  PasswordGenerationController* generation_controller =
      PasswordGenerationController::GetOrCreate(web_contents());

  gfx::RectF element_bounds_in_screen_space =
      TransformToRootCoordinates(rfh, ui_data.bounds);

  auto has_saved_credentials =
      !credential_cache_.GetCredentialStore(rfh.GetLastCommittedOrigin())
           .GetCredentials()
           .empty();
  generation_controller->OnAutomaticGenerationAvailable(
      driver->AsWeakPtrImpl(), ui_data, has_saved_credentials,
      element_bounds_in_screen_space);
  // Trigger password suggestions. This is a fallback case if the field was
  // wrongly classified as new password field.
  driver->GetPasswordAutofillManager()->MaybeShowPasswordSuggestions(
      field_id, element_bounds_in_screen_space, ui_data.text_direction);
#else
  if (web_contents()->GetFocusedFrame() != &rfh) {
    return;
  }

  // Attempt to show the autofill dropdown UI first.
  gfx::RectF element_bounds_in_top_frame_space =
      TransformToRootCoordinates(rfh, ui_data.bounds);
  if (driver->GetPasswordAutofillManager()
          ->MaybeShowPasswordSuggestionsWithGeneration(
              field_id, element_bounds_in_top_frame_space,
              ui_data.text_direction,
              /*show_password_suggestions=*/
              ui_data.is_generation_element_password_type)) {
    // (see crbug.com/40229464)
    if (popup_controller_) {
      popup_controller_->GeneratedPasswordRejected();
    }

    driver->SetSuggestionAvailability(
        ui_data.generation_element_id,
        autofill::mojom::AutofillSuggestionAvailability::kAutofillAvailable);
    return;
  }

  if (!ui_data.generation_rejected) {
    ShowPasswordGenerationPopup(PasswordGenerationType::kAutomatic, driver,
                                ui_data, /*is_manually_triggered=*/false);
  }
#endif  // BUILDFLAG(IS_ANDROID)
}

void ChromePasswordManagerClient::PresaveGeneratedPassword(
    const autofill::FormData& form_data,
    const std::u16string& password_value) {
  content::RenderFrameHost& rfh =
      password_generation_driver_receivers_.CurrentTargetFrame();
  if (!password_manager::bad_message::CheckChildProcessSecurityPolicyForURL(
          &rfh, form_data.url(),
          BadMessageReason::CPMD_BAD_ORIGIN_PRESAVE_GENERATED_PASSWORD)) {
    return;
  }
  if (!CheckFrameActiveAndNotPrerendering(&rfh)) {
    return;
  }
  if (!password_manager::bad_message::CheckGeneratedPassword(
          &rfh, password_value,
          BadMessageReason::CPMD_BAD_ORIGIN_NO_GENERATED_PASSWORD_TO_PRESAVE)) {
    return;
  }

  PasswordManagerDriver* driver =
      password_manager::ContentPasswordManagerDriver::GetForRenderFrameHost(
          &rfh);
  // This method is called over Mojo via a RenderFrameHostReceiverSet; the
  // current target frame must be live.
  CHECK(driver);

#if !BUILDFLAG(IS_ANDROID)
  if (PasswordGenerationPopupController* controller = popup_controller_.get();
      controller && popup_controller_->driver().get() == driver &&
      controller->state() ==
          PasswordGenerationPopupController::kEditGeneratedPassword) {
    // Mojo boundary: `password_value` arrived as plaintext from the renderer.
    // Protect the popup's copy before retaining it.
    popup_controller_->UpdateGeneratedPassword(
        password_manager::PasswordString(std::u16string(password_value)));
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  password_manager_.OnPresaveGeneratedPassword(
      driver,
      password_manager::GetFormWithFrameAndFormMetaData(&rfh, form_data),
      password_value);
}

void ChromePasswordManagerClient::PasswordNoLongerGenerated(
    const autofill::FormData& form_data) {
  content::RenderFrameHost& rfh =
      password_generation_driver_receivers_.CurrentTargetFrame();
  if (!password_manager::bad_message::CheckChildProcessSecurityPolicyForURL(
          &rfh, form_data.url(),
          BadMessageReason::CPMD_BAD_ORIGIN_PASSWORD_NO_LONGER_GENERATED)) {
    return;
  }
  if (!CheckFrameActiveAndNotPrerendering(&rfh)) {
    return;
  }
  PasswordManagerDriver* driver =
      password_manager::ContentPasswordManagerDriver::GetForRenderFrameHost(
          &rfh);
  // This method is called over Mojo via a RenderFrameHostReceiverSet; the
  // current target frame must be live and have a driver (verified in
  // `BindPasswordGenerationDriver()`).
  CHECK(driver);
  password_manager_.OnPasswordNoLongerGenerated(
      driver,
      password_manager::GetFormWithFrameAndFormMetaData(&rfh, form_data));

#if !BUILDFLAG(IS_ANDROID)
  PasswordGenerationPopupController* controller = popup_controller_.get();
  if (controller &&
      controller->state() ==
          PasswordGenerationPopupController::kEditGeneratedPassword) {
    popup_controller_->GeneratedPasswordRejected();
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

#if !BUILDFLAG(IS_ANDROID)
void ChromePasswordManagerClient::ShowPasswordEditingPopup(
    const gfx::RectF& bounds,
    const autofill::FormData& form_data,
    autofill::FieldRendererId field_renderer_id,
    const std::u16string& password_value) {
  content::RenderFrameHost& rfh =
      password_generation_driver_receivers_.CurrentTargetFrame();
  if (!CheckFrameActiveAndNotPrerendering(&rfh)) {
    return;
  }
  if (!password_manager::bad_message::CheckGeneratedPassword(
          &rfh, password_value,
          BadMessageReason::CPMD_BAD_ORIGIN_NO_GENERATED_PASSWORD_TO_EDIT)) {
    return;
  }
  if (web_contents()->GetFocusedFrame() != &rfh) {
    return;
  }

  auto* driver =
      password_manager::ContentPasswordManagerDriver::GetForRenderFrameHost(
          &rfh);
  // This method is called over Mojo via a RenderFrameHostReceiverSet; the
  // current target frame must be live and have a driver (verified in
  // `BindPasswordGenerationDriver()`).
  CHECK(driver);

  gfx::RectF element_bounds_in_screen_space =
      GetBoundsInScreenSpace(TransformToRootCoordinates(rfh, bounds));
  autofill::password_generation::PasswordGenerationUIData ui_data(
      bounds, /*max_length=*/0, /*generation_element=*/std::u16string(),
      field_renderer_id,
      /*is_generation_element_password_type=*/true, base::i18n::TextDirection(),
      password_manager::GetFormWithFrameAndFormMetaData(&rfh, form_data),
      /*input_field_empty=*/false);
  popup_controller_ = PasswordGenerationPopupControllerImpl::GetOrCreate(
      popup_controller_, element_bounds_in_screen_space, ui_data,
      driver->AsWeakPtr(), observer_, web_contents(), &rfh);
  CHECK(!password_value.empty());
  // Mojo boundary: `password_value` arrived as plaintext from the renderer.
  // Protect the popup's copy before retaining it.
  popup_controller_->UpdateGeneratedPassword(
      password_manager::PasswordString(std::u16string(password_value)));
  popup_controller_->Show(
      PasswordGenerationPopupController::kEditGeneratedPassword);
}

void ChromePasswordManagerClient::PasswordGenerationRejectedByTyping() {
  content::RenderFrameHost& rfh =
      password_generation_driver_receivers_.CurrentTargetFrame();
  if (!CheckFrameActiveAndNotPrerendering(&rfh)) {
    return;
  }
  if (popup_controller_) {
    popup_controller_->GeneratedPasswordRejected();
  }
}

void ChromePasswordManagerClient::FrameWasScrolled() {
  content::RenderFrameHost& rfh =
      password_generation_driver_receivers_.CurrentTargetFrame();
  if (!CheckFrameActiveAndNotPrerendering(&rfh)) {
    return;
  }
  if (popup_controller_) {
    popup_controller_->FrameWasScrolled();
  }
}

void ChromePasswordManagerClient::GenerationElementLostFocus() {
  content::RenderFrameHost& rfh =
      password_generation_driver_receivers_.CurrentTargetFrame();
  if (!CheckFrameActiveAndNotPrerendering(&rfh)) {
    return;
  }
  // TODO(crbug.com/40629608): Look into removing this since FocusedInputChanged
  // seems to be a good replacement.
  if (popup_controller_) {
    popup_controller_->GenerationElementLostFocus();
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

autofill::PasswordManagerDelegate*
ChromePasswordManagerClient::GetAutofillDelegate(
    const autofill::FieldGlobalId& field_id) {
  if (content::RenderFrameHost* rfh = autofill::FindRenderFrameHostByToken(
          *web_contents(), field_id.frame_token)) {
    if (password_manager::ContentPasswordManagerDriver* driver =
            password_manager::ContentPasswordManagerDriver::
                GetForRenderFrameHost(rfh)) {
      return driver->GetPasswordAutofillManager();
    }
  }
  return nullptr;
}

void ChromePasswordManagerClient::SetTestObserver(
    PasswordGenerationPopupObserver* observer) {
  observer_ = observer;
}

// static
bool ChromePasswordManagerClient::CanShowBubbleOnURL(const GURL& url) {
  std::string scheme = url.GetScheme();
  return (content::ChildProcessSecurityPolicy::GetInstance()->IsWebSafeScheme(
              scheme) &&
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
          scheme != extensions::kExtensionScheme &&
#endif
          scheme != content::kChromeDevToolsScheme);
}

Profile* ChromePasswordManagerClient::GetProfile() const {
  if (!web_contents()) {
    return nullptr;
  }
  return Profile::FromBrowserContext(web_contents()->GetBrowserContext());
}

#if BUILDFLAG(IS_ANDROID)
PasswordAccessoryController*
ChromePasswordManagerClient::GetOrCreatePasswordAccessory() {
  return PasswordAccessoryController::GetOrCreate(web_contents(),
                                                  &credential_cache_);
}

TouchToFillPasswordManagerController*
ChromePasswordManagerClient::GetOrCreateTouchToFillPasswordManagerController() {
  if (!touch_to_fill_controller_) {
    touch_to_fill_controller_ =
        std::make_unique<TouchToFillPasswordManagerController>(
            GetProfile(),
            GetOrCreateKeyboardReplacingSurfaceVisibilityController(),
            std::make_unique<AcknowledgeGroupedCredentialSheetController>());
  }
  return touch_to_fill_controller_.get();
}

password_manager::CredManController*
ChromePasswordManagerClient::GetOrCreateCredManController() {
  if (!cred_man_controller_) {
    cred_man_controller_ =
        std::make_unique<password_manager::CredManController>(
            GetOrCreateKeyboardReplacingSurfaceVisibilityController(), this);
  }
  return cred_man_controller_.get();
}

base::WeakPtr<password_manager::KeyboardReplacingSurfaceVisibilityController>
ChromePasswordManagerClient::
    GetOrCreateKeyboardReplacingSurfaceVisibilityController() {
  if (!keyboard_replacing_surface_visibility_controller_) {
    keyboard_replacing_surface_visibility_controller_ = std::make_unique<
        password_manager::KeyboardReplacingSurfaceVisibilityControllerImpl>();
  }
  return keyboard_replacing_surface_visibility_controller_->AsWeakPtr();
}
#endif  // BUILDFLAG(IS_ANDROID)

credential_management::ContentCredentialManager*
ChromePasswordManagerClient::GetContentCredentialManager() {
  return &content_credential_manager_;
}

password_manager::UndoPasswordChangeController*
ChromePasswordManagerClient::GetUndoPasswordChangeController() {
  return &undo_password_change_controller_;
}

bool ChromePasswordManagerClient::IsActorTaskActive() const {
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(GetProfile());
  if (!actor_service) {
    return false;
  }

  return actor_service->GetActingActorTaskForWebContents(web_contents()) !=
         nullptr;
}

bool ChromePasswordManagerClient::HasActorTaskOnTab() const {
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(GetProfile());
  return actor_service && actor_service->GetActiveTasksCount() > 0 &&
         actor_service->GetTaskFromActorSurface(
             actor::ActorSurfaceHandle::From(web_contents())) != nullptr;
}

ChromePasswordManagerClient::ChromePasswordManagerClient(
    content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      content::WebContentsUserData<ChromePasswordManagerClient>(*web_contents),
      password_manager_(this),
      password_feature_manager_(
          GetProfile()->GetPrefs(),
          g_browser_process->local_state(),
          SyncServiceFactory::GetForProfile(GetProfile())),
      httpauth_manager_(this),
      content_credential_manager_(
          std::make_unique<password_manager::CredentialManagerImpl>(this)),
      password_generation_driver_receivers_(web_contents, this),
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
      credentials_filter_(
          this,
          DiceWebSigninInterceptorFactory::GetForProfile(GetProfile())),
#else
      credentials_filter_(this),
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
      log_router_(password_manager::PasswordManagerLogRouterFactory::
                      GetForBrowserContext(GetProfile())),
      helper_(this) {
  ContentPasswordManagerDriverFactory::CreateForWebContents(web_contents, this);

  if (base::FeatureList::IsEnabled(
          critical_actions::features::kCriticalActionHistory)) {
    critical_action_logger_ =
        std::make_unique<password_manager::PasswordManagerCriticalActionLogger>(
            web_contents, GetProfile());
  }

  autofill_managers_observation_.Observe(
      autofill::ContentAutofillClient::FromWebContents(web_contents),
      autofill::ScopedAutofillManagersObservation::InitializationPolicy::
          kObservePreexistingManagers);
}

void ChromePasswordManagerClient::PrimaryPageChanged(content::Page& page) {
#if BUILDFLAG(IS_ANDROID)
  if (first_cct_page_load_metrics_recorder_) {
    first_cct_page_load_metrics_recorder_.reset();
  } else {
    bool first_cct_page_load =
        FirstCctPageLoadMarker::ConsumeMarker(web_contents());
    TabAndroid* tab_android = TabAndroid::FromWebContents(web_contents());
    if (tab_android && tab_android->IsCustomTab() && first_cct_page_load) {
      first_cct_page_load_metrics_recorder_ = std::make_unique<
          password_manager::FirstCctPageLoadPasswordsUkmRecorder>(
          web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId());
    }
  }
#endif  // BUILDFLAG(IS_ANDROID)
  // Logging has no sense on WebUI sites.
  if (GetCurrentLogManager()) {
    log_manager_->SetSuspended(web_contents()->GetWebUI() != nullptr);
  }

  // Send any collected metrics by destroying the metrics recorder.
  metrics_recorder_.reset();

  httpauth_manager_.OnDidFinishMainFrameNavigation();

  // From this point on, the ContentCredentialManager will service API calls
  // in the context of the new WebContents::GetLastCommittedURL, which may
  // very well be cross-origin. Disconnect existing client, and drop pending
  // requests.
  content_credential_manager_.DisconnectBinding();

#if BUILDFLAG(IS_ANDROID)
  credential_cache_.ClearCredentials();
#endif  // BUILDFLAG(IS_ANDROID)

  // Hide form filling UI on navigating away.
  HideFillingUI();

  undo_password_change_controller_.OnNavigation(
      page.GetMainDocument().GetLastCommittedOrigin(),
      page.GetMainDocument().GetPageUkmSourceId());
}

void ChromePasswordManagerClient::WebContentsDestroyed() {
  // crbug.com/40133549
  // Drop the connection before the WebContentsObserver destructors are invoked.
  // Other classes may contain callbacks to the Mojo methods. Those callbacks
  // don't like to be destroyed earlier than the pipe itself.
  content_credential_manager_.DisconnectBinding();

#if BUILDFLAG(IS_ANDROID)
  save_update_password_message_delegate_.DismissAllActiveUI();
  generated_password_saved_message_delegate_.DismissPrompt();
  if (password_manager_error_message_delegate_) {
    password_manager_error_message_delegate_
        ->DismissPasswordManagerErrorMessage(
            messages::DismissReason::TAB_DESTROYED);
  }
#endif
}

void ChromePasswordManagerClient::ResourceLoadComplete(
    content::RenderFrameHost* render_frame_host,
    const content::GlobalRequestID& request_id,
    const GURL& original_url,
    const blink::mojom::ResourceLoadInfo& resource_load_info) {
  if (resource_load_info.method == "POST" &&
      resource_load_info.http_status_code >= 400 &&
      resource_load_info.http_status_code <= 403) {
    password_manager_.OnResourceLoadingFailed(
        password_manager::ContentPasswordManagerDriver::GetForRenderFrameHost(
            render_frame_host),
        original_url);
  }
}

void ChromePasswordManagerClient::OnFedCmFederatedLogin(bool success) {
  // OnFedCmFederatedLogin notification may arrive even if there was no
  // federated login (e. g. user logged in with a regular password). But in this
  // case success=false. So only successful federated logins are handled.
  if (success) {
    OnNonPasswordLoginDetected();
  }
}

// static
void ChromePasswordManagerClient::NotifyNonFedCmFederatedLogin(
    content::WebContents* web_contents) {
  password_manager::metrics_util::RecordBrowserAssistedLogin(
      password_manager::metrics_util::BrowserAssistedLoginType::kNonFedCmOAuth);
  if (auto* password_manager_client = FromWebContents(web_contents)) {
    password_manager_client->OnNonPasswordLoginDetected();
  }
}

template <typename T>
bool ChromePasswordManagerClient::IsReauthBeforeFillingRequiredImpl(
    T* availability_provider) {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  if (!GetLocalStatePrefs() || !GetPrefs() || !availability_provider) {
    return false;
  }
  return GetPasswordFeatureManager()
      ->IsBiometricAuthenticationBeforeFillingEnabled();
#elif BUILDFLAG(IS_ANDROID)
  if (base::android::device_info::is_automotive()) {
    CHECK(availability_provider);
    return true;
  }
  if (!availability_provider || !GetPrefs()) {
    return false;
  }

  device_reauth::BiometricStatus biometric_status =
      availability_provider->GetBiometricAvailabilityStatus();
  base::UmaHistogramBoolean(
      "PasswordManager.BiometricAuthPwdFillAndroid."
      "CanAuthenticateWithBiometricOrScreenLock",
      biometric_status != device_reauth::BiometricStatus::kUnavailable);
  switch (biometric_status) {
    case device_reauth::BiometricStatus::kBiometricsAvailable:
    case device_reauth::BiometricStatus::kOnlyLskfAvailable:
      return base::FeatureList::IsEnabled(
                 password_manager::features::kBiometricTouchToFill) &&
             GetPrefs()->GetBoolean(password_manager::prefs::
                                        kBiometricAuthenticationBeforeFilling);
    case device_reauth::BiometricStatus::kUnavailable:
      return false;
  }
#else
  return false;
#endif
}

void ChromePasswordManagerClient::OnNonPasswordLoginDetected() {
  // If the login flow happens in the popup window, the owner of the
  // window needs to handle the notification because the window usually gets
  // destroyed right after the login.
  content::RenderFrameHost* opener_rfh = web_contents()->GetOpener();
  content::WebContents* opener_web_contents =
      opener_rfh ? content::WebContents::FromRenderFrameHost(opener_rfh)
                 : nullptr;
  ChromePasswordManagerClient* opener_client =
      opener_web_contents
          ? ChromePasswordManagerClient::FromWebContents(opener_web_contents)
          : nullptr;
  ChromePasswordManagerClient* target_client =
      opener_client ? opener_client : this;

  target_client->password_manager_.OnNonPasswordLoginDetected();

  // Log on `this` only if it has an active Actor task and a live, active
  // primary main frame, otherwise delegate to the opener (e.g. a closing login
  // popup), as the action would be dropped without a navigation ID.
  const bool can_log_on_self =
      IsActorTaskActive() && !web_contents()->IsBeingDestroyed() &&
      web_contents()->GetPrimaryMainFrame()->IsActive();

  ChromePasswordManagerClient* logger_client =
      (!can_log_on_self && opener_client) ? opener_client : this;
  if (logger_client->critical_action_logger_) {
    logger_client->critical_action_logger_->MaybeLogCriticalAction(
        critical_actions::ActionType::kFederatedLogin);
  }
}

void ChromePasswordManagerClient::OnFieldTypesDetermined(
    autofill::AutofillManager& manager,
    autofill::FormGlobalId form_id,
    FieldTypeSource source) {
  PropagatePredictionsToPasswordManager(manager, form_id, source);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
void ChromePasswordManagerClient::OnSuggestionsShown(
    autofill::AutofillManager& manager,
    base::span<const autofill::Suggestion> suggestions) {
  if (!std::ranges::contains(
          suggestions, autofill::SuggestionType::kPendingStateTrustedVaultError,
          &autofill::Suggestion::type)) {
    return;
  }
  // Autofill-owned popups can merge the Trusted Vault unlock item on username
  // fields; PWM-owned popups record directly in
  // `PasswordSuggestionGenerator::GetSuggestionsForDomain()`.
  const bool shown_alone = std::ranges::none_of(
      suggestions, [](const autofill::Suggestion& suggestion) {
        return autofill::GetSuggestionSection(suggestion.type) ==
               autofill::SuggestionSection::kBody;
      });
  base::UmaHistogramEnumeration(
      password_manager::kTrustedVaultPromoHistogramName,
      shown_alone ? password_manager::FillingReauthPromoShown::kShownAlone
                  : password_manager::FillingReauthPromoShown::
                        kShownWithOtherSuggestions);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

void ChromePasswordManagerClient::PropagatePredictionsToPasswordManager(
    autofill::AutofillManager& manager,
    autofill::FormGlobalId form_id,
    FieldTypeSource source) {
  // `password_manager_` needs to receive data split by renderer forms.
  std::optional<autofill::RendererForms> renderer_forms =
      autofill::RendererFormsFromBrowserForm(manager, form_id);
  if (!renderer_forms.has_value()) {
    return;
  }
  for (const auto& [renderer_form, rfh_id] : renderer_forms.value()) {
    auto* rfh = content::RenderFrameHost::FromID(rfh_id);
    if (!rfh) {
      continue;
    }
    auto* driver =
        password_manager::ContentPasswordManagerDriver::GetForRenderFrameHost(
            rfh);
    if (!driver || !driver->HasValidURL(/*may_kill_renderer=*/false)) {
      continue;
    }

    std::vector<autofill::FieldGlobalId> field_ids_for_renderer_form =
        base::ToVector(renderer_form.fields(),
                       &autofill::FormFieldData::global_id);
    switch (source) {
      case FieldTypeSource::kAutofillServer:
      case FieldTypeSource::kAutofillAiModel:
        password_manager_.ProcessAutofillPredictions(
            CHECK_DEREF(driver), renderer_form,
            manager.GetServerPredictionsForForm(form_id,
                                                field_ids_for_renderer_form));
        break;
      case FieldTypeSource::kHeuristicsOrAutocomplete: {
        bool use_model_predictions_for_actor =
            IsActorTaskActive() && base::FeatureList::IsEnabled(
                                       password_manager::features::
                                           kActorLoginLocalClassificationModel);
        if (apply_client_side_prediction_override_ ||
            base::FeatureList::IsEnabled(
                password_manager::features::
                    kApplyClientsideModelPredictionsForPasswordTypes) ||
            use_model_predictions_for_actor) {
          auto model_predictions = manager.GetHeuristicPredictionForForm(
              autofill::HeuristicSource::kPasswordManagerMachineLearning,
              form_id, field_ids_for_renderer_form);
          password_manager_.ProcessClassificationModelPredictions(
              driver, renderer_form, model_predictions);
        }
        break;
      }
    }
  }
}

password_manager::ContentPasswordManagerDriverFactory*
ChromePasswordManagerClient::GetDriverFactory() const {
  return password_manager::ContentPasswordManagerDriverFactory::FromWebContents(
      web_contents());
}

gfx::RectF ChromePasswordManagerClient::GetBoundsInScreenSpace(
    const gfx::RectF& bounds) {
  gfx::Rect client_area = web_contents()->GetContainerBounds();
  return bounds + client_area.OffsetFromOrigin();
}

void ChromePasswordManagerClient::HideFillingUI() {
#if BUILDFLAG(IS_ANDROID)
  base::WeakPtr<ManualFillingController> mf_controller =
      ManualFillingController::Get(web_contents());
  // Hides all the manual filling UI if the controller already exists.
  if (mf_controller) {
    mf_controller->Hide();
  }

  PasswordGenerationController* generation_controller =
      PasswordGenerationController::GetIfExisting(web_contents());
  if (generation_controller) {
    generation_controller->HideBottomSheetIfNeeded();
  }
  if (touch_to_fill_controller_) {
    touch_to_fill_controller_->Reset();
  }

  if (cred_man_controller_) {
    cred_man_controller_.reset();
  }

  if (keyboard_replacing_surface_visibility_controller_) {
    keyboard_replacing_surface_visibility_controller_->Reset();
  }
#endif  // BUILDFLAG(IS_ANDROID)
}

bool ChromePasswordManagerClient::IsPasswordManagementEnabledForCurrentPage(
    const GURL& url) const {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  if (IsPasswordManagerForUrlDisallowedByPolicy(url)) {
    return false;
  }
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

  bool is_enabled = CanShowBubbleOnURL(url);

  // The password manager is disabled on Google Password Manager page.
  if (url.DeprecatedGetOriginAsURL() ==
      GURL(password_manager::kPasswordManagerAccountDashboardURL)) {
    is_enabled = false;
  }

  autofill::LogManager* log_manager = GetOrCreateLogManager();
  if (log_manager && log_manager->IsLoggingActive()) {
    password_manager::BrowserSavePasswordProgressLogger logger(log_manager);
    logger.LogURL(Logger::STRING_SECURITY_ORIGIN, url);
    logger.LogBoolean(
        Logger::STRING_PASSWORD_MANAGEMENT_ENABLED_FOR_CURRENT_PAGE,
        is_enabled);
  }
  return is_enabled;
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
bool ChromePasswordManagerClient::IsPasswordManagerForUrlDisallowedByPolicy(
    const GURL& url) const {
  if (!GetPrefs() || !GetPrefs()->HasPrefPath(
                         password_manager::prefs::kPasswordManagerBlocklist)) {
    return false;
  }
  PasswordManagerBlocklistPolicy* blocklist_policy =
      PasswordManagerBlocklistPolicyFactory::GetForBrowserContext(
          web_contents()->GetBrowserContext());

  if (blocklist_policy &&
      blocklist_policy->GetURLBlocklistState(url) ==
          policy::URLBlocklist::URLBlocklistState::URL_IN_BLOCKLIST) {
    return true;
  }

  return false;
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

void ChromePasswordManagerClient::GenerationResultAvailable(
    PasswordGenerationType type,
    base::WeakPtr<password_manager::ContentPasswordManagerDriver> driver,
    const std::optional<
        autofill::password_generation::PasswordGenerationUIData>& ui_data) {
  if (!ui_data || !driver) {
    return;
  }
  // The reply is renderer-controlled and may arrive after the originating RFH
  // has been BFCached / become non-primary; do not show UI for inactive RFHs.
  if (!CheckFrameActiveAndNotPrerendering(driver->render_frame_host())) {
    return;
  }
  // Check the data because it's a Mojo callback and the input isn't trusted.
  if (!password_manager::bad_message::CheckChildProcessSecurityPolicyForURL(
          driver->render_frame_host(), ui_data->form_data.url(),
          BadMessageReason::
              CPMD_BAD_ORIGIN_SHOW_MANUAL_PASSWORD_GENERATION_POPUP)) {
    return;
  }
  if (web_contents()->GetFocusedFrame() != driver->render_frame_host()) {
    return;
  }
#if BUILDFLAG(IS_ANDROID)
  PasswordGenerationController* password_generation_controller =
      PasswordGenerationController::GetIfExisting(web_contents());
  CHECK(password_generation_controller, base::NotFatalUntil::M163);

  password_generation_controller->ShowManualGenerationDialog(driver.get(),
                                                             ui_data.value());
#else
  ShowPasswordGenerationPopup(type, driver.get(), *ui_data,
                              /*is_manually_triggered=*/true);
#endif
}

#if !BUILDFLAG(IS_ANDROID)

void ChromePasswordManagerClient::ShowPasswordGenerationPopup(
    PasswordGenerationType type,
    password_manager::ContentPasswordManagerDriver* driver,
    const autofill::password_generation::PasswordGenerationUIData& ui_data,
    bool is_manually_triggered) {
  gfx::RectF element_bounds_in_top_frame_space =
      TransformToRootCoordinates(*driver->render_frame_host(), ui_data.bounds);

  gfx::RectF element_bounds_in_screen_space =
      GetBoundsInScreenSpace(element_bounds_in_top_frame_space);

  base::WeakPtr<ChromePasswordManagerClient> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  base::WeakPtr<password_manager::PasswordManagerDriver> weak_driver =
      driver->AsWeakPtr();
  const autofill::FormRendererId form_renderer_id =
      ui_data.form_data.renderer_id();
  const autofill::FieldRendererId generation_element_id =
      ui_data.generation_element_id;

  popup_controller_ = PasswordGenerationPopupControllerImpl::GetOrCreate(
      popup_controller_, element_bounds_in_screen_space, ui_data, weak_driver,
      observer_, web_contents(), driver->render_frame_host());

  popup_controller_->GeneratePasswordValue(type);
  const bool popup_shown = popup_controller_->Show(
      PasswordGenerationPopupController::kOfferGeneration,
      is_manually_triggered);
  if (!weak_this || !weak_driver) {
    return;
  }
  if (!popup_shown) {
    weak_driver->SetSuggestionAvailability(
        generation_element_id,
        autofill::mojom::AutofillSuggestionAvailability::kNoSuggestions);
    return;
  }

  password_manager_.SetGenerationElementAndTypeForForm(
      weak_driver.get(), form_renderer_id, generation_element_id, type);
  weak_driver->SetSuggestionAvailability(
      generation_element_id,
      autofill::mojom::AutofillSuggestionAvailability::kAutofillAvailable);
}

void ChromePasswordManagerClient::MaybeShowSavePasswordPrimingPromo(
    const url::Origin& origin) {
  // If the user has any stored passwords do not show the promo.
  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  password_manager::PasswordCounter* counter =
      PasswordCounterFactory::GetForProfile(profile);
  if (counter && counter->autofillable_passwords() > 0) {
    return;
  }

  if (!IsSavingAndFillingEnabled(origin)) {
    return;
  }

  if (auto* const user_ed =
          BrowserUserEducationInterface::MaybeGetForWebContentsInTab(
              web_contents())) {
    if (signin::IdentityManager* const identity_manager =
            IdentityManagerFactory::GetForProfile(GetProfile())) {
      const bool signed_in =
          identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin);
      user_education::FeaturePromoParams params(
          feature_engagement::kIPHPasswordsSavePrimingPromoFeature);
      params.body_params = l10n_util::GetStringUTF16(
          signed_in ? IDS_PASSWORDS_SAVE_PRIMING_PROMO_BODY_SIGNED_IN
                    : IDS_PASSWORDS_SAVE_PRIMING_PROMO_BODY_NOT_SIGNED_IN);
      user_ed->MaybeShowFeaturePromo(std::move(params));
    }
  }
}

BrowserWindowInterface* ChromePasswordManagerClient::GetRegularBrowserWindow()
    const {
  if (IsOffTheRecord()) {
    return nullptr;
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents());
  return tab ? tab->GetBrowserWindowInterface() : nullptr;
}

#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
void ChromePasswordManagerClient::ResetErrorMessageDelegate() {
  password_manager_error_message_delegate_.reset();
}
#endif

WEB_CONTENTS_USER_DATA_KEY_IMPL(ChromePasswordManagerClient);

// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/chrome_password_change_service.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/password_manager/password_change_delegate.h"
#include "chrome/common/chrome_switches.h"
#include "components/affiliations/core/browser/affiliation_service.h"
#include "components/affiliations/core/browser/affiliation_utils.h"
#include "components/autofill/core/browser/logging/log_manager.h"
#include "components/autofill/core/browser/logging/log_router.h"
#include "components/optimization_guide/core/feature_registry/enterprise_policy_registry.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/password_manager/core/browser/browser_save_password_progress_logger.h"
#include "components/password_manager/core/browser/leak_detection_dialog_utils.h"
#include "components/password_manager/core/browser/password_feature_manager.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_manager_settings_service.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/password_manager/core/browser/ui/credential_ui_entry.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/password_manager/password_change/change_password_form_waiter.h"
#include "chrome/browser/password_manager/password_change/features.h"
#include "chrome/browser/password_manager/password_change/model_quality_logs_uploader.h"
#include "chrome/browser/password_manager/password_change_delegate_impl.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace {

#if !BUILDFLAG(IS_ANDROID)
inline constexpr base::TimeDelta kThrottleDuration = base::Days(14);
#endif

// Shorten the name to spare line breaks. The code provides enough context
// already.
using Logger = password_manager::BrowserSavePasswordProgressLogger;

optimization_guide::prefs::FeatureOptInState GetFeatureState(
    const PrefService* pref_service) {
  return static_cast<optimization_guide::prefs::FeatureOptInState>(
      pref_service->GetInteger(
          optimization_guide::prefs::GetSettingEnabledPrefName(
              optimization_guide::UserVisibleFeatureKey::
                  kPasswordChangeSubmission)));
}

std::pair<std::unique_ptr<autofill::LogManager>,
          std::unique_ptr<password_manager::BrowserSavePasswordProgressLogger>>
CreateLoggerPair(autofill::LogRouter* log_router) {
  std::unique_ptr<autofill::LogManager> log_manager;
  if (log_router && log_router->HasReceivers()) {
    log_manager = autofill::LogManager::Create(log_router, base::DoNothing());
  }

  std::unique_ptr<Logger> logger;
  if (log_manager && log_manager->IsLoggingActive()) {
    logger = std::make_unique<Logger>(log_manager.get());
  }
  return {std::move(log_manager), std::move(logger)};
}

#if !BUILDFLAG(IS_ANDROID)
bool IsPasswordFieldVisible(const password_manager::PasswordForm& form) {
  for (autofill::FieldRendererId renderer_id :
       {form.password_element_renderer_id,
        form.new_password_element_renderer_id}) {
    if (!renderer_id) {
      continue;
    }
    if (!FieldFocusable(renderer_id, form.form_data)) {
      return false;
    }
  }
  return true;
}
#endif

}  // namespace

ChromePasswordChangeService::ChromePasswordChangeService(
    PrefService* pref_service,
    affiliations::AffiliationService* affiliation_service,
    OptimizationGuideKeyedService* optimization_keyed_service,
    password_manager::PasswordManagerSettingsService* settings_service,
    std::unique_ptr<password_manager::PasswordFeatureManager> feature_manager,
    autofill::LogRouter* log_router)
    : pref_service_(pref_service),
      affiliation_service_(affiliation_service),
      optimization_keyed_service_(optimization_keyed_service),
      settings_service_(settings_service),
      feature_manager_(std::move(feature_manager)),
      log_router_(log_router) {
  override_urls_ = password_manager::GetChangePasswordUrlOverrides();
}

ChromePasswordChangeService::~ChromePasswordChangeService() {
#if !BUILDFLAG(IS_ANDROID)
  CHECK(password_change_delegates_.empty());
#endif  // !BUILDFLAG(IS_ANDROID)
}

bool ChromePasswordChangeService::IsPasswordChangeAvailable() const {
#if BUILDFLAG(IS_ANDROID)
  return false;
#else
  return GetGeneralAvailability() == PasswordChangeAvailability::kAvailable;
#endif  // BUILDFLAG(IS_ANDROID)
}

void ChromePasswordChangeService::RecordLoginAttemptQuality(
    password_manager::LogInWithChangedPasswordOutcome login_outcome,
    const GURL& page_url) const {
#if BUILDFLAG(IS_ANDROID)
  return;
#else
  optimization_guide::ModelQualityLogsUploaderService* mqls_service =
      optimization_keyed_service_->GetModelQualityLogsUploaderService();
  if (mqls_service) {
    ModelQualityLogsUploader::RecordLoginAttemptQuality(mqls_service, page_url,
                                                        login_outcome);
  }
#endif  // BUILDFLAG(IS_ANDROID)
}

bool ChromePasswordChangeService::IsPasswordChangeSupported(
    const password_manager::LeakedPasswordDetails& details,
    bool is_non_password_login_detected) const {
#if BUILDFLAG(IS_ANDROID)
  return false;
#else
  PasswordChangeAvailability availability =
      GetPerSiteAvailability(details, is_non_password_login_detected);
  base::UmaHistogramEnumeration("PasswordManager.PasswordChangeAvailability",
                                availability);

  return availability == PasswordChangeAvailability::kAvailable;
#endif  // BUILDFLAG(IS_ANDROID)
}

// static
bool ChromePasswordChangeService::IsPasswordChangeOptedIn(
    const PrefService* pref_service) {
  if (!pref_service) {
    return false;
  }
#if !BUILDFLAG(IS_ANDROID)
  if (pref_service->GetBoolean(
          password_manager::prefs::
              kPasswordChangeWithPrivateInferenceNoticeAgreement) &&
      base::FeatureList::IsEnabled(
          password_change::features::
              kPasswordChangeWithPrivateInferenceLoginCheck)) {
    return true;
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  return GetFeatureState(pref_service) ==
         optimization_guide::prefs::FeatureOptInState::kEnabled;
}

bool ChromePasswordChangeService::UserIsActivePasswordChangeUser() const {
  auto [log_manager, logger] = CreateLoggerPair(log_router_);

  // The feature becomes enabled when user accepts to change a compromised
  // password.
  if (!IsPasswordChangeOptedIn(pref_service_)) {
    if (logger) {
      logger->LogMessage(Logger::STRING_PASSWORD_CHANGE_USER_IS_NOT_ACTIVE);
    }
    return false;
  }
  return IsPasswordChangeAvailable();
}

void ChromePasswordChangeService::AddChangePasswordUrlOverride(
    const GURL& url) {
  if (url.is_valid()) {
    override_urls_.emplace_back(url);
  }
}

#if !BUILDFLAG(IS_ANDROID)
bool ChromePasswordChangeService::HasChangePasswordUrlOverride() const {
  return !override_urls_.empty();
}

GURL ChromePasswordChangeService::GetChangePasswordURLOverride(
    const GURL& url) const {
  if (override_urls_.empty()) {
    return GURL();
  }

  if (!url.is_valid()) {
    return GURL();
  }

  for (const auto& override_url : override_urls_) {
    CHECK(override_url.is_valid());
    if (!affiliations::IsExtendedPublicSuffixDomainMatch(url, override_url,
                                                         {})) {
      continue;
    }
    return override_url;
  }
  return GURL();
}

std::optional<GURL> ChromePasswordChangeService::ResolveChangePasswordUrl(
    const password_manager::LeakedPasswordDetails& details) const {
  if (GURL override_url = GetChangePasswordURLOverride(details.credentials.url);
      override_url.is_valid()) {
    return override_url;
  }
  // Without a successful affiliation fetch there are no affiliations and no
  // ePSL to restrict the flow to the site, so password change isn't offered.
  if (!details.change_password_url_match.has_value()) {
    return std::nullopt;
  }
  if (details.change_password_url_match->has_change_password_url()) {
    return details.change_password_url_match->change_password_url;
  }
  // Glic can find the change password form on its own, starting from the page
  // where the credential was used.
  if (base::FeatureList::IsEnabled(
          password_change::features::kPasswordChangeWithGlic)) {
    return details.credentials.url;
  }
  return std::nullopt;
}

void ChromePasswordChangeService::PopulateChangePasswordUrl(
    password_manager::LeakedPasswordDetails& details) const {
  std::optional<GURL> target_url = ResolveChangePasswordUrl(details);
  // Only reached once password change is offered, so a URL to start
  // navigation must exist.
  CHECK(target_url.has_value());
  if (details.change_password_url_match) {
    // Keeps the fetched affiliations and ePSL and only replaces the URL, with
    // a URL override or (for Glic) `details.credentials.url`. A flow with a
    // URL override therefore usually still has affiliations and the ePSL.
    details.change_password_url_match->change_password_url =
        std::move(*target_url);
  } else {
    // Only reachable with a URL override, which is accepted even when the
    // affiliation fetch was skipped, failed, or canceled. The affiliations and
    // the ePSL stay empty, which is acceptable because URL overrides are a
    // debugging and testing feature.
    details.change_password_url_match.emplace(std::move(*target_url));
  }
}
#endif

void ChromePasswordChangeService::OfferPasswordChangeUi(
    password_manager::LeakedPasswordDetails details,
    content::WebContents* originator) {
#if !BUILDFLAG(IS_ANDROID)
  PopulateChangePasswordUrl(details);

  password_change_delegates_.emplace_back(
      std::make_unique<PasswordChangeDelegateImpl>(
          std::move(details), tabs::TabInterface::GetFromContents(originator)));
  password_change_delegates_.back()->Start(
      base::BindOnce(&ChromePasswordChangeService::OnPasswordChangeStopped,
                     weak_ptr_factory_.GetWeakPtr(),
                     password_change_delegates_.back()->AsWeakPtr()));
#else
  NOTREACHED();
#endif  // BUILDFLAG(IS_ANDROID)
}

#if !BUILDFLAG(IS_ANDROID)
base::WeakPtr<PasswordChangeFromCheckupDelegate>
ChromePasswordChangeService::StartPasswordChangeFromCheckup(
    password_manager::StoredCredential credential,
    content::WebContents* web_contents,
    PasswordChangeFromCheckupDelegate::StateChangeCallback callback) {
  if (!web_contents) {
    return nullptr;
  }

  auto delegate = std::make_unique<PasswordChangeFromCheckupDelegate>();
  delegate->StartPasswordChangeFlow(
      std::move(credential), web_contents->GetWeakPtr(), std::move(callback));
  password_change_from_checkup_delegates_.push_back(std::move(delegate));
  return password_change_from_checkup_delegates_.back()->GetWeakPtr();
}
#endif  // BUILDFLAG(IS_ANDROID)

password_manager::PasswordChangeCredentialsProvider*
ChromePasswordChangeService::GetCredentialsProviderForActorSurface(
    int32_t actor_surface_id) {
#if !BUILDFLAG(IS_ANDROID)
  // `ScriptPasswordChangeActuator` does not act through an `ActorSurface` and
  // can never reach here; only `GlicPasswordChangeActuator` uses this lookup.
  if (!base::FeatureList::IsEnabled(
          password_change::features::kPasswordChangeWithGlic)) {
    return nullptr;
  }
  actor::ActorSurface* surface =
      actor::ActorSurfaceHandle::FromRawValue(actor_surface_id).Get();
  content::WebContents* web_contents =
      surface ? surface->GetWebContents() : nullptr;
  if (!web_contents) {
    return nullptr;
  }
  for (const auto& delegate : password_change_delegates_) {
    if (delegate->IsPasswordChangeExecutor(web_contents)) {
      return delegate.get();
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  return nullptr;
}

PasswordChangeDelegate* ChromePasswordChangeService::GetPasswordChangeDelegate(
    content::WebContents* web_contents) {
#if !BUILDFLAG(IS_ANDROID)
  for (const auto& delegate : password_change_delegates_) {
    if (delegate->IsPasswordChangeOngoing(web_contents)) {
      return delegate.get();
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  return nullptr;
}

#if !BUILDFLAG(IS_ANDROID)
void ChromePasswordChangeService::OnPasswordChangeStopped(
    base::WeakPtr<PasswordChangeDelegate> delegate) {
  auto iter =
      std::ranges::find(password_change_delegates_, delegate.get(),
                        &std::unique_ptr<PasswordChangeDelegateImpl>::get);
  if (iter == password_change_delegates_.end()) {
    return;
  }

  // Remove the delegate right away so that it's no longer considered ongoing,
  // but destroy it asynchronously since it may still be on the stack, e.g. when
  // it stops from within `Start()` or one of its own methods.
  std::unique_ptr<PasswordChangeDelegateImpl> deleted_delegate =
      std::move(*iter);
  password_change_delegates_.erase(iter);
  base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(
      FROM_HERE, std::move(deleted_delegate));
}
#endif  // !BUILDFLAG(IS_ANDROID)

void ChromePasswordChangeService::Shutdown() {
#if !BUILDFLAG(IS_ANDROID)
  password_change_delegates_.clear();
  for (const auto& delegate : password_change_from_checkup_delegates_) {
    delegate->Stop(actor::ActorTask::StoppedReason::kShutdown);
  }
  password_change_from_checkup_delegates_.clear();
#endif
}

#if !BUILDFLAG(IS_ANDROID)
PasswordChangeAvailability ChromePasswordChangeService::GetGeneralAvailability()
    const {
  auto [log_manager, logger] = CreateLoggerPair(log_router_);

  if (HasChangePasswordUrlOverride()) {
    if (logger) {
      logger->LogMessage(Logger::STRING_PASSWORD_CHANGE_OVERRIDDEN_BY_SWITCH);
    }
    return PasswordChangeAvailability::kAvailable;
  }

  // Password generation is disabled.
  if (!feature_manager_->IsGenerationEnabled()) {
    if (logger) {
      logger->LogMessage(Logger::STRING_PASSWORD_CHANGE_GENERATION_UNAVAILABLE);
    }
    return PasswordChangeAvailability::kPasswordGenerationDisabled;
  }

  // User is not eligible.
  if (!optimization_keyed_service_) {
    if (logger) {
      logger->LogMessage(
          Logger::STRING_PASSWORD_CHANGE_MODEL_EXECUTION_NOT_ALLOWED);
    }
    return PasswordChangeAvailability::kModelExecutionNotAllowed;
  }

  // Chrome shouldn't offer to save password. Since during password change a
  // password is saved, it shouldn't be offered.
  if (!settings_service_ ||
      !settings_service_->IsSettingEnabled(
          password_manager::PasswordManagerSetting::kOfferToSavePasswords)) {
    if (logger) {
      logger->LogMessage(Logger::STRING_PASSWORD_CHANGE_SAVING_DISABLED);
    }
    return PasswordChangeAvailability::kPasswordSavingDisabled;
  }

  // The feature is disabled by enterprise policy.
  constexpr int kPolicyDisabled =
      std::to_underlying(optimization_guide::EnterprisePolicyValue::kDisable);
  if (pref_service_->GetInteger(
          optimization_guide::prefs::
              kAutomatedPasswordChangeEnterprisePolicyAllowed) ==
      kPolicyDisabled) {
    if (logger) {
      logger->LogMessage(Logger::STRING_PASSWORD_CHANGE_DISABLED_BY_POLICY);
    }
    return PasswordChangeAvailability::kDisabledByPolicy;
  }

  // The preference is disabled by the user in settings (and feature is enabled)
  if (!pref_service_->GetBoolean(
          password_manager::prefs::kAutomatedPasswordChangeEnabled) &&
      base::FeatureList::IsEnabled(
          password_change::features::
              kPasswordChangeWithPrivateInferenceLoginCheck)) {
    if (logger) {
      logger->LogMessage(Logger::STRING_PASSWORD_CHANGE_DISABLED_BY_USER);
    }
    return PasswordChangeAvailability::kDisabledByUser;
  }

  if (!pref_service_->GetInteger(
          password_manager::prefs::kTotalPasswordsAvailableForAccount) &&
      !pref_service_->GetInteger(
          password_manager::prefs::kTotalPasswordsAvailableForProfile)) {
    return PasswordChangeAvailability::kNoSavedPasswords;
  }

  if (base::Time::Now() -
          pref_service_->GetTime(
              password_manager::prefs::kLastNegativePasswordChangeTimestamp) <
      kThrottleDuration) {
    return PasswordChangeAvailability::kThrottled;
  }

  return PasswordChangeAvailability::kAvailable;
}

PasswordChangeAvailability ChromePasswordChangeService::GetPerSiteAvailability(
    const password_manager::LeakedPasswordDetails& details,
    bool is_non_password_login_detected) const {
  auto [log_manager, logger] = CreateLoggerPair(log_router_);

  auto general_availability = GetGeneralAvailability();
  if (general_availability != PasswordChangeAvailability::kAvailable) {
    return general_availability;
  }

  const password_manager::PasswordForm& form = details.credentials;
  if (form.IsLikelySignupForm() || form.new_password_element_renderer_id) {
    if (logger) {
      logger->LogMessage(Logger::STRING_PASSWORD_CHANGE_SIGNUP_FORM);
    }
    return PasswordChangeAvailability::kSignupForm;
  }

  if (GetChangePasswordURLOverride(form.url).is_valid()) {
    if (logger) {
      logger->LogMessage(Logger::STRING_PASSWORD_CHANGE_OVERRIDDEN_BY_SWITCH);
    }
    return PasswordChangeAvailability::kAvailable;
  }

  // Records whether AffiliationService provided a change password URL (even
  // for Glic).
  const bool has_change_url =
      details.change_password_url_match.has_value() &&
      details.change_password_url_match->has_change_password_url();
  base::UmaHistogramBoolean(kHasPasswordChangeUrlHistogram, has_change_url);
  if (logger) {
    logger->LogBoolean(Logger::STRING_PASSWORD_CHANGE_URL_AVAILABLE,
                       has_change_url);
  }

  if (!ResolveChangePasswordUrl(details).has_value()) {
    if (logger && !details.change_password_url_match.has_value()) {
      logger->LogMessage(
          Logger::STRING_PASSWORD_CHANGE_AFFILIATION_DATA_UNAVAILABLE);
    }
    return PasswordChangeAvailability::kNotSupportedSite;
  }

  if (is_non_password_login_detected) {
    if (logger) {
      logger->LogBoolean(Logger::STRING_PASSWORD_CHANGE_NON_PASSWORD_LOGIN,
                         true);
    }
    return PasswordChangeAvailability::kNonPasswordLogin;
  }

  if (!IsPasswordFieldVisible(form)) {
    return PasswordChangeAvailability::kInvisiblePasswordField;
  }

  return PasswordChangeAvailability::kAvailable;
}
#endif

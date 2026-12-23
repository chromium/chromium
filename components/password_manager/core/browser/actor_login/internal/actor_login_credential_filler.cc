// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/actor_login/internal/actor_login_credential_filler.h"

#include <algorithm>
#include <ranges>
#include <utility>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/concurrent_closures.h"
#include "base/notimplemented.h"
#include "base/strings/to_string.h"
#include "base/task/single_thread_task_runner.h"
#include "base/types/expected.h"
#include "components/affiliations/core/browser/affiliation_service.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/save_password_progress_logger.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/password_manager/core/browser/actor_login/actor_login_quality_logger_interface.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/password_manager/core/browser/actor_login/internal/actor_login_form_finder.h"
#include "components/password_manager/core/browser/browser_save_password_progress_logger.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_form_cache.h"
#include "components/password_manager/core/browser/password_form_manager.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/password_manager/core/browser/password_manager_driver.h"
#include "components/password_manager/core/browser/password_manager_interface.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/strings/grit/components_strings.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "url/origin.h"

namespace actor_login {

using autofill::FieldRendererId;
using autofill::SavePasswordProgressLogger;
using password_manager::BrowserSavePasswordProgressLogger;
using password_manager::PasswordForm;
using password_manager::PasswordFormCache;
using password_manager::PasswordFormManager;
using password_manager::PasswordManagerClient;
using password_manager::PasswordManagerDriver;
using password_manager::PasswordManagerInterface;

using Logger = autofill::SavePasswordProgressLogger;

namespace {

bool IsAffiliatedOrigin(const std::vector<affiliations::Facet>& facets,
                        const url::Origin& current_origin) {
  for (const auto& facet : facets) {
    if (!facet.uri.IsValidWebFacetURI()) {
      continue;
    }
    url::Origin affiliated_origin =
        url::Origin::Create(GURL(facet.uri.canonical_spec()));
    if (current_origin.IsSameOriginWith(affiliated_origin)) {
      return true;
    }
  }
  return false;
}

std::unique_ptr<BrowserSavePasswordProgressLogger> GetLogger(
    PasswordManagerClient* client) {
  autofill::LogManager* log_manager = client->GetCurrentLogManager();
  if (log_manager && log_manager->IsLoggingActive()) {
    return std::make_unique<BrowserSavePasswordProgressLogger>(log_manager);
  }

  return nullptr;
}

void LogStatus(BrowserSavePasswordProgressLogger* logger,
               SavePasswordProgressLogger::StringID label,
               const std::string& value = "") {
  if (!logger) {
    return;
  }
  if (value.empty()) {
    logger->LogMessage(label);
  } else {
    logger->LogString(label, value);
  }
}

LoginStatusResult GetEndFillingResult(bool username_filled,
                                      bool password_filled) {
  if (username_filled && password_filled) {
    return LoginStatusResult::kSuccessUsernameAndPasswordFilled;
  }

  if (username_filled) {
    return LoginStatusResult::kSuccessUsernameFilled;
  }

  if (password_filled) {
    return LoginStatusResult::kSuccessPasswordFilled;
  }

  return LoginStatusResult::kErrorNoFillableFields;
}

}  // namespace

ActorLoginCredentialFiller::ActorLoginCredentialFiller(
    const url::Origin& main_frame_origin,
    const Credential& credential,
    bool should_store_permission,
    PasswordManagerClient* client,
    scoped_refptr<ActorLoginQualityLoggerInterface> mqls_logger,
    base::TimeTicks attempt_login_start_time,
    IsTaskInFocus is_task_in_focus,
    FrameFillingStartedCallback frame_filling_started_cb,
    LoginStatusResultOrErrorReply callback)
    : origin_(main_frame_origin),
      credential_(credential),
      should_store_permission_(should_store_permission),
      client_(client),
      mqls_logger_(mqls_logger),
      start_time_(base::TimeTicks::Now()),
      attempt_login_start_time_(attempt_login_start_time),
      login_form_finder_(std::make_unique<ActorLoginFormFinder>(client_)),
      is_task_in_focus_(std::move(is_task_in_focus)),
      on_frame_filling_started_cb_(std::move(frame_filling_started_cb)),
      callback_(std::move(callback)) {}

ActorLoginCredentialFiller::~ActorLoginCredentialFiller() {
  if (mqls_logger_) {
    mqls_logger_->AddAttemptLoginDetails(std::move(attempt_login_logs_));
  }
}

void ActorLoginCredentialFiller::AttemptLogin(
    password_manager::PasswordManagerInterface* password_manager) {
  CHECK(client_);
  CHECK(password_manager);

  std::unique_ptr<BrowserSavePasswordProgressLogger> logger =
      GetLogger(client_);

  LogStatus(logger.get(), Logger::STRING_ACTOR_LOGIN_FILLING_ATTEMPT_STARTED);

  // The check is added separately in order to differentiate between having
  // no signin form on the page and filling being disallowed.
  if (!client_->IsFillingEnabled(origin_)) {
    LogStatus(logger.get(), Logger::STRING_ACTOR_LOGIN_FILLING_NOT_ALLOWED);
    BuildAttemptLoginOutcome(AttemptLoginOutcomeMqls::kFillingNotAllowed);
    std::move(callback_).Run(
        base::unexpected(ActorLoginError::kFillingNotAllowed));
    return;
  }

  // If the origin matches exactly, proceed immediately.
  if (origin_.IsSameOriginWith(credential_.request_origin)) {
    FetchEligibleForms(
        base::BindOnce(&ActorLoginCredentialFiller::ProcessRetrievedForms,
                       weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  // Otherwise, check if `origin_` and `credential_.request_origin` are
  // strongly affiliated.
  affiliations::AffiliationService* affiliation_service =
      client_->GetAffiliationService();
  if (affiliation_service) {
    affiliation_service->GetAffiliationsAndBranding(
        affiliations::FacetURI::FromPotentiallyInvalidSpec(
            credential_.request_origin.GetURL().spec()),
        base::BindOnce(&ActorLoginCredentialFiller::OnAffiliationsReceived,
                       weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  LogStatus(logger.get(),
            Logger::STRING_ACTOR_LOGIN_PRIMARY_MAIN_FRAME_ORIGIN_CHANGED);
  BuildAttemptLoginOutcome(AttemptLoginOutcomeMqls::kInvalidCredential);
  std::move(callback_).Run(LoginStatusResult::kErrorInvalidCredential);
}

void ActorLoginCredentialFiller::OnPrimaryPageChanged() {
  login_form_finder_.reset();
  device_authenticator_.reset();
  BuildAttemptLoginOutcome(
      AttemptLoginOutcomeMqls::kFillingInterruptedByPageChange);
  std::move(callback_).Run(LoginStatusResult::kErrorPageChangedDuringFilling);
}

void ActorLoginCredentialFiller::OnAffiliationsReceived(
    const std::vector<affiliations::Facet>& results,
    bool success) {
  std::unique_ptr<BrowserSavePasswordProgressLogger> logger =
      GetLogger(client_);

  if (success && IsAffiliatedOrigin(results, origin_)) {
    LogStatus(logger.get(),
              Logger::STRING_ACTOR_LOGIN_ATTEMPT_LOGIN_ON_AFFILIATED_ORIGIN);
    FetchEligibleForms(
        base::BindOnce(&ActorLoginCredentialFiller::ProcessRetrievedForms,
                       weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  LogStatus(logger.get(),
            Logger::STRING_ACTOR_LOGIN_PRIMARY_MAIN_FRAME_ORIGIN_CHANGED);
  BuildAttemptLoginOutcome(AttemptLoginOutcomeMqls::kInvalidCredential);
  std::move(callback_).Run(LoginStatusResult::kErrorInvalidCredential);
}

void ActorLoginCredentialFiller::FetchEligibleForms(
    base::OnceCallback<
        void(std::vector<raw_ptr<password_manager::PasswordFormManager>>)>
        on_forms_retrieved_cb) {
  CHECK(network::IsOriginPotentiallyTrustworthy(origin_));
  auto log_parsed_forms_details =
      [](base::WeakPtr<ActorLoginCredentialFiller> filler,
         FormFinderResult form_finder_result) {
        if (filler) {
          for (auto& detail : form_finder_result.parsed_forms_details) {
            *filler->attempt_login_logs_.add_parsed_form_details() =
                std::move(detail);
          }
        }
        return std::move(form_finder_result.eligible_managers);
      };

  login_form_finder_->GetEligibleLoginFormManagersAsync(
      origin_,
      base::BindOnce(log_parsed_forms_details, weak_ptr_factory_.GetWeakPtr())
          .Then(std::move(on_forms_retrieved_cb)));
}

void ActorLoginCredentialFiller::ProcessRetrievedForms(
    std::vector<raw_ptr<password_manager::PasswordFormManager>>
        eligible_managers) {
  std::unique_ptr<BrowserSavePasswordProgressLogger> logger =
      GetLogger(client_);

  password_manager::PasswordFormManager* signin_form_manager = nullptr;
  const password_manager::StoredCredential* stored_credential = nullptr;
  std::tie(signin_form_manager, stored_credential) =
      FindReferenceFormAndCredential(eligible_managers);

  if (!signin_form_manager) {
    LogStatus(logger.get(), Logger::STRING_ACTOR_LOGIN_NO_SIGNIN_FORM);
    BuildAttemptLoginOutcome(AttemptLoginOutcomeMqls::kNoSignInForm);
    std::move(callback_).Run(LoginStatusResult::kErrorNoSigninForm);
    return;
  }

  if (!stored_credential) {
    LogStatus(logger.get(), Logger::STRING_ACTOR_LOGIN_INVALID_CREDENTIAL);
    BuildAttemptLoginOutcome(AttemptLoginOutcomeMqls::kInvalidCredential);
    std::move(callback_).Run(LoginStatusResult::kErrorInvalidCredential);
    return;
  }

  if (!base::FeatureList::IsEnabled(
          password_manager::features::kDeviceReauthRefactor)) {
    device_authenticator_ = client_->GetDeviceAuthenticator();
  }

  bool is_primary_main_frame =
      signin_form_manager->GetDriver()->IsInPrimaryMainFrame();

  MaybeReauthAndFillAllEligibleFields(
      std::move(eligible_managers),
      password_manager::CloneStoredCredential(*stored_credential),
      is_primary_main_frame);
}

std::pair<password_manager::PasswordFormManager*,
          const password_manager::StoredCredential*>
ActorLoginCredentialFiller::FindReferenceFormAndCredential(
    const std::vector<raw_ptr<password_manager::PasswordFormManager>>&
        eligible_managers) {
  // Try to find a manager where the credential is an exact match.
  for (password_manager::PasswordFormManager* manager : eligible_managers) {
    const password_manager::StoredCredential* match =
        GetMatchingStoredCredential(*manager);
    if (match && password_manager_util::GetMatchType(*match) ==
                     password_manager_util::GetLoginMatchType::kExact) {
      return {manager, match};
    }
  }

  // Try to find a manager where the credential is an affiliated match.
  for (password_manager::PasswordFormManager* manager : eligible_managers) {
    const password_manager::StoredCredential* match =
        GetMatchingStoredCredential(*manager);
    if (match && password_manager_util::GetMatchType(*match) ==
                     password_manager_util::GetLoginMatchType::kAffiliated) {
      return {manager, match};
    }
  }

  password_manager::PasswordFormManager* preferred_manager =
      ActorLoginFormFinder::GetSigninFormManager(eligible_managers);
  // Note: this will be PSL-match form, if one exists,  however, if a permanent
  // permission is used, `GetMatchingStoredCredential` will return nullptr,
  // because it shouldn't be filled in PSL-matched forms.
  if (preferred_manager) {
    return {preferred_manager, GetMatchingStoredCredential(*preferred_manager)};
  }

  return {nullptr, nullptr};
}

void ActorLoginCredentialFiller::MaybeReauthAndFillAllEligibleFields(
    std::vector<raw_ptr<password_manager::PasswordFormManager>>
        eligible_managers,
    password_manager::StoredCredential stored_credential,
    bool is_primary_main_frame) {
  // TODO(crbug.com/458711310): Avoid re-calling this method after fetching
  // forms if re-authentication occurs before filling.
  if (IsReauthBeforeFillingRequired()) {
    base::OnceCallback<void(
        std::vector<raw_ptr<password_manager::PasswordFormManager>>)>
        fill_all_fields_cb =
            base::BindOnce(&ActorLoginCredentialFiller::FillAllEligibleFields,
                           weak_ptr_factory_.GetWeakPtr(),
                           std::move(stored_credential), is_primary_main_frame);

    AttemptReauth(base::BindOnce(
        &ActorLoginCredentialFiller::FetchEligibleForms,
        weak_ptr_factory_.GetWeakPtr(), std::move(fill_all_fields_cb)));
    return;
  }

  FillAllEligibleFields(std::move(stored_credential), is_primary_main_frame,
                        std::move(eligible_managers));
}

void ActorLoginCredentialFiller::AttemptReauth(base::OnceClosure on_reauth_cb) {
  std::unique_ptr<BrowserSavePasswordProgressLogger> logger =
      GetLogger(client_);
  LogStatus(logger.get(), Logger::STRING_ACTOR_LOGIN_WAITING_FOR_REAUTH);

  if (!is_task_in_focus_.Run()) {
    BuildAttemptLoginOutcome(AttemptLoginOutcomeMqls::kReauthRequired);
    std::move(callback_).Run(LoginStatusResult::kErrorDeviceReauthRequired);
    return;
  }

  ReauthenticateAndFill(std::move(on_reauth_cb));
}

const password_manager::StoredCredential*
ActorLoginCredentialFiller::GetMatchingStoredCredential(
    const PasswordFormManager& signin_form_manager) {
  const password_manager::StoredCredential* matching_stored_credential =
      nullptr;
  for (const password_manager::StoredCredential& stored_credential_form :
       signin_form_manager.GetBestMatches()) {
    // Don't consider weakly affiliated credentials (grouped) because they are
    // not provided in the "Get" step and thus don't actually match the
    // credential that was selected for filling.
    if (password_manager_util::GetMatchType(stored_credential_form) ==
        password_manager_util::GetLoginMatchType::kGrouped) {
      continue;
    }

    // PSL matches are never assigned persistent permission during discovery.
    // If we are attempting to use a persistent permission, the intended target
    // was an exact or affiliated match. We must not allow falling back to a
    // PSL match.
    if (credential_.has_persistent_permission &&
        password_manager_util::GetMatchType(stored_credential_form) ==
            password_manager_util::GetLoginMatchType::kPSL) {
      continue;
    }

    if (stored_credential_form.username_value == credential_.username &&
        stored_credential_form.signon_realm == credential_.signon_realm) {
      matching_stored_credential = &stored_credential_form;
      break;
    }
  }
  return matching_stored_credential;
}

bool ActorLoginCredentialFiller::DoesStoredCredentialBelongToManager(
    const password_manager::PasswordFormManager* manager,
    const password_manager::StoredCredential& stored_credential) {
  // If the stored credential matched the reference form exactly or via
  // affiliation, we restrict filling to only those managers where the
  // credential is also of the same match type. This prevents filling an
  // exact credential into affiliated sibling same-site iframes.
  // Vice-versa isn't possible anyway, because we already check to see if there
  // are any exact matches. If we landed on an affiliated match, there were no
  // exact matches.
  // The logic also prevents filling any strong matches into weak (PSL-matched)
  // sibling iframes.
  password_manager_util::GetLoginMatchType ref_match_type =
      password_manager_util::GetMatchType(stored_credential);
  return std::ranges::any_of(
      manager->GetBestMatches().begin(), manager->GetBestMatches().end(),
      [&stored_credential,
       ref_match_type](const password_manager::StoredCredential& best_match) {
        if (!password_manager::AreStoredCredentialUniqueKeysEqual(
                stored_credential, best_match)) {
          return false;
        }
        password_manager_util::GetLoginMatchType best_match_type =
            password_manager_util::GetMatchType(best_match);
        if (ref_match_type ==
                password_manager_util::GetLoginMatchType::kExact ||
            ref_match_type ==
                password_manager_util::GetLoginMatchType::kAffiliated) {
          return best_match_type == ref_match_type;
        }
        return true;
      });
}

bool ActorLoginCredentialFiller::IsReauthBeforeFillingRequired() {
  if (!base::FeatureList::IsEnabled(
          password_manager::features::kDeviceReauthRefactor)) {
    return client_->IsReauthBeforeFillingRequiredLegacy(
        device_authenticator_.get());
  }
  std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker> checker =
      client_->GetDeviceAuthAvailabilityChecker();
  return client_->IsReauthBeforeFillingRequired(checker.get());
}

void ActorLoginCredentialFiller::ReauthenticateAndFill(
    base::OnceClosure fill_form_cb) {
  if (base::FeatureList::IsEnabled(
          password_manager::features::kDeviceReauthRefactor)) {
    device_authenticator_ = client_->GetDeviceAuthenticator();
  }
  CHECK(device_authenticator_);

  std::u16string message;
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_IOS)
  const std::u16string origin =
      base::UTF8ToUTF16(password_manager::GetShownOrigin(origin_));
  message =
      l10n_util::GetStringFUTF16(IDS_PASSWORD_MANAGER_FILLING_REAUTH, origin);
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS) ||
        // BUILDFLAG(IS_IOS)
  auto on_reauth_completed =
      base::BindOnce(&ActorLoginCredentialFiller::OnDeviceReauthCompleted,
                     weak_ptr_factory_.GetWeakPtr(), std::move(fill_form_cb));

  reauth_start_time_ = base::TimeTicks::Now();
  device_authenticator_->AuthenticateWithMessage(
      message, password_manager::metrics_util::TimeCallbackMediumTimes(
                   std::move(on_reauth_completed),
                   "PasswordManager.ActorLogin.AuthenticationTime2"));
}

void ActorLoginCredentialFiller::OnDeviceReauthCompleted(
    base::OnceClosure fill_form_cb,
    bool authenticated) {
  if (!authenticated) {
    std::unique_ptr<BrowserSavePasswordProgressLogger> logger =
        GetLogger(client_);
    LogStatus(logger.get(), Logger::STRING_ACTOR_LOGIN_REAUTH_FAILED);
    BuildAttemptLoginOutcome(AttemptLoginOutcomeMqls::kReauthFailed);
    std::move(callback_).Run(LoginStatusResult::kErrorDeviceReauthFailed);
    return;
  }

  std::move(fill_form_cb).Run();
}

void ActorLoginCredentialFiller::FillAllEligibleFields(
    password_manager::StoredCredential stored_credential,
    bool should_skip_iframes,
    std::vector<raw_ptr<password_manager::PasswordFormManager>>
        eligible_managers) {
  if (reauth_start_time_.has_value()) {
    base::TimeDelta reauth_duration =
        base::TimeTicks::Now() - reauth_start_time_.value();
    start_time_ += reauth_duration;
  }
  base::ConcurrentClosures concurrent_filling;
  if (should_skip_iframes) {
    std::erase_if(eligible_managers,
                  [](const PasswordFormManager* form_manager) {
                    return !form_manager->GetDriver()->IsInPrimaryMainFrame();
                  });
  }
  std::erase_if(eligible_managers, [&](const PasswordFormManager* manager) {
    return !DoesStoredCredentialBelongToManager(manager, stored_credential);
  });

  // TODO(crbug.com/504573041): Consider removing frames where we failed to
  // fill. This would need to be done after filling is done though.
  // If the filters above removed every form, there is nothing to fill and no
  // login context to record. The attempt then ends in `kErrorNoFillableFields`.
  if (on_frame_filling_started_cb_ && !eligible_managers.empty()) {
    // Several frames may be filled, but only the first one's origin is passed
    // on. This is enough: all frames left in `eligible_managers` are same-site
    // with the main frame and match the credential with the same strength
    // (exact, affiliated or PSL; see `DoesStoredCredentialBelongToManager()`),
    // so the OTP origin check reaches the same decision whichever of them is
    // used.
    // `eligible_managers` only contains forms with a live driver (see
    // `ActorLoginFormFinder::OnAllEligibleChecksCompleted()`).
    const url::Origin login_form_origin =
        eligible_managers.front()->GetDriver()->GetLastCommittedOrigin();
    std::move(on_frame_filling_started_cb_)
        .Run(
            login_form_origin,
            base::ToVector(eligible_managers, [](PasswordFormManager* manager) {
              return manager->GetFrameId();
            }));
  }

  for (PasswordFormManager* manager : eligible_managers) {
    if (manager->GetMetricsRecorder()) {
      // Sets the time in which the attempt login started to compute
      // how long it took until a successful login submission.
      manager->GetMetricsRecorder()->SetActorLoginStartTime(
          attempt_login_start_time_);
    }

    if (should_store_permission_) {
      manager->SetShouldStoreActorLoginPermission();
    }

    const password_manager::PasswordForm* parsed_form =
        manager->GetParsedObservedForm();
    autofill::FormGlobalId form_global_id = parsed_form->form_data.global_id();
    ActorLoginFormFinder::SetFormData(
        *filling_results_[form_global_id].mutable_form_data(), *parsed_form);

    FillField(manager->GetDriver().get(), form_global_id,
              parsed_form->username_element_renderer_id,
              stored_credential.username_value, FieldType::kUsername,
              concurrent_filling.CreateClosure());
    FillField(manager->GetDriver().get(), form_global_id,
              parsed_form->password_element_renderer_id,
              stored_credential.password_value.value(), FieldType::kPassword,
              concurrent_filling.CreateClosure());
  }

  std::move(concurrent_filling)
      .Done(base::BindOnce(&ActorLoginCredentialFiller::OnFillingDone,
                           weak_ptr_factory_.GetWeakPtr()));
}

void ActorLoginCredentialFiller::FillField(
    PasswordManagerDriver* driver,
    autofill::FormGlobalId form_global_id,
    FieldRendererId field_renderer_id,
    const std::u16string& value,
    FieldType type,
    base::OnceClosure closure) {
  if (field_renderer_id.is_null()) {
    ProcessSingleFillingResult(form_global_id, type, field_renderer_id, false);
    std::move(closure).Run();
    return;
  }
  driver->FillField(
      field_renderer_id, value,
      autofill::FieldPropertiesFlags::kAutofilledActorLogin,
      autofill::IsSensitiveValue(type == FieldType::kPassword),
      base::BindOnce(&ActorLoginCredentialFiller::ProcessSingleFillingResult,
                     weak_ptr_factory_.GetWeakPtr(), form_global_id, type,
                     field_renderer_id)
          .Then(std::move(closure)));
}

void ActorLoginCredentialFiller::ProcessSingleFillingResult(
    autofill::FormGlobalId form_id,
    FieldType field_type,
    FieldRendererId field_id,
    bool success) {
  std::unique_ptr<BrowserSavePasswordProgressLogger> logger =
      GetLogger(client_);
  LogStatus(logger.get(), Logger::STRING_ACTOR_LOGIN_FILLING_FIELD_WITH_ID,
            base::ToString(field_id));
  switch (field_type) {
    case FieldType::kUsername: {
      LogStatus(logger.get(), Logger::STRING_ACTOR_LOGIN_USERNAME_FILL_SUCCESS,
                base::ToString(success));
      username_filled_ = username_filled_ || success;
      if (!field_id.is_null()) {
        filling_results_[form_id].set_was_username_filled(success);
      }
      break;
    }
    case FieldType::kPassword: {
      LogStatus(logger.get(), Logger::STRING_ACTOR_LOGIN_PASSWORD_FILL_SUCCESS,
                base::ToString(success));
      password_filled_ = password_filled_ || success;
      if (!field_id.is_null()) {
        filling_results_[form_id].set_was_password_filled(success);
      }
      break;
    }
  };
}

void ActorLoginCredentialFiller::BuildAttemptLoginOutcome(
    AttemptLoginOutcomeMqls outcome) {
  base::TimeDelta request_duration = base::TimeTicks::Now() - start_time_;
  attempt_login_logs_.set_attempt_login_time_ms(
      ukm::GetSemanticBucketMinForDurationTiming(
          request_duration.InMilliseconds()));
  attempt_login_logs_.set_outcome(OutcomeEnumToProtoType(outcome));

  for (const auto& [_, filling_result] : filling_results_) {
    attempt_login_logs_.add_filling_form_result()->CopyFrom(filling_result);
  }
}

void ActorLoginCredentialFiller::OnFillingDone() {
  LoginStatusResult result =
      GetEndFillingResult(username_filled_, password_filled_);
  base::TimeDelta time_to_fill =
      base::TimeTicks::Now() - attempt_login_start_time_;

  switch (result) {
    case LoginStatusResult::kSuccessUsernameAndPasswordFilled:
      base::UmaHistogramMediumTimes(
          "PasswordManager.ActorLogin.TimeToUsernameAndPasswordFilled",
          time_to_fill);
      BuildAttemptLoginOutcome(AttemptLoginOutcomeMqls::kSuccess);
      break;
    case LoginStatusResult::kSuccessUsernameFilled:
      base::UmaHistogramMediumTimes(
          "PasswordManager.ActorLogin.TimeToUsernameFilled", time_to_fill);
      BuildAttemptLoginOutcome(AttemptLoginOutcomeMqls::kSuccess);
      break;
    case LoginStatusResult::kSuccessPasswordFilled:
      base::UmaHistogramMediumTimes(
          "PasswordManager.ActorLogin.TimeToPasswordFilled", time_to_fill);
      BuildAttemptLoginOutcome(AttemptLoginOutcomeMqls::kSuccess);
      break;
    case LoginStatusResult::kErrorNoFillableFields:
      BuildAttemptLoginOutcome(AttemptLoginOutcomeMqls::kNoFillableFields);
      break;
    case LoginStatusResult::kErrorInvalidCredential:
    case LoginStatusResult::kErrorNoSigninForm:
    case LoginStatusResult::kErrorDeviceReauthRequired:
    case LoginStatusResult::kErrorDeviceReauthFailed:
    case LoginStatusResult::kSuccessFederated:
    case LoginStatusResult::kErrorFederatedContinuation:
    case LoginStatusResult::kErrorFederatedAccountNotLoggedIn:
    case LoginStatusResult::kErrorFederatedAccountIsSignUp:
    case LoginStatusResult::kErrorFederatedAccountNotAvailable:
    case LoginStatusResult::kErrorFederatedIdpReturnedError:
    case LoginStatusResult::kErrorFederatedIdpNetworkError:
    case LoginStatusResult::kErrorFederatedTokenRequestAborted:
    case LoginStatusResult::kErrorFederatedFrameNotActive:
    case LoginStatusResult::kErrorFederatedExpectedAccountNotPresent:
    case LoginStatusResult::kErrorFederatedTimeout:
    case LoginStatusResult::kRequiresButtonClick:
    case LoginStatusResult::kErrorPageChangedDuringFilling:
      NOTREACHED();
  }

  std::move(callback_).Run(result);
}

}  // namespace actor_login

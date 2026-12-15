// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/actor_login/internal/actor_login_password_credentials_fetcher.h"

#include <algorithm>
#include <memory>
#include <ranges>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/autofill/core/common/save_password_progress_logger.h"
#include "components/password_manager/core/browser/actor_login/actor_login_quality_logger_interface.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/password_manager/core/browser/browser_save_password_progress_logger.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/form_fetcher.h"
#include "components/password_manager/core/browser/form_fetcher_impl.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_cache.h"
#include "components/password_manager/core/browser/password_form_digest.h"
#include "components/password_manager/core/browser/password_form_manager.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/password_manager/core/browser/password_manager_interface.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/url_formatter/elide_url.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "url/origin.h"

namespace actor_login {

namespace {

using autofill::SavePasswordProgressLogger;
using password_manager::BrowserSavePasswordProgressLogger;
using password_manager::PasswordManagerClient;

using GetCredentialsOutcome = optimization_guide::proto::
    ActorLoginQuality_GetCredentialsDetails_GetCredentialsOutcome;
using Logger = autofill::SavePasswordProgressLogger;
using PermissionDetails = optimization_guide::proto::
    ActorLoginQuality_GetCredentialsDetails_PermissionDetails;

std::unique_ptr<BrowserSavePasswordProgressLogger> GetLogger(
    PasswordManagerClient* client) {
  if (!client) {
    return nullptr;
  }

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

void LogStatus(BrowserSavePasswordProgressLogger* logger,
               SavePasswordProgressLogger::StringID label,
               bool value) {
  if (!logger) {
    return;
  }
  logger->LogBoolean(label, value);
}

void LogStatus(BrowserSavePasswordProgressLogger* logger,
               SavePasswordProgressLogger::StringID label,
               int value) {
  if (!logger) {
    return;
  }
  logger->LogNumber(label, value);
}

int64_t ComputeRequestDurationForLogs(base::TimeTicks start_time) {
  base::TimeDelta request_duration = base::TimeTicks::Now() - start_time;
  return ukm::GetSemanticBucketMinForDurationTiming(
      request_duration.InMilliseconds());
}

Credential PasswordFormToCredential(
    url::Origin request_origin,
    bool immediately_available_to_login,
    const password_manager::PasswordForm& form) {
  CHECK(form.match_type);
  CHECK_NE(form.match_type.value(), affiliations::MatchType::kGrouped);
  Credential credential;
  credential.username = form.username_value;
  credential.source_site_or_app =
      actor_login::ActorLoginFormFinder::GetSourceSiteOrAppFromUrl(form.url);
  credential.signon_realm = form.signon_realm;
  credential.request_origin = request_origin;
  // NOTE: Actor logins are only allowed in secure contexts, so omitting the
  // scheme for display is permissible.
  credential.display_origin = url_formatter::FormatOriginForSecurityDisplay(
      request_origin, url_formatter::SchemeDisplay::OMIT_HTTP_AND_HTTPS);
  credential.immediatelyAvailableToLogin = immediately_available_to_login;
  credential.has_persistent_permission =
      form.actor_login_approved &&
      // Weak matches do not share the same permission.
      !password_manager_util::IsCredentialWeakMatch(form);
  return credential;
}

// Goes through all matches and either picks the first non-weak match with
// permission or returns all matches as `Credential`.
std::vector<Credential> ConstructCredentialsList(
    base::span<const password_manager::StoredCredential> best_matches,
    const url::Origin& request_origin,
    bool immediately_available_to_login) {
  std::vector<Credential> result;
  for (const auto& cred : best_matches) {
    // Don't consider weakly affiliated (grouped) credentials because they are
    // low confidence matches and would require additional user confirmation.
    if (cred.match_type.value() == affiliations::MatchType::kGrouped) {
      continue;
    }
    result.push_back(
        PasswordFormToCredential(request_origin, immediately_available_to_login,
                                 password_manager::ToPasswordForm(cred)));
  }

  return result;
}
}  // namespace

ActorLoginPasswordCredentialsFetcher::ActorLoginPasswordCredentialsFetcher(
    const url::Origin& origin,
    password_manager::PasswordManagerClient* client,
    password_manager::PasswordManagerInterface* password_manager,
    scoped_refptr<ActorLoginQualityLoggerInterface> mqls_logger)
    : request_origin_(origin),
      password_manager_(password_manager),
      client_(client),
      mqls_logger_(mqls_logger),
      start_time_(base::TimeTicks::Now()),
      login_form_finder_(std::make_unique<ActorLoginFormFinder>(client)) {}

ActorLoginPasswordCredentialsFetcher::~ActorLoginPasswordCredentialsFetcher() {
  ResetFormFetcherObservation();
  if (mqls_logger_) {
    mqls_logger_->SetGetCredentialsDetails(std::move(get_credentials_logs_));
  }
}

void ActorLoginPasswordCredentialsFetcher::Fetch(FetchResultCallback callback) {
  callback_ = std::move(callback);

  std::unique_ptr<BrowserSavePasswordProgressLogger> logger =
      GetLogger(client_);
  LogStatus(logger.get(),
            Logger::STRING_ACTOR_LOGIN_GET_CREDENTIALS_FETCHING_STARTED);

  // The check is added separately in order to differentiate between having
  // no signin form on the page and filling being disallowed.
  if (!client_->IsFillingEnabled(request_origin_)) {
    LogStatus(logger.get(), Logger::STRING_ACTOR_LOGIN_FILLING_NOT_ALLOWED);
    get_credentials_logs_.set_outcome(
        OutcomeEnumToProtoType(GetCredentialsOutcomeMqls::kFillingNotAllowed));
    get_credentials_logs_.set_getting_credentials_time_ms(
        ComputeRequestDurationForLogs(start_time_));

    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(callback_), std::vector<Credential>(),
            ActorLoginCredentialsFetcher::Status::kFillingNotAllowed));
    return;
  }

  login_form_finder_->GetEligibleLoginFormManagersAsync(
      request_origin_, base::BindOnce(&ActorLoginPasswordCredentialsFetcher::
                                          OnEligibleLoginFormManagersRetrieved,
                                      weak_ptr_factory_.GetWeakPtr()));
}

void ActorLoginPasswordCredentialsFetcher::OnEligibleLoginFormManagersRetrieved(
    FormFinderResult form_finder_result) {
  std::unique_ptr<BrowserSavePasswordProgressLogger> logger =
      GetLogger(client_);

  for (auto& form_detail : form_finder_result.parsed_forms_details) {
    *get_credentials_logs_.add_parsed_form_details() = std::move(form_detail);
  }

  password_manager::PasswordFormManager* signin_form_manager =
      ActorLoginFormFinder::GetSigninFormManager(
          form_finder_result.eligible_managers);

  immediately_available_to_login_ = signin_form_manager != nullptr;
  LogStatus(logger.get(),
            Logger::STRING_ACTOR_LOGIN_GET_CREDENTIALS_SIGNIN_FORM_EXISTS,
            immediately_available_to_login_);
  if (signin_form_manager) {
    form_fetcher_ = signin_form_manager->GetFormFetcher();
    form_fetcher_destruction_subscription_ =
        form_fetcher_->RegisterDestructionCallback(base::BindOnce(
            &ActorLoginPasswordCredentialsFetcher::OnFormFetcherDestroyed,
            weak_ptr_factory_.GetWeakPtr()));
    // If `form_fetcher_` has already fetched credentials before, this will
    // trigger `OnFetchCompleted()` asynchronously.
    form_fetcher_->AddConsumer(this);
  } else {
    StartOwnedFormFetch();
  }
}

void ActorLoginPasswordCredentialsFetcher::OnFetchCompleted() {
  CHECK(form_fetcher_);
  std::unique_ptr<BrowserSavePasswordProgressLogger> logger =
      GetLogger(password_manager_->GetClient());

  std::vector<Credential> credentials =
      ConstructCredentialsList(form_fetcher_->GetBestMatches(), request_origin_,
                               immediately_available_to_login_);

  ResetFormFetcherObservation();

  LogStatus(logger.get(),
            Logger::STRING_ACTOR_LOGIN_GET_CREDENTIALS_NUM_CREDENTIALS,
            static_cast<int>(credentials.size()));

  if (mqls_logger_) {
    BuildGetCredentialsOutcome(credentials);
  }

  std::move(callback_).Run(std::move(credentials),
                           ActorLoginCredentialsFetcher::Status::kSuccess);
}

void ActorLoginPasswordCredentialsFetcher::OnFormFetcherDestroyed() {
  // The non-owned `FormFetcher` was destroyed before delivering results. Fall
  // back to an owned fetcher so `callback_` still resolves and
  // `ActorLoginDelegateImpl` does not get stuck in `kServiceBusy`.
  // `StartOwnedFormFetch()` only queries `client_` and calls `Fetch()` before
  // `AddConsumer(this)`, so completion remains asynchronous.
  CHECK(!owned_form_fetcher_);
  std::unique_ptr<BrowserSavePasswordProgressLogger> logger =
      GetLogger(client_);
  LogStatus(logger.get(),
            Logger::STRING_ACTOR_LOGIN_GET_CREDENTIALS_FORM_FETCHER_DESTROYED);
  form_fetcher_destruction_subscription_ = {};
  form_fetcher_ = nullptr;
  StartOwnedFormFetch();
}

void ActorLoginPasswordCredentialsFetcher::StartOwnedFormFetch() {
  immediately_available_to_login_ = false;
  password_manager::PasswordFormDigest form_digest(
      password_manager::PasswordForm::Scheme::kHtml,
      password_manager_util::GetSignonRealm(request_origin_.GetURL()),
      request_origin_.GetURL());
  owned_form_fetcher_ = std::make_unique<password_manager::FormFetcherImpl>(
      std::move(form_digest), client_,
      /*should_migrate_http_passwords=*/false);
  form_fetcher_ = owned_form_fetcher_.get();
  form_fetcher_->Fetch();
  form_fetcher_->AddConsumer(this);
}

void ActorLoginPasswordCredentialsFetcher::ResetFormFetcherObservation() {
  form_fetcher_destruction_subscription_ = {};
  if (form_fetcher_) {
    form_fetcher_->RemoveConsumer(this);
    form_fetcher_ = nullptr;
  }
}

void ActorLoginPasswordCredentialsFetcher::BuildGetCredentialsOutcome(
    const std::vector<Credential>& result) {
  get_credentials_logs_.set_getting_credentials_time_ms(
      ComputeRequestDurationForLogs(start_time_));
  if (result.empty()) {
    get_credentials_logs_.set_outcome(
        OutcomeEnumToProtoType(GetCredentialsOutcomeMqls::kNoCredentials));
    return;
  }

  if (result[0].immediatelyAvailableToLogin) {
    get_credentials_logs_.set_outcome(
        OutcomeEnumToProtoType(GetCredentialsOutcomeMqls::kSignInFormExists));
  } else {
    get_credentials_logs_.set_outcome(
        OutcomeEnumToProtoType(GetCredentialsOutcomeMqls::kNoSignInForm));
  }

  // If there is a credential with permission that can be used, it will
  // be the only returned one.
  const bool has_permission =
      std::ranges::any_of(result, &Credential::has_persistent_permission);
  if (has_permission) {
    get_credentials_logs_.set_permission_details(PermissionEnumToProtoType(
        PermissionDetailsMqls::kHasPermanentPermission));
  } else {
    get_credentials_logs_.set_permission_details(PermissionEnumToProtoType(
        PermissionDetailsMqls::kNoPermanentPermission));
  }
}

}  // namespace actor_login

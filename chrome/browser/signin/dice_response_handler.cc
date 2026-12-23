// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/dice_response_handler.h"

#include <algorithm>
#include <optional>
#include <string_view>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/raw_ref.h"
#include "base/memory/singleton.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/browser_process.h"
#include "components/embedder_support/user_agent_utils.h"
#include "components/signin/core/browser/signin_header_helper.h"
#include "components/signin/public/base/binding_key_registration_token_helper.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/session_binding_utils.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_client.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/about_signin_internals.h"
#include "components/signin/public/identity_manager/accounts_mutator.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/unexportable_keys/unexportable_key_id.h"
#include "components/unexportable_keys/unexportable_key_service.h"
#include "google_apis/gaia/gaia_auth_fetcher.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/http/structured_headers.h"
#include "third_party/blink/public/common/user_agent/user_agent_metadata.h"

const int kDiceTokenFetchTimeoutSeconds = 10;
// Timeout for locking the account reconcilor when
// there was OAuth outage in Dice.
const int kLockAccountReconcilorTimeoutHours = 12;

namespace {

// The UMA histograms that logs events related to Dice responses.
const char kDiceResponseHeaderHistogram[] = "Signin.DiceResponseHeader";
const char kDiceTokenFetchResultHistogram[] = "Signin.DiceTokenFetchResult";
const char kDiceTokenBindingOutcomeHistogram[] =
    "Signin.DiceTokenBindingOutcome";
const char kDiceEnableSyncHeaderAccountInfoIsPresent[] =
    "Signin.DiceEnableSyncHeaderAccountInfoIsPresent";
const char kDiceLinkedAccountsLatencyInitiatorTokenFetch[] =
    "Signin.Dice.LinkedAccounts.Latency.InitiatorTokenFetch";
const char kDiceLinkedAccountsLatencyTotalSessionDuration[] =
    "Signin.Dice.LinkedAccounts.Latency.TotalSessionDuration";
constexpr char kDiceLinkedAccountsMultiAccountCount[] =
    "Signin.Dice.LinkedAccounts.MultiAccountCount";

// Maximum number of accounts that can be signed in to Gaia at the same time.
constexpr int kMaxGaiaAccounts = 10;

// Used for UMA. Do not reorder, append new values at the end.
enum DiceResponseHeader {
  // Received a signin header.
  kSignin = 0,
  // Received a signout header including the Chrome primary account.
  kSignoutPrimary = 1,
  // Received a signout header for other account(s).
  kSignoutSecondary = 2,
  // Received a "EnableSync" header.
  kEnableSync = 3,

  kDiceResponseHeaderCount
};

// Used for UMA. Do not reorder, append new values at the end.
enum DiceTokenFetchResult {
  // The token fetch succeeded.
  kFetchSuccess = 0,
  // The token fetch was aborted. Deprecated.
  // kFetchAbort = 1,
  // The token fetch failed because Gaia responsed with an error.
  kFetchFailure = 2,
  // The token fetch failed because no response was received from Gaia.
  kFetchTimeout = 3,

  kDiceTokenFetchResultCount
};

void RecordDiceResponseHeader(DiceResponseHeader header) {
  base::UmaHistogramEnumeration(kDiceResponseHeaderHistogram, header,
                                kDiceResponseHeaderCount);
}

void RecordDiceFetchTokenResult(DiceTokenFetchResult result) {
  base::UmaHistogramEnumeration(kDiceTokenFetchResultHistogram, result,
                                kDiceTokenFetchResultCount);
}

// Creates a serialized string header value out of the input string, using
// structured headers.
std::string SerializeHeaderString(const std::string& value) {
  return net::structured_headers::SerializeItem(
             net::structured_headers::ItemView(
                 net::structured_headers::ItemView::string, value))
      .value_or(std::string());
}

}  // namespace

////////////////////////////////////////////////////////////////////////////////
// DiceTokenFetcher
////////////////////////////////////////////////////////////////////////////////

DiceResponseHandler::DiceTokenFetcher::DiceTokenFetcher(
    const GaiaId& gaia_id,
    const std::string& email,
    const std::string& authorization_code,
    bool mtls_token_binding,
    SigninClient* signin_client,
    AccountReconcilor* account_reconcilor,
    signin::IdentityManager* identity_manager,
    base::expected<std::string, TokenBindingOutcome>
        supported_algorithms_or_error,
    DiceSigninSession* session)
    : gaia_id_(gaia_id),
      email_(email),
      authorization_code_(authorization_code),
      mtls_token_binding_(mtls_token_binding),
      session_(session),
      signin_client_(signin_client),
      timeout_closure_(
          base::BindOnce(&DiceResponseHandler::DiceTokenFetcher::OnTimeout,
                         base::Unretained(this))),
      should_enable_sync_(false) {
  CHECK(session_);
  account_reconcilor_lock_ =
      std::make_unique<AccountReconcilor::Lock>(account_reconcilor);
  if (supported_algorithms_or_error.has_value()) {
    StartBindingKeyGeneration(identity_manager, *supported_algorithms_or_error);
    // Wait until the binding key is generated before fetching a token.
    return;
  } else {
    token_binding_outcome_ = supported_algorithms_or_error.error();
  }
  StartTokenFetch();
}

DiceResponseHandler::DiceTokenFetcher::~DiceTokenFetcher() = default;

void DiceResponseHandler::DiceTokenFetcher::OnTimeout() {
  RecordDiceFetchTokenResult(kFetchTimeout);
  gaia_auth_fetcher_.reset();
  timeout_closure_.Cancel();
  session_->OnTokenExchangeFailure(
      this, GoogleServiceAuthError::CreateRequestCanceled());
  // |this| may be deleted at this point.
}

void DiceResponseHandler::DiceTokenFetcher::OnClientOAuthSuccess(
    const GaiaAuthConsumer::ClientOAuthResult& result) {
  RecordDiceFetchTokenResult(kFetchSuccess);
  gaia_auth_fetcher_.reset();
  timeout_closure_.Cancel();
  if (!wrapped_binding_key_.empty()) {
    CHECK(switches::IsChromeRefreshTokenBindingEnabled(
        signin_client_->GetPrefs()));
    if (!result.is_bound_to_key) {
      wrapped_binding_key_.clear();
      token_binding_outcome_ = TokenBindingOutcome::kNotBoundServerRejectedKey;
    } else {
      token_binding_outcome_ = TokenBindingOutcome::kBound;
    }
  }
  base::UmaHistogramEnumeration(kDiceTokenBindingOutcomeHistogram,
                                token_binding_outcome_);
  session_->OnTokenExchangeSuccess(this, result.refresh_token,
                                   result.is_under_advanced_protection,
                                   wrapped_binding_key_);
  // |this| may be deleted at this point.
}

void DiceResponseHandler::DiceTokenFetcher::OnClientOAuthFailure(
    const GoogleServiceAuthError& error) {
  RecordDiceFetchTokenResult(kFetchFailure);
  gaia_auth_fetcher_.reset();
  timeout_closure_.Cancel();
  session_->OnTokenExchangeFailure(this, error);
  // |this| may be deleted at this point.
}

void DiceResponseHandler::DiceTokenFetcher::StartTokenFetch() {
  VLOG(1) << "Start fetching token for account: " << email_;
  gaia_auth_fetcher_ =
      signin_client_->CreateGaiaAuthFetcher(this, gaia::GaiaSource::kChrome);
  blink::UserAgentMetadata ua_metadata =
      embedder_support::GetUserAgentMetadata();
  // `binding_registration_token_` is empty if the binding key was not
  // generated.
  gaia_auth_fetcher_->StartAuthCodeForOAuth2TokenExchange(
      authorization_code_, binding_registration_token_,
      {.full_version_list = ua_metadata.SerializeBrandFullVersionList(),
       .platform = SerializeHeaderString(ua_metadata.platform)},
      mtls_token_binding_);
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, timeout_closure_.callback(),
      base::Seconds(kDiceTokenFetchTimeoutSeconds));
}

void DiceResponseHandler::DiceTokenFetcher::StartBindingKeyGeneration(
    signin::IdentityManager* identity_manager,
    std::string_view supported_algorithms) {
  CHECK(
      switches::IsChromeRefreshTokenBindingEnabled(signin_client_->GetPrefs()));
  bool started = identity_manager->GenerateBindingKeyRegistrationToken(
      signin::ParseSignatureAlgorithmList(supported_algorithms),
      authorization_code_,
      base::BindOnce(&DiceTokenFetcher::OnRegistrationTokenGenerated,
                     weak_ptr_factory_.GetWeakPtr()));
  if (!started) {
    token_binding_outcome_ = TokenBindingOutcome::kNotBoundNotSupported;
    StartTokenFetch();
    return;
  }
}

void DiceResponseHandler::DiceTokenFetcher::OnRegistrationTokenGenerated(
    std::optional<signin::BindingKeyRegistrationTokenResult> result) {
  CHECK(
      switches::IsChromeRefreshTokenBindingEnabled(signin_client_->GetPrefs()));
  if (result.has_value()) {
    binding_registration_token_ = std::move(result->registration_token);
    wrapped_binding_key_ = std::move(result->wrapped_binding_key);
  } else {
    token_binding_outcome_ =
        TokenBindingOutcome::kNotBoundRegistrationTokenGenerationFailed;
  }
  StartTokenFetch();
}

// DiceSigninSession manages the token fetching process for a multi-account
// sign-in event.
// It supports two modes:
// - `kAll`: All accounts are fetched in parallel. Used when accounts are
//   connected to the primary account (no interception expected).
// - `kInitiatorFirst`: The initiator is fetched first to unblock interception
//   UI. If it succeeds, the rest are fetched. If it fails, the session is
//   aborted and secondary accounts are NOT fetched.

DiceResponseHandler::DiceSigninSession::DiceSigninSession(
    DiceResponseHandler* handler,
    std::unique_ptr<ProcessDiceHeaderDelegate> delegate,
    signin::DiceResponseParams::SigninInfo signin_info)
    : handler_(handler),
      delegate_(std::move(delegate)),
      signin_info_(std::move(signin_info)) {
  CHECK(handler_);
  CHECK(delegate_);
}

DiceResponseHandler::DiceSigninSession::~DiceSigninSession() {
  NotifySessionComplete();
}

void DiceResponseHandler::DiceSigninSession::NotifySessionComplete() {
  if (session_completed_notified_ || !delegate_) {
    return;
  }
  session_completed_notified_ = true;

  if (IsMultiAccount() && !session_start_time_.is_null()) {
    base::UmaHistogramMediumTimes(
        kDiceLinkedAccountsLatencyTotalSessionDuration,
        base::TimeTicks::Now() - session_start_time_);
    RecordSessionResult();
  }

  std::vector<CoreAccountId> secondary_accounts;
  if (signin_info_.GetInitiator()) {
    for (const auto& account : signin_info_.accounts()) {
      if (!IsInitiator(account.account_info.gaia_id)) {
        secondary_accounts.push_back(
            handler_->identity_manager_->PickAccountIdForAccount(
                account.account_info.gaia_id, account.account_info.email));
      }
    }
  }
  delegate_->OnDiceSigninSessionComplete(std::move(secondary_accounts));
}

bool DiceResponseHandler::DiceSigninSession::IsInitiator(
    const GaiaId& gaia_id) const {
  return gaia_id == signin_info_.GetInitiator()->account_info.gaia_id;
}

DiceResponseHandler::DiceSigninSession::FetchMode
DiceResponseHandler::DiceSigninSession::GetFetchMode() const {
  // If the accounts are connected to the primary account, they belong to the
  // same connected set and will be added to the same profile without
  // interception. We can fetch all in parallel to minimize latency.
  // Otherwise, we may need to show an interception prompt (profile switch or
  // creation) which requires the initiator account to be ready. We fetch the
  // initiator first to unblock the UI quickly.
  return signin_info_.linked_accounts_metadata().primary_is_connected ==
                 signin::Tribool::kTrue
             ? FetchMode::kAll
             : FetchMode::kInitiatorFirst;
}

void DiceResponseHandler::DiceSigninSession::RecordSessionResult() const {
  static constexpr char kDiceLinkedAccountsSessionResult[] =
      "Signin.Dice.LinkedAccounts.SessionResult";
  LinkedAccountsSessionResult result = GetSessionResult();
  base::UmaHistogramEnumeration(kDiceLinkedAccountsSessionResult, result);
  base::UmaHistogramEnumeration(
      base::StrCat({kDiceLinkedAccountsSessionResult, GetFetchModeSuffix()}),
      result);
}

DiceResponseHandler::LinkedAccountsSessionResult
DiceResponseHandler::DiceSigninSession::GetSessionResult() const {
  if (initiator_failed_) {
    return LinkedAccountsSessionResult::kInitiatorFailed;
  }
  if (initiator_succeeded_ && secondary_failed_) {
    return LinkedAccountsSessionResult::kInitiatorSucceededSecondariesPartial;
  }
  if (fetch_cancelled_) {
    return LinkedAccountsSessionResult::kCancelled;
  }
  // Fetches can only be pending if the session is destroyed before they
  // complete.
  if (!token_fetchers_.empty()) {
    return LinkedAccountsSessionResult::kAborted;
  }
  return LinkedAccountsSessionResult::kAllSucceeded;
}

void DiceResponseHandler::DiceSigninSession::MarkFetchFailed(
    const GaiaId& gaia_id) {
  if (IsInitiator(gaia_id)) {
    initiator_failed_ = true;
  } else {
    secondary_failed_ = true;
  }
}

std::string_view DiceResponseHandler::DiceSigninSession::GetFetchModeSuffix()
    const {
  // LINT.IfChange(GetFetchModeSuffix)
  switch (GetFetchMode()) {
    case FetchMode::kAll:
      return ".All";
    case FetchMode::kInitiatorFirst:
      return ".InitiatorFirst";
  }
  // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/histograms.xml:DiceLinkedAccountsFetchMode)
  NOTREACHED();
}

void DiceResponseHandler::DiceSigninSession::StartTokenFetches() {
  CHECK(signin_info_.GetInitiator());
  session_start_time_ = base::TimeTicks::Now();

  // The user is signing in, which means that account fetching will shortly be
  // triggered.
  //
  // Notify identity manager. This will trigger pre-connecting the network
  // socket to the AccountCapabilities endpoint, in parallel with the LST and
  // access token requests (instead of waiting for these to complete).
  handler_->identity_manager_->PrepareForAddingNewAccount();

  if (GetFetchMode() == FetchMode::kAll) {
    for (const auto& account : signin_info_.accounts()) {
      FetchTokenForAccount(account);
    }
  } else {
    // Fetch only the initiator first.
    FetchTokenForAccount(*signin_info_.GetInitiator());
  }

  if (token_fetchers_.empty()) {
    NotifySessionComplete();
    handler_->DeleteSession(this);
  }
}

void DiceResponseHandler::DiceSigninSession::FetchTokenForAccount(
    const signin::DiceResponseParams::SigninInfo::SigninAccount& account) {
  if (!account.IsValid()) {
    return;
  }

  CoreAccountId account_id =
      handler_->identity_manager_->PickAccountIdForAccount(
          account.account_info.gaia_id, account.account_info.email);

  if (account.no_authorization_code) {
    handler_->OnNoAuthorizationCode(account_id);
    MarkFetchFailed(account.account_info.gaia_id);
    return;
  }

  base::expected<std::string, TokenBindingOutcome>
      supported_algorithms_or_error = handler_->CheckTokenBindingEligibility(
          account.supported_algorithms_for_token_binding);

  // Cancel any in-flight token fetchers for this account in other sessions.
  // Note: `DiceHeaderHelper` deduplicates accounts in the DICE SIGNIN header,
  // guaranteeing that all accounts within a single `DiceSigninSession` have
  // distinct Gaia IDs. Therefore, this call will never cancel fetchers in
  // `this` session or trigger self-deletion of `this`.
  handler_->CancelAllFetchersForAccount(account_id);

  token_fetchers_.push_back(std::make_unique<DiceTokenFetcher>(
      account.account_info.gaia_id, account.account_info.email,
      account.authorization_code, account.mtls_token_binding,
      handler_->signin_client_, handler_->account_reconcilor_,
      handler_->identity_manager_, supported_algorithms_or_error, this));
}

void DiceResponseHandler::DiceSigninSession::DeleteFetcher(
    DiceTokenFetcher* fetcher) {
  size_t delete_count = std::erase_if(
      token_fetchers_,
      [fetcher](const auto& current) { return current.get() == fetcher; });
  CHECK_EQ(delete_count, 1U);

  if (token_fetchers_.empty()) {
    NotifySessionComplete();
    handler_->DeleteSession(this);
  }
}

void DiceResponseHandler::DiceSigninSession::OnTokenExchangeSuccess(
    DiceTokenFetcher* fetcher,
    const std::string& refresh_token,
    bool is_under_advanced_protection,
    const std::vector<uint8_t>& wrapped_binding_key) {
  const std::string& email = fetcher->email();
  const GaiaId& gaia_id = fetcher->gaia_id();
  // Log is consumed by E2E tests. Please CC potassium-engprod@google.com if you
  // have to change this log.
  VLOG(1) << "[Dice] OAuth success for email " << email;
  CoreAccountId account_id =
      handler_->identity_manager_->PickAccountIdForAccount(gaia_id, email);
  bool is_new_account =
      !handler_->identity_manager_->HasAccountWithRefreshToken(account_id);

  handler_->identity_manager_->GetAccountsMutator()->AddOrUpdateAccount(
      gaia_id, email, refresh_token, is_under_advanced_protection,
      delegate_->GetAccessPoint(),
      signin_metrics::SourceForRefreshTokenOperation::
          kDiceResponseHandler_Signin,
      signin::TokenBindingInfo(wrapped_binding_key,
                               fetcher->mtls_token_binding()));

  handler_->about_signin_internals_->OnRefreshTokenReceived("Successful",
                                                            account_id);

  if (IsInitiator(gaia_id)) {
    initiator_succeeded_ = true;

    if (IsMultiAccount() && !session_start_time_.is_null()) {
      base::UmaHistogramMediumTimes(
          kDiceLinkedAccountsLatencyInitiatorTokenFetch,
          base::TimeTicks::Now() - session_start_time_);
    }

    delegate_->HandleTokenExchangeSuccess(
        account_id, is_new_account,
        signin_info_.linked_accounts_metadata().primary_is_connected);

    if (fetcher->should_enable_sync()) {
      delegate_->CompleteChromeSignInAfterGaiaSignin(
          handler_->identity_manager_
              ->FindExtendedAccountInfoByAccountId(account_id)
              .GetCoreAccountInfo());
    }

    if (GetFetchMode() == FetchMode::kInitiatorFirst) {
      // Initiator succeeded in initiator-first mode. Now fetch secondaries.
      for (const auto& account : signin_info_.accounts()) {
        if (!IsInitiator(account.account_info.gaia_id)) {
          FetchTokenForAccount(account);
        }
      }
    }
  }

  DeleteFetcher(fetcher);
}

void DiceResponseHandler::DiceSigninSession::OnTokenExchangeFailure(
    DiceTokenFetcher* fetcher,
    const GoogleServiceAuthError& error) {
  const std::string& email = fetcher->email();
  CoreAccountId account_id =
      handler_->identity_manager_->PickAccountIdForAccount(fetcher->gaia_id(),
                                                           email);
  handler_->about_signin_internals_->OnRefreshTokenReceived("Failure",
                                                            account_id);

  MarkFetchFailed(fetcher->gaia_id());

  if (IsInitiator(fetcher->gaia_id())) {
    delegate_->HandleTokenExchangeFailure(email, error);
  }

  VLOG(1) << "Token fetch failed for account " << account_id << " (" << email
          << "). Ignoring.";
  DeleteFetcher(fetcher);
}

bool DiceResponseHandler::DiceSigninSession::IsFetchingForAccount(
    const CoreAccountId& account_id) const {
  return std::any_of(
      token_fetchers_.begin(), token_fetchers_.end(), [&](const auto& fetcher) {
        return handler_->identity_manager_->PickAccountIdForAccount(
                   fetcher->gaia_id(), fetcher->email()) == account_id;
      });
}

bool DiceResponseHandler::DiceSigninSession::CancelFetchForAccount(
    const CoreAccountId& account_id) {
  size_t delete_count =
      std::erase_if(token_fetchers_, [&](const auto& fetcher) {
        CoreAccountId fetcher_account_id =
            handler_->identity_manager_->PickAccountIdForAccount(
                fetcher->gaia_id(), fetcher->email());
        return fetcher_account_id == account_id;
      });

  if (delete_count > 0) {
    fetch_cancelled_ = true;
    // Note: If the initiator account fetch is cancelled while in
    // kInitiatorFirst mode, any waiting secondary account fetches in this
    // session will be cancelled when the session is deleted (when
    // token_fetchers_ becomes empty). We intentionally do not unblock or fetch
    // secondary accounts when the initiator is cancelled, because doing so
    // would bypass the critical profile interception flow (which relies on
    // delegate_->HandleTokenExchangeSuccess from the initiator account to
    // prompt the user before moving accounts to a new profile). Overlapping
    // concurrent sign-ins are rare enough that cancelling the whole session is
    // preferred over bypassing interception.
    if (token_fetchers_.empty()) {
      NotifySessionComplete();
      handler_->DeleteSession(this);
    }
    return true;
  }
  return false;
}

bool DiceResponseHandler::DiceSigninSession::MarkEnableSyncIfFetching(
    const GaiaId& gaia_id,
    const std::string& email) {
  for (const auto& fetcher : token_fetchers_) {
    if (fetcher->gaia_id() == gaia_id) {
      CHECK(gaia::AreEmailsSame(fetcher->email(), email),
            base::NotFatalUntil::M162);
      fetcher->set_should_enable_sync(true);
      return true;
    }
  }
  return false;
}

////////////////////////////////////////////////////////////////////////////////
// DiceResponseHandler
////////////////////////////////////////////////////////////////////////////////

DiceResponseHandler::DiceResponseHandler(
    SigninClient* signin_client,
    signin::IdentityManager* identity_manager,
    AccountReconcilor* account_reconcilor,
    AboutSigninInternals* about_signin_internals)
    : signin_client_(signin_client),
      identity_manager_(identity_manager),
      account_reconcilor_(account_reconcilor),
      about_signin_internals_(about_signin_internals) {
  CHECK(signin_client_, base::NotFatalUntil::M162);
  CHECK(identity_manager_, base::NotFatalUntil::M162);
  CHECK(account_reconcilor_, base::NotFatalUntil::M162);
  CHECK(about_signin_internals_, base::NotFatalUntil::M162);
}

DiceResponseHandler::~DiceResponseHandler() = default;

void DiceResponseHandler::ProcessDiceHeader(
    signin::DiceResponseParams dice_params,
    std::unique_ptr<ProcessDiceHeaderDelegate> delegate) {
  if (!dice_params.IsValid()) {
    return;
  }

  CHECK(delegate);
  switch (dice_params.user_intention()) {
    case signin::DiceAction::SIGNIN: {
      signin::DiceResponseParams::SigninInfo* signin_info =
          dice_params.signin_info();
      CHECK(signin_info);
      ProcessDiceSigninHeader(std::move(*signin_info), std::move(delegate));
      return;
    }
    case signin::DiceAction::ENABLE_SYNC: {
      const signin::DiceResponseParams::EnableSyncInfo* enable_sync_info =
          dice_params.enable_sync_info();
      CHECK(enable_sync_info);
      const signin::DiceResponseParams::AccountInfo& info =
          enable_sync_info->account_info;
      ProcessEnableSyncHeader(info.gaia_id, info.email, std::move(delegate));
      return;
    }
    case signin::DiceAction::SIGNOUT: {
      const signin::DiceResponseParams::SignoutInfo* signout_info =
          dice_params.signout_info();
      CHECK(signout_info);
      CHECK_GT(signout_info->account_infos.size(), 0u,
               base::NotFatalUntil::M162);
      ProcessDiceSignoutHeader(signout_info->account_infos);
      return;
    }
    case signin::DiceAction::NONE:
      NOTREACHED() << "Invalid Dice response parameters.";
  }
  NOTREACHED();
}

void DiceResponseHandler::ProcessDiceSigninHeader(
    signin::DiceResponseParams::SigninInfo signin_info,
    std::unique_ptr<ProcessDiceHeaderDelegate> delegate) {
  VLOG(1) << "Start processing Dice signin response";
  RecordDiceResponseHeader(kSignin);

  // Single-account sign-ins are not recorded, as they would dominate the
  // histogram.
  if (signin_info.accounts().size() > 1) {
    base::UmaHistogramExactLinear(
        kDiceLinkedAccountsMultiAccountCount,
        base::saturated_cast<int>(signin_info.accounts().size()),
        kMaxGaiaAccounts + 1);
  }

  if (signin_info.linked_accounts_metadata().primary_is_connected ==
      signin::Tribool::kTrue) {
    bool has_primary_account =
        identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin);
    base::UmaHistogramBoolean(
        "Signin.Dice.InvalidPrimaryConnectedInUnsignedProfile",
        !has_primary_account);
    if (!has_primary_account) {
      DLOG(ERROR)
          << "Received primary_is_connected=true in an unsigned-in profile.";
      auto metadata = signin_info.linked_accounts_metadata();
      metadata.primary_is_connected = signin::Tribool::kFalse;
      signin_info.set_linked_accounts_metadata(std::move(metadata));
    }
  }

  delegate->OnDiceSigninHeaderReceived();

  auto session = std::make_unique<DiceSigninSession>(this, std::move(delegate),
                                                     std::move(signin_info));
  sessions_.push_back(std::move(session));
  sessions_.back()->StartTokenFetches();
}

size_t DiceResponseHandler::GetPendingDiceTokenFetchersCountForTesting() const {
  size_t count = 0;
  for (const auto& session : sessions_) {
    count += session->GetPendingDiceTokenFetchersCountForTesting();  // IN-TEST
  }
  return count;
}

void DiceResponseHandler::OnNoAuthorizationCode(
    const CoreAccountId& account_id) {
  if (!lock_) {
    lock_ = std::make_unique<AccountReconcilor::Lock>(account_reconcilor_);
    about_signin_internals_->OnRefreshTokenReceived(
        "Missing authorization code due to OAuth outage in Dice.", account_id);
  }
  if (!timer_) {
    timer_ = std::make_unique<base::OneShotTimer>();
    if (task_runner_) {
      timer_->SetTaskRunner(task_runner_);
    }
  }
  timer_->Start(FROM_HERE, base::Hours(kLockAccountReconcilorTimeoutHours),
                base::BindOnce(&DiceResponseHandler::OnTimeoutUnlockReconcilor,
                               base::Unretained(this)));
}

void DiceResponseHandler::OnTimeoutUnlockReconcilor() {
  lock_.reset();
}

void DiceResponseHandler::SetTaskRunner(
    scoped_refptr<base::SequencedTaskRunner> task_runner) {
  task_runner_ = std::move(task_runner);
}

void DiceResponseHandler::ProcessEnableSyncHeader(
    const GaiaId& gaia_id,
    const std::string& email,
    std::unique_ptr<ProcessDiceHeaderDelegate> delegate) {
  VLOG(1) << "Start processing Dice enable sync response";
  RecordDiceResponseHeader(kEnableSync);
  for (const auto& session : sessions_) {
    if (session->MarkEnableSyncIfFetching(gaia_id, email)) {
      return;  // There is already a request in flight with the same parameters.
    }
  }
  AccountInfo account_info =
      identity_manager_->FindExtendedAccountInfoByGaiaId(gaia_id);
  base::UmaHistogramBoolean(kDiceEnableSyncHeaderAccountInfoIsPresent,
                            !account_info.IsEmpty());
  if (account_info.IsEmpty()) {
    return;
  }
  delegate->CompleteChromeSignInAfterGaiaSignin(
      account_info.GetCoreAccountInfo());
}

void DiceResponseHandler::ProcessDiceSignoutHeader(
    const std::vector<signin::DiceResponseParams::AccountInfo>& account_infos) {
  VLOG(1) << "Start processing Dice signout response";

  CoreAccountId primary_account =
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  bool primary_account_signed_out = false;
  auto* accounts_mutator = identity_manager_->GetAccountsMutator();
  for (const auto& account_info : account_infos) {
    CoreAccountId signed_out_account =
        identity_manager_->PickAccountIdForAccount(account_info.gaia_id,
                                                   account_info.email);

    // The primary account can only be invalidated. Removing the primary accouny
    // requires explicit user action from the Chrome UI.
    if (!primary_account.empty() && signed_out_account == primary_account) {
      primary_account_signed_out = true;
      RecordDiceResponseHeader(kSignoutPrimary);

      // Put the account in error state.
      accounts_mutator->InvalidateRefreshTokenForPrimaryAccount(
          signin_metrics::SourceForRefreshTokenOperation::
              kDiceResponseHandler_Signout);
    } else {
      accounts_mutator->RemoveAccount(
          signed_out_account, signin_metrics::SourceForRefreshTokenOperation::
                                  kDiceResponseHandler_Signout);
    }

    // If a token fetch is in flight for the same account, cancel it.
    // Note: This might lead to the session being deleted synchronously inside
    // `CancelFetchForAccount()`, invalidating the iterator. This is safe as we
    // do not use the iterator after this call.
    auto it =
        std::find_if(sessions_.begin(), sessions_.end(),
                     [&signed_out_account](const auto& session) {
                       return session->IsFetchingForAccount(signed_out_account);
                     });
    if (it != sessions_.end()) {
      (*it)->CancelFetchForAccount(signed_out_account);
    }
  }

  if (!primary_account_signed_out) {
    RecordDiceResponseHeader(kSignoutSecondary);
  }
}

void DiceResponseHandler::DeleteSession(DiceSigninSession* session) {
  size_t delete_count = std::erase_if(
      sessions_,
      [session](const auto& current) { return current.get() == session; });
  CHECK_EQ(delete_count, 1U);
}

void DiceResponseHandler::CancelAllFetchersForAccount(
    const CoreAccountId& account_id) {
  std::vector<DiceSigninSession*> sessions_to_cancel;
  for (const auto& session : sessions_) {
    if (session->IsFetchingForAccount(account_id)) {
      sessions_to_cancel.push_back(session.get());
    }
  }
  for (DiceSigninSession* session : sessions_to_cancel) {
    session->CancelFetchForAccount(account_id);
  }
}

base::expected<std::string, DiceResponseHandler::TokenBindingOutcome>
DiceResponseHandler::CheckTokenBindingEligibility(
    std::string_view supported_algorithms) {
  if (!switches::IsChromeRefreshTokenBindingEnabled(
          signin_client_->GetPrefs())) {
    return base::unexpected(TokenBindingOutcome::kNotBoundNotSupported);
  }

  if (supported_algorithms.empty()) {
    return base::unexpected(TokenBindingOutcome::kNotBoundNotEligible);
  }

  if (!identity_manager_->AreRefreshTokensLoaded()) {
    // We cannot determine the right binding key to reuse if tokens haven't been
    // loaded yet. This is a very unlikely event, so prefer to not bind at all
    // instead of binding to an incorrect key.
    // TODO(crbug.com/428138073): properly wait for the tokens to be loaded if
    // the number of affected users is high.
    return base::unexpected(
        TokenBindingOutcome::kNotBoundRefreshTokensNotLoaded);
  }

  return std::string(supported_algorithms);
}

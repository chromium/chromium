// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/identity_manager/identity_test_utils.h"

#include <optional>
#include <string_view>
#include <vector>

#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "components/signin/internal/identity_manager/account_fetcher_service.h"
#include "components/signin/internal/identity_manager/account_info_util.h"
#include "components/signin/internal/identity_manager/account_tracker_service.h"
#include "components/signin/internal/identity_manager/fake_profile_oauth2_token_service.h"
#include "components/signin/internal/identity_manager/gaia_cookie_manager_service.h"
#include "components/signin/internal/identity_manager/primary_account_manager.h"
#include "components/signin/internal/identity_manager/profile_oauth2_token_service.h"
#include "components/signin/internal/identity_manager/profile_oauth2_token_service_delegate.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/list_accounts_test_utils.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/signin/public/identity_manager/signin_constants.h"
#include "components/signin/public/identity_manager/test_identity_manager_observer.h"
#include "components/signin/public/identity_manager/token_binding_info.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_constants.h"
#include "google_apis/gaia/gaia_id.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "components/account_manager_core/account.h"
#include "components/account_manager_core/account_manager_facade.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "components/signin/internal/identity_manager/profile_oauth2_token_service_delegate_android.h"
#include "components/signin/public/android/test_support_jni_headers/AccountManagerFacadeUtil_jni.h"
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "components/signin/internal/identity_manager/mutable_profile_oauth2_token_service_delegate.h"
#endif

using signin::constants::kNoHostedDomainFound;

namespace signin {

namespace {

// Helper function that updates the refresh token for |account_id| to
// |new_token|. Before updating the refresh token, blocks until refresh tokens
// are loaded. After updating the token, blocks until the update is processed by
// |identity_manager|.
void UpdateRefreshTokenForAccount(
    ProfileOAuth2TokenService* token_service,
    AccountTrackerService* account_tracker_service,
    GaiaCookieManagerService* gaia_cookie_manager_service,
    IdentityManager* identity_manager,
    const CoreAccountId& account_id,
    const std::string& new_token,
    const TokenBindingInfo& token_binding_info,
    signin_metrics::SourceForRefreshTokenOperation source =
        signin_metrics::SourceForRefreshTokenOperation::kUnknown) {
  DCHECK_EQ(account_tracker_service->GetAccountInfo(account_id).GetAccountId(),
            account_id)
      << "To set the refresh token for an unknown account, use "
         "MakeAccountAvailable()";
  // Tests that make accounts available don't set Gaia cookies.
  gaia_cookie_manager_service->set_ignore_missing_gaia_cookies_for_testing(
      true);

  // Ensure that refresh tokens are loaded; some platforms enforce the invariant
  // that refresh token mutation cannot occur until refresh tokens are loaded,
  // and it is desired to eventually enforce that invariant across all
  // platforms.
  WaitForRefreshTokensLoaded(identity_manager);

  base::RunLoop run_loop{base::RunLoop::Type::kNestableTasksAllowed};
  TestIdentityManagerObserver token_updated_observer(identity_manager);
  token_updated_observer.SetOnRefreshTokenUpdatedCallback(
      run_loop.QuitClosure());

#if BUILDFLAG(IS_CHROMEOS)
  const AccountInfo& account_info =
      account_tracker_service->GetAccountInfo(account_id);
  account_manager::Account account{
      account_manager::AccountKey::FromGaiaId(account_info.GetGaiaId()),
      std::string(account_info.GetEmail())};
  GetAccountManagerFacade(identity_manager)
      ->UpsertAccountForTesting(account, new_token);
#else
  token_service->UpdateCredentials(account_id, new_token, source,
                                   token_binding_info);
#endif  // BUILDFLAG(IS_CHROMEOS)

  run_loop.Run();
}

// Helper for `WaitForErrorStateOfRefreshTokenUpdatedForAccount` - checks the
// current error status using a predicate and calls quit_closure if the
// predicate returns `true`.
void CompareErrorStatusAndCallClosure(
    IdentityManager* identity_manager,
    const CoreAccountId& account_id,
    base::RepeatingCallback<bool(const GoogleServiceAuthError&)> predicate,
    const base::RepeatingClosure& quit_closure) {
  GoogleServiceAuthError error =
      identity_manager->GetErrorStateOfRefreshTokenForAccount(account_id);
  if (predicate.Run(error)) {
    quit_closure.Run();
  }
}

}  // namespace

// --- AccountAvailabilityOptions ----------------------------------------------

AccountAvailabilityOptions::AccountAvailabilityOptions(std::string_view email)
    : email(email) {
  CHECK(!email.empty());
}

AccountAvailabilityOptions::AccountAvailabilityOptions(
    std::string_view email,
    const GaiaId& gaia_id,
    std::optional<ConsentLevel> consent_level,
    std::optional<std::string> refresh_token,
    const TokenBindingInfo& token_binding_info,
    raw_ptr<network::TestURLLoaderFactory> url_loader_factory_for_cookies,
    signin_metrics::AccessPoint access_point)
    : email(email),
      gaia_id(gaia_id),
      consent_level(consent_level),
      refresh_token(refresh_token),
      token_binding_info(token_binding_info),
      url_loader_factory_for_cookies(url_loader_factory_for_cookies),
      access_point(access_point) {
  CHECK(!email.empty());
}

AccountAvailabilityOptions::~AccountAvailabilityOptions() = default;

// --- AccountAvailabilityOptionsBuilder ---------------------------------------

AccountAvailabilityOptionsBuilder::AccountAvailabilityOptionsBuilder(
    network::TestURLLoaderFactory* url_loader_factory)
    : url_loader_factory_for_cookies_(url_loader_factory) {}

AccountAvailabilityOptionsBuilder::AccountAvailabilityOptionsBuilder(
    const AccountAvailabilityOptionsBuilder& other) = default;

AccountAvailabilityOptionsBuilder::AccountAvailabilityOptionsBuilder(
    AccountAvailabilityOptionsBuilder&& other) noexcept = default;

AccountAvailabilityOptionsBuilder& AccountAvailabilityOptionsBuilder::operator=(
    const AccountAvailabilityOptionsBuilder& other) = default;

AccountAvailabilityOptionsBuilder& AccountAvailabilityOptionsBuilder::operator=(
    AccountAvailabilityOptionsBuilder&& other) noexcept = default;

AccountAvailabilityOptionsBuilder::~AccountAvailabilityOptionsBuilder() =
    default;

AccountAvailabilityOptionsBuilder& AccountAvailabilityOptionsBuilder::AsPrimary(
    ConsentLevel consent_level) {
  primary_account_consent_level_ = consent_level;
  return *this;
}

AccountAvailabilityOptionsBuilder&
AccountAvailabilityOptionsBuilder::WithGaiaId(const GaiaId& gaia_id) {
  CHECK(!gaia_id.empty());
  gaia_id_ = gaia_id;
  return *this;
}

AccountAvailabilityOptionsBuilder&
AccountAvailabilityOptionsBuilder::WithCookie(bool with_cookie) {
  CHECK(!with_cookie || url_loader_factory_for_cookies_)
      << "URL loader factory must be non-null to set account cookies";
  with_cookie_ = with_cookie;
  return *this;
}

AccountAvailabilityOptionsBuilder&
AccountAvailabilityOptionsBuilder::WithRefreshToken(
    std::string_view refresh_token) {
  refresh_token_ = refresh_token;
  return *this;
}

AccountAvailabilityOptionsBuilder&
AccountAvailabilityOptionsBuilder::WithRefreshTokenBindingInfo(
    const TokenBindingInfo& token_binding_info) {
  CHECK(refresh_token_.has_value()) << "Binding info requires a refresh token";
  token_binding_info_ = token_binding_info;
  return *this;
}

AccountAvailabilityOptionsBuilder&
AccountAvailabilityOptionsBuilder::WithoutRefreshToken() {
  CHECK(token_binding_info_.wrapped_binding_key.empty())
      << "Binding key requires a refresh token";
  refresh_token_ = std::nullopt;
  return *this;
}

AccountAvailabilityOptionsBuilder&
AccountAvailabilityOptionsBuilder::WithAccessPoint(
    signin_metrics::AccessPoint access_point) {
  access_point_ = access_point;
  return *this;
}

AccountAvailabilityOptions AccountAvailabilityOptionsBuilder::Build(
    std::string_view email) {
  return AccountAvailabilityOptions(
      email, gaia_id_, primary_account_consent_level_, refresh_token_,
      token_binding_info_,
      with_cookie_ ? url_loader_factory_for_cookies_ : nullptr, access_point_);
}

// -----------------------------------------------------------------------------

void WaitForRefreshTokensLoaded(IdentityManager* identity_manager) {
  // See the comment in `SetCookieAccounts()` for why this run loop has to
  // allow nestable tasks.
  base::RunLoop run_loop{base::RunLoop::Type::kNestableTasksAllowed};
  TestIdentityManagerObserver load_credentials_observer(identity_manager);
  load_credentials_observer.SetOnRefreshTokensLoadedCallback(
      run_loop.QuitClosure());

  if (identity_manager->AreRefreshTokensLoaded()) {
    return;
  }

  // Do NOT explicitly load credentials here:
  // 1. It is not re-entrant and will DCHECK fail.
  // 2. It should have been called by IdentityManager during its initialization.

  run_loop.Run();

  DCHECK(identity_manager->AreRefreshTokensLoaded());
}

std::optional<signin::ConsentLevel> GetPrimaryAccountConsentLevel(
    IdentityManager* identity_manager) {
  if (!identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    return std::nullopt;
  }

  // TODO(crbug.com/40067058): revisit this once `ConsentLevel::kSync` is
  // removed.
  return identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSync)
             ? signin::ConsentLevel::kSync
             : signin::ConsentLevel::kSignin;
}

CoreAccountInfo SetPrimaryAccount(IdentityManager* identity_manager,
                                  std::string_view email,
                                  ConsentLevel consent_level) {
  return MakeAccountAvailable(identity_manager,
                              AccountAvailabilityOptionsBuilder()
                                  .AsPrimary(consent_level)
                                  .WithoutRefreshToken()
                                  .Build(email))
      .GetCoreAccountInfo();
}

void SetAutomaticIssueOfAccessTokens(IdentityManager* identity_manager,
                                     bool grant) {
  // Assumes that the given identity manager uses an underlying token service
  // of type FakeProfileOAuth2TokenService.
  CHECK(identity_manager->GetTokenService()
            ->IsFakeProfileOAuth2TokenServiceForTesting());
  static_cast<FakeProfileOAuth2TokenService*>(
      identity_manager->GetTokenService())
      ->set_auto_post_fetch_response_on_message_loop(grant);
}

void SetRefreshTokenForPrimaryAccount(IdentityManager* identity_manager,
                                      const std::string& token_value) {
  DCHECK(identity_manager->HasPrimaryAccount(ConsentLevel::kSignin));
  CoreAccountId account_id =
      identity_manager->GetPrimaryAccountId(ConsentLevel::kSignin);
  SetRefreshTokenForAccount(identity_manager, account_id, token_value);
}

void SetInvalidRefreshTokenForPrimaryAccount(
    IdentityManager* identity_manager,
    signin_metrics::SourceForRefreshTokenOperation source) {
  DCHECK(identity_manager->HasPrimaryAccount(ConsentLevel::kSignin));
  CoreAccountId account_id =
      identity_manager->GetPrimaryAccountId(ConsentLevel::kSignin);

  SetInvalidRefreshTokenForAccount(identity_manager, account_id, source);
}

void RemoveRefreshTokenForPrimaryAccount(IdentityManager* identity_manager) {
  if (!identity_manager->HasPrimaryAccount(ConsentLevel::kSignin)) {
    return;
  }

  CoreAccountId account_id =
      identity_manager->GetPrimaryAccountId(ConsentLevel::kSignin);

  RemoveRefreshTokenForAccount(identity_manager, account_id);
}

AccountInfo MakePrimaryAccountAvailable(IdentityManager* identity_manager,
                                        std::string_view email,
                                        ConsentLevel consent_level) {
  CoreAccountInfo account_info =
      MakeAccountAvailable(identity_manager, AccountAvailabilityOptionsBuilder()
                                                 .AsPrimary(consent_level)
                                                 .Build(email))
          .GetCoreAccountInfo();
  AccountInfo primary_account_info =
      identity_manager->FindExtendedAccountInfo(account_info);
  // Ensure that extended information for the account is available after setting
  // the refresh token.
  CHECK(!primary_account_info.IsEmpty());
  return primary_account_info;
}

#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
// TODO(crbug.com/40067058): remove this function once `ConsentLevel::kSync` is
// removed.
void RevokeSyncConsent(IdentityManager* identity_manager) {
  if (!identity_manager->HasPrimaryAccount(ConsentLevel::kSync)) {
    return;
  }

  DCHECK(identity_manager->GetPrimaryAccountMutator());
  base::RunLoop run_loop;
  TestIdentityManagerObserver signout_observer(identity_manager);
  signout_observer.SetOnPrimaryAccountChangedCallback(base::BindOnce(
      [](base::RunLoop* run_loop, PrimaryAccountChangeEvent event) {
        if (event.GetEventTypeFor(ConsentLevel::kSync) ==
            PrimaryAccountChangeEvent::Type::kCleared) {
          run_loop->Quit();
        }
      },
      &run_loop));
  identity_manager->GetPrimaryAccountMutator()->RevokeSyncConsent(
      signin_metrics::ProfileSignout::kTest);
  run_loop.Run();
}
#endif  // !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)

void ClearPrimaryAccount(IdentityManager* identity_manager) {
#if BUILDFLAG(IS_CHROMEOS)
  // TODO(blundell): If we ever need this functionality on ChromeOS (which seems
  // unlikely), plumb this through to just clear the primary account info
  // synchronously with IdentityManager.
  NOTREACHED();
#else
  if (!identity_manager->HasPrimaryAccount(ConsentLevel::kSignin)) {
    return;
  }

  DCHECK(identity_manager->GetPrimaryAccountMutator());
  base::RunLoop run_loop;
  TestIdentityManagerObserver signout_observer(identity_manager);
  signout_observer.SetOnPrimaryAccountChangedCallback(base::BindOnce(
      [](base::RunLoop* run_loop, PrimaryAccountChangeEvent event) {
        if (event.GetEventTypeFor(ConsentLevel::kSignin) ==
            PrimaryAccountChangeEvent::Type::kCleared) {
          run_loop->Quit();
        }
      },
      &run_loop));
  identity_manager->GetPrimaryAccountMutator()->ClearPrimaryAccount(
      signin_metrics::ProfileSignout::kTest);

  run_loop.Run();
#endif
}

void WaitForPrimaryAccount(IdentityManager* identity_manager,
                           ConsentLevel consent_level,
                           const CoreAccountId& account_id) {
  if (identity_manager->GetPrimaryAccountId(consent_level) == account_id) {
    return;
  }

  base::RunLoop run_loop;
  TestIdentityManagerObserver primary_account_observer(identity_manager);
  primary_account_observer.SetOnPrimaryAccountChangedCallback(base::BindOnce(
      [](IdentityManager* identity_manager, ConsentLevel consent_level,
         const CoreAccountId& account_id, base::RunLoop* run_loop,
         PrimaryAccountChangeEvent event) {
        if (identity_manager->GetPrimaryAccountId(consent_level) ==
            account_id) {
          run_loop->Quit();
        }
      },
      identity_manager, consent_level, account_id, &run_loop));
  run_loop.Run();
}

AccountInfo MakeAccountAvailable(IdentityManager* identity_manager,
                                 const AccountAvailabilityOptions& options) {
  // Tests that make accounts available don't set Gaia cookies.
  identity_manager->GetGaiaCookieManagerService()
      ->set_ignore_missing_gaia_cookies_for_testing(true);

  if (options.refresh_token.has_value()) {
    // Wait until tokens are loaded, otherwise the account will be removed as
    // soon as tokens finish loading.
    WaitForRefreshTokensLoaded(identity_manager);
  }

  auto* account_tracker_service = identity_manager->GetAccountTrackerService();
  CHECK(account_tracker_service);

  if (options.consent_level.has_value()) {
    CoreAccountInfo primary_account_info =
        identity_manager->GetPrimaryAccountInfo(ConsentLevel::kSignin);
    CHECK(primary_account_info.IsEmpty() ||
          (options.consent_level.value() == ConsentLevel::kSync &&
           !identity_manager->HasPrimaryAccount(ConsentLevel::kSync) &&
           gaia::AreEmailsSame(primary_account_info.email, options.email)))
        << "Call ClearPrimaryAccount() or RemovePrimaryAccountButKeepTokens() "
           "before setting a different primary account.";
  }

  if (account_tracker_service->FindAccountInfoByEmail(options.email)
          .IsEmpty()) {
    auto gaia = options.gaia_id.empty() ? GetTestGaiaIdForEmail(options.email)
                                        : options.gaia_id;
    account_tracker_service->SeedAccountInfo(gaia, options.email,
                                             options.access_point);
  }

  AccountInfo account_info =
      account_tracker_service->FindAccountInfoByEmail(options.email);
  CHECK(!account_info.GetAccountId().empty());
  CHECK(options.gaia_id.empty() || account_info.GetGaiaId() == options.gaia_id)
      << "The already available account does not match the requested gaia: '"
      << account_info.GetGaiaId() << "' instead of '" << options.gaia_id
      << "'.";

  if (options.consent_level.has_value()) {
    auto consent_level = options.consent_level.value();
    PrimaryAccountManager* primary_account_manager =
        identity_manager->GetPrimaryAccountManager();
    primary_account_manager->SetPrimaryAccountInfo(
        account_info.GetCoreAccountInfo(), consent_level, options.access_point);
    CHECK_EQ(account_info.GetGaiaId(),
             identity_manager->GetPrimaryAccountInfo(consent_level).gaia);
  }

  if (options.refresh_token.has_value()) {
    SetRefreshTokenForAccount(identity_manager, account_info.GetAccountId(),
                              options.refresh_token.value(),
                              options.token_binding_info);
  }

  if (options.url_loader_factory_for_cookies) {
    AddCookieAccount(
        identity_manager, options.url_loader_factory_for_cookies,
        {std::string(account_info.GetEmail()), account_info.GetGaiaId()});
  }

  return account_info;
}

AccountInfo MakeAccountAvailable(IdentityManager* identity_manager,
                                 const std::string& email) {
  return MakeAccountAvailable(identity_manager,
                              AccountAvailabilityOptionsBuilder().Build(email));
}

void SetRefreshTokenForAccount(IdentityManager* identity_manager,
                               const CoreAccountId& account_id,
                               const std::string& token_value,
                               const TokenBindingInfo& token_binding_info) {
  UpdateRefreshTokenForAccount(
      identity_manager->GetTokenService(),
      identity_manager->GetAccountTrackerService(),
      identity_manager->GetGaiaCookieManagerService(), identity_manager,
      account_id,
      token_value.empty()
          ? "refresh_token_for_" + account_id.ToString() + "_" +
                base::Uuid::GenerateRandomV4().AsLowercaseString()
          : token_value,
      token_binding_info);
}

void SetInvalidRefreshTokenForAccount(
    IdentityManager* identity_manager,
    const CoreAccountId& account_id,
    signin_metrics::SourceForRefreshTokenOperation source) {
  UpdateRefreshTokenForAccount(identity_manager->GetTokenService(),
                               identity_manager->GetAccountTrackerService(),
                               identity_manager->GetGaiaCookieManagerService(),
                               identity_manager, account_id,
                               GaiaConstants::kInvalidRefreshToken,
                               TokenBindingInfo(), source);
}

void RemoveRefreshTokenForAccount(IdentityManager* identity_manager,
                                  const CoreAccountId& account_id) {
  if (!identity_manager->HasAccountWithRefreshToken(account_id)) {
    return;
  }

  base::RunLoop run_loop;
  TestIdentityManagerObserver token_updated_observer(identity_manager);
  token_updated_observer.SetOnRefreshTokenRemovedCallback(
      run_loop.QuitClosure());

#if BUILDFLAG(IS_CHROMEOS)
  const AccountInfo& account_info =
      identity_manager->GetAccountTrackerService()->GetAccountInfo(account_id);
  GetAccountManagerFacade(identity_manager)
      ->RemoveAccountForTesting(
          account_manager::AccountKey::FromGaiaId(account_info.GetGaiaId()));
#else
  identity_manager->GetTokenService()->RevokeCredentials(account_id);
#endif  // BUILDFLAG(IS_CHROMEOS)

  run_loop.Run();
}

void AddCookieAccount(IdentityManager* identity_manager,
                      network::TestURLLoaderFactory* test_url_loader_factory,
                      const CookieParamsForTest& cookie_account_to_add) {
  signin::AccountsInCookieJarInfo cookie_info =
      identity_manager->GetAccountsInCookieJar();

  std::vector<CookieParamsForTest> gaia_cookie_accounts;
  for (const gaia::ListedAccount& existing_cookie_account :
       cookie_info.GetPotentiallyInvalidSignedInAccounts()) {
    if (existing_cookie_account.email == cookie_account_to_add.email &&
        existing_cookie_account.gaia_id == cookie_account_to_add.gaia_id) {
      // No need to add the account, a matching one is already present. Abort.
      return;
    }

    gaia_cookie_accounts.push_back(
        {existing_cookie_account.email, existing_cookie_account.gaia_id});
  }
  gaia_cookie_accounts.push_back(cookie_account_to_add);
  SetCookieAccounts(identity_manager, test_url_loader_factory,
                    gaia_cookie_accounts);
}

void SetCookieAccounts(
    IdentityManager* identity_manager,
    network::TestURLLoaderFactory* test_url_loader_factory,
    const std::vector<CookieParamsForTest>& cookie_accounts) {
  // Convert |cookie_accounts| to the format list_accounts_test_utils wants.
  std::vector<gaia::CookieParams> gaia_cookie_accounts;
  for (const CookieParamsForTest& params : cookie_accounts) {
    gaia_cookie_accounts.push_back({params.email, params.gaia_id,
                                    /*valid=*/true, params.signed_out,
                                    /*verified=*/true});
  }

  // `kNestableTasksAllowed` is required because this helper is also called
  // from within a nested run loop (e.g. from test code driven by a browser
  // test's own run loop, or from a fake that runs while a production flow is
  // on the stack). A `kDefault` run loop only processes application tasks
  // when it is the outermost one, so the `/ListAccounts` response below would
  // never be delivered and this would hang. See `RunLoop::Run()`.
  base::RunLoop run_loop{base::RunLoop::Type::kNestableTasksAllowed};
  TestIdentityManagerObserver cookie_observer(identity_manager);
  cookie_observer.SetOnAccountsInCookieUpdatedCallback(run_loop.QuitClosure());

  SetListAccountsResponseWithParams(gaia_cookie_accounts,
                                    test_url_loader_factory);

  GaiaCookieManagerService* cookie_manager =
      identity_manager->GetGaiaCookieManagerService();
  cookie_manager->set_list_accounts_stale_for_testing(true);
  cookie_manager->set_ignore_missing_gaia_cookies_for_testing(true);
  // Clears cached LIST_ACCOUNTS requests, so that the new request can trigger
  // the observers instead of being assumed as having an identical result as the
  // previous one.
  // TODO(crbug.com/40273636): Investigate replacing this by
  // `cookie_manager->ForceOnCookieChangeProcessing()`.
  cookie_manager->CancelAll();
  cookie_manager->ListAccounts();

  run_loop.Run();
}

void TriggerListAccount(
    IdentityManager* identity_manager,
    network::TestURLLoaderFactory* test_url_loader_factory) {
  const AccountsInCookieJarInfo& cookie_jar =
      identity_manager->GetAccountsInCookieJar();
  // Construct the cookie params with the actual cookies in the cookie jar.
  std::vector<CookieParamsForTest> cookie_params;
  for (auto& account : cookie_jar.GetPotentiallyInvalidSignedInAccounts()) {
    cookie_params.emplace_back(account.email, account.gaia_id,
                               /*signed_out=*/false);
  }
  for (auto& account : cookie_jar.GetSignedOutAccounts()) {
    cookie_params.emplace_back(account.email, account.gaia_id,
                               /*signed_out=*/true);
  }

  // Trigger the /ListAccount with the current cookie information.
  SetCookieAccounts(identity_manager, test_url_loader_factory, cookie_params);
}

AccountInfo WithGeneratedUserInfo(const AccountInfo& base_account_info,
                                  std::string_view given_name) {
  CHECK(!given_name.empty())
      << "A given name is needed to generate the Gaia info.";

  AccountInfo extended_account_info =
      AccountInfo::Builder(base_account_info)
          .SetFullName(base::StrCat({given_name, " FullName"}))
          .SetGivenName(given_name)
          .SetHostedDomain(std::string())
          .SetAvatarUrl("https://chromium.org/examples/account_picture.jpg")
          .SetLocale("en")
          .Build();

  CHECK(extended_account_info.IsValid());

  return extended_account_info;
}

void UpdateAccountInfoForAccount(IdentityManager* identity_manager,
                                 AccountInfo account_info) {
  // Make sure the account being updated is a known account.

  AccountTrackerService* account_tracker_service =
      identity_manager->GetAccountTrackerService();

  DCHECK(account_tracker_service);
  DCHECK(!account_tracker_service->GetAccountInfo(account_info.GetAccountId())
              .GetAccountId()
              .empty());

  account_tracker_service->SeedAccountInfo(account_info);
}

void SimulateAccountImageFetch(IdentityManager* identity_manager,
                               const CoreAccountId& account_id,
                               const std::string& image_url_with_size,
                               const gfx::Image& image) {
  AccountTrackerService* account_tracker_service =
      identity_manager->GetAccountTrackerService();
  account_tracker_service->SetAccountImage(account_id, image_url_with_size,
                                           image);
}

void SetFreshnessOfAccountsInGaiaCookie(IdentityManager* identity_manager,
                                        bool accounts_are_fresh) {
  GaiaCookieManagerService* cookie_manager =
      identity_manager->GetGaiaCookieManagerService();
  cookie_manager->set_ignore_missing_gaia_cookies_for_testing(true);
  cookie_manager->set_list_accounts_stale_for_testing(!accounts_are_fresh);
}

GaiaId GetTestGaiaIdForEmail(const std::string& email) {
  std::string gaia_id =
      std::string("gaia_id_for_") + gaia::CanonicalizeEmail(email);
  // Avoid character '@' in the gaia ID string as there is code in the codebase
  // that asserts that a gaia ID does not contain a "@" character.
  std::replace(gaia_id.begin(), gaia_id.end(), '@', '_');
  return GaiaId(gaia_id);
}

void UpdatePersistentErrorOfRefreshTokenForAccount(
    IdentityManager* identity_manager,
    const CoreAccountId& account_id,
    const GoogleServiceAuthError& auth_error) {
  DCHECK(identity_manager->HasAccountWithRefreshToken(account_id));
  identity_manager->GetTokenService()->GetDelegate()->UpdateAuthError(
      account_id, auth_error);
}

void WaitForErrorStateOfRefreshTokenUpdatedForAccount(
    IdentityManager* identity_manager,
    const CoreAccountId& account_id,
    base::RepeatingCallback<bool(const GoogleServiceAuthError&)> predicate) {
  DCHECK(identity_manager->HasAccountWithRefreshToken(account_id));

  base::RunLoop run_loop;
  base::RepeatingClosure check_error_status =
      base::BindRepeating(&CompareErrorStatusAndCallClosure, identity_manager,
                          account_id, predicate, run_loop.QuitClosure());
  TestIdentityManagerObserver token_updated_observer(identity_manager);
  token_updated_observer.SetOnErrorStateOfRefreshTokenUpdatedCallback(
      check_error_status);
  // Call callback explicitly to check the current error state before waiting.
  check_error_status.Run();

  run_loop.Run();
}

void DisableAccessTokenFetchRetries(IdentityManager* identity_manager) {
  identity_manager->GetTokenService()
      ->set_max_authorization_token_fetch_retries_for_testing(0);
}

#if BUILDFLAG(IS_ANDROID)
void SetUpFakeAccountManagerFacade() {
  Java_AccountManagerFacadeUtil_setUpFakeFacade(
      base::android::AttachCurrentThread());
}
#endif

void CancelAllOngoingGaiaCookieOperations(IdentityManager* identity_manager) {
  identity_manager->GetGaiaCookieManagerService()->CancelAll();
}

void SimulateSuccessfulFetchOfAccountInfo(IdentityManager* identity_manager,
                                          const CoreAccountId& account_id,
                                          std::string_view email,
                                          const GaiaId& gaia,
                                          std::string_view hosted_domain,
                                          std::string_view full_name,
                                          std::string_view given_name,
                                          std::string_view locale,
                                          std::string_view picture_url) {
  base::DictValue user_info;
  user_info.Set("id", gaia.ToString());
  user_info.Set("email", email);
  user_info.Set("hd", hosted_domain);
  user_info.Set("name", full_name);
  user_info.Set("given_name", given_name);
  user_info.Set("locale", locale);
  user_info.Set("picture", picture_url);

  AccountTrackerService* account_tracker_service =
      identity_manager->GetAccountTrackerService();
  std::optional<AccountInfo> account_info =
      signin::AccountInfoFromUserInfo(user_info);
  CHECK(account_info);
  account_tracker_service->SetAccountInfoFromUserInfo(account_id,
                                                      *account_info);

  bool managed =
      !hosted_domain.empty() && hosted_domain != kNoHostedDomainFound;
  AccountCapabilities capabilities;
  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_is_subject_to_enterprise_features(managed);
  mutator.set_is_subject_to_account_level_enterprise_policies(managed);
  account_tracker_service->SetAccountCapabilities(account_id, capabilities);
  CHECK_EQ(account_tracker_service->GetAccountInfo(account_id).IsManaged(),
           signin::TriboolFromBool(managed));
}

#if BUILDFLAG(IS_CHROMEOS)
account_manager::AccountManagerFacade* GetAccountManagerFacade(
    IdentityManager* identity_manager) {
  return identity_manager->GetAccountManagerFacade();
}
#endif

std::optional<base::AutoReset<bool>> SetIgnoreNonOfficialApiKeysForTesting() {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  return MutableProfileOAuth2TokenServiceDelegate::
      SetIgnoreNonOfficialApiKeysForTesting();
#else
  return std::nullopt;
#endif
}

}  // namespace signin

#if BUILDFLAG(IS_ANDROID)
DEFINE_JNI(AccountManagerFacadeUtil)
#endif

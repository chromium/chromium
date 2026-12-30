// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/account_switching_profile_creator.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/new_tab_page/chrome_colors/generated_colors_info.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_manager_observer.h"
#include "chrome/browser/profiles/profile_metrics.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/signin/dice_intercepted_session_startup_helper.h"
#include "chrome/browser/signin/dice_signed_in_profile_creator.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/profiles/profile_colors_util.h"
#include "chrome/browser/ui/profiles/signin_intercept_first_run_experience_options.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_client.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/account_managed_status_finder.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "components/sync/service/sync_service.h"
#include "third_party/skia/include/core/SkColor.h"

namespace signin {

namespace {

void PostEmptyResult(AccountSwitchingProfileCreationCallback callback) {
  if (!callback) {
    return;
  }
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback),
                                AccountSwitchingProfileCreationResult()));
}

bool IsBrowserUsable(BrowserWindowInterface* browser) {
  if (!browser || browser->IsDeleteScheduled()) {
    return false;
  }
  if (const auto* capabilities =
          DesktopBrowserWindowCapabilities::From(browser);
      capabilities && capabilities->IsAttemptingToCloseBrowser()) {
    return false;
  }
  return SigninViewController::From(browser) != nullptr;
}

void MaybeMoveNewProfileFirstInProfileList(const base::FilePath& profile_path) {
  if (!base::FeatureList::IsEnabled(switches::kProfilesReordering)) {
    return;
  }

  ProfileAttributesStorage& storage =
      g_browser_process->profile_manager()->GetProfileAttributesStorage();
  const std::vector<ProfileAttributesEntry*> ordered_entries =
      storage.GetAllProfilesAttributesSortedForDisplay();
  auto it = std::ranges::find(ordered_entries, profile_path,
                              &ProfileAttributesEntry::GetPath);
  if (it == ordered_entries.end()) {
    return;
  }

  const size_t from_index =
      static_cast<size_t>(std::distance(ordered_entries.begin(), it));
  storage.UpdateProfilesOrderPref(from_index, /*to_index=*/0,
                                  ProfileOrderUpdateType::kAccountSwitching);
}

// Self-deleting coordinator that drives asynchronous new-profile account
// switching, session cookie startup / browser window creation, and the
// conditional first-run experience dialog, while observing `ProfileManager`,
// the source `IdentityManager` (until the new profile is created), and then the
// new `Profile` to abort cleanly on profile deletion or browser shutdown.
class AccountSwitchingProfileCreationFlow : public IdentityManager::Observer,
                                            public ProfileObserver,
                                            public ProfileManagerObserver {
 public:
  static constexpr signin_metrics::AccessPoint kAccessPoint =
      signin_metrics::AccessPoint::kAccountSwitchingPromo;

  AccountSwitchingProfileCreationFlow(
      PrefService* source_prefs,
      IdentityManager* source_identity_manager,
      metrics::ProfileMetricsService* source_profile_metrics_service,
      const TemplateURLService* source_template_url_service,
      const base::FilePath& source_profile_path,
      const CoreAccountId& target_account_id,
      const std::u16string& profile_name,
      SkColor default_profile_color,
      AccountSwitchingProfileCreationCallback callback)
      : source_profile_path_(source_profile_path),
        target_account_id_(target_account_id),
        default_profile_color_(default_profile_color),
        callback_(std::move(callback)) {
    ProfileManager* profile_manager = g_browser_process->profile_manager();
    CHECK(profile_manager);
    profile_manager_observation_.Observe(profile_manager);
    source_identity_manager_observation_.Observe(source_identity_manager);

    signin_metrics::RecordSigninUserActionForAccessPoint(kAccessPoint);
    signin_metrics::LogSignInStarted(kAccessPoint,
                                     *source_profile_metrics_service);

    // TODO(crbug.com/585131862): Pass the token-preserving option to
    // `DiceSignedInProfileCreator` once available so `target_account_id_`
    // remains signed in on the web in the source profile.
    profile_creator_ = std::make_unique<DiceSignedInProfileCreator>(
        source_identity_manager, source_prefs, source_template_url_service,
        target_account_id_, std::vector<CoreAccountId>{}, profile_name,
        profiles::GetPlaceholderAvatarIndex(),
        base::BindOnce(
            &AccountSwitchingProfileCreationFlow::OnNewSignedInProfileCreated,
            weak_ptr_factory_.GetWeakPtr()),
        kAccessPoint, ChromeSigninUserChoice::kSignin);
  }

  AccountSwitchingProfileCreationFlow(
      const AccountSwitchingProfileCreationFlow&) = delete;
  AccountSwitchingProfileCreationFlow& operator=(
      const AccountSwitchingProfileCreationFlow&) = delete;

  ~AccountSwitchingProfileCreationFlow() override = default;

  // IdentityManager::Observer:
  void OnIdentityManagerShutdown(IdentityManager* identity_manager) override {
    Finish(AccountSwitchingProfileCreationResult());
  }

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override {
    Finish(AccountSwitchingProfileCreationResult());
  }

  // ProfileManagerObserver:
  void OnProfileMarkedForPermanentDeletion(Profile* profile) override {
    const bool is_observed_source_profile =
        source_identity_manager_observation_.IsObserving() &&
        profile->IsRegularProfile() &&
        profile->GetPath() == source_profile_path_;
    if (is_observed_source_profile ||
        new_profile_observation_.IsObservingSource(profile)) {
      Finish(AccountSwitchingProfileCreationResult());
    }
  }

  void OnProfileManagerDestroying() override {
    Finish(AccountSwitchingProfileCreationResult());
  }

 private:
  void OnNewSignedInProfileCreated(Profile* new_profile) {
    profile_creator_.reset();
    source_identity_manager_observation_.Reset();

    if (!new_profile || g_browser_process->IsShuttingDown()) {
      Finish(AccountSwitchingProfileCreationResult());
      return;
    }

    CHECK(new_profile->IsRegularProfile());
    ProfileMetrics::LogProfileAddNewProfile(
        ProfileMetrics::ProfileAdd::kAccountSwitching);
    new_profile_ = new_profile->GetWeakPtr();
    new_profile_observation_.Observe(new_profile);

    MaybeMoveNewProfileFirstInProfileList(new_profile->GetPath());

    session_startup_helper_ =
        std::make_unique<DiceInterceptedSessionStartupHelper>(
            new_profile, /*is_new_profile=*/true, target_account_id_,
            /*tab_to_move=*/nullptr);
    session_startup_helper_->Startup(base::BindOnce(
        &AccountSwitchingProfileCreationFlow::OnNewBrowserCreated,
        weak_ptr_factory_.GetWeakPtr()));
  }

  void OnNewBrowserCreated(BrowserWindowInterface* browser) {
    session_startup_helper_.reset();

    if (!new_profile_ || g_browser_process->IsShuttingDown()) {
      Finish(AccountSwitchingProfileCreationResult());
      return;
    }

    if (!browser) {
      // Clearing the last keepalive may synchronously unload `new_profile_` and
      // invoke `OnProfileWillBeDestroyed()` -> `Finish()` -> `delete this`.
      base::WeakPtr<AccountSwitchingProfileCreationFlow> weak_this =
          weak_ptr_factory_.GetWeakPtr();
      g_browser_process->profile_manager()->ClearFirstBrowserWindowKeepAlive(
          new_profile_.get());
      if (!weak_this) {
        return;
      }
      Finish(AccountSwitchingProfileCreationResult(new_profile_, nullptr));
      return;
    }

    if (!IsBrowserUsable(browser)) {
      Finish(AccountSwitchingProfileCreationResult(new_profile_, nullptr));
      return;
    }

    browser_ = browser->GetWeakPtr();

    SigninInterceptFirstRunExperienceOptions fre_options;
    fre_options.skip_history_sync_optin = true;
    fre_options.skip_profile_customization_if_synced_theme = true;
    // Applied only if no synced custom theme exists (do not pre-set on
    // `ThemeService` before theme sync runs).
    fre_options.default_profile_color = default_profile_color_;
    fre_options.show_profile_switch_iph = false;

    SigninViewController::From(browser)
        ->ShowModalInterceptFirstRunExperienceDialog(
            target_account_id_, kAccessPoint, fre_options,
            base::BindOnce(
                &AccountSwitchingProfileCreationFlow::OnFreDialogClosed,
                weak_ptr_factory_.GetWeakPtr()));
  }

  void OnFreDialogClosed() {
    base::WeakPtr<BrowserWindowInterface> usable_browser =
        (new_profile_ && IsBrowserUsable(browser_.get())) ? browser_ : nullptr;
    Finish(AccountSwitchingProfileCreationResult(new_profile_, usable_browser));
  }

  void Finish(AccountSwitchingProfileCreationResult result) {
    profile_creator_.reset();
    session_startup_helper_.reset();
    source_identity_manager_observation_.Reset();
    new_profile_observation_.Reset();
    profile_manager_observation_.Reset();

    AccountSwitchingProfileCreationCallback callback = std::move(callback_);
    delete this;
    if (callback) {
      std::move(callback).Run(std::move(result));
    }
  }

  const base::FilePath source_profile_path_;
  const CoreAccountId target_account_id_;
  const SkColor default_profile_color_;
  AccountSwitchingProfileCreationCallback callback_;

  base::WeakPtr<Profile> new_profile_;
  base::WeakPtr<BrowserWindowInterface> browser_;
  std::unique_ptr<DiceSignedInProfileCreator> profile_creator_;
  std::unique_ptr<DiceInterceptedSessionStartupHelper> session_startup_helper_;

  base::ScopedObservation<IdentityManager, IdentityManager::Observer>
      source_identity_manager_observation_{this};
  base::ScopedObservation<Profile, ProfileObserver> new_profile_observation_{
      this};
  base::ScopedObservation<ProfileManager, ProfileManagerObserver>
      profile_manager_observation_{this};

  base::WeakPtrFactory<AccountSwitchingProfileCreationFlow> weak_ptr_factory_{
      this};
};

}  // namespace

AccountSwitchingProfileCreationResult::AccountSwitchingProfileCreationResult() =
    default;
AccountSwitchingProfileCreationResult::AccountSwitchingProfileCreationResult(
    base::WeakPtr<Profile> new_profile,
    base::WeakPtr<BrowserWindowInterface> new_browser)
    : new_profile(std::move(new_profile)),
      new_browser(std::move(new_browser)) {}
AccountSwitchingProfileCreationResult::AccountSwitchingProfileCreationResult(
    const AccountSwitchingProfileCreationResult&) = default;
AccountSwitchingProfileCreationResult&
AccountSwitchingProfileCreationResult::operator=(
    const AccountSwitchingProfileCreationResult&) = default;
AccountSwitchingProfileCreationResult::AccountSwitchingProfileCreationResult(
    AccountSwitchingProfileCreationResult&&) = default;
AccountSwitchingProfileCreationResult&
AccountSwitchingProfileCreationResult::operator=(
    AccountSwitchingProfileCreationResult&&) = default;
AccountSwitchingProfileCreationResult::
    ~AccountSwitchingProfileCreationResult() = default;

void StartAccountSwitchingProfileCreation(
    PrefService* source_prefs,
    SigninClient* source_signin_client,
    IdentityManager* source_identity_manager,
    syncer::SyncService* source_sync_service,
    metrics::ProfileMetricsService* source_profile_metrics_service,
    const TemplateURLService* source_template_url_service,
    const base::FilePath& source_profile_path,
    const CoreAccountId& target_account_id,
    AccountSwitchingProfileCreationCallback callback) {
  CHECK(source_prefs);
  CHECK(source_signin_client);
  CHECK(source_identity_manager);
  CHECK(source_profile_metrics_service);
  CHECK(source_template_url_service);
  CHECK(!source_profile_path.empty());

  if (target_account_id.empty() || !g_browser_process ||
      g_browser_process->IsShuttingDown() ||
      !g_browser_process->profile_manager() ||
      !profiles::IsProfileCreationAllowed() ||
      !source_prefs->GetBoolean(prefs::kSigninAllowed)) {
    PostEmptyResult(std::move(callback));
    return;
  }

  if (!source_signin_client->AreSigninCookiesAllowed() ||
      source_identity_manager->HasPrimaryAccount(ConsentLevel::kSync) ||
      signin_util::IsSigninPending(source_identity_manager) ||
      (source_sync_service &&
       source_sync_service->GetUserActionableError() !=
           syncer::SyncService::UserActionableError::kNone) ||
      source_identity_manager->GetPrimaryAccountId(ConsentLevel::kSignin) ==
          target_account_id ||
      !source_identity_manager->HasAccountWithRefreshToken(target_account_id) ||
      source_identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
          target_account_id)) {
    PostEmptyResult(std::move(callback));
    return;
  }

  AccountInfo account_info =
      source_identity_manager->FindExtendedAccountInfoByAccountId(
          target_account_id);
  if (account_info.IsEmpty() || account_info.GetEmail().empty() ||
      account_info.GetGaiaId().empty()) {
    PostEmptyResult(std::move(callback));
    return;
  }

  if (!IsUsernameAllowedByPatternFromPrefs(g_browser_process->local_state(),
                                           account_info.GetEmail()) ||
      account_info.IsManaged() == Tribool::kTrue ||
      account_info.IsMemberOfFlexOrg() ||
      (account_info.IsManaged() == Tribool::kUnknown &&
       AccountManagedStatusFinder::MayBeEnterpriseUserBasedOnEmail(
           account_info.GetEmail())) ||
      source_signin_client->IsAccountSignedInOnOtherProfile(
          account_info.GetGaiaId())) {
    PostEmptyResult(std::move(callback));
    return;
  }

  std::u16string profile_name =
      account_info.IsManaged() != Tribool::kUnknown
          ? profiles::GetDefaultNameForNewSignedInProfile(account_info)
          : profiles::GetDefaultNameForNewSignedInProfileWithIncompleteInfo(
                account_info.GetCoreAccountInfo());

  ProfileAttributesStorage& storage =
      g_browser_process->profile_manager()->GetProfileAttributesStorage();
  ProfileAttributesEntry* source_entry =
      storage.GetProfileAttributesWithPath(source_profile_path);
  SkColor default_profile_color = GenerateNewProfileColor(source_entry).color;

  // `AccountSwitchingProfileCreationFlow` manages its own lifetime and deletes
  // itself once `callback` is invoked (including on profile deletion or
  // shutdown).
  new AccountSwitchingProfileCreationFlow(
      source_prefs, source_identity_manager, source_profile_metrics_service,
      source_template_url_service, source_profile_path, target_account_id,
      profile_name, default_profile_color, std::move(callback));
}

}  // namespace signin

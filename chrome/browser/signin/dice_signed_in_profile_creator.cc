// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/dice_signed_in_profile_creator.h"

#include <string>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/files/file_path.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/delete_profile_helper.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_metrics.h"
#include "chrome/browser/search_engine_choice/search_engine_choice_dialog_service.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_mutator.h"
#include "components/signin/public/identity_manager/identity_manager.h"

// Waits until the tokens are loaded and calls the callback. The callback is
// called immediately if the tokens are already loaded, and called with nullptr
// if the profile is destroyed before the tokens are loaded.
class TokensLoadedCallbackRunner : public signin::IdentityManager::Observer {
 public:
  ~TokensLoadedCallbackRunner() override = default;
  TokensLoadedCallbackRunner(const TokensLoadedCallbackRunner&) = delete;
  TokensLoadedCallbackRunner& operator=(const TokensLoadedCallbackRunner&) =
      delete;

  // Runs the callback when the tokens are loaded. If tokens are already loaded
  // the callback is called synchronously and this returns nullptr.
  static std::unique_ptr<TokensLoadedCallbackRunner> RunWhenLoaded(
      Profile* profile,
      base::OnceCallback<void(Profile*)> callback);

 private:
  TokensLoadedCallbackRunner(Profile* profile,
                             base::OnceCallback<void(Profile*)> callback);

  // signin::IdentityManager::Observer implementation:
  void OnRefreshTokensLoaded() override {
    scoped_identity_manager_observer_.Reset();
    std::move(callback_).Run(profile_.get());
  }

  void OnIdentityManagerShutdown(signin::IdentityManager* manager) override {
    scoped_identity_manager_observer_.Reset();
    std::move(callback_).Run(nullptr);
  }

  raw_ptr<Profile> profile_;
  raw_ptr<signin::IdentityManager> identity_manager_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      scoped_identity_manager_observer_{this};
  base::OnceCallback<void(Profile*)> callback_;
};

// static
std::unique_ptr<TokensLoadedCallbackRunner>
TokensLoadedCallbackRunner::RunWhenLoaded(
    Profile* profile,
    base::OnceCallback<void(Profile*)> callback) {
  if (IdentityManagerFactory::GetForProfile(profile)
          ->AreRefreshTokensLoaded()) {
    std::move(callback).Run(profile);
    return nullptr;
  }

  return base::WrapUnique(
      new TokensLoadedCallbackRunner(profile, std::move(callback)));
}

TokensLoadedCallbackRunner::TokensLoadedCallbackRunner(
    Profile* profile,
    base::OnceCallback<void(Profile*)> callback)
    : profile_(profile),
      identity_manager_(IdentityManagerFactory::GetForProfile(profile)),
      callback_(std::move(callback)) {
  CHECK(profile_, base::NotFatalUntil::M162);
  CHECK(identity_manager_, base::NotFatalUntil::M162);
  CHECK(callback_, base::NotFatalUntil::M162);
  CHECK(!identity_manager_->AreRefreshTokensLoaded(),
        base::NotFatalUntil::M162);
  scoped_identity_manager_observer_.Observe(identity_manager_.get());
}

DiceSignedInProfileCreator::DiceSignedInProfileCreator(
    signin::IdentityManager* source_identity_manager,
    PrefService* source_prefs,
    const TemplateURLService* source_template_url_service,
    const CoreAccountId& initiator_account_id,
    std::vector<CoreAccountId> secondary_account_ids,
    const std::u16string& local_profile_name,
    std::optional<size_t> icon_index,
    base::OnceCallback<void(Profile*)> callback,
    signin_metrics::AccessPoint access_point,
    ChromeSigninUserChoice chrome_signin_user_choice)
    : source_identity_manager_(source_identity_manager),
      initiator_account_id_(initiator_account_id),
      secondary_account_ids_(std::move(secondary_account_ids)),
      is_new_profile_(true),
      access_point_(access_point),
      chrome_signin_user_choice_(chrome_signin_user_choice),
      // Capture choice data upfront so `source_prefs` and
      // `source_template_url_service` do not need to be retained across async
      // profile creation (`TemplateURLService` shuts down before
      // `IdentityManager`).
      search_engine_choice_data_(SearchEngineChoiceDialogService::GetChoiceData(
          CHECK_DEREF(source_prefs),
          CHECK_DEREF(source_template_url_service))),
      callback_(std::move(callback)) {
  CHECK(source_identity_manager_);
  CHECK(!initiator_account_id_.empty());
  source_identity_manager_observation_.Observe(source_identity_manager_);
  ProfileAttributesStorage& storage =
      g_browser_process->profile_manager()->GetProfileAttributesStorage();
  if (!icon_index.has_value()) {
    icon_index = storage.ChooseAvatarIconIndexForNewProfile();
  }
  std::u16string name = local_profile_name.empty()
                            ? storage.ChooseNameForNewProfile()
                            : local_profile_name;
  ProfileManager::CreateMultiProfileAsync(
      name, *icon_index,
      /*is_hidden=*/false,
      base::BindOnce(&DiceSignedInProfileCreator::OnNewProfileInitialized,
                     weak_pointer_factory_.GetWeakPtr()));
}

DiceSignedInProfileCreator::DiceSignedInProfileCreator(
    signin::IdentityManager* source_identity_manager,
    const CoreAccountId& initiator_account_id,
    std::vector<CoreAccountId> secondary_account_ids,
    const base::FilePath& target_profile_path,
    base::OnceCallback<void(Profile*)> callback,
    signin_metrics::AccessPoint access_point)
    : source_identity_manager_(source_identity_manager),
      initiator_account_id_(initiator_account_id),
      secondary_account_ids_(std::move(secondary_account_ids)),
      access_point_(access_point),
      callback_(std::move(callback)) {
  CHECK(source_identity_manager_);
  CHECK(!initiator_account_id_.empty());
  source_identity_manager_observation_.Observe(source_identity_manager_);
  // Make sure the callback is not called synchronously.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          base::IgnoreResult(&ProfileManager::LoadProfileByPath),
          base::Unretained(g_browser_process->profile_manager()),
          target_profile_path, /*incognito=*/false,
          base::BindOnce(&DiceSignedInProfileCreator::OnNewProfileInitialized,
                         weak_pointer_factory_.GetWeakPtr())));
}

DiceSignedInProfileCreator::~DiceSignedInProfileCreator() = default;

void DiceSignedInProfileCreator::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  CHECK_EQ(identity_manager, source_identity_manager_);
  source_identity_manager_observation_.Reset();
  source_identity_manager_ = nullptr;
}

void DiceSignedInProfileCreator::OnNewProfileInitialized(Profile* new_profile) {
  if (!new_profile) {
    NOTREACHED() << "Error creating new profile";
  }

  LoadNewProfileTokens(new_profile);
}

void DiceSignedInProfileCreator::LoadNewProfileTokens(Profile* new_profile) {
  CHECK(!tokens_loaded_callback_runner_, base::NotFatalUntil::M162);
  // base::Unretained is fine because the runner is owned by this.
  auto tokens_loaded_callback_runner =
      TokensLoadedCallbackRunner::RunWhenLoaded(
          new_profile,
          base::BindOnce(&DiceSignedInProfileCreator::OnNewProfileTokensLoaded,
                         base::Unretained(this)));
  // If the callback was called synchronously, |this| may have been deleted.
  if (tokens_loaded_callback_runner) {
    tokens_loaded_callback_runner_ = std::move(tokens_loaded_callback_runner);
  }
}

void DiceSignedInProfileCreator::OnNewProfileTokensLoaded(
    Profile* new_profile) {
  tokens_loaded_callback_runner_.reset();
  if (!new_profile || !source_identity_manager_) {
    if (callback_) {
      std::move(callback_).Run(nullptr);
    }
    return;
  }

  // The initiator account may have been removed from the source profile while
  // the target profile and its tokens were loading asynchronously. Abort and
  // delete the target profile if it was newly created, or release its
  // initial browser-window keep-alive if an existing profile was loaded.
  if (!source_identity_manager_->HasAccountWithRefreshToken(
          initiator_account_id_)) {
    if (is_new_profile_) {
      g_browser_process->profile_manager()
          ->GetDeleteProfileHelper()
          .MaybeScheduleProfileForDeletion(
              new_profile->GetPath(), base::DoNothing(),
              ProfileMetrics::DELETE_PROFILE_ACCOUNT_REMOVED_WHILE_CREATING);
    } else {
      // Unloads `new_profile` if it was loaded from disk for this flow and has
      // no open browser windows; no-op if it already had a browser window open.
      g_browser_process->profile_manager()->ClearFirstBrowserWindowKeepAlive(
          new_profile);
    }
    if (callback_) {
      std::move(callback_).Run(nullptr);
    }
    return;
  }

  auto* new_profile_identity_manager =
      IdentityManagerFactory::GetForProfile(new_profile);
  auto* accounts_mutator = source_identity_manager_->GetAccountsMutator();
  auto* new_profile_accounts_mutator =
      new_profile_identity_manager->GetAccountsMutator();

  accounts_mutator->MoveAccount(new_profile_accounts_mutator,
                                initiator_account_id_);

  for (const auto& id : secondary_account_ids_) {
    if (source_identity_manager_->HasAccountWithRefreshToken(id)) {
      accounts_mutator->MoveAccount(new_profile_accounts_mutator, id);
    }
  }

  // Sign in for new profiles, profile switches are expected to be already
  // signed in.
  if (!new_profile_identity_manager->HasPrimaryAccount(
          signin::ConsentLevel::kSignin)) {
    new_profile_identity_manager->GetPrimaryAccountMutator()->SetPrimaryAccount(
        initiator_account_id_, signin::ConsentLevel::kSignin, access_point_);
  }

  if (is_new_profile_) {
    if (chrome_signin_user_choice_ != ChromeSigninUserChoice::kNoChoice) {
      CoreAccountInfo primary_account =
          new_profile_identity_manager->GetPrimaryAccountInfo(
              signin::ConsentLevel::kSignin);
      if (!primary_account.IsEmpty()) {
        SigninPrefs(*new_profile->GetPrefs())
            .SetChromeSigninInterceptionUserChoice(primary_account.gaia,
                                                   chrome_signin_user_choice_);
      }
    }

    // The new profile inherits the default search provider and search engine
    // choice metadata from the source profile.
    SearchEngineChoiceDialogService::UpdateProfileFromChoiceData(
        *new_profile, search_engine_choice_data_);
  }

  if (callback_) {
    std::move(callback_).Run(new_profile);
  }
}

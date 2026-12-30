// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_DICE_SIGNED_IN_PROFILE_CREATOR_H_
#define CHROME_BROWSER_SIGNIN_DICE_SIGNED_IN_PROFILE_CREATOR_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/search_engine_choice/search_engine_choice_dialog_service.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "google_apis/gaia/core_account_id.h"

class PrefService;
class Profile;
class TemplateURLService;
class TokensLoadedCallbackRunner;

namespace base {
class FilePath;
}

// Extracts an initiator account and optional secondary accounts from an
// existing profile and moves them atomically to a new profile.
class DiceSignedInProfileCreator : public signin::IdentityManager::Observer {
 public:
  // Creates a new profile and moves the initiator account and secondary
  // accounts from `source_identity_manager` to it.
  // `source_identity_manager`, `source_prefs`, and
  // `source_template_url_service` must be non-null.
  // The initiator account is automatically registered as the primary account of
  // the new profile, while secondary accounts are added in the background.
  // The new profile also inherits the default search provider and search engine
  // choice metadata captured synchronously from `source_prefs` and
  // `source_template_url_service` (neither pointer is retained).
  // The callback is called with the new profile or nullptr in case of failure
  // (including if `source_identity_manager` shuts down before the new profile's
  // tokens finish loading).
  // The callback is never called synchronously.
  // If |local_profile_name| is not empty, it will be set as local name for the
  // new profile.
  // If |icon_index| is nullopt, a random icon will be selected.
  // If `chrome_signin_user_choice` is not `kNoChoice`, sets it on the new
  // profile's `SigninPrefs` for the primary account.
  DiceSignedInProfileCreator(
      signin::IdentityManager* source_identity_manager,
      PrefService* source_prefs,
      const TemplateURLService* source_template_url_service,
      const CoreAccountId& initiator_account_id,
      std::vector<CoreAccountId> secondary_account_ids,
      const std::u16string& local_profile_name,
      std::optional<size_t> icon_index,
      base::OnceCallback<void(Profile*)> callback,
      signin_metrics::AccessPoint access_point,
      ChromeSigninUserChoice chrome_signin_user_choice =
          ChromeSigninUserChoice::kNoChoice);

  // Uses this version when the profile already exists at `target_profile_path`
  // but may not be loaded in memory. The profile is loaded if necessary, and
  // the accounts are moved from `source_identity_manager` (must be non-null).
  DiceSignedInProfileCreator(signin::IdentityManager* source_identity_manager,
                             const CoreAccountId& initiator_account_id,
                             std::vector<CoreAccountId> secondary_account_ids,
                             const base::FilePath& target_profile_path,
                             base::OnceCallback<void(Profile*)> callback,
                             signin_metrics::AccessPoint access_point);

  ~DiceSignedInProfileCreator() override;

  DiceSignedInProfileCreator(const DiceSignedInProfileCreator&) = delete;
  DiceSignedInProfileCreator& operator=(const DiceSignedInProfileCreator&) =
      delete;

  std::vector<CoreAccountId> account_ids_for_testing() const {
    std::vector<CoreAccountId> ids = {initiator_account_id_};
    ids.insert(ids.end(), secondary_account_ids_.begin(),
               secondary_account_ids_.end());
    return ids;
  }

 private:
  // signin::IdentityManager::Observer:
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

  // Called when the profile is initialized.
  void OnNewProfileInitialized(Profile* profile);

  void LoadNewProfileTokens(Profile* new_profile);

  // Callback invoked once the token service is ready for the new profile.
  void OnNewProfileTokensLoaded(Profile* new_profile);

  raw_ptr<signin::IdentityManager> source_identity_manager_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      source_identity_manager_observation_{this};
  const CoreAccountId initiator_account_id_;
  const std::vector<CoreAccountId> secondary_account_ids_;
  const bool is_new_profile_ = false;
  const signin_metrics::AccessPoint access_point_;
  const ChromeSigninUserChoice chrome_signin_user_choice_ =
      ChromeSigninUserChoice::kNoChoice;
  const std::optional<search_engines::ChoiceData> search_engine_choice_data_;

  base::OnceCallback<void(Profile*)> callback_;
  std::unique_ptr<TokensLoadedCallbackRunner> tokens_loaded_callback_runner_;

  base::WeakPtrFactory<DiceSignedInProfileCreator> weak_pointer_factory_{this};
};

#endif  // CHROME_BROWSER_SIGNIN_DICE_SIGNED_IN_PROFILE_CREATOR_H_

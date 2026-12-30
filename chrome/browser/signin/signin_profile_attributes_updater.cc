// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/signin_profile_attributes_updater.h"

#include <string>

#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/signin/signin_util.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_id.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "base/functional/bind.h"
#include "components/signin/public/base/signin_prefs.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

SigninProfileAttributesUpdater::SigninProfileAttributesUpdater(
    signin::IdentityManager* identity_manager,
    ProfileAttributesStorage* profile_attributes_storage,
    const base::FilePath& profile_path,
    PrefService* prefs)
    : identity_manager_(identity_manager),
      profile_attributes_storage_(profile_attributes_storage),
      profile_path_(profile_path) {
  CHECK(identity_manager_, base::NotFatalUntil::M162);
  CHECK(profile_attributes_storage_, base::NotFatalUntil::M162);
  identity_manager_observation_.Observe(identity_manager_.get());
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  prefs_ = prefs;
  if (prefs_) {
    pref_change_registrar_.Init(prefs_);
    SigninPrefs::ObserveSigninPrefsChanges(
        pref_change_registrar_,
        base::BindRepeating(
            &SigninProfileAttributesUpdater::UpdateAccountSwitchingTag,
            base::Unretained(this)));
  }
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

  UpdateProfileAttributes();
}

SigninProfileAttributesUpdater::~SigninProfileAttributesUpdater() = default;

void SigninProfileAttributesUpdater::Shutdown() {
  identity_manager_observation_.Reset();
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  pref_change_registrar_.Reset();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

void SigninProfileAttributesUpdater::UpdateProfileAttributes() {
  ProfileAttributesEntry* entry =
      profile_attributes_storage_->GetProfileAttributesWithPath(profile_path_);
  if (!entry) {
    return;
  }

  CoreAccountInfo account_info =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);

  bool clear_profile = account_info.IsEmpty();

  const bool reset_avatar =
      account_info.gaia != entry->GetGAIAId() ||
      !gaia::AreEmailsSame(account_info.email,
                           base::UTF16ToUTF8(entry->GetUserName()));

  if (reset_avatar) {
    // Flip before SetAuthInfo() because SetIsUsingDefaultAvatar() does not
    // notify, so OnProfileAuthInfoChanged observers see the reset state.
    entry->SetIsUsingDefaultAvatar(true);
  }

  if (clear_profile) {
    entry->SetAuthInfo(GaiaId(), std::u16string(),
                       /*is_consented_primary_account=*/false);
  } else {
    entry->SetAuthInfo(
        account_info.gaia, base::UTF8ToUTF16(account_info.email),
        identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSync));
  }

  if (reset_avatar) {
    // Reset after SetAuthInfo() so OnProfileAvatarChanged observers see the
    // updated sign-in state.
    entry->SetIsUsingGAIAPicture(false);
  }

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  UpdateAccountSwitchingTag();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
void SigninProfileAttributesUpdater::UpdateAccountSwitchingTag() {
  ProfileAttributesEntry* entry =
      profile_attributes_storage_->GetProfileAttributesWithPath(profile_path_);
  if (!entry) {
    return;
  }

  CoreAccountInfo account_info =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  const SigninPrefs::AccountSwitchingTag tag =
      (account_info.IsEmpty() || !prefs_)
          ? SigninPrefs::AccountSwitchingTag::kNone
          : SigninPrefs(*prefs_).GetAccountSwitchingTag(account_info.gaia);
  entry->SetAccountSwitchingTag(tag);
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

void SigninProfileAttributesUpdater::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event) {
  UpdateProfileAttributes();
}

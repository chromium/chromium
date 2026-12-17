// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/credential_provider_extension/ui/feature_flags.h"

#import "base/apple/foundation_util.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/common/app_group/app_group_field_trial_version.h"
#import "ios/chrome/common/credential_provider/constants.h"

BOOL IsAutomaticPasskeyUpgradeEnabled() {
  return [[app_group::GetGroupUserDefaults()
      objectForKey:
          AppGroupUserDefaulsCredentialProviderAutomaticPasskeyUpgradeEnabled()]
      boolValue];
}

BOOL IsPasskeyLargeBlobEnabled() {
  return [[app_group::GetGroupUserDefaults()
      objectForKey:
          AppGroupUserDefaultsCredentialProviderPasskeyLargeBlobEnabled()]
      boolValue];
}

BOOL IsPasskeyP384CreateEnabled() {
  return [[app_group::GetGroupUserDefaults()
      objectForKey:
          AppGroupUserDefaultsCredentialProviderPasskeyP384CreateEnabled()]
      boolValue];
}

BOOL IsPasskeyP384AssertEnabled() {
  NSNumber* value = base::apple::ObjCCast<
      NSNumber>([app_group::GetGroupUserDefaults()
      objectForKey:
          AppGroupUserDefaultsCredentialProviderPasskeyP384AssertEnabled()]);
  return value ? value.boolValue : YES;
}

BOOL IsPasswordCreationUserEnabled() {
  return [[app_group::GetGroupUserDefaults()
      objectForKey:
          AppGroupUserDefaultsCredentialProviderSavingPasswordsEnabled()]
      boolValue];
}

BOOL IsPasswordCreationManaged() {
  return [[app_group::GetGroupUserDefaults()
      objectForKey:
          AppGroupUserDefaultsCredentialProviderSavingPasswordsManaged()]
      boolValue];
}

BOOL IsPasswordSyncEnabled() {
  return [[app_group::GetGroupUserDefaults()
      objectForKey:AppGroupUserDefaultsCredentialProviderPasswordSyncSetting()]
      boolValue];
}

std::optional<bool> GetPasskeyCreationPolicy() {
  id passkeyCreationPolicy = [app_group::GetGroupUserDefaults()
      objectForKey:
          AppGroupUserDefaultsCredentialProviderSavingPasskeysEnabled()];
  if (!passkeyCreationPolicy) {
    return std::nullopt;
  }
  return [passkeyCreationPolicy boolValue];
}

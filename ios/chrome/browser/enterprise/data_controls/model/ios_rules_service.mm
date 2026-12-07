// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/data_controls/model/ios_rules_service.h"

#import <concepts>

#import "base/files/file_path.h"
#import "components/enterprise/data_controls/core/browser/rule.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"

namespace data_controls {
namespace {

// Returns a new `Action` from `url`, `profile` and `owning_profile_path`.
// This is a templated function to avoid duplication since the same fields
// are set whether the result is an `ActionSource` or an `ActionDestination`.
template <typename Action>
Action ActionFromProfile(const GURL& url,
                         ProfileIOS* profile,
                         const base::FilePath& owning_profile_path) {
  // For `ActionSource`, if `profile` is null, then the data comes from
  // the clipboard.
  if constexpr (std::same_as<Action, ActionSource>) {
    if (!profile) {
      return {.os_clipboard = true};
    }
  }

  if (!profile) {
    return {.url = url};
  }

  // Each profile has a unique associated directory where the data for all the
  // profile's service is saved. Use this as unique key to compare the profile
  // to the profile owning the `IOSRulesService` instance.
  return {
      .url = url,
      .incognito = profile->IsOffTheRecord(),
      .other_profile = profile->GetStatePath() != owning_profile_path,
  };
}

}  // namespace

IOSRulesService::IOSRulesService(PrefService* pref_service,
                                 bool is_off_the_record,
                                 const base::FilePath& profile_path)
    : RulesServiceBase(pref_service),
      is_off_the_record_(is_off_the_record),
      profile_path_(profile_path) {}

IOSRulesService::~IOSRulesService() = default;

Verdict IOSRulesService::GetPasteVerdict(const GURL& source_url,
                                         const GURL& destination_url,
                                         ProfileIOS* source_profile,
                                         ProfileIOS* destination_profile) {
  return GetVerdict(
      Rule::Restriction::kClipboard,
      {
          .source = ActionFromProfile<ActionSource>(source_url, source_profile,
                                                    profile_path_),
          .destination = ActionFromProfile<ActionDestination>(
              destination_url, destination_profile, profile_path_),
      });
}

bool IOSRulesService::incognito_profile() const {
  return is_off_the_record_;
}

}  // namespace data_controls

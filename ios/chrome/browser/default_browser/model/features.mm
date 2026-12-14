// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/model/features.h"

#import "base/metrics/field_trial_params.h"

BASE_FEATURE(kShareDefaultBrowserStatus, base::FEATURE_ENABLED_BY_DEFAULT);

bool IsShareDefaultBrowserStatusEnabled() {
  return base::FeatureList::IsEnabled(kShareDefaultBrowserStatus);
}

BASE_FEATURE(kIOSSettingsDefaultBrowserPromoV2,
             base::FEATURE_ENABLED_BY_DEFAULT);

const char kIOSSettingsDefaultBrowserPromoTypeParam[] =
    "SettingsDefaultBrowserPromoType";

BASE_FEATURE_PARAM(
    int,
    kIOSSettingsDefaultBrowserPromoTypeFeatureParam,
    &kIOSSettingsDefaultBrowserPromoV2,
    kIOSSettingsDefaultBrowserPromoTypeParam,
    static_cast<int>(
        SettingsDefaultBrowserPromoType::kSettingsDefaultBrowserCard));

bool IsIOSSettingsDefaultBrowserPromoV2Enabled() {
  return base::FeatureList::IsEnabled(kIOSSettingsDefaultBrowserPromoV2);
}

SettingsDefaultBrowserPromoType CurrentSettingsDefaultBrowserPromoType() {
  CHECK(IsIOSSettingsDefaultBrowserPromoV2Enabled());
  SettingsDefaultBrowserPromoType value =
      static_cast<SettingsDefaultBrowserPromoType>(
          kIOSSettingsDefaultBrowserPromoTypeFeatureParam.Get());
  switch (value) {
    case SettingsDefaultBrowserPromoType::kSettingsDefaultBrowserCard:
    case SettingsDefaultBrowserPromoType::kSettingsDefaultBrowserCell:
      return value;
  }

  // Handle situation where a different int is sent.
  return SettingsDefaultBrowserPromoType::kSettingsDefaultBrowserCard;
}

BASE_FEATURE(kDefaultBrowserPromoOverflowMenu,
             base::FEATURE_DISABLED_BY_DEFAULT);

const char kDefaultBrowserPromoOverflowMenuTypeParam[] =
    "DefaultBrowserPromoOverflowMenuType";

BASE_FEATURE_PARAM(
    int,
    kDefaultBrowserPromoOverflowMenuTypeFeatureParam,
    &kDefaultBrowserPromoOverflowMenu,
    kDefaultBrowserPromoOverflowMenuTypeParam,
    static_cast<int>(DefaultBrowserPromoOverflowMenuState::kDestination));

bool IsDefaultBrowserPromoOverflowMenuEnabled() {
  return base::FeatureList::IsEnabled(kDefaultBrowserPromoOverflowMenu);
}

DefaultBrowserPromoOverflowMenuState
CurrentDefaultBrowserPromoOverflowMenuState() {
  CHECK(IsDefaultBrowserPromoOverflowMenuEnabled());
  DefaultBrowserPromoOverflowMenuState value =
      static_cast<DefaultBrowserPromoOverflowMenuState>(
          kDefaultBrowserPromoOverflowMenuTypeFeatureParam.Get());
  switch (value) {
    case DefaultBrowserPromoOverflowMenuState::kDestination:
    case DefaultBrowserPromoOverflowMenuState::kShortcuts:
    case DefaultBrowserPromoOverflowMenuState::kBoth:
      return value;
  }

  // Handle situation where a different int is sent.
  return DefaultBrowserPromoOverflowMenuState::kDestination;
}

BASE_FEATURE(kIOSDefaultBrowserContextualPromo,
             base::FEATURE_DISABLED_BY_DEFAULT);

bool IsIOSDefaultBrowserContextualPromoEnabled() {
  return base::FeatureList::IsEnabled(kIOSDefaultBrowserContextualPromo);
}

BASE_FEATURE(kOmniboxPastePromoExperiment, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(int,
                   kOmniboxPastePromoExperimentType,
                   &kOmniboxPastePromoExperiment,
                   "arm",
                   1);

int GetOmniboxPastePromoExperimentType() {
  return kOmniboxPastePromoExperimentType.Get();
}

BASE_FEATURE(kAppSwitcherPromoExperiment, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(int,
                   kAppSwitcherPromoExperimentArm,
                   &kAppSwitcherPromoExperiment,
                   1);

int GetAppSwitcherPromoExperimentType() {
  return kAppSwitcherPromoExperimentArm.Get();
}

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/common/composebox_features.h"

#include <algorithm>

#include "base/strings/string_util.h"
#include "build/build_config.h"

namespace omnibox {

namespace {
constexpr bool IS_ANDROID = !!BUILDFLAG(IS_ANDROID);
constexpr bool IS_IOS = !!BUILDFLAG(IS_IOS);
}  // namespace

// Desktop only; iOS enables this through its own Co-browse field trial.
BASE_FEATURE(kContextManagementInComposebox,
             IS_ANDROID || IS_IOS ? base::FEATURE_DISABLED_BY_DEFAULT
                                  : base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTabFaviconChipsToCoins, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kContextManagementInOmnibox, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kContextMenuAnimationLimiting, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kComposeboxSkillsContextualTasks,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kComposeboxSkillsNtp, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kComposeboxSkillsOmniboxEverywhere,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kComposeboxSkillsOmniboxPopup, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kComposeboxRichImageSuggestionsRealbox,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kComposeboxRichImageSuggestionsOmnibox,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kComposeboxPersistentAimButtonRealbox,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kComposeboxPersistentAimButtonOmnibox,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kComposeboxPersistentAimButtonWithX,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kDynamicAimFulfillmentRealbox, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kDynamicAimFulfillmentOmnibox, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kDynamicAimFulfillmentAndroidOmnibox,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kDynamicAimFulfillment, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kComposeboxRealboxOutsideClick, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSuggestRequestSendsMultifileCgiParam,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kComposeboxUnselectMatchOnTabExit,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kComposeboxPersonalizedHintText,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kComposeboxImageFileSizeLimit, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kComposeboxContextMenuTooltips, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<int> kComposeboxImageMaxSizeBytes(
    &kComposeboxImageFileSizeLimit,
    "max_image_size_bytes",
    20 * 1024 * 1024);

const base::FeatureParam<bool> kComposeboxLimitAllImages(
    &kComposeboxImageFileSizeLimit,
    "limit_all_images",
    true);
const base::FeatureParam<bool> kKeepMenuOpenOnTabSelectForRealbox(
    &kContextManagementInComposebox,
    "KeepMenuOpenOnTabSelectForRealboxComposebox",
    false);

const base::FeatureParam<bool>
    kContextManagementInComposeboxEnableTabDeselection(
        &kContextManagementInComposebox,
        "enable_tab_deselection",
        true);

const base::FeatureParam<bool> kContextManagementInComposeboxSingleTabMenuItem(
    &kContextManagementInComposebox,
    "enable_single_tab_menu_item",
    true);

const base::FeatureParam<bool> kContextManagementInComposeboxTabsHeader(
    &kContextManagementInComposebox,
    "enable_tabs_header",
    true);

const base::FeatureParam<bool>
    kContextManagementInComposeboxTabStateUnification(
        &kContextManagementInComposebox,
        "enable_tab_state_unification",
        true);

const base::FeatureParam<bool> kContextManagementInComposeboxTabChips(
    &kContextManagementInComposebox,
    "enable_tab_chips",
    false);

const base::FeatureParam<int> kContextMenuAnimationDailyLimit(
    &kContextMenuAnimationLimiting,
    "ContextMenuAnimationDailyLimit",
    5);

const base::FeatureParam<int> kContextMenuAnimationLifetimeLimit(
    &kContextMenuAnimationLimiting,
    "ContextMenuAnimationLifetimeLimit",
    20);

const base::FeatureParam<std::string> kDynamicAimFulfillmentSrpInputMode(
    &kDynamicAimFulfillment,
    "srp_input_mode",
    "single_image");

const base::FeatureParam<bool> kDynamicAimFulfillmentUseServerInputRules(
    &kDynamicAimFulfillment,
    "use_server_input_rules",
    true);

bool IsDynamicAimFulfillmentEnabledForRealbox() {
  return base::FeatureList::IsEnabled(kDynamicAimFulfillment) &&
         base::FeatureList::IsEnabled(kDynamicAimFulfillmentRealbox);
}

bool IsDynamicAimFulfillmentEnabledForOmnibox() {
  return base::FeatureList::IsEnabled(kDynamicAimFulfillment) &&
         base::FeatureList::IsEnabled(kDynamicAimFulfillmentOmnibox);
}

bool IsDynamicAimFulfillmentEnabledForAndroidOmnibox() {
  return base::FeatureList::IsEnabled(kDynamicAimFulfillment) &&
         base::FeatureList::IsEnabled(kDynamicAimFulfillmentAndroidOmnibox);
}

bool IsTabDeselectionInComposeboxEnabled() {
  return base::FeatureList::IsEnabled(kContextManagementInComposebox) &&
         kContextManagementInComposeboxEnableTabDeselection.Get();
}

bool IsContextMenuTooltipsInComposeboxEnabled() {
  return base::FeatureList::IsEnabled(kComposeboxContextMenuTooltips);
}

bool IsSingleTabMenuItemInComposeboxEnabled() {
  return base::FeatureList::IsEnabled(kContextManagementInComposebox) &&
         kContextManagementInComposeboxSingleTabMenuItem.Get();
}

bool IsTabStateUnificationInComposeboxEnabled() {
  return base::FeatureList::IsEnabled(kContextManagementInComposebox) &&
         kContextManagementInComposeboxTabStateUnification.Get();
}

bool IsTabChipsInComposeboxEnabled() {
  return base::FeatureList::IsEnabled(kContextManagementInComposebox) &&
         kContextManagementInComposeboxTabChips.Get();
}

bool IsComposeboxHeifMimeType(std::string_view mime_type) {
  return base::EqualsCaseInsensitiveASCII(mime_type, "image/heic") ||
         base::EqualsCaseInsensitiveASCII(mime_type, "image/heif");
}

bool ShouldUseComposeboxImageFileSizeLimit(std::string_view mime_type,
                                           bool is_image) {
  if (!base::FeatureList::IsEnabled(kComposeboxImageFileSizeLimit) ||
      kComposeboxImageMaxSizeBytes.Get() <= 0) {
    return false;
  }
  if (kComposeboxLimitAllImages.Get()) {
    return is_image || base::StartsWith(mime_type, "image/",
                                        base::CompareCase::INSENSITIVE_ASCII);
  }
  return IsComposeboxHeifMimeType(mime_type);
}

uint64_t GetComposeboxMaxFileSizeBytes(std::string_view mime_type,
                                       bool is_image,
                                       uint64_t max_attachment_size) {
  if (!ShouldUseComposeboxImageFileSizeLimit(mime_type, is_image)) {
    return max_attachment_size;
  }
  return std::min(max_attachment_size,
                  static_cast<uint64_t>(kComposeboxImageMaxSizeBytes.Get()));
}

}  // namespace omnibox

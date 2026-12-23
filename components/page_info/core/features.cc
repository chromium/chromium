// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_info/core/features.h"

#include "base/containers/fixed_flat_set.h"
#include "base/feature_list.h"
#include "base/i18n/language_tag.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/string_util.h"
#include "build/build_config.h"
#include "ui/base/l10n/l10n_util.h"

namespace page_info {
constexpr auto kDefaultLangs = base::MakeFixedFlatSet<base::i18n::LanguageTag>({
    base::i18n::GetKnownLanguageTag("ar"),
    base::i18n::GetKnownLanguageTag("bg"),
    base::i18n::GetKnownLanguageTag("ca"),
    base::i18n::GetKnownLanguageTag("cs"),
    base::i18n::GetKnownLanguageTag("da"),
    base::i18n::GetKnownLanguageTag("de"),
    base::i18n::GetKnownLanguageTag("el"),
    base::i18n::GetKnownLanguageTag("en"),
    base::i18n::GetKnownLanguageTag("es"),
    base::i18n::GetKnownLanguageTag("et"),
    base::i18n::GetKnownLanguageTag("fi"),
    base::i18n::GetKnownLanguageTag("fr"),
    base::i18n::GetKnownLanguageTag("he"),
    base::i18n::GetKnownLanguageTag("hi"),
    base::i18n::GetKnownLanguageTag("hr"),
    base::i18n::GetKnownLanguageTag("hu"),
    base::i18n::GetKnownLanguageTag("id"),
    base::i18n::GetKnownLanguageTag("it"),
    base::i18n::GetKnownLanguageTag("ja"),
    base::i18n::GetKnownLanguageTag("ko"),
    base::i18n::GetKnownLanguageTag("lt"),
    base::i18n::GetKnownLanguageTag("lv"),
    base::i18n::GetKnownLanguageTag("nb"),
    base::i18n::GetKnownLanguageTag("nl"),
    base::i18n::GetKnownLanguageTag("pl"),
    base::i18n::GetKnownLanguageTag("pt"),
    base::i18n::GetKnownLanguageTag("ro"),
    base::i18n::GetKnownLanguageTag("ru"),
    base::i18n::GetKnownLanguageTag("sk"),
    base::i18n::GetKnownLanguageTag("sl"),
    base::i18n::GetKnownLanguageTag("sr"),
    base::i18n::GetKnownLanguageTag("sv"),
    base::i18n::GetKnownLanguageTag("sw"),
    base::i18n::GetKnownLanguageTag("th"),
    base::i18n::GetKnownLanguageTag("tr"),
    base::i18n::GetKnownLanguageTag("uk"),
    base::i18n::GetKnownLanguageTag("vi"),
    base::i18n::GetKnownLanguageTag("zh"),
});

extern bool IsAboutThisSiteFeatureEnabled(
    const base::i18n::LanguageTag& locale) {
  if (kDefaultLangs.contains(locale.WithLanguageSubtagOnly())) {
    return base::FeatureList::IsEnabled(kPageInfoAboutThisSite);
  }
  return base::FeatureList::IsEnabled(kPageInfoAboutThisSiteMoreLangs);
}

BASE_FEATURE(kPageInfoAboutThisSite, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kPageInfoAboutThisSiteMoreLangs,
             base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<bool> kShowSampleContent{&kPageInfoAboutThisSite,
                                                  "ShowSampleContent", false};

BASE_FEATURE(kMerchantTrust, base::FEATURE_ENABLED_BY_DEFAULT);

const char kMerchantTrustEnabledWithSampleDataName[] =
    "enabled-with-sample-data";
const base::FeatureParam<bool> kMerchantTrustEnabledWithSampleData{
    &kMerchantTrust, kMerchantTrustEnabledWithSampleDataName, false};

const char kMerchantTrustEnabledForCountry[] = "us";
constexpr base::i18n::LanguageTag kMerchantTrustEnabledForLocale =
    base::i18n::GetKnownLanguageTag("en-US");

const char kMerchantTrustForceShowUIForTestingName[] =
    "force-show-ui-for-testing";
const base::FeatureParam<bool> kMerchantTrustForceShowUIForTesting{
    &kMerchantTrust, kMerchantTrustForceShowUIForTestingName, false};

const char kMerchantTrustWithoutSummaryName[] = "enable-without-summary";
const base::FeatureParam<bool> kMerchantTrustWithoutSummary{
    &kMerchantTrust, kMerchantTrustWithoutSummaryName, true};

bool IsMerchantTrustWithoutSummaryEnabled() {
  return base::GetFieldTrialParamByFeatureAsBool(
      kMerchantTrust, kMerchantTrustWithoutSummaryName, true);
}

extern bool IsMerchantTrustFeatureEnabled(
    const std::string& country_code,
    const base::i18n::LanguageTag& locale) {
  if (kMerchantTrustForceShowUIForTesting.Get()) {
    return true;
  }

  return base::FeatureList::IsEnabled(kMerchantTrust) &&
         base::EqualsCaseInsensitiveASCII(country_code,
                                          kMerchantTrustEnabledForCountry) &&
         locale == kMerchantTrustEnabledForLocale;
}

}  // namespace page_info

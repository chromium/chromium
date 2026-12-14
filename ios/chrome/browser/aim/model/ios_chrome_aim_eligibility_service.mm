// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/aim/model/ios_chrome_aim_eligibility_service.h"

#import <string_view>

#import "base/i18n/tag_converters.h"
#import "base/strings/strcat.h"
#import "base/strings/sys_string_conversions.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/pref_service.h"
#import "components/variations/service/variations_service.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"

IOSChromeAimEligibilityService::IOSChromeAimEligibilityService(
    PrefService* pref_service,
    TemplateURLService* template_url_service,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    signin::IdentityManager* identity_manager,
    Configuration configuration)
    : AimEligibilityService(*pref_service,
                            template_url_service,
                            url_loader_factory,
                            identity_manager,
                            GetLocaleImpl(),
                            std::move(configuration)) {}

IOSChromeAimEligibilityService::~IOSChromeAimEligibilityService() = default;

base::i18n::LanguageTag IOSChromeAimEligibilityService::GetLocaleImpl() const {
  if (experimental_flags::ShouldIgnoreDeviceLocaleConditions()) {
    return base::i18n::GetKnownLanguageTag("en-US");
  }
  NSString* localeIdentifier = [NSLocale currentLocale].localeIdentifier;
  if (!localeIdentifier) {
    // Locale might be nil on simulator
    return base::i18n::GetKnownLanguageTag("en-US");
  }
  return ParseLocaleIdentifier(base::SysNSStringToUTF8(localeIdentifier));
}

// static
base::i18n::LanguageTag IOSChromeAimEligibilityService::ParseLocaleIdentifier(
    std::string_view locale_identifier) {
  if (std::optional<base::i18n::LanguageTag> tag =
          base::i18n::GetLanguageTagFromString(locale_identifier)) {
    return *tag;
  }

  // Mixed language/region Apple identifiers (e.g., "en-GB_US" when UI language
  // is en-GB and device region is US) embed a second region subtag after '_',
  // which fails strict BCP-47 parsing. Iteratively trim trailing '_'-delimited
  // suffixes before any '.' or '@' metadata so the primary language/region tag
  // (e.g., "en-GB") is preserved instead of "und".
  const size_t at_pos = locale_identifier.find('@');
  const std::string_view suffix = at_pos == std::string_view::npos
                                      ? std::string_view()
                                      : locale_identifier.substr(at_pos);
  std::string_view base_part = locale_identifier.substr(0, at_pos);
  if (const size_t dot_pos = base_part.find('.');
      dot_pos != std::string_view::npos) {
    base_part = base_part.substr(0, dot_pos);
  }
  while (true) {
    const size_t underscore_pos = base_part.rfind('_');
    if (underscore_pos == std::string_view::npos) {
      break;
    }
    base_part = base_part.substr(0, underscore_pos);
    if (std::optional<base::i18n::LanguageTag> tag =
            base::i18n::GetLanguageTagFromString(
                base::StrCat({base_part, suffix}))) {
      return *tag;
    }
  }

  return base::i18n::GetKnownLanguageTag("und");
}

variations::VariationsService*
IOSChromeAimEligibilityService::GetVariationsService() const {
  return GetApplicationContext()
             ? GetApplicationContext()->GetVariationsService()
             : nullptr;
}

// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/ui/util/terms_util.h"

#import <string_view>

#import "base/apple/bundle_locations.h"
#import "base/apple/foundation_util.h"
#import "base/i18n/language_tag.h"
#import "base/strings/strcat.h"
#import "base/strings/sys_string_conversions.h"
#import "components/application_locale_storage/application_locale_storage.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {
// English is the default locale for the Terms of Service.
const char kEnglishLocale[] = "en";
// The prefix of the Chrome Terms of Service file name.
const char kChromeTosFilePrefix[] = "terms";
// The file name extension for HTML files.
const char kHtmlFileExtension[] = "html";

// Checks that the requested file exists in the application's resource
// bundle and returns the filename. Returns an empty string if resource does not
// exist.
std::string FindFileInResource(const std::string& base_name,
                               std::string_view language,
                               const std::string& ext) {
  std::string resource_file = base::StrCat({base_name, "_", language});
  BOOL exists = [base::apple::FrameworkBundle()
                    URLForResource:base::SysUTF8ToNSString(resource_file)
                     withExtension:base::SysUTF8ToNSString(ext)] != nil;
  return exists ? resource_file + "." + ext : std::string();
}

}  // namespace

// iOS uses certain locale initials that are different from Chrome's.
// Most notably, "pt" means "pt-BR" (Brazillian Portuguese). This
// function normalizes the locale into language-region code used by
// Chrome.
base::i18n::LanguageTag GetIOSLocaleMapping(
    const base::i18n::LanguageTag& locale) {
  if (locale ==
      base::i18n::GetKnownLanguageTag("pt")) {  // Brazillian Portuguese
    return base::i18n::GetKnownLanguageTag("pt-BR");
  } else if (locale == base::i18n::GetKnownLanguageTag(
                           "zh-Hans")) {  // Chinese Simplified script
    return base::i18n::GetKnownLanguageTag("zh-CN");
  } else if (locale == base::i18n::GetKnownLanguageTag(
                           "zh-Hant")) {  // Chinese Traditional script
    return base::i18n::GetKnownLanguageTag("zh-TW");
  } else if (locale == base::i18n::GetKnownLanguageTag("es-MX")) {
    return base::i18n::GetKnownLanguageTag("es-419");
  }
  return locale;
}

// Returns a filename based on the base file name and file extension and
// localized for the given locale. Checks the existence of the file based on
// `locale` as follows:
//   * if there is a file for file_<locale>.<ext>
//   * if not, check the language part as follows file_<locale[0..]>.<ext>
//   * when all else fails, use the English locale, e.g. file_en.<ext>, which
//     must exist.
// `locale` must be a valid Chrome locale as defined in file
// ui/base/l10n/l10n_util.cc. This corresponds to a language or a country code,
// e.g. "en", "en-US", "fr", etc.
std::string GetLocalizedFileName(const std::string& base_name,
                                 const base::i18n::LanguageTag& locale,
                                 const std::string& ext) {
  base::i18n::LanguageTag mapped_locale = GetIOSLocaleMapping(locale);
  std::string resource_file =
      FindFileInResource(base_name, mapped_locale.tag_string(), ext);
  if (resource_file.empty() &&
      mapped_locale.language_subtag() != mapped_locale.tag_string()) {
    resource_file =
        FindFileInResource(base_name, mapped_locale.language_subtag(), ext);
  }
  if (resource_file.empty()) {
    // Default to English if resource is still not found.
    resource_file = FindFileInResource(base_name, kEnglishLocale, ext);
  }
  DCHECK(!resource_file.empty());
  return resource_file;
}

std::string GetTermsOfServicePath() {
  return GetLocalizedFileName(
      kChromeTosFilePrefix,
      GetApplicationContext()->GetApplicationLocaleStorage()->GetTag(),
      kHtmlFileExtension);
}

GURL GetUnifiedTermsOfServiceURL(bool embbed) {
  if (embbed) {
    return GURL(kEmbeddedTermsOfServiceURL);
  }
  return GURL(kTermsOfServiceURL);
}

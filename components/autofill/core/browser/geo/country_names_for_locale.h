// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_GEO_COUNTRY_NAMES_FOR_LOCALE_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_GEO_COUNTRY_NAMES_FOR_LOCALE_H_

#include <map>
#include <memory>
#include <string>
#include <string_view>

#include "base/i18n/language_tag.h"
#include "third_party/icu/source/common/unicode/locid.h"
#include "third_party/icu/source/i18n/unicode/coll.h"

namespace autofill {

class CountryNamesForLocale final {
 public:
  // Create `CountryNamesForLocale` for the supplied `locale`.
  explicit CountryNamesForLocale(const base::i18n::LanguageTag& locale);

  CountryNamesForLocale(CountryNamesForLocale&& source);

  ~CountryNamesForLocale();

  const base::i18n::LanguageTag& locale() const { return locale_; }

  // Returns the country code corresponding to the `country_name` localized to
  // `locale_`. Returns an empty string if no matching country code can be
  // found.
  const std::string& GetCountryCode(std::u16string_view country_name) const;

 private:
  // Returns an ICU collator -- i.e. string comparator -- appropriate for the
  // given `locale`, or null if no collator is available.
  const icu::Collator* GetCollatorForLocale(const icu::Locale& locale);

  // The locale the instance was constructed for.
  base::i18n::LanguageTag locale_;

  // Collator for the locale.
  std::unique_ptr<icu::Collator> collator_;

  // Maps from localized country names in the supplied locale to their
  // corresponding country codes. The keys are ICU collation sort keys
  // corresponding to the target localized country name.
  std::map<std::string, std::string> localized_names_;
};

// Returns the 2-letter ISO 3166-1 alpha-2 country code matching `country_name`
// localized to `locale`, or an empty string if no match is found. Scans country
// names on demand without allocating a persistent lookup table, and skips raw
// 2-letter ISO code fallbacks (already covered by `CountryNames`). Matching
// `l10n_util::GetDisplayNameForCountry()`, unbundled locales on non-iOS fall
// back to the default ICU locale.
std::string FindCountryCodeForLocale(std::u16string_view country_name,
                                     const base::i18n::LanguageTag& locale);

}  // namespace autofill
#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_GEO_COUNTRY_NAMES_FOR_LOCALE_H_

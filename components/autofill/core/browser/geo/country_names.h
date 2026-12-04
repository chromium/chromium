// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_GEO_COUNTRY_NAMES_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_GEO_COUNTRY_NAMES_H_

#include <map>
#include <string>
#include <string_view>

#include "base/no_destructor.h"
#include "components/autofill/core/browser/geo/country_names_for_locale.h"

namespace base::i18n {
class LanguageTag;
}  // namespace base::i18n

namespace autofill {

// A singleton class that encapsulates mappings from country names to their
// corresponding country codes.
class CountryNames {
 public:
  // The first call to this function, causing the creation of CountryNames,
  // is expensive.
  static const CountryNames& GetInstance();

  CountryNames(const CountryNames&) = delete;
  CountryNames& operator=(const CountryNames&) = delete;

  // Returns the country code corresponding to the `country_name` queried for
  // the application and default locale.
  const std::string& GetCountryCode(std::u16string_view country_name) const;

 protected:
  // Create CountryNames for `locale`. Protected for testing.
  explicit CountryNames(const base::i18n::LanguageTag& locale);

  // Protected for testing.
  ~CountryNames();

 private:
  friend base::NoDestructor<CountryNames>;

  // Maps country names localized for the default locale to country codes.
  const CountryNamesForLocale country_names_for_default_locale_;

  // Maps country names localized for the application locale to country codes.
  const CountryNamesForLocale country_names_for_application_locale_;

  // Maps from common country names, including 2- and 3-letter country codes,
  // to the corresponding 2-letter country codes. The keys are uppercase ASCII
  // strings.
  const std::map<std::string, std::string> common_names_;
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_GEO_COUNTRY_NAMES_H_

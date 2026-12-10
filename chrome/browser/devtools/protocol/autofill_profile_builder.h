// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DEVTOOLS_PROTOCOL_AUTOFILL_PROFILE_BUILDER_H_
#define CHROME_BROWSER_DEVTOOLS_PROTOCOL_AUTOFILL_PROFILE_BUILDER_H_

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/field_types.h"

namespace autofill {
class AutofillProfile;
}  // namespace autofill

// Builds a transient `autofill::AutofillProfile` from CDP address field name
// and value pairs for `AutofillHandler`.
//
// Selects the profile's address model from `ADDRESS_HOME_COUNTRY` if a valid
// ISO 3166-1 alpha-2 country code is provided (or the legacy hierarchy country
// otherwise) and skips address types that the resulting profile cannot store.
class AutofillProfileBuilder {
 public:
  AutofillProfileBuilder();
  AutofillProfileBuilder(const AutofillProfileBuilder&) = delete;
  AutofillProfileBuilder& operator=(const AutofillProfileBuilder&) = delete;
  ~AutofillProfileBuilder();

  // Adds a field identified by its `FieldType` name (e.g. "NAME_FIRST") and
  // UTF-8 `value`. Returns false without modifying the builder if `field_name`
  // does not correspond to an address `FieldType`.
  [[nodiscard]] bool AddField(std::string_view field_name,
                              std::string_view value);

  // Builds an `autofill::AutofillProfile` from the fields added so far.
  autofill::AutofillProfile Build() const;

 private:
  std::optional<autofill::AddressCountryCode> country_code_;
  std::vector<std::pair<autofill::FieldType, std::u16string>> fields_;
};

#endif  // CHROME_BROWSER_DEVTOOLS_PROTOCOL_AUTOFILL_PROFILE_BUILDER_H_

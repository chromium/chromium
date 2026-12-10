// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/devtools/protocol/autofill_profile_builder.h"

#include <string>
#include <string_view>
#include <utility>

#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_i18n_api.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_quality/autofill_data_util.h"
#include "components/autofill/core/browser/field_type_util.h"
#include "components/autofill/core/browser/field_types.h"

AutofillProfileBuilder::AutofillProfileBuilder() = default;

AutofillProfileBuilder::~AutofillProfileBuilder() = default;

bool AutofillProfileBuilder::AddField(std::string_view field_name,
                                      std::string_view value) {
  const autofill::FieldType field_type =
      autofill::TypeNameToFieldType(field_name);
  if (!autofill::IsAddressType(field_type)) {
    return false;
  }
  if (field_type == autofill::ADDRESS_HOME_COUNTRY) {
    if (base::IsStringASCII(value)) {
      std::string upper = base::ToUpperASCII(value);
      if (autofill::data_util::IsValidCountryCode(upper)) {
        country_code_ = autofill::AddressCountryCode(std::move(upper));
        return true;
      }
    }
    country_code_.reset();
    return true;
  }
  fields_.emplace_back(field_type, base::UTF8ToUTF16(value));
  return true;
}

autofill::AutofillProfile AutofillProfileBuilder::Build() const {
  autofill::AutofillProfile profile(country_code_.value_or(
      autofill::i18n_model_definition::kLegacyHierarchyCountryCode));
  for (const auto& [field_type, value] : fields_) {
    // Skip the types that the profile can't store. Unlike non-address types,
    // they aren't rejected, since which address types can be stored depends
    // on the address model of the profile's country.
    if (!profile.IsSettableType(field_type)) {
      continue;
    }
    profile.SetRawInfo(field_type, value);
  }
  return profile;
}

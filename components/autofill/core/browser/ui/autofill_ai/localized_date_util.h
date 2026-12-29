// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_UI_AUTOFILL_AI_LOCALIZED_DATE_UTIL_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_UI_AUTOFILL_AI_LOCALIZED_DATE_UTIL_H_

#include <optional>
#include <string>

namespace base::i18n {
class LanguageTag;
}  // namespace base::i18n

namespace autofill {

class AttributeInstance;

// Returns the localized date value of `attribute`, if its FieldType is a date.
// Otherwise returns std::nullopt.
//
// The localization depends on the currently set ICU locale
// (base::i18n::GetDefaultIcuLocale()).
//
// For example, if the attribute value is "2025-01-31" and the currently set ICU
// locale is "en_US", the returned string is "Jan 31, 2025".
std::optional<std::u16string> MaybeGetLocalizedDate(
    const AttributeInstance& attribute);

// Returns the month and day of the date value of `attribute`, localized
// according to `locale`, if its FieldType is a date and the date is complete.
// Otherwise returns std::nullopt.
//
// For example, if the attribute value is "2025-01-31", the returned string is
// "Jan 31" for "en-US" and "31. Jan." for "de-DE".
std::optional<std::u16string> MaybeGetLocalizedMonthDay(
    const AttributeInstance& attribute,
    const base::i18n::LanguageTag& locale);

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_UI_AUTOFILL_AI_LOCALIZED_DATE_UTIL_H_

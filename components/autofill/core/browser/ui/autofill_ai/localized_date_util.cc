// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/ui/autofill_ai/localized_date_util.h"

#include <optional>
#include <string>
#include <utility>

#include "base/i18n/icubridge/date_time_formatter.h"
#include "base/i18n/icubridge/icu_bridge.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/timezone.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "components/autofill/core/browser/autofill_format_string.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/field_type_util.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/proto/server.pb.h"

namespace autofill {

namespace {

// Returns the year, month, and day of `attribute` if its FieldType is a date.
// Parts that are not set are 0.
std::optional<base::Time::Exploded> GetDateParts(
    const AttributeInstance& attribute) {
  std::optional<FieldType> field_type = attribute.type().field_type();
  if (!field_type || !IsDateFieldType(*field_type)) {
    return std::nullopt;
  }
  auto get_part = [&](std::u16string format) {
    int part = 0;
    // The app_locale is irrelevant for dates.
    bool success = base::StringToInt(
        attribute.GetInfo(
            field_type, /*app_locale=*/base::i18n::GetKnownLanguageTag("und"),
            AutofillFormatString(std::move(format), FormatString_Type_DATE)),
        &part);
    return success ? part : 0;
  };
  return base::Time::Exploded{.year = get_part(u"YYYY"),
                              .month = get_part(u"M"),
                              .day_of_month = get_part(u"D")};
}

}  // namespace

std::optional<std::u16string> MaybeGetLocalizedDate(
    const AttributeInstance& attribute) {
  std::optional<base::Time::Exploded> parts = GetDateParts(attribute);
  base::Time time;
  if (!parts || !base::Time::FromLocalExploded(*parts, &time)) {
    return std::nullopt;
  }
  return base::i18n::IcuBridge::GetInstance().date_time_formatter().Format(
      time, base::i18n::datetime_options::YMD::Medium());
}

std::optional<std::u16string> MaybeGetLocalizedMonthDay(
    const AttributeInstance& attribute,
    const base::i18n::LanguageTag& locale) {
  std::optional<base::Time::Exploded> parts = GetDateParts(attribute);
  base::Time time;
  if (!parts || parts->year == 0 || parts->month == 0 ||
      parts->day_of_month == 0 || !base::Time::FromUTCExploded(*parts, &time)) {
    return std::nullopt;
  }
  return base::i18n::IcuBridge::GetInstance()
      .date_time_formatter(locale)
      .Format(time, base::i18n::datetime_options::MD::Medium()
                        .with_time_zone(base::i18n::TimeZone::GMT())
                        .Get());
}

}  // namespace autofill

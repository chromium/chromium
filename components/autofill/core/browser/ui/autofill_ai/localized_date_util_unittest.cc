// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/ui/autofill_ai/localized_date_util.h"

#include <optional>
#include <string>

#include "base/i18n/language_tag.h"
#include "base/i18n/test/scoped_icu_locale.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type_names.h"
#include "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {
namespace {

using ::testing::Optional;

struct LocalizedDateTestCase {
  base::i18n::LanguageTag locale;
  std::u16string expected_date;
};

class MaybeGetLocalizedDateTest
    : public testing::TestWithParam<LocalizedDateTestCase> {};

// Tests that MaybeGetLocalizedDate() formats a date attribute according to the
// default ICU locale.
TEST_P(MaybeGetLocalizedDateTest, FormatsDateForDefaultIcuLocale) {
  using enum AttributeTypeName;
  base::i18n::ScopedDefaultIcuLocale scoped_locale(GetParam().locale);
  EntityInstance entity =
      test::GetPassportEntityInstance({.expiry_date = u"2025-12-30"});
  const AttributeInstance& expiry_date =
      entity.attribute(AttributeType(kPassportExpirationDate)).value();

  EXPECT_THAT(MaybeGetLocalizedDate(expiry_date),
              Optional(GetParam().expected_date));
}

INSTANTIATE_TEST_SUITE_P(
    LocalizedDateUtilTest,
    MaybeGetLocalizedDateTest,
    testing::Values(
        LocalizedDateTestCase{base::i18n::GetKnownLanguageTag("en-US"),
                              u"Dec 30, 2025"},
        LocalizedDateTestCase{base::i18n::GetKnownLanguageTag("en-GB"),
                              u"30 Dec 2025"},
        LocalizedDateTestCase{base::i18n::GetKnownLanguageTag("de-DE"),
                              u"30.12.2025"},
        LocalizedDateTestCase{base::i18n::GetKnownLanguageTag("fr-FR"),
                              u"30 déc. 2025"}));

// Tests that MaybeGetLocalizedDate() returns std::nullopt for attributes that
// are not dates.
TEST(LocalizedDateUtilTest, MaybeGetLocalizedDate_NotADate) {
  using enum AttributeTypeName;
  EntityInstance entity = test::GetPassportEntityInstance();
  const AttributeInstance& name =
      entity.attribute(AttributeType(kPassportName)).value();

  EXPECT_EQ(MaybeGetLocalizedDate(name), std::nullopt);
}

}  // namespace
}  // namespace autofill

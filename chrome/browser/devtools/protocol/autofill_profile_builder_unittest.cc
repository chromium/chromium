// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/devtools/protocol/autofill_profile_builder.h"

#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/field_types.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using autofill::AutofillProfile;

TEST(AutofillProfileBuilderTest, BuildsProfileFromFieldNames) {
  AutofillProfileBuilder builder;
  EXPECT_TRUE(builder.AddField("NAME_FIRST", "John"));
  EXPECT_TRUE(builder.AddField("NAME_LAST", "Smith"));
  EXPECT_TRUE(builder.AddField("ADDRESS_HOME_CITY", "Mountain View"));
  EXPECT_TRUE(builder.AddField("ADDRESS_HOME_STATE", "CA"));
  EXPECT_TRUE(builder.AddField("ADDRESS_HOME_COUNTRY", "US"));
  EXPECT_TRUE(builder.AddField("EMAIL_ADDRESS", "john@example.com"));
  EXPECT_TRUE(builder.AddField("PHONE_HOME_WHOLE_NUMBER", "+16505551234"));

  const AutofillProfile profile = builder.Build();
  EXPECT_EQ(profile.GetRawInfo(autofill::NAME_FIRST), u"John");
  EXPECT_EQ(profile.GetRawInfo(autofill::NAME_LAST), u"Smith");
  EXPECT_EQ(profile.GetRawInfo(autofill::ADDRESS_HOME_CITY), u"Mountain View");
  EXPECT_EQ(profile.GetRawInfo(autofill::ADDRESS_HOME_STATE), u"CA");
  EXPECT_EQ(profile.GetRawInfo(autofill::ADDRESS_HOME_COUNTRY), u"US");
  EXPECT_EQ(profile.GetRawInfo(autofill::EMAIL_ADDRESS), u"john@example.com");
  EXPECT_EQ(profile.GetRawInfo(autofill::PHONE_HOME_WHOLE_NUMBER),
            u"+16505551234");
}

TEST(AutofillProfileBuilderTest, RejectsNonAddressFields) {
  AutofillProfileBuilder builder;
  EXPECT_FALSE(builder.AddField("INVALID_FIELD_TYPE", "foo"));
  EXPECT_FALSE(builder.AddField("LOYALTY_MEMBERSHIP_ID", "12345"));
  EXPECT_FALSE(builder.AddField("CREDIT_CARD_NUMBER", "4111111111111111"));
  EXPECT_FALSE(builder.AddField("UNKNOWN_TYPE", "bar"));
  EXPECT_FALSE(builder.AddField("CREDIT_CARD_NAME_FULL", "John Smith"));
}

TEST(AutofillProfileBuilderTest, SelectsCountryModelRegardlessOfFieldOrder) {
  // MX supports `ADDRESS_HOME_LANDMARK` even when the landmark is added before
  // `ADDRESS_HOME_COUNTRY`.
  {
    AutofillProfileBuilder builder;
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_LANDMARK", "Near the park"));
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_COUNTRY", "MX"));
    const AutofillProfile profile = builder.Build();
    EXPECT_EQ(profile.GetRawInfo(autofill::ADDRESS_HOME_LANDMARK),
              u"Near the park");
  }

  // US does not support `ADDRESS_HOME_LANDMARK`, so it is skipped.
  {
    AutofillProfileBuilder builder;
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_LANDMARK", "Near the park"));
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_CITY", "Mountain View"));
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_COUNTRY", "US"));
    const AutofillProfile profile = builder.Build();
    EXPECT_EQ(profile.GetRawInfo(autofill::ADDRESS_HOME_CITY),
              u"Mountain View");
    EXPECT_FALSE(profile.HasRawInfo(autofill::ADDRESS_HOME_LANDMARK));
  }
}

TEST(AutofillProfileBuilderTest, NormalizesAndValidatesCountryCode) {
  // Lowercase ISO country codes are uppercased so the matching country model is
  // selected.
  {
    AutofillProfileBuilder builder;
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_LANDMARK", "Near the park"));
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_COUNTRY", "mx"));
    const AutofillProfile profile = builder.Build();
    EXPECT_EQ(profile.GetRawInfo(autofill::ADDRESS_HOME_COUNTRY), u"MX");
    EXPECT_EQ(profile.GetRawInfo(autofill::ADDRESS_HOME_LANDMARK),
              u"Near the park");
  }

  // Invalid or non-ISO country codes fall back to the legacy model without
  // setting an invalid `ADDRESS_HOME_COUNTRY`.
  {
    AutofillProfileBuilder builder;
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_COUNTRY", "United States"));
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_CITY", "Mountain View"));
    const AutofillProfile profile = builder.Build();
    EXPECT_FALSE(profile.HasRawInfo(autofill::ADDRESS_HOME_COUNTRY));
    EXPECT_EQ(profile.GetRawInfo(autofill::ADDRESS_HOME_CITY),
              u"Mountain View");
  }
}

TEST(AutofillProfileBuilderTest, SupportsAlternativeNamesForJapanOnly) {
  // JP supports alternative names even when added before
  // `ADDRESS_HOME_COUNTRY`.
  {
    AutofillProfileBuilder builder;
    EXPECT_TRUE(builder.AddField("ALTERNATIVE_FULL_NAME", "ヤマダ タロウ"));
    EXPECT_TRUE(builder.AddField("ALTERNATIVE_GIVEN_NAME", "タロウ"));
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_COUNTRY", "JP"));
    const AutofillProfile profile = builder.Build();
    EXPECT_EQ(profile.GetRawInfo(autofill::ALTERNATIVE_FULL_NAME),
              u"ヤマダ タロウ");
    EXPECT_EQ(profile.GetRawInfo(autofill::ALTERNATIVE_GIVEN_NAME), u"タロウ");
  }

  // US does not support alternative names, so they are skipped.
  {
    AutofillProfileBuilder builder;
    EXPECT_TRUE(builder.AddField("ALTERNATIVE_FULL_NAME", "ヤマダ タロウ"));
    EXPECT_TRUE(builder.AddField("ALTERNATIVE_GIVEN_NAME", "タロウ"));
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_COUNTRY", "US"));
    const AutofillProfile profile = builder.Build();
    EXPECT_FALSE(profile.HasRawInfo(autofill::ALTERNATIVE_FULL_NAME));
    EXPECT_FALSE(profile.HasRawInfo(autofill::ALTERNATIVE_GIVEN_NAME));
  }
}

TEST(AutofillProfileBuilderTest, DuplicateCountryFieldsUseLastCountryModel) {
  // The earlier "US" country must not temporarily switch the model and drop
  // fields supported by the final "MX" country.
  {
    AutofillProfileBuilder builder;
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_COUNTRY", "US"));
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_LANDMARK", "Near the park"));
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_COUNTRY", "MX"));
    const AutofillProfile profile = builder.Build();
    EXPECT_EQ(profile.GetRawInfo(autofill::ADDRESS_HOME_COUNTRY), u"MX");
    EXPECT_EQ(profile.GetRawInfo(autofill::ADDRESS_HOME_LANDMARK),
              u"Near the park");
  }

  // Conversely, when the final country is "US", MX-only fields are skipped.
  {
    AutofillProfileBuilder builder;
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_COUNTRY", "MX"));
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_LANDMARK", "Near the park"));
    EXPECT_TRUE(builder.AddField("ADDRESS_HOME_COUNTRY", "US"));
    const AutofillProfile profile = builder.Build();
    EXPECT_EQ(profile.GetRawInfo(autofill::ADDRESS_HOME_COUNTRY), u"US");
    EXPECT_FALSE(profile.HasRawInfo(autofill::ADDRESS_HOME_LANDMARK));
  }
}

TEST(AutofillProfileBuilderTest, SkipsUnsettableAddressTypes) {
  AutofillProfileBuilder builder;
  EXPECT_TRUE(builder.AddField("NAME_HONORIFIC_PREFIX", "Dr."));
  EXPECT_TRUE(builder.AddField("USERNAME_AND_EMAIL_ADDRESS", "a@b.com"));
  EXPECT_TRUE(builder.AddField("PHONE_HOME_COUNTRY_CODE", "1"));
  EXPECT_TRUE(builder.AddField("NAME_FIRST", "Ada"));

  const AutofillProfile profile = builder.Build();
  EXPECT_EQ(profile.GetRawInfo(autofill::NAME_FIRST), u"Ada");
  EXPECT_FALSE(profile.HasRawInfo(autofill::NAME_HONORIFIC_PREFIX));
  EXPECT_FALSE(profile.HasRawInfo(autofill::EMAIL_ADDRESS));
  EXPECT_FALSE(profile.HasRawInfo(autofill::PHONE_HOME_WHOLE_NUMBER));
}

}  // namespace

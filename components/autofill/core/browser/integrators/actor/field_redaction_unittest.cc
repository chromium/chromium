// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/actor/field_redaction.h"

#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/common/dense_set.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {
namespace {

TEST(FieldRedactionTest, GetAgentRedactionCategoryAndShouldRedact) {
  for (FieldType payment_card_type :
       {CREDIT_CARD_NUMBER, CREDIT_CARD_EXP_MONTH, CREDIT_CARD_EXP_2_DIGIT_YEAR,
        CREDIT_CARD_EXP_4_DIGIT_YEAR, CREDIT_CARD_EXP_DATE_2_DIGIT_YEAR,
        CREDIT_CARD_EXP_DATE_4_DIGIT_YEAR, CREDIT_CARD_TYPE,
        CREDIT_CARD_VERIFICATION_CODE,
        CREDIT_CARD_STANDALONE_VERIFICATION_CODE}) {
    EXPECT_EQ(GetAgentRedactionCategory(payment_card_type),
              AgentRedactionCategory::kPaymentCard)
        << FieldTypeToStringView(payment_card_type);
    EXPECT_TRUE(ShouldRedactFilledValueForAgents(payment_card_type))
        << FieldTypeToStringView(payment_card_type);
  }

  EXPECT_EQ(GetAgentRedactionCategory(IBAN_VALUE),
            AgentRedactionCategory::kIban);
  EXPECT_TRUE(ShouldRedactFilledValueForAgents(IBAN_VALUE));

  EXPECT_EQ(GetAgentRedactionCategory(ONE_TIME_CODE),
            AgentRedactionCategory::kOneTimeCode);
  EXPECT_TRUE(ShouldRedactFilledValueForAgents(ONE_TIME_CODE));

  for (FieldType password_type :
       {PASSWORD, ACCOUNT_CREATION_PASSWORD, NEW_PASSWORD,
        PROBABLY_NEW_PASSWORD, CONFIRMATION_PASSWORD, NOT_PASSWORD}) {
    EXPECT_EQ(GetAgentRedactionCategory(password_type),
              AgentRedactionCategory::kPassword)
        << FieldTypeToStringView(password_type);
    EXPECT_TRUE(ShouldRedactFilledValueForAgents(password_type))
        << FieldTypeToStringView(password_type);
  }

  for (FieldType id_type :
       {PASSPORT_NUMBER, DRIVERS_LICENSE_NUMBER, NATIONAL_ID_CARD_NUMBER,
        KNOWN_TRAVELER_NUMBER, REDRESS_NUMBER}) {
    EXPECT_EQ(GetAgentRedactionCategory(id_type),
              AgentRedactionCategory::kIdentityDocument)
        << FieldTypeToStringView(id_type);
    EXPECT_TRUE(ShouldRedactFilledValueForAgents(id_type))
        << FieldTypeToStringView(id_type);
  }

  for (FieldType non_sensitive_type :
       {CREDIT_CARD_NAME_FULL, CREDIT_CARD_NAME_FIRST, CREDIT_CARD_NAME_LAST,
        USERNAME, USERNAME_AND_EMAIL_ADDRESS, SINGLE_USERNAME,
        SINGLE_USERNAME_FORGOT_PASSWORD,
        SINGLE_USERNAME_WITH_INTERMEDIATE_VALUES, NOT_ACCOUNT_CREATION_PASSWORD,
        NOT_NEW_PASSWORD, NOT_USERNAME, NAME_FULL, ADDRESS_HOME_LINE1,
        EMAIL_ADDRESS, LOYALTY_MEMBERSHIP_ID, PASSPORT_EXPIRATION_DATE,
        VEHICLE_VIN, UNKNOWN_TYPE}) {
    EXPECT_EQ(GetAgentRedactionCategory(non_sensitive_type),
              AgentRedactionCategory::kNone)
        << FieldTypeToStringView(non_sensitive_type);
    EXPECT_FALSE(ShouldRedactFilledValueForAgents(non_sensitive_type))
        << FieldTypeToStringView(non_sensitive_type);
  }
}

TEST(FieldRedactionTest, IdentityDocumentMatchesAutofillAiObfuscatedTypes) {
  FieldTypeSet obfuscated_field_types;
  for (AttributeType attr : DenseSet<AttributeType>::all()) {
    if (attr.is_obfuscated()) {
      ASSERT_TRUE(attr.field_type().has_value());
      obfuscated_field_types.insert(*attr.field_type());
    }
  }
  ASSERT_FALSE(obfuscated_field_types.empty());

  for (FieldType type : FieldTypeSet::all()) {
    const bool expected_identity_doc = obfuscated_field_types.contains(type);
    EXPECT_EQ(GetAgentRedactionCategory(type) ==
                  AgentRedactionCategory::kIdentityDocument,
              expected_identity_doc)
        << FieldTypeToStringView(type);
    if (expected_identity_doc) {
      EXPECT_TRUE(ShouldRedactFilledValueForAgents(type))
          << FieldTypeToStringView(type);
    }
  }
}

}  // namespace
}  // namespace autofill

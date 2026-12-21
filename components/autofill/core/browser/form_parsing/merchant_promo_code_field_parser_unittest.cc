// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/form_parsing/merchant_promo_code_field_parser.h"

#include <string_view>

#include "components/autofill/core/browser/form_parsing/parsing_test_util.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "testing/gtest/include/gtest/gtest.h"

using base::ASCIIToUTF16;

namespace autofill {

class MerchantPromoCodeFieldParserTest : public FormFieldParserTestBase,
                                         public testing::Test {
 public:
  MerchantPromoCodeFieldParserTest() = default;
  MerchantPromoCodeFieldParserTest(const MerchantPromoCodeFieldParserTest&) =
      delete;
  MerchantPromoCodeFieldParserTest& operator=(
      const MerchantPromoCodeFieldParserTest&) = delete;

 protected:
  std::unique_ptr<FormFieldParser> Parse(ParsingContext& context,
                                         AutofillScanner& scanner) override {
    return MerchantPromoCodeFieldParser::Parse(context, scanner);
  }
};

// Match promo(tion|tional)?[-_. ]*code
TEST_F(MerchantPromoCodeFieldParserTest, ParsePromoCode) {
  AddTextFormFieldData("promoCodeField", "Enter promo code here",
                       MERCHANT_PROMO_CODE);

  ClassifyAndVerify(ParseResult::kParsed);
}

// Match promo(tion|tional)?[-_. ]*code
TEST_F(MerchantPromoCodeFieldParserTest, ParsePromotionalCode) {
  AddTextFormFieldData("promoCodeField", "Use the promotional code here",
                       MERCHANT_PROMO_CODE);

  ClassifyAndVerify(ParseResult::kParsed);
}

// Match promo(tion|tional)?[-_. ]*code
TEST_F(MerchantPromoCodeFieldParserTest, ParsePromoCodeWithPrefixAndSuffix) {
  AddTextFormFieldData("mypromocodefield", "promoCodeField",
                       MERCHANT_PROMO_CODE);

  ClassifyAndVerify(ParseResult::kParsed);
}

// Match coupon[-_. ]*code
TEST_F(MerchantPromoCodeFieldParserTest, ParseCouponCode) {
  AddTextFormFieldData("couponCodeField", "Enter new coupon__code",
                       MERCHANT_PROMO_CODE);

  ClassifyAndVerify(ParseResult::kParsed);
}

// Match gift[-_. ]*code
TEST_F(MerchantPromoCodeFieldParserTest, ParseGiftCode) {
  AddTextFormFieldData("giftCodeField", "Check out with gift.codes",
                       MERCHANT_PROMO_CODE);

  ClassifyAndVerify(ParseResult::kParsed);
}

// Match discount[-_. ]*code
TEST_F(MerchantPromoCodeFieldParserTest, ParseDiscountCode) {
  AddTextFormFieldData("discountCodeField", "Check out with discount-code",
                       MERCHANT_PROMO_CODE);

  ClassifyAndVerify(ParseResult::kParsed);
}

// Match standalone "coupon"/"coupons" on label or name.
TEST_F(MerchantPromoCodeFieldParserTest, ParseStandaloneCoupon) {
  struct TestCase {
    std::string_view name;
    std::string_view label;
  };
  constexpr TestCase kTestCases[] = {
      {"mat-input-serverApp0", "Coupons"},
      {"otherField", "Coupon"},
      {"coupon", "Enter code"},
      {"coupons", "Enter code"},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message()
                 << "name=" << test_case.name << ", label=" << test_case.label);
    AddTextFormFieldData(test_case.name, test_case.label, MERCHANT_PROMO_CODE);
    ClassifyAndVerify(ParseResult::kParsed);
    ClearFieldsAndExpectations();
  }
}

// Match action-prefixed "coupon"/"coupons" (with optional "a"/"your").
TEST_F(MerchantPromoCodeFieldParserTest, ParseActionPrefixedCoupon) {
  struct TestCase {
    std::string_view name;
    std::string_view label;
  };
  constexpr TestCase kTestCases[] = {
      {"otherField", "Enter Coupon"},
      {"otherField", "Enter Coupons"},
      {"otherField", "Apply Coupon"},
      {"otherField", "Apply Coupons"},
      {"otherField", "Add Coupon"},
      {"otherField", "Add Coupons"},
      {"otherField", "Enter a coupon"},
      {"otherField", "Add a Coupon"},
      {"otherField", "Enter your coupon"},
      {"otherField", "Apply your coupons"},
      {"enter_coupon", "Code"},
      {"apply-coupons", "Code"},
      {"enterCoupon", "Code"},
      {"applyCoupon", "Code"},
      {"addCoupon", "Code"},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message()
                 << "name=" << test_case.name << ", label=" << test_case.label);
    AddTextFormFieldData(test_case.name, test_case.label, MERCHANT_PROMO_CODE);
    ClassifyAndVerify(ParseResult::kParsed);
    ClearFieldsAndExpectations();
  }
}

TEST_F(MerchantPromoCodeFieldParserTest, ParseNonPromoCode) {
  // Regex relies on "promo/coupon/gift" + "code" together, or anchored
  // standalone/action-prefixed "coupon(s)".
  struct TestCase {
    std::string_view name;
    std::string_view label;
  };
  constexpr TestCase kTestCases[] = {
      {"otherField", "Field for gift card or promo details"},
      {"otherField", "Coupon title"},
      {"otherField", "Coupon description"},
      {"otherField", "Coupon amount"},
      {"otherField", "Number of coupons"},
      {"otherField", "Email for coupons"},
      {"otherField", "Receive coupons by email"},
      {"otherField", "enteracoupon"},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message()
                 << "name=" << test_case.name << ", label=" << test_case.label);
    AddTextFormFieldData(test_case.name, test_case.label, UNKNOWN_TYPE);
    ClassifyAndVerify(ParseResult::kNotParsed);
    ClearFieldsAndExpectations();
  }
}

}  // namespace autofill

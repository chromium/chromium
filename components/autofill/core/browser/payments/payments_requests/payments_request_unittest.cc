// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/payments_requests/payments_request.h"

#include "base/functional/callback_helpers.h"
#include "components/autofill/core/browser/payments/payments_requests/create_card_request.h"
#include "components/autofill/core/browser/payments/payments_requests/payments_request_test_api.h"
#include "components/version_info/version_info.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill::payments {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Pair;

class PaymentsRequestTest : public testing::Test {
 public:
  void SetUp() override {
    // PaymentsRequest is an abstract class and can't be created on its own.
    // To test its base functionality, here we arbitrarily pick one of its
    // subclasses to instantiate.
    payments_request_ = std::make_unique<CreateCardRequest>(
        UploadCardRequestDetails(), /*callback=*/base::DoNothing());
  }

  PaymentsRequest* GetPaymentsRequest() { return payments_request_.get(); }

 private:
  std::unique_ptr<PaymentsRequest> payments_request_;
};

TEST_F(PaymentsRequestTest, BuildChromeUserContext_ContainsClientType) {
  base::DictValue chrome_user_context =
      test_api(GetPaymentsRequest()).BuildChromeUserContext();

  EXPECT_EQ(
      chrome_user_context.FindInt("client_type").value(),
      static_cast<int>(
          test_api(GetPaymentsRequest()).GetChromeUserContextClientType()));
}

TEST_F(PaymentsRequestTest, BuildChromeUserContext_ContainsMajorVersion) {
  base::DictValue chrome_user_context =
      test_api(GetPaymentsRequest()).BuildChromeUserContext();

  EXPECT_EQ(chrome_user_context.FindInt("chrome_major_version").value(),
            version_info::GetMajorVersionNumberAsInt());
}

TEST_F(PaymentsRequestTest, ParseSupportedCardBinRangesString_Valid) {
  EXPECT_THAT(test_api(GetPaymentsRequest())
                  .ParseSupportedCardBinRangesString("400000-499999, 511111"),
              ElementsAre(Pair(400000, 499999), Pair(511111, 511111)));
  EXPECT_THAT(
      test_api(GetPaymentsRequest()).ParseSupportedCardBinRangesString(""),
      IsEmpty());
}

TEST_F(PaymentsRequestTest, ParseSupportedCardBinRangesString_Malformed) {
  EXPECT_THAT(test_api(GetPaymentsRequest())
                  .ParseSupportedCardBinRangesString(
                      "-, --, , 1-2-3, abc, 4000-, -4000, 4000-abc, abc-4000, "
                      "499999-400000, 400000-499999"),
              ElementsAre(Pair(400000, 499999)));
}

}  // namespace
}  // namespace autofill::payments

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/glic_user_status_request.h"

#include <string>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/strings/string_util.h"
#include "components/variations/net/variations_http_headers.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "components/variations/variations.mojom.h"
#include "components/variations/variations_client.h"
#include "components/variations/variations_ids_provider.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace glic {
namespace {

class FakeVariationsClient : public variations::VariationsClient {
 public:
  explicit FakeVariationsClient(bool is_off_the_record)
      : is_off_the_record_(is_off_the_record) {}

  // variations::VariationsClient:
  bool IsOffTheRecord() const override { return is_off_the_record_; }
  variations::mojom::VariationsHeadersPtr GetVariationsHeaders()
      const override {
    return nullptr;
  }

 private:
  const bool is_off_the_record_;
};

class TestGlicUserStatusRequest : public GlicUserStatusRequest {
 public:
  using GlicUserStatusRequest::GetExtraCorsExemptRequestHeaders;
  using GlicUserStatusRequest::GlicUserStatusRequest;
};

TEST(GlicUserStatusRequestTest,
     GetExtraCorsExemptRequestHeadersChecksUrlAndOtr) {
  variations::test::ScopedVariationsIdsProvider scoped_provider(
      variations::VariationsIdsProvider::Mode::kUseSignedInState);
  scoped_provider->ForceVariationIdsForTesting({"123"}, "");

  FakeVariationsClient regular_client(/*is_off_the_record=*/false);
  FakeVariationsClient otr_client(/*is_off_the_record=*/true);

  // Eligible Google HTTPS URL receives X-Client-Data for regular profiles.
  TestGlicUserStatusRequest eligible_request(
      /*sender=*/nullptr, &regular_client,
      GURL("https://www.google.com/userstatus"), base::DoNothing());
  std::vector<std::string> headers =
      eligible_request.GetExtraCorsExemptRequestHeaders();
  ASSERT_EQ(headers.size(), 1u);
  EXPECT_TRUE(base::StartsWith(
      headers[0], std::string(variations::kClientDataHeader) + ": "));

  // Ineligible URLs (non-HTTPS or non-Google) omit X-Client-Data.
  for (const char* ineligible_url : {"http://www.google.com/userstatus",
                                     "https://www.example.com/userstatus"}) {
    TestGlicUserStatusRequest ineligible_request(
        /*sender=*/nullptr, &regular_client, GURL(ineligible_url),
        base::DoNothing());
    EXPECT_TRUE(ineligible_request.GetExtraCorsExemptRequestHeaders().empty())
        << ineligible_url;
  }

  // Off-the-record profiles omit X-Client-Data even on Google HTTPS URLs.
  TestGlicUserStatusRequest otr_request(
      /*sender=*/nullptr, &otr_client,
      GURL("https://www.google.com/userstatus"), base::DoNothing());
  EXPECT_TRUE(otr_request.GetExtraCorsExemptRequestHeaders().empty());
}

}  // namespace
}  // namespace glic

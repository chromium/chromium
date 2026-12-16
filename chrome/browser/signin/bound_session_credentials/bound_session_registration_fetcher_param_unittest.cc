// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/bound_session_credentials/bound_session_registration_fetcher_param.h"

#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "components/signin/public/base/signin_switches.h"
#include "crypto/sign.h"
#include "net/http/http_response_headers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Property;
using enum ::crypto::sign::SignatureKind;

constexpr char kChallenge[] = "Y2hhbGxlbmdl";
constexpr char kChallenge2[] = "Y2hhbGxlbmdlMg==";

class BoundSessionRegistrationFetcherParamTest : public testing::Test {};

TEST_F(BoundSessionRegistrationFetcherParamTest, AllInvalid) {
  std::vector<crypto::sign::SignatureKind> supported_algos;
  BoundSessionRegistrationFetcherParam params =
      BoundSessionRegistrationFetcherParam::CreateInstanceForTesting(
          GURL(), supported_algos, "");
}

TEST_F(BoundSessionRegistrationFetcherParamTest, AllValid) {
  GURL registration_request = GURL("https://www.google.com/registration");
  auto headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader(
              "Sec-Session-Google-Registration-List",
              "(ES256 RS256);path=\"startsession\";challenge=\"Y2hhbGxlbmdl\"")
          .Build();

  std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
      BoundSessionRegistrationFetcherParam::CreateFromHeaders(
          registration_request, headers.get());

  ASSERT_EQ(maybe_params.size(), 1U);
  const BoundSessionRegistrationFetcherParam& params = maybe_params[0];
  EXPECT_EQ(params.registration_endpoint(),
            GURL("https://www.google.com/startsession"));
  EXPECT_THAT(params.supported_algos(),
              ElementsAre(ECDSA_SHA256, RSA_PKCS1_SHA256));
  EXPECT_EQ(params.challenge(), kChallenge);
}

TEST_F(BoundSessionRegistrationFetcherParamTest, AllValidFullUrl) {
  GURL registration_request = GURL("https://www.google.com/registration");
  auto headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader(
              "Sec-Session-Google-Registration-List",
              "(ES256 RS256);path=\"https://accounts.google.com/startsession\";"
              "challenge=\"Y2hhbGxlbmdl\"")
          .Build();

  std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
      BoundSessionRegistrationFetcherParam::CreateFromHeaders(
          registration_request, headers.get());

  ASSERT_EQ(maybe_params.size(), 1U);
  const BoundSessionRegistrationFetcherParam& params = maybe_params[0];
  EXPECT_EQ(params.registration_endpoint(),
            GURL("https://accounts.google.com/startsession"));
  EXPECT_THAT(params.supported_algos(),
              ElementsAre(ECDSA_SHA256, RSA_PKCS1_SHA256));
  EXPECT_EQ(params.challenge(), kChallenge);
}

TEST_F(BoundSessionRegistrationFetcherParamTest, AllValidFullDifferentUrl) {
  GURL registration_request = GURL("https://www.google.com/registration");
  auto headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "(ES256 RS256);"
                     "path=\"https://accounts.different.url/startsession\";"
                     "challenge=\"Y2hhbGxlbmdl\"")
          .Build();

  std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
      BoundSessionRegistrationFetcherParam::CreateFromHeaders(
          registration_request, headers.get());
  EXPECT_THAT(maybe_params, IsEmpty());
}

TEST_F(BoundSessionRegistrationFetcherParamTest, AllValidEmptyRegistration) {
  GURL registration_request = GURL("https://www.google.com/registration");
  auto headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "(ES256 RS256);path=\"\";challenge=\"Y2hhbGxlbmdl\"")
          .Build();

  std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
      BoundSessionRegistrationFetcherParam::CreateFromHeaders(
          registration_request, headers.get());

  ASSERT_EQ(maybe_params.size(), 1U);
  const BoundSessionRegistrationFetcherParam& params = maybe_params[0];
  EXPECT_EQ(params.registration_endpoint(),
            GURL("https://www.google.com/registration"));
  EXPECT_THAT(params.supported_algos(),
              ElementsAre(ECDSA_SHA256, RSA_PKCS1_SHA256));
  EXPECT_EQ(params.challenge(), kChallenge);
}

TEST_F(BoundSessionRegistrationFetcherParamTest, AllValidSwapAlgo) {
  GURL registration_request = GURL("https://www.google.com/registration");
  auto headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader(
              "Sec-Session-Google-Registration-List",
              "(RS256 ES256);path=\"startsession\";challenge=\"Y2hhbGxlbmdl\"")
          .Build();

  std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
      BoundSessionRegistrationFetcherParam::CreateFromHeaders(
          registration_request, headers.get());

  ASSERT_EQ(maybe_params.size(), 1U);
  const BoundSessionRegistrationFetcherParam& params = maybe_params[0];
  EXPECT_EQ(params.registration_endpoint(),
            GURL("https://www.google.com/startsession"));
  EXPECT_THAT(params.supported_algos(),
              ElementsAre(RSA_PKCS1_SHA256, ECDSA_SHA256));
  EXPECT_EQ(params.challenge(), kChallenge);
}

TEST_F(BoundSessionRegistrationFetcherParamTest, AllValidOneAlgo) {
  GURL registration_request = GURL("https://www.google.com/registration");
  auto headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "(RS256);path=\"startsession\";challenge=\"Y2hhbGxlbmdl\"")
          .Build();

  std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
      BoundSessionRegistrationFetcherParam::CreateFromHeaders(
          registration_request, headers.get());

  ASSERT_EQ(maybe_params.size(), 1U);
  const BoundSessionRegistrationFetcherParam& params = maybe_params[0];
  EXPECT_EQ(params.registration_endpoint(),
            GURL("https://www.google.com/startsession"));
  EXPECT_THAT(params.supported_algos(), ElementsAre(RSA_PKCS1_SHA256));
  EXPECT_EQ(params.challenge(), kChallenge);
}

TEST_F(BoundSessionRegistrationFetcherParamTest, AllValidUnrecognizedAlgo) {
  GURL registration_request = GURL("https://www.google.com/registration");
  auto headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader(
              "Sec-Session-Google-Registration-List",
              "(RS256 BF512);path=\"startsession\";challenge=\"Y2hhbGxlbmdl\"")
          .Build();

  std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
      BoundSessionRegistrationFetcherParam::CreateFromHeaders(
          registration_request, headers.get());

  ASSERT_EQ(maybe_params.size(), 1U);
  const BoundSessionRegistrationFetcherParam& params = maybe_params[0];
  EXPECT_EQ(params.registration_endpoint(),
            GURL("https://www.google.com/startsession"));
  EXPECT_THAT(params.supported_algos(), ElementsAre(RSA_PKCS1_SHA256));
  EXPECT_EQ(params.challenge(), kChallenge);
}

TEST_F(BoundSessionRegistrationFetcherParamTest,
       UnsupportedEs384IgnoredWhenOtherAlgoPresent) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      switches::kEnableChromeRefreshTokenBindingEs384);
  const GURL registration_request("https://www.google.com/registration");
  const scoped_refptr<net::HttpResponseHeaders> headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "(ES384 RS256);path=\"startsession\";"
                     "challenge=\"Y2hhbGxlbmdl\"")
          .Build();

  const std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
      BoundSessionRegistrationFetcherParam::CreateFromHeaders(
          registration_request, headers.get());

  ASSERT_EQ(maybe_params.size(), 1U);
  EXPECT_THAT(maybe_params[0].supported_algos(), ElementsAre(RSA_PKCS1_SHA256));
}

TEST_F(BoundSessionRegistrationFetcherParamTest,
       OnlyUnsupportedEs384ReturnsEmpty) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      switches::kEnableChromeRefreshTokenBindingEs384);
  const GURL registration_request("https://www.google.com/registration");
  const scoped_refptr<net::HttpResponseHeaders> headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "(ES384);path=\"startsession\";"
                     "challenge=\"Y2hhbGxlbmdl\"")
          .Build();

  EXPECT_THAT(BoundSessionRegistrationFetcherParam::CreateFromHeaders(
                  registration_request, headers.get()),
              IsEmpty());
}

TEST_F(BoundSessionRegistrationFetcherParamTest, Es384Enabled) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableChromeRefreshTokenBindingEs384};
  const GURL registration_request("https://www.google.com/registration");
  const scoped_refptr<net::HttpResponseHeaders> headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "(ES384 RS256);path=\"startsession\";"
                     "challenge=\"Y2hhbGxlbmdl\"")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "(ES384);path=\"startsession2\";"
                     "challenge=\"Y2hhbGxlbmdlMg==\"")
          .Build();

  EXPECT_THAT(
      BoundSessionRegistrationFetcherParam::CreateFromHeaders(
          registration_request, headers.get()),
      ElementsAre(
          Property(&BoundSessionRegistrationFetcherParam::supported_algos,
                   ElementsAre(ECDSA_SHA384, RSA_PKCS1_SHA256)),
          Property(&BoundSessionRegistrationFetcherParam::supported_algos,
                   ElementsAre(ECDSA_SHA384))));
}

TEST_F(BoundSessionRegistrationFetcherParamTest, WsbetaIsIgnored) {
  GURL registration_request = GURL("https://www.google.com/registration");
  std::vector<scoped_refptr<net::HttpResponseHeaders>> test_cases = {
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "(ES256 RS256);path=\"startsession\";"
                     "challenge=\"Y2hhbGxlbmdl\";wsbeta")
          .Build(),
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "(ES256 RS256);path=\"startsession\";"
                     "challenge=\"Y2hhbGxlbmdl\";wsbeta=?1")
          .Build(),
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "(ES256 RS256);path=\"startsession\";"
                     "challenge=\"Y2hhbGxlbmdl\"")
          .Build(),
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "(ES256 RS256);path=\"startsession\";"
                     "challenge=\"Y2hhbGxlbmdl\";wsbeta=?0")
          .Build(),
  };

  for (size_t i = 0; i < test_cases.size(); ++i) {
    SCOPED_TRACE(i);
    std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
        BoundSessionRegistrationFetcherParam::CreateFromHeaders(
            registration_request, test_cases[i].get());

    ASSERT_EQ(maybe_params.size(), 1U);
    const BoundSessionRegistrationFetcherParam& param = maybe_params[0];
    EXPECT_EQ(param.registration_endpoint(),
              GURL("https://www.google.com/startsession"));
    EXPECT_THAT(param.supported_algos(),
                ElementsAre(ECDSA_SHA256, RSA_PKCS1_SHA256));
    EXPECT_EQ(param.challenge(), kChallenge);
  }
}

TEST_F(BoundSessionRegistrationFetcherParamTest, MultipleValidRegistrations) {
  GURL registration_request = GURL("https://www.google.com/registration");
  std::vector<scoped_refptr<net::HttpResponseHeaders>> test_cases = {
      // Two sessions in one header.
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader(
              "Sec-Session-Google-Registration-List",
              "(ES256 RS256);path=\"startsession\";challenge=\"Y2hhbGxlbmdl\","
              "(ES256);path=\"startsession2\";challenge=\"Y2hhbGxlbmdlMg==\"")
          .Build(),
      // Two sessions in two headers.
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader(
              "Sec-Session-Google-Registration-List",
              "(ES256 RS256);path=\"startsession\";challenge=\"Y2hhbGxlbmdl\"")
          .AddHeader(
              "Sec-Session-Google-Registration-List",
              "(ES256);path=\"startsession2\";challenge=\"Y2hhbGxlbmdlMg==\"")
          .Build(),
  };

  for (size_t i = 0; i < test_cases.size(); ++i) {
    SCOPED_TRACE(i);
    std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
        BoundSessionRegistrationFetcherParam::CreateFromHeaders(
            registration_request, test_cases[i].get());

    ASSERT_EQ(maybe_params.size(), 2U);
    const BoundSessionRegistrationFetcherParam& params = maybe_params[0];
    EXPECT_EQ(params.registration_endpoint(),
              GURL("https://www.google.com/startsession"));
    EXPECT_THAT(params.supported_algos(),
                ElementsAre(ECDSA_SHA256, RSA_PKCS1_SHA256));
    EXPECT_EQ(params.challenge(), kChallenge);
    const BoundSessionRegistrationFetcherParam& params2 = maybe_params[1];
    EXPECT_EQ(params2.registration_endpoint(),
              GURL("https://www.google.com/startsession2"));
    EXPECT_THAT(params2.supported_algos(), ElementsAre(ECDSA_SHA256));
    EXPECT_EQ(params2.challenge(), kChallenge2);
  }
}

TEST_F(BoundSessionRegistrationFetcherParamTest, ValidAndInvalid) {
  GURL registration_request = GURL("https://www.google.com/registration");
  std::vector<scoped_refptr<net::HttpResponseHeaders>> test_cases = {
      // Two sessions in one header.
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader(
              "Sec-Session-Google-Registration-List",
              "();path=\"startsession\","
              "(ES256);path=\"startsession2\";challenge=\"Y2hhbGxlbmdlMg==\"")
          .Build(),
      // Two sessions in two headers.
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "();path=\"startsession\"")
          .AddHeader(
              "Sec-Session-Google-Registration-List",
              "(ES256);path=\"startsession2\";challenge=\"Y2hhbGxlbmdlMg==\"")
          .Build(),
  };

  for (size_t i = 0; i < test_cases.size(); ++i) {
    SCOPED_TRACE(i);
    std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
        BoundSessionRegistrationFetcherParam::CreateFromHeaders(
            registration_request, test_cases[i].get());

    ASSERT_EQ(maybe_params.size(), 1U);
    const BoundSessionRegistrationFetcherParam& params = maybe_params[0];
    EXPECT_EQ(params.registration_endpoint(),
              GURL("https://www.google.com/startsession2"));
    EXPECT_THAT(params.supported_algos(), ElementsAre(ECDSA_SHA256));
    EXPECT_EQ(params.challenge(), kChallenge2);
  }
}



TEST_F(BoundSessionRegistrationFetcherParamTest, MissingHeader) {
  GURL registration_request = GURL("https://www.google.com/registration");
  auto response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200").Build();
  // Note: not adding the right header, causing an empty vector to be returned.
  std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
      BoundSessionRegistrationFetcherParam::CreateFromHeaders(
          registration_request, response_headers.get());
  EXPECT_THAT(maybe_params, IsEmpty());
}

TEST_F(BoundSessionRegistrationFetcherParamTest, MissingUrl) {
  GURL registration_request = GURL();
  auto headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader(
              "Sec-Session-Google-Registration-List",
              "(ES256 RS256);path=\"startsession\";challenge=\"Y2hhbGxlbmdl\"")
          .Build();

  std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
      BoundSessionRegistrationFetcherParam::CreateFromHeaders(
          registration_request, headers.get());
  EXPECT_THAT(maybe_params, IsEmpty());
}

TEST_F(BoundSessionRegistrationFetcherParamTest, MissingAlgo) {
  GURL registration_request = GURL("https://www.google.com/registration");
  auto headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "();path=\"startsession\";challenge=\"Y2hhbGxlbmdl\"")
          .Build();

  std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
      BoundSessionRegistrationFetcherParam::CreateFromHeaders(
          registration_request, headers.get());
  EXPECT_THAT(maybe_params, IsEmpty());
}

TEST_F(BoundSessionRegistrationFetcherParamTest, AbsentRegistration) {
  GURL registration_request = GURL("https://www.google.com/registration");
  auto headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "(ES256 RS256);challenge=\"Y2hhbGxlbmdl\"")
          .Build();
  std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
      BoundSessionRegistrationFetcherParam::CreateFromHeaders(
          registration_request, headers.get());
  EXPECT_THAT(maybe_params, IsEmpty());
}

TEST_F(BoundSessionRegistrationFetcherParamTest, MissingChallenge) {
  GURL registration_request = GURL("https://www.google.com/registration");
  auto headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "(ES256 RS256);path=\"startsession\"")
          .Build();
  std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
      BoundSessionRegistrationFetcherParam::CreateFromHeaders(
          registration_request, headers.get());
  EXPECT_THAT(maybe_params, IsEmpty());
}

TEST_F(BoundSessionRegistrationFetcherParamTest, InvalidChallenge) {
  GURL registration_request = GURL("https://www.google.com/registration");
  std::vector<scoped_refptr<net::HttpResponseHeaders>> test_cases = {
      // Non UTF-8 characters.
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader(
              "Sec-Session-Google-Registration-List",
              "(ES256 RS256);path=\"startsession\";challenge=\"ab\xC0\x80\"")
          .Build(),
      // Byte sequence instead of a string.
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200")
          .AddHeader("Sec-Session-Google-Registration-List",
                     "(ES256 RS256);path=\"startsession\";challenge=:00ff:")
          .Build(),
  };

  for (size_t i = 0; i < test_cases.size(); ++i) {
    SCOPED_TRACE(i);
    std::vector<BoundSessionRegistrationFetcherParam> maybe_params =
        BoundSessionRegistrationFetcherParam::CreateFromHeaders(
            registration_request, test_cases[i].get());
    EXPECT_THAT(maybe_params, IsEmpty());
  }
}

}  // namespace

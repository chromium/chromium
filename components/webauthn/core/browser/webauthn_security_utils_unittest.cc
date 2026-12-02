// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webauthn/core/browser/webauthn_security_utils.h"

#include "base/test/scoped_feature_list.h"
#include "components/webauthn/features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace webauthn {

namespace {

TEST(WebAuthnSecurityUtilsTest, OriginAllowedToMakeWebAuthnRequests) {
  struct TestCase {
    const char* origin;
    ValidationStatus expected_status;
  } kTestCases[] = {
      {"https://example.com", ValidationStatus::kSuccess},
      {"https://foo.bar.net", ValidationStatus::kSuccess},
      {"http://localhost", ValidationStatus::kSuccess},
      {"isolated-app://"
       "aerugqztij5biqquuk3mfwpsaibuegaqcitgfchwuosuofdjabzqaaic",
       ValidationStatus::kSuccess},
      // Non-trustworthy HTTP
      {"http://example.com", ValidationStatus::kInvalidDomain},
      // IP addresses are disallowed.
      {"http://127.0.0.1", ValidationStatus::kInvalidDomain},
      {"https://127.0.0.1", ValidationStatus::kInvalidDomain},
      {"https://192.168.0.1", ValidationStatus::kInvalidDomain},
      // Invalid protocols
      {"file:///etc/passwd", ValidationStatus::kInvalidProtocol},
      {"chrome://settings", ValidationStatus::kInvalidProtocol},
      {"about:blank", ValidationStatus::kOpaqueDomain},
      // While Chrome does allow requests from Chrome extensions, this method
      // doesn't.
      {"chrome-extension://example", ValidationStatus::kInvalidProtocol},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.origin);
    EXPECT_EQ(OriginAllowedToMakeWebAuthnRequests(
                  url::Origin::Create(GURL(test_case.origin))),
              test_case.expected_status);
  }

  // Opaque origin
  EXPECT_EQ(OriginAllowedToMakeWebAuthnRequests(url::Origin()),
            ValidationStatus::kOpaqueDomain);
}

TEST(WebAuthnSecurityUtilsTest, OriginIsAllowedToClaimRelyingPartyId) {
  base::test::ScopedFeatureList feature_list(
      webauthn::features::kRejectRpIdsInsideCallersPublicSuffix);
  struct TestCase {
    const char* origin;
    const char* rp_id;
    bool expected_allowed;
  } kTestCases[] = {
      // Empty RP ID
      {"https://example.com", "", false},
      // Exact match
      {"https://example.com", "example.com", true},
      // Registrable suffix
      {"https://foo.example.com", "example.com", true},
      {"https://bar.foo.example.com", "example.com", true},
      // Not a suffix
      {"https://example.com", "google.com", false},
      {"https://notexample.com", "example.com", false},
      // Localhost
      {"http://localhost", "localhost", true},
      {"https://localhost", "localhost", true},
      {"https://localhost", "example.com", false},
      {"http://foo.localhost", "localhost", false},
      // IP addresses (not allowed to claim any RP ID)
      {"https://127.0.0.1", "127.0.0.1", false},
      // Registry controlled domains
      {"https://example.com", "com", false},
      {"https://foo.example.co.uk", "co.uk", false},
      {"https://foo.example.co.uk", "uk", false},
      // Private registry controlled domains
      {"https://foo.appspot.com", "appspot.com", false},
      // The claimed RP ID must extend beyond the caller's public suffix even
      // when the public suffix is a private-registry entry that is itself a
      // subdomain of an unrelated registrable domain.
      {"https://foo.up.railway.app", "railway.app", false},
      {"https://foo.up.railway.app", "up.railway.app", false},
      {"https://foo.up.railway.app", "foo.up.railway.app", true},
      {"https://bar.foo.up.railway.app", "foo.up.railway.app", true},
      {"https://foo.s3.amazonaws.com", "amazonaws.com", false},
      {"https://foo.s3.amazonaws.com", "foo.s3.amazonaws.com", true},
      // Disallowed origins
      {"http://example.com", "example.com", false},
      // Internal labels (disallowed by Chromium)
      {"https://login.awesomecompany", "awesomecompany", false},
      // IWAs can not claim any RP ID except via remoteDesktopClientOverride.
      {"isolated-app://"
       "aerugqztij5biqquuk3mfwpsaibuegaqcitgfchwuosuofdjabzqaaic",
       "awesomecompany", false},
      {"isolated-app://"
       "aerugqztij5biqquuk3mfwpsaibuegaqcitgfchwuosuofdjabzqaaic",
       "example.com", false},
      {"isolated-app://"
       "aerugqztij5biqquuk3mfwpsaibuegaqcitgfchwuosuofdjabzqaaic",
       "localhost", false},
      {"isolated-app://"
       "aerugqztij5biqquuk3mfwpsaibuegaqcitgfchwuosuofdjabzqaaic",
       "aerugqztij5biqquuk3mfwpsaibuegaqcitgfchwuosuofdjabzqaaic", false},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(std::string(test_case.origin) + " claiming " +
                 test_case.rp_id);
    EXPECT_EQ(OriginIsAllowedToClaimRelyingPartyId(
                  test_case.rp_id, url::Origin::Create(GURL(test_case.origin))),
              test_case.expected_allowed);
  }
}

TEST(WebAuthnSecurityUtilsTest, GetRpIdCanonicalForm) {
  struct TestCase {
    const char* rp_id;
    RpIdCanonicalForm expected_form;
  } kTestCases[] = {
      {"example.com", RpIdCanonicalForm::kCanonical},
      {"localhost", RpIdCanonicalForm::kCanonical},
      // The URL host parser keeps trailing dots.
      {"example.com.", RpIdCanonicalForm::kCanonical},
      // Punycode is the canonical form of an IDN.
      {"xn--cigea-rta9e.com", RpIdCanonicalForm::kCanonical},
      {"Example.com", RpIdCanonicalForm::kCanonicalAfterLowercasing},
      {"XN--CIGEA-RTA9E.COM", RpIdCanonicalForm::kCanonicalAfterLowercasing},
      // "cigüeña.com", whose canonical form is "xn--cigea-rta9e.com".
      {"cig\u00fce\u00f1a.com", RpIdCanonicalForm::kNonCanonical},
      // "CIGÜEÑA.com": ASCII-lowercasing doesn't change non-ASCII characters.
      {"CIG\u00dcE\u00d1A.com", RpIdCanonicalForm::kNonCanonical},
      // Percent-encoded "example.com".
      {"exa%6Dple.com", RpIdCanonicalForm::kNonCanonical},
      {"", RpIdCanonicalForm::kInvalid},
      {"example.com:443", RpIdCanonicalForm::kInvalid},
      {"[::1", RpIdCanonicalForm::kInvalid},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.rp_id);
    EXPECT_EQ(GetRpIdCanonicalForm(test_case.rp_id), test_case.expected_form);
  }
}

TEST(WebAuthnSecurityUtilsTest, GetRemoteValidationUrlRejectsNonCanonical) {
  for (bool reject_non_canonical : {false, true}) {
    SCOPED_TRACE(reject_non_canonical);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatureState(
        features::kWebAuthnRejectNonCanonicalRpIds, reject_non_canonical);

    const GURL expected_url("https://xn--cigea-rta9e.com/.well-known/webauthn");
    EXPECT_EQ(GetRemoteValidationUrl("xn--cigea-rta9e.com"), expected_url);
    EXPECT_EQ(
        GetRemoteValidationUrl("XN--CIGEA-RTA9E.COM"),
        reject_non_canonical ? std::nullopt : std::optional(expected_url));
    EXPECT_EQ(
        GetRemoteValidationUrl("cig\u00fce\u00f1a.com"),
        reject_non_canonical ? std::nullopt : std::optional(expected_url));
  }
}

}  // namespace

}  // namespace webauthn

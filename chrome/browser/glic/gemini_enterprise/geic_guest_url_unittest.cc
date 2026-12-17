// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/gemini_enterprise/geic_guest_url.h"

#include <string_view>

#include "base/check.h"
#include "base/types/expected.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace geic {
namespace {

GURL SkillsUrlForSpec(std::string_view spec) {
  base::expected<GeicGuestUrl, GuestUrlError> guest_url =
      GeicGuestUrl::FromSwitch(spec, /*allow_any_http_url=*/true);
  CHECK(guest_url.has_value()) << spec;
  return guest_url->SkillsUrl();
}

TEST(GeicGuestUrlTest, ConfigIdQuery) {
  // Extracts `configId` into `/home/cid/<configId>/r/skills`, strips
  // `configId`, `location`, `hl`, and `idp`, and preserves other query
  // parameters.
  EXPECT_EQ(
      SkillsUrlForSpec(
          "https://business.gemini.google/side-panel?"
          "configId=abc123&location=global&hl=en&mods=widget_staging_api_mod"),
      GURL("https://business.gemini.google/home/cid/abc123/r/skills?"
           "mods=widget_staging_api_mod"));
  EXPECT_EQ(
      SkillsUrlForSpec("https://vertexaisearch.cloud.google/side-panel?"
                       "configId=abc123&idp=locations%2Fglobal%2FworkforcePools"
                       "%2Fmy-pool-1%2Fproviders%2Fmy-idp"),
      GURL("https://vertexaisearch.cloud.google/home/cid/abc123/r/skills"));
}

TEST(GeicGuestUrlTest, CidInPath) {
  // Gemini at Work URLs carry the cid in the path: keep everything up to
  // `/cid/<configId>` and append `/customize/skills`.
  EXPECT_EQ(
      SkillsUrlForSpec("https://gemini.google.com/work/cid/abc123/side-panel"),
      GURL("https://gemini.google.com/work/cid/abc123/customize/skills"));
  EXPECT_EQ(
      SkillsUrlForSpec("https://gemini.google.com/work/u/1/cid/abc123"),
      GURL("https://gemini.google.com/work/u/1/cid/abc123/customize/skills"));
  EXPECT_EQ(SkillsUrlForSpec(
                "https://gemini.cloud.google/cid/abc123/side-panel?hl=en"),
            GURL("https://gemini.cloud.google/cid/abc123/customize/skills"));
  EXPECT_EQ(SkillsUrlForSpec(
                "https://gemini.cloud.google/work/us/cid/abc123/side-panel?"
                "mods=x"),
            GURL("https://gemini.cloud.google/work/us/cid/abc123/customize/"
                 "skills?mods=x"));
  // Repeated `/cid/` segments match the first `/cid/` segment.
  EXPECT_EQ(
      SkillsUrlForSpec("https://gemini.cloud.google/work/cid/first/cid/second/"
                       "side-panel"),
      GURL("https://gemini.cloud.google/work/cid/first/customize/"
           "skills"));
}

TEST(GeicGuestUrlTest, MountRootWithoutCid) {
  // Gemini at Work paths without a cid resolve to the mount root (the server
  // redirects it to the user's instance).
  EXPECT_EQ(SkillsUrlForSpec("https://gemini.google.com/work"),
            GURL("https://gemini.google.com/work"));
  EXPECT_EQ(SkillsUrlForSpec("https://gemini.google.com/work/side-panel"),
            GURL("https://gemini.google.com/work"));
  EXPECT_EQ(SkillsUrlForSpec("https://gemini.google.com/work/u/2/side-panel"),
            GURL("https://gemini.google.com/work/u/2"));
  EXPECT_EQ(SkillsUrlForSpec("https://gemini.cloud.google/side-panel"),
            GURL("https://gemini.cloud.google/"));
  EXPECT_EQ(SkillsUrlForSpec("https://gemini.cloud.google/work/side-panel"),
            GURL("https://gemini.cloud.google/work"));
  EXPECT_EQ(SkillsUrlForSpec("https://gemini.cloud.google/u/1/side-panel"),
            GURL("https://gemini.cloud.google/u/1"));
  EXPECT_EQ(SkillsUrlForSpec("https://enterprise.gemini.google.com/side-panel"),
            GURL("https://enterprise.gemini.google.com/"));
  EXPECT_EQ(
      SkillsUrlForSpec("https://enterprise.gemini.cloud.google/side-panel"),
      GURL("https://enterprise.gemini.cloud.google/"));
}

TEST(GeicGuestUrlTest, OtherUrls) {
  // Other URLs without `configId` fall back to `/r/skills`.
  EXPECT_EQ(SkillsUrlForSpec(
                "https://business.gemini.google/side-panel?location=us&hl=fr"),
            GURL("https://business.gemini.google/r/skills"));
  EXPECT_EQ(
      SkillsUrlForSpec("https://enterprise.gemini.cloud.google.com/side-panel"),
      GURL("https://enterprise.gemini.cloud.google.com/r/skills"));
}

TEST(GeicGuestUrlTest, EmptySpecReturnsUnset) {
  EXPECT_EQ(GeicGuestUrl::FromPolicy(""),
            base::unexpected(GuestUrlError::kUnset));
  EXPECT_EQ(GeicGuestUrl::FromFinch(""),
            base::unexpected(GuestUrlError::kUnset));
  EXPECT_EQ(GeicGuestUrl::FromSwitch("", /*allow_any_http_url=*/false),
            base::unexpected(GuestUrlError::kUnset));
  EXPECT_EQ(GeicGuestUrl::FromSwitch("", /*allow_any_http_url=*/true),
            base::unexpected(GuestUrlError::kUnset));
}

TEST(GeicGuestUrlTest, PolicyAcceptsOnlyProductionHosts) {
  base::expected<GeicGuestUrl, GuestUrlError> prod =
      GeicGuestUrl::FromPolicy("https://business.gemini.google/side-panel");
  ASSERT_TRUE(prod.has_value());
  EXPECT_EQ(prod->url(), GURL("https://business.gemini.google/side-panel"));
  EXPECT_EQ(prod->source(), GuestUrlSource::kPolicy);

  struct AllowedCase {
    const char* input;
    const char* expected;
  };
  const AllowedCase kAllowed[] = {
      {"https://business.gemini.google/", "https://business.gemini.google/"},
      {"https://enterprise.gemini.google.com/",
       "https://enterprise.gemini.google.com/side-panel"},
      {"https://enterprise.gemini.cloud.google/",
       "https://enterprise.gemini.cloud.google/side-panel"},
      {"https://enterprise.gemini.cloud.google.com/",
       "https://enterprise.gemini.cloud.google.com/"},
      {"https://gemini.cloud.google/", "https://gemini.cloud.google/"},
      {"https://vertexaisearch.cloud.google/",
       "https://vertexaisearch.cloud.google/"},
      {"https://vertexaisearch.cloud.google.com/",
       "https://vertexaisearch.cloud.google.com/"},
      {"https://vertexaisearch.gemini-us.google/",
       "https://vertexaisearch.gemini-us.google/"},
      {"https://ucs-widget.corp.google.com/side-panel",
       "https://ucs-widget.corp.google.com/side-panel"},
  };
  for (const AllowedCase& test_case : kAllowed) {
    base::expected<GeicGuestUrl, GuestUrlError> result =
        GeicGuestUrl::FromPolicy(test_case.input);
    ASSERT_TRUE(result.has_value()) << test_case.input;
    EXPECT_EQ(result->url(), GURL(test_case.expected)) << test_case.input;
  }

  const char* const kDisallowed[] = {
      "not a url",
      "https://evil.com/side-panel",
      "https://ucs-widget-staging.corp.google.com/",
      "https://ucs-app-autopush.corp.google.com/side-panel",
      "https://gemini-autopush.corp.google.com/work/cid/123",
      "https://gemini-staging.corp.google.com/work/cid/123",
      "https://gemini-preprod.corp.google.com/work/cid/123",
      "https://gemini-autopush.corp.cloud.google/work/cid/123",
      "https://gemini-staging.corp.cloud.google/work/cid/123",
      "https://gemini-preprod.corp.cloud.google/work/cid/123",
      "https://business-staging.gemini.google/side-panel",
      "https://gemini.google.com/",
      "https://gemini.google.com/work/cid/123",
      "https://cloud.google.com.evil.com/",
      "https://vertexaisearch.cloud.google.evil.com/",
      "https://notcloud.google/",
      "https://notgemini.google.com/",
      "https://console.cloud.google.com/home",
      "https://storage.cloud.google/",
      "https://foo.corp.google.com/",
      "https://custom-host.corp.google.com/side-panel",
      "https://sub.business.gemini.google/",
      "https://sub.gemini.google.com/",
      "https://gemini.google/",
      "http://localhost:8080/side-panel",
      "https://localhost:8443/side-panel",
      "https://localhost.corp.google.com:10443/side-panel",
  };
  for (const char* spec : kDisallowed) {
    EXPECT_EQ(GeicGuestUrl::FromPolicy(spec),
              base::unexpected(GuestUrlError::kInvalid))
        << spec;
  }
}

TEST(GeicGuestUrlTest, FinchAcceptsPreProductionHosts) {
  base::expected<GeicGuestUrl, GuestUrlError> preprod =
      GeicGuestUrl::FromFinch("https://ucs-widget-staging.corp.google.com/");
  ASSERT_TRUE(preprod.has_value());
  EXPECT_EQ(preprod->url(),
            GURL("https://ucs-widget-staging.corp.google.com/"));
  EXPECT_EQ(preprod->source(), GuestUrlSource::kFinch);

  base::expected<GeicGuestUrl, GuestUrlError> autopush =
      GeicGuestUrl::FromFinch(
          "https://ucs-app-autopush.corp.google.com/side-panel");
  ASSERT_TRUE(autopush.has_value());
  EXPECT_EQ(autopush->url(),
            GURL("https://ucs-app-autopush.corp.google.com/side-panel"));

  base::expected<GeicGuestUrl, GuestUrlError> prod =
      GeicGuestUrl::FromFinch("https://business.gemini.google/side-panel");
  ASSERT_TRUE(prod.has_value());
  EXPECT_EQ(prod->source(), GuestUrlSource::kFinch);

  const char* const kDisallowed[] = {
      "https://evil.com/side-panel",
      "https://gemini.google.com/work/cid/123",
      "https://foo.corp.google.com/side-panel",
      "https://custom-host.corp.google.com/side-panel",
      "https://a.business-staging.gemini.google/side-panel",
      "http://business-staging.gemini.google/side-panel",
      "https://user:pass@business-staging.gemini.google/side-panel",
      "https://localhost.corp.google.com:10443/side-panel",
  };
  for (const char* spec : kDisallowed) {
    EXPECT_EQ(GeicGuestUrl::FromFinch(spec),
              base::unexpected(GuestUrlError::kInvalid))
        << spec;
  }
}

TEST(GeicGuestUrlTest, RejectsEmbeddedCredentialsAndInsecureSchemes) {
  const char* const kWithCreds[] = {
      "https://user:pw@business.gemini.google/",
      "https://user@business.gemini.google/side-panel",
      "https://:pass@business.gemini.google/side-panel",
  };
  for (const char* spec : kWithCreds) {
    EXPECT_EQ(GeicGuestUrl::FromPolicy(spec),
              base::unexpected(GuestUrlError::kInvalid))
        << spec;
    EXPECT_EQ(GeicGuestUrl::FromFinch(spec),
              base::unexpected(GuestUrlError::kInvalid))
        << spec;
    EXPECT_EQ(GeicGuestUrl::FromSwitch(spec, /*allow_any_http_url=*/false),
              base::unexpected(GuestUrlError::kInvalid))
        << spec;
    EXPECT_EQ(GeicGuestUrl::FromSwitch(spec, /*allow_any_http_url=*/true),
              base::unexpected(GuestUrlError::kInvalid))
        << spec;
  }

  constexpr char kHttp[] = "http://business.gemini.google/side-panel";
  EXPECT_EQ(GeicGuestUrl::FromPolicy(kHttp),
            base::unexpected(GuestUrlError::kInvalid));
  EXPECT_EQ(GeicGuestUrl::FromFinch(kHttp),
            base::unexpected(GuestUrlError::kInvalid));
  EXPECT_EQ(GeicGuestUrl::FromSwitch(kHttp, /*allow_any_http_url=*/false),
            base::unexpected(GuestUrlError::kInvalid));
}

TEST(GeicGuestUrlTest, SwitchAllowAnyHttpUrl) {
  const char* const kNonAllowlisted[] = {
      "http://localhost:8001/",
      "http://127.0.0.1:8080/side-panel",
      "https://localhost:8443/side-panel",
      "https://localhost.corp.google.com:10443/side-panel",
      "https://custom-dev-host.internal:8443/side-panel",
  };
  for (const char* spec : kNonAllowlisted) {
    EXPECT_EQ(GeicGuestUrl::FromSwitch(spec, /*allow_any_http_url=*/false),
              base::unexpected(GuestUrlError::kInvalid))
        << spec;
  }

  base::expected<GeicGuestUrl, GuestUrlError> local =
      GeicGuestUrl::FromSwitch("http://localhost:8001/",
                               /*allow_any_http_url=*/true);
  ASSERT_TRUE(local.has_value());
  EXPECT_EQ(local->url(), GURL("http://localhost:8001/"));
  EXPECT_EQ(local->source(), GuestUrlSource::kSwitch);

  base::expected<GeicGuestUrl, GuestUrlError> prod =
      GeicGuestUrl::FromSwitch("https://business.gemini.google/side-panel",
                               /*allow_any_http_url=*/false);
  ASSERT_TRUE(prod.has_value());
  EXPECT_EQ(prod->url(), GURL("https://business.gemini.google/side-panel"));
  EXPECT_EQ(prod->source(), GuestUrlSource::kSwitch);

  base::expected<GeicGuestUrl, GuestUrlError> preprod =
      GeicGuestUrl::FromSwitch("https://ucs-widget-staging.corp.google.com/",
                               /*allow_any_http_url=*/false);
  ASSERT_TRUE(preprod.has_value());
  EXPECT_EQ(preprod->source(), GuestUrlSource::kSwitch);

  base::expected<GeicGuestUrl, GuestUrlError> staging =
      GeicGuestUrl::FromSwitch(
          "https://business-staging.gemini.google/side-panel",
          /*allow_any_http_url=*/false);
  ASSERT_TRUE(staging.has_value());
  EXPECT_EQ(staging->url(),
            GURL("https://business-staging.gemini.google/side-panel"));
  EXPECT_EQ(staging->source(), GuestUrlSource::kSwitch);

  EXPECT_EQ(GeicGuestUrl::FromSwitch("not a url", /*allow_any_http_url=*/true),
            base::unexpected(GuestUrlError::kInvalid));
  EXPECT_EQ(GeicGuestUrl::FromSwitch("ftp://localhost:8001/",
                                     /*allow_any_http_url=*/true),
            base::unexpected(GuestUrlError::kInvalid));
  EXPECT_EQ(GeicGuestUrl::FromSwitch("http://user:pw@localhost:8001/",
                                     /*allow_any_http_url=*/true),
            base::unexpected(GuestUrlError::kInvalid));
}

// The key drops `hl` and `idp`, and keeps params that may identify the
// instance. More cases are in glic_provider_latch_unittest.cc, through
// `GlicProviderSpec::GetGuestUrlKey()`.
TEST(GeicGuestUrlTest, GetGuestUrlKey) {
  base::expected<GeicGuestUrl, GuestUrlError> guest_url =
      GeicGuestUrl::FromPolicy(
          "https://business.gemini.google/side-panel?configId=abc&hl=en");
  ASSERT_TRUE(guest_url.has_value());
  EXPECT_EQ(guest_url->GetGuestUrlKey(),
            "https://business.gemini.google/side-panel?configId=abc");

  guest_url =
      GeicGuestUrl::FromPolicy("https://business.gemini.google/side-panel");
  ASSERT_TRUE(guest_url.has_value());
  EXPECT_EQ(guest_url->GetGuestUrlKey(),
            "https://business.gemini.google/side-panel");
}

// `jsmode` only picks the web app's JS build, so changing it keeps the key.
// Other params like `mods` are kept since they may pick the GE backend.
TEST(GeicGuestUrlTest, GetGuestUrlKeyIgnoresJsMode) {
  base::expected<GeicGuestUrl, GuestUrlError> guest_url =
      GeicGuestUrl::FromFinch(
          "https://ucs-widget-autopush.corp.google.com/side-panel?configId=abc&"
          "location=global&mods=widget_staging_api_mod&jsmode=o");
  ASSERT_TRUE(guest_url.has_value());
  EXPECT_EQ(guest_url->GetGuestUrlKey(),
            "https://ucs-widget-autopush.corp.google.com/side-panel?"
            "configId=abc&location=global&mods=widget_staging_api_mod");

  guest_url = GeicGuestUrl::FromPolicy(
      "https://business.gemini.google/side-panel?jsmode=du");
  ASSERT_TRUE(guest_url.has_value());
  EXPECT_EQ(guest_url->GetGuestUrlKey(),
            "https://business.gemini.google/side-panel");
}

TEST(GeicGuestUrlTest, CanonicalizesHomeCidAndDerivesSkillsUrl) {
  base::expected<GeicGuestUrl, GuestUrlError> url =
      GeicGuestUrl::FromPolicy("https://business.gemini.google/home/cid/123");
  ASSERT_TRUE(url.has_value());
  EXPECT_EQ(url->url(),
            GURL("https://business.gemini.google/side-panel?configId=123"));
  EXPECT_EQ(url->SkillsUrl(),
            GURL("https://business.gemini.google/home/cid/123/r/skills"));

  base::expected<GeicGuestUrl, GuestUrlError> regional =
      GeicGuestUrl::FromPolicy(
          "https://vertexaisearch.cloud.google/us/home/cid/123");
  ASSERT_TRUE(regional.has_value());
  EXPECT_EQ(regional->url(),
            GURL("https://vertexaisearch.cloud.google/side-panel?"
                 "configId=123&location=us"));
  EXPECT_EQ(regional->SkillsUrl(),
            GURL("https://vertexaisearch.cloud.google/home/cid/123/r/skills"));

  struct CanonicalizationCase {
    const char* input;
    const char* expected;
  };
  const CanonicalizationCase kCases[] = {
      {"https://business.gemini.google/home/cid/abc123/",
       "https://business.gemini.google/side-panel?configId=abc123"},
      {"https://business.gemini.google/home/cid/abc?foo=bar",
       "https://business.gemini.google/side-panel?foo=bar&configId=abc"},
      {"https://business.gemini.google/home/cid/abc?configId=other",
       "https://business.gemini.google/side-panel?configId=abc"},
      {"https://business.gemini.google/home/cid/abc&foo=bar",
       "https://business.gemini.google/side-panel?configId=abc%26foo%3Dbar"},
      {"https://business.gemini.google/home/cid/abc#section",
       "https://business.gemini.google/side-panel?configId=abc#section"},
      {"https://vertexaisearch.cloud.google/eu/home/cid/abc123/",
       "https://vertexaisearch.cloud.google/side-panel?"
       "configId=abc123&location=eu"},
      {"https://vertexaisearch.cloud.google/eu/home/cid/abc?foo=bar",
       "https://vertexaisearch.cloud.google/side-panel?"
       "foo=bar&configId=abc&location=eu"},
      {"https://vertexaisearch.cloud.google/eu/home/cid/abc#section",
       "https://vertexaisearch.cloud.google/side-panel?"
       "configId=abc&location=eu#section"},
  };
  for (const CanonicalizationCase& test_case : kCases) {
    base::expected<GeicGuestUrl, GuestUrlError> canonical =
        GeicGuestUrl::FromPolicy(test_case.input);
    ASSERT_TRUE(canonical.has_value()) << test_case.input;
    EXPECT_EQ(canonical->url(), GURL(test_case.expected)) << test_case.input;
  }
}

TEST(GeicGuestUrlTest, LeavesNonHomeCidPathsAlone) {
  const char* const kUnchanged[] = {
      "https://business.gemini.google/side-panel?configId=abc",
      "https://business.gemini.google/home/cid/",
      "https://business.gemini.google/home/other/abc",
      "https://vertexaisearch.cloud.google/us/home/cid/",
      "https://vertexaisearch.cloud.google/us/home/other/abc",
      "https://vertexaisearch.cloud.google/a/b/home/cid/abc",
  };
  for (const char* spec : kUnchanged) {
    base::expected<GeicGuestUrl, GuestUrlError> result =
        GeicGuestUrl::FromPolicy(spec);
    ASSERT_TRUE(result.has_value()) << spec;
    EXPECT_EQ(result->url(), GURL(spec)) << spec;
  }
}

TEST(GeicGuestUrlTest, UnwrapsWorkforceAuthPortalUrls) {
  base::expected<GeicGuestUrl, GuestUrlError> prod_portal =
      GeicGuestUrl::FromPolicy(
          "https://auth.cloud.google/signin/locations/global/workforcePools/"
          "my-pool-1/providers/my-idp?continueUrl=https%3A%2F%2F"
          "vertexaisearch.cloud.google%2Fhome%2Fcid%2F12345");
  ASSERT_TRUE(prod_portal.has_value());
  EXPECT_EQ(prod_portal->url(),
            GURL("https://vertexaisearch.cloud.google/side-panel?configId=12345"
                 "&idp=locations%2Fglobal%2FworkforcePools%2Fmy-pool-1%2F"
                 "providers%2Fmy-idp"));
  EXPECT_EQ(
      prod_portal->SkillsUrl(),
      GURL("https://vertexaisearch.cloud.google/home/cid/12345/r/skills"));

  struct PortalCase {
    const char* input;
    const char* expected;
  };
  const PortalCase kPortalCases[] = {
      {"https://auth.cloud.google/signin/locations/global/workforcePools/"
       "my-pool-1/providers/my-idp?continueUrl=https%3A%2F%2F"
       "vertexaisearch.cloud.google%2Fus%2Fhome%2Fcid%2F12345",
       "https://vertexaisearch.cloud.google/side-panel?configId=12345&"
       "location=us&idp=locations%2Fglobal%2FworkforcePools%2Fmy-pool-1%2F"
       "providers%2Fmy-idp"},
      {"https://auth.cloud.google/signin/?continueUrl=https%3A%2F%2F"
       "vertexaisearch.cloud.google%2Fhome%2Fcid%2F12345%3Fidp%3Dstale-idp",
       "https://vertexaisearch.cloud.google/side-panel?configId=12345"},
      {"https://auth.business.gemini.google/signin/locations/global/"
       "workforcePools/biz-pool/providers/biz-idp/?continueUrl=https%3A%2F%2F"
       "business.gemini.google%2Fhome%2Fcid%2F12345",
       "https://business.gemini.google/side-panel?configId=12345&"
       "idp=locations%2Fglobal%2FworkforcePools%2Fbiz-pool%2Fproviders%2F"
       "biz-idp"},
      {"https://auth.gemini-us.google/signin/locations/global/workforcePools/"
       "il5-pool/providers/il5-idp?continueUrl=https%3A%2F%2F"
       "vertexaisearch.gemini-us.google%2Fhome%2Fcid%2F12345",
       "https://vertexaisearch.gemini-us.google/side-panel?configId=12345&"
       "idp=locations%2Fglobal%2FworkforcePools%2Fil5-pool%2Fproviders%2F"
       "il5-idp"},
      {"https://auth.cloud.google/signin/locations/global/workforcePools/"
       "my-pool-1/providers/new-idp?continueUrl=https%3A%2F%2F"
       "vertexaisearch.cloud.google%2Fside-panel%3FconfigId%3D123%26"
       "idp%3Dold-idp",
       "https://vertexaisearch.cloud.google/side-panel?configId=123&"
       "idp=locations%2Fglobal%2FworkforcePools%2Fmy-pool-1%2Fproviders%2F"
       "new-idp"},
      {"https://auth.cloud.google/signin/locations/global/workforcePools/"
       "my-pool-1/providers/my-idp?continueUrl=https%3A%2F%2F"
       "enterprise.gemini.cloud.google%2Fcid%2F12345",
       "https://enterprise.gemini.cloud.google/cid/12345/side-panel?"
       "idp=locations%2Fglobal%2FworkforcePools%2Fmy-pool-1%2Fproviders%2F"
       "my-idp"},
      {"https://auth.cloud.google/signin/locations/global/workforcePools/"
       "my-pool-1/providers/my-idp?continueUrl=https%3A%2F%2F"
       "enterprise.gemini.cloud.google%2Fhome%2Fcid%2F12345",
       "https://enterprise.gemini.cloud.google/side-panel?configId=12345&"
       "idp=locations%2Fglobal%2FworkforcePools%2Fmy-pool-1%2Fproviders%2F"
       "my-idp"},
  };
  for (const PortalCase& test_case : kPortalCases) {
    base::expected<GeicGuestUrl, GuestUrlError> unwrapped =
        GeicGuestUrl::FromPolicy(test_case.input);
    ASSERT_TRUE(unwrapped.has_value()) << test_case.input;
    EXPECT_EQ(unwrapped->url(), GURL(test_case.expected)) << test_case.input;
  }

  constexpr char kPreProdPortal[] =
      "https://auth-autopush.corp.cloud.google/signin/locations/global/"
      "workforcePools/my-pool-1/providers/my-idp?continueUrl=https%3A%2F%2F"
      "ucs-app-autopush.corp.cloud.google%2Fhome%2Fcid%2F12345";
  constexpr char kExpectedPreProdUrl[] =
      "https://ucs-app-autopush.corp.cloud.google/side-panel?"
      "configId=12345&idp=locations%2Fglobal%2FworkforcePools%2F"
      "my-pool-1%2Fproviders%2Fmy-idp";
  EXPECT_EQ(GeicGuestUrl::FromPolicy(kPreProdPortal),
            base::unexpected(GuestUrlError::kInvalid));

  base::expected<GeicGuestUrl, GuestUrlError> finch_portal =
      GeicGuestUrl::FromFinch(kPreProdPortal);
  ASSERT_TRUE(finch_portal.has_value());
  EXPECT_EQ(finch_portal->url(), GURL(kExpectedPreProdUrl));

  base::expected<GeicGuestUrl, GuestUrlError> switch_portal =
      GeicGuestUrl::FromSwitch(kPreProdPortal, /*allow_any_http_url=*/false);
  ASSERT_TRUE(switch_portal.has_value());
  EXPECT_EQ(switch_portal->url(), GURL(kExpectedPreProdUrl));
}

TEST(GeicGuestUrlTest,
     EnterpriseAndPreProdCidUrlsCanonicalizeAndDeriveSkillsUrl) {
  // Prod 1P: enterprise.gemini.google.com/cid/<cid>.
  base::expected<GeicGuestUrl, GuestUrlError> prod_1p =
      GeicGuestUrl::FromPolicy(
          "https://enterprise.gemini.google.com/cid/cfg-1?hl=en");
  ASSERT_TRUE(prod_1p.has_value());
  EXPECT_EQ(prod_1p->url(),
            GURL("https://enterprise.gemini.google.com/cid/cfg-1/side-panel?"
                 "hl=en"));
  EXPECT_EQ(prod_1p->SkillsUrl(),
            GURL("https://enterprise.gemini.google.com/cid/cfg-1/customize/"
                 "skills"));

  // Legacy /home/cid/<cid> on enterprise.gemini.google.com is preserved.
  base::expected<GeicGuestUrl, GuestUrlError> legacy_1p =
      GeicGuestUrl::FromPolicy(
          "https://enterprise.gemini.google.com/home/cid/cfg-1");
  ASSERT_TRUE(legacy_1p.has_value());
  EXPECT_EQ(
      legacy_1p->url(),
      GURL("https://enterprise.gemini.google.com/side-panel?configId=cfg-1"));
  EXPECT_EQ(
      legacy_1p->SkillsUrl(),
      GURL("https://enterprise.gemini.google.com/home/cid/cfg-1/r/skills"));

  // Prod 3P (BYOID): unwrapped from auth.cloud.google, rewritten to
  // /cid/<cid>/side-panel with ?idp=<provider>.
  base::expected<GeicGuestUrl, GuestUrlError> prod_3p =
      GeicGuestUrl::FromPolicy(
          "https://auth.cloud.google/signin/locations/global/workforcePools/"
          "my-pool/providers/my-idp?continueUrl=https%3A%2F%2F"
          "enterprise.gemini.cloud.google%2Fcid%2Fcfg-1");
  ASSERT_TRUE(prod_3p.has_value());
  EXPECT_EQ(
      prod_3p->url(),
      GURL("https://enterprise.gemini.cloud.google/cid/cfg-1/side-panel?"
           "idp=locations%2Fglobal%2FworkforcePools%2Fmy-pool%2Fproviders%2F"
           "my-idp"));
  EXPECT_EQ(prod_3p->SkillsUrl(),
            GURL("https://enterprise.gemini.cloud.google/cid/cfg-1/customize/"
                 "skills"));

  // Pre-prod 1P and 3P (autopush, staging, preprod) are rejected by Policy
  // and accepted by Finch and Switch.
  struct PreProdCase {
    const char* input;
    const char* expected_url;
    const char* expected_skills_url;
  };
  const PreProdCase kPreProdCases[] = {
      {"https://gemini-autopush.corp.google.com/work/cid/cfg-1",
       "https://gemini-autopush.corp.google.com/work/cid/cfg-1/side-panel",
       "https://gemini-autopush.corp.google.com/work/cid/cfg-1/customize/"
       "skills"},
      {"https://gemini-staging.corp.google.com/work/cid/cfg-1?"
       "hl=en_US&apiEnv=staging",
       "https://gemini-staging.corp.google.com/work/cid/cfg-1/side-panel?"
       "hl=en_US&apiEnv=staging",
       "https://gemini-staging.corp.google.com/work/cid/cfg-1/customize/"
       "skills?apiEnv=staging"},
      {"https://gemini-preprod.corp.google.com/work/cid/cfg-1",
       "https://gemini-preprod.corp.google.com/work/cid/cfg-1/side-panel",
       "https://gemini-preprod.corp.google.com/work/cid/cfg-1/customize/"
       "skills"},
      {"https://auth-autopush.corp.cloud.google/signin/locations/global/"
       "workforcePools/my-pool/providers/my-idp?continueUrl=https%3A%2F%2F"
       "gemini-autopush.corp.cloud.google%2Fwork%2Fcid%2Fcfg-1",
       "https://gemini-autopush.corp.cloud.google/work/cid/cfg-1/side-panel?"
       "idp=locations%2Fglobal%2FworkforcePools%2Fmy-pool%2Fproviders%2F"
       "my-idp",
       "https://gemini-autopush.corp.cloud.google/work/cid/cfg-1/customize/"
       "skills"},
      {"https://auth-staging.corp.cloud.google/signin/locations/global/"
       "workforcePools/my-pool/providers/my-idp?continueUrl=https%3A%2F%2F"
       "gemini-staging.corp.cloud.google%2Fwork%2Fcid%2Fcfg-1",
       "https://gemini-staging.corp.cloud.google/work/cid/cfg-1/side-panel?"
       "idp=locations%2Fglobal%2FworkforcePools%2Fmy-pool%2Fproviders%2F"
       "my-idp",
       "https://gemini-staging.corp.cloud.google/work/cid/cfg-1/customize/"
       "skills"},
      {"https://auth-staging.corp.cloud.google/signin/locations/global/"
       "workforcePools/my-pool/providers/my-idp?continueUrl=https%3A%2F%2F"
       "gemini-preprod.corp.cloud.google%2Fwork%2Fcid%2Fcfg-1",
       "https://gemini-preprod.corp.cloud.google/work/cid/cfg-1/side-panel?"
       "idp=locations%2Fglobal%2FworkforcePools%2Fmy-pool%2Fproviders%2F"
       "my-idp",
       "https://gemini-preprod.corp.cloud.google/work/cid/cfg-1/customize/"
       "skills"},
  };
  for (const PreProdCase& test_case : kPreProdCases) {
    EXPECT_EQ(GeicGuestUrl::FromPolicy(test_case.input),
              base::unexpected(GuestUrlError::kInvalid))
        << test_case.input;

    base::expected<GeicGuestUrl, GuestUrlError> finch =
        GeicGuestUrl::FromFinch(test_case.input);
    ASSERT_TRUE(finch.has_value()) << test_case.input;
    EXPECT_EQ(finch->url(), GURL(test_case.expected_url)) << test_case.input;
    EXPECT_EQ(finch->SkillsUrl(), GURL(test_case.expected_skills_url))
        << test_case.input;

    base::expected<GeicGuestUrl, GuestUrlError> from_switch =
        GeicGuestUrl::FromSwitch(test_case.input, /*allow_any_http_url=*/false);
    ASSERT_TRUE(from_switch.has_value()) << test_case.input;
    EXPECT_EQ(from_switch->url(), GURL(test_case.expected_url))
        << test_case.input;
  }
}

TEST(GeicGuestUrlTest, Equality) {
  constexpr char kSpec[] = "https://business.gemini.google/side-panel";
  base::expected<GeicGuestUrl, GuestUrlError> policy =
      GeicGuestUrl::FromPolicy(kSpec);
  base::expected<GeicGuestUrl, GuestUrlError> finch =
      GeicGuestUrl::FromFinch(kSpec);
  ASSERT_TRUE(policy.has_value());
  ASSERT_TRUE(finch.has_value());

  GeicGuestUrl copy = *policy;
  EXPECT_EQ(copy, *policy);
  EXPECT_EQ(*policy, *GeicGuestUrl::FromPolicy(kSpec));
  // Same URL from a different source compares unequal.
  EXPECT_EQ(policy->url(), finch->url());
  EXPECT_NE(*policy, *finch);
}

TEST(GeicGuestUrlTest, CanonicalizeGuestUrlRewritesStandaloneLandingPaths) {
  struct Case {
    const char* input;
    const char* expected;
  };
  const Case kCases[] = {
      // Classic UCS paths.
      {"https://business.gemini.google/home/cid/abc123?csesidx=7&mods=",
       "https://business.gemini.google/side-panel?"
       "csesidx=7&mods=&configId=abc123"},
      {"https://business.gemini.google/eu/home/cid/abc123/?csesidx=7",
       "https://business.gemini.google/side-panel?"
       "csesidx=7&configId=abc123&location=eu"},
      // Sobi / Gemini Enterprise UI paths.
      {"https://business.gemini.google/work/cid/abc123?"
       "csesidx=7&mods=&apiEnv=prod",
       "https://business.gemini.google/work/cid/abc123/side-panel?"
       "csesidx=7&mods=&apiEnv=prod"},
      {"https://business.gemini.google/work/eu/cid/abc123/?csesidx=1",
       "https://business.gemini.google/work/eu/cid/abc123/"
       "side-panel?csesidx=1"},
      {"https://business.gemini.google/work/u/1/cid/abc123",
       "https://business.gemini.google/work/u/1/cid/abc123/side-panel"},
      {"https://business.gemini.google/work/u/1/us/cid/abc123/#frag",
       "https://business.gemini.google/work/u/1/us/cid/abc123/side-panel#frag"},
      {"https://business.gemini.google/gemini-enterprise/cid/abc123",
       "https://business.gemini.google/gemini-enterprise/cid/abc123/"
       "side-panel"},
      {"https://gemini.cloud.google/cid/abc123",
       "https://gemini.cloud.google/cid/abc123/side-panel"},
      {"https://gemini.cloud.google/u/1/cid/abc123/",
       "https://gemini.cloud.google/u/1/cid/abc123/side-panel"},
      {"https://gemini.cloud.google/us/cid/abc123",
       "https://gemini.cloud.google/us/cid/abc123/side-panel"},
      {"https://enterprise.gemini.google.com/cid/abc123",
       "https://enterprise.gemini.google.com/cid/abc123/side-panel"},
      {"https://enterprise.gemini.google.com/cid/abc123/",
       "https://enterprise.gemini.google.com/cid/abc123/side-panel"},
      {"https://enterprise.gemini.google.com/cid/abc123/side-panel/",
       "https://enterprise.gemini.google.com/cid/abc123/side-panel"},
      {"https://enterprise.gemini.google.com/side-panel/",
       "https://enterprise.gemini.google.com/side-panel"},
      {"https://enterprise.gemini.cloud.google/cid/abc123/side-panel/",
       "https://enterprise.gemini.cloud.google/cid/abc123/side-panel"},
      {"https://business.gemini.google/work/cid/abc123/side-panel/?hl=en",
       "https://business.gemini.google/work/cid/abc123/side-panel?hl=en"},
      {"https://business.gemini.google/side-panel/?configId=abc123",
       "https://business.gemini.google/side-panel?configId=abc123"},
      // Bare mount roots on identity-routed enterprise hosts.
      {"https://enterprise.gemini.google.com",
       "https://enterprise.gemini.google.com/side-panel"},
      {"https://enterprise.gemini.google.com/",
       "https://enterprise.gemini.google.com/side-panel"},
      {"https://enterprise.gemini.google.com/u/1",
       "https://enterprise.gemini.google.com/u/1/side-panel"},
      {"https://enterprise.gemini.google.com/u/1/?hl=en",
       "https://enterprise.gemini.google.com/u/1/side-panel?hl=en"},
      {"https://enterprise.gemini.google.com/work",
       "https://enterprise.gemini.google.com/work/side-panel"},
      {"https://enterprise.gemini.google.com/work/",
       "https://enterprise.gemini.google.com/work/side-panel"},
      {"https://enterprise.gemini.google.com/work/u/2/",
       "https://enterprise.gemini.google.com/work/u/2/side-panel"},
      {"https://enterprise.gemini.cloud.google/",
       "https://enterprise.gemini.cloud.google/side-panel"},
      {"https://enterprise.gemini.cloud.google/?idp=my-idp#frag",
       "https://enterprise.gemini.cloud.google/side-panel?idp=my-idp#frag"},
      {"https://enterprise-autopush.gemini.google.com/",
       "https://enterprise-autopush.gemini.google.com/side-panel"},
      {"https://gemini.cloud.google/work",
       "https://gemini.cloud.google/work/side-panel"},
      {"https://gemini.cloud.google/work/",
       "https://gemini.cloud.google/work/side-panel"},
      {"https://gemini.cloud.google/work/u/1/",
       "https://gemini.cloud.google/work/u/1/side-panel"},
      {"https://gemini.google.com/work",
       "https://gemini.google.com/work/side-panel"},
      {"https://gemini-autopush.corp.google.com/work",
       "https://gemini-autopush.corp.google.com/work/side-panel"},
      {"https://gemini-autopush.corp.cloud.google/work/?hl=en",
       "https://gemini-autopush.corp.cloud.google/work/side-panel?hl=en"},
      {"https://enterprise.gemini.google.com/us/cid/abc123/",
       "https://enterprise.gemini.google.com/us/cid/abc123/side-panel"},
      {"https://enterprise.gemini.cloud.google/cid/abc123",
       "https://enterprise.gemini.cloud.google/cid/abc123/side-panel"},
      {"https://gemini-autopush.corp.google.com/work/cid/abc123",
       "https://gemini-autopush.corp.google.com/work/cid/abc123/side-panel"},
      {"https://gemini-staging.corp.google.com/work/cid/abc123?hl=en&"
       "apiEnv=staging",
       "https://gemini-staging.corp.google.com/work/cid/abc123/side-panel?"
       "hl=en&apiEnv=staging"},
      {"https://gemini-preprod.corp.cloud.google/work/cid/abc123/",
       "https://gemini-preprod.corp.cloud.google/work/cid/abc123/side-panel"},
  };
  for (const Case& test_case : kCases) {
    EXPECT_EQ(CanonicalizeGuestUrl(GURL(test_case.input)),
              GURL(test_case.expected))
        << test_case.input;
  }
}

TEST(GeicGuestUrlTest,
     CanonicalizeGuestUrlLeavesSubpathsAndCanonicalUrlsAlone) {
  EXPECT_EQ(CanonicalizeGuestUrl(GURL("not a url")), GURL());

  const char* const kUnchanged[] = {
      "https://business.gemini.google/",
      "https://business.gemini.google/admin/",
      "https://business.gemini.google/side-panel?configId=abc123&hl=en",
      "https://business.gemini.google/home/cid/abc123/r/skills",
      "https://business.gemini.google/eu/home/cid/abc123/r/agent/ag1/session/-",
      "https://business.gemini.google/home/cid/abc123//",
      "https://business.gemini.google/work/cid/abc123/side-panel",
      "https://business.gemini.google/work/cid/abc123/customize/skills",
      "https://business.gemini.google/work/cid/abc123/sessions/s1",
      "https://business.gemini.google/work/cid/",
      "https://business.gemini.google/a/b/cid/abc123",
      "https://business.gemini.google/a/b/home/cid/abc123",
      "https://enterprise.gemini.google.com/side-panel",
      "https://enterprise.gemini.google.com/cid/abc123/side-panel",
      "https://enterprise.gemini.google.com/cid/abc123/side-panel//",
      "https://enterprise.gemini.google.com/admin/",
      "https://enterprise.gemini.cloud.google.com/",
      "https://enterprise-a.b.gemini.google.com/",
      "https://business.gemini.google/foo-side-panel/",
      // Consumer Gemini bare roots and unrelated subpaths must not be
      // rewritten.
      "https://gemini.cloud.google/",
      "https://gemini.cloud.google/u/1",
      "https://gemini.google.com/",
      "https://gemini.google.com/u/1",
      "https://gemini-autopush.corp.google.com/",
      "https://gemini-autopush.corp.cloud.google/",
      "https://ucs-widget.corp.google.com/",
      "https://ucs-widget.corp.google.com/work",
  };
  for (const char* spec : kUnchanged) {
    EXPECT_EQ(CanonicalizeGuestUrl(GURL(spec)), GURL(spec)) << spec;
  }
}

TEST(GeicGuestUrlTest, GetClientTypeClassicUrls) {
  static_assert(static_cast<int>(GeicGuestClientType::kUnspecified) == 0);
  static_assert(static_cast<int>(GeicGuestClientType::kClassic) == 1);
  static_assert(static_cast<int>(GeicGuestClientType::kGeminiAgent) == 2);
  static_assert(static_cast<int>(GeicGuestClientType::kUnrecognized) == 3);

  struct ClassicCase {
    const char* spec;
    bool use_finch = false;
  };
  const ClassicCase kCases[] = {
      {"https://business.gemini.google/side-panel"},
      {"https://business.gemini.google/side-panel/"},
      {"https://business.gemini.google/side-panel?"
       "configId=abc123&location=global&hl=en"},
      {"https://enterprise.gemini.cloud.google.com/side-panel"},
      {"https://ucs-widget.corp.google.com/side-panel?configId=test&hl=en"},
      {"https://ucs-widget.corp.google.com/side-panel#section"},
      // Canonicalized from `/home/cid/<cid>` and `/<location>/home/cid/<cid>`.
      {"https://business.gemini.google/home/cid/123"},
      {"https://vertexaisearch.cloud.google/us/home/cid/123"},
      {"https://auth.cloud.google/signin/locations/global/workforcePools/"
       "my-pool-1/providers/my-idp?continueUrl=https%3A%2F%2F"
       "vertexaisearch.cloud.google%2Fhome%2Fcid%2F12345"},
      {"https://ucs-app-autopush.corp.google.com/side-panel",
       /*use_finch=*/true},
  };
  for (const ClassicCase& test_case : kCases) {
    base::expected<GeicGuestUrl, GuestUrlError> guest_url =
        test_case.use_finch ? GeicGuestUrl::FromFinch(test_case.spec)
                            : GeicGuestUrl::FromPolicy(test_case.spec);
    ASSERT_TRUE(guest_url.has_value()) << test_case.spec;
    EXPECT_NE(guest_url->GetClientType(), GeicGuestClientType::kUnspecified)
        << test_case.spec;
    EXPECT_EQ(guest_url->GetClientType(), GeicGuestClientType::kClassic)
        << test_case.spec;
  }
}

TEST(GeicGuestUrlTest, GetClientTypeGeminiAgentCidUrls) {
  const char* const kPolicyUrls[] = {
      ("https://business.gemini.google/gemini-enterprise/cid/abc123/"
       "side-panel"),
      ("https://business.gemini.google/gemini-enterprise/cid/abc123/"
       "side-panel/"),
      ("https://business.gemini.google/gemini-enterprise/eu/cid/"
       "abc-123/side-panel?hl=en"),
      "https://gemini.cloud.google/work/cid/abc123/side-panel",
      "https://gemini.cloud.google/work/cid/abc123/side-panel/",
      "https://gemini.cloud.google/work/us/cid/abc123/side-panel?mods=x",
      "https://gemini.cloud.google/work/u/1/cid/abc123/side-panel",
      "https://gemini.cloud.google/cid/abc123/side-panel?hl=en",
      // Canonicalized from standalone Gemini Agent landing paths.
      "https://gemini.cloud.google/cid/abc123",
      "https://business.gemini.google/gemini-enterprise/cid/abc123/",
      "https://gemini.cloud.google/work/u/1/us/cid/abc123",
  };
  for (const char* spec : kPolicyUrls) {
    base::expected<GeicGuestUrl, GuestUrlError> guest_url =
        GeicGuestUrl::FromPolicy(spec);
    ASSERT_TRUE(guest_url.has_value()) << spec;
    EXPECT_NE(guest_url->GetClientType(), GeicGuestClientType::kUnspecified)
        << spec;
    EXPECT_EQ(guest_url->GetClientType(), GeicGuestClientType::kGeminiAgent)
        << spec;
  }

  base::expected<GeicGuestUrl, GuestUrlError> finch_url =
      GeicGuestUrl::FromFinch(
          "https://ucs-widget-autopush.corp.google.com/work/cid/abc123/"
          "side-panel");
  ASSERT_TRUE(finch_url.has_value());
  EXPECT_EQ(finch_url->GetClientType(), GeicGuestClientType::kGeminiAgent);

  base::expected<GeicGuestUrl, GuestUrlError> finch_trailing_slash =
      GeicGuestUrl::FromFinch(
          "https://ucs-widget-autopush.corp.google.com/work/cid/abc123/"
          "side-panel/");
  ASSERT_TRUE(finch_trailing_slash.has_value());
  EXPECT_EQ(finch_trailing_slash->GetClientType(),
            GeicGuestClientType::kGeminiAgent);

  base::expected<GeicGuestUrl, GuestUrlError> switch_url =
      GeicGuestUrl::FromSwitch(
          "https://gemini.google.com/work/cid/abc123/side-panel",
          /*allow_any_http_url=*/true);
  ASSERT_TRUE(switch_url.has_value());
  EXPECT_EQ(switch_url->GetClientType(), GeicGuestClientType::kGeminiAgent);
}

TEST(GeicGuestUrlTest, GetClientTypeGeminiAgentMountUrlsWithoutCid) {
  const char* const kPolicyUrls[] = {
      "https://gemini.cloud.google/work/u/0/side-panel",
      "https://gemini.cloud.google/work/u/0/side-panel/",
      "https://gemini.cloud.google/work/u/12/side-panel?hl=en",
      "https://gemini.cloud.google/work/side-panel",
      "https://gemini.cloud.google/work/side-panel/",
      "https://gemini.cloud.google/u/1/side-panel",
      "https://business.gemini.google/gemini-enterprise/side-panel",
      "https://business.gemini.google/gemini-enterprise/side-panel/",
      "https://business.gemini.google/gemini-enterprise/u/2/side-panel",
      // Hosts whose root catch-all serves Gemini Agent at bare `/side-panel`.
      "https://enterprise.gemini.google.com/",
      "https://enterprise.gemini.google.com/side-panel",
      "https://enterprise.gemini.google.com/side-panel/",
      "https://enterprise.gemini.google.com/home/cid/123",
      "https://enterprise.gemini.cloud.google/",
      "https://enterprise.gemini.cloud.google/side-panel",
      "https://enterprise.gemini.cloud.google/side-panel/",
      "https://gemini.cloud.google/side-panel",
      "https://gemini.cloud.google/side-panel/",
  };
  for (const char* spec : kPolicyUrls) {
    base::expected<GeicGuestUrl, GuestUrlError> guest_url =
        GeicGuestUrl::FromPolicy(spec);
    ASSERT_TRUE(guest_url.has_value()) << spec;
    EXPECT_NE(guest_url->GetClientType(), GeicGuestClientType::kUnspecified)
        << spec;
    EXPECT_EQ(guest_url->GetClientType(), GeicGuestClientType::kGeminiAgent)
        << spec;
  }

  base::expected<GeicGuestUrl, GuestUrlError> preprod_root =
      GeicGuestUrl::FromFinch("https://enterprise-autopush.gemini.google.com/");
  ASSERT_TRUE(preprod_root.has_value());
  EXPECT_EQ(preprod_root->url(),
            GURL("https://enterprise-autopush.gemini.google.com/side-panel"));
  EXPECT_EQ(preprod_root->GetClientType(), GeicGuestClientType::kGeminiAgent);

  base::expected<GeicGuestUrl, GuestUrlError> switch_url =
      GeicGuestUrl::FromSwitch("https://gemini.google.com/work/u/0/side-panel",
                               /*allow_any_http_url=*/true);
  ASSERT_TRUE(switch_url.has_value());
  EXPECT_EQ(switch_url->GetClientType(), GeicGuestClientType::kGeminiAgent);
}

TEST(GeicGuestUrlTest, GetClientTypeUnrecognizedUrls) {
  const char* const kPolicyUrls[] = {
      // Bare root and non-side-panel routes.
      "https://business.gemini.google/",
      "https://business.gemini.google/home/cid/",
      "https://vertexaisearch.cloud.google/a/b/home/cid/abc",
      "https://business.gemini.google/work/cid/",
      ("https://business.gemini.google/gemini-enterprise/cid/abc123/"
       "sessions/42"),
      // Double trailing slashes, extra segments, and malformed/unrecognized
      // prefixes.
      "https://business.gemini.google/side-panel//",
      "https://business.gemini.google/side-panel/settings",
      "https://gemini.cloud.google/work/cid/abc123/side-panel//",
      "https://gemini.cloud.google/work/cid/abc123//side-panel",
      "https://business.gemini.google//side-panel",
      "https://gemini.cloud.google/work//side-panel",
      "https://gemini.cloud.google/work/u/side-panel",
      "https://gemini.cloud.google/work/u/0/extra/side-panel",
      "https://gemini.cloud.google/work/cid/abc/extra/side-panel",
      "https://gemini.cloud.google/a/b/cid/abc123/side-panel",
      "https://gemini.cloud.google/cid//side-panel",
      "https://gemini.cloud.google//cid/abc123/side-panel",
      "https://gemini.cloud.google/work/cid/abc/side-panel/extra",
      "https://gemini.cloud.google/work/u//side-panel",
      "https://gemini.cloud.google/work/u/abc/side-panel",
      "https://business.gemini.google/unknown/side-panel",
      "https://business.gemini.google/not-side-panel",
  };
  for (const char* spec : kPolicyUrls) {
    base::expected<GeicGuestUrl, GuestUrlError> guest_url =
        GeicGuestUrl::FromPolicy(spec);
    ASSERT_TRUE(guest_url.has_value()) << spec;
    EXPECT_NE(guest_url->GetClientType(), GeicGuestClientType::kUnspecified)
        << spec;
    EXPECT_EQ(guest_url->GetClientType(), GeicGuestClientType::kUnrecognized)
        << spec;
    EXPECT_EQ(static_cast<int>(guest_url->GetClientType()), 3) << spec;
  }

  base::expected<GeicGuestUrl, GuestUrlError> finch_root =
      GeicGuestUrl::FromFinch("https://ucs-widget-staging.corp.google.com/");
  ASSERT_TRUE(finch_root.has_value());
  EXPECT_EQ(finch_root->GetClientType(), GeicGuestClientType::kUnrecognized);
  EXPECT_EQ(static_cast<int>(finch_root->GetClientType()), 3);

  const char* const kDevUrls[] = {
      "http://localhost:8001/",
      "https://localhost.corp.google.com:10443/custom",
      // `gemini.google.com` defaults to `/work`, not bare `/side-panel`.
      "https://gemini.google.com/side-panel",
  };
  for (const char* spec : kDevUrls) {
    base::expected<GeicGuestUrl, GuestUrlError> switch_url =
        GeicGuestUrl::FromSwitch(spec, /*allow_any_http_url=*/true);
    ASSERT_TRUE(switch_url.has_value()) << spec;
    EXPECT_NE(switch_url->GetClientType(), GeicGuestClientType::kUnspecified)
        << spec;
    EXPECT_EQ(switch_url->GetClientType(), GeicGuestClientType::kUnrecognized)
        << spec;
    EXPECT_EQ(static_cast<int>(switch_url->GetClientType()), 3) << spec;
  }
}

TEST(GeicGuestUrlTest,
     GetClientTypeForNavigationUsesCommittedUrlOnlyForBareRoot) {
  const char* const kBareRoots[] = {
      "https://business.gemini.google",
      "https://business.gemini.google/",
      "https://business.gemini.google/?hl=en",
      "https://gemini.cloud.google/",
  };
  for (const char* root_spec : kBareRoots) {
    base::expected<GeicGuestUrl, GuestUrlError> bare_root =
        GeicGuestUrl::FromPolicy(root_spec);
    ASSERT_TRUE(bare_root.has_value()) << root_spec;
    EXPECT_TRUE(bare_root->IsBareRoot()) << root_spec;
    EXPECT_EQ(bare_root->GetClientType(), GeicGuestClientType::kUnrecognized);

    EXPECT_EQ(bare_root->GetClientTypeForNavigation(
                  GURL("https://business.gemini.google/side-panel?configId=1")),
              GeicGuestClientType::kClassic)
        << root_spec;
    EXPECT_EQ(bare_root->GetClientTypeForNavigation(
                  GURL("https://business.gemini.google/work/cid/abc123/"
                       "side-panel?csesidx=5")),
              GeicGuestClientType::kGeminiAgent)
        << root_spec;
    EXPECT_EQ(bare_root->GetClientTypeForNavigation(
                  GURL("https://enterprise.gemini.google.com/side-panel")),
              GeicGuestClientType::kGeminiAgent)
        << root_spec;

    // Gemini Agent's router strips `/side-panel` client-side, so reloads may
    // commit `/work/.../cid/<id>/` or `/sessions/<id>`, which the stateless
    // committed-URL classifier treats as unrecognized. Invalid and non-HTTP(S)
    // URLs (such as `file://` or `chrome://` under `--glic-dev`) also return
    // `kUnrecognized`.
    const char* const kUnclassifiableCommitted[] = {
        "",
        "http://[invalid",
        "file:///side-panel",
        "chrome://glic/side-panel",
        "https://business.gemini.google/",
        "https://business.gemini.google/work/cid/abc123/",
        "https://business.gemini.google/work/u/0/cid/abc123/",
        "https://business.gemini.google/sessions/42",
    };
    for (const char* committed : kUnclassifiableCommitted) {
      EXPECT_EQ(bare_root->GetClientTypeForNavigation(GURL(committed)),
                GeicGuestClientType::kUnrecognized)
          << root_spec << " -> " << committed;
    }
  }

  // Non-root configured URLs ignore the committed URL.
  base::expected<GeicGuestUrl, GuestUrlError> classic =
      GeicGuestUrl::FromPolicy("https://business.gemini.google/side-panel");
  ASSERT_TRUE(classic.has_value());
  EXPECT_FALSE(classic->IsBareRoot());
  EXPECT_EQ(classic->GetClientTypeForNavigation(
                GURL("https://business.gemini.google/work/cid/abc/side-panel")),
            GeicGuestClientType::kClassic);
  EXPECT_EQ(classic->GetClientTypeForNavigation(
                GURL("https://business.gemini.google/sessions/42")),
            GeicGuestClientType::kClassic);

  base::expected<GeicGuestUrl, GuestUrlError> gemini_agent =
      GeicGuestUrl::FromPolicy(
          "https://business.gemini.google/work/cid/abc123/side-panel");
  ASSERT_TRUE(gemini_agent.has_value());
  EXPECT_FALSE(gemini_agent->IsBareRoot());
  EXPECT_EQ(gemini_agent->GetClientTypeForNavigation(
                GURL("https://business.gemini.google/work/cid/abc123/")),
            GeicGuestClientType::kGeminiAgent);
  EXPECT_EQ(gemini_agent->GetClientTypeForNavigation(
                GURL("https://business.gemini.google/sessions/42")),
            GeicGuestClientType::kGeminiAgent);

  base::expected<GeicGuestUrl, GuestUrlError> non_root_unrecognized =
      GeicGuestUrl::FromPolicy("https://business.gemini.google/not-side-panel");
  ASSERT_TRUE(non_root_unrecognized.has_value());
  EXPECT_FALSE(non_root_unrecognized->IsBareRoot());
  EXPECT_EQ(non_root_unrecognized->GetClientTypeForNavigation(
                GURL("https://business.gemini.google/side-panel")),
            GeicGuestClientType::kUnrecognized);
}

TEST(GeicGuestUrlTest,
     EnterpriseBareRootPolicyAndAuthPortalUrlsCanonicalizeAndDeriveSkills) {
  base::expected<GeicGuestUrl, GuestUrlError> root =
      GeicGuestUrl::FromPolicy("https://enterprise.gemini.google.com");
  ASSERT_TRUE(root.has_value());
  EXPECT_EQ(root->url(),
            GURL("https://enterprise.gemini.google.com/side-panel"));
  EXPECT_FALSE(root->IsBareRoot());
  EXPECT_EQ(root->GetClientType(), GeicGuestClientType::kGeminiAgent);
  EXPECT_EQ(root->SkillsUrl(), GURL("https://enterprise.gemini.google.com/"));

  base::expected<GeicGuestUrl, GuestUrlError> byoid_portal =
      GeicGuestUrl::FromPolicy(
          "https://auth.cloud.google/signin/locations/global/workforcePools/"
          "my-pool-1/providers/my-idp?continueUrl="
          "https%3A%2F%2Fenterprise.gemini.cloud.google%2F");
  ASSERT_TRUE(byoid_portal.has_value());
  EXPECT_EQ(byoid_portal->url(),
            GURL("https://enterprise.gemini.cloud.google/side-panel?"
                 "idp=locations%2Fglobal%2FworkforcePools%2Fmy-pool-1%2F"
                 "providers%2Fmy-idp"));
  EXPECT_FALSE(byoid_portal->IsBareRoot());
  EXPECT_EQ(byoid_portal->GetClientType(), GeicGuestClientType::kGeminiAgent);
  EXPECT_EQ(byoid_portal->SkillsUrl(),
            GURL("https://enterprise.gemini.cloud.google/"));
}

}  // namespace
}  // namespace geic

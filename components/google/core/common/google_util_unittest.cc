// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/google/core/common/google_util.h"

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/i18n/language_tag.h"
#include "base/metrics/field_trial.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "components/google/core/common/google_switches.h"
#include "components/google/core/common/search_host_override.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/url_constants.h"

using google_util::IsGoogleDomainUrl;

// Helpers --------------------------------------------------------------------

namespace {

constexpr const char* kValidSearchSchemes[] = {"http", "https"};

constexpr const char* kValidSearchQueryParams[] = {
    "q",
    "as_q"  // Advanced search uses "as_q" instead of "q" as the query param.
};

// These functions merely provide brevity in the callers.

bool IsHomePage(const std::string& url) {
  return google_util::IsGoogleHomePageUrl(GURL(url));
}

bool IsSearch(const std::string& url) {
  return google_util::IsGoogleSearchUrl(GURL(url));
}

bool StartsWithBaseURL(const std::string& url) {
  return google_util::StartsWithCommandLineGoogleBaseURL(GURL(url));
}

// Enables the Google search host override with `host` as its hostname param.
void EnableGoogleSearchHostOverride(base::test::ScopedFeatureList& feature_list,
                                    const std::string& host) {
  feature_list.InitAndEnableFeatureWithParameters(
      google_util::kGoogleSearchHostOverride,
      {{google_util::kGoogleSearchHostOverrideHostname.name, host}});
}

}  // namespace

// Actual tests ---------------------------------------------------------------

TEST(GoogleUtilTest, GoodHomePagesNonSecure) {
  // Valid home page hosts.
  EXPECT_TRUE(IsHomePage(google_util::kGoogleHomepageURL));
  EXPECT_TRUE(IsHomePage("http://google.com"));
  EXPECT_TRUE(IsHomePage("http://www.google.com"));
  EXPECT_TRUE(IsHomePage("http://www.google.ca"));
  EXPECT_TRUE(IsHomePage("http://www.google.co.uk"));
  EXPECT_TRUE(IsHomePage("http://www.google.com:80/"));

  // Only the paths /, /webhp, and /ig.* are valid.  Query parameters are
  // ignored.
  EXPECT_TRUE(IsHomePage("http://www.google.com/"));
  EXPECT_TRUE(IsHomePage("http://www.google.com/webhp"));
  EXPECT_TRUE(IsHomePage("http://www.google.com/webhp?rlz=TEST"));
  EXPECT_TRUE(IsHomePage("http://www.google.com/ig"));
  EXPECT_TRUE(IsHomePage("http://www.google.com/ig/foo"));
  EXPECT_TRUE(IsHomePage("http://www.google.com/ig?rlz=TEST"));
  EXPECT_TRUE(IsHomePage("http://www.google.com/ig/foo?rlz=TEST"));

  // Accepted subdomains.
  EXPECT_TRUE(IsHomePage("http://ipv4.google.com/"));
  EXPECT_TRUE(IsHomePage("http://ipv6.google.com/"));

  // Trailing dots.
  EXPECT_TRUE(IsHomePage("http://ipv4.google.com./"));
  EXPECT_TRUE(IsHomePage("http://google.com./"));
}

TEST(GoogleUtilTest, GoodHomePagesSecure) {
  // Valid home page hosts.
  EXPECT_TRUE(IsHomePage("https://google.com"));
  EXPECT_TRUE(IsHomePage("https://www.google.com"));
  EXPECT_TRUE(IsHomePage("https://www.google.ca"));
  EXPECT_TRUE(IsHomePage("https://www.google.co.uk"));
  EXPECT_TRUE(IsHomePage("https://www.google.com:443/"));

  // Only the paths /, /webhp, and /ig.* are valid.  Query parameters are
  // ignored.
  EXPECT_TRUE(IsHomePage("https://www.google.com/"));
  EXPECT_TRUE(IsHomePage("https://www.google.com/webhp"));
  EXPECT_TRUE(IsHomePage("https://www.google.com/webhp?rlz=TEST"));
  EXPECT_TRUE(IsHomePage("https://www.google.com/ig"));
  EXPECT_TRUE(IsHomePage("https://www.google.com/ig/foo"));
  EXPECT_TRUE(IsHomePage("https://www.google.com/ig?rlz=TEST"));
  EXPECT_TRUE(IsHomePage("https://www.google.com/ig/foo?rlz=TEST"));
}

TEST(GoogleUtilTest, BadHomePages) {
  EXPECT_FALSE(IsHomePage(std::string()));

  // If specified, only the "www" subdomain is OK.
  EXPECT_FALSE(IsHomePage("http://maps.google.com"));
  EXPECT_FALSE(IsHomePage("http://foo.google.com"));

  // No non-standard port numbers.
  EXPECT_FALSE(IsHomePage("http://www.google.com:1234"));
  EXPECT_FALSE(IsHomePage("https://www.google.com:5678"));

  // Invalid TLDs.
  EXPECT_FALSE(IsHomePage("http://www.google.example"));
  EXPECT_FALSE(IsHomePage("http://www.google.com.example"));
  EXPECT_FALSE(IsHomePage("http://www.google.example.com"));
  EXPECT_FALSE(IsHomePage("http://www.google.ab.cd"));
  EXPECT_FALSE(IsHomePage("http://www.google.uk.qq"));

  // Must be http or https.
  EXPECT_FALSE(IsHomePage("ftp://www.google.com"));
  EXPECT_FALSE(IsHomePage("file://does/not/exist"));
  EXPECT_FALSE(IsHomePage("bad://www.google.com"));
  EXPECT_FALSE(IsHomePage("www.google.com"));

  // Only the paths /, /webhp, and /ig.* are valid.
  EXPECT_FALSE(IsHomePage("http://www.google.com/abc"));
  EXPECT_FALSE(IsHomePage("http://www.google.com/webhpabc"));
  EXPECT_FALSE(IsHomePage("http://www.google.com/webhp/abc"));
  EXPECT_FALSE(IsHomePage("http://www.google.com/abcig"));
  EXPECT_FALSE(IsHomePage("http://www.google.com/webhp/ig"));

  // A search URL should not be identified as a home page URL.
  EXPECT_FALSE(IsHomePage("http://www.google.com/search?q=something"));

  // Path is case sensitive.
  EXPECT_FALSE(IsHomePage("https://www.google.com/WEBHP"));

  // Only .com subdomain and no www.
  EXPECT_FALSE(IsHomePage("http://ipv4.google.co.uk"));
  EXPECT_FALSE(IsHomePage("http://www.ipv4.google.com"));
}

TEST(GoogleUtilTest, GoodSearches) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(google_util::kIsViewerGoogleSearchUrl);
  constexpr struct {
    const char* before_query_param;
    const char* after_query_param;
  } kPatterns[] = {
      // Queries with path "/search" need to have the query parameter in either
      // the url parameter or the hash fragment.
      {"www.google.com/search?", "=something"},
      {"www.google.com/search#", "=something"},
      {"www.google.com/search?name=bob&", "=something"},
      {"www.google.com/search?name=bob#", "=something"},
      {"www.google.com/search?name=bob#age=24&", "=thng"},
      {"www.google.co.uk/search?", "=something"},
      // It's actually valid for both to have the query parameter.
      {"www.google.com/search?", "=something#q=other"},
      // Also valid to have an empty query parameter
      {"www.google.com/search?", "="},

      // Queries with path "/webhp", "/" or "" need to have the query parameter
      // in the hash fragment.
      {"www.google.com/webhp#", "=something"},
      {"www.google.com/webhp#name=bob&", "=something"},
      {"www.google.com/webhp?name=bob#", "=something"},
      {"www.google.com/webhp?name=bob#age=24&", "=thing"},

      // Viewing a google search card is still considered a search
      {"www.google.com/viewer/places?", "=something"},

      {"www.google.com/#", "=something"},
      {"www.google.com/#name=bob&", "=something"},
      {"www.google.com/?name=bob#", "=something"},
      {"www.google.com/?name=bob#age=24&", "=something"},

      {"www.google.com#", "=something"},
      {"www.google.com#name=bob&", "=something"},
      {"www.google.com?name=bob#", "=something"},
      {"www.google.com?name=bob#age=24&", "=something"},

      // Google subdomain queries.
      {"ipv4.google.com/search?", "=something"},
      {"ipv4.google.com#name=bob&", "=something"},
      {"ipv6.google.com?name=bob#", "=something"},
      {"ipv6.google.com?name=bob#age=24&", "=something"},

      // Trailing dots in the hosts.
      {"www.google.com./#", "=something"},
      {"www.google.de./#", "=something"},
      {"ipv4.google.com./#", "=something"},
      {"ipv6.google.com./#", "=something"}};

  for (const auto& pattern : kPatterns) {
    for (const char* scheme : kValidSearchSchemes) {
      for (const char* query_param : kValidSearchQueryParams) {
        EXPECT_TRUE(IsSearch(base::StrCat(
            {scheme, url::kStandardSchemeSeparator, pattern.before_query_param,
             query_param, pattern.after_query_param})));
      }
    }
  }
}

TEST(GoogleUtilTest, GoodSearchesWithEscapedQueryParam) {
  constexpr const char* kEscapedQueryParams[] = {
      "%71",      // 'q' percent-encoded
      "%51",      // 'Q' percent-encoded
      "Q",        // uppercase 'Q'
      "as%5Fq",   // 'as_q' percent-encoded ('_' = %5F)
      "as%5fq",   // 'as_q' percent-encoded lowercase hex
      "AS_Q",     // uppercase 'AS_Q'
      "img%75rl", // 'imgurl' percent-encoded ('u' = %75)
      "%69mgurl", // 'imgurl' percent-encoded ('i' = %69)
      "IMGURL",   // uppercase 'IMGURL'
  };

  for (const char* query_param : kEscapedQueryParams) {
    EXPECT_TRUE(IsSearch(
        base::StrCat({"https://www.google.com/search?", query_param, "=term"})));
    EXPECT_TRUE(IsSearch(
        base::StrCat({"https://www.google.com/webhp#", query_param, "=term"})));
    EXPECT_TRUE(IsSearch(
        base::StrCat({"https://www.google.com/#", query_param, "=term"})));
  }
}

TEST(GoogleUtilTest, BadSearches) {
  // A home page URL should not be identified as a search URL.
  EXPECT_FALSE(IsSearch(google_util::kGoogleHomepageURL));

  // Must be http or https.
  EXPECT_FALSE(IsSearch("ftp://www.google.com/search?q=something"));
  EXPECT_FALSE(IsSearch("file://does/not/exist/search?q=something"));
  EXPECT_FALSE(IsSearch("bad://www.google.com/search?q=something"));
  EXPECT_FALSE(IsSearch("www.google.com/search?q=something"));

  // Empty URL is invalid.
  EXPECT_FALSE(IsSearch(std::string()));

  constexpr const char* kPatterns[] = {"google.com", "www.google.com",
                                       "www.google.com/search",
                                       "www.google.com/search?"};

  for (const char* pattern : kPatterns) {
    for (const char* scheme : kValidSearchSchemes) {
      EXPECT_FALSE(IsSearch(
          base::StrCat({scheme, url::kStandardSchemeSeparator, pattern})));
    }
  }

  constexpr struct {
    const char* before_query_param;
    const char* after_query_param;
  } kPatternsQ[] = {
      // Home page searches without a hash fragment query parameter are invalid.
      {"www.google.com/webhp?", "=something"},
      {"www.google.com/webhp?", "=something#no=good"},
      {"www.google.com/webhp?name=bob&", "=something"},
      {"www.google.com/?", "=something"},
      {"www.google.com?", "=something"},

      // Some paths are outright invalid as searches.
      {"www.google.com/notreal?", "=something"},
      {"www.google.com/chrome?", "=something"},
      {"www.google.com/search/nogood?", "=something"},
      {"www.google.com/webhp/nogood#", "=something"},

      // Case sensitive paths.
      {"www.google.com/SEARCH?", "=something"},
      {"www.google.com/WEBHP#", "=something"}};

  for (const auto& pattern : kPatternsQ) {
    for (const char* scheme : kValidSearchSchemes) {
      for (const char* query_param : kValidSearchQueryParams) {
        EXPECT_FALSE(IsSearch(base::StrCat(
            {scheme, url::kStandardSchemeSeparator, pattern.before_query_param,
             query_param, pattern.after_query_param})));
      }
    }
  }
}

TEST(GoogleUtilTest, GoodSearchesWithoutViewer) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(google_util::kIsViewerGoogleSearchUrl);
  EXPECT_FALSE(IsSearch("https://www.google.com/viewer/places?q=something"));
  EXPECT_TRUE(IsSearch("https://www.google.com/search?q=something"));
}

TEST(GoogleUtilTest, GoogleDomains) {
  // Test some good Google domains (valid TLDs).
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("http://www.google.com"),
                                google_util::ALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("http://google.com"),
                                google_util::ALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("http://www.google.ca"),
                                google_util::ALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("http://www.google.off.ai"),
                                google_util::ALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("http://www.google.com/search?q=thing"),
                                google_util::ALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("http://www.google.com/webhp"),
                                google_util::ALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));

  // Test some bad Google domains (invalid/non-Google TLDs).
  EXPECT_FALSE(IsGoogleDomainUrl(GURL("http://www.google.notrealtld"),
                                 google_util::ALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsGoogleDomainUrl(GURL("http://www.google.sd"),
                                 google_util::ALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsGoogleDomainUrl(GURL("http://www.google.faketld/search?q=q"),
                                 google_util::ALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsGoogleDomainUrl(GURL("http://www.yahoo.com"),
                                 google_util::ALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsGoogleDomainUrl(GURL("http://www.google.biz.tj"),
                                 google_util::ALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));

  // Test subdomain checks.
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("http://images.google.com"),
                                google_util::ALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsGoogleDomainUrl(GURL("http://images.google.com"),
                                 google_util::DISALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("http://google.com"),
                                google_util::DISALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("http://www.google.com"),
                                google_util::DISALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));

  // Port and scheme checks.
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("http://www.google.com:80"),
                                google_util::DISALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsGoogleDomainUrl(GURL("http://www.google.com:123"),
                                 google_util::DISALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("https://www.google.com:443"),
                                google_util::DISALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsGoogleDomainUrl(GURL("http://www.google.com:123"),
                                 google_util::DISALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("http://www.google.com:123"),
                                google_util::DISALLOW_SUBDOMAIN,
                                google_util::ALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("https://www.google.com:123"),
                                google_util::DISALLOW_SUBDOMAIN,
                                google_util::ALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("http://www.google.com:80"),
                                google_util::DISALLOW_SUBDOMAIN,
                                google_util::ALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("https://www.google.com:443"),
                                google_util::DISALLOW_SUBDOMAIN,
                                google_util::ALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsGoogleDomainUrl(GURL("file://www.google.com"),
                                 google_util::DISALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsGoogleDomainUrl(GURL("doesnotexist://www.google.com"),
                                 google_util::DISALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
}

TEST(GoogleUtilTest, GoogleBaseURLNotSpecified) {
  // When no command-line flag is specified, no input to
  // StartsWithCommandLineGoogleBaseURL() should return true.
  EXPECT_FALSE(StartsWithBaseURL(std::string()));
  EXPECT_FALSE(StartsWithBaseURL("http://www.foo.com/"));
  EXPECT_FALSE(StartsWithBaseURL("http://www.google.com/"));

  // By default, none of the IsGoogleXXX functions should return true for a
  // "foo.com" URL.
  EXPECT_FALSE(
      IsGoogleHostname("www.foo.com", google_util::DISALLOW_SUBDOMAIN));
  EXPECT_FALSE(IsGoogleDomainUrl(GURL("http://www.foo.com/xyz"),
                                 google_util::DISALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsGoogleDomainUrl(GURL("https://www.foo.com/"),
                                 google_util::DISALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsHomePage("https://www.foo.com/webhp"));
  EXPECT_FALSE(IsSearch("http://www.foo.com/search?q=a"));

  // Override the Google base URL on the command line.
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kGoogleBaseURL, "http://www.foo.com/");

  // Only URLs which start with exactly the string on the command line should
  // cause StartsWithCommandLineGoogleBaseURL() to return true.
  EXPECT_FALSE(StartsWithBaseURL(std::string()));
  EXPECT_TRUE(StartsWithBaseURL("http://www.foo.com/"));
  EXPECT_TRUE(StartsWithBaseURL("http://www.foo.com/abc"));
  EXPECT_FALSE(StartsWithBaseURL("https://www.foo.com/"));
  EXPECT_FALSE(StartsWithBaseURL("http://www.google.com/"));

  // The various IsGoogleXXX functions should respect the command-line flag.
  EXPECT_TRUE(IsGoogleHostname("www.foo.com", google_util::DISALLOW_SUBDOMAIN));
  EXPECT_FALSE(IsGoogleHostname("foo.com", google_util::ALLOW_SUBDOMAIN));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("http://www.foo.com/xyz"),
                                google_util::DISALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("https://www.foo.com/"),
                                google_util::DISALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsHomePage("https://www.foo.com/webhp"));
  EXPECT_FALSE(IsHomePage("http://www.foo.com/xyz"));
  EXPECT_TRUE(IsSearch("http://www.foo.com/search?q=a"));
}

TEST(GoogleUtilTest, GoogleBaseURLDisallowQuery) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kGoogleBaseURL, "http://www.foo.com/?q=");
  EXPECT_FALSE(google_util::CommandLineGoogleBaseURL().is_valid());
}

TEST(GoogleUtilTest, GoogleBaseURLDisallowRef) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kGoogleBaseURL, "http://www.foo.com/#q=");
  EXPECT_FALSE(google_util::CommandLineGoogleBaseURL().is_valid());
}

TEST(GoogleUtilTest, GoogleBaseURLFixup) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kGoogleBaseURL, "www.foo.com");
  ASSERT_TRUE(google_util::CommandLineGoogleBaseURL().is_valid());
  EXPECT_EQ("http://www.foo.com/",
            google_util::CommandLineGoogleBaseURL().spec());
}

TEST(GoogleUtilTest, GoogleBaseSuggestionURLNotSpecified) {
  // By default, none of the IsGoogleXXX functions should return true for a
  // "foo.com" URL.
  EXPECT_FALSE(google_util::CommandLineGoogleBaseSuggestionURL().is_valid());
  EXPECT_FALSE(
      IsGoogleHostname("www.foo.com", google_util::DISALLOW_SUBDOMAIN));
  EXPECT_FALSE(IsGoogleDomainUrl(GURL("http://www.foo.com/xyz"),
                                 google_util::DISALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsGoogleDomainUrl(GURL("https://www.foo.com/"),
                                 google_util::DISALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsHomePage("https://www.foo.com/webhp"));
  EXPECT_FALSE(IsSearch("http://www.foo.com/search?q=a"));

  // Override the Google base suggestion URL on the command line.
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kGoogleBaseSuggestionURL, "http://www.foo.com/");

  // The various IsGoogleXXX functions should respect the command-line flag.
  EXPECT_TRUE(IsGoogleHostname("www.foo.com", google_util::DISALLOW_SUBDOMAIN));
  EXPECT_FALSE(IsGoogleHostname("foo.com", google_util::ALLOW_SUBDOMAIN));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("http://www.foo.com/xyz"),
                                google_util::DISALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("https://www.foo.com/"),
                                google_util::DISALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsHomePage("https://www.foo.com/webhp"));
  EXPECT_FALSE(IsHomePage("http://www.foo.com/xyz"));
  EXPECT_TRUE(IsSearch("http://www.foo.com/search?q=a"));
}

TEST(GoogleUtilTest, GoogleBaseSuggestionURLDisallowQuery) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kGoogleBaseSuggestionURL, "http://www.foo.com/?q=");
  EXPECT_FALSE(google_util::CommandLineGoogleBaseSuggestionURL().is_valid());
}

TEST(GoogleUtilTest, GoogleBaseSuggestionURLDisallowRef) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kGoogleBaseSuggestionURL, "http://www.foo.com/#q=");
  EXPECT_FALSE(google_util::CommandLineGoogleBaseSuggestionURL().is_valid());
}

TEST(GoogleUtilTest, GoogleBaseSuggestionURLFixup) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kGoogleBaseSuggestionURL, "www.foo.com");
  ASSERT_TRUE(google_util::CommandLineGoogleBaseSuggestionURL().is_valid());
  EXPECT_EQ("http://www.foo.com/",
            google_util::CommandLineGoogleBaseSuggestionURL().spec());
}

TEST(GoogleUtilTest, GoogleSearchHostOverrideDisabledByDefault) {
  EXPECT_EQ(std::string(), google_util::GetGoogleSearchHostOverride());
  EXPECT_FALSE(google_util::MatchesGoogleSearchHostOverride("alt.google.com"));
  EXPECT_FALSE(
      IsGoogleHostname("alt.google.com", google_util::DISALLOW_SUBDOMAIN));
  EXPECT_FALSE(IsGoogleHostname("", google_util::DISALLOW_SUBDOMAIN));
  EXPECT_FALSE(IsHomePage("https://alt.google.com/"));
  EXPECT_FALSE(IsSearch("https://alt.google.com/search?q=a"));
  EXPECT_FALSE(google_util::IsGoogleSearchPrewarmUrl(
      GURL("https://alt.google.com/search/warmup.html")));
}

TEST(GoogleUtilTest, GoogleSearchHostOverrideWithoutFeatureList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithNullFeatureAndFieldTrialLists();
  base::FeatureList::ResetEarlyFeatureAccessTrackerForTesting();
  // Fail on any feature access, like the browser process does before its
  // FeatureList is initialized.
  base::FeatureList::FailOnFeatureAccessWithoutFeatureList();

  EXPECT_EQ(std::string(), google_util::GetGoogleSearchHostOverride());
  EXPECT_FALSE(
      IsGoogleHostname("alt.google.com", google_util::DISALLOW_SUBDOMAIN));
  EXPECT_TRUE(
      IsGoogleHostname("www.google.com", google_util::DISALLOW_SUBDOMAIN));
  const GURL url("https://www.google.com/search?q=a");
  EXPECT_EQ(url, google_util::ApplyGoogleSearchHostOverride(url));

  base::FeatureList::ResetEarlyFeatureAccessTrackerForTesting();
}

TEST(GoogleUtilTest, GoogleSearchHostOverride) {
  base::test::ScopedFeatureList feature_list;
  EnableGoogleSearchHostOverride(feature_list, "alt.google.com");

  EXPECT_EQ("alt.google.com", google_util::GetGoogleSearchHostOverride());

  // The override host is treated like www.google.com, including with a
  // trailing dot.
  EXPECT_TRUE(google_util::MatchesGoogleSearchHostOverride("alt.google.com"));
  EXPECT_TRUE(google_util::MatchesGoogleSearchHostOverride("alt.google.com."));
  EXPECT_TRUE(
      IsGoogleHostname("alt.google.com", google_util::DISALLOW_SUBDOMAIN));
  EXPECT_TRUE(
      IsGoogleHostname("alt.google.com.", google_util::DISALLOW_SUBDOMAIN));
  EXPECT_TRUE(IsGoogleDomainUrl(GURL("https://alt.google.com/"),
                                google_util::DISALLOW_SUBDOMAIN,
                                google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsHomePage("https://alt.google.com/"));
  EXPECT_TRUE(IsSearch("https://alt.google.com/search?q=a"));
  EXPECT_TRUE(IsSearch("https://alt.google.com./search?q=a"));
  EXPECT_TRUE(google_util::IsGoogleSearchPrewarmUrl(
      GURL("https://alt.google.com/search/warmup.html")));

  // Other hosts, including subdomains of the override host, are unaffected.
  EXPECT_FALSE(
      google_util::MatchesGoogleSearchHostOverride("sub.alt.google.com"));
  EXPECT_FALSE(google_util::MatchesGoogleSearchHostOverride("www.google.com"));
  EXPECT_FALSE(google_util::MatchesGoogleSearchHostOverride(""));
  EXPECT_FALSE(
      IsGoogleHostname("other.google.com", google_util::DISALLOW_SUBDOMAIN));
  EXPECT_FALSE(
      IsGoogleHostname("sub.alt.google.com", google_util::DISALLOW_SUBDOMAIN));
  EXPECT_FALSE(IsGoogleHostname("", google_util::DISALLOW_SUBDOMAIN));
  EXPECT_FALSE(IsSearch("https://other.google.com/search?q=a"));
  EXPECT_FALSE(IsSearch("https://sub.alt.google.com/search?q=a"));
  EXPECT_TRUE(IsSearch("https://www.google.com/search?q=a"));
}

TEST(GoogleUtilTest, GoogleSearchHostOverrideIsLowercased) {
  base::test::ScopedFeatureList feature_list;
  EnableGoogleSearchHostOverride(feature_list, "ALT.Google.COM");

  EXPECT_EQ("alt.google.com", google_util::GetGoogleSearchHostOverride());
}

TEST(GoogleUtilTest, GoogleSearchHostOverrideWithEmptyHost) {
  base::test::ScopedFeatureList feature_list;
  EnableGoogleSearchHostOverride(feature_list, "");

  EXPECT_EQ(std::string(), google_util::GetGoogleSearchHostOverride());
  EXPECT_FALSE(google_util::MatchesGoogleSearchHostOverride(""));
  EXPECT_FALSE(IsGoogleHostname("", google_util::DISALLOW_SUBDOMAIN));
  const GURL url("https://www.google.com/search?q=a");
  EXPECT_EQ(url, google_util::ApplyGoogleSearchHostOverride(url));
}

TEST(GoogleUtilTest, GoogleSearchHostOverrideRejectsInvalidHosts) {
  for (const char* host :
       {"google.com", ".google.com", "alt.google.com.", "alt..google.com",
        "alt.google.com:443", "https://alt.google.com", "alt google.com",
        "\xC3\xA4lt.google.com", "alt.google.com.example.com", "example.com",
        "127.0.0.1"}) {
    base::test::ScopedFeatureList feature_list;
    EnableGoogleSearchHostOverride(feature_list, host);

    EXPECT_EQ(std::string(), google_util::GetGoogleSearchHostOverride())
        << "host: " << host;
  }
}

TEST(GoogleUtilTest, ApplyGoogleSearchHostOverride) {
  const GURL url("https://www.google.com/search?q=a#b");
  EXPECT_EQ(url, google_util::ApplyGoogleSearchHostOverride(url));

  base::test::ScopedFeatureList feature_list;
  EnableGoogleSearchHostOverride(feature_list, "alt.google.com");

  for (const char* non_matching_url :
       {"", "http://www.google.com/search",
        "https://www.google.com:8080/search", "https://www.google.com./search",
        "https://google.com/search", "https://www.google.co.uk/search",
        "https://alt.google.com/search", "https://lens.google.com/search",
        "wss://www.google.com/",
        "blob:https://www.google.com/00000000-0000-0000-0000-000000000000",
        "filesystem:https://www.google.com/temporary/search"}) {
    const GURL other_url(non_matching_url);
    EXPECT_EQ(other_url, google_util::ApplyGoogleSearchHostOverride(other_url))
        << non_matching_url;
  }

  // Non-matching URLs leave the field trial inactive.
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(google_util::kGoogleSearchHostOverride);
  ASSERT_TRUE(trial);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  EXPECT_EQ(GURL("https://alt.google.com/search?q=a#b"),
            google_util::ApplyGoogleSearchHostOverride(url));
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
  EXPECT_EQ(GURL("https://alt.google.com/search?q=a"),
            google_util::ApplyGoogleSearchHostOverride(
                GURL("https://www.google.com:443/search?q=a")));
}

TEST(GoogleUtilTest, GoogleSearchHostOverrideIgnoredWithCommandLineBaseURL) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kGoogleBaseURL, "http://www.foo.com/");
  base::test::ScopedFeatureList feature_list;
  EnableGoogleSearchHostOverride(feature_list, "alt.google.com");

  EXPECT_EQ(std::string(), google_util::GetGoogleSearchHostOverride());
  EXPECT_FALSE(IsSearch("https://alt.google.com/search?q=a"));
  const GURL url("https://www.google.com/search?q=a");
  EXPECT_EQ(url, google_util::ApplyGoogleSearchHostOverride(url));

  // The override is ignored without activating its field trial.
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(google_util::kGoogleSearchHostOverride);
  ASSERT_TRUE(trial);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

TEST(GoogleUtilTest, GoogleSearchHostOverrideWithInvalidCommandLineBaseURL) {
  // An invalid --google-base-url is ignored, so it doesn't disable the
  // override.
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kGoogleBaseURL, "http://www.foo.com/?q=");
  ASSERT_FALSE(google_util::CommandLineGoogleBaseURL().is_valid());
  base::test::ScopedFeatureList feature_list;
  EnableGoogleSearchHostOverride(feature_list, "alt.google.com");

  EXPECT_EQ("alt.google.com", google_util::GetGoogleSearchHostOverride());
}

TEST(GoogleUtilTest, YoutubeDomains) {
  EXPECT_TRUE(IsYoutubeDomainUrl(GURL("http://www.youtube.com"),
                                 google_util::ALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsYoutubeDomainUrl(GURL("http://youtube.com"),
                                 google_util::ALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsYoutubeDomainUrl(GURL("http://youtube.com/path/main.html"),
                                 google_util::ALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsYoutubeDomainUrl(GURL("http://notyoutube.com"),
                                  google_util::ALLOW_SUBDOMAIN,
                                  google_util::DISALLOW_NON_STANDARD_PORTS));

  // YouTube Kids is not a youtube domain as it does not use the standard Google
  // auth stack.
  //
  // Regression test for b/247647476
  EXPECT_FALSE(IsYoutubeDomainUrl(GURL("http://www.youtubekids.com"),
                                  google_util::ALLOW_SUBDOMAIN,
                                  google_util::DISALLOW_NON_STANDARD_PORTS));

  // TLD checks.
  EXPECT_TRUE(IsYoutubeDomainUrl(GURL("http://www.youtube.ca"),
                                 google_util::ALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsYoutubeDomainUrl(GURL("http://www.youtube.co.uk"),
                                 google_util::ALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsYoutubeDomainUrl(GURL("http://www.youtube.notrealtld"),
                                  google_util::ALLOW_SUBDOMAIN,
                                  google_util::DISALLOW_NON_STANDARD_PORTS));

  // Non-YouTube TLD.
  EXPECT_FALSE(IsYoutubeDomainUrl(GURL("http://www.youtube.biz.tj"),
                                  google_util::ALLOW_SUBDOMAIN,
                                  google_util::DISALLOW_NON_STANDARD_PORTS));

  // Subdomain checks.
  EXPECT_TRUE(IsYoutubeDomainUrl(GURL("http://images.youtube.com"),
                                 google_util::ALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsYoutubeDomainUrl(GURL("http://images.youtube.com"),
                                  google_util::DISALLOW_SUBDOMAIN,
                                  google_util::DISALLOW_NON_STANDARD_PORTS));

  // Port and scheme checks.
  EXPECT_TRUE(IsYoutubeDomainUrl(GURL("http://www.youtube.com:80"),
                                 google_util::DISALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsYoutubeDomainUrl(GURL("https://www.youtube.com:443"),
                                 google_util::DISALLOW_SUBDOMAIN,
                                 google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsYoutubeDomainUrl(GURL("http://www.youtube.com:123"),
                                  google_util::DISALLOW_SUBDOMAIN,
                                  google_util::DISALLOW_NON_STANDARD_PORTS));
  EXPECT_TRUE(IsYoutubeDomainUrl(GURL("http://www.youtube.com:123"),
                                 google_util::DISALLOW_SUBDOMAIN,
                                 google_util::ALLOW_NON_STANDARD_PORTS));
  EXPECT_FALSE(IsYoutubeDomainUrl(GURL("file://www.youtube.com"),
                                  google_util::DISALLOW_SUBDOMAIN,
                                  google_util::DISALLOW_NON_STANDARD_PORTS));
}

TEST(GoogleUtilTest, GoogleAssociatedDomains) {
  EXPECT_FALSE(google_util::IsGoogleAssociatedDomainUrl(GURL()));

  EXPECT_FALSE(google_util::IsGoogleAssociatedDomainUrl(GURL("invalid")));

  EXPECT_FALSE(
      google_util::IsGoogleAssociatedDomainUrl(GURL("https://myblog.com.au")));

  // A typical URL for a Google production API.
  EXPECT_TRUE(google_util::IsGoogleAssociatedDomainUrl(
      GURL("https://myapi-pa.googleapis.com/v1/myservice")));

  // A typical URL for a test instance of a Google API.
  EXPECT_TRUE(google_util::IsGoogleAssociatedDomainUrl(
      GURL("https://daily0-myapi-pa.sandbox.googleapis.com/v1/myservice")));

  // A Google production API with parameters.
  EXPECT_TRUE(google_util::IsGoogleAssociatedDomainUrl(
      GURL("https://myapi-pa.googleapis.com/v1/myservice?k1=v1&k2=v2")));

  // A Google test API with parameters.
  EXPECT_TRUE(google_util::IsGoogleAssociatedDomainUrl(
      GURL("https://daily0-myapi-pa.sandbox.googleapis.com/v1/"
           "myservice?k1=v1&k2=v2")));
}

TEST(GoogleUtilTest, AppendToAsyncQueryParam) {
  // Append to plain URL.
  EXPECT_EQ(GURL("https://foo.com?async=bar:baz"),
            google_util::AppendToAsyncQueryParam(GURL("https://foo.com"), "bar",
                                                 "baz"));

  // Append to async param.
  EXPECT_EQ(GURL("https://foo.com?async=bar:baz,hello:world"),
            google_util::AppendToAsyncQueryParam(
                GURL("https://foo.com?async=bar:baz"), "hello", "world"));

  // Append to same async param.
  EXPECT_EQ(GURL("https://foo.com?async=bar:baz,bar:buz"),
            google_util::AppendToAsyncQueryParam(
                GURL("https://foo.com?async=bar:baz"), "bar", "buz"));
}

TEST(GoogleUtilTest, GoogleSearchMode) {
  EXPECT_EQ(
      google_util::GoogleSearchModeFromUrl(GURL("https://www.google.com/")),
      google_util::GoogleSearchMode::kWeb);
  EXPECT_EQ(google_util::GoogleSearchModeFromUrl(
                GURL("https://www.google.com/search?q=foo")),
            google_util::GoogleSearchMode::kWeb);
  EXPECT_EQ(google_util::GoogleSearchModeFromUrl(
                GURL("https://www.google.com/search?q=foo&tbm=web")),
            google_util::GoogleSearchMode::kWeb);

  EXPECT_EQ(google_util::GoogleSearchModeFromUrl(
                GURL("https://www.google.com/search?q=foo&tbm=isch")),
            google_util::GoogleSearchMode::kImages);

  EXPECT_EQ(google_util::GoogleSearchModeFromUrl(
                GURL("https://www.google.com/search?q=foo&tbm=vid")),
            google_util::GoogleSearchMode::kVideos);

  EXPECT_EQ(google_util::GoogleSearchModeFromUrl(
                GURL("https://www.google.com/search?q=foo&tbm=shop")),
            google_util::GoogleSearchMode::kShopping);

  EXPECT_EQ(google_util::GoogleSearchModeFromUrl(
                GURL("https://www.google.com/search?q=foo&tbm=flm")),
            google_util::GoogleSearchMode::kFlights);

  EXPECT_EQ(google_util::GoogleSearchModeFromUrl(
                GURL("https://www.google.com/search?q=foo&tbm=bks")),
            google_util::GoogleSearchMode::kBooks);

  EXPECT_EQ(google_util::GoogleSearchModeFromUrl(
                GURL("https://www.google.com/search?q=foo&tbm=nws")),
            google_util::GoogleSearchMode::kNews);

  EXPECT_EQ(google_util::GoogleSearchModeFromUrl(
                GURL("https://www.google.com/search?q=foo&tbm=lcl")),
            google_util::GoogleSearchMode::kLocal);

  EXPECT_EQ(google_util::GoogleSearchModeFromUrl(
                GURL("https://www.google.com/search?q=foo&tbm=invalid")),
            google_util::GoogleSearchMode::kUnknown);

  EXPECT_EQ(google_util::GoogleSearchModeFromUrl(
                GURL("https://www.google.com/search?q=foo&tbm=lcl&tbm=nws")),
            google_util::GoogleSearchMode::kUnknown);
}

TEST(GoogleUtilTest, IsGoogleSearchPrewarmUrl) {
  EXPECT_TRUE(google_util::IsGoogleSearchPrewarmUrl(
      GURL("https://www.google.com/search/warmup.html")));
  EXPECT_TRUE(google_util::IsGoogleSearchPrewarmUrl(
      GURL("https://google.com/search/warmup.html")));
  EXPECT_TRUE(google_util::IsGoogleSearchPrewarmUrl(
      GURL("https://www.google.co.uk/search/warmup.html")));
  EXPECT_TRUE(google_util::IsGoogleSearchPrewarmUrl(
      GURL("https://www.google.co.jp/search/warmup.html")));
  EXPECT_TRUE(google_util::IsGoogleSearchPrewarmUrl(
      GURL("http://www.google.com/search/warmup.html")));

  EXPECT_FALSE(google_util::IsGoogleSearchPrewarmUrl(
      GURL("https://www.google.com/search")));
  EXPECT_FALSE(google_util::IsGoogleSearchPrewarmUrl(
      GURL("https://www.google.com/search?q=test")));
  EXPECT_FALSE(
      google_util::IsGoogleSearchPrewarmUrl(GURL("https://www.google.com/")));
  EXPECT_FALSE(google_util::IsGoogleSearchPrewarmUrl(
      GURL("https://www.example.com/search/warmup.html")));
  EXPECT_FALSE(google_util::IsGoogleSearchPrewarmUrl(
      GURL("https://subdomain.google.com/search/warmup.html")));
}

TEST(GoogleUtilTest, GetGoogleLocaleFromLanguageTag) {
  // Google uses "no" instead of "nb" for Norwegian Bokmal.
  EXPECT_EQ(
      base::i18n::GetKnownLanguageTag("no"),
      google_util::GetGoogleLocale(base::i18n::GetKnownLanguageTag("nb")));

  // Other language tags are returned unchanged.
  EXPECT_EQ(
      base::i18n::GetKnownLanguageTag("no"),
      google_util::GetGoogleLocale(base::i18n::GetKnownLanguageTag("no")));
  EXPECT_EQ(
      base::i18n::GetKnownLanguageTag("en-US"),
      google_util::GetGoogleLocale(base::i18n::GetKnownLanguageTag("en-US")));
}

TEST(GoogleUtilTest, AppendGoogleLocaleParamFromLanguageTag) {
  EXPECT_EQ(GURL("http://www.google.com/?hl=no"),
            google_util::AppendGoogleLocaleParam(
                GURL("http://www.google.com"),
                base::i18n::GetKnownLanguageTag("nb")));
  EXPECT_EQ(GURL("http://www.google.com/?foo=bar&hl=en-US"),
            google_util::AppendGoogleLocaleParam(
                GURL("http://www.google.com/?foo=bar"),
                base::i18n::GetKnownLanguageTag("en-US")));
}

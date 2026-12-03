// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/voice/model/voice_search_url_rewriter.h"

#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

using VoiceSearchURLRewriterTest = PlatformTest;

// Tests that `AppendVoiceSearchQueryParam()` appends only `inm=vs` to Google
// Search URLs (unlike legacy `VoiceSearchURLRewriter()`, which also adds `vse`,
// `hl`, and `spknlang`).
TEST_F(VoiceSearchURLRewriterTest, AppendsInmVsToGoogleSearchUrl) {
  GURL url("https://www.google.com/search?q=weather");
  EXPECT_EQ("https://www.google.com/search?q=weather&inm=vs",
            AppendVoiceSearchQueryParam(url).spec());
}

// Tests that `AppendVoiceSearchQueryParam()` appends only `inm=vs` to Google
// AIM URLs.
TEST_F(VoiceSearchURLRewriterTest, AppendsInmVsToGoogleAimUrl) {
  GURL url("https://www.google.com/search?q=weather&udm=50");
  EXPECT_EQ("https://www.google.com/search?q=weather&udm=50&inm=vs",
            AppendVoiceSearchQueryParam(url).spec());
}

// Tests that `AppendVoiceSearchQueryParam()` replaces an existing `inm` query
// parameter without duplicating it.
TEST_F(VoiceSearchURLRewriterTest, ReplacesExistingInmWithoutDuplication) {
  GURL url("https://www.google.com/search?q=weather&inm=other&hl=en");
  EXPECT_EQ("https://www.google.com/search?q=weather&inm=vs&hl=en",
            AppendVoiceSearchQueryParam(url).spec());
}

// Tests that `AppendVoiceSearchQueryParam()` leaves non-Google DSE and
// non-search Google URLs unchanged.
TEST_F(VoiceSearchURLRewriterTest, LeavesNonGoogleDseUnchanged) {
  GURL bing_url("https://www.bing.com/search?q=weather");
  EXPECT_EQ(bing_url, AppendVoiceSearchQueryParam(bing_url));

  GURL non_search_google_url("https://www.google.com/maps");
  EXPECT_EQ(non_search_google_url,
            AppendVoiceSearchQueryParam(non_search_google_url));
}

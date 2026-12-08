// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/core/url_utils.h"

#include "base/strings/strcat.h"
#include "components/web_distiller/core/url_constants.h"
#include "net/base/url_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/url_util.h"

namespace web_distiller {

namespace url_utils {

TEST(WebDistillerUrlUtilsTest, TestPathUtil) {
  const std::string single_key = "mypath?foo=bar";
  EXPECT_EQ("bar", GetValueForKeyInUrlPathQuery(single_key, "foo"));

  const std::string two_keys = "mypath?key1=foo&key2=bar";
  EXPECT_EQ("foo", GetValueForKeyInUrlPathQuery(two_keys, "key1"));
  EXPECT_EQ("bar", GetValueForKeyInUrlPathQuery(two_keys, "key2"));

  // First occurrence wins.
  const std::string multiple_same_key = "mypath?key=foo&key=bar";
  EXPECT_EQ("foo", GetValueForKeyInUrlPathQuery(multiple_same_key, "key"));
}

TEST(WebDistillerUrlUtilsTest, TestGetValueForKeyInUrlPathQuery) {
  // Tests an invalid url.
  const std::string invalid_url = "http://%40[::1]/";
  EXPECT_EQ("", GetValueForKeyInUrlPathQuery(invalid_url, "key"));

  // Test a valid URL with the key we are searching for.
  const std::string valid_url_with_key = "http://www.google.com?key=foo";
  EXPECT_EQ("foo", GetValueForKeyInUrlPathQuery(valid_url_with_key, "key"));

  // Test a valid URL without the key we are searching for.
  const std::string valid_url_no_key = "http://www.google.com";
  EXPECT_EQ("", GetValueForKeyInUrlPathQuery(valid_url_no_key, "key"));

  // Test a valid URL with 2 values of the key we are searching for.
  const std::string valid_url_two_keys =
      "http://www.google.com?key=foo&key=bar";
  EXPECT_EQ("foo", GetValueForKeyInUrlPathQuery(valid_url_two_keys, "key"));
}

void AssertEqualExceptHost(const GURL& a, const GURL& b) {
  GURL::Replacements no_host;
  no_host.ClearHost();
  EXPECT_EQ(a.ReplaceComponents(no_host), b.ReplaceComponents(no_host));
}

TEST(WebDistillerUrlUtilsTest, TestGetDistillerViewUrlFromUrl) {
  AssertEqualExceptHost(
      GURL("chrome-distiller://any/"
           "?title=cats&time=123&url=http%3A%2F%2Fexample.com%2Fpath%3Fq%3Dabc%"
           "26p%3D1%"
           "23anchor"),
      GetDistillerViewUrlFromUrl(
          kWebDistillerScheme, GURL("http://example.com/path?q=abc&p=1#anchor"),
          "cats", 123));
}

TEST(WebDistillerUrlUtilsTest, TestGetPageTitleFromDistillerUrl) {
  // Ensure that odd characters make it through.
  std::string title = "An Interesting Article: Cats >= Dogs!";
  GURL distilled = GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, GURL("http://example.com/path?q=abc&p=1#anchor"),
      title);
  EXPECT_EQ(title, GetTitleFromDistillerUrl(distilled));

  // Let's try some Unicode outside of BMP.
  title = "Γάτα قط ねこ חתול ␡";
  distilled = GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, GURL("http://example.com/article.html"), title);
  EXPECT_EQ(title, GetTitleFromDistillerUrl(distilled));
}

std::string GetOriginalUrlFromDistillerUrl(const std::string& url) {
  return GetOriginalUrlFromDistillerUrl(GURL(url)).spec();
}

TEST(WebDistillerUrlUtilsTest, TestGetOriginalUrlFromDistillerUrl) {
  EXPECT_EQ(
      "http://example.com/path?q=abc&p=1#anchor",
      GetOriginalUrlFromDistillerUrl(
          "chrome-distiller://"
          "any_"
          "d091ebf8f841eae9ca23822c3d0f369c16d3748478d0b74111be176eb96722e5/"
          "?time=123&url=http%3A%2F%2Fexample.com%2Fpath%3Fq%3Dabc%26p%3D1%"
          "23anchor"));
}

std::string ThroughDistiller(const std::string& url) {
  return GetOriginalUrlFromDistillerUrl(
             GetDistillerViewUrlFromUrl(kWebDistillerScheme, GURL(url), "title",
                                        123))
      .spec();
}

TEST(WebDistillerUrlUtilsTest, TestDistillerEndToEnd) {
  // Tests a normal url.
  const std::string url = "http://example.com/";
  EXPECT_EQ(url, ThroughDistiller(url));
  EXPECT_EQ(url, GetOriginalUrlFromDistillerUrl(url));

  // Tests a url with arguments and anchor points.
  const std::string url_arguments =
      "https://example.com/?key=value&key=value2&key2=value3#here";
  EXPECT_EQ(url_arguments, ThroughDistiller(url_arguments));
  EXPECT_EQ(url_arguments, GetOriginalUrlFromDistillerUrl(url_arguments));

  // Tests a url with file:// scheme.
  const std::string url_file = "file:///home/userid/path/index.html";
  EXPECT_EQ("", ThroughDistiller(url_file));
  EXPECT_EQ(url_file, GetOriginalUrlFromDistillerUrl(url_file));

  // Tests a nested url.
  const std::string nested_url =
      GetDistillerViewUrlFromUrl(kWebDistillerScheme, GURL(url), "title")
          .spec();
  EXPECT_EQ("", ThroughDistiller(nested_url));
  EXPECT_EQ(url, GetOriginalUrlFromDistillerUrl(nested_url));
}

TEST(WebDistillerUrlUtilsTest, TestRejectInvalidURLs) {
  const std::string url = "http://example.com/";
  const std::string url2 = "http://example.org/";
  const GURL view_url =
      GetDistillerViewUrlFromUrl(kWebDistillerScheme, GURL(url), "title", 123);
  GURL bad_view_url =
      net::AppendOrReplaceQueryParameter(view_url, kUrlKey, url2);
  EXPECT_EQ(GURL(), GetOriginalUrlFromDistillerUrl(bad_view_url));
}

TEST(WebDistillerUrlUtilsTest, TestRejectInvalidDistilledURLs) {
  EXPECT_FALSE(IsDistilledPage(GURL("chrome-distiller://any")));
  EXPECT_FALSE(IsDistilledPage(GURL("chrome-distiller://any/invalid")));
  EXPECT_FALSE(
      IsDistilledPage(GURL("chrome-distiller://any/?time=123&url=abc")));

  EXPECT_FALSE(IsDistilledPage(GetDistillerViewUrlFromUrl(
      "not-distiller", GURL("http://example.com/"), "title")));
  EXPECT_FALSE(IsDistilledPage(GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, GURL("not-http://example.com/"), "title")));

  EXPECT_TRUE(IsDistilledPage(GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, GURL("http://example.com/"), "title")));
  EXPECT_TRUE(IsDistilledPage(GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, GURL("http://www.example.com/page.html"), "title")));
  EXPECT_TRUE(IsDistilledPage(GetDistillerViewUrlFromUrl(
      kWebDistillerScheme,
      GURL("http://www.example.com/page.html?cats=1&dogs=2"), "title")));
  EXPECT_TRUE(IsDistilledPage(GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, GURL("https://example.com/?params=any"), "title")));
}

TEST(WebDistillerUrlUtilsTest, TestGetDistillerViewUrlFromEntryId) {
  const std::string entry_id = "entry/1?a=b&c=d#frag";
  const GURL url1 =
      GetDistillerViewUrlFromEntryId(kWebDistillerScheme, entry_id);
  const GURL url2 =
      GetDistillerViewUrlFromEntryId(kWebDistillerScheme, entry_id);

  EXPECT_TRUE(url1.is_valid());
  EXPECT_EQ(kWebDistillerScheme, url1.scheme());
  EXPECT_EQ(entry_id, GetValueForKeyInUrl(url1, kEntryIdKey));
  EXPECT_NE(url1.host(), url2.host());
  EXPECT_TRUE(IsUrlDistilledFormat(url1));
  EXPECT_FALSE(IsDistilledPage(url1));
}

TEST(WebDistillerUrlUtilsTest, TestGetTimeFromDistillerUrl) {
  const GURL original("https://example.com/article");
  const GURL with_time = GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, original, "title", 1234567890123);
  EXPECT_EQ(1234567890123, GetTimeFromDistillerUrl(with_time));

  // Non-positive start times omit the time parameter and resolve to 0.
  const GURL zero_time =
      GetDistillerViewUrlFromUrl(kWebDistillerScheme, original, "title", 0);
  EXPECT_EQ("", GetValueForKeyInUrl(zero_time, kTimeKey));
  EXPECT_EQ(0, GetTimeFromDistillerUrl(zero_time));

  const GURL negative_time =
      GetDistillerViewUrlFromUrl(kWebDistillerScheme, original, "title", -42);
  EXPECT_EQ("", GetValueForKeyInUrl(negative_time, kTimeKey));
  EXPECT_EQ(0, GetTimeFromDistillerUrl(negative_time));

  // Non-numeric and overflowing time values on a valid distilled URL return 0.
  const GURL non_numeric =
      net::AppendOrReplaceQueryParameter(with_time, kTimeKey, "not_a_number");
  ASSERT_TRUE(IsDistilledPage(non_numeric));
  EXPECT_EQ(0, GetTimeFromDistillerUrl(non_numeric));

  const GURL overflow = net::AppendOrReplaceQueryParameter(
      with_time, kTimeKey, "99999999999999999999999999");
  ASSERT_TRUE(IsDistilledPage(overflow));
  EXPECT_EQ(0, GetTimeFromDistillerUrl(overflow));

  // Non-distilled URLs return 0 even when a time parameter is present.
  EXPECT_EQ(0,
            GetTimeFromDistillerUrl(GURL("https://example.com/?time=12345")));

  const GURL tampered = net::AppendOrReplaceQueryParameter(
      with_time, kUrlKey, "https://evil.example.com/");
  ASSERT_FALSE(IsDistilledPage(tampered));
  EXPECT_EQ(0, GetTimeFromDistillerUrl(tampered));
}

TEST(WebDistillerUrlUtilsTest, TestGetTitleFromDistillerUrlEdgeCases) {
  // Non-distilled URLs return empty title even with a title parameter.
  EXPECT_EQ("", GetTitleFromDistillerUrl(
                    GURL("https://example.com/?title=SomeTitle")));

  const GURL valid = GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, GURL("https://example.com/"), "SomeTitle");
  const GURL tampered = net::AppendOrReplaceQueryParameter(
      valid, kUrlKey, "https://other.example.com/");
  ASSERT_FALSE(IsDistilledPage(tampered));
  EXPECT_EQ("", GetTitleFromDistillerUrl(tampered));

  // A valid distilled URL with the title parameter stripped returns "".
  GURL::Replacements drop_title;
  drop_title.SetQueryStr("url=https%3A%2F%2Fexample.com%2F");
  const GURL no_title = valid.ReplaceComponents(drop_title);
  ASSERT_TRUE(IsDistilledPage(no_title));
  EXPECT_EQ("", GetTitleFromDistillerUrl(no_title));
}

TEST(WebDistillerUrlUtilsTest, TestGetValueForKeyInUrl) {
  EXPECT_EQ("", GetValueForKeyInUrl(GURL(), "key"));
  EXPECT_EQ("", GetValueForKeyInUrl(GURL("not a valid url"), "key"));
  EXPECT_EQ("",
            GetValueForKeyInUrl(GURL("https://example.com/?other=1"), "key"));
  EXPECT_EQ("val1", GetValueForKeyInUrl(
                        GURL("https://example.com/?key=val1&key=val2"), "key"));
}

TEST(WebDistillerUrlUtilsTest, TestGetOriginalUrlHostValidation) {
  // Host with 1 underscore-separated piece is rejected.
  EXPECT_EQ(GURL(), GetOriginalUrlFromDistillerUrl(
                        GURL("chrome-distiller://onepiece/"
                             "?url=http%3A%2F%2Fexample.com%2F")));

  // Host with 3 underscore-separated pieces is rejected even when pieces[1]
  // matches the SHA256 hash.
  const GURL original("http://example.com/");
  const GURL valid =
      GetDistillerViewUrlFromUrl(kWebDistillerScheme, original, "title");
  ASSERT_EQ(original, GetOriginalUrlFromDistillerUrl(valid));
  const std::string three_piece_host = base::StrCat({valid.host(), "_extra"});
  GURL::Replacements set_three_pieces;
  set_three_pieces.SetHostStr(three_piece_host);
  EXPECT_EQ(GURL(), GetOriginalUrlFromDistillerUrl(
                        valid.ReplaceComponents(set_three_pieces)));

  // Host with 2 pieces but a tampered SHA256 hash is rejected.
  std::string tampered_host(valid.host());
  tampered_host.back() = (tampered_host.back() == 'a') ? 'b' : 'a';
  GURL::Replacements set_tampered_hash;
  set_tampered_hash.SetHostStr(tampered_host);
  EXPECT_EQ(GURL(), GetOriginalUrlFromDistillerUrl(
                        valid.ReplaceComponents(set_tampered_hash)));

  // Valid matching hash for non-HTTP(S) original URLs is rejected.
  EXPECT_EQ(GURL(),
            GetOriginalUrlFromDistillerUrl(GetDistillerViewUrlFromUrl(
                kWebDistillerScheme, GURL("file:///etc/passwd"), "title")));
  EXPECT_EQ(GURL(),
            GetOriginalUrlFromDistillerUrl(GetDistillerViewUrlFromUrl(
                kWebDistillerScheme, GURL("javascript:alert(1)"), "title")));
}

TEST(WebDistillerUrlUtilsTest, TestIsUrlDistillable) {
  EXPECT_TRUE(IsUrlDistillable(GURL("http://example.com/")));
  EXPECT_TRUE(IsUrlDistillable(GURL("https://example.com/path?q=1")));

  EXPECT_FALSE(IsUrlDistillable(GURL("file:///tmp/article.html")));
  EXPECT_FALSE(IsUrlDistillable(GURL("chrome://settings")));
  EXPECT_FALSE(IsUrlDistillable(GURL("javascript:alert(1)")));
  EXPECT_FALSE(IsUrlDistillable(GURL("data:text/html,<h1>Hi</h1>")));
  EXPECT_FALSE(IsUrlDistillable(GURL("chrome-distiller://abc/")));
  EXPECT_FALSE(IsUrlDistillable(GURL("ftp://example.com/file.txt")));
  EXPECT_FALSE(IsUrlDistillable(GURL()));
  EXPECT_FALSE(IsUrlDistillable(GURL("not-a-valid-url")));
}
}  // namespace url_utils

}  // namespace web_distiller

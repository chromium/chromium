// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/navigation/crw_error_page_helper.h"

#import "base/apple/bundle_locations.h"
#import "base/strings/sys_string_conversions.h"
#import "net/base/apple/url_conversions.h"
#import "net/base/url_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

using CRWErrorPageHelperTest = PlatformTest;

// Tests that the failed navigation URL is correctly extracted from the error.
TEST_F(CRWErrorPageHelperTest, FailedNavigationURL) {
  NSString* url_string = @"https://test-error-page.com";
  NSError* error = [NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorBadURL
             userInfo:@{
               NSURLErrorFailingURLErrorKey : [NSURL URLWithString:url_string]
             }];
  CRWErrorPageHelper* helper = [[CRWErrorPageHelper alloc] initWithError:error];
  NSURL* url = [NSURL URLWithString:url_string];
  EXPECT_NSEQ(url, helper.failedNavigationURL);
}

// Tests that the original URL is correctly extracted from the file error URL
// created by the helper, including when the URL contains query parameters and
// single quotes.
TEST_F(CRWErrorPageHelperTest, ExtractOriginalURLFromErrorPageURL) {
  NSString* url_string = @"https://test-error-page.com?a=1&b='2'";
  NSError* error = [NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorBadURL
             userInfo:@{
               NSURLErrorFailingURLErrorKey : [NSURL URLWithString:url_string]
             }];
  CRWErrorPageHelper* helper = [[CRWErrorPageHelper alloc] initWithError:error];
  GURL url_from_helper = net::GURLWithNSURL(helper.errorPageFileURL);
  GURL result_original_url = [CRWErrorPageHelper
      failedNavigationURLFromErrorPageFileURL:url_from_helper];
  EXPECT_EQ(GURL(base::SysNSStringToUTF8(url_string)), result_original_url);
  EXPECT_TRUE([CRWErrorPageHelper isErrorPageFileURL:url_from_helper]);

  std::string raw_url_query_param;
  ASSERT_TRUE(
      net::GetValueForKeyInQuery(url_from_helper, "url", &raw_url_query_param));
  EXPECT_EQ(base::SysNSStringToUTF8(url_string), raw_url_query_param);
}

// Tests that errorPageFileURLWithoutDontLoad does not contain the 'dontLoad'
// parameter but still contains the failed URL and is identified as an error
// page.
TEST_F(CRWErrorPageHelperTest, ErrorPageFileURLWithoutDontLoad) {
  NSString* url_string = @"https://test-error-page.com?a=1&b='2'";
  NSError* error = [NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorBadURL
             userInfo:@{
               NSURLErrorFailingURLErrorKey : [NSURL URLWithString:url_string]
             }];
  CRWErrorPageHelper* helper = [[CRWErrorPageHelper alloc] initWithError:error];
  GURL url = net::GURLWithNSURL(helper.errorPageFileURLWithoutDontLoad);
  EXPECT_TRUE([CRWErrorPageHelper isErrorPageFileURL:url]);
  EXPECT_EQ(GURL(base::SysNSStringToUTF8(url_string)),
            [CRWErrorPageHelper failedNavigationURLFromErrorPageFileURL:url]);
  EXPECT_TRUE([helper isErrorPageFileURLForFailedNavigationURL:
                          helper.errorPageFileURLWithoutDontLoad]);

  std::string raw_url_query_param;
  ASSERT_TRUE(net::GetValueForKeyInQuery(url, "url", &raw_url_query_param));
  EXPECT_EQ(base::SysNSStringToUTF8(url_string), raw_url_query_param);

  std::string dont_load_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(url, "dontLoad", &dont_load_value));
}

// Tests that `+` characters in the failed URL path and query are
// percent-encoded as `%2B` so they round-trip intact instead of being decoded
// as spaces.
TEST_F(CRWErrorPageHelperTest, PreservesPlusInFailedNavigationURL) {
  NSString* url_string = @"https://test-error-page.com/c++?q=foo+bar&p=%2B";
  NSError* error = [NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorNetworkConnectionLost
             userInfo:@{
               NSURLErrorFailingURLErrorKey : [NSURL URLWithString:url_string]
             }];
  CRWErrorPageHelper* helper = [[CRWErrorPageHelper alloc] initWithError:error];
  const GURL expected_url(base::SysNSStringToUTF8(url_string));

  for (NSURL* file_url in
       @[ helper.errorPageFileURL, helper.errorPageFileURLWithoutDontLoad ]) {
    GURL gurl = net::GURLWithNSURL(file_url);
    EXPECT_TRUE([CRWErrorPageHelper isErrorPageFileURL:gurl]);
    EXPECT_EQ(expected_url, [CRWErrorPageHelper
                                failedNavigationURLFromErrorPageFileURL:gurl]);
    EXPECT_TRUE([helper isErrorPageFileURLForFailedNavigationURL:file_url]);
  }
}

// Tests that the error page is correctly identified as error page.
TEST_F(CRWErrorPageHelperTest, IsErrorPageFileURL) {
  NSString* url_string = @"https://test-error-page.com?a=1&b='2'";
  NSError* error = [NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorBadURL
             userInfo:@{
               NSURLErrorFailingURLErrorKey : [NSURL URLWithString:url_string]
             }];
  CRWErrorPageHelper* helper = [[CRWErrorPageHelper alloc] initWithError:error];
  EXPECT_TRUE([helper
      isErrorPageFileURLForFailedNavigationURL:helper.errorPageFileURL]);
}

// Tests that a normal URL isn't identified as error page.
TEST_F(CRWErrorPageHelperTest, IsErrorPageFileURLWrong) {
  NSString* url_string = @"file://test-error-page.com";
  NSDictionary* user_info = @{
    NSURLErrorFailingURLErrorKey : [NSURL URLWithString:@"http://fake.com"]
  };
  NSError* error = [NSError errorWithDomain:NSURLErrorDomain
                                       code:NSURLErrorBadURL
                                   userInfo:user_info];
  CRWErrorPageHelper* helper = [[CRWErrorPageHelper alloc] initWithError:error];
  EXPECT_FALSE([helper
      isErrorPageFileURLForFailedNavigationURL:[NSURL
                                                   URLWithString:url_string]]);
}

// Tests that the failed navigation URL is correctly extracted from the page
// URL.
TEST_F(CRWErrorPageHelperTest, FailedNavigationURLFromErrorPageFileURLCorrect) {
  std::string expected_url = "http://expected-url.com";
  std::string path = base::SysNSStringToUTF8([base::apple::FrameworkBundle()
      pathForResource:@"error_page_loaded"
               ofType:@"html"]);

  GURL url = GURL("file://" + path + "?file=http://not-that-url.com&url=" +
                  expected_url + "&garbage=http://still-not-that-one.com");
  GURL result_url =
      [CRWErrorPageHelper failedNavigationURLFromErrorPageFileURL:url];
  EXPECT_EQ(GURL(expected_url), result_url);
  EXPECT_TRUE([CRWErrorPageHelper isErrorPageFileURL:url]);
}

// Tests that the extract failed navigation URL is empty if the `url` query
// isn't present in the page URL.
TEST_F(CRWErrorPageHelperTest, FailedNavigationURLFromErrorPageFileURLNoQuery) {
  std::string expected_url = "http://expected-url.com";
  std::string path = base::SysNSStringToUTF8([base::apple::FrameworkBundle()
      pathForResource:@"error_page_loaded"
               ofType:@"html"]);

  GURL url = GURL("file://" + path + "?file=" + expected_url +
                  "&garbage=http://still-not-that-one.com");
  GURL result_url =
      [CRWErrorPageHelper failedNavigationURLFromErrorPageFileURL:url];
  EXPECT_TRUE(result_url.is_empty());
  EXPECT_FALSE([CRWErrorPageHelper isErrorPageFileURL:url]);
}

// Tests that the extracted failed navigation URL is empty if the path of the
// current page isn't correct.
TEST_F(CRWErrorPageHelperTest,
       FailedNavigationURLFromErrorPageFileURLWrongPath) {
  GURL url =
      GURL("file://not-the-correct-path.com?url=http://potential-url.com");
  GURL result_url =
      [CRWErrorPageHelper failedNavigationURLFromErrorPageFileURL:url];
  EXPECT_TRUE(result_url.is_empty());
  EXPECT_FALSE([CRWErrorPageHelper isErrorPageFileURL:url]);
}

// Tests that the extracted failed navigation URL is empty if the scheme of the
// current page isn't file://.
TEST_F(CRWErrorPageHelperTest,
       FailedNavigationURLFromErrorPageFileURLWrongScheme) {
  std::string path = base::SysNSStringToUTF8([base::apple::FrameworkBundle()
      pathForResource:@"error_page_loaded"
               ofType:@"html"]);

  GURL url = GURL("http://" + path + "?url=http://potential-url.com");
  GURL result_url =
      [CRWErrorPageHelper failedNavigationURLFromErrorPageFileURL:url];
  EXPECT_TRUE(result_url.is_empty());
  EXPECT_FALSE([CRWErrorPageHelper isErrorPageFileURL:url]);
}

// Tests that the injected script with automatic reload preserves query
// parameters and single quotes without HTML-escaping them.
TEST_F(CRWErrorPageHelperTest, ScriptForInjectingHTMLWithAutomaticReload) {
  NSString* url_string = @"https://test-error-page.com?a=1&b='2'";
  NSError* error = [NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorBadURL
             userInfo:@{
               NSURLErrorFailingURLErrorKey : [NSURL URLWithString:url_string]
             }];
  CRWErrorPageHelper* helper = [[CRWErrorPageHelper alloc] initWithError:error];
  NSString* script = [helper scriptForInjectingHTML:@"<html></html>"
                                 addAutomaticReload:YES];
  EXPECT_TRUE(
      [script containsString:@"https:\\/\\/test-error-page.com?a=1&b='2'"]);
  EXPECT_FALSE([script containsString:@"&amp;"]);
  EXPECT_FALSE([script containsString:@"&#39;"]);
}

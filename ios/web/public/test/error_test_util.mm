// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/public/test/error_test_util.h"

#import "base/check.h"
#import "base/ios/ios_util.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "ios/net/protocol_handler_util.h"
#import "ios/web/navigation/crw_error_page_helper.h"
#import "ios/web/public/web_state.h"
#import "ios/web/util/error_translation_util.h"
#import "net/base/apple/url_conversions.h"
#import "net/base/net_errors.h"
#import "url/gurl.h"

namespace web {
namespace testing {

NSError* CreateConnectionLostError() {
  if (base::ios::IsRunningOnOrLater(26, 4, 0)) {
    return CreateErrorWithUnderlyingErrorChain(
        {{@"NSURLErrorDomain", NSURLErrorNetworkConnectionLost},
         {@"NSPOSIXErrorDomain", 96},
         {net::kNSErrorDomain, net::ERR_CONNECTION_CLOSED}});
  }
  return CreateErrorWithUnderlyingErrorChain(
      {{@"NSURLErrorDomain", NSURLErrorNetworkConnectionLost},
       {@"kCFErrorDomainCFNetwork", kCFURLErrorNetworkConnectionLost},
       {net::kNSErrorDomain, net::ERR_CONNECTION_CLOSED}});
}

NSError* CreateTestNetError(NSError* error) {
  return NetErrorFromError(error);
}

NSError* CreateErrorWithUnderlyingErrorChain(
    const std::vector<std::pair<NSErrorDomain, NSInteger>>& domain_code_pairs) {
  if (domain_code_pairs.empty()) {
    return nil;
  }

  NSError* error = nil;
  for (int i = domain_code_pairs.size() - 1; i >= 0; --i) {
    NSDictionary* user_info = error ? @{NSUnderlyingErrorKey : error} : nil;
    error = [NSError errorWithDomain:domain_code_pairs[i].first
                                code:domain_code_pairs[i].second
                            userInfo:user_info];
  }
  return error;
}

std::string GetErrorText(WebState* web_state,
                         const GURL& url,
                         NSError* error,
                         bool is_post,
                         bool is_off_the_record,
                         net::CertStatus cert_status) {
  // Construct the error text representation.
  std::string error_text = "{";
  while (error) {
    error_text += base::StringPrintf(
        "{%s, %ld}", base::SysNSStringToUTF8(error.domain).c_str(), error.code);
    error = error.userInfo[NSUnderlyingErrorKey];
    if (error) {
      error_text += " => ";
    }
  }
  error_text += "}";

  return base::StringPrintf("web_state: %p url: %s error_chain: %s post: "
                            "%d otr: %d cert_status: %d",
                            web_state, url.spec().c_str(), error_text.c_str(),
                            is_post, is_off_the_record, cert_status);
}

GURL CreateErrorPageFileURL(const GURL& failed_url) {
  CHECK(failed_url.is_valid());
  NSURL* ns_failed_url = net::NSURLWithGURL(failed_url);
  CHECK(ns_failed_url);
  NSDictionary* user_info = @{
    NSURLErrorFailingURLErrorKey : ns_failed_url,
  };
  NSError* error = [NSError errorWithDomain:NSURLErrorDomain
                                       code:NSURLErrorBadURL
                                   userInfo:user_info];
  CRWErrorPageHelper* helper = [[CRWErrorPageHelper alloc] initWithError:error];
  return net::GURLWithNSURL(helper.errorPageFileURL);
}

}  // namespace testing
}  // namespace web

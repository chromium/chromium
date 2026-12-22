// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/util/nsurl_util.h"

#import <Foundation/Foundation.h>

#import <string>
#import <string_view>

#import "base/strings/strcat.h"
#import "base/strings/string_util.h"
#import "base/strings/sys_string_conversions.h"
#import "url/gurl.h"
#import "url/url_constants.h"

namespace web {

bool NSURLMatchesGURLAuthority(NSURL* ns_url, const GURL& url) {
  if (!ns_url || !url.is_valid() || url.scheme().empty() ||
      url.host().empty() || url.has_port() || url.has_username() ||
      url.has_password()) {
    return false;
  }

  const std::string raw_url = base::SysNSStringToUTF8(ns_url.absoluteString);
  const std::string expected_scheme_prefix =
      base::StrCat({url.scheme(), url::kStandardSchemeSeparator});
  if (!base::StartsWith(raw_url, expected_scheme_prefix,
                        base::CompareCase::INSENSITIVE_ASCII)) {
    return false;
  }

  // Match the host case-sensitively: WebKit treats non-special schemes (e.g.
  // `chrome://`) as having case-preserving opaque hosts, whereas `GURL`
  // lowercases `url::SCHEME_WITH_HOST` hosts.
  const std::string_view after_scheme =
      std::string_view(raw_url).substr(expected_scheme_prefix.size());
  const std::string_view expected_host = url.host();
  if (!base::StartsWith(after_scheme, expected_host,
                        base::CompareCase::SENSITIVE)) {
    return false;
  }
  if (after_scheme.size() == expected_host.size()) {
    return true;
  }
  const char delimiter = after_scheme[expected_host.size()];
  return delimiter == '/' || delimiter == '?' || delimiter == '#';
}

}  // namespace web

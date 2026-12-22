// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_UTIL_NSURL_UTIL_H_
#define IOS_WEB_UTIL_NSURL_UTIL_H_

class GURL;
@class NSURL;

namespace web {

// Returns true if `ns_url` and `url` agree on a canonical `<scheme>://<host>`
// authority with no port, userinfo, backslash, host-case, or percent-encoded
// host differentials.
//
// `ios/web` registers app-specific schemes (e.g. `chrome://`) with
// `url::SCHEME_WITH_HOST`, so `GURL` silently strips ports and userinfo and
// percent-decodes hosts while WebKit parses non-special schemes with opaque
// hosts and preserves ports/userinfo. Checking `ns_url.absoluteString` directly
// against `url`'s canonical `<scheme>://<host>` prefix (followed immediately by
// `/`, `?`, `#`, or end-of-string) closes these `NSURL`/`GURL`/WebKit parser
// differentials at pre-commit boundaries where `WKSecurityOrigin` is
// unavailable.
bool NSURLMatchesGURLAuthority(NSURL* ns_url, const GURL& url);

}  // namespace web

#endif  // IOS_WEB_UTIL_NSURL_UTIL_H_

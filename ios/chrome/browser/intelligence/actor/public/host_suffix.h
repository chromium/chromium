// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_HOST_SUFFIX_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_HOST_SUFFIX_H_

#import <optional>
#import <string>
#import <string_view>

namespace url {
class Origin;
}  // namespace url

namespace actor {

// A validated, canonicalized, lowercase ASCII, `www.`-stripped registrable host
// suffix (e.g. "chase.com", "myaccount.google.com"). Cannot represent empty
// hosts, bare public suffixes (e.g. "com", "co.uk"), IP literals, localhost, or
// malformed hostnames.
class HostSuffix {
 public:
  // Parses and canonicalizes `raw_host`. Returns `std::nullopt` if `raw_host`
  // is not a valid registrable host suffix.
  static std::optional<HostSuffix> Parse(std::string_view raw_host);

  // Returns true if `origin` is a non-opaque `https://` origin whose host
  // matches `host_` (exact domain or dot-boundary subdomain, including
  // `www.`-prefixed hosts).
  bool Matches(const url::Origin& origin) const;

  const std::string& host() const { return host_; }

  bool operator==(const HostSuffix&) const = default;

 private:
  explicit HostSuffix(std::string canonical_host);

  std::string host_;
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_HOST_SUFFIX_H_

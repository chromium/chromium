// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/public/host_suffix.h"

#import <utility>

#import "base/strings/string_util.h"
#import "net/base/registry_controlled_domains/registry_controlled_domain.h"
#import "net/base/url_util.h"
#import "url/origin.h"
#import "url/url_canon.h"
#import "url/url_constants.h"

namespace actor {

// static
std::optional<HostSuffix> HostSuffix::Parse(std::string_view raw_host) {
  // Reject empty or percent-encoded inputs before canonicalization, which
  // would otherwise percent-decode sequences like `%2e`.
  if (raw_host.empty() || raw_host.find('%') != std::string_view::npos) {
    return std::nullopt;
  }

  url::CanonHostInfo host_info;
  std::string canonical_host = net::CanonicalizeHost(raw_host, &host_info);
  if (canonical_host.empty() ||
      host_info.family != url::CanonHostInfo::NEUTRAL ||
      !net::IsCanonicalizedHostCompliant(canonical_host)) {
    return std::nullopt;
  }

  std::string normalized = net::TrimEndingDot(canonical_host);
  if (std::optional<std::string_view> without_www =
          base::RemovePrefix(normalized, "www.")) {
    normalized = std::string(*without_www);
  }

  if (normalized.empty() || net::HostStringIsLocalhost(normalized)) {
    return std::nullopt;
  }

  // Reject bare TLDs, multi-label/private public suffixes (e.g. "com", "co.uk",
  // "appspot.com"), unknown/internal TLDs (e.g. "bank.local"), and IP literals
  // exposed after stripping `www.`, while preserving subdomain specificity
  // (e.g. "myaccount.google.com").
  if (!net::registry_controlled_domains::HostHasRegistryControlledDomain(
          normalized,
          net::registry_controlled_domains::EXCLUDE_UNKNOWN_REGISTRIES,
          net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES)) {
    return std::nullopt;
  }

  return HostSuffix(std::move(normalized));
}

HostSuffix::HostSuffix(std::string canonical_host)
    : host_(std::move(canonical_host)) {}

bool HostSuffix::Matches(const url::Origin& origin) const {
  // Restrict to HTTPS so plaintext or MITM-downgraded `http://` responses
  // never bypass sensitive-site confirmation.
  return !origin.opaque() && origin.scheme() == url::kHttpsScheme &&
         origin.DomainIs(host_);
}

}  // namespace actor

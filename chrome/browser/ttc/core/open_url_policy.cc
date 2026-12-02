// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/open_url_policy.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check_op.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/search/search.h"
#include "components/url_formatter/spoof_checks/idn_spoof_checker_types.h"
#include "components/url_formatter/url_formatter.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "url/gurl.h"

namespace ttc {

namespace {

// Maximum length for a single-label intranet host (e.g. "go", "corp").
constexpr size_t kMaxSingleLabelHostLength = 16;

// Maximum length for a single subdomain label before the registrable domain
// (e.g. "www", "docs", "mail").
constexpr size_t kMaxSubdomainLabelLength = 16;

// Maximum length for the registrable domain (eTLD+1) itself, bounding DNS
// exfiltration via long labels on standard or private-registry domains
// (e.g. "<secret>.workers.dev").
constexpr size_t kMaxDomainAndRegistryLength = 48;

// Maximum length for the leading label of a registrable domain (e.g. "netflix"
// in "netflix.com").
constexpr size_t kMaxRegistrableLabelLength = 32;

// Maximum length for a single clean path segment (e.g. "tv8", "teams").
constexpr size_t kMaxPathSegmentLength = 24;

bool IsCleanHostLabel(std::string_view label, size_t max_length) {
  if (label.empty() || label.size() > max_length) {
    return false;
  }
  if (label.front() == '-' || label.back() == '-') {
    return false;
  }
  for (char c : label) {
    if (!base::IsAsciiLower(c) && !base::IsAsciiDigit(c) && c != '-') {
      return false;
    }
  }
  return true;
}

bool IsCleanPathSegment(std::string_view segment) {
  if (segment.empty() || segment.size() > kMaxPathSegmentLength) {
    return false;
  }
  if (segment == "." || segment.find("..") != std::string_view::npos) {
    return false;
  }
  for (char c : segment) {
    if (!base::IsAsciiAlpha(c) && !base::IsAsciiDigit(c) && c != '.' &&
        c != '_' && c != '-') {
      return false;
    }
  }
  return true;
}

bool HasBoundedRegistrableDomain(std::string_view domain_and_registry) {
  if (domain_and_registry.empty() ||
      domain_and_registry.size() > kMaxDomainAndRegistryLength) {
    return false;
  }
  const size_t dot_pos = domain_and_registry.find('.');
  if (dot_pos == std::string_view::npos) {
    return false;
  }
  const std::string_view registrable_label =
      domain_and_registry.substr(0, dot_pos);
  return IsCleanHostLabel(registrable_label, kMaxRegistrableLabelLength);
}

bool HasAllowedHostShape(std::string_view host,
                         std::string_view domain_and_registry) {
  if (domain_and_registry.empty()) {
    // Allow short single-label intranet hosts such as "go" (e.g. go/teams).
    return IsCleanHostLabel(host, kMaxSingleLabelHostLength);
  }

  if (!HasBoundedRegistrableDomain(domain_and_registry)) {
    return false;
  }

  if (host == domain_and_registry) {
    return true;
  }

  // Allow at most one short subdomain label before the registrable domain.
  const std::optional<std::string_view> prefix =
      base::RemoveSuffix(host, domain_and_registry);
  if (!prefix) {
    return false;
  }
  const std::optional<std::string_view> subdomain =
      base::RemoveSuffix(*prefix, ".");
  return subdomain && IsCleanHostLabel(*subdomain, kMaxSubdomainLabelLength);
}

bool HasAllowedPathShape(std::string_view path) {
  if (path.empty() || path == "/") {
    return true;
  }
  path = base::RemovePrefix(path, "/").value_or(path);
  path = base::RemoveSuffix(path, "/").value_or(path);
  return IsCleanPathSegment(path);
}

std::string_view ExtractFirstCleanPathSegment(std::string_view path) {
  path = base::RemovePrefix(path, "/").value_or(path);
  if (path.empty()) {
    return {};
  }
  const std::string_view first_segment = path.substr(0, path.find('/'));
  return IsCleanPathSegment(first_segment) ? first_segment : std::string_view();
}

std::string BuildSanitizedFallbackQuery(std::string_view base_host,
                                        std::string_view path) {
  const std::string_view first_segment = ExtractFirstCleanPathSegment(path);
  if (!first_segment.empty()) {
    return base::StrCat({base_host, "/", first_segment});
  }
  return std::string(base_host);
}

bool IsTopDomainSpoof(const GURL& url, std::string_view domain_and_registry) {
  const url_formatter::IDNConversionResult idn_result =
      url_formatter::UnsafeIDNToUnicodeWithDetails(url.host());
  if (idn_result.spoof_check_result !=
          url_formatter::IDNSpoofCheckerResult::kNone &&
      idn_result.spoof_check_result !=
          url_formatter::IDNSpoofCheckerResult::kSafe) {
    return true;
  }
  if (!idn_result.matching_top_domain.domain.empty() &&
      idn_result.matching_top_domain.domain != domain_and_registry) {
    return true;
  }

  // Catch pure-ASCII confusable skeletons (e.g. "goog1e.com", "paypa1.com",
  // "rnicrosoft.com", "google.corn") against Chrome's compiled-in top-10K
  // domain list without requiring the remote Safety Tips proto.
  if (domain_and_registry.empty() || url_formatter::IsTopDomain(url)) {
    return false;
  }
  const url_formatter::Skeletons skeletons =
      url_formatter::GetSkeletons(base::UTF8ToUTF16(domain_and_registry));
  for (const std::string& skeleton : skeletons) {
    if (skeleton.empty()) {
      continue;
    }
    const url_formatter::TopDomainEntry match =
        url_formatter::LookupSkeletonInTopDomains(
            skeleton, url_formatter::SkeletonType::kFull);
    if (!match.domain.empty() && match.domain != domain_and_registry) {
      return true;
    }
  }
  return false;
}

}  // namespace

std::string_view ToStringView(OpenUrlPolicyReason reason) {
  switch (reason) {
    case OpenUrlPolicyReason::kAllowed:
      return "allowed";
    case OpenUrlPolicyReason::kInvalidUrl:
      return "invalid_url";
    case OpenUrlPolicyReason::kDisallowedScheme:
      return "disallowed_scheme";
    case OpenUrlPolicyReason::kEmbeddedCredentials:
      return "embedded_credentials";
    case OpenUrlPolicyReason::kIpAddress:
      return "ip_address";
    case OpenUrlPolicyReason::kTrailingDotHost:
      return "trailing_dot_host";
    case OpenUrlPolicyReason::kTopDomainSpoof:
      return "top_domain_spoof";
    case OpenUrlPolicyReason::kLookalikeDomain:
      return "lookalike_domain";
    case OpenUrlPolicyReason::kUnsanitizableHost:
      return "unsanitizable_host";
    case OpenUrlPolicyReason::kDisallowedHostShape:
      return "disallowed_host_shape";
    case OpenUrlPolicyReason::kHasQuery:
      return "has_query";
    case OpenUrlPolicyReason::kHasRef:
      return "has_ref";
    case OpenUrlPolicyReason::kDisallowedPathShape:
      return "disallowed_path_shape";
  }
}

OpenUrlPolicyDecision::OpenUrlPolicyDecision(OpenUrlPolicyAction action,
                                             std::string fallback_search_query,
                                             OpenUrlPolicyReason reason)
    : action(action),
      fallback_search_query(std::move(fallback_search_query)),
      reason(reason) {
  CHECK_EQ(action == OpenUrlPolicyAction::kFallbackToSearch,
           !this->fallback_search_query.empty());
}

OpenUrlPolicyDecision::OpenUrlPolicyDecision(const OpenUrlPolicyDecision&) =
    default;
OpenUrlPolicyDecision& OpenUrlPolicyDecision::operator=(
    const OpenUrlPolicyDecision&) = default;
OpenUrlPolicyDecision::OpenUrlPolicyDecision(OpenUrlPolicyDecision&&) noexcept =
    default;
OpenUrlPolicyDecision& OpenUrlPolicyDecision::operator=(
    OpenUrlPolicyDecision&&) noexcept = default;
OpenUrlPolicyDecision::~OpenUrlPolicyDecision() = default;

OpenUrlPolicyDecision EvaluateOpenUrlPolicy(const GURL& url) {
  if (!url.is_valid()) {
    return {OpenUrlPolicyAction::kRejectInvalid,
            {},
            OpenUrlPolicyReason::kInvalidUrl};
  }

  // Allow bare WebUI New Tab Page origins (`chrome://newtab`,
  // `chrome://new-tab-page`, `chrome://new-tab-page-third-party`), matching
  // `actor::ExecutionEngine::AllowedSchemes::kRequireHttpsOrHttpOrNtp`.
  if (search::IsWebUINewTabPageOrigin(url)) {
    if (url.has_username() || url.has_password()) {
      return {OpenUrlPolicyAction::kRejectInvalid,
              {},
              OpenUrlPolicyReason::kEmbeddedCredentials};
    }
    if (url.has_query() || url.has_ref() ||
        (!url.path().empty() && url.path() != "/")) {
      return {OpenUrlPolicyAction::kRejectInvalid,
              {},
              OpenUrlPolicyReason::kDisallowedPathShape};
    }
    return {OpenUrlPolicyAction::kAllow, {}, OpenUrlPolicyReason::kAllowed};
  }

  if (!url.SchemeIsHTTPOrHTTPS()) {
    return {OpenUrlPolicyAction::kRejectScheme,
            {},
            OpenUrlPolicyReason::kDisallowedScheme};
  }

  if (!url.has_host()) {
    return {OpenUrlPolicyAction::kRejectInvalid,
            {},
            OpenUrlPolicyReason::kInvalidUrl};
  }

  if (url.has_username() || url.has_password()) {
    return {OpenUrlPolicyAction::kRejectInvalid,
            {},
            OpenUrlPolicyReason::kEmbeddedCredentials};
  }

  // Block IP literals outright. Non-default ports on hostnames are not blocked
  // here so local dev/test servers using ephemeral ports continue to work;
  // ports are always omitted from fallback search queries.
  if (url.HostIsIPAddress()) {
    return {OpenUrlPolicyAction::kRejectInvalid,
            {},
            OpenUrlPolicyReason::kIpAddress};
  }

  // Reject trailing dots (e.g. "goog1e.com." or "attacker.com..") so FQDN
  // notation cannot bypass top-domain skeleton matching or eTLD+1 extraction.
  const std::string_view host = url.host();
  if (host.ends_with('.')) {
    return {OpenUrlPolicyAction::kRejectInvalid,
            {},
            OpenUrlPolicyReason::kTrailingDotHost};
  }

  // Require a known public/private registry for multi-label domains so unknown
  // TLDs (e.g. "secret.sub.notatld") are not treated as registrable domains.
  const bool has_known_registry =
      net::registry_controlled_domains::HostHasRegistryControlledDomain(
          host, net::registry_controlled_domains::EXCLUDE_UNKNOWN_REGISTRIES,
          net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  const std::string domain_and_registry =
      has_known_registry
          ? net::registry_controlled_domains::GetDomainAndRegistry(
                url,
                net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES)
          : std::string();

  if (IsTopDomainSpoof(url, domain_and_registry)) {
    return {OpenUrlPolicyAction::kRejectLookalike,
            {},
            OpenUrlPolicyReason::kTopDomainSpoof};
  }

  const bool allowed_host = HasAllowedHostShape(host, domain_and_registry);
  if (!allowed_host && !HasBoundedRegistrableDomain(domain_and_registry)) {
    // Reject instead of falling back to search when there is no bounded
    // registrable domain to strip to (e.g. an overly long single-label host,
    // an unknown TLD like "secret.sub.notatld", or a long registrable label).
    return {OpenUrlPolicyAction::kRejectInvalid,
            {},
            OpenUrlPolicyReason::kUnsanitizableHost};
  }

  std::optional<OpenUrlPolicyReason> fallback_reason;
  if (!allowed_host) {
    fallback_reason = OpenUrlPolicyReason::kDisallowedHostShape;
  } else if (url.has_query()) {
    fallback_reason = OpenUrlPolicyReason::kHasQuery;
  } else if (url.has_ref()) {
    fallback_reason = OpenUrlPolicyReason::kHasRef;
  } else if (!HasAllowedPathShape(url.path())) {
    fallback_reason = OpenUrlPolicyReason::kDisallowedPathShape;
  }

  if (fallback_reason) {
    const std::string_view base_host =
        allowed_host ? host : std::string_view(domain_and_registry);
    return {OpenUrlPolicyAction::kFallbackToSearch,
            BuildSanitizedFallbackQuery(base_host, url.path()),
            *fallback_reason};
  }

  return {OpenUrlPolicyAction::kAllow, {}, OpenUrlPolicyReason::kAllowed};
}

}  // namespace ttc

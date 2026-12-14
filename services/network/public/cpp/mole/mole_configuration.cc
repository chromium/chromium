// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/network/public/cpp/mole/mole_configuration.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "net/base/url_util.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace network::mole {

namespace {

bool IsValidCiphersuite(std::string_view ciphersuite) {
  if (ciphersuite.empty() ||
      ciphersuite.size() > kMaxConfigurationFieldLength) {
    return false;
  }
  return std::ranges::all_of(ciphersuite, [](char c) {
    const auto byte = static_cast<unsigned char>(c);
    return byte >= 0x21 && byte <= 0x7E;
  });
}

// Reject ASCII control characters and whitespace before GURL parsing, because
// WHATWG URL canonicalization silently trims leading/trailing C0 controls and
// spaces, deletes embedded TAB/CR/LF, and percent-encodes embedded spaces and
// path controls.
bool HasControlOrWhitespace(std::string_view value) {
  return std::ranges::any_of(value, [](char c) {
    const auto byte = static_cast<unsigned char>(c);
    return byte <= 0x20 || byte == 0x7F;
  });
}

bool IsValidCredentialKeyFields(uint16_t credential_type,
                                std::string_view ciphersuite,
                                const std::vector<uint8_t>& public_key,
                                const std::vector<uint8_t>& credential_context,
                                uint8_t balance_width) {
  if (credential_type == 0) {
    return false;
  }
  if (!IsValidCiphersuite(ciphersuite)) {
    return false;
  }
  if (public_key.empty() || public_key.size() > kMaxConfigurationFieldLength) {
    return false;
  }
  if (credential_context.empty() ||
      credential_context.size() > kMaxConfigurationFieldLength) {
    return false;
  }
  if (balance_width < kMinBalanceWidth || balance_width > kMaxBalanceWidth) {
    return false;
  }
  return true;
}

bool IsValidModeratorFields(
    const url::Origin& moderator_origin,
    const GURL& issue_url,
    const GURL& present_url,
    const GURL& finalize_url,
    const std::vector<MoleCredentialKey>& credential_keys) {
  if (!IsAllowedMoleOrigin(moderator_origin) || !IsAllowedMoleUrl(issue_url) ||
      !IsAllowedMoleUrl(present_url) || !IsAllowedMoleUrl(finalize_url)) {
    return false;
  }
  // An HTTPS moderator must not delegate issuance, presentation, or
  // finalization to a plaintext loopback HTTP endpoint.
  if (moderator_origin.scheme() == url::kHttpsScheme &&
      (!issue_url.SchemeIs(url::kHttpsScheme) ||
       !present_url.SchemeIs(url::kHttpsScheme) ||
       !finalize_url.SchemeIs(url::kHttpsScheme))) {
    return false;
  }
  if (credential_keys.empty() ||
      credential_keys.size() > kMaxCredentialKeysPerModerator) {
    return false;
  }
  for (size_t i = 0; i < credential_keys.size(); ++i) {
    const MoleCredentialKey& key = credential_keys[i];
    if (!IsValidCredentialKeyFields(key.credential_type(), key.ciphersuite(),
                                    key.public_key(), key.credential_context(),
                                    key.balance_width())) {
      return false;
    }
    for (size_t j = 0; j < i; ++j) {
      const MoleCredentialKey& existing = credential_keys[j];
      const bool same_suite =
          existing.credential_type() == key.credential_type() &&
          existing.ciphersuite() == key.ciphersuite();
      if (same_suite && existing.public_key() == key.public_key() &&
          existing.credential_context() == key.credential_context()) {
        return false;
      }
      // At most one issuance key per `(credential_type, ciphersuite)` pair.
      if (same_suite && existing.issuance() && key.issuance()) {
        return false;
      }
    }
  }
  return true;
}

}  // namespace

// static
std::optional<MoleCredentialKey> MoleCredentialKey::Create(
    uint16_t credential_type,
    std::string ciphersuite,
    std::vector<uint8_t> public_key,
    std::vector<uint8_t> credential_context,
    uint8_t balance_width,
    bool issuance) {
  if (!IsValidCredentialKeyFields(credential_type, ciphersuite, public_key,
                                  credential_context, balance_width)) {
    return std::nullopt;
  }
  return MoleCredentialKey(credential_type, std::move(ciphersuite),
                           std::move(public_key), std::move(credential_context),
                           balance_width, issuance);
}

MoleCredentialKey::MoleCredentialKey(uint16_t credential_type,
                                     std::string ciphersuite,
                                     std::vector<uint8_t> public_key,
                                     std::vector<uint8_t> credential_context,
                                     uint8_t balance_width,
                                     bool issuance)
    : credential_type_(credential_type),
      ciphersuite_(std::move(ciphersuite)),
      public_key_(std::move(public_key)),
      credential_context_(std::move(credential_context)),
      balance_width_(balance_width),
      issuance_(issuance) {}

MoleCredentialKey::MoleCredentialKey(const MoleCredentialKey&) = default;
MoleCredentialKey& MoleCredentialKey::operator=(const MoleCredentialKey&) =
    default;
MoleCredentialKey::MoleCredentialKey(MoleCredentialKey&&) noexcept = default;
MoleCredentialKey& MoleCredentialKey::operator=(MoleCredentialKey&&) = default;
MoleCredentialKey::~MoleCredentialKey() = default;

// static
std::optional<MoleModeratorConfiguration> MoleModeratorConfiguration::Create(
    url::Origin moderator_origin,
    GURL issue_url,
    GURL present_url,
    GURL finalize_url,
    std::vector<MoleCredentialKey> credential_keys) {
  if (!IsValidModeratorFields(moderator_origin, issue_url, present_url,
                              finalize_url, credential_keys)) {
    return std::nullopt;
  }
  return MoleModeratorConfiguration(
      std::move(moderator_origin), std::move(issue_url), std::move(present_url),
      std::move(finalize_url), std::move(credential_keys));
}

MoleModeratorConfiguration::MoleModeratorConfiguration(
    url::Origin moderator_origin,
    GURL issue_url,
    GURL present_url,
    GURL finalize_url,
    std::vector<MoleCredentialKey> credential_keys)
    : moderator_origin_(std::move(moderator_origin)),
      issue_url_(std::move(issue_url)),
      present_url_(std::move(present_url)),
      finalize_url_(std::move(finalize_url)),
      credential_keys_(std::move(credential_keys)) {}

MoleModeratorConfiguration::MoleModeratorConfiguration(
    const MoleModeratorConfiguration&) = default;
MoleModeratorConfiguration& MoleModeratorConfiguration::operator=(
    const MoleModeratorConfiguration&) = default;
MoleModeratorConfiguration::MoleModeratorConfiguration(
    MoleModeratorConfiguration&&) noexcept = default;
MoleModeratorConfiguration& MoleModeratorConfiguration::operator=(
    MoleModeratorConfiguration&&) = default;
MoleModeratorConfiguration::~MoleModeratorConfiguration() = default;

const MoleCredentialKey* MoleModeratorConfiguration::FindIssuanceKey() const {
  for (const MoleCredentialKey& key : credential_keys_) {
    if (key.issuance()) {
      return &key;
    }
  }
  return nullptr;
}

// static
std::optional<MoleConfigurationBundle> MoleConfigurationBundle::Create(
    std::vector<MoleModeratorConfiguration> moderators) {
  std::vector<std::pair<url::Origin, MoleModeratorConfiguration>> entries;
  entries.reserve(moderators.size());
  for (MoleModeratorConfiguration& moderator : moderators) {
    if (!IsValidModeratorFields(moderator.moderator_origin(),
                                moderator.issue_url(), moderator.present_url(),
                                moderator.finalize_url(),
                                moderator.credential_keys())) {
      return std::nullopt;
    }
    url::Origin key = moderator.moderator_origin();
    entries.emplace_back(std::move(key), std::move(moderator));
  }

  std::sort(entries.begin(), entries.end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });
  for (size_t i = 1; i < entries.size(); ++i) {
    if (entries[i - 1].first == entries[i].first) {
      return std::nullopt;
    }
  }

  return MoleConfigurationBundle(
      base::flat_map<url::Origin, MoleModeratorConfiguration>(
          base::sorted_unique, std::move(entries)));
}

MoleConfigurationBundle::MoleConfigurationBundle() = default;
MoleConfigurationBundle::MoleConfigurationBundle(
    base::flat_map<url::Origin, MoleModeratorConfiguration> moderators)
    : moderators_(std::move(moderators)) {}
MoleConfigurationBundle::MoleConfigurationBundle(
    const MoleConfigurationBundle&) = default;
MoleConfigurationBundle& MoleConfigurationBundle::operator=(
    const MoleConfigurationBundle&) = default;
MoleConfigurationBundle::MoleConfigurationBundle(
    MoleConfigurationBundle&&) noexcept = default;
MoleConfigurationBundle& MoleConfigurationBundle::operator=(
    MoleConfigurationBundle&&) = default;
MoleConfigurationBundle::~MoleConfigurationBundle() = default;

const MoleModeratorConfiguration* MoleConfigurationBundle::FindModerator(
    const url::Origin& moderator_origin) const {
  if (!IsAllowedMoleOrigin(moderator_origin)) {
    return nullptr;
  }
  auto it = moderators_.find(moderator_origin);
  if (it == moderators_.end()) {
    return nullptr;
  }
  return &it->second;
}

bool IsAllowedMoleOrigin(const url::Origin& origin) {
  if (origin.opaque() || origin.port() == 0) {
    return false;
  }
  const GURL url = origin.GetURL();
  if (!url.is_valid() || url.spec().size() > kMaxMoleUrlLength) {
    return false;
  }
  if (origin.scheme() == url::kHttpsScheme) {
    return true;
  }
  return origin.scheme() == url::kHttpScheme && net::IsLocalhost(url);
}

std::optional<url::Origin> ParseAllowedMoleOrigin(std::string_view raw_origin) {
  std::optional<GURL> url = ParseAllowedMoleUrl(raw_origin);
  if (!url.has_value()) {
    return std::nullopt;
  }
  const size_t scheme_sep = raw_origin.find("://");
  if (scheme_sep == std::string_view::npos) {
    return std::nullopt;
  }
  const std::string_view after_scheme = raw_origin.substr(scheme_sep + 3);
  if (after_scheme.find_first_of("@\\") != std::string_view::npos) {
    return std::nullopt;
  }
  const size_t slash_pos = after_scheme.find('/');
  if (slash_pos != std::string_view::npos &&
      slash_pos != after_scheme.size() - 1) {
    return std::nullopt;
  }
  url::Origin origin = url::Origin::Create(*url);
  if (!IsAllowedMoleOrigin(origin) || *url != origin.GetURL()) {
    return std::nullopt;
  }
  return origin;
}

bool IsAllowedMoleUrl(const GURL& url) {
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() || !url.has_host() ||
      url.EffectiveIntPort() == 0 || url.has_username() || url.has_password() ||
      url.has_query() || url.has_ref() ||
      url.spec().size() > kMaxMoleUrlLength) {
    return false;
  }

  return url.SchemeIs(url::kHttpsScheme) || net::IsLocalhost(url);
}

std::optional<GURL> ParseAllowedMoleUrl(std::string_view raw_url) {
  if (raw_url.empty() || raw_url.size() > kMaxMoleUrlLength ||
      HasControlOrWhitespace(raw_url)) {
    return std::nullopt;
  }
  GURL url(raw_url);
  if (!IsAllowedMoleUrl(url)) {
    return std::nullopt;
  }
  return url;
}

}  // namespace network::mole

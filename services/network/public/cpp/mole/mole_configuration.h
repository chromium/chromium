// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_NETWORK_PUBLIC_CPP_MOLE_MOLE_CONFIGURATION_H_
#define SERVICES_NETWORK_PUBLIC_CPP_MOLE_MOLE_CONFIGURATION_H_

// Shared configuration types and origin/URL validation helpers for Moderation
// of unLinkable Endorsements (MOLE). Defines the immutable representation of
// trusted moderator configurations passed from the browser process to the
// Network Service over Mojo and the shared origin/URL rules enforced across
// MOLE configuration parsing, Mojo deserialization, challenge parsing, storage,
// and sidecar requests.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/component_export.h"
#include "base/containers/flat_map.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace network::mole {

inline constexpr uint8_t kMinBalanceWidth = 16;
inline constexpr uint8_t kMaxBalanceWidth = 64;
// Defensive length cap for moderator origins and endpoint URL strings.
inline constexpr size_t kMaxMoleUrlLength = 2048;
// Defensive per-moderator and per-field caps for configuration validation.
inline constexpr size_t kMaxCredentialKeysPerModerator = 4;
inline constexpr size_t kMaxConfigurationFieldLength = 4096;

// Immutable cryptographic key configuration for issuing and spending MOLE
// credentials.
class COMPONENT_EXPORT(NETWORK_CPP_BASE) MoleCredentialKey {
 public:
  // Validates all cryptographic key invariants (`credential_type != 0`,
  // non-empty bounded fields, and `balance_width` in `[kMinBalanceWidth,
  // kMaxBalanceWidth]`) and returns `std::nullopt` on failure.
  static std::optional<MoleCredentialKey> Create(
      uint16_t credential_type,
      std::string ciphersuite,
      std::vector<uint8_t> public_key,
      std::vector<uint8_t> credential_context,
      uint8_t balance_width,
      bool issuance);

  MoleCredentialKey(const MoleCredentialKey&);
  MoleCredentialKey& operator=(const MoleCredentialKey&);
  MoleCredentialKey(MoleCredentialKey&&) noexcept;
  MoleCredentialKey& operator=(MoleCredentialKey&&);
  ~MoleCredentialKey();

  friend bool operator==(const MoleCredentialKey&,
                         const MoleCredentialKey&) = default;

  // Two-byte unsigned integer identifying the MOLE Credential Type (non-zero;
  // e.g., 1 for EC-ACT).
  uint16_t credential_type() const { return credential_type_; }
  // Cryptographic parameter set scoped to `credential_type` (e.g.,
  // "P256-SHA256").
  const std::string& ciphersuite() const { return ciphersuite_; }
  const std::vector<uint8_t>& public_key() const { return public_key_; }
  const std::vector<uint8_t>& credential_context() const {
    return credential_context_;
  }
  // Per-key cryptographic balance bit-width (must be in [kMinBalanceWidth,
  // kMaxBalanceWidth]), set in the moderator configuration.
  uint8_t balance_width() const { return balance_width_; }
  // Whether this key is used for new credential issuance. False indicates a
  // retiring key that remains valid for presentation and updates and must not
  // be used for new issuance.
  bool issuance() const { return issuance_; }

 private:
  MoleCredentialKey(uint16_t credential_type,
                    std::string ciphersuite,
                    std::vector<uint8_t> public_key,
                    std::vector<uint8_t> credential_context,
                    uint8_t balance_width,
                    bool issuance);

  uint16_t credential_type_ = 0;
  std::string ciphersuite_;
  std::vector<uint8_t> public_key_;
  std::vector<uint8_t> credential_context_;
  uint8_t balance_width_ = 0;
  bool issuance_ = false;
};

// Immutable configuration for a single trusted MOLE moderator,
// identified by origin.
class COMPONENT_EXPORT(NETWORK_CPP_BASE) MoleModeratorConfiguration {
 public:
  // Validates `moderator_origin`, endpoint URLs (rejecting HTTPS -> HTTP
  // downgrade), and `credential_keys` (non-empty, bounded, valid keys, no
  // duplicates, and at most one `issuance == true` key per `(credential_type,
  // ciphersuite)` pair).
  static std::optional<MoleModeratorConfiguration> Create(
      url::Origin moderator_origin,
      GURL issue_url,
      GURL present_url,
      GURL finalize_url,
      std::vector<MoleCredentialKey> credential_keys);

  MoleModeratorConfiguration(const MoleModeratorConfiguration&);
  MoleModeratorConfiguration& operator=(const MoleModeratorConfiguration&);
  MoleModeratorConfiguration(MoleModeratorConfiguration&&) noexcept;
  MoleModeratorConfiguration& operator=(MoleModeratorConfiguration&&);
  ~MoleModeratorConfiguration();

  friend bool operator==(const MoleModeratorConfiguration&,
                         const MoleModeratorConfiguration&) = default;

  const url::Origin& moderator_origin() const { return moderator_origin_; }
  const GURL& issue_url() const { return issue_url_; }
  const GURL& present_url() const { return present_url_; }
  const GURL& finalize_url() const { return finalize_url_; }
  // Active credential keys published for this moderator to support key and
  // context rotation.
  const std::vector<MoleCredentialKey>& credential_keys() const {
    return credential_keys_;
  }

  // Returns the first active key with `issuance() == true`, or nullptr if all
  // keys are retiring (`issuance() == false`) and must not be used for new
  // issuance.
  // TODO(crbug.com/592296875): Filter by supported `(credential_type,
  // ciphersuite)` once multiple credential types are supported.
  const MoleCredentialKey* FindIssuanceKey() const;

 private:
  MoleModeratorConfiguration(url::Origin moderator_origin,
                             GURL issue_url,
                             GURL present_url,
                             GURL finalize_url,
                             std::vector<MoleCredentialKey> credential_keys);

  url::Origin moderator_origin_;
  GURL issue_url_;
  GURL present_url_;
  GURL finalize_url_;
  std::vector<MoleCredentialKey> credential_keys_;
};

// Immutable validated MOLE configuration bundle delivered from the browser
// process to the Network Service.
class COMPONENT_EXPORT(NETWORK_CPP_BASE) MoleConfigurationBundle {
 public:
  // Validates per-moderator invariants and uniqueness of `moderator_origin`,
  // returning `std::nullopt` on failure.
  static std::optional<MoleConfigurationBundle> Create(
      std::vector<MoleModeratorConfiguration> moderators);

  MoleConfigurationBundle();
  MoleConfigurationBundle(const MoleConfigurationBundle&);
  MoleConfigurationBundle& operator=(const MoleConfigurationBundle&);
  MoleConfigurationBundle(MoleConfigurationBundle&&) noexcept;
  MoleConfigurationBundle& operator=(MoleConfigurationBundle&&);
  ~MoleConfigurationBundle();

  friend bool operator==(const MoleConfigurationBundle&,
                         const MoleConfigurationBundle&) = default;

  const base::flat_map<url::Origin, MoleModeratorConfiguration>& moderators()
      const {
    return moderators_;
  }

  // Looks up a moderator by origin. Returns nullptr if `moderator_origin` is
  // disallowed or not present.
  const MoleModeratorConfiguration* FindModerator(
      const url::Origin& moderator_origin) const;

 private:
  explicit MoleConfigurationBundle(
      base::flat_map<url::Origin, MoleModeratorConfiguration> moderators);

  base::flat_map<url::Origin, MoleModeratorConfiguration> moderators_;
};

// Returns whether `origin` is an allowed MOLE moderator origin: a non-opaque
// `https://` or loopback `http://` (`net::IsLocalhost`) origin with a non-zero
// port whose canonical URL length is within `kMaxMoleUrlLength`.
COMPONENT_EXPORT(NETWORK_CPP_BASE)
bool IsAllowedMoleOrigin(const url::Origin& origin);

// Parses and validates a raw origin string into a `url::Origin` satisfying
// `IsAllowedMoleOrigin` (rejecting non-root paths, credentials, queries,
// fragments, and ASCII control/whitespace characters).
COMPONENT_EXPORT(NETWORK_CPP_BASE)
std::optional<url::Origin> ParseAllowedMoleOrigin(std::string_view raw_origin);

// Returns whether `url` is an allowed MOLE URL (challenge URL or endpoint): an
// `https://` or loopback `http://` (`net::IsLocalhost`) URL with a non-zero
// port, without credentials, query strings, or fragments, and within
// `kMaxMoleUrlLength`.
COMPONENT_EXPORT(NETWORK_CPP_BASE)
bool IsAllowedMoleUrl(const GURL& url);

// Parses and validates a raw MOLE URL string into a `GURL` satisfying
// `IsAllowedMoleUrl` (rejecting ASCII control/whitespace characters).
COMPONENT_EXPORT(NETWORK_CPP_BASE)
std::optional<GURL> ParseAllowedMoleUrl(std::string_view raw_url);

}  // namespace network::mole

#endif  // SERVICES_NETWORK_PUBLIC_CPP_MOLE_MOLE_CONFIGURATION_H_

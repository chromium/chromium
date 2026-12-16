// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_COMMON_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_POLICY_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_COMMON_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_POLICY_H_

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "url/origin.h"

namespace password_manager {

// Identifies the remote actor requesting credential sharing.
//
// In standard production use (when no Finch overrides are set), the actor type
// is determined by matching the caller's HTTPS origin against the built-in
// allowlist for each actor. When Finch per-actor `"allowed_hosts"` lists in
// `gemini_config_json` or `search_config_json` are provided, those overrides
// take precedence over (and augment or remap) the compiled-in default origins.
enum class RemoteActorType {
  kGemini,
  kSearch,
  kMaxValue = kSearch,
};

inline constexpr auto kAllRemoteActorTypes = std::to_array<RemoteActorType>({
    RemoteActorType::kGemini,
    RemoteActorType::kSearch,
});

// Returns the raw Finch JSON configuration string (`gemini_config_json` or
// `search_config_json`) for `actor_type`.
std::string GetRemoteActorConfigJson(RemoteActorType actor_type);

// Returns the `RemoteActorType` mapped to `origin`, or `std::nullopt` if
// remote actor credential sharing is disabled or `origin` is not allowlisted
// for any actor.
std::optional<RemoteActorType> GetRemoteActorTypeForOrigin(
    const url::Origin& origin);

// Returns true if remote actor credential sharing is allowed for `origin`.
bool IsRemoteActorCredentialSharingAllowedForOrigin(const url::Origin& origin);

// Returns true if manual authentication is enabled for `actor_type`.
bool IsRemoteActorManualAuthenticationEnabledForActor(
    RemoteActorType actor_type);

// Inclusive length limits for remote actor credential sharing identifiers
// (`gaia_id`, `domain`, `task_id`) and credential fields.
inline constexpr size_t kMaxRemoteActorIdentifierLength = 255;
inline constexpr size_t kMaxSaveAgentPasswordCredentialFieldLength = 1024;

// Parses a target domain or HTTPS URL/origin argument into a canonical
// non-opaque HTTPS `url::Origin`. Rejects empty, NUL, ASCII-whitespace,
// malformed/scheme-relative, non-HTTPS, userinfo, IP-address, localhost, and
// trailing-dot inputs. Does not perform Google/Gaia domain filtering (see
// `GetOriginFromDomainOrOrigin()` in `remote_actor_utils.h`).
std::optional<url::Origin> ParseRemoteActorTargetOrigin(
    std::string_view domain_or_origin);

// Validates bounds, target flags, and character restrictions (printable
// non-whitespace ASCII for `gaia_id`/`task_id`, valid non-IP/non-localhost
// HTTPS bare-domain or URL for `domain`, and no embedded NUL for
// `username`/`password`) for `SaveAgentPassword()` arguments. Shared between
// the renderer JS binding (which rejects with a `TypeError`) and the browser
// Mojo receiver (which reports a bad message) so both layers enforce identical
// limits.
bool AreSaveAgentPasswordArgumentsValid(
    std::string_view gaia_id,
    std::string_view domain,
    std::u16string_view username,
    std::u16string_view password,
    bool save_to_passbox,
    bool save_to_gpm,
    std::optional<std::string_view> task_id);

// Validates bounds and character restrictions (printable non-whitespace ASCII
// for `gaia_id`/`task_id`, and valid non-IP/non-localhost HTTPS bare-domain or
// URL for `domain`) for `RequestAgentManualAuthentication()` arguments. Shared
// between the renderer JS binding (which rejects with a `TypeError`) and the
// browser Mojo receiver (which reports a bad message) so both layers enforce
// identical limits.
bool AreManualAuthenticationArgumentsValid(std::string_view gaia_id,
                                           std::string_view domain,
                                           std::string_view task_id);

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_COMMON_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_POLICY_H_

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_COMMON_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_POLICY_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_COMMON_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_POLICY_H_

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

#include "url/origin.h"

namespace password_manager {

// Identifies the remote actor requesting credential sharing.
//
// The actor type is determined by matching the caller's HTTPS origin against
// the compiled-in allowlist for each actor.
enum class RemoteActorType {
  kGemini,
  kSearch,
  kMaxValue = kSearch,
};

inline constexpr auto kAllRemoteActorTypes = std::to_array<RemoteActorType>({
    RemoteActorType::kGemini,
    RemoteActorType::kSearch,
});

// Returns the `RemoteActorType` mapped to `origin`, or `std::nullopt` if
// remote actor credential sharing is disabled or `origin` is not allowlisted
// for any actor.
std::optional<RemoteActorType> GetRemoteActorTypeForOrigin(
    const url::Origin& origin);

// Returns true if remote actor credential sharing is allowed for `origin`.
bool IsRemoteActorCredentialSharingAllowedForOrigin(const url::Origin& origin);

// Returns true if `origin` is allowed to embed a `https://search.google.com`
// direct child iframe that invokes `chrome.requestAgentAuthentication()` or
// `chrome.requestAgentManualAuthentication()`. Strictly matches
// `https://www.google.com` and the compiled-in corp/staging Search embedder
// origins (default HTTPS port 443, non-opaque).
bool IsAllowedSearchIframeEmbedderOrigin(const url::Origin& origin);

// Returns true if a direct child iframe with `origin` embedded in
// `parent_origin` satisfies the origin-pair policy for isolated Search
// iframes: non-opaque `origin`, `IsAllowedSearchIframeEmbedderOrigin` for
// `parent_origin`, distinct from `parent_origin`, and
// `RemoteActorType::kSearch` enabled for `origin`.
bool IsAllowedSearchSubframeOriginPair(const url::Origin& origin,
                                       const url::Origin& parent_origin);

// Returns true if manual authentication is enabled for `actor_type`.
bool IsRemoteActorManualAuthenticationEnabledForActor(
    RemoteActorType actor_type);

// Returns the compiled-in remote actor origins that require a dedicated
// renderer process on Desktop (for enabled actor types, when origin isolation
// is enabled).
std::vector<url::Origin> GetRemoteActorOriginsRequiringDedicatedProcess();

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

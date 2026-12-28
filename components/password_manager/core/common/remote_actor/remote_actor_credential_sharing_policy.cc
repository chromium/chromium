// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "net/base/url_util.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace password_manager {

namespace {

using ActorByOriginMap = base::flat_map<url::Origin, RemoteActorType>;

const ActorByOriginMap& GetActorByOrigin() {
  static const base::NoDestructor<ActorByOriginMap> kActorByOrigin({
      {url::Origin::Create(GURL("https://gemini.google.com")),
       RemoteActorType::kGemini},
      {url::Origin::Create(GURL("https://gemini.corp.google.com")),
       RemoteActorType::kGemini},
      {url::Origin::Create(GURL("https://gemini-preprod.corp.google.com")),
       RemoteActorType::kGemini},
      {url::Origin::Create(GURL("https://gemini-staging.corp.google.com")),
       RemoteActorType::kGemini},
      {url::Origin::Create(GURL("https://gemini-autopush.corp.google.com")),
       RemoteActorType::kGemini},
      {url::Origin::Create(GURL("https://search.google.com")),
       RemoteActorType::kSearch},
  });
  return *kActorByOrigin;
}
static_assert(kAllRemoteActorTypes.size() ==
              static_cast<size_t>(RemoteActorType::kMaxValue) + 1);

bool IsActorTypeEnabled(RemoteActorType actor_type) {
  switch (actor_type) {
    case RemoteActorType::kGemini:
      return features::RemoteActorCredentialSharingGeminiEnabled();
    case RemoteActorType::kSearch:
      return features::RemoteActorCredentialSharingSearchEnabled();
  }
  NOTREACHED();
}

bool IsValidIdentifier(std::string_view value) {
  return !value.empty() && value.size() <= kMaxRemoteActorIdentifierLength &&
         std::ranges::all_of(value, [](char c) {
           return base::IsAsciiPrintable(c) && !base::IsAsciiWhitespace(c);
         });
}

// Validates a target domain or HTTPS URL/origin argument before crossing IPC.
bool IsValidDomainArgument(std::string_view value) {
  return IsValidIdentifier(value) &&
         ParseRemoteActorTargetOrigin(value).has_value();
}

}  // namespace

std::optional<url::Origin> ParseRemoteActorTargetOrigin(
    std::string_view domain_or_origin) {
  if (domain_or_origin.empty() || domain_or_origin.contains('\0') ||
      std::ranges::any_of(domain_or_origin, &base::IsAsciiWhitespace<char>)) {
    return std::nullopt;
  }

  const bool has_scheme_separator =
      domain_or_origin.contains(url::kStandardSchemeSeparator);
  if (!has_scheme_separator &&
      (domain_or_origin.starts_with('/') ||
       domain_or_origin.starts_with('\\') || domain_or_origin.contains(":/") ||
       domain_or_origin.contains(":\\"))) {
    return std::nullopt;
  }

  const GURL url =
      has_scheme_separator
          ? GURL(domain_or_origin)
          : GURL(base::StrCat({url::kHttpsScheme, url::kStandardSchemeSeparator,
                               domain_or_origin}));
  if (!url.is_valid() || !url.SchemeIs(url::kHttpsScheme) ||
      url.has_username() || url.has_password() || url.HostIsIPAddress() ||
      net::IsLocalhost(url)) {
    return std::nullopt;
  }

  const std::string_view host = url.host();
  if (host.empty() || host.ends_with('.')) {
    return std::nullopt;
  }

  url::Origin origin = url::Origin::Create(url);
  if (origin.opaque()) {
    return std::nullopt;
  }
  return origin;
}

std::optional<RemoteActorType> GetRemoteActorTypeForOrigin(
    const url::Origin& origin) {
  if (!features::RemoteActorCredentialSharingEnabled() ||
      origin.scheme() != url::kHttpsScheme) {
    return std::nullopt;
  }

  const ActorByOriginMap& actor_by_origin = GetActorByOrigin();
  auto it = actor_by_origin.find(origin);
  if (it == actor_by_origin.end() || !IsActorTypeEnabled(it->second)) {
    return std::nullopt;
  }
  return it->second;
}

bool IsRemoteActorCredentialSharingAllowedForOrigin(const url::Origin& origin) {
  return GetRemoteActorTypeForOrigin(origin).has_value();
}

bool IsAllowedSearchIframeEmbedderOrigin(const url::Origin& origin) {
  static const base::NoDestructor<std::array<url::Origin, 4>>
      kAllowedEmbedderOrigins({
          url::Origin::Create(GURL("https://www.google.com")),
          url::Origin::Create(GURL("https://gws-prod.corp.google.com")),
          url::Origin::Create(GURL("https://search-latest.corp.google.com")),
          url::Origin::Create(GURL("https://search-stable.corp.google.com")),
      });
  return !origin.opaque() &&
         std::ranges::contains(*kAllowedEmbedderOrigins, origin);
}

bool IsAllowedSearchSubframeOriginPair(const url::Origin& origin,
                                       const url::Origin& parent_origin) {
  return !origin.opaque() &&
         IsAllowedSearchIframeEmbedderOrigin(parent_origin) &&
         origin != parent_origin &&
         GetRemoteActorTypeForOrigin(origin) == RemoteActorType::kSearch;
}

bool IsRemoteActorManualAuthenticationEnabledForActor(
    RemoteActorType actor_type) {
  switch (actor_type) {
    case RemoteActorType::kGemini:
      return features::RemoteActorManualAuthenticationGeminiEnabled();
    case RemoteActorType::kSearch:
      return features::RemoteActorManualAuthenticationSearchEnabled();
  }
  NOTREACHED();
}

std::vector<url::Origin> GetRemoteActorOriginsRequiringDedicatedProcess() {
  std::vector<url::Origin> origins;
  if (!features::RemoteActorCredentialSharingOriginIsolationEnabled()) {
    return origins;
  }
  for (const auto& [origin, actor_type] : GetActorByOrigin()) {
    if (IsActorTypeEnabled(actor_type)) {
      origins.push_back(origin);
    }
  }
  return origins;
}

bool AreSaveAgentPasswordArgumentsValid(
    std::string_view gaia_id,
    std::string_view domain,
    std::u16string_view username,
    std::u16string_view password,
    bool save_to_passbox,
    bool save_to_gpm,
    std::optional<std::string_view> task_id) {
  if (!save_to_passbox && !save_to_gpm) {
    return false;
  }
  if (save_to_passbox && (!task_id.has_value() || task_id->empty())) {
    return false;
  }
  if (task_id.has_value() && !task_id->empty() &&
      !IsValidIdentifier(*task_id)) {
    return false;
  }
  return IsValidIdentifier(gaia_id) && IsValidDomainArgument(domain) &&
         username.size() <= kMaxSaveAgentPasswordCredentialFieldLength &&
         !password.empty() &&
         password.size() <= kMaxSaveAgentPasswordCredentialFieldLength &&
         !username.contains(u'\0') && !password.contains(u'\0');
}

bool AreManualAuthenticationArgumentsValid(std::string_view gaia_id,
                                           std::string_view domain,
                                           std::string_view task_id) {
  return IsValidIdentifier(gaia_id) && IsValidDomainArgument(domain) &&
         IsValidIdentifier(task_id);
}

}  // namespace password_manager

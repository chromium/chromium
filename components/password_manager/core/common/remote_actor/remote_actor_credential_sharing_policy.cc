// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/json/json_reader.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "base/values.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "net/base/url_util.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace password_manager {

namespace {

using ActorByOriginMap = base::flat_map<url::Origin, RemoteActorType>;

constexpr char kAllowedHostsJsonKey[] = "allowed_hosts";

static_assert(kAllRemoteActorTypes.size() ==
              static_cast<size_t>(RemoteActorType::kMaxValue) + 1);

std::optional<RemoteActorType> FindActorTypeForOrigin(
    const ActorByOriginMap& actor_by_origin,
    const url::Origin& origin) {
  auto it = actor_by_origin.find(origin);
  return it != actor_by_origin.end() ? std::optional(it->second) : std::nullopt;
}

bool IsActorTypeEnabled(RemoteActorType actor_type) {
  switch (actor_type) {
    case RemoteActorType::kGemini:
      return features::RemoteActorCredentialSharingGeminiEnabled();
    case RemoteActorType::kSearch:
      return features::RemoteActorCredentialSharingSearchEnabled();
  }
  NOTREACHED();
}

// Parses `entry` (either a full HTTPS URL like "https://www.google.com" or a
// bare hostname like "www.google.com") into an HTTPS `url::Origin`. Rejects
// non-HTTPS schemes, opaque origins, leading/extra slashes, user/password
// credentials, paths, queries, and fragments.
std::optional<url::Origin> ParseHttpsOriginOrHost(std::string_view entry) {
  std::string_view trimmed = base::TrimWhitespaceASCII(entry, base::TRIM_ALL);
  if (trimmed.empty()) {
    return std::nullopt;
  }

  std::string normalized_input =
      base::StartsWith(trimmed, "https://",
                       base::CompareCase::INSENSITIVE_ASCII)
          ? std::string(trimmed)
          : base::StrCat(
                {url::kHttpsScheme, url::kStandardSchemeSeparator, trimmed});
  GURL candidate_url(normalized_input);
  if (!candidate_url.is_valid() || !candidate_url.SchemeIs(url::kHttpsScheme)) {
    return std::nullopt;
  }

  url::Origin candidate_origin = url::Origin::Create(candidate_url);
  if (candidate_origin.opaque() || candidate_url != candidate_origin.GetURL() ||
      !base::EqualsCaseInsensitiveASCII(normalized_input,
                                        candidate_origin.Serialize())) {
    return std::nullopt;
  }
  return candidate_origin;
}

void AddConfiguredAllowedOriginsForActor(RemoteActorType actor_type,
                                         std::string_view raw_json,
                                         ActorByOriginMap& actor_by_origin) {
  if (raw_json.empty()) {
    return;
  }
  std::optional<base::DictValue> actor_dict =
      base::JSONReader::ReadDict(raw_json, base::JSON_PARSE_RFC);
  if (!actor_dict) {
    return;
  }
  const base::ListValue* allowed_hosts =
      actor_dict->FindList(kAllowedHostsJsonKey);
  if (!allowed_hosts) {
    return;
  }

  for (const base::Value& entry : *allowed_hosts) {
    if (!entry.is_string()) {
      continue;
    }
    if (std::optional<url::Origin> candidate_origin =
            ParseHttpsOriginOrHost(entry.GetString())) {
      actor_by_origin.try_emplace(std::move(*candidate_origin), actor_type);
    }
  }
}

ActorByOriginMap ParseConfiguredAllowedOrigins(
    std::string_view gemini_raw_json,
    std::string_view search_raw_json) {
  ActorByOriginMap actor_by_origin;
  AddConfiguredAllowedOriginsForActor(RemoteActorType::kGemini, gemini_raw_json,
                                      actor_by_origin);
  AddConfiguredAllowedOriginsForActor(RemoteActorType::kSearch, search_raw_json,
                                      actor_by_origin);
  return actor_by_origin;
}

std::optional<RemoteActorType> GetConfiguredActorTypeForOrigin(
    const url::Origin& origin) {
  static base::NoDestructor<base::Lock> cache_lock;
  static base::NoDestructor<std::string> cached_gemini_raw_json;
  static base::NoDestructor<std::string> cached_search_raw_json;
  static base::NoDestructor<ActorByOriginMap> cached_actor_by_origin;

  std::string gemini_raw_json =
      GetRemoteActorConfigJson(RemoteActorType::kGemini);
  std::string search_raw_json =
      GetRemoteActorConfigJson(RemoteActorType::kSearch);
  if (gemini_raw_json.empty() && search_raw_json.empty()) {
    return std::nullopt;
  }

  base::AutoLock auto_lock(*cache_lock);
  if (*cached_gemini_raw_json != gemini_raw_json ||
      *cached_search_raw_json != search_raw_json) {
    *cached_actor_by_origin =
        ParseConfiguredAllowedOrigins(gemini_raw_json, search_raw_json);
    *cached_gemini_raw_json = std::move(gemini_raw_json);
    *cached_search_raw_json = std::move(search_raw_json);
  }

  return FindActorTypeForOrigin(*cached_actor_by_origin, origin);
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

std::string GetRemoteActorConfigJson(RemoteActorType actor_type) {
  switch (actor_type) {
    case RemoteActorType::kGemini:
      return features::kRemoteActorGeminiConfigJson.Get();
    case RemoteActorType::kSearch:
      return features::kRemoteActorSearchConfigJson.Get();
  }
  NOTREACHED();
}

std::optional<RemoteActorType> GetRemoteActorTypeForOrigin(
    const url::Origin& origin) {
  if (!features::RemoteActorCredentialSharingEnabled() ||
      origin.scheme() != url::kHttpsScheme) {
    return std::nullopt;
  }

  std::optional<RemoteActorType> actor_type =
      GetConfiguredActorTypeForOrigin(origin);
  if (!actor_type.has_value()) {
    static const base::NoDestructor<ActorByOriginMap> kDefaultActorByOrigin({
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

    actor_type = FindActorTypeForOrigin(*kDefaultActorByOrigin, origin);
  }

  if (!actor_type.has_value() || !IsActorTypeEnabled(*actor_type)) {
    return std::nullopt;
  }
  return actor_type;
}

bool IsRemoteActorCredentialSharingAllowedForOrigin(const url::Origin& origin) {
  return GetRemoteActorTypeForOrigin(origin).has_value();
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

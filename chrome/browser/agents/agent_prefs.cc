// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_prefs.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/i18n/rtl.h"
#include "base/strings/string_util.h"
#include "base/values.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "net/base/url_util.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace agents::prefs {

bool IsValidHttpOrHttpsOrigin(const url::Origin& origin) {
  return !origin.opaque() && origin.port() != 0 &&
         (origin.scheme() == url::kHttpScheme ||
          origin.scheme() == url::kHttpsScheme);
}

namespace {

bool IsValidPortString(std::string_view port) {
  return !port.empty() && port.size() <= 5 &&
         std::ranges::all_of(port, base::IsAsciiDigit<char>);
}

std::vector<url::Origin> ReadOriginListPref(const PrefService* prefs,
                                            std::string_view pref_name) {
  std::vector<url::Origin> origins;
  if (!prefs) {
    return origins;
  }
  base::flat_set<url::Origin> seen;
  for (const base::Value& value : prefs->GetList(pref_name)) {
    if (!value.is_string()) {
      continue;
    }
    std::optional<url::Origin> parsed = ParseOriginSetting(value.GetString());
    if (!parsed || !seen.insert(*parsed).second) {
      continue;
    }
    origins.push_back(std::move(*parsed));
  }
  return origins;
}

void RemoveOriginFromListPref(PrefService* prefs,
                              std::string_view pref_name,
                              const url::Origin& origin) {
  if (!prefs || !IsValidHttpOrHttpsOrigin(origin)) {
    return;
  }
  const bool found =
      std::ranges::any_of(prefs->GetList(pref_name), [&](const base::Value& v) {
        if (!v.is_string()) {
          return false;
        }
        std::optional<url::Origin> parsed = ParseOriginSetting(v.GetString());
        return parsed.has_value() && *parsed == origin;
      });
  if (!found) {
    return;
  }
  ScopedListPrefUpdate update(prefs, pref_name);
  update->EraseIf([&](const base::Value& v) {
    if (!v.is_string()) {
      return false;
    }
    std::optional<url::Origin> parsed = ParseOriginSetting(v.GetString());
    return parsed.has_value() && *parsed == origin;
  });
}

void AddOriginToListPref(PrefService* prefs,
                         std::string_view pref_name,
                         const url::Origin& origin) {
  const std::string serialized = origin.Serialize();
  for (const base::Value& v : prefs->GetList(pref_name)) {
    if (v.is_string()) {
      std::optional<url::Origin> parsed = ParseOriginSetting(v.GetString());
      if (parsed.has_value() && *parsed == origin) {
        return;
      }
    }
  }
  ScopedListPrefUpdate update(prefs, pref_name);
  update->Append(serialized);
}

}  // namespace

void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterBooleanPref(kAgentsAutoApprovePermissions, false);
  registry->RegisterIntegerPref(kAgentsEntryPointPosition,
                                static_cast<int>(kDefaultEntryPointPosition));
  registry->RegisterIntegerPref(kAgentsLeftClickAction,
                                static_cast<int>(kDefaultLeftClickAction));
  registry->RegisterIntegerPref(kAgentsHoverBehavior,
                                static_cast<int>(kDefaultHoverBehavior));
  registry->RegisterIntegerPref(kAgentsHoverDelayMs, kDefaultHoverDelayMs);
  registry->RegisterIntegerPref(kAgentsFlyoutContent,
                                static_cast<int>(kDefaultFlyoutContent));
  registry->RegisterBooleanPref(kAgentsSidePanelRightAligned,
                                GetDefaultSidePanelRightAligned());
  registry->RegisterIntegerPref(kAgentsTabIndicatorStyle,
                                static_cast<int>(kDefaultTabIndicatorStyle));
  registry->RegisterBooleanPref(kAgentsShowNotificationCenterButton,
                                kDefaultShowNotificationCenterButton);
  registry->RegisterBooleanPref(kAgentsShowActuationOverlay,
                                kDefaultShowActuationOverlay);
  registry->RegisterListPref(kAgentsAlwaysAllowedOrigins);
  registry->RegisterListPref(kAgentsAlwaysDisallowedOrigins);
  registry->RegisterListPref(kAgentsUnpinnedExtensionIds);
}

EntryPointPosition GetEntryPointPosition(const PrefService* prefs) {
  if (!prefs) {
    return kDefaultEntryPointPosition;
  }
  const int value = prefs->GetInteger(kAgentsEntryPointPosition);
  if (value < 0 || value > static_cast<int>(EntryPointPosition::kMaxValue)) {
    return kDefaultEntryPointPosition;
  }
  return static_cast<EntryPointPosition>(value);
}

LeftClickAction GetLeftClickAction(const PrefService* prefs) {
  if (!prefs) {
    return kDefaultLeftClickAction;
  }
  const int value = prefs->GetInteger(kAgentsLeftClickAction);
  if (value < 0 || value > static_cast<int>(LeftClickAction::kMaxValue)) {
    return kDefaultLeftClickAction;
  }
  return static_cast<LeftClickAction>(value);
}

HoverBehavior GetHoverBehavior(const PrefService* prefs) {
  if (!prefs) {
    return kDefaultHoverBehavior;
  }
  const int value = prefs->GetInteger(kAgentsHoverBehavior);
  if (value < 0 || value > static_cast<int>(HoverBehavior::kMaxValue)) {
    return kDefaultHoverBehavior;
  }
  return static_cast<HoverBehavior>(value);
}

TabIndicatorStyle GetTabIndicatorStyle(const PrefService* prefs) {
  if (!prefs) {
    return kDefaultTabIndicatorStyle;
  }
  const int value = prefs->GetInteger(kAgentsTabIndicatorStyle);
  if (value < 0 || value > static_cast<int>(TabIndicatorStyle::kMaxValue)) {
    return kDefaultTabIndicatorStyle;
  }
  return static_cast<TabIndicatorStyle>(value);
}

FlyoutContent GetFlyoutContent(const PrefService* prefs) {
  if (!prefs) {
    return kDefaultFlyoutContent;
  }
  const int value = prefs->GetInteger(kAgentsFlyoutContent);
  if (value < 0 || value > static_cast<int>(FlyoutContent::kMaxValue)) {
    return kDefaultFlyoutContent;
  }
  return static_cast<FlyoutContent>(value);
}

base::TimeDelta GetHoverDelay(const PrefService* prefs) {
  if (!prefs) {
    return base::Milliseconds(kDefaultHoverDelayMs);
  }
  const int delay_ms =
      std::clamp(prefs->GetInteger(kAgentsHoverDelayMs), 0, kMaxHoverDelayMs);
  return base::Milliseconds(delay_ms);
}

bool GetDefaultSidePanelRightAligned() {
  return base::i18n::IsRTL();
}

bool IsSidePanelRightAligned(const PrefService* prefs) {
  if (!prefs || !prefs->HasPrefPath(kAgentsSidePanelRightAligned)) {
    return GetDefaultSidePanelRightAligned();
  }
  return prefs->GetBoolean(kAgentsSidePanelRightAligned);
}

bool ShouldShowNotificationCenterButton(const PrefService* prefs) {
  if (!prefs) {
    return kDefaultShowNotificationCenterButton;
  }
  return prefs->GetBoolean(kAgentsShowNotificationCenterButton);
}

bool ShouldShowActuationOverlay(const PrefService* prefs) {
  if (!prefs) {
    return kDefaultShowActuationOverlay;
  }
  return prefs->GetBoolean(kAgentsShowActuationOverlay);
}

std::optional<url::Origin> ParseOriginSetting(std::string_view input) {
  const std::string_view trimmed =
      base::TrimWhitespaceASCII(input, base::TRIM_ALL);
  if (trimmed.empty()) {
    return std::nullopt;
  }
  if (std::ranges::any_of(trimmed, [](char c) {
        const unsigned char uc = static_cast<unsigned char>(c);
        return uc <= 0x20 || uc == 0x7f;
      })) {
    return std::nullopt;
  }

  GURL gurl;
  const size_t scheme_separator = trimmed.find("://");
  const bool has_explicit_scheme = scheme_separator != std::string_view::npos;
  const std::string_view authority_and_rest =
      has_explicit_scheme ? trimmed.substr(scheme_separator + 3) : trimmed;
  const std::string_view authority =
      authority_and_rest.substr(0, authority_and_rest.find_first_of("/?#"));
  if (authority.empty()) {
    return std::nullopt;
  }

  std::string_view raw_host;
  if (authority.front() == '[') {
    const size_t close_bracket = authority.find(']');
    if (close_bracket == std::string_view::npos) {
      return std::nullopt;
    }
    raw_host = authority.substr(0, close_bracket + 1);
    if (!has_explicit_scheme && close_bracket + 1 < authority.size()) {
      if (authority[close_bracket + 1] != ':' ||
          !IsValidPortString(authority.substr(close_bracket + 2))) {
        return std::nullopt;
      }
    }
  } else if (const size_t colon = authority.find(':');
             colon != std::string_view::npos) {
    raw_host = authority.substr(0, colon);
    if (!has_explicit_scheme &&
        !IsValidPortString(authority.substr(colon + 1))) {
      return std::nullopt;
    }
  } else {
    raw_host = authority;
  }

  if (has_explicit_scheme) {
    gurl = GURL(trimmed);
  } else {
    gurl = GURL("https://" + std::string(trimmed));
  }

  if (!gurl.is_valid() || !gurl.SchemeIsHTTPOrHTTPS() || gurl.host().empty() ||
      gurl.has_username() || gurl.has_password()) {
    return std::nullopt;
  }
  // Reject shorthand IPv4 literals (such as bare integers like "12345" or
  // "127.1") that GURL canonicalizes into dotted-quad IPv4 addresses.
  if (gurl.HostIsIPAddress() && !raw_host.starts_with('[') &&
      raw_host != gurl.host()) {
    return std::nullopt;
  }
  // Reject non-DNS-compliant hostnames (such as "*.bank.com" or "a.com,b.com")
  // that GURL percent-escapes rather than rejecting.
  if (!gurl.HostIsIPAddress() &&
      !net::IsCanonicalizedHostCompliant(gurl.host())) {
    return std::nullopt;
  }
  if (!has_explicit_scheme && !gurl.HostIsIPAddress() &&
      gurl.host() != "localhost") {
    const std::string_view host = gurl.host();
    if (host.find('.') == std::string_view::npos || host.starts_with('.') ||
        host.ends_with('.') || host.find("..") != std::string_view::npos) {
      return std::nullopt;
    }
  }

  url::Origin origin = url::Origin::Create(gurl);
  if (!IsValidHttpOrHttpsOrigin(origin)) {
    return std::nullopt;
  }
  return origin;
}

std::vector<url::Origin> GetAlwaysAllowedOrigins(const PrefService* prefs) {
  std::vector<url::Origin> allowed =
      ReadOriginListPref(prefs, kAgentsAlwaysAllowedOrigins);
  if (allowed.empty()) {
    return allowed;
  }
  std::vector<url::Origin> disallowed = GetAlwaysDisallowedOrigins(prefs);
  if (disallowed.empty()) {
    return allowed;
  }
  base::flat_set<url::Origin> disallowed_set(std::move(disallowed));
  std::erase_if(allowed, [&](const url::Origin& origin) {
    return disallowed_set.contains(origin);
  });
  return allowed;
}

std::vector<url::Origin> GetAlwaysDisallowedOrigins(const PrefService* prefs) {
  return ReadOriginListPref(prefs, kAgentsAlwaysDisallowedOrigins);
}

bool IsOriginAlwaysAllowed(const PrefService* prefs,
                           const url::Origin& origin) {
  if (!IsValidHttpOrHttpsOrigin(origin)) {
    return false;
  }
  return std::ranges::contains(GetAlwaysAllowedOrigins(prefs), origin);
}

bool IsOriginAlwaysDisallowed(const PrefService* prefs,
                              const url::Origin& origin) {
  if (!IsValidHttpOrHttpsOrigin(origin)) {
    return false;
  }
  return std::ranges::contains(GetAlwaysDisallowedOrigins(prefs), origin);
}

bool AddAlwaysAllowedOrigin(PrefService* prefs, const url::Origin& origin) {
  if (!prefs || !IsValidHttpOrHttpsOrigin(origin)) {
    return false;
  }
  RemoveOriginFromListPref(prefs, kAgentsAlwaysDisallowedOrigins, origin);
  AddOriginToListPref(prefs, kAgentsAlwaysAllowedOrigins, origin);
  return true;
}

void RemoveAlwaysAllowedOrigin(PrefService* prefs, const url::Origin& origin) {
  RemoveOriginFromListPref(prefs, kAgentsAlwaysAllowedOrigins, origin);
}

bool AddAlwaysDisallowedOrigin(PrefService* prefs, const url::Origin& origin) {
  if (!prefs || !IsValidHttpOrHttpsOrigin(origin)) {
    return false;
  }
  RemoveOriginFromListPref(prefs, kAgentsAlwaysAllowedOrigins, origin);
  AddOriginToListPref(prefs, kAgentsAlwaysDisallowedOrigins, origin);
  return true;
}

void RemoveAlwaysDisallowedOrigin(PrefService* prefs,
                                  const url::Origin& origin) {
  RemoveOriginFromListPref(prefs, kAgentsAlwaysDisallowedOrigins, origin);
}

bool IsAgentPinned(const PrefService* prefs, std::string_view extension_id) {
  if (!prefs || extension_id.empty()) {
    return true;
  }
  const base::ListValue& unpinned = prefs->GetList(kAgentsUnpinnedExtensionIds);
  return !unpinned.contains(extension_id);
}

void SetAgentPinned(PrefService* prefs,
                    std::string_view extension_id,
                    bool pinned) {
  if (!prefs || extension_id.empty()) {
    return;
  }
  if (IsAgentPinned(prefs, extension_id) == pinned) {
    return;
  }
  ScopedListPrefUpdate update(prefs, kAgentsUnpinnedExtensionIds);
  if (pinned) {
    update->EraseValue(base::Value(extension_id));
  } else {
    update->Append(extension_id);
  }
}

void ToggleAgentPinned(PrefService* prefs, std::string_view extension_id) {
  if (!prefs || extension_id.empty()) {
    return;
  }
  SetAgentPinned(prefs, extension_id, !IsAgentPinned(prefs, extension_id));
}

}  // namespace agents::prefs

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/gemini_enterprise/geic_guest_url.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/fixed_flat_map.h"
#include "base/containers/map_util.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/types/expected.h"
#include "chrome/browser/glic/gemini_enterprise/geic_url_allowlist.h"
#include "net/base/url_util.h"
#include "third_party/re2/src/re2/re2.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace geic {

namespace {

constexpr std::string_view kSidePanelPath = "/side-panel";
constexpr std::string_view kWorkMountSegment = "work";
constexpr std::string_view kGeminiEnterpriseMountSegment = "gemini-enterprise";
constexpr std::string_view kUserMountSegment = "u";

// Returns the client type for bare `/side-panel` from `host`. Kept separate
// from `GetGeicSkillsPath()`'s `kGeminiAtWorkHostDefaultMounts` because
// `SkillsUrl()` intentionally treats only `gemini.cloud.google` and
// `gemini.google.com` as mountless/work hosts (preserving `/r/skills` on
// `enterprise.gemini.{google.com,cloud.google}`), whereas bare `/side-panel`
// routes root catch-all hosts (`enterprise.gemini.{google.com,cloud.google}`,
// `gemini.cloud.google`) to Gemini Agent and `gemini.google.com` away from GE
// Classic.
GeicGuestClientType GetBareSidePanelClientType(std::string_view host) {
  static constexpr auto kBareSidePanelClientTypes =
      base::MakeFixedFlatMap<std::string_view, GeicGuestClientType>({
          {"enterprise.gemini.cloud.google", GeicGuestClientType::kGeminiAgent},
          {"enterprise.gemini.google.com", GeicGuestClientType::kGeminiAgent},
          {"gemini.cloud.google", GeicGuestClientType::kGeminiAgent},
          {"gemini.google.com", GeicGuestClientType::kUnrecognized},
      });
  if (const GeicGuestClientType* client_type =
          base::FindOrNull(kBareSidePanelClientTypes, host)) {
    return *client_type;
  }
  return GeicGuestClientType::kClassic;
}

// Matches standalone Gemini Agent CID landing path prefixes of the form
// `/[work|gemini-enterprise][/u/<n>][/<location>]/cid/<cid>` (without a
// trailing slash).
const re2::RE2& GetGeminiAgentCidPathPattern() {
  static const base::NoDestructor<re2::RE2> kPattern(
      R"(^(?:/work|/gemini-enterprise)?(?:/u/\d+)?(?:/[^/]+)?/cid/[^/]+$)");
  return *kPattern;
}

std::string_view StripSingleTrailingSlash(std::string_view path) {
  if (path.size() > 1 && path.ends_with('/')) {
    path.remove_suffix(1);
  }
  return path;
}

bool IsGeminiAgentSidePanelPrefix(std::string_view prefix) {
  if (!prefix.starts_with('/')) {
    return false;
  }

  // CID-scoped Gemini Agent routes: `<prefix>/cid/<cid>/side-panel` (e.g.
  // `/gemini-enterprise/cid/<cid>/side-panel`, `/work/cid/<cid>/side-panel`,
  // `/cid/<cid>/side-panel`, `/work/us/cid/<cid>/side-panel`).
  if (re2::RE2::FullMatch(prefix, GetGeminiAgentCidPathPattern())) {
    return true;
  }

  // Mount-scoped Gemini Agent routes without a CID: `/work/side-panel`,
  // `/work/u/<n>/side-panel`, `/u/<n>/side-panel`, and `/gemini-enterprise/...`
  // equivalents. Require at least an optional mount prefix or a `u/<digits>`
  // segment, with no empty or trailing segments.
  std::vector<std::string_view> segments = base::SplitStringPiece(
      prefix.substr(1), "/", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  auto it = segments.begin();
  bool has_mount = false;
  if (it != segments.end() &&
      (*it == kWorkMountSegment || *it == kGeminiEnterpriseMountSegment)) {
    has_mount = true;
    ++it;
  }
  bool has_user = false;
  if (std::distance(it, segments.end()) == 2 && *it == kUserMountSegment &&
      !std::next(it)->empty() &&
      std::ranges::all_of(*std::next(it), base::IsAsciiDigit<char>)) {
    has_user = true;
    it = segments.end();
  }
  return (has_mount || has_user) && it == segments.end();
}

GeicGuestClientType ClassifyGuestClientUrl(const GURL& url) {
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return GeicGuestClientType::kUnrecognized;
  }

  const std::string_view path = StripSingleTrailingSlash(url.path());

  if (path == kSidePanelPath) {
    return GetBareSidePanelClientType(url.host());
  }

  if (!path.ends_with(kSidePanelPath)) {
    return GeicGuestClientType::kUnrecognized;
  }

  const std::string_view prefix =
      path.substr(0, path.size() - kSidePanelPath.size());
  return IsGeminiAgentSidePanelPrefix(prefix)
             ? GeicGuestClientType::kGeminiAgent
             : GeicGuestClientType::kUnrecognized;
}

struct UnwrappedGuestUrl {
  GURL url;
  std::string workforce_provider;
};

// Guest URLs must use HTTPS and must not contain embedded credentials.
bool IsSecureGuestUrl(const GURL& url) {
  return url.is_valid() && url.SchemeIs(url::kHttpsScheme) &&
         !url.has_username() && !url.has_password();
}

// Policy guest URLs must use a production Gemini Enterprise host.
bool IsValidPolicyGuestUrl(const GURL& url) {
  return IsSecureGuestUrl(url) && IsAllowedGeminiEnterpriseHost(url);
}

// Finch guest URLs may also use a pre-production or internal corp Gemini
// Enterprise host.
bool IsValidFinchGuestUrl(const GURL& url) {
  return IsSecureGuestUrl(url) &&
         (IsAllowedGeminiEnterpriseHost(url) ||
          IsAllowedGeminiEnterprisePreProductionHost(url));
}

std::optional<UnwrappedGuestUrl> ToUnwrappedGuestUrl(
    base::expected<WorkforceAuthPortalInfo, WorkforceAuthPortalUrlError>
        parsed) {
  if (!parsed.has_value()) {
    return std::nullopt;
  }
  return UnwrappedGuestUrl{
      .url = std::move(parsed->inner_url),
      .workforce_provider = std::move(parsed->workforce_provider),
  };
}

// Policy guest URLs must use a production Gemini Enterprise host or a
// production BYOID Auth Portal URL wrapping one.
std::optional<UnwrappedGuestUrl> UnwrapPolicyGuestUrl(const GURL& url) {
  if (IsValidPolicyGuestUrl(url)) {
    return UnwrappedGuestUrl{.url = url};
  }
  return ToUnwrappedGuestUrl(ParseWorkforceAuthPortalUrl(url));
}

// Finch guest URLs may also use a pre-production Gemini Enterprise host or a
// pre-production BYOID Auth Portal URL wrapping one.
std::optional<UnwrappedGuestUrl> UnwrapFinchGuestUrl(const GURL& url) {
  if (std::optional<UnwrappedGuestUrl> policy_url = UnwrapPolicyGuestUrl(url)) {
    return policy_url;
  }
  if (IsValidFinchGuestUrl(url)) {
    return UnwrappedGuestUrl{.url = url};
  }
  return ToUnwrappedGuestUrl(ParsePreProductionWorkforceAuthPortalUrl(url));
}

GURL FinalizeGuestUrl(const UnwrappedGuestUrl& unwrapped) {
  GURL guest_url = CanonicalizeGuestUrl(unwrapped.url);
  if (!unwrapped.workforce_provider.empty()) {
    guest_url = net::AppendOrReplaceQueryParameter(
        guest_url, kWorkforceProviderQueryParam, unwrapped.workforce_provider);
  }
  return guest_url;
}

std::string GetGeicSkillsPath(const GURL& url,
                              std::string_view config_id_query) {
  // Transforms `/side-panel?configId=<configId>` into
  // `/home/cid/<configId>/r/skills`.
  if (!config_id_query.empty()) {
    return base::StrCat({"/home/cid/", config_id_query, "/r/skills"});
  }

  // Transforms `<prefix>/cid/<configId>/side-panel` into
  // `<prefix>/cid/<configId>/customize/skills` (Gemini at Work URLs).
  const std::string path(url.path());
  static re2::LazyRE2 kCidPrefix = {R"(^(.*?/cid/[^/]+))"};
  std::string_view cid_prefix;
  if (re2::RE2::PartialMatch(path, *kCidPrefix, &cid_prefix)) {
    return base::StrCat({cid_prefix, "/customize/skills"});
  }

  // Default mount path prefix for known Gemini at Work hosts.
  constexpr auto kGeminiAtWorkHostDefaultMounts =
      base::MakeFixedFlatMap<std::string_view, std::string_view>({
          {"gemini.cloud.google", ""},
          {"gemini.google.com", "work"},
      });
  const std::string_view* default_mount =
      base::FindOrNull(kGeminiAtWorkHostDefaultMounts, url.host());
  // Transforms any other path into `/r/skills`.
  if (!default_mount) {
    return "/r/skills";
  }

  // Transforms a Gemini at Work path without a cid, e.g.
  // `/work/u/1/side-panel`, into its mount root, e.g. `/work/u/1`. The server
  // redirects the mount root to the user's instance.
  std::vector<std::string_view> segments = base::SplitStringPiece(
      path, "/", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  std::vector<std::string_view> mount;
  auto it = segments.begin();
  std::string_view mount_prefix =
      it != segments.end() && *it == "work" ? *it++ : *default_mount;
  if (!mount_prefix.empty()) {
    mount.push_back(mount_prefix);
  }
  if (std::distance(it, segments.end()) >= 2 && *it == "u") {
    mount.insert(mount.end(), it, std::next(it, 2));
  }
  return base::StrCat({"/", base::JoinString(mount, "/")});
}

GURL RemoveIgnoredGuestUrlKeyQueryParams(GURL url) {
  // Query params that don't identify the GE instance.
  static constexpr auto kIgnoredQueryParams = std::to_array<std::string_view>({
      "hl",                          // UI locale.
      kWorkforceProviderQueryParam,  // BYOID provider.
      "jsmode",                      // Web app JS build.
  });
  for (std::string_view param : kIgnoredQueryParams) {
    url = net::AppendOrReplaceQueryParameter(url, param, std::nullopt);
  }
  if (url.query().empty()) {
    // AppendOrReplaceQueryParameter() always sets a query, so drop the empty
    // "?" it leaves when no other params remain.
    GURL::Replacements replacements;
    replacements.ClearQuery();
    url = url.ReplaceComponents(replacements);
  }
  return url;
}

}  // namespace

GURL CanonicalizeGuestUrl(const GURL& input_url) {
  if (!input_url.is_valid()) {
    return GURL();
  }
  if (!input_url.SchemeIsHTTPOrHTTPS()) {
    return input_url;
  }

  static constexpr std::string_view kHomeCidMarker = "/home/cid/";
  const std::string_view path = input_url.path();
  size_t marker_pos = path.find(kHomeCidMarker);
  if (marker_pos != std::string_view::npos) {
    std::string_view location;
    std::string_view config_id;

    if (marker_pos == 0) {
      config_id = path.substr(kHomeCidMarker.size());
    } else if (marker_pos > 1) {
      // Expected path: `/<location>/home/cid/<configId>[/]`.
      std::string_view prefix = path.substr(1, marker_pos - 1);
      if (prefix.find('/') == std::string_view::npos) {
        location = prefix;
        config_id = path.substr(marker_pos + kHomeCidMarker.size());
      }
    }

    if (config_id.ends_with('/')) {
      config_id.remove_suffix(1);
    }
    if (config_id.empty() || config_id.find('/') != std::string_view::npos) {
      return input_url;
    }

    GURL::Replacements replacements;
    replacements.SetPathStr(kSidePanelPath);
    GURL result = net::AppendOrReplaceQueryParameter(
        input_url.ReplaceComponents(replacements), "configId", config_id);
    if (!location.empty()) {
      result = net::AppendOrReplaceQueryParameter(result, "location", location);
    }
    return result;
  }

  // Rewrite Gemini Agent standalone landing paths to `<base>/side-panel`.
  const std::string_view cid_base = StripSingleTrailingSlash(path);
  if (re2::RE2::FullMatch(cid_base, GetGeminiAgentCidPathPattern())) {
    const std::string side_panel_path =
        base::StrCat({cid_base, kSidePanelPath});
    GURL::Replacements replacements;
    replacements.SetPathStr(side_panel_path);
    return input_url.ReplaceComponents(replacements);
  }

  // Strip a trailing slash from canonical `.../side-panel/` paths so that
  // `/cid/<cid>`, `/cid/<cid>/side-panel`, and `/cid/<cid>/side-panel/` share a
  // single canonical URL and FRE/storage key.
  if (path.ends_with("/side-panel/")) {
    GURL::Replacements replacements;
    replacements.SetPathStr(path.substr(0, path.size() - 1));
    return input_url.ReplaceComponents(replacements);
  }

  return input_url;
}

// static
base::expected<GeicGuestUrl, GuestUrlError> GeicGuestUrl::FromSwitch(
    std::string_view spec,
    bool allow_any_http_url) {
  if (spec.empty()) {
    return base::unexpected(GuestUrlError::kUnset);
  }
  GURL url(spec);
  if (!url.is_valid() || url.has_username() || url.has_password()) {
    return base::unexpected(GuestUrlError::kInvalid);
  }
  if (std::optional<UnwrappedGuestUrl> unwrapped = UnwrapFinchGuestUrl(url)) {
    return GeicGuestUrl(FinalizeGuestUrl(*unwrapped), GuestUrlSource::kSwitch);
  }
  if (allow_any_http_url && url.SchemeIsHTTPOrHTTPS()) {
    return GeicGuestUrl(CanonicalizeGuestUrl(url), GuestUrlSource::kSwitch);
  }
  return base::unexpected(GuestUrlError::kInvalid);
}

// static
base::expected<GeicGuestUrl, GuestUrlError> GeicGuestUrl::FromPolicy(
    std::string_view spec) {
  if (spec.empty()) {
    return base::unexpected(GuestUrlError::kUnset);
  }
  if (std::optional<UnwrappedGuestUrl> unwrapped =
          UnwrapPolicyGuestUrl(GURL(spec))) {
    return GeicGuestUrl(FinalizeGuestUrl(*unwrapped), GuestUrlSource::kPolicy);
  }
  return base::unexpected(GuestUrlError::kInvalid);
}

// static
base::expected<GeicGuestUrl, GuestUrlError> GeicGuestUrl::FromFinch(
    std::string_view spec) {
  if (spec.empty()) {
    return base::unexpected(GuestUrlError::kUnset);
  }
  if (std::optional<UnwrappedGuestUrl> unwrapped =
          UnwrapFinchGuestUrl(GURL(spec))) {
    return GeicGuestUrl(FinalizeGuestUrl(*unwrapped), GuestUrlSource::kFinch);
  }
  return base::unexpected(GuestUrlError::kInvalid);
}

GeicGuestUrl::GeicGuestUrl(GURL url, GuestUrlSource source)
    : url_(std::move(url)), source_(source) {}

GeicGuestUrl::GeicGuestUrl(const GeicGuestUrl&) = default;
GeicGuestUrl& GeicGuestUrl::operator=(const GeicGuestUrl&) = default;
GeicGuestUrl::GeicGuestUrl(GeicGuestUrl&&) noexcept = default;
GeicGuestUrl& GeicGuestUrl::operator=(GeicGuestUrl&&) noexcept = default;
GeicGuestUrl::~GeicGuestUrl() = default;

std::string GeicGuestUrl::GetGuestUrlKey() const {
  return RemoveIgnoredGuestUrlKeyQueryParams(url_).spec();
}

GURL GeicGuestUrl::SkillsUrl() const {
  GURL url = url_;
  std::string config_id;
  net::GetValueForKeyInQuery(url, "configId", &config_id);
  url = net::AppendOrReplaceQueryParameter(url, "configId", std::nullopt);
  url = net::AppendOrReplaceQueryParameter(url, "location", std::nullopt);
  url = net::AppendOrReplaceQueryParameter(url, "hl", std::nullopt);
  url = net::AppendOrReplaceQueryParameter(url, kWorkforceProviderQueryParam,
                                           std::nullopt);

  std::string path = GetGeicSkillsPath(url, config_id);
  GURL::Replacements replacements;
  replacements.SetPathStr(path);
  if (url.query().empty()) {
    replacements.ClearQuery();
  }
  return url.ReplaceComponents(replacements);
}

GeicGuestClientType GeicGuestUrl::GetClientType() const {
  return ClassifyGuestClientUrl(url_);
}

bool GeicGuestUrl::IsBareRoot() const {
  return url_.is_valid() && url_.path() == "/";
}

GeicGuestClientType GeicGuestUrl::GetClientTypeForNavigation(
    const GURL& committed_url) const {
  if (IsBareRoot()) {
    return ClassifyGuestClientUrl(committed_url);
  }
  return GetClientType();
}

}  // namespace geic

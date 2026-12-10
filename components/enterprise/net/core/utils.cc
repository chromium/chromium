// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/utils.h"

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/fixed_flat_map.h"
#include "base/hash/hash.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_tokenizer.h"
#include "base/strings/string_util.h"
#include "base/types/expected_macros.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/enterprise/net/core/auth_scope_metadata.h"
#include "components/enterprise/net/core/features.h"
#include "components/enterprise/net/core/prefs.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/prefs/pref_service.h"
#include "net/base/auth.h"
#include "net/base/ip_address.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_server.h"
#include "net/base/proxy_string_util.h"
#include "net/base/url_util.h"
#include "net/http/http_auth_scheme.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_util.h"
#include "net/proxy_resolution/proxy_host_matching_rules.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_IOS)
#include "base/logging.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#endif  // BUILDFLAG(IS_IOS)

namespace enterprise_net {

namespace {

// JSON keys used in parsing ProxyProvisioningDomains policy entries.
constexpr char kPvdIdKey[] = "pvd_id";

// JSON keys used in parsing Provisioning Domain (PvD) server responses.
constexpr char kIdentifierKey[] = "identifier";
constexpr char kExpiresKey[] = "expires";
constexpr char kProxiesKey[] = "proxies";
constexpr char kProtocolKey[] = "protocol";
constexpr char kProxyKey[] = "proxy";
constexpr char kGoogleChromeKey[] = "google_chrome";
constexpr char kProxyMatchKey[] = "proxy-match";
constexpr char kDomainsKey[] = "domains";
constexpr char kSubnetsKey[] = "subnets";
constexpr char kPortsKey[] = "ports";
constexpr char kDirectProxyId[] = "DIRECT";

// Prefix of a PvD domain pattern matching all subdomains of a domain.
constexpr std::string_view kWildcardSubdomainPrefix = "*.";

// JSON keys shared between policy entries, PvD server responses, and headers.
constexpr char kAuthConfigKey[] = "auth_config";
constexpr char kExtraHeadersKey[] = "extra_headers";
constexpr char kExtraHeadersHyphenKey[] = "extra-headers";
constexpr char kAuthKey[] = "auth";
constexpr char kKeyKey[] = "key";
constexpr char kValueKey[] = "value";
constexpr char kTypeKey[] = "type";
constexpr char kScopeKey[] = "scope";

// Constants for placeholders used in extra headers.
constexpr char kProfileIdPlaceholder[] = "${profile_id}";
constexpr char kProfileIdCamelPlaceholder[] = "${profileId}";
constexpr char kAcceptLanguagePlaceholder[] = "${accept_language}";
constexpr char kAcceptLanguageCamelPlaceholder[] = "${acceptLanguage}";
constexpr char kIsIsolatedModePlaceholder[] = "${is_isolated_mode}";
constexpr char kIsIsolatedModeCamelPlaceholder[] = "${isIsolatedMode}";

// Auth type string values.
constexpr char kAuthNone[] = "none";
constexpr char kAuthTypeProfileBearerToken[] = "profile_bearer_token";

// HTTP proxy authentication challenge constants.
constexpr std::string_view kProxyAuthenticateHeader = "Proxy-Authenticate";
constexpr std::string_view kRealmAuthParam = "realm";

bool HasBasicAuthScheme(std::string_view challenge) {
  base::StringViewTokenizer scheme_tok(challenge, HTTP_LWS);
  return scheme_tok.GetNext() &&
         base::EqualsCaseInsensitiveASCII(scheme_tok.token_piece(),
                                          net::kBasicAuthScheme);
}

std::optional<std::string_view> ExtractBasicAuthParamList(
    std::string_view challenge) {
  base::StringViewTokenizer scheme_tok(challenge, HTTP_LWS);
  if (!scheme_tok.GetNext() ||
      !base::EqualsCaseInsensitiveASCII(scheme_tok.token_piece(),
                                        net::kBasicAuthScheme)) {
    return std::nullopt;
  }
  std::string_view param_list = net::HttpUtil::TrimLWS(
      std::string_view(scheme_tok.token_end(), challenge.end()));
  if (param_list.empty()) {
    return std::nullopt;
  }
  return param_list;
}

bool HasMatchingRealm(const BasicAuthChallengeParams& params,
                      std::string_view expected_realm) {
  auto it = params.find(kRealmAuthParam);
  return it != params.end() && it->second == expected_realm;
}

std::string AuthTypeToString(AuthType type) {
  switch (type) {
    case AuthType::kNone:
      return kAuthNone;
    case AuthType::kProfileBearerToken:
      return kAuthTypeProfileBearerToken;
  }
}

std::string HeaderTypeToString(ProxyExtraHeader::HeaderType type) {
  switch (type) {
    case ProxyExtraHeader::HeaderType::kConstant:
      return "constant";
    case ProxyExtraHeader::HeaderType::kVariable:
      return "variable";
  }
}

base::ListValue ExtraHeadersToList(
    const std::vector<ProxyExtraHeader>& extra_headers) {
  base::ListValue list;
  for (const auto& header : extra_headers) {
    base::DictValue dict;
    dict.Set(kKeyKey, header.key);
    dict.Set(kValueKey, header.value);
    dict.Set(kTypeKey, HeaderTypeToString(header.type));
    list.Append(std::move(dict));
  }
  return list;
}

base::DictValue AuthConfigToDict(const ProxyAuthConfig& auth) {
  base::DictValue dict;
  dict.Set(kTypeKey, AuthTypeToString(auth.type));
  if (std::optional<std::string_view> scope = AuthScopeToString(auth.scope)) {
    dict.Set(kScopeKey, *scope);
  }
  return dict;
}

std::optional<std::string_view> ProvisioningDomainProxyProtocolToString(
    net::ProxyServer::Scheme scheme) {
  switch (scheme) {
    case net::ProxyServer::SCHEME_HTTPS:
      return "https-connect";
    case net::ProxyServer::SCHEME_HTTP:
      return "http-connect";
    case net::ProxyServer::SCHEME_SOCKS5:
      return "socks5";
    default:
      return std::nullopt;
  }
}

// Strips square brackets around the address portion of a bracketed IPv6 CIDR
// block (e.g. "[2001:DB8::]/32" -> "2001:db8::/32") and canonicalizes the IPv6
// address so `net::ParseCIDRBlock()` accepts it.
std::string NormalizeBracketedIpv6Cidr(std::string_view raw) {
  std::string_view trimmed = base::TrimWhitespaceASCII(raw, base::TRIM_ALL);
  size_t prefix_bits = 0;
  if (std::optional<net::IPAddress> prefix =
          net::ParseCIDRBlockNonStandardURLFormat(trimmed, &prefix_bits);
      prefix.has_value() && prefix->IsIPv6()) {
    return base::StrCat(
        {prefix->ToString(), "/", base::NumberToString(prefix_bits)});
  }
  return std::string(trimmed);
}

void LogIgnoredRoutingRule(std::string_view pvd_id, std::string_view reason) {
  if (pvd_id.empty()) {
    LOG_POLICY(WARNING, ENTERPRISE_PROXY)
        << "Ignoring proxy-match rule: " << reason;
  } else {
    LOG_POLICY(WARNING, ENTERPRISE_PROXY)
        << "Ignoring proxy-match rule in PvD '" << pvd_id << "': " << reason;
  }
}

// Normalizes a `domains` entry so bare IPv6 literals ("2001:db8::1") are
// bracketed ("[2001:db8::1]") before port concatenation or URL host matching,
// bracketed IPv6 CIDRs ("[2001:db8::]/32") are unbracketed, and bare "*."
// catch-all wildcards (emitted by Secure Gateway) become "*".
std::string NormalizeDomainPattern(std::string_view raw_domain) {
  std::string normalized = NormalizeBracketedIpv6Cidr(raw_domain);
  if (normalized == kWildcardSubdomainPrefix) {
    return "*";
  }
  net::IPAddress ip_address;
  if (ip_address.AssignFromIPLiteral(normalized) && ip_address.IsIPv6()) {
    return base::StrCat({"[", normalized, "]"});
  }
  return normalized;
}

struct PlaceholderReplacement {
  std::string_view placeholder;
  std::string_view replacement;
};

void ExpandPlaceholders(
    std::string* value,
    std::initializer_list<PlaceholderReplacement> replacements) {
  for (const auto& r : replacements) {
    base::ReplaceSubstringsAfterOffset(value, 0, r.placeholder, r.replacement);
  }
}

AuthType ParseAuthType(std::string_view type_str) {
  std::string normalized = base::ToLowerASCII(type_str);
  static constexpr auto kAuthTypeMap =
      base::MakeFixedFlatMap<std::string_view, AuthType>({
          {kAuthNone, AuthType::kNone},
          {kAuthTypeProfileBearerToken, AuthType::kProfileBearerToken},
      });
  auto it = kAuthTypeMap.find(normalized);
  return it != kAuthTypeMap.end() ? it->second : AuthType::kNone;
}

// Parses an `extra_headers` list from policy or a remote PvD response. Entries
// with invalid HTTP header names or values are intentionally dropped per-entry
// without failing the surrounding proxy/PvD config and without noisy runtime
// logging.
std::vector<ProxyExtraHeader> ParseExtraHeadersList(
    const base::ListValue* extra_headers_list) {
  std::vector<ProxyExtraHeader> extra_headers;
  if (!extra_headers_list) {
    return extra_headers;
  }
  for (const auto& header_value : *extra_headers_list) {
    if (!header_value.is_dict()) {
      continue;
    }
    const base::DictValue& header_dict = header_value.GetDict();
    std::optional<std::string_view> key = header_dict.FindStr(kKeyKey);
    if (!key || !net::HttpUtil::IsValidHeaderName(*key)) {
      continue;
    }

    if (std::optional<std::string_view> constant_val =
            header_dict.FindStr("constant")) {
      if (!net::HttpUtil::IsValidHeaderValue(*constant_val)) {
        continue;
      }
      extra_headers.emplace_back(std::string(*key), std::string(*constant_val),
                                 ProxyExtraHeader::HeaderType::kConstant);
    } else if (std::optional<std::string_view> variable_val =
                   header_dict.FindStr("variable")) {
      if (!net::HttpUtil::IsValidHeaderValue(*variable_val)) {
        continue;
      }
      extra_headers.emplace_back(std::string(*key), std::string(*variable_val),
                                 ProxyExtraHeader::HeaderType::kVariable);
    } else if (std::optional<std::string_view> value =
                   header_dict.FindStr(kValueKey)) {
      if (!net::HttpUtil::IsValidHeaderValue(*value)) {
        continue;
      }
      ProxyExtraHeader::HeaderType header_type =
          ProxyExtraHeader::HeaderType::kConstant;
      if (std::optional<std::string_view> type =
              header_dict.FindStr(kTypeKey)) {
        if (base::EqualsCaseInsensitiveASCII(*type, "variable")) {
          header_type = ProxyExtraHeader::HeaderType::kVariable;
        }
      } else if (value->contains("${")) {
        header_type = ProxyExtraHeader::HeaderType::kVariable;
      }
      extra_headers.emplace_back(std::string(*key), std::string(*value),
                                 header_type);
    }
  }
  return extra_headers;
}

std::optional<
    std::pair<std::string, ProvisioningDomainProxyConfig::ProxyEndpoint>>
ParseProxy(const base::DictValue& proxy_dict) {
  ASSIGN_OR_RETURN(std::string_view protocol, proxy_dict.FindStr(kProtocolKey));
  if (protocol.empty()) {
    return std::nullopt;
  }
  ASSIGN_OR_RETURN(std::string_view proxy_uri, proxy_dict.FindStr(kProxyKey));
  if (proxy_uri.empty()) {
    return std::nullopt;
  }

  net::ProxyServer::Scheme scheme =
      ParseProvisioningDomainProxyProtocol(protocol);
  if (scheme == net::ProxyServer::SCHEME_INVALID) {
    return std::nullopt;
  }

  net::ProxyServer proxy_server = net::ProxyUriToProxyServer(proxy_uri, scheme);

  if (!proxy_server.is_valid()) {
    return std::nullopt;
  }

  net::ProxyChain proxy_chain(proxy_server);
  if (!proxy_chain.IsValid()) {
    return std::nullopt;
  }

  // "identifier" is optional in the draft; if omitted, fall back to the proxy
  // URI.
  std::optional<std::string_view> identifier =
      proxy_dict.FindStr(kIdentifierKey);
  if (!identifier || identifier->empty()) {
    identifier = proxy_dict.FindStr("identity");
  }
  std::string id((identifier && !identifier->empty()) ? *identifier
                                                      : proxy_uri);

  std::optional<ProxyAuthConfig> auth;
  std::vector<ProxyExtraHeader> extra_headers;
  // Parse optional google_chrome dictionary.
  if (const base::DictValue* chrome_dict =
          proxy_dict.FindDict(kGoogleChromeKey)) {
    if (const base::DictValue* auth_dict = chrome_dict->FindDict(kAuthKey)) {
      // Browser-handled proxy authentication (attaching OAuth bearer tokens
      // and honoring disguised error realms) requires TLS (`https://`). Plain
      // HTTP/SOCKS PvD proxies remain allowed only when no browser auth is
      // configured (no `auth` block or explicit `"type": "none"`), leaving any
      // 407 challenges to extensions or the login prompt.
      //
      // Check the raw `type` string rather than `ParseAuthType()` because
      // `ParseAuthType()` currently maps unrecognized auth types to
      // `AuthType::kNone` (see crbug.com/542666426); unrecognized or missing
      // `type` values must still fail closed on non-HTTPS proxies.
      std::optional<std::string_view> type = auth_dict->FindStr(kTypeKey);
      const bool has_browser_auth =
          !type || !base::EqualsCaseInsensitiveASCII(*type, kAuthNone);
      if (has_browser_auth && !proxy_server.is_https()) {
        LOG_POLICY(WARNING, ENTERPRISE_PROXY)
            << "Ignoring non-HTTPS proxy '" << id
            << "' because browser proxy authentication requires HTTPS.";
        return std::nullopt;
      }

      auth = ProxyAuthConfig{
          .type = ParseAuthType(type.value_or("")),
          .scope = ParseAuthScope(auth_dict->FindStr(kScopeKey).value_or("")),
      };
    }
    const base::ListValue* extra_headers_list =
        chrome_dict->FindList(kExtraHeadersKey);
    if (!extra_headers_list) {
      extra_headers_list = chrome_dict->FindList(kExtraHeadersHyphenKey);
    }
    extra_headers = ParseExtraHeadersList(extra_headers_list);
  }

  return std::make_pair(
      std::move(id),
      ProvisioningDomainProxyConfig::ProxyEndpoint(
          std::move(proxy_chain), std::move(auth), std::move(extra_headers)));
}

#if BUILDFLAG(IS_IOS)
// Clears `ports` so that the rule matches every port of its destinations.
// WebKit's proxy configuration API cannot match on port, so the only way to
// honor a rule that declares ports is to proxy the whole host/address.
void StripPortMatchers(std::vector<uint16_t>& ports, bool is_wildcard_rule) {
  if (ports.empty()) {
    return;
  }

  const char* affected_destinations =
      is_wildcard_rule ? "all destinations" : "the matched destinations";
  DVLOG(1) << "PvD routing rule declares " << ports.size()
           << " port matcher(s), but WebKit's proxy configuration API cannot "
              "match on port. Proxying all ports for "
           << affected_destinations << ".";

  ports.clear();
}

// Returns whether `domain` names a single host. Wildcard patterns (including
// the leading-dot form `net` treats as a wildcard), subnets and IP literals are
// excluded. Subnets and IPs show up in `domains` when a cached config is parsed
// because its serialized rules keep every matcher under `domains`.
bool IsPlainHostname(std::string_view domain) {
  if (domain.empty() || domain.starts_with('.') ||
      domain.find('*') != std::string_view::npos) {
    return false;
  }
  net::IPAddress address;
  size_t prefix_length_in_bits = 0;
  return !net::ParseCIDRBlock(domain, &address, &prefix_length_in_bits) &&
         !net::ParseURLHostnameToAddress(domain, &address);
}

// Rewrites plain hostnames in `domains` to `*.<hostname>`. WebKit's proxy
// configuration API matches domains as suffixes, so it routes every subdomain
// of `example.com` through the proxy. The rewrite gives the parsed rule the
// same reach so auth challenges for those subdomains resolve to this rule. The
// host itself keeps matching because `*.` entries also add the bare domain.
// `example.com` and `*.example.com` collapse into the same entry, so duplicates
// are dropped to keep re-parsing a serialized config stable. Duplicates are
// compared case-insensitively because `net` lowercases every pattern.
void WidenDomainsToSubdomains(std::vector<std::string>& domains) {
  absl::flat_hash_set<std::string> seen_domains;
  std::vector<std::string> widened_domains;
  widened_domains.reserve(domains.size());
  for (std::string& domain : domains) {
    if (IsPlainHostname(domain)) {
      domain = base::StrCat({kWildcardSubdomainPrefix, domain});
    }
    if (seen_domains.insert(base::ToLowerASCII(domain)).second) {
      widened_domains.push_back(std::move(domain));
    }
  }
  domains = std::move(widened_domains);
}

// Returns `destination_url` with a single trailing FQDN dot stripped from its
// hostname when doing so yields a valid non-IP hostname URL, or `std::nullopt`
// if no normalization applies. WebKit's proxy configuration routes trailing-dot
// FQDNs (e.g. `https://example.com.`) through the same proxy as the bare
// domain, while `NSURLResponse.URL` preserves the trailing dot on the
// challenged URL (crbug.com/587911253).
std::optional<GURL> StripTrailingDotFromHost(const GURL& destination_url) {
  const std::string_view host = destination_url.host();
  if (host.size() <= 1 || !host.ends_with('.') ||
      destination_url.HostIsIPAddress()) {
    return std::nullopt;
  }
  const std::string_view trimmed_host = host.substr(0, host.size() - 1);
  if (trimmed_host.ends_with('.')) {
    return std::nullopt;
  }
  GURL::Replacements replacements;
  replacements.SetHostStr(trimmed_host);
  GURL normalized_url = destination_url.ReplaceComponents(replacements);
  if (!normalized_url.is_valid() || normalized_url.HostIsIPAddress()) {
    return std::nullopt;
  }
  return normalized_url;
}
#endif  // BUILDFLAG(IS_IOS)

// Extracts valid trimmed string entries from `match_dict.Find(key)` into `out`,
// setting `has_entries` if the list was non-empty in JSON. Returns `false` if
// `key` is present in `match_dict` with a non-list value.
bool ParseDestinationMatcherStrings(const base::DictValue& match_dict,
                                    std::string_view key,
                                    std::vector<std::string>& out,
                                    bool& has_entries) {
  const base::Value* field_value = match_dict.Find(key);
  if (!field_value) {
    return true;
  }
  const base::ListValue* list = field_value->GetIfList();
  if (!list) {
    return false;
  }
  has_entries |= !list->empty();
  for (const auto& entry_value : *list) {
    if (!entry_value.is_string()) {
      continue;
    }
    // Reject empty entries, WinInet `<...>` special matcher tokens (such as
    // `<-loopback>` and `<local>`, including `"*.<local>"`), and `,`/`;` list
    // delimiters that `ProxyHostMatchingRules::ParseFromString()` would split
    // into separate tokens when `RoutingRule` is copied.
    std::string_view trimmed =
        base::TrimWhitespaceASCII(entry_value.GetStr(), base::TRIM_ALL);
    if (!trimmed.empty() &&
        trimmed.find_first_of("<>,;") == std::string_view::npos) {
      out.emplace_back(trimmed);
    }
  }
  return true;
}

}  // namespace

std::string_view ProvisioningDomainStateToString(
    ProvisioningDomainProxyConfig::State state) {
  switch (state) {
    case ProvisioningDomainProxyConfig::State::kRefreshNeeded:
      return "RefreshNeeded";
    case ProvisioningDomainProxyConfig::State::kFetching:
      return "Fetching";
    case ProvisioningDomainProxyConfig::State::kValid:
      return "Valid";
    case ProvisioningDomainProxyConfig::State::kFailedTransient:
      return "FailedTransient";
    case ProvisioningDomainProxyConfig::State::kFailedBlocked:
      return "FailedBlocked";
    case ProvisioningDomainProxyConfig::State::kFailedPermanent:
      return "FailedPermanent";
  }
}

std::optional<ProvisioningDomainProxyConfig::RoutingRule> ParseRoutingRule(
    const base::DictValue& match_dict,
    std::string_view pvd_id) {
  std::vector<std::string> proxies;
  if (const base::Value* proxies_value = match_dict.Find(kProxiesKey)) {
    const base::ListValue* proxies_list = proxies_value->GetIfList();
    if (!proxies_list) {
      LogIgnoredRoutingRule(pvd_id, "`proxies` is not a list.");
      return std::nullopt;
    }
    for (const auto& proxy_value : *proxies_list) {
      if (proxy_value.is_string()) {
        proxies.emplace_back(proxy_value.GetStr());
      }
    }
    if (!proxies_list->empty() && proxies.empty()) {
      LogIgnoredRoutingRule(pvd_id, "all `proxies` entries were invalid.");
      return std::nullopt;
    }
  }
  // In the Provisioning Domain specification, if `proxies` is empty array or
  // omitted, go DIRECT for matching traffic.
  if (proxies.empty()) {
    proxies.push_back(kDirectProxyId);
  }

  bool has_destination_entries = false;
  std::vector<std::string> domains;
  std::vector<std::string> raw_subnets;
  if (!ParseDestinationMatcherStrings(match_dict, kDomainsKey, domains,
                                      has_destination_entries) ||
      !ParseDestinationMatcherStrings(match_dict, kSubnetsKey, raw_subnets,
                                      has_destination_entries)) {
    LogIgnoredRoutingRule(pvd_id, "`domains` or `subnets` is not a list.");
    return std::nullopt;
  }

  for (std::string& domain : domains) {
    domain = NormalizeDomainPattern(domain);
  }

  std::vector<std::string> subnets;
  subnets.reserve(raw_subnets.size());
  for (const std::string& raw_subnet : raw_subnets) {
    std::string normalized = NormalizeBracketedIpv6Cidr(raw_subnet);
    // `AddRuleFromString()` treats inputs without `/` as hostname patterns;
    // require `subnets` entries to be valid CIDR blocks.
    net::IPAddress prefix;
    size_t prefix_length_in_bits = 0;
    if (net::ParseCIDRBlock(normalized, &prefix, &prefix_length_in_bits)) {
      subnets.push_back(std::move(normalized));
    }
  }

  // If `domains` or `subnets` had entries in JSON but none were valid (or all
  // were stripped), drop the rule instead of widening it to wildcard `*`.
  if (has_destination_entries && domains.empty() && subnets.empty()) {
    LogIgnoredRoutingRule(pvd_id,
                          "all `domains`/`subnets` entries were invalid.");
    return std::nullopt;
  }

  std::vector<uint16_t> ports;
  if (const base::Value* ports_value = match_dict.Find(kPortsKey)) {
    const base::ListValue* ports_list = ports_value->GetIfList();
    if (!ports_list) {
      LogIgnoredRoutingRule(pvd_id, "`ports` is not a list.");
      return std::nullopt;
    }
    for (const auto& port_value : *ports_list) {
      // TODO(crbug.com/538199264): PvD standard supports port range strings
      // (e.g. "1024-65535"), and ProxyHostMatchingRules is missing support
      // for this. Only viable method for now is to create a single port matcher
      // for each port in the range, but it can lead to memory explosion.
      // We should add proper port range support to ProxyHostMatchingRules.
      if (port_value.is_string()) {
        uint32_t port = 0;
        if (base::StringToUint(port_value.GetStr(), &port) && port <= 65535) {
          ports.push_back(static_cast<uint16_t>(port));
        }
      } else if (port_value.is_int()) {
        int port = port_value.GetInt();
        if (port >= 0 && port <= 65535) {
          ports.push_back(static_cast<uint16_t>(port));
        }
      }
    }
    // If `ports` was non-empty (e.g. only unsupported port ranges like
    // "8000-8005" or invalid values) and zero single ports parsed, drop the
    // rule rather than silently widening it to all ports or global `*`.
    if (!ports_list->empty() && ports.empty()) {
      LogIgnoredRoutingRule(pvd_id,
                            "all `ports` entries were invalid or unsupported.");
      return std::nullopt;
    }
  }

  // A rule without domains and subnets is scoped only by its ports, so dropping
  // them widens it to every destination.
  const bool is_wildcard_rule = domains.empty() && subnets.empty();

#if BUILDFLAG(IS_IOS)
  StripPortMatchers(ports, is_wildcard_rule);
  WidenDomainsToSubdomains(domains);
#endif  // BUILDFLAG(IS_IOS)

  net::ProxyHostMatchingRules destination_matchers;

  if (is_wildcard_rule) {
    // If no domain or subnet patterns are specified, match all traffic ("*").
    if (!ports.empty()) {
      for (uint16_t port : ports) {
        destination_matchers.AddRuleFromString(
            base::StrCat({"*:", base::NumberToString(port)}));
      }
    } else {
      destination_matchers.AddRuleFromString("*");
    }
  } else {
    // Combine domains and ports.
    for (const auto& domain : domains) {
      std::vector<std::string> patterns_to_add = {domain};
      if (domain.starts_with(kWildcardSubdomainPrefix)) {
        // By PvD proxy routing standard, entries that include a wildcard prefix
        // (*.domain.com) also match the FQDN with no subdomain (domain.com)
        patterns_to_add.push_back(
            domain.substr(kWildcardSubdomainPrefix.size()));
      }

      for (const auto& pattern : patterns_to_add) {
        if (!ports.empty()) {
          for (uint16_t port : ports) {
            destination_matchers.AddRuleFromString(
                base::StrCat({pattern, ":", base::NumberToString(port)}));
          }
        } else {
          destination_matchers.AddRuleFromString(pattern);
        }
      }
    }

    // Combine subnets and ports.
    for (const auto& subnet : subnets) {
      if (!ports.empty()) {
        for (uint16_t port : ports) {
          destination_matchers.AddRuleFromString(
              base::StrCat({subnet, ":", base::NumberToString(port)}));
        }
      } else {
        destination_matchers.AddRuleFromString(subnet);
      }
    }
  }

  // Reject any rule where zero positive destination patterns parsed (e.g.
  // subnet+port combinations unsupported by `net::ParseCIDRBlock()`, or
  // invalid domain/CIDR strings) so
  // `StructTraits<DynamicRoutingRuleDataView>::Read()` never receives empty
  // `destination_matchers` and disconnects the Mojo pipe.
  if (destination_matchers.rules().empty()) {
    LogIgnoredRoutingRule(pvd_id, "no valid destination matchers were parsed.");
    return std::nullopt;
  }

  // `ProxyHostMatchingRules::Matches()` falls back to `MatchesImplicitRules()`
  // (loopback, localhost, link-local, and unspecified IPs) because it is
  // shared with proxy bypass lists. Subtract implicit rules so destination
  // inclusion matchers do not steer local traffic to cloud proxies.
  destination_matchers.AddRulesToSubtractImplicit();

  return ProvisioningDomainProxyConfig::RoutingRule(
      std::move(proxies), std::move(destination_matchers));
}

net::ProxyServer::Scheme ParseProvisioningDomainProxyProtocol(
    std::string_view protocol_str) {
  std::string normalized = base::ToLowerASCII(protocol_str);
  static constexpr auto kProtocolMap =
      base::MakeFixedFlatMap<std::string_view, net::ProxyServer::Scheme>({
          {"socks5", net::ProxyServer::SCHEME_SOCKS5},
          {"http-connect", net::ProxyServer::SCHEME_HTTP},
          {"https-connect", net::ProxyServer::SCHEME_HTTPS},
      });
  auto it = kProtocolMap.find(normalized);
  return it != kProtocolMap.end() ? it->second
                                  : net::ProxyServer::SCHEME_INVALID;
}

net::HttpRequestHeaders ResolveExtraHeadersWithValues(
    const std::vector<ProxyExtraHeader>& extra_headers,
    const std::string& profile_id,
    const std::string& accept_languages,
    bool is_isolated_mode) {
  const std::string_view is_isolated_mode_str =
      is_isolated_mode ? "true" : "false";
  std::initializer_list<PlaceholderReplacement> replacements = {
      {kProfileIdPlaceholder, profile_id},
      {kProfileIdCamelPlaceholder, profile_id},
      {kAcceptLanguagePlaceholder, accept_languages},
      {kAcceptLanguageCamelPlaceholder, accept_languages},
      {kIsIsolatedModePlaceholder, is_isolated_mode_str},
      {kIsIsolatedModeCamelPlaceholder, is_isolated_mode_str},
  };

  net::HttpRequestHeaders headers;
  for (const auto& header : extra_headers) {
    if (!net::HttpUtil::IsValidHeaderName(header.key)) {
      continue;
    }

    if (header.type == ProxyExtraHeader::HeaderType::kConstant) {
      if (net::HttpUtil::IsValidHeaderValue(header.value)) {
        headers.SetHeader(header.key, header.value);
      }
      continue;
    }

    if (header.type == ProxyExtraHeader::HeaderType::kVariable) {
      std::string expanded_value = header.value;
      std::string normalized_val = base::ToLowerASCII(header.value);
      if (normalized_val == "profileid" || normalized_val == "profile_id") {
        expanded_value = profile_id;
      } else if (normalized_val == "acceptlanguage" ||
                 normalized_val == "accept_language") {
        expanded_value = accept_languages;
      } else if (normalized_val == "isisolatedmode" ||
                 normalized_val == "is_isolated_mode") {
        expanded_value = is_isolated_mode_str;
      } else {
        ExpandPlaceholders(&expanded_value, replacements);
        // Drop header if it contains unsupported or unrecognized variable
        // placeholders.
        if (expanded_value.find("${") != std::string::npos) {
          continue;
        }
      }
      if (net::HttpUtil::IsValidHeaderValue(expanded_value)) {
        headers.SetHeader(header.key, expanded_value);
      }
    }
  }
  return headers;
}

std::optional<ProvisioningDomainConfig> ParseProxyProvisioningDomainPolicy(
    const base::DictValue& domain_dict) {
  ASSIGN_OR_RETURN(std::string_view pvd_id, domain_dict.FindStr(kPvdIdKey));
  if (!IsValidProvisioningDomainId(pvd_id)) {
    return std::nullopt;
  }

  ProvisioningDomainConfig policy;
  policy.pvd_id = pvd_id;

  if (const base::DictValue* auth_dict = domain_dict.FindDict(kAuthConfigKey)) {
    policy.auth_config = ProxyAuthConfig{
        .type = ParseAuthType(auth_dict->FindStr(kTypeKey).value_or("")),
        .scope = ParseAuthScope(auth_dict->FindStr(kScopeKey).value_or("")),
    };
  }

  const base::ListValue* policy_extra_headers =
      domain_dict.FindList(kExtraHeadersKey);
  if (!policy_extra_headers) {
    policy_extra_headers = domain_dict.FindList(kExtraHeadersHyphenKey);
  }
  policy.extra_headers = ParseExtraHeadersList(policy_extra_headers);

  return policy;
}

std::optional<ProvisioningDomainProxyConfig> ParseProvisioningDomainConfig(
    const base::DictValue& dict) {
  const base::ListValue* proxies_list = nullptr;
  if (const base::Value* proxies_value = dict.Find(kProxiesKey)) {
    proxies_list = proxies_value->GetIfList();
    if (!proxies_list) {
      return std::nullopt;
    }
  }

  const base::ListValue* proxy_match_list = nullptr;
  if (const base::Value* proxy_match_value = dict.Find(kProxyMatchKey)) {
    proxy_match_list = proxy_match_value->GetIfList();
    if (!proxy_match_list) {
      return std::nullopt;
    }
  }

  std::optional<std::string_view> identifier;
  if (const base::Value* identifier_value = dict.Find(kIdentifierKey)) {
    identifier = identifier_value->GetIfStr();
    if (!identifier) {
      return std::nullopt;
    }
  }

  base::Time expires_time;
  if (std::optional<std::string_view> expires_str = dict.FindStr(kExpiresKey)) {
    std::string expires(*expires_str);
    base::Time parsed_expires;
    if (base::Time::FromUTCString(expires.c_str(), &parsed_expires) ||
        base::Time::FromString(expires.c_str(), &parsed_expires)) {
      expires_time = parsed_expires;
    }
  }

  // Protobuf JSON serialization omits repeated fields ("proxies",
  // "proxy-match") when empty. Allow omitted arrays as empty lists, but when
  // both are omitted require both a non-empty "identifier" and a valid
  // "expires" timestamp so unrelated JSON objects (e.g. `{}`,
  // `{"identifier": "req-123", "error": "..."}`) cannot clear cached routes.
  const bool has_identifier = identifier && !identifier->empty();
  if (!proxies_list && !proxy_match_list &&
      (!has_identifier || expires_time.is_null())) {
    return std::nullopt;
  }

  ProvisioningDomainProxyConfig config_data;

  // Parse identifier and expiration time.
  config_data.pvd_id = identifier.value_or("");
  config_data.expires = expires_time;

  // Parse proxies.
  if (proxies_list) {
    for (const auto& proxy_value : *proxies_list) {
      if (!proxy_value.is_dict()) {
        continue;
      }
      auto parsed_proxy = ParseProxy(proxy_value.GetDict());
      if (parsed_proxy.has_value()) {
        config_data.proxy_endpoints.insert(std::move(*parsed_proxy));
      }
    }
  }

  // Parse proxy-match routing rules, pruning any referenced proxy IDs that were
  // unrecognized or rejected by `ParseProxy()` (while keeping explicit
  // `"DIRECT"` entries). If a rule listed proxy IDs and none of them resolved
  // to a valid endpoint, drop the rule at parse time so it cannot produce an
  // empty `net::ProxyList` (which `net::ConfiguredProxyResolutionService`
  // treats as forcing `DIRECT` instead of falling through to lower-priority
  // rules, PAC scripts, or system proxy settings).
  if (!proxy_match_list) {
    return config_data;
  }

  for (const auto& match_value : *proxy_match_list) {
    if (!match_value.is_dict()) {
      continue;
    }
    std::optional<ProvisioningDomainProxyConfig::RoutingRule> routing_rule =
        ParseRoutingRule(match_value.GetDict(), config_data.pvd_id);
    if (!routing_rule.has_value()) {
      continue;
    }
    std::erase_if(routing_rule->proxies, [&](const std::string& proxy_id) {
      return proxy_id != kDirectProxyId &&
             !config_data.proxy_endpoints.contains(proxy_id);
    });
    if (routing_rule->proxies.empty()) {
      LOG_POLICY(WARNING, ENTERPRISE_PROXY)
          << "Ignoring proxy-match rule in PvD '" << config_data.pvd_id
          << "' because none of its referenced proxy endpoints are valid.";
      continue;
    }
    config_data.routing_rules.push_back(std::move(*routing_rule));
  }

  return config_data;
}

std::optional<ProvisioningDomainProxyConfig> ParseProvisioningDomainConfig(
    const std::string& json_response) {
  std::optional<base::DictValue> parsed_json =
      base::JSONReader::ReadDict(json_response, 0);
  if (!parsed_json.has_value()) {
    return std::nullopt;
  }

  return ParseProvisioningDomainConfig(*parsed_json);
}

const ProvisioningDomainProxyConfig::ProxyEndpoint* FindMatchingProxyEndpoint(
    const ProvisioningDomainProxyConfig& config,
    const GURL& destination_url,
    const net::ProxyChain& proxy_chain) {
  if (!destination_url.is_valid()) {
    return nullptr;
  }

#if BUILDFLAG(IS_IOS)
  const std::optional<GURL> stripped_destination_url =
      StripTrailingDotFromHost(destination_url);
#endif  // BUILDFLAG(IS_IOS)

  for (const auto& rule : config.routing_rules) {
    bool matches = rule.destination_matchers.Matches(destination_url);
#if BUILDFLAG(IS_IOS)
    if (!matches && stripped_destination_url.has_value()) {
      matches = rule.destination_matchers.Matches(*stripped_destination_url);
    }
#endif  // BUILDFLAG(IS_IOS)
    if (!matches) {
      continue;
    }
    for (const std::string& proxy_id : rule.proxies) {
      auto it = config.proxy_endpoints.find(proxy_id);
      if (it != config.proxy_endpoints.end() &&
          it->second.proxy_chain == proxy_chain) {
        return &it->second;
      }
    }
  }

  return nullptr;
}

std::string ComputePolicyHash(const ProvisioningDomainConfig& policy_config) {
  // `policy::PolicyValueHash()` can't be used: it builds on `base::FastHash()`
  // and `base::HashInts()`, which are seeded per process when DCHECKs are on
  // and aren't guaranteed stable across releases. `base::DictValue` keys are
  // sorted, so the JSON form is canonical.
  std::optional<std::string> json =
      base::WriteJson(ProvisioningDomainConfigToDict(policy_config));
  CHECK(json.has_value());
  return base::NumberToString(base::PersistentHash(*json));
}

base::DictValue ProvisioningDomainConfigToDict(
    const ProvisioningDomainConfig& policy_config) {
  base::DictValue dict;
  dict.Set(kPvdIdKey, policy_config.pvd_id);
  if (policy_config.auth_config.has_value()) {
    dict.Set(kAuthConfigKey, AuthConfigToDict(*policy_config.auth_config));
  }
  if (!policy_config.extra_headers.empty()) {
    dict.Set(kExtraHeadersKey, ExtraHeadersToList(policy_config.extra_headers));
  }
  return dict;
}

base::DictValue ProvisioningDomainProxyConfigToDict(
    const ProvisioningDomainProxyConfig& proxy_config) {
  base::DictValue dict;
  dict.Set(kIdentifierKey, proxy_config.pvd_id);
  dict.Set("state", ProvisioningDomainStateToString(proxy_config.state));
  if (!proxy_config.expires.is_null()) {
    dict.Set(kExpiresKey, net::HttpUtil::TimeFormatHTTP(proxy_config.expires));
  }

  base::ListValue endpoints_list;
  for (const auto& [id, endpoint] : proxy_config.proxy_endpoints) {
    if (!endpoint.proxy_chain.is_single_proxy()) {
      continue;
    }
    const net::ProxyServer& proxy_server = endpoint.proxy_chain.First();
    std::optional<std::string_view> protocol =
        ProvisioningDomainProxyProtocolToString(proxy_server.scheme());
    if (!protocol.has_value()) {
      continue;
    }

    base::DictValue endpoint_dict;
    endpoint_dict.Set(kIdentifierKey, id);
    endpoint_dict.Set(kProtocolKey, *protocol);
    endpoint_dict.Set(kProxyKey, net::ProxyServerToProxyUri(proxy_server));
    base::DictValue chrome_dict;
    if (endpoint.auth.has_value()) {
      chrome_dict.Set(kAuthKey, AuthConfigToDict(*endpoint.auth));
    }
    if (!endpoint.extra_headers.empty()) {
      chrome_dict.Set(kExtraHeadersKey,
                      ExtraHeadersToList(endpoint.extra_headers));
    }
    if (!chrome_dict.empty()) {
      endpoint_dict.Set(kGoogleChromeKey, std::move(chrome_dict));
    }
    endpoints_list.Append(std::move(endpoint_dict));
  }
  dict.Set(kProxiesKey, std::move(endpoints_list));

  base::ListValue rules_list;
  for (const auto& rule : proxy_config.routing_rules) {
    base::ListValue matchers_list;
    for (const auto& matcher_rule : rule.destination_matchers.rules()) {
      std::string rule_str = matcher_rule->ToString();
      if (rule_str != net::ProxyHostMatchingRules::kSubtractImplicitBypasses) {
        matchers_list.Append(std::move(rule_str));
      }
    }
    if (matchers_list.empty()) {
      continue;
    }

    base::DictValue rule_dict;
    base::ListValue proxies_list;
    for (const auto& proxy_id : rule.proxies) {
      proxies_list.Append(proxy_id);
    }
    rule_dict.Set(kProxiesKey, std::move(proxies_list));
    rule_dict.Set(kDomainsKey, std::move(matchers_list));
    rules_list.Append(std::move(rule_dict));
  }
  dict.Set(kProxyMatchKey, std::move(rules_list));

  return dict;
}

bool IsSecureGatewayEnabled(PrefService* prefs) {
  CHECK(prefs);
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  return IsDynamicRouteFetchingEnabled() &&
         !prefs->GetList(kProxyProvisioningDomains).empty();
#else
  return false;
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
}

std::optional<BasicAuthChallengeParams> ParseBasicAuthChallengeParams(
    std::string_view challenge) {
  std::optional<std::string_view> param_list =
      ExtractBasicAuthParamList(challenge);
  if (!param_list.has_value()) {
    return std::nullopt;
  }

  BasicAuthChallengeParams params;
  net::HttpUtil::NameValuePairsIterator iter(
      *param_list, /*delimiter=*/',',
      net::HttpUtil::NameValuePairsIterator::Values::REQUIRED,
      net::HttpUtil::NameValuePairsIterator::Quotes::STRICT_QUOTES);
  while (iter.GetNext()) {
    if (!net::HttpUtil::IsToken(iter.name()) ||
        (!iter.value_is_quoted() && !net::HttpUtil::IsToken(iter.value()))) {
      return std::nullopt;
    }
    auto [_, inserted] =
        params.try_emplace(base::ToLowerASCII(iter.name()), iter.value());
    if (!inserted) {
      return std::nullopt;
    }
  }
  if (!iter.valid() || params.empty()) {
    return std::nullopt;
  }
  return params;
}

std::optional<BasicAuthChallengeParams> ExtractMatchingBasicAuthChallengeParams(
    const net::AuthChallengeInfo& auth_info,
    const net::HttpResponseHeaders* response_headers) {
  if (!base::EqualsCaseInsensitiveASCII(auth_info.scheme,
                                        net::kBasicAuthScheme)) {
    return std::nullopt;
  }

  if (response_headers) {
    std::optional<BasicAuthChallengeParams> matched_params;
    size_t iter = 0;
    std::optional<std::string_view> header_value;
    while ((header_value = response_headers->EnumerateHeader(
                &iter, kProxyAuthenticateHeader))) {
      if (!HasBasicAuthScheme(*header_value)) {
        continue;
      }
      // Fail closed if any `Basic` challenge header is malformed under strict
      // parsing so we cannot skip past a header that `//net`'s non-strict
      // parser selected and inadvertently read `url=` from a later header.
      std::optional<BasicAuthChallengeParams> params =
          ParseBasicAuthChallengeParams(*header_value);
      if (!params.has_value()) {
        return std::nullopt;
      }
      if (!HasMatchingRealm(*params, auth_info.realm)) {
        continue;
      }
      if (matched_params.has_value()) {
        return std::nullopt;
      }
      matched_params = std::move(params);
    }
    return matched_params;
  }

  if (!auth_info.challenge.empty()) {
    std::optional<BasicAuthChallengeParams> params =
        ParseBasicAuthChallengeParams(auth_info.challenge);
    if (params.has_value() && HasMatchingRealm(*params, auth_info.realm)) {
      return params;
    }
  }
  return std::nullopt;
}

bool IsValidProvisioningDomainId(std::string_view pvd_id) {
  if (pvd_id.empty()) {
    return false;
  }

  for (char c : pvd_id) {
    if (!base::IsAsciiPrintable(c) || base::IsAsciiWhitespace(c) || c == '/' ||
        c == '?' || c == '#' || c == '@' || c == '\\' || c == '%') {
      return false;
    }
  }

  // Reject a trailing colon (e.g. "example.com:"), which `GURL` silently
  // accepts as an empty port.
  if (pvd_id.back() == ':') {
    return false;
  }

  const GURL url(
      base::StrCat({url::kHttpsScheme, url::kStandardSchemeSeparator, pvd_id}));
  if (!url.is_valid() || !url.SchemeIs(url::kHttpsScheme) || !url.has_host() ||
      url.has_username() || url.has_password() || url.path() != "/" ||
      url.has_query() || url.has_ref()) {
    return false;
  }

  // Reject non-DNS hostnames (e.g. wildcards, empty labels, or punctuation
  // accepted by `GURL` via `kHostCharLookup`) while keeping valid hostnames
  // and IP literals.
  if (!url.HostIsIPAddress() &&
      !net::IsCanonicalizedHostCompliant(url.host())) {
    return false;
  }

  // Reject port 0 (e.g. "example.com:0"), which `GURL` parses as valid.
  if (url.IntPort() == 0) {
    return false;
  }

  return true;
}

}  // namespace enterprise_net

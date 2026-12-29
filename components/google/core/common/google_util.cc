// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/google/core/common/google_util.h"

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <compare>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/fixed_flat_set.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/i18n/language_tag.h"
#include "base/no_destructor.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "components/google/core/common/google_switches.h"
#include "components/google/core/common/google_tld_list.h"
#include "components/google/core/common/search_host_override.h"
#include "components/url_formatter/url_fixer.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "net/base/url_util.h"
#include "url/gurl.h"
#include "url/scheme_host_port.h"

namespace google_util {

// Helpers --------------------------------------------------------------------

namespace {

// Stores TLDs inline in .rodata to avoid dynamic ELF relocations; 7 bytes holds
// the longest entry in google_tld_list.h (6 chars).
struct FixedTld {
  std::array<char, 7> chars{};
  uint8_t length = 0;

  // Needed for brace-init with literals.
  // NOLINTNEXTLINE(google-explicit-constructor)
  consteval FixedTld(const char* s) {
    std::string_view sv(s);
    CHECK_LE(sv.size(), chars.size());
    length = static_cast<uint8_t>(sv.size());
    base::span(chars).copy_prefix_from(sv);
  }

  constexpr explicit operator std::string_view() const LIFETIME_BOUND {
    return std::string_view(chars).substr(0, length);
  }

  friend constexpr auto operator<=>(const FixedTld& lhs, const FixedTld& rhs) {
    return std::string_view(lhs) <=> std::string_view(rhs);
  }
  friend constexpr auto operator<=>(const FixedTld& lhs, std::string_view rhs) {
    return std::string_view(lhs) <=> rhs;
  }
};

constexpr auto kGoogleTlds =
    base::MakeFixedFlatSet<FixedTld>({GOOGLE_TLD_LIST});

bool IsPathHomePageBase(std::string_view path) {
  return (path == "/") || (path == "/webhp");
}

// Removes a single trailing dot if present in |host|.
void StripTrailingDot(std::string_view* host) {
  if (base::EndsWith(*host, ".")) {
    host->remove_suffix(1);
  }
}

// True if the given canonical |host| is "[www.]<domain_in_lower_case>.<TLD>"
// with a valid TLD that appears in |allowed_tlds|. If |subdomain_permission| is
// ALLOW_SUBDOMAIN, we check against host "*.<domain_in_lower_case>.<TLD>"
// instead.
template <typename Container>
bool IsValidHostName(std::string_view host,
                     std::string_view domain_in_lower_case,
                     SubdomainPermission subdomain_permission,
                     const Container& allowed_tlds) {
  // Fast path to avoid searching the registry set.
  if (host.find(domain_in_lower_case) == std::string_view::npos) {
    return false;
  }

  std::optional<std::string_view> tld =
      net::registry_controlled_domains::GetCanonicalHostRegistry(
          host, net::registry_controlled_domains::EXCLUDE_UNKNOWN_REGISTRIES,
          net::registry_controlled_domains::EXCLUDE_PRIVATE_REGISTRIES);
  if (!tld.has_value() || tld->empty()) {
    return false;
  }

  // Removes the tld and the preceding dot.
  std::string_view host_minus_tld =
      host.substr(0, host.length() - tld->size() - 1);

  // Remove the trailing dot from tld if present, as for Google domains it's the
  // same page.
  StripTrailingDot(&*tld);
  if (!allowed_tlds.contains(*tld)) {
    return false;
  }

  if (base::EqualsCaseInsensitiveASCII(host_minus_tld, domain_in_lower_case)) {
    return true;
  }

  if (subdomain_permission == ALLOW_SUBDOMAIN) {
    std::string dot_domain = base::StrCat({".", domain_in_lower_case});
    return base::EndsWith(host_minus_tld, dot_domain,
                          base::CompareCase::INSENSITIVE_ASCII);
  }

  std::string www_domain = base::StrCat({"www.", domain_in_lower_case});
  return base::EqualsCaseInsensitiveASCII(host_minus_tld, www_domain);
}

// True if |url| is a valid URL with HTTP or HTTPS scheme. If |port_permission|
// is DISALLOW_NON_STANDARD_PORTS, this also requires |url| to use the standard
// port for its scheme (80 for HTTP, 443 for HTTPS).
bool IsValidURL(const GURL& url, PortPermission port_permission) {
  static bool g_ignore_port_numbers =
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kIgnoreGooglePortNumbers);
  return url.is_valid() && url.SchemeIsHTTPOrHTTPS() &&
         (!url.has_port() || g_ignore_port_numbers ||
          (port_permission == ALLOW_NON_STANDARD_PORTS));
}

bool IsCanonicalHostGoogleHostname(std::string_view canonical_host,
                                   SubdomainPermission subdomain_permission) {
  const GURL& base_url(CommandLineGoogleBaseURL());
  if (base_url.is_valid() && (canonical_host == base_url.host())) {
    return true;
  }
  const GURL& base_suggestion_url(CommandLineGoogleBaseSuggestionURL());
  if (base_suggestion_url.is_valid() &&
      (canonical_host == base_suggestion_url.host())) {
    return true;
  }
  if (IsValidHostName(canonical_host, "google", subdomain_permission,
                      kGoogleTlds)) {
    return true;
  }

  // The search host override is a google.com subdomain, which the check above
  // already accepts when subdomains are allowed.
  return subdomain_permission == DISALLOW_SUBDOMAIN &&
         MatchesGoogleSearchHostOverride(canonical_host);
}

bool IsCanonicalHostYoutubeHostname(std::string_view canonical_host,
                                    SubdomainPermission subdomain_permission) {
  static constexpr auto youtube_tlds =
      base::MakeFixedFlatSet<FixedTld>({YOUTUBE_TLD_LIST});

  return IsValidHostName(canonical_host, "youtube", subdomain_permission,
                         youtube_tlds);
}

// True if |url| is a valid URL with a host that is in the static list of
// Google subdomains for google search, and an HTTP or HTTPS scheme. Requires
// |url| to use the standard port for its scheme (80 for HTTP, 443 for HTTPS).
bool IsGoogleSearchSubdomainUrl(const GURL& url) {
  if (!IsValidURL(url, PortPermission::DISALLOW_NON_STANDARD_PORTS)) {
    return false;
  }

  std::string_view host(url.host());
  StripTrailingDot(&host);

  static constexpr auto google_subdomains =
      base::MakeFixedFlatSet<std::string_view>(
          {"ipv4.google.com", "ipv6.google.com"});

  return google_subdomains.contains(host);
}

// Reads and caches a URL from a CommandLine switch, re-parsing if the switch
// value changes (e.g. in unit tests).
//
// Use as a static base::NoDestructor<CommandLineURLFetcher>.
class CommandLineURLFetcher {
 public:
  explicit CommandLineURLFetcher(std::string_view switch_name)
      : switch_name_(switch_name) {}

  // Return the GURL from command-line. As unit tests may change the
  // command-line after the first call to this method, cache the command-line
  // value and update the GURL if it changed.
  const GURL& GetFromCommandLine(base::CommandLine* command_line) {
    std::string switch_value =
        command_line->GetSwitchValueASCII(switch_name_);
    if (cached_switch_value_ != switch_value) {
      cached_switch_value_ = std::move(switch_value);
      cached_url_value_ = url_formatter::FixupURL(cached_switch_value_);
      if (!cached_url_value_.is_valid() || cached_url_value_.has_query() ||
          cached_url_value_.has_ref()) {
        cached_url_value_ = GURL();
      }
    }

    return cached_url_value_;
  }

 private:
  const std::string_view switch_name_;
  std::string cached_switch_value_;
  GURL cached_url_value_;
};

}  // namespace

BASE_FEATURE(kIsViewerGoogleSearchUrl, base::FEATURE_ENABLED_BY_DEFAULT);

// Global functions -----------------------------------------------------------

const char kGoogleHomepageURL[] = "https://www.google.com/";
const char kGoogleSearchPrewarmPath[] = "/search/warmup.html";

bool HasGoogleSearchQueryParam(std::string_view str) {
  url::Component query(0, static_cast<int>(str.length())), key, value;
  while (url::ExtractQueryKeyValue(str, &query, &key, &value)) {
    std::string key_str = base::ToLowerASCII(
        base::UnescapeBinaryURLComponent(str.substr(key.begin, key.len)));
    if (key_str == "q" || key_str == "as_q" || key_str == "imgurl") {
      return true;
    }
  }
  return false;
}

std::string GetGoogleLocale(const std::string& application_locale) {
  // Google does not recognize "nb" for Norwegian Bokmal; it uses "no".
  return (application_locale == "nb") ? "no" : application_locale;
}

base::i18n::LanguageTag GetGoogleLocale(
    const base::i18n::LanguageTag& application_locale) {
  // Google does not recognize "nb" for Norwegian Bokmal; it uses "no".
  if (application_locale == base::i18n::GetKnownLanguageTag("nb")) {
    return base::i18n::GetKnownLanguageTag("no");
  }
  return application_locale;
}

GURL AppendGoogleLocaleParam(const GURL& url,
                             const std::string& application_locale) {
  return net::AppendQueryParameter(url, "hl",
                                   GetGoogleLocale(application_locale));
}

GURL AppendGoogleLocaleParam(
    const GURL& url,
    const base::i18n::LanguageTag& application_locale) {
  return net::AppendQueryParameter(
      url, "hl", GetGoogleLocale(application_locale).tag_string());
}

std::string GetGoogleCountryCode(const GURL& google_homepage_url) {
  std::string_view google_hostname = google_homepage_url.host();
  // TODO(igorcov): This needs a fix for case when the host has a trailing dot,
  // like "google.com./". https://crbug.com/720295.
  const size_t last_dot = google_hostname.find_last_of('.');
  if (last_dot == std::string::npos) {
    return std::string();
  }
  std::string_view country_code = google_hostname.substr(last_dot + 1);
  // Assume the com TLD implies the US.
  if (country_code == "com") {
    return "us";
  }
  // Google uses the Unicode Common Locale Data Repository (CLDR), and the CLDR
  // code for the UK is "gb".
  if (country_code == "uk") {
    return "gb";
  }
  // Catalonia does not have a CLDR country code, since it's a region in Spain,
  // so use Spain instead.
  if (country_code == "cat") {
    return "es";
  }
  return std::string(country_code);
}

GURL GetGoogleSearchURL(const GURL& google_homepage_url) {
  // To transform the homepage URL into the corresponding search URL, add the
  // "search" and the "q=" query string.
  GURL::Replacements replacements;
  replacements.SetPathStr("search");
  replacements.SetQueryStr("q=");
  return google_homepage_url.ReplaceComponents(replacements);
}

const GURL& CommandLineGoogleBaseURL() {
  static base::NoDestructor<CommandLineURLFetcher> kFetcher(
      switches::kGoogleBaseURL);
  return kFetcher->GetFromCommandLine(base::CommandLine::ForCurrentProcess());
}

const GURL& CommandLineGoogleBaseSuggestionURL() {
  static base::NoDestructor<CommandLineURLFetcher> kFetcher(
      switches::kGoogleBaseSuggestionURL);
  return kFetcher->GetFromCommandLine(base::CommandLine::ForCurrentProcess());
}

bool StartsWithCommandLineGoogleBaseURL(const GURL& url) {
  const GURL& base_url(CommandLineGoogleBaseURL());
  return base_url.is_valid() &&
         base::StartsWith(url.possibly_invalid_spec(), base_url.spec(),
                          base::CompareCase::SENSITIVE);
}

std::string GetGoogleSearchHostOverride() {
  // Check the command line first so that --google-base-url doesn't activate the
  // field trial. Don't access the feature before the FeatureList is
  // initialized, e.g. very early during startup.
  if (CommandLineGoogleBaseURL().is_valid() ||
      !base::FeatureList::GetInstance() ||
      !base::FeatureList::IsEnabled(kGoogleSearchHostOverride)) {
    return std::string();
  }

  // Only accept well-formed subdomains of google.com, e.g. "alt.google.com",
  // that are already canonical apart from their case.
  const std::string raw_host = kGoogleSearchHostOverrideHostname.Get();
  url::CanonHostInfo host_info;
  std::string host = net::CanonicalizeHost(raw_host, &host_info);
  if (host_info.IsIPAddress() ||
      !base::EqualsCaseInsensitiveASCII(host, raw_host) ||
      !net::IsCanonicalizedHostCompliant(host) ||
      !base::EndsWith(host, ".google.com")) {
    return std::string();
  }
  return host;
}

bool MatchesGoogleSearchHostOverride(std::string_view host) {
  StripTrailingDot(&host);
  // Check the suffix first so that other hosts don't query the feature.
  if (!base::EndsWith(host, ".google.com")) {
    return false;
  }
  const std::string search_host_override = GetGoogleSearchHostOverride();
  return !search_host_override.empty() && host == search_host_override;
}

GURL ApplyGoogleSearchHostOverride(const GURL& url) {
  static const base::NoDestructor<url::SchemeHostPort> kGoogleHomepage{
      GURL(kGoogleHomepageURL)};
  // Compare outer SchemeHostPort rather than url::IsSameOriginWith() so
  // blob:/filesystem: URLs with an inner www.google.com origin are not matched.
  if (url::SchemeHostPort(url) != *kGoogleHomepage) {
    return url;
  }
  const std::string search_host_override = GetGoogleSearchHostOverride();
  if (search_host_override.empty()) {
    return url;
  }
  GURL::Replacements replacements;
  replacements.SetHostStr(search_host_override);
  return url.ReplaceComponents(replacements);
}

bool IsGoogleDomainUrl(const GURL& url,
                       SubdomainPermission subdomain_permission,
                       PortPermission port_permission) {
  return IsValidURL(url, port_permission) &&
         IsCanonicalHostGoogleHostname(url.host(), subdomain_permission);
}

bool IsGoogleHostname(std::string_view host,
                      SubdomainPermission subdomain_permission) {
  url::CanonHostInfo host_info;
  return IsCanonicalHostGoogleHostname(net::CanonicalizeHost(host, &host_info),
                                       subdomain_permission);
}

bool IsGoogleHomePageUrl(const GURL& url) {
  // First check to see if this has a Google domain.
  if (!IsGoogleDomainUrl(url, DISALLOW_SUBDOMAIN,
                         DISALLOW_NON_STANDARD_PORTS) &&
      !IsGoogleSearchSubdomainUrl(url)) {
    return false;
  }

  // Make sure the path is a known home page path.
  std::string_view path(url.path());
  return IsPathHomePageBase(path) ||
         base::StartsWith(path, "/ig", base::CompareCase::INSENSITIVE_ASCII);
}

bool IsGoogleSearchUrl(const GURL& url) {
  // First check to see if this has a Google domain.
  if (!IsGoogleDomainUrl(url, DISALLOW_SUBDOMAIN,
                         DISALLOW_NON_STANDARD_PORTS) &&
      !IsGoogleSearchSubdomainUrl(url)) {
    return false;
  }

  // Make sure the path is a known search path.
  std::string_view path(url.path());
  bool is_home_page_base = IsPathHomePageBase(path);
  bool is_search_url =
      is_home_page_base || path == "/search" || path == "/imgres";
  if (base::FeatureList::IsEnabled(kIsViewerGoogleSearchUrl)) {
    is_search_url |= path == "/viewer" || base::StartsWith(path, "/viewer/");
  }
  if (!is_search_url) {
    return false;
  }

  // Check for query parameter in URL parameter and hash fragment, depending on
  // the path type.
  return HasGoogleSearchQueryParam(url.ref()) ||
         (!is_home_page_base && HasGoogleSearchQueryParam(url.query()));
}

bool IsGoogleSearchPrewarmUrl(const GURL& url) {
  if (!IsGoogleDomainUrl(url, DISALLOW_SUBDOMAIN,
                         DISALLOW_NON_STANDARD_PORTS) &&
      !IsGoogleSearchSubdomainUrl(url)) {
    return false;
  }

  return base::EndsWith(url.path(), kGoogleSearchPrewarmPath,
                        base::CompareCase::INSENSITIVE_ASCII);
}

bool IsYoutubeDomainUrl(const GURL& url,
                        SubdomainPermission subdomain_permission,
                        PortPermission port_permission) {
  return IsValidURL(url, port_permission) &&
         IsCanonicalHostYoutubeHostname(url.host(), subdomain_permission);
}

bool IsGoogleAssociatedDomainUrl(const GURL& url) {
  if (IsGoogleDomainUrl(url, ALLOW_SUBDOMAIN, ALLOW_NON_STANDARD_PORTS)) {
    return true;
  }

  if (IsYoutubeDomainUrl(url, ALLOW_SUBDOMAIN, ALLOW_NON_STANDARD_PORTS)) {
    return true;
  }

  // Some domains don't have international TLD extensions, so testing for them
  // is very straightforward.
  static auto kSuffixesToSetHeadersFor = std::to_array<const char*>({
      ".android.com",
      ".doubleclick.com",
      ".doubleclick.net",
      ".ggpht.com",
      ".googleadservices.com",
      ".googleapis.com",
      ".googlesyndication.com",
      ".googleusercontent.com",
      ".googlevideo.com",
      ".gstatic.com",
      ".litepages.googlezip.net",
      ".youtubekids.com",
      ".ytimg.com",
  });
  const std::string_view host(url.host());
  for (auto* i : kSuffixesToSetHeadersFor) {
    if (base::EndsWith(host, i, base::CompareCase::INSENSITIVE_ASCII)) {
      return true;
    }
  }

  // Exact hostnames in lowercase to set headers for.
  static auto kHostsToSetHeadersFor = std::to_array<const char*>({
      "googleweblight.com",
  });
  for (auto* i : kHostsToSetHeadersFor) {
    if (base::EqualsCaseInsensitiveASCII(host, i)) {
      return true;
    }
  }

  return false;
}

const std::vector<std::string>& GetGoogleRegistrableDomains() {
  static base::NoDestructor<std::vector<std::string>>
      kGoogleRegisterableDomains([]() {
        std::vector<std::string> domains;
        domains.reserve(kGoogleTlds.size());
        for (const FixedTld& tld : kGoogleTlds) {
          std::string domain = base::StrCat({"google.", std::string_view(tld)});

          // The Google TLD list might contain domains that are not considered
          // to be registrable domains by net::registry_controlled_domains.
          if (GetDomainAndRegistry(domain,
                                   net::registry_controlled_domains::
                                       INCLUDE_PRIVATE_REGISTRIES) != domain) {
            continue;
          }

          domains.push_back(domain);
        }

        return domains;
      }());

  return *kGoogleRegisterableDomains;
}

GURL AppendToAsyncQueryParam(const GURL& url,
                             const std::string& key,
                             const std::string& value) {
  const std::string param_name = "async";
  const std::string key_value = key + ":" + value;
  bool replaced = false;
  const std::string_view input = url.query();
  url::Component cursor(0, input.size());
  std::string output;
  url::Component key_range, value_range;
  while (url::ExtractQueryKeyValue(input, &cursor, &key_range, &value_range)) {
    const std::string_view input_key =
        input.substr(key_range.begin, key_range.len);
    std::string key_value_pair(
        input.substr(key_range.begin, value_range.end() - key_range.begin));
    if (!replaced && input_key == param_name) {
      // Check |replaced| as only the first match should be replaced.
      replaced = true;
      key_value_pair += "," + key_value;
    }
    if (!output.empty()) {
      output += "&";
    }

    output += key_value_pair;
  }
  if (!replaced) {
    if (!output.empty()) {
      output += "&";
    }

    output += (param_name + "=" + key_value);
  }
  GURL::Replacements replacements;
  replacements.SetQueryStr(output);
  return url.ReplaceComponents(replacements);
}

GoogleSearchMode GoogleSearchModeFromUrl(const GURL& url) {
  static_assert(GoogleSearchMode::kMaxValue == GoogleSearchMode::kFlights,
                "This function should be updated if new values are added to "
                "GoogleSearchMode");

  std::string_view query_str = url.query();
  url::Component query(0, static_cast<int>(url.query().length()));
  url::Component key, value;
  GoogleSearchMode mode = GoogleSearchMode::kUnspecified;
  while (url::ExtractQueryKeyValue(query_str, &query, &key, &value)) {
    std::string_view key_str = query_str.substr(key.begin, key.len);
    if (key_str != "tbm") {
      continue;
    }
    if (mode != GoogleSearchMode::kUnspecified) {
      // There is more than one tbm parameter, which is not expected. Return
      // kUnknown to signify the result can't be trusted.
      return GoogleSearchMode::kUnknown;
    }
    std::string_view value_str = query_str.substr(value.begin, value.len);
    if (value_str == "isch") {
      mode = GoogleSearchMode::kImages;
    } else if (value_str == "web") {
      mode = GoogleSearchMode::kWeb;
    } else if (value_str == "nws") {
      mode = GoogleSearchMode::kNews;
    } else if (value_str == "shop") {
      mode = GoogleSearchMode::kShopping;
    } else if (value_str == "vid") {
      mode = GoogleSearchMode::kVideos;
    } else if (value_str == "bks") {
      mode = GoogleSearchMode::kBooks;
    } else if (value_str == "flm") {
      mode = GoogleSearchMode::kFlights;
    } else if (value_str == "lcl") {
      mode = GoogleSearchMode::kLocal;
    } else {
      mode = GoogleSearchMode::kUnknown;
    }
  }
  if (mode == GoogleSearchMode::kUnspecified) {
    // No tbm query parameter means this is the Web mode.
    mode = GoogleSearchMode::kWeb;
  }
  return mode;
}

}  // namespace google_util

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/core/browser/db/sb_protocol_manager_util.h"

#include <algorithm>
#include <string_view>

#include "base/base64.h"
#include "base/feature_list.h"
#include "base/hash/hash.h"
#include "base/metrics/histogram_functions.h"
#include "base/not_fatal_until.h"
#include "base/rand_util.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/safe_browsing/core/browser/db/sb_protocol_config.h"
#include "components/safe_browsing/core/common/features.h"
#include "crypto/hash.h"
#include "google_apis/google_api_keys.h"
#include "net/base/ip_address.h"
#include "net/base/net_errors.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "net/http/http_request_headers.h"
#include "url/url_canon_stdstring.h"
#include "url/url_util.h"

using base::Time;
namespace safe_browsing {

// Can be overriden by tests.
const char* g_sbv4_url_prefix_for_testing = nullptr;
const char* g_sbv5_url_prefix_for_testing = nullptr;

const char kSbV4UrlPrefix[] = "https://safebrowsing.googleapis.com/v4";
const char kSbV5UrlPrefix[] = "https://safebrowsing.googleapis.com/v5";

const base::FilePath::CharType kStoreSuffix[] = FILE_PATH_LITERAL(".store");

namespace {

// The default URL prefix where browser reports safe browsing hits and malware
// details.
const char kSbReportsURLPrefix[] =
    "https://safebrowsing.google.com/safebrowsing";

std::string Unescape(const std::string& url) {
  std::string unescaped_str(url);
  const int kMaxLoopIterations = 1024;
  size_t old_size = 0;
  int loop_var = 0;
  do {
    old_size = unescaped_str.size();
    unescaped_str = base::UnescapeBinaryURLComponent(unescaped_str);
  } while (old_size != unescaped_str.size() &&
           ++loop_var <= kMaxLoopIterations);

  return unescaped_str;
}

std::string Escape(const std::string& url) {
  std::string escaped_str;
  // The escaped string is larger so allocate double the length to reduce the
  // chance of the string being grown.
  escaped_str.reserve(url.length() * 2);
  for (size_t i = 0; i < url.length(); i++) {
    unsigned char c = static_cast<unsigned char>(url[i]);
    if (c <= ' ' || c > '~' || c == '#' || c == '%') {
      escaped_str += '%';
      base::AppendHexEncodedByte(c, escaped_str);
    } else {
      escaped_str += c;
    }
  }

  return escaped_str;
}

void GenerateHostVariantsToCheckV5(const std::string& host,
                                   std::vector<std::string>* hosts) {
  // Per the Safe Browsing Protocol spec, we try the host, and also up to 4
  // hostnames formed by starting with the last 5 components and successively
  // removing the leading component.  The last component isn't examined alone,
  // since it's not a full site.
  //
  // In v5, the base component is the eTLD+1 instead of TLD+1. We use
  // net::registry_controlled_domains to avoid including the eTLD in the host
  // variants, excluding private registries. This can sometimes unlock one
  // additional host that can be checked (which otherwise would have been
  // wasted on the eTLD).
  // Note: This will automatically fall back to TLD+1 for unknown registries.
  const size_t kMaxHostsToCheck = 4;
  // `host` was canonicalized by SBProtocolManagerUtil::CanonicalizeUrl(), whose
  // final steps run Unescape() followed by Escape() (which leaves printable
  // ASCII characters like '*' unescaped, while escaping characters like spaces,
  // '#', and '%'). GetDomainAndRegistry() internally runs
  // net::CanonicalizeHost(), which applies standard GURL host escaping and
  // re-escapes characters like '*' to "%2A". Re-apply Unescape() and Escape()
  // to the returned eTLD+1 so it uses the same Safe Browsing escaping as
  // `host`.
  std::string etld_plus_one =
      Escape(Unescape(net::registry_controlled_domains::GetDomainAndRegistry(
          host,
          /*filter=*/
          net::registry_controlled_domains::EXCLUDE_PRIVATE_REGISTRIES)));

  if (etld_plus_one.empty()) {
    // eTLD+1 is only empty when a TLD+1 does not exist (e.g., single-label
    // hosts like "localhost" or hostnames that are themselves registries like
    // "co.uk"). In those cases, check only the exact hostname.
    hosts->push_back(host);
    return;
  }

  // Note that because blocklist checking is simple, it doesn't matter what
  // order we check the components.

  CHECK(base::EndsWith(host, etld_plus_one));
  // Example: For a.b.c.d.e.f.co.uk, this line adds f.co.uk.
  hosts->push_back(etld_plus_one);
  // If there are subcomponents before eTLD+1, scan backwards for preceding
  // dots to generate host suffixes up to kMaxHostsToCheck.
  // Example: This would add e.f.co.uk, d.e.f.co.uk, and c.d.e.f.co.uk.
  if (host.size() > etld_plus_one.size()) {
    size_t dot_pos = host.size() - etld_plus_one.size() - 1;
    CHECK_EQ(host[dot_pos], '.');
    while (hosts->size() < kMaxHostsToCheck) {
      dot_pos = host.rfind('.', dot_pos - 1);
      if (dot_pos == std::string::npos) {
        break;
      }
      hosts->push_back(host.substr(dot_pos + 1));
    }
    // Example: This would add a.b.c.d.e.f.co.uk.
    hosts->push_back(host);
  }
}

void GenerateHostVariantsToCheckV4(const std::string& host,
                                   std::vector<std::string>* hosts) {
  // Per the Safe Browsing Protocol v2 spec, we try the host, and also up to 4
  // hostnames formed by starting with the last 5 components and successively
  // removing the leading component.  The last component isn't examined alone,
  // since it's the TLD or a subcomponent thereof.
  //
  // Note that we don't need to be clever about stopping at the "real" eTLD --
  // the data on the server side has been filtered to ensure it will not
  // blocklist a whole TLD, and it's not significantly slower on our side to
  // just check too much.
  //
  // Also note that because we have a simple blocklist, not some sort of complex
  // allowlist-in-blocklist or vice versa, it doesn't matter what order we check
  // these in.
  const size_t kMaxHostsToCheck = 4;
  bool skipped_last_component = false;
  for (std::string::const_reverse_iterator i(host.rbegin());
       i != host.rend() && hosts->size() < kMaxHostsToCheck; ++i) {
    if (*i == '.') {
      if (skipped_last_component) {
        hosts->emplace_back(i.base(), host.end());
      } else {
        skipped_last_component = true;
      }
    }
  }
  hosts->push_back(host);
}

}  // namespace

void SetSbV4UrlPrefixForTesting(const char* url_prefix) {
  g_sbv4_url_prefix_for_testing = url_prefix;
}

void SetSbV5UrlPrefixForTesting(const char* url_prefix) {
  g_sbv5_url_prefix_for_testing = url_prefix;
}

const char* GetSbV5UrlPrefix() {
  return g_sbv5_url_prefix_for_testing ? g_sbv5_url_prefix_for_testing
                                       : kSbV5UrlPrefix;
}

std::string GetReportUrl(const SBProtocolConfig& config,
                         const std::string& method,
                         const ExtendedReportingLevel* reporting_level,
                         const bool is_enhanced_protection) {
  std::string url = base::StringPrintf(
      "%s/%s?client=%s&appver=%s&pver=4.0", kSbReportsURLPrefix, method.c_str(),
      config.client_name.c_str(), config.version.c_str());
  std::string api_key = google_apis::GetAPIKey();
  if (!api_key.empty()) {
    base::StringAppendF(&url, "&key=%s",
                        base::EscapeQueryParamValue(api_key, true).c_str());
  }
  if (reporting_level) {
    url.append(
        base::StringPrintf("&ext=%d", static_cast<int>(*reporting_level)));
  }
  if (is_enhanced_protection) {
    url.append(base::StringPrintf("&enh=%d", is_enhanced_protection));
  }
  return url;
}

std::ostream& operator<<(std::ostream& os, const ListIdentifier& id) {
  if (id.uses_v5_api()) {
    os << "{hash: " << id.hash() << "; sb_threat_type: "
       << static_cast<std::underlying_type<SBThreatType>::type>(
              id.sb_threat_type())
       << "}";
    return os;
  }
  os << "{hash: " << id.hash() << "; platform_type: " << id.platform_type()
     << "; threat_entry_type: " << id.threat_entry_type()
     << "; threat_type: " << id.threat_type() << "}";
  return os;
}

PlatformType GetCurrentPlatformType() {
#if BUILDFLAG(IS_WIN)
  return WINDOWS_PLATFORM;
#elif BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  return LINUX_PLATFORM;
#elif BUILDFLAG(IS_IOS)
  return IOS_PLATFORM;
#elif BUILDFLAG(IS_MAC)
  return OSX_PLATFORM;
#else
  return ANDROID_PLATFORM;
#endif
}

ListIdentifier GetChromeExtMalwareId() {
  return base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5)
             ? ListIdentifier(SBThreatType::SB_THREAT_TYPE_EXTENSION)
             : ListIdentifier(CHROME_PLATFORM, CHROME_EXTENSION,
                              MALWARE_THREAT);
}

ListIdentifier GetChromeUrlApiId() {
  return base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5)
             ? ListIdentifier(SBThreatType::SB_THREAT_TYPE_API_ABUSE)
             : ListIdentifier(GetCurrentPlatformType(), URL, API_ABUSE);
}

ListIdentifier GetUrlBillingId() {
  return base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5)
             ? ListIdentifier(SBThreatType::SB_THREAT_TYPE_BILLING)
             : ListIdentifier(GetCurrentPlatformType(), URL, BILLING);
}

ListIdentifier GetUrlCsdDownloadAllowlistId() {
  return base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5)
             ? ListIdentifier(
                   SBThreatType::SB_THREAT_TYPE_CSD_DOWNLOAD_ALLOWLIST)
             : ListIdentifier(GetCurrentPlatformType(), URL,
                              CSD_DOWNLOAD_ALLOWLIST);
}

ListIdentifier GetUrlCsdAllowlistId() {
  return base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5)
             ? ListIdentifier(SBThreatType::SB_THREAT_TYPE_CSD_ALLOWLIST)
             : ListIdentifier(GetCurrentPlatformType(), URL, CSD_ALLOWLIST);
}

ListIdentifier GetUrlHighConfidenceAllowlistId() {
  return base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5)
             ? ListIdentifier(
                   SBThreatType::SB_THREAT_TYPE_HIGH_CONFIDENCE_ALLOWLIST)
             : ListIdentifier(GetCurrentPlatformType(), URL,
                              HIGH_CONFIDENCE_ALLOWLIST);
}

ListIdentifier GetUrlMalwareId() {
  return base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5)
             ? ListIdentifier(SBThreatType::SB_THREAT_TYPE_URL_MALWARE)
             : ListIdentifier(GetCurrentPlatformType(), URL, MALWARE_THREAT);
}

ListIdentifier GetUrlMalBinId() {
  return base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5)
             ? ListIdentifier(SBThreatType::SB_THREAT_TYPE_URL_BINARY_MALWARE)
             : ListIdentifier(GetCurrentPlatformType(), URL, MALICIOUS_BINARY);
}

ListIdentifier GetUrlSocEngId() {
  return base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5)
             ? ListIdentifier(SBThreatType::SB_THREAT_TYPE_URL_PHISHING)
             : ListIdentifier(GetCurrentPlatformType(), URL,
                              SOCIAL_ENGINEERING);
}

ListIdentifier GetUrlSubresourceFilterId() {
  return base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5)
             ? ListIdentifier(SBThreatType::SB_THREAT_TYPE_SUBRESOURCE_FILTER)
             : ListIdentifier(GetCurrentPlatformType(), URL,
                              SUBRESOURCE_FILTER);
}

ListIdentifier GetUrlSuspiciousSiteId() {
  return base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5)
             ? ListIdentifier(SBThreatType::SB_THREAT_TYPE_SUSPICIOUS_SITE)
             : ListIdentifier(GetCurrentPlatformType(), URL, SUSPICIOUS);
}

ListIdentifier GetUrlUwsId() {
  return base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5)
             ? ListIdentifier(SBThreatType::SB_THREAT_TYPE_URL_UNWANTED)
             : ListIdentifier(GetCurrentPlatformType(), URL, UNWANTED_SOFTWARE);
}

std::string GetUmaSuffixForStore(const base::FilePath& file_path) {
  CHECK_EQ(kStoreSuffix, file_path.BaseName().Extension(),
           base::NotFatalUntil::M162);
  return base::StringPrintf(
      ".%" PRFilePath, file_path.BaseName().RemoveExtension().value().c_str());
}

PrefixSize GetV5ListPrefixSize(const ListIdentifier& list_identifier) {
  CHECK(base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5));
  return GetV5PrefixSizeForThreatType(list_identifier.sb_threat_type());
}

PrefixSize GetV5PrefixSizeForThreatType(SBThreatType sb_threat_type) {
  switch (sb_threat_type) {
    case SBThreatType::SB_THREAT_TYPE_EXTENSION:
      return 16;
    case SBThreatType::SB_THREAT_TYPE_BILLING:
      return 4;
    case SBThreatType::SB_THREAT_TYPE_CSD_DOWNLOAD_ALLOWLIST:
      return 32;
    case SBThreatType::SB_THREAT_TYPE_CSD_ALLOWLIST:
      return 32;
    case SBThreatType::SB_THREAT_TYPE_HIGH_CONFIDENCE_ALLOWLIST:
      return 32;
    case SBThreatType::SB_THREAT_TYPE_URL_MALWARE:
      return 4;
    case SBThreatType::SB_THREAT_TYPE_URL_BINARY_MALWARE:
      return 4;
    case SBThreatType::SB_THREAT_TYPE_URL_PHISHING:
      return 4;
    case SBThreatType::SB_THREAT_TYPE_SUBRESOURCE_FILTER:
      return 4;
    case SBThreatType::SB_THREAT_TYPE_SUSPICIOUS_SITE:
      return 4;
    case SBThreatType::SB_THREAT_TYPE_URL_UNWANTED:
      return 4;
    case SBThreatType::SB_THREAT_TYPE_UNUSED:
    case SBThreatType::SB_THREAT_TYPE_SAFE:
    case SBThreatType::SB_THREAT_TYPE_URL_CLIENT_SIDE_PHISHING:
    case SBThreatType::DEPRECATED_SB_THREAT_TYPE_URL_CLIENT_SIDE_MALWARE:
    case SBThreatType::SB_THREAT_TYPE_API_ABUSE:
    case SBThreatType::
        DEPRECATED_SB_THREAT_TYPE_URL_PASSWORD_PROTECTION_PHISHING:
    case SBThreatType::DEPRECATED_SB_THREAT_TYPE_BLOCKED_AD_REDIRECT:
    case SBThreatType::DEPRECATED_SB_THREAT_TYPE_BLOCKED_AD_POPUP:
    case SBThreatType::SB_THREAT_TYPE_SAVED_PASSWORD_REUSE:
    case SBThreatType::SB_THREAT_TYPE_SIGNED_IN_SYNC_PASSWORD_REUSE:
    case SBThreatType::SB_THREAT_TYPE_SIGNED_IN_NON_SYNC_PASSWORD_REUSE:
    case SBThreatType::SB_THREAT_TYPE_AD_SAMPLE:
    case SBThreatType::SB_THREAT_TYPE_ENTERPRISE_PASSWORD_REUSE:
    case SBThreatType::SB_THREAT_TYPE_APK_DOWNLOAD:
    case SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_WARN:
    case SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_BLOCK:
    case SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE:
      NOTREACHED()
          << "GetV5PrefixSizeForThreatType not supported for SBThreatType: "
          << static_cast<std::underlying_type<SBThreatType>::type>(
                 sb_threat_type);
  }
}

std::string GetV5ListName(const ListIdentifier& list_identifier) {
  CHECK(base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5));
  switch (list_identifier.sb_threat_type()) {
    case SBThreatType::SB_THREAT_TYPE_EXTENSION:
      return "mcrx-16b";
    case SBThreatType::SB_THREAT_TYPE_BILLING:
      return "bi-4b";
    case SBThreatType::SB_THREAT_TYPE_CSD_DOWNLOAD_ALLOWLIST:
      return "csdda-32b";
    case SBThreatType::SB_THREAT_TYPE_CSD_ALLOWLIST:
      return "csda-32b";
    case SBThreatType::SB_THREAT_TYPE_HIGH_CONFIDENCE_ALLOWLIST:
      return "gc-32b";
    case SBThreatType::SB_THREAT_TYPE_URL_MALWARE:
#if BUILDFLAG(IS_IOS)
      // iOS uses the Android/mobile malware list ("pha-4b", Potentially Harmful
      // Applications) to match the v4 server-side behavior.
      return "pha-4b";
#else
      return "mw-4b";
#endif
    case SBThreatType::SB_THREAT_TYPE_URL_BINARY_MALWARE:
      return "mwb-4b";
    case SBThreatType::SB_THREAT_TYPE_URL_PHISHING:
#if BUILDFLAG(IS_IOS)
      // iOS uses the Android/mobile social engineering list ("sea-4b") to match
      // the v4 server-side behavior.
      return "sea-4b";
#else
      return "se-4b";
#endif
    case SBThreatType::SB_THREAT_TYPE_SUBRESOURCE_FILTER:
      return "srf-4b";
    case SBThreatType::SB_THREAT_TYPE_SUSPICIOUS_SITE:
      return "sus-4b";
    case SBThreatType::SB_THREAT_TYPE_URL_UNWANTED:
#if BUILDFLAG(IS_IOS)
      // iOS uses the Android/mobile unwanted software list ("uwsa-4b") to
      // match the v4 server-side behavior.
      return "uwsa-4b";
#else
      return "uws-4b";
#endif
    case SBThreatType::SB_THREAT_TYPE_UNUSED:
    case SBThreatType::SB_THREAT_TYPE_SAFE:
    case SBThreatType::SB_THREAT_TYPE_URL_CLIENT_SIDE_PHISHING:
    case SBThreatType::DEPRECATED_SB_THREAT_TYPE_URL_CLIENT_SIDE_MALWARE:
    case SBThreatType::SB_THREAT_TYPE_API_ABUSE:
    case SBThreatType::
        DEPRECATED_SB_THREAT_TYPE_URL_PASSWORD_PROTECTION_PHISHING:
    case SBThreatType::DEPRECATED_SB_THREAT_TYPE_BLOCKED_AD_REDIRECT:
    case SBThreatType::DEPRECATED_SB_THREAT_TYPE_BLOCKED_AD_POPUP:
    case SBThreatType::SB_THREAT_TYPE_SAVED_PASSWORD_REUSE:
    case SBThreatType::SB_THREAT_TYPE_SIGNED_IN_SYNC_PASSWORD_REUSE:
    case SBThreatType::SB_THREAT_TYPE_SIGNED_IN_NON_SYNC_PASSWORD_REUSE:
    case SBThreatType::SB_THREAT_TYPE_AD_SAMPLE:
    case SBThreatType::SB_THREAT_TYPE_ENTERPRISE_PASSWORD_REUSE:
    case SBThreatType::SB_THREAT_TYPE_APK_DOWNLOAD:
    case SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_WARN:
    case SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_BLOCK:
    case SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE:
      NOTREACHED() << "GetV5ListName not supported for SBThreatType: "
                   << static_cast<std::underlying_type<SBThreatType>::type>(
                          list_identifier.sb_threat_type());
  }
}

// TODO(crbug.com/372395685): Delete this method with v4 deprecation.
SBThreatType GetSBThreatTypeForList(const ListIdentifier& list_id) {
  if (list_id.uses_v5_api()) {
    return list_id.sb_threat_type();
  }
  if (list_id == GetUrlSocEngId()) {
    return SBThreatType::SB_THREAT_TYPE_URL_PHISHING;
  }
  if (list_id == GetUrlMalwareId()) {
    return SBThreatType::SB_THREAT_TYPE_URL_MALWARE;
  }
  if (list_id == GetUrlUwsId()) {
    return SBThreatType::SB_THREAT_TYPE_URL_UNWANTED;
  }
  if (list_id == GetUrlMalBinId()) {
    return SBThreatType::SB_THREAT_TYPE_URL_BINARY_MALWARE;
  }
  if (list_id == GetChromeExtMalwareId()) {
    return SBThreatType::SB_THREAT_TYPE_EXTENSION;
  }
  if (list_id == GetUrlBillingId()) {
    return SBThreatType::SB_THREAT_TYPE_BILLING;
  }
  if (list_id == GetUrlCsdDownloadAllowlistId()) {
    return SBThreatType::SB_THREAT_TYPE_CSD_DOWNLOAD_ALLOWLIST;
  }
  if (list_id == GetUrlCsdAllowlistId()) {
    return SBThreatType::SB_THREAT_TYPE_CSD_ALLOWLIST;
  }
  if (list_id == GetUrlSubresourceFilterId()) {
    return SBThreatType::SB_THREAT_TYPE_SUBRESOURCE_FILTER;
  }
  if (list_id == GetUrlSuspiciousSiteId()) {
    return SBThreatType::SB_THREAT_TYPE_SUSPICIOUS_SITE;
  }
  if (list_id == GetChromeUrlApiId()) {
    return SBThreatType::SB_THREAT_TYPE_API_ABUSE;
  }
  if (list_id == GetUrlHighConfidenceAllowlistId()) {
    return SBThreatType::SB_THREAT_TYPE_HIGH_CONFIDENCE_ALLOWLIST;
  }
  return SBThreatType::SB_THREAT_TYPE_UNUSED;
}

StoreAndHashPrefix::StoreAndHashPrefix(ListIdentifier list_id,
                                       const HashPrefixStr& hash_prefix)
    : list_id(list_id), hash_prefix(hash_prefix) {}

StoreAndHashPrefix::~StoreAndHashPrefix() = default;

size_t StoreAndHashPrefix::hash() const {
  std::size_t first = list_id.hash();
  std::size_t second = std::hash<std::string>()(hash_prefix);

  return base::HashInts(first, second);
}

bool SBThreatTypeSetIsValidForCheckBrowseUrl(const SBThreatTypeSet& set) {
  constexpr SBThreatTypeSet kValidTypes = {
      SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
      SBThreatType::SB_THREAT_TYPE_URL_MALWARE,
      SBThreatType::SB_THREAT_TYPE_URL_UNWANTED,
      SBThreatType::SB_THREAT_TYPE_SUSPICIOUS_SITE,
      SBThreatType::SB_THREAT_TYPE_BILLING,
  };
  return kValidTypes.HasAll(set);
}

bool ListIdentifier::operator==(const ListIdentifier& other) const {
  CHECK(uses_v5_api_ == other.uses_v5_api_);
  if (uses_v5_api_) {
    return sb_threat_type_ == other.sb_threat_type_;
  }
  return platform_type_ == other.platform_type_ &&
         threat_entry_type_ == other.threat_entry_type_ &&
         threat_type_ == other.threat_type_;
}

bool ListIdentifier::operator!=(const ListIdentifier& other) const {
  return !(*this == other);
}

size_t ListIdentifier::hash() const {
  if (uses_v5_api_) {
    return std::hash<SBThreatType>()(sb_threat_type_);
  }

  std::size_t first = std::hash<unsigned int>()(platform_type_);
  std::size_t second = std::hash<unsigned int>()(threat_entry_type_);
  std::size_t third = std::hash<unsigned int>()(threat_type_);

  std::size_t interim = base::HashInts(first, second);
  return base::HashInts(interim, third);
}

ListIdentifier::ListIdentifier(PlatformType platform_type,
                               ThreatEntryType threat_entry_type,
                               ThreatType threat_type)
    : platform_type_(platform_type),
      threat_entry_type_(threat_entry_type),
      threat_type_(threat_type),
      uses_v5_api_(false) {
  CHECK(!base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5));
  CHECK(PlatformType_IsValid(platform_type), base::NotFatalUntil::M162);
  CHECK(ThreatEntryType_IsValid(threat_entry_type), base::NotFatalUntil::M162);
  CHECK(ThreatType_IsValid(threat_type), base::NotFatalUntil::M162);
}

ListIdentifier::ListIdentifier(const ListUpdateResponse& response)
    : ListIdentifier(response.platform_type(),
                     response.threat_entry_type(),
                     response.threat_type()) {}

ListIdentifier::ListIdentifier(SBThreatType sb_threat_type)
    : sb_threat_type_(sb_threat_type), uses_v5_api_(true) {
  CHECK(base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5));
}

// static
base::TimeDelta SBProtocolManagerUtil::GetNextBackOffInterval(
    size_t* error_count,
    size_t* multiplier) {
  CHECK(multiplier && error_count, base::NotFatalUntil::M162);
  (*error_count)++;
  if (*error_count > 1 && *error_count < 9) {
    // With error count 9 and above we will hit the 24 hour max interval.
    // Cap the multiplier here to prevent integer overflow errors.
    *multiplier *= 2;
  }
  base::TimeDelta next =
      base::Minutes(*multiplier * (1 + base::RandDouble()) * 15);
  base::TimeDelta day = base::Hours(24);
  return next < day ? next : day;
}

// static
void SBProtocolManagerUtil::GetRequestUrlAndHeaders(
    const std::string& request_base64,
    const std::string& method_name,
    const SBProtocolConfig& config,
    GURL* gurl,
    net::HttpRequestHeaders* headers) {
  const char* url_prefix = g_sbv4_url_prefix_for_testing
                               ? g_sbv4_url_prefix_for_testing
                               : kSbV4UrlPrefix;
  *gurl = GURL(
      ComposeUrl(url_prefix, method_name, request_base64, config.key_param));
  UpdateHeaders(headers);
}

// static
std::string SBProtocolManagerUtil::ComposeUrl(const std::string& prefix,
                                              const std::string& method,
                                              const std::string& request_base64,
                                              const std::string& key_param) {
  CHECK(!prefix.empty() && !method.empty(), base::NotFatalUntil::M162);
  std::string url = base::StringPrintf(
      "%s/%s?$req=%s&$ct=application/x-protobuf", prefix.c_str(),
      method.c_str(), request_base64.c_str());
  if (!key_param.empty()) {
    base::StringAppendF(&url, "&key=%s",
                        base::EscapeQueryParamValue(key_param, true).c_str());
  }
  return url;
}

// static
void SBProtocolManagerUtil::UpdateHeaders(net::HttpRequestHeaders* headers) {
  // NOTE(vakh): The following header informs the envelope server (which sits in
  // front of Google's stubby server) that the received GET request should be
  // interpreted as a POST.
  headers->SetHeaderIfMissing("X-HTTP-Method-Override", "POST");
}

// static
void SBProtocolManagerUtil::UrlToFullHashes(
    const GURL& url,
    std::vector<FullHashStr>* full_hashes) {
  std::string canon_host, canon_path, canon_query;
  CanonicalizeUrl(url, &canon_host, &canon_path, &canon_query);

  if (canon_host.empty()) {
    return;
  }

  std::vector<std::string> hosts;
  if (url.HostIsIPAddress()) {
    hosts.push_back(url.GetHost());
  } else {
    GenerateHostVariantsToCheck(canon_host, &hosts);
  }

  std::vector<std::string> paths;
  GeneratePathVariantsToCheck(canon_path, canon_query, &paths);

  full_hashes->reserve(full_hashes->size() + hosts.size() * paths.size());
  for (const std::string& host : hosts) {
    for (const std::string& path : paths) {
      full_hashes->emplace_back(
          base::as_string_view(crypto::hash::Sha256(host + path)));
    }
  }
}

// static
HashPrefixStr SBProtocolManagerUtil::GetHashPrefix(
    const FullHashStr& full_hash) {
  CHECK_EQ(full_hash.length(), kMaxHashPrefixLength);
  return full_hash.substr(0, kMinHashPrefixLength);
}

// static
bool SBProtocolManagerUtil::FullHashToHashPrefix(const FullHashStr& full_hash,
                                                 PrefixSize prefix_size,
                                                 HashPrefixStr* hash_prefix) {
  if (full_hash.size() < prefix_size) {
    return false;
  }
  *hash_prefix = full_hash.substr(0, prefix_size);
  return true;
}

// static
bool SBProtocolManagerUtil::FullHashToSmallestHashPrefix(
    const FullHashStr& full_hash,
    HashPrefixStr* hash_prefix) {
  return FullHashToHashPrefix(full_hash, kMinHashPrefixLength, hash_prefix);
}

// static
bool SBProtocolManagerUtil::FullHashMatchesHashPrefix(
    const FullHashStr& full_hash,
    const HashPrefixStr& hash_prefix) {
  return full_hash.compare(0, hash_prefix.length(), hash_prefix) == 0;
}

// static
void SBProtocolManagerUtil::GenerateHostsToCheck(
    const GURL& url,
    std::vector<std::string>* hosts) {
  std::string canon_host;
  CanonicalizeUrl(url, &canon_host, nullptr, nullptr);
  GenerateHostVariantsToCheck(canon_host, hosts);
}

// static
void SBProtocolManagerUtil::GeneratePathsToCheck(
    const GURL& url,
    std::vector<std::string>* paths) {
  std::string canon_path;
  std::string canon_query;
  CanonicalizeUrl(url, nullptr, &canon_path, &canon_query);
  GeneratePathVariantsToCheck(canon_path, canon_query, paths);
}

// static
void SBProtocolManagerUtil::GeneratePatternsToCheck(
    const GURL& url,
    std::vector<std::string>* urls) {
  std::string canon_host;
  std::string canon_path;
  std::string canon_query;
  CanonicalizeUrl(url, &canon_host, &canon_path, &canon_query);

  std::vector<std::string> hosts, paths;
  GenerateHostVariantsToCheck(canon_host, &hosts);
  GeneratePathVariantsToCheck(canon_path, canon_query, &paths);
  for (size_t h = 0; h < hosts.size(); ++h) {
    for (size_t p = 0; p < paths.size(); ++p) {
      urls->push_back(hosts[h] + paths[p]);
    }
  }
}

// static
FullHashStr SBProtocolManagerUtil::GetFullHash(const GURL& url) {
  std::string host;
  std::string path;
  CanonicalizeUrl(url, &host, &path, nullptr);

  return std::string(base::as_string_view(crypto::hash::Sha256(host + path)));
}

// static
void SBProtocolManagerUtil::CanonicalizeUrl(const GURL& url,
                                            std::string* canonicalized_hostname,
                                            std::string* canonicalized_path,
                                            std::string* canonicalized_query) {
  CHECK(url.is_valid(), base::NotFatalUntil::M162);

  // We only canonicalize standard URLs with a host, excluding `file:` URLs
  // (which `url::ParseStandardUrl()` cannot safely parse and Safe Browsing does
  // not check).
  if (!url.has_host() || !url.IsStandard() || url.SchemeIsFile()) {
    return;
  }

  // Following canonicalization steps are excluded since url parsing takes care
  // of those :-
  // 1. Remove any tab (0x09), CR (0x0d), and LF (0x0a) chars from url.
  //    (Exclude escaped version of these chars).
  // 2. Normalize hostname to 4 dot-seperated decimal values.
  // 3. Lowercase hostname.
  // 4. Resolve path sequences "/../" and "/./".

  // That leaves us with the following :-
  // 1. Remove fragment in URL.
  GURL url_without_fragment;
  GURL::Replacements f_replacements;
  f_replacements.ClearRef();
  f_replacements.ClearUsername();
  f_replacements.ClearPassword();
  url_without_fragment = url.ReplaceComponents(f_replacements);

  // 2. Do URL unescaping until no more hex encoded characters exist.
  std::string url_unescaped_str(Unescape(url_without_fragment.spec()));
  std::string_view url_unescaped_str_view(url_unescaped_str);
  url::Parsed parsed = url::ParseStandardUrl(url_unescaped_str);

  // 3. In hostname, remove all leading and trailing dots.
  std::string_view host;
  if (parsed.host.is_nonempty()) {
    host = url_unescaped_str_view.substr(parsed.host.begin, parsed.host.len);
  }

  std::string_view host_without_end_dots =
      base::TrimString(host, ".", base::TrimPositions::TRIM_ALL);
  if (host_without_end_dots.empty()) {
    // A hostname consisting solely of dots (e.g., "https://./Foo.Bar/baz") has
    // no valid host after trimming. Passing an empty host to
    // `url::ReplaceComponents()` can drop "//" and cause the final
    // `url::ParseStandardUrl()` call to misparse the first path segment as the
    // hostname.
    return;
  }

  // 4. In hostname, replace consecutive dots with a single dot.
  std::string host_without_consecutive_dots(
      RemoveConsecutiveChars(host_without_end_dots, '.'));

  // 5. In path, replace runs of consecutive slashes with a single slash.
  std::string_view path;
  if (parsed.path.is_nonempty()) {
    path = url_unescaped_str_view.substr(parsed.path.begin, parsed.path.len);
  }
  std::string path_without_consecutive_slash(RemoveConsecutiveChars(path, '/'));

  url::Replacements<char> hp_replacements;
  hp_replacements.SetHostStr(host_without_consecutive_dots);
  hp_replacements.SetPathStr(path_without_consecutive_slash);

  std::string url_unescaped_with_can_hostpath;
  url::StdStringCanonOutput output(&url_unescaped_with_can_hostpath);
  url::Parsed temp_parsed;
  url::ReplaceComponents(url_unescaped_str_view, parsed, hp_replacements,
                         nullptr, &output, &temp_parsed);
  output.Complete();

  // 6. Step needed to revert escaping done in url::ReplaceComponents.
  url_unescaped_with_can_hostpath = Unescape(url_unescaped_with_can_hostpath);

  // 7. After performing all above steps, percent-escape all chars in url which
  // are <= ASCII 32, >= 127, #, %. Escapes must be uppercase hex characters.
  std::string escaped_canon_url_str(Escape(url_unescaped_with_can_hostpath));
  url::Parsed final_parsed = url::ParseStandardUrl(escaped_canon_url_str);

  if (canonicalized_hostname && final_parsed.host.is_nonempty()) {
    *canonicalized_hostname = escaped_canon_url_str.substr(
        final_parsed.host.begin, final_parsed.host.len);
  }
  if (canonicalized_path && final_parsed.path.is_nonempty()) {
    *canonicalized_path = escaped_canon_url_str.substr(final_parsed.path.begin,
                                                       final_parsed.path.len);
  }
  if (canonicalized_query && final_parsed.query.is_nonempty()) {
    *canonicalized_query = escaped_canon_url_str.substr(
        final_parsed.query.begin, final_parsed.query.len);
  }
}

// static
std::string SBProtocolManagerUtil::RemoveConsecutiveChars(std::string_view str,
                                                          const char c) {
  std::string output;
  // Output is at most the length of the original string.
  output.reserve(str.size());

  size_t i = 0;
  while (i < str.size()) {
    output.append(1, str[i++]);
    if (str[i - 1] == c) {
      while (i < str.size() && str[i] == c) {
        i++;
      }
    }
  }

  return output;
}

// static
void SBProtocolManagerUtil::GenerateHostVariantsToCheck(
    const std::string& host,
    std::vector<std::string>* hosts) {
  hosts->clear();

  if (host.empty()) {
    return;
  }

  if (base::FeatureList::IsEnabled(safe_browsing::kLocalListsUseSBv5)) {
    GenerateHostVariantsToCheckV5(host, hosts);
  } else {
    GenerateHostVariantsToCheckV4(host, hosts);
  }
}

// static
void SBProtocolManagerUtil::GeneratePathVariantsToCheck(
    const std::string& path,
    const std::string& query,
    std::vector<std::string>* paths) {
  paths->clear();

  if (path.empty()) {
    return;
  }

  // Per the Safe Browsing Protocol v2 spec, we try the exact path with/without
  // the query parameters, and also up to 4 paths formed by starting at the root
  // and adding more path components.
  //
  // As with the hosts above, it doesn't matter what order we check these in.
  const size_t kMaxPathsToCheck = 4;
  for (std::string::const_iterator i(path.begin());
       i != path.end() && paths->size() < kMaxPathsToCheck; ++i) {
    if (*i == '/') {
      paths->emplace_back(path.begin(), i + 1);
    }
  }

  if (!paths->empty() && paths->back() != path) {
    paths->push_back(path);
  }

  if (!query.empty()) {
    paths->push_back(path + "?" + query);
  }
}

// static
void SBProtocolManagerUtil::SetClientInfoFromConfig(
    ClientInfo* client_info,
    const SBProtocolConfig& config) {
  CHECK(client_info, base::NotFatalUntil::M162);
  client_info->set_client_id(config.client_name);
  client_info->set_client_version(config.version);
}

// static
void SBProtocolManagerUtil::SetV5UserAgentHeader(
    net::HttpRequestHeaders* headers,
    const SBProtocolConfig& config) {
  CHECK(headers);
  headers->SetHeader(net::HttpRequestHeaders::kUserAgent,
                     base::StrCat({config.client_name, " ", config.version}));
}

// static
void SBProtocolManagerUtil::GetListClientStatesFromStoreStateMap(
    const std::unique_ptr<StoreStateMap>& store_state_map,
    std::vector<std::string>* list_client_states) {
  std::ranges::transform(*store_state_map,
                         std::back_inserter(*list_client_states),
                         &StoreStateMap::value_type::second);
}

ListInfo::ListInfo(const bool fetch_updates,
                   const std::string& name,
                   const ListIdentifier& list_id,
                   const SBThreatType sb_threat_type)
    : fetch_updates_(fetch_updates),
      list_id_(list_id),
      sb_threat_type_(sb_threat_type) {
  CHECK(!fetch_updates_ || !name.empty());
  CHECK_NE(SBThreatType::SB_THREAT_TYPE_SAFE, sb_threat_type_);
  if (!name.empty()) {
    filename_ = base::FeatureList::IsEnabled(kLocalListsUseSBv5)
                    ? name + "_v5.store"
                    : name + ".store";
    v4_filename_ = name + ".store";
  }
  if (fetch_updates) {
    v5_prefix_size_ = GetV5PrefixSizeForThreatType(sb_threat_type);
  }
}

ListInfo::~ListInfo() = default;
ListInfo::ListInfo(const ListInfo&) = default;
ListInfo::ListInfo(ListInfo&&) noexcept = default;
ListInfo& ListInfo::operator=(const ListInfo&) = default;
ListInfo& ListInfo::operator=(ListInfo&&) noexcept = default;

}  // namespace safe_browsing

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SAFE_BROWSING_CORE_BROWSER_DB_SB_PROTOCOL_MANAGER_UTIL_H_
#define COMPONENTS_SAFE_BROWSING_CORE_BROWSER_DB_SB_PROTOCOL_MANAGER_UTIL_H_

// Stateless methods and helper types used by calls made by Chrome using the
// Safe Browsing protocols (v4 and v5).

#include <functional>
#include <initializer_list>
#include <iosfwd>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "base/containers/enum_set.h"
#include "base/gtest_prod_util.h"
#include "components/safe_browsing/core/browser/db/safebrowsing.pb.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "url/gurl.h"

namespace net {
class HttpRequestHeaders;
}  // namespace net

namespace safe_browsing {

struct SBProtocolConfig;

// The size of the hash prefix, in bytes. It should be between 4 to 32 (full
// hash).
using PrefixSize = size_t;

// The minimum expected size (in bytes) of a hash-prefix.
const PrefixSize kMinHashPrefixLength = 4;

// The maximum expected size (in bytes) of a hash-prefix. This represents the
// length of a SHA256 hash.
const PrefixSize kMaxHashPrefixLength = 32;

// A hash prefix sent by the Safe Browsing service.
using HashPrefixStr = std::string;

// A full SHA256 hash.
using FullHashStr = HashPrefixStr;

using ListUpdateRequest = FetchThreatListUpdatesRequest::ListUpdateRequest;
using ListUpdateResponse = FetchThreatListUpdatesResponse::ListUpdateResponse;

void SetSbV4UrlPrefixForTesting(const char* url_prefix);

// Sets the URL prefix for testing V5 GetHash and update requests.
//  - url_prefix: The URL prefix string to use in tests.
void SetSbV5UrlPrefixForTesting(const char* url_prefix);

// Returns the URL prefix to use for V5 GetHash and update requests.
const char* GetSbV5UrlPrefix();

// Returns the URL to use for sending threat reports and other Safe Browsing
// hits back to Safe Browsing service.
std::string GetReportUrl(
    const SBProtocolConfig& config,
    const std::string& method,
    const ExtendedReportingLevel* reporting_level = nullptr,
    const bool is_enhanced_protection = false);

// Used to specify the type of check to perform in CheckBrowseUrl function.
enum class CheckBrowseUrlType {
  // Performs the hash-prefix database check.
  kHashDatabase = 0,
  // Performs the hash-prefix real-time check. Only the remote database used on
  // Android supports it.
  kHashRealTime = 1,
};

// Different types of threats that SafeBrowsing protects against. This is the
// type that's returned to the clients of SafeBrowsing in Chromium.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.components.safe_browsing
// GENERATED_JAVA_PREFIX_TO_STRIP: SB_THREAT_TYPE_
enum class SBThreatType {
  // This type can be used for lists that can be checked synchronously so a
  // client callback isn't required, or for allowlists.
  SB_THREAT_TYPE_UNUSED = 0,
  kMinValue = SB_THREAT_TYPE_UNUSED,

  // No threat at all.
  SB_THREAT_TYPE_SAFE = 1,

  // The URL is being used for phishing.
  SB_THREAT_TYPE_URL_PHISHING = 2,

  // The URL hosts malware.
  SB_THREAT_TYPE_URL_MALWARE = 3,

  // The URL hosts unwanted programs.
  SB_THREAT_TYPE_URL_UNWANTED = 4,

  // The download URL is malware.
  SB_THREAT_TYPE_URL_BINARY_MALWARE = 5,

  // Url detected by the client-side phishing model or the on-device model. Note
  // that unlike the above values, this does not correspond to a downloaded
  // list.
  SB_THREAT_TYPE_URL_CLIENT_SIDE_PHISHING = 6,

  // The Chrome extension or app (given by its ID) is malware.
  SB_THREAT_TYPE_EXTENSION = 7,

  // DEPRECATED. Url detected by the client-side malware IP list. This IP list
  // is part of the client side detection model.
  DEPRECATED_SB_THREAT_TYPE_URL_CLIENT_SIDE_MALWARE = 8,

  // Url leads to a blocklisted resource script. Note that no warnings should be
  // shown on this threat type, but an incident report might be sent.
  // DEPRECATED: SB_THREAT_TYPE_BLOCKLISTED_RESOURCE = 9,

  // Url abuses a permission API.
  SB_THREAT_TYPE_API_ABUSE = 10,

  // Activation patterns for the Subresource Filter.
  SB_THREAT_TYPE_SUBRESOURCE_FILTER = 11,

  // CSD Phishing allowlist.  This "threat" means a URL matched the allowlist.
  SB_THREAT_TYPE_CSD_ALLOWLIST = 12,

  // DEPRECATED. Url detected by password protection service.
  DEPRECATED_SB_THREAT_TYPE_URL_PASSWORD_PROTECTION_PHISHING = 13,

  // Saved password reuse detected on low reputation page,
  SB_THREAT_TYPE_SAVED_PASSWORD_REUSE = 14,

  // Chrome signed in and syncing gaia password reuse detected on low reputation
  // page,
  SB_THREAT_TYPE_SIGNED_IN_SYNC_PASSWORD_REUSE = 15,

  // Chrome signed in non syncing gaia password reuse detected on low reputation
  // page,
  SB_THREAT_TYPE_SIGNED_IN_NON_SYNC_PASSWORD_REUSE = 16,

  // DEPRECATED. A Google ad that caused a blocked autoredirect was collected.
  DEPRECATED_SB_THREAT_TYPE_BLOCKED_AD_REDIRECT = 17,

  // A sample of an ad was collected
  SB_THREAT_TYPE_AD_SAMPLE = 18,

  // DEPRECATED. A report of Google ad that caused a blocked popup was
  // collected.
  DEPRECATED_SB_THREAT_TYPE_BLOCKED_AD_POPUP = 19,

  // This site is considered suspicious enough to trigger logging a report to
  // Safe Browsing with more details.
  // TODO(awado): Rename this to SB_THREAT_TYPE_LOGGABLE_SUSPICIOUS_SITE.
  SB_THREAT_TYPE_SUSPICIOUS_SITE = 20,

  // Enterprise password reuse detected on low reputation page.
  SB_THREAT_TYPE_ENTERPRISE_PASSWORD_REUSE = 21,

  // Potential billing detected.
  SB_THREAT_TYPE_BILLING = 22,

  // Off-market APK file downloaded, which could be potentially dangerous.
  SB_THREAT_TYPE_APK_DOWNLOAD = 23,

  // Match found in the local high-confidence allowlist.
  SB_THREAT_TYPE_HIGH_CONFIDENCE_ALLOWLIST = 24,

  // List of URLs that should shown an accuracy tip.
  // DEPRECATED: SB_THREAT_TYPE_ACCURACY_TIPS = 25,

  // Managed policy indicated to warn a navigation.
  SB_THREAT_TYPE_MANAGED_POLICY_WARN = 26,

  // Managed policy indicated to block a navigation.
  SB_THREAT_TYPE_MANAGED_POLICY_BLOCK = 27,

  // CSD Download allowlist.
  SB_THREAT_TYPE_CSD_DOWNLOAD_ALLOWLIST = 28,

  // Sites that are classified as suspicious by SafeBrowsing and should display
  // a nonblocking warning.
  SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE = 29,

  kMaxValue = SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE,

};

using SBThreatTypeSet = base::EnumSet<SBThreatType>;

// Return true if `set` only contains types that are valid for CheckBrowseUrl().
// Intended for use in DCHECK().
bool SBThreatTypeSetIsValidForCheckBrowseUrl(const SBThreatTypeSet& set);

// Shorthand for creating an SBThreatTypeSet from a list of SBThreatTypes. Use
// like CreateSBThreatTypeSet({SB_THREAT_TYPE_URL_PHISHING,
//                             SB_THREAT_TYPE_URL_MALWARE})
constexpr SBThreatTypeSet CreateSBThreatTypeSet(
    std::initializer_list<SBThreatType> set) {
  return SBThreatTypeSet(set);
}

// The information required to uniquely identify each list the client is
// interested in maintaining and downloading from the SafeBrowsing servers.
// For v4: an example for digests of Malware binaries on Windows:
// platform_type = WINDOWS,
// threat_entry_type = EXECUTABLE,
// threat_type = MALWARE
// For v5: lists are identified by an SBThreatType (e.g.
// SB_THREAT_TYPE_URL_MALWARE).
class ListIdentifier {
 public:
  // For v4:
  ListIdentifier(PlatformType platform_type,
                 ThreatEntryType threat_entry_type,
                 ThreatType threat_type);
  explicit ListIdentifier(const ListUpdateResponse&);

  // For v5:
  explicit ListIdentifier(SBThreatType threat_type);

  ListIdentifier() = delete;

  bool operator==(const ListIdentifier& other) const;
  bool operator!=(const ListIdentifier& other) const;
  size_t hash() const;

  // For v4:
  PlatformType platform_type() const {
    CHECK(!uses_v5_api_);
    return platform_type_;
  }
  ThreatEntryType threat_entry_type() const {
    CHECK(!uses_v5_api_);
    return threat_entry_type_;
  }
  ThreatType threat_type() const {
    CHECK(!uses_v5_api_);
    return threat_type_;
  }

  // For v5:
  SBThreatType sb_threat_type() const {
    CHECK(uses_v5_api_);
    return sb_threat_type_;
  }

  bool uses_v5_api() const { return uses_v5_api_; }

  bool operator<(const ListIdentifier& rhs) const {
    CHECK(uses_v5_api());
    CHECK(rhs.uses_v5_api());
    return sb_threat_type_ < rhs.sb_threat_type_;
  }

 private:
  // For v4:
  PlatformType platform_type_;
  ThreatEntryType threat_entry_type_;
  ThreatType threat_type_;

  // For v5:
  SBThreatType sb_threat_type_;

  bool uses_v5_api_;
};

std::ostream& operator<<(std::ostream& os, const ListIdentifier& id);

// Associates metadata for a list with its ListIdentifier.
class ListInfo {
 public:
  ListInfo(const bool fetch_updates,
           const std::string& name,
           const ListIdentifier& list_id,
           const SBThreatType sb_threat_type);
  ~ListInfo();
  ListInfo(const ListInfo&);
  ListInfo(ListInfo&&) noexcept;
  ListInfo& operator=(const ListInfo&);
  ListInfo& operator=(ListInfo&&) noexcept;
  ListInfo() = delete;

  const ListIdentifier& list_id() const { return list_id_; }
  const std::string& filename() const { return filename_; }
  const std::string& v4_filename() const { return v4_filename_; }
  SBThreatType sb_threat_type() const { return sb_threat_type_; }
  bool fetch_updates() const { return fetch_updates_; }
  std::optional<PrefixSize> v5_prefix_size() const { return v5_prefix_size_; }

 private:
  // Whether to fetch and store updates for this list.
  bool fetch_updates_;

  // The ASCII name of the file on disk. This file is created inside the
  // user-data directory.
  std::string filename_;

  // The ASCII name of the V4 file on disk. This file is created inside the
  // user-data directory.
  std::string v4_filename_;

  // The list being read from/written to the disk.
  ListIdentifier list_id_;

  // The threat type enum value for this store.
  SBThreatType sb_threat_type_;

  // The expected prefix size for the hash prefixes in V5 store. Not populated
  // when not fetching updates for this list.
  std::optional<PrefixSize> v5_prefix_size_;
};

using ListInfos = std::vector<ListInfo>;

PlatformType GetCurrentPlatformType();
ListIdentifier GetChromeExtMalwareId();
// TODO(crbug.com/372395685): Rename method and SB_THREAT_TYPE_API_ABUSE to be
// notifications-specific once v4 is deprecated.
ListIdentifier GetChromeUrlApiId();
ListIdentifier GetUrlBillingId();
ListIdentifier GetUrlCsdDownloadAllowlistId();
ListIdentifier GetUrlCsdAllowlistId();
ListIdentifier GetUrlHighConfidenceAllowlistId();
ListIdentifier GetUrlMalBinId();
ListIdentifier GetUrlMalwareId();
ListIdentifier GetUrlSocEngId();
ListIdentifier GetUrlSubresourceFilterId();
ListIdentifier GetUrlSuspiciousSiteId();
ListIdentifier GetUrlUwsId();

// Returns the basename of the store file, without the ".store" extension.
std::string GetUmaSuffixForStore(const base::FilePath& file_path);

// Get the prefix size of a v5 list.
PrefixSize GetV5ListPrefixSize(const ListIdentifier& list_identifier);

// Get the prefix size of a v5 list based on SBThreatType.
PrefixSize GetV5PrefixSizeForThreatType(SBThreatType threat_type);

// Get the name of a v5 list.
std::string GetV5ListName(const ListIdentifier& list_identifier);

// Returns the SBThreatType corresponding to a given ListIdentifier.
SBThreatType GetSBThreatTypeForList(const ListIdentifier& list_id);

// Represents the state of each store.
using StoreStateMap = std::unordered_map<ListIdentifier, std::string>;

// Sever response, parsed in vector form.
using ParsedServerResponse = std::vector<std::unique_ptr<ListUpdateResponse>>;

// Holds the hash prefix and the store that it matched in.
struct StoreAndHashPrefix {
 public:
  ListIdentifier list_id;
  HashPrefixStr hash_prefix;

  StoreAndHashPrefix(ListIdentifier list_id, const HashPrefixStr& hash_prefix);
  ~StoreAndHashPrefix();

  friend bool operator==(const StoreAndHashPrefix&,
                         const StoreAndHashPrefix&) = default;
  size_t hash() const;

 private:
  StoreAndHashPrefix() = delete;
};

// Used to track the hash prefix and the store in which a full hash's prefix
// matched.
using StoreAndHashPrefixes = std::vector<StoreAndHashPrefix>;

// The matching hash prefixes and corresponding stores, for each full hash
// generated for a given URL.
using FullHashToStoreAndHashPrefixesMap =
    std::unordered_map<FullHashStr, StoreAndHashPrefixes>;

// Enumerate failures for histogramming purposes.  DO NOT CHANGE THE
// ORDERING OF THESE VALUES.
enum V4OperationResult {
  // 200 response code means that the server recognized the request.
  STATUS_200 = 0,

  // Subset of successful responses where the response body wasn't parsable.
  PARSE_ERROR = 1,

  // Operation request failed (network error).
  NETWORK_ERROR = 2,

  // Operation request returned HTTP result code other than 200.
  HTTP_ERROR = 3,

  // Operation attempted during error backoff, no request sent.
  BACKOFF_ERROR = 4,

  // Operation attempted before min wait duration elapsed, no request sent.
  MIN_WAIT_DURATION_ERROR = 5,

  // Identical operation already pending.
  ALREADY_PENDING_ERROR = 6,

  // A network error that can be retried without backoff (e.g.
  // NETWORK_DISCONNECTED).
  RETRIABLE_NETWORK_ERROR = 7,

  // An HTTP error code that can be retried without backoff.
  RETRIABLE_HTTP_ERROR = 8,

  // Memory space for histograms is determined by the max.  ALWAYS
  // ADD NEW VALUES BEFORE THIS ONE.
  OPERATION_RESULT_MAX = 9
};

// A class that provides static methods related to Safe Browsing protocols.
class SBProtocolManagerUtil {
 public:
  SBProtocolManagerUtil(const SBProtocolManagerUtil&) = delete;
  SBProtocolManagerUtil& operator=(const SBProtocolManagerUtil&) = delete;

  // Canonicalizes `url` as per Google Safe Browsing Specification. Leaves the
  // output parameters unchanged if `url` cannot be canonicalized (e.g.,
  // non-standard URLs, `file:` URLs, or URLs without a valid host).
  // For v4, see: https://developers.google.com/safe-browsing/v4/urls-hashing
  // For v5, see:
  // https://developers.google.com/safe-browsing/reference/URLs.and.Hashing
  // TODO(crbug.com/372395685): Remove v4 references in this file.
  static void CanonicalizeUrl(const GURL& url,
                              std::string* canonicalized_hostname,
                              std::string* canonicalized_path,
                              std::string* canonicalized_query);

  // This method returns the host suffix combinations from the hostname in the
  // URL, as described here for v4:
  // https://developers.google.com/safe-browsing/v4/urls-hashing
  // In v5, the base component is the eTLD+1 rather than TLD+1:
  // https://developers.google.com/safe-browsing/reference/URLs.and.Hashing
  // Note: `host` must be canonicalized before calling this method.
  // TODO(crbug.com/372395685): make description v5-only
  static void GenerateHostVariantsToCheck(const std::string& host,
                                          std::vector<std::string>* hosts);

  // This method returns the path prefix combinations from the path in the
  // URL, as described here for v4:
  // https://developers.google.com/safe-browsing/v4/urls-hashing
  // And here for v5:
  // https://developers.google.com/safe-browsing/reference/URLs.and.Hashing
  static void GeneratePathVariantsToCheck(const std::string& path,
                                          const std::string& query,
                                          std::vector<std::string>* paths);

  // Given a URL, returns all the patterns we need to check.
  static void GeneratePatternsToCheck(const GURL& url,
                                      std::vector<std::string>* urls);

  // Returns a FullHashStr for the basic host+path pattern for a given URL after
  // canonicalization. Not intended for general use.
  static FullHashStr GetFullHash(const GURL& url);

  // Generates a Pver4 request URL and sets the appropriate header values.
  // `request_base64` is the serialized request protocol buffer encoded in
  // base 64.
  // `method_name` is the name of the method to call, as specified in the proto,
  // `config` is an instance of SBProtocolConfig that stores the client config,
  // `gurl` is set to the value of the PVer4 request URL,
  // `headers` is populated with the appropriate header values.
  // TODO(crbug.com/372395685): Deprecate with v4.
  static void GetRequestUrlAndHeaders(const std::string& request_base64,
                                      const std::string& method_name,
                                      const SBProtocolConfig& config,
                                      GURL* gurl,
                                      net::HttpRequestHeaders* headers);

  // Worker function for calculating the backoff times.
  // `multiplier` is doubled for each consecutive error after the
  // first, and `error_count` is incremented with each call.
  // Backoff interval is MIN(((2^(n-1))*15 minutes) * (RAND + 1), 24 hours)
  // where n is the number of consecutive errors.
  static base::TimeDelta GetNextBackOffInterval(size_t* error_count,
                                                size_t* multiplier);

  // Generates the set of `FullHashStr`s to check for `url`. Leaves
  // `full_hashes` unchanged if `url` cannot be canonicalized.
  static void UrlToFullHashes(const GURL& url,
                              std::vector<FullHashStr>* full_hashes);

  // Returns the 4-byte prefix of the requested 32-byte `full_hash`.
  static HashPrefixStr GetHashPrefix(const FullHashStr& full_hash);

  static bool FullHashToHashPrefix(const FullHashStr& full_hash,
                                   PrefixSize prefix_size,
                                   HashPrefixStr* hash_prefix);

  static bool FullHashToSmallestHashPrefix(const FullHashStr& full_hash,
                                           HashPrefixStr* hash_prefix);

  static bool FullHashMatchesHashPrefix(const FullHashStr& full_hash,
                                        const HashPrefixStr& hash_prefix);

  static void SetClientInfoFromConfig(ClientInfo* client_info,
                                      const SBProtocolConfig& config);

  // Sets the User-Agent header for a V5 request based on the config.
  // The v5 User-Agent header docs state: "While there is no prescribed format
  // for supplying the client identification in this header, we suggest simply
  // including the original client ID and client version separated by a space
  // character or a slash character."
  // Thus, this uses the same `client_name` and `version` originally used for
  // v4, here separated with a space character.
  // Parameters:
  //   - `headers`: The HTTP request headers to populate.
  //   - `config`: The protocol configuration containing client name and
  //     version.
  static void SetV5UserAgentHeader(net::HttpRequestHeaders* headers,
                                   const SBProtocolConfig& config);

  // Stores the client state values for each of the lists in `store_state_map`
  // into `list_client_states`.
  // TODO(crbug.com/372395685): Deprecate with v4.
  static void GetListClientStatesFromStoreStateMap(
      const std::unique_ptr<StoreStateMap>& store_state_map,
      std::vector<std::string>* list_client_states);

 private:
  SBProtocolManagerUtil() = default;

  FRIEND_TEST_ALL_PREFIXES(SBProtocolManagerUtilTest, TestBackOffLogic);
  FRIEND_TEST_ALL_PREFIXES(SBProtocolManagerUtilTest,
                           TestGetRequestUrlAndUpdateHeaders);
  FRIEND_TEST_ALL_PREFIXES(SBProtocolManagerUtilUrlParsingTest, UrlParsing);
  FRIEND_TEST_ALL_PREFIXES(SBProtocolManagerUtilTest, CanonicalizeUrl);

  // Composes a URL using `prefix`, `method` (e.g.: encodedFullHashes),
  // `request_base64`, `client_id`, `version` and `key_param`. `prefix`
  // should contain the entire url prefix including scheme, host and path.
  static std::string ComposeUrl(const std::string& prefix,
                                const std::string& method,
                                const std::string& request_base64,
                                const std::string& key_param);

  // Sets the HTTP headers expected by a standard PVer4 request.
  // TODO(crbug.com/372395685): Deprecate with v4.
  static void UpdateHeaders(net::HttpRequestHeaders* headers);

  // Given a URL, returns all the hosts we need to check.  They are returned
  // in order of size (i.e. b.c is first, then a.b.c).
  static void GenerateHostsToCheck(const GURL& url,
                                   std::vector<std::string>* hosts);

  // Given a URL, returns all the paths we need to check.
  static void GeneratePathsToCheck(const GURL& url,
                                   std::vector<std::string>* paths);

  static std::string RemoveConsecutiveChars(std::string_view str, const char c);
};

using StoresToCheck = std::unordered_set<ListIdentifier>;

}  // namespace safe_browsing

namespace std {

template <>
struct hash<safe_browsing::PlatformType> {
  std::size_t operator()(const safe_browsing::PlatformType& p) const {
    return std::hash<unsigned int>()(p);
  }
};

template <>
struct hash<safe_browsing::ThreatEntryType> {
  std::size_t operator()(const safe_browsing::ThreatEntryType& tet) const {
    return std::hash<unsigned int>()(tet);
  }
};

template <>
struct hash<safe_browsing::ThreatType> {
  std::size_t operator()(const safe_browsing::ThreatType& tt) const {
    return std::hash<unsigned int>()(tt);
  }
};

template <>
struct hash<safe_browsing::ListIdentifier> {
  std::size_t operator()(const safe_browsing::ListIdentifier& id) const {
    return id.hash();
  }
};

}  // namespace std

#endif  // COMPONENTS_SAFE_BROWSING_CORE_BROWSER_DB_SB_PROTOCOL_MANAGER_UTIL_H_

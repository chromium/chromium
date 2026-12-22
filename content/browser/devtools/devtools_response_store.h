// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_DEVTOOLS_DEVTOOLS_RESPONSE_STORE_H_
#define CONTENT_BROWSER_DEVTOOLS_DEVTOOLS_RESPONSE_STORE_H_

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/hashing_lru_cache.h"
#include "content/common/content_export.h"
#include "crypto/hash.h"
#include "net/base/ip_endpoint.h"
#include "net/cert/cert_status_flags.h"
#include "net/http/alternate_protocol_usage.h"
#include "net/ssl/ssl_info.h"

class GURL;

namespace content {

// Keeps the connection and security data of the responses that the network
// service reported for one renderer process. The network service measures
// that data, so the browser process trusts it.
//
// NetworkHandler keeps one store for each renderer process. All the
// NetworkHandlers of that process that have the Network domain enabled share
// it. A store has only the records of the loads that its renderer process
// started. So a renderer can get only the record of one of its own loads.
//
// The request id and the URL are not trusted. The renderer supplies the
// request id, and the renderer or a server supplies the URL. The store uses
// them only as the key of a record. Do not use them to make a security
// decision.
//
// A renderer reports the Network lifecycle events to the browser process. The
// renderer is not trusted, so its report has no connection or security data.
// The browser process copies that data from this store. A report gets a record
// only when the network service added a record with the same request id and
// the same URL, or when the browser process recorded a URL alias (for example
// for Fetch.continueRequest) from the reported URL to the loaded URL.
//
// The key of a record is the request id and the response URL without the
// fragment. A redirect chain has one request id, and each URL of the chain
// has its own record. When a chain visits one URL two times, the later record
// replaces the earlier one.
//
// The store has a size limit. The record that was not used for the longest
// time goes first. The store does not keep the URL. It keeps a SHA-256 digest
// of the URL, so a URL of any length gets a record and the key has a fixed
// size for each URL. The store does not keep a record whose request id is
// longer than the limit below. So the untrusted strings cannot make the store
// large.
class CONTENT_EXPORT DevToolsResponseStore {
 public:
  static constexpr size_t kDefaultMaxSize = 1000;
  // The store does not keep a record with a longer request id. A request id
  // is a process id and a counter, or a token.
  static constexpr size_t kMaxRequestIdLength = 256;
  // Maximum number of recent missed lookups tracked to detect records that
  // arrive after their renderer report (cross-pipe race).
  static constexpr size_t kMaxMissedLookups = kDefaultMaxSize;

  struct CONTENT_EXPORT Record {
    Record();
    Record(const Record&);
    Record(Record&&) noexcept;
    Record& operator=(const Record&);
    Record& operator=(Record&&);
    ~Record();

    net::CertStatus cert_status = 0;
    std::optional<net::SSLInfo> ssl_info;
    net::IPEndPoint remote_endpoint;
    // The value of CDP Network.Response.protocol.
    std::string protocol;
    bool connection_reused = false;
    uint32_t connection_id = 0;
    net::AlternateProtocolUsage alternate_protocol_usage = net::
        AlternateProtocolUsage::ALTERNATE_PROTOCOL_USAGE_UNSPECIFIED_REASON;
  };

  explicit DevToolsResponseStore(size_t max_size = kDefaultMaxSize);
  DevToolsResponseStore(const DevToolsResponseStore&) = delete;
  DevToolsResponseStore& operator=(const DevToolsResponseStore&) = delete;
  ~DevToolsResponseStore();

  // Keeps `record` for the response of `request_id` from `url`. The key
  // ignores the fragment of the URL. A second call with the same id and the
  // same URL replaces the record. Does nothing and returns false when
  // `request_id` is empty or longer than kMaxRequestIdLength, or when `url` is
  // not valid. Returns true when this record matches a prior
  // RecordMissedLookup() for the same key (and removes that missed-lookup
  // entry). `request_id` and `url` are not trusted.
  bool Add(std::string_view request_id, const GURL& url, Record record);

  // Records a missed Find() for `request_id` and `url` so a subsequent Add()
  // for the same key can detect a late-arriving network record. Does nothing
  // for invalid keys.
  void RecordMissedLookup(std::string_view request_id, const GURL& url);

  // Records that `alias_url` was overridden to `target_url` in the browser
  // process (for example by Fetch.continueRequest). Find() follows chained
  // aliases (up to a bounded hop count) when looking up `(request_id,
  // alias_url)`. Ignores self-aliases and clears any stale record for
  // `(request_id, alias_url)`.
  void AddUrlAlias(std::string_view request_id,
                   const GURL& alias_url,
                   const GURL& target_url);

  // Removes any stored record, URL alias, and missed-lookup entry for
  // `(request_id, url)`. Used when a browser-side Fetch.fulfillRequest
  // replaces a network response so the synthetic response does not inherit
  // the replaced load's metadata.
  void Remove(std::string_view request_id, const GURL& url);

  // Returns the record of the response of `request_id` from `url`, or null
  // when the store has none. The comparison ignores the fragment of the URL.
  // Returns null when Add() does not keep a record for `request_id` and
  // `url`.
  // `request_id` and `url` are not trusted.
  // The pointer is valid until the next call of a non-const method.
  const Record* Find(std::string_view request_id, const GURL& url);

  void Clear();

  size_t size() const { return records_.size(); }

 private:
  // The request id and the SHA-256 digest of the URL without the fragment.
  // SHA-256 is collision resistant. So a renderer or a server cannot make a
  // second URL that gets the record of a different URL, and Find() does not
  // compare the URLs. The request id is not trusted.
  using UrlDigest = std::array<uint8_t, crypto::hash::kSha256Size>;
  using Key = std::pair<std::string, UrlDigest>;

  static UrlDigest DigestUrlWithoutRef(const GURL& url);

  base::HashingLRUCache<Key, Record> records_;
  base::HashingLRUCacheSet<Key> missed_lookups_;
  base::HashingLRUCache<Key, UrlDigest> url_aliases_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_DEVTOOLS_DEVTOOLS_RESPONSE_STORE_H_

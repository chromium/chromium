// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/devtools_response_store.h"

#include <stddef.h>

#include <string>
#include <string_view>
#include <utility>

#include "crypto/hash.h"
#include "url/gurl.h"

namespace content {

namespace {

// Returns true when the store keeps a record for `request_id` and `url`. An
// empty id or an invalid URL cannot identify one response. An id that is too
// long does not get a record, so that the size of the store has a limit.
bool IsValidKey(std::string_view request_id, const GURL& url) {
  return !request_id.empty() &&
         request_id.size() <= DevToolsResponseStore::kMaxRequestIdLength &&
         url.is_valid();
}

}  // namespace

DevToolsResponseStore::Record::Record() = default;
DevToolsResponseStore::Record::Record(const Record&) = default;
DevToolsResponseStore::Record::Record(Record&&) noexcept = default;
DevToolsResponseStore::Record& DevToolsResponseStore::Record::operator=(
    const Record&) = default;
DevToolsResponseStore::Record& DevToolsResponseStore::Record::operator=(
    Record&&) = default;
DevToolsResponseStore::Record::~Record() = default;

DevToolsResponseStore::DevToolsResponseStore(size_t max_size)
    : records_(max_size),
      missed_lookups_(kMaxMissedLookups),
      url_aliases_(max_size) {}

DevToolsResponseStore::~DevToolsResponseStore() = default;

bool DevToolsResponseStore::Add(std::string_view request_id,
                                const GURL& url,
                                Record record) {
  if (!IsValidKey(request_id, url)) {
    return false;
  }
  Key key(std::string(request_id), DigestUrlWithoutRef(url));
  bool matched_missed_lookup = false;
  if (!missed_lookups_.empty()) {
    if (auto it = missed_lookups_.Peek(key); it != missed_lookups_.end()) {
      missed_lookups_.Erase(it);
      matched_missed_lookup = true;
    }
  }
  // A fresh record for this URL supersedes any earlier URL alias for it (for
  // example when an overridden URL later redirects back to the original URL).
  if (!url_aliases_.empty()) {
    if (auto alias_it = url_aliases_.Peek(key);
        alias_it != url_aliases_.end()) {
      url_aliases_.Erase(alias_it);
    }
  }
  records_.Put(std::move(key), std::move(record));
  return matched_missed_lookup;
}

void DevToolsResponseStore::RecordMissedLookup(std::string_view request_id,
                                               const GURL& url) {
  if (!IsValidKey(request_id, url)) {
    return;
  }
  Key key(std::string(request_id), DigestUrlWithoutRef(url));
  missed_lookups_.Put(std::move(key));
}

void DevToolsResponseStore::AddUrlAlias(std::string_view request_id,
                                        const GURL& alias_url,
                                        const GURL& target_url) {
  if (!IsValidKey(request_id, alias_url) || !target_url.is_valid()) {
    return;
  }
  const UrlDigest alias_digest = DigestUrlWithoutRef(alias_url);
  const UrlDigest target_digest = DigestUrlWithoutRef(target_url);
  if (alias_digest == target_digest) {
    return;
  }
  Key key(std::string(request_id), alias_digest);
  // Clear any older record for `alias_url` so a same-URL redirect loop that
  // overrides the second load resolves to `target_url` rather than the stale
  // first record.
  if (auto record_it = records_.Peek(key); record_it != records_.end()) {
    records_.Erase(record_it);
  }
  url_aliases_.Put(std::move(key), target_digest);
}

void DevToolsResponseStore::Remove(std::string_view request_id,
                                   const GURL& url) {
  if (!IsValidKey(request_id, url)) {
    return;
  }
  Key key(std::string(request_id), DigestUrlWithoutRef(url));
  if (auto it = records_.Peek(key); it != records_.end()) {
    records_.Erase(it);
  }
  if (!url_aliases_.empty()) {
    for (auto it = url_aliases_.begin(); it != url_aliases_.end();) {
      if (it->first == key ||
          (it->first.first == request_id && it->second == key.second)) {
        it = url_aliases_.Erase(it);
      } else {
        ++it;
      }
    }
  }
  if (!missed_lookups_.empty()) {
    if (auto it = missed_lookups_.Peek(key); it != missed_lookups_.end()) {
      missed_lookups_.Erase(it);
    }
  }
}

const DevToolsResponseStore::Record* DevToolsResponseStore::Find(
    std::string_view request_id,
    const GURL& url) {
  if (!IsValidKey(request_id, url)) {
    return nullptr;
  }
  // Follow chained URL aliases (for example stacked DevTools sessions) up to a
  // bounded hop count so cycles terminate safely.
  constexpr int kMaxAliasHops = 8;
  Key key(std::string(request_id), DigestUrlWithoutRef(url));
  for (int hop = 0; hop <= kMaxAliasHops; ++hop) {
    if (auto it = records_.Get(key); it != records_.end()) {
      return &it->second;
    }
    if (hop == kMaxAliasHops || url_aliases_.empty()) {
      return nullptr;
    }
    auto alias_it = url_aliases_.Get(key);
    if (alias_it == url_aliases_.end()) {
      return nullptr;
    }
    key.second = alias_it->second;
  }
  return nullptr;
}

// static
DevToolsResponseStore::UrlDigest DevToolsResponseStore::DigestUrlWithoutRef(
    const GURL& url) {
  if (!url.has_ref()) {
    return crypto::hash::Sha256(url.spec());
  }
  return crypto::hash::Sha256(url.GetWithoutRef().spec());
}

void DevToolsResponseStore::Clear() {
  records_.Clear();
  missed_lookups_.Clear();
  url_aliases_.Clear();
}

}  // namespace content

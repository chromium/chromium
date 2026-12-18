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
    : records_(max_size), missed_lookups_(kMaxMissedLookups) {}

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

const DevToolsResponseStore::Record* DevToolsResponseStore::Find(
    std::string_view request_id,
    const GURL& url) {
  if (!IsValidKey(request_id, url)) {
    return nullptr;
  }
  auto it =
      records_.Get(Key(std::string(request_id), DigestUrlWithoutRef(url)));
  return it == records_.end() ? nullptr : &it->second;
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
}

}  // namespace content

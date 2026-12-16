// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_PEERCONNECTION_TWO_KEYS_ADAPTER_MAP_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_PEERCONNECTION_TWO_KEYS_ADAPTER_MAP_H_

#include <cstddef>
#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"

namespace blink {

// A map with up to two keys per entry. An element is inserted with a key, this
// is the primary key. A secondary key can optionally be set to the same entry
// and it may be set at a later point in time than the element was inserted. For
// lookup and erasure both keys can be used.
//
// This was designed to assist the implementation of adapter maps. The adapters
// are the glue between the blink and webrtc layer objects. The adapter maps
// keep track of which blink and webrtc layer objects have which associated
// adapter. This requires two keys per adapter entry: something that can be used
// for lookup based on a webrtc layer object and something that can be used for
// lookup based on a blink layer object. The primary key is based on the
// webrtc/blink object that was used to create the adapter and the secondary key
// is based on the resulting blink/webrtc object after the adapter has been
// initialized.
template <typename PrimaryKey, typename SecondaryKey, typename Value>
class TwoKeysAdapterMap {
 public:
  // Maps the primary key to the value, increasing |PrimarySize| by one and
  // allowing lookup of the value based on primary key. Returns a pointer to the
  // value in the map, the pointer is valid for as long as the value is in the
  // map. `primary` must be a valid blink::HashMap key and there must not
  // already exist a mapping for this primary key, in other words
  // |!FindByPrimary(primary)| must hold.
  Value* Insert(PrimaryKey primary, Value value) {
    CHECK(PrimaryMap::IsValidKey(primary));
    auto add_result = entries_by_primary_.insert(
        std::move(primary), std::make_unique<Entry>(std::move(value)));
    CHECK(add_result.is_new_entry);
    return &add_result.stored_value->value->value;
  }

  // Maps the secondary key to the value mapped by the primary key, increasing
  // |SecondarySize| by one and allowing lookup of the value based on secondary
  // key.
  // Both keys must be valid blink::HashMap keys, there must exist a mapping
  // for this primary key without an existing secondary key, and there must not
  // already exist a mapping for this secondary key, in other words
  // |FindByPrimary(primary) && !FindBySecondary(secondary)| must hold.
  void SetSecondaryKey(const PrimaryKey& primary, SecondaryKey secondary) {
    CHECK(PrimaryMap::IsValidKey(primary));
    CHECK(SecondaryMap::IsValidKey(secondary));
    auto it = entries_by_primary_.find(primary);
    CHECK(it != entries_by_primary_.end());
    Entry* entry = it->value.get();
    CHECK(!entry->secondary_key.has_value());
    auto add_result =
        entries_by_secondary_.insert(std::move(secondary), it->key);
    CHECK(add_result.is_new_entry);
    entry->secondary_key = add_result.stored_value->key;
  }

  // Returns a pointer to the value mapped by the primary key, or null if the
  // primary key is not a valid blink::HashMap key or is not mapped to any
  // value. The pointer is valid for as long as the value is in the map.
  Value* FindByPrimary(const PrimaryKey& primary) const {
    if (!PrimaryMap::IsValidKey(primary)) {
      return nullptr;
    }
    auto it = entries_by_primary_.find(primary);
    if (it == entries_by_primary_.end()) {
      return nullptr;
    }
    return &it->value->value;
  }

  // Returns a pointer to the value mapped by the secondary key, or null if the
  // secondary key is not a valid blink::HashMap key or is not mapped to any
  // value. The pointer is valid for as long as the value is in the map.
  Value* FindBySecondary(const SecondaryKey& secondary) const {
    if (!SecondaryMap::IsValidKey(secondary)) {
      return nullptr;
    }
    auto it = entries_by_secondary_.find(secondary);
    if (it == entries_by_secondary_.end()) {
      return nullptr;
    }
    Value* value = FindByPrimary(it->value);
    CHECK(value);
    return value;
  }

  // Erases the value associated with the primary key, removing the mapping of
  // its primary and secondary key, if it had one. Returns true on removal or
  // false if the primary key is not a valid blink::HashMap key or there was no
  // value associated with it.
  bool EraseByPrimary(const PrimaryKey& primary) {
    if (!PrimaryMap::IsValidKey(primary)) {
      return false;
    }
    auto primary_it = entries_by_primary_.find(primary);
    if (primary_it == entries_by_primary_.end()) {
      return false;
    }

    if (primary_it->value->secondary_key.has_value()) {
      const SecondaryKey& secondary_key = *primary_it->value->secondary_key;
      CHECK(SecondaryMap::IsValidKey(secondary_key));
      auto secondary_it = entries_by_secondary_.find(secondary_key);
      CHECK(secondary_it != entries_by_secondary_.end());
      entries_by_secondary_.erase(secondary_it);
    }
    entries_by_primary_.erase(primary_it);
    return true;
  }

  // Erases the value associated with the secondary key, removing the mapping of
  // both its primary and secondary keys. Returns true on removal or false if
  // the secondary key is not a valid blink::HashMap key or there was no value
  // associated with it.
  bool EraseBySecondary(const SecondaryKey& secondary) {
    if (!SecondaryMap::IsValidKey(secondary)) {
      return false;
    }
    auto secondary_it = entries_by_secondary_.find(secondary);
    if (secondary_it == entries_by_secondary_.end()) {
      return false;
    }

    PrimaryKey primary_key = secondary_it->value;
    entries_by_secondary_.erase(secondary_it);
    CHECK(PrimaryMap::IsValidKey(primary_key));
    auto primary_it = entries_by_primary_.find(primary_key);
    CHECK(primary_it != entries_by_primary_.end());
    entries_by_primary_.erase(primary_it);
    return true;
  }

  // The number of elements in the map.
  size_t PrimarySize() const { return entries_by_primary_.size(); }
  // The number of elements in the map which have secondary keys.
  size_t SecondarySize() const { return entries_by_secondary_.size(); }
  bool empty() const { return entries_by_primary_.empty(); }

  // Invokes `callback` for each value stored in the map. `callback` must not
  // mutate the map.
  template <typename Callback>
  void ForEachValue(const Callback& callback) const {
    for (const auto& entry : entries_by_primary_) {
      callback(std::as_const(entry.value->value));
    }
  }

 private:
  struct Entry {
    explicit Entry(Value value) : value(std::move(value)) {}

    Value value;

    // The secondary key is cached here instead of an iterator because
    // blink::HashMap invalidates iterators upon modifications (e.g. insertions
    // or deletions). Guarded with std::optional because EraseByPrimary() may be
    // called before SetSecondaryKey().
    std::optional<SecondaryKey> secondary_key;
  };

  using PrimaryMap = HashMap<PrimaryKey, std::unique_ptr<Entry>>;
  using SecondaryMap = HashMap<SecondaryKey, PrimaryKey>;

  PrimaryMap entries_by_primary_;
  SecondaryMap entries_by_secondary_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_PEERCONNECTION_TWO_KEYS_ADAPTER_MAP_H_

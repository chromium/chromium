// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_FINCH_OBJECT_SANITIZER_CONFIG_H_
#define COMPONENTS_FINCH_OBJECT_SANITIZER_CONFIG_H_

#include <cstddef>
#include <optional>
#include <string_view>

#include "base/containers/flat_map.h"
#include "partition_alloc/shim/allocator_dispatch.h"

namespace finch_object_sanitizer {

enum class Mitigation {
  kIntendedLeak,
  kMaxValue = kIntendedLeak,
};

// Parses a canonical mitigation name (currently only "intended_leak"). Returns
// std::nullopt if the name is unrecognized.
std::optional<Mitigation> MitigationFromName(std::string_view name);

class Config {
 public:
  // Creates a Config by parsing `json_string` and selecting and merging blocks
  // matching `process_type` in descending specificity order: longest matched
  // prefix first (exact `process_type`, dotted base such as "utility" for
  // "utility.<subtype>", and trailing-`*` prefix wildcards such as
  // "utility.network*"), with literal matches beating equal-length wildcards,
  // and the global "*" block last. Earlier valid entries take precedence over
  // later entries for the same token; an invalid entry in a higher-precedence
  // block is dropped (incrementing `dropped_entries_count()`) and falls through
  // to any valid entry in a lower-precedence block.
  //
  // Returns std::nullopt if JSON parsing fails or the root is not a dictionary.
  static std::optional<Config> Create(std::string_view json_string,
                                      std::string_view process_type);

  Config();
  explicit Config(base::flat_map<allocator_shim::AllocToken, Mitigation> sites,
                  size_t dropped_entries_count = 0);
  ~Config();
  Config(const Config&);
  Config& operator=(const Config&);
  Config(Config&&) noexcept;
  Config& operator=(Config&&) noexcept;

  bool empty() const { return sites_.empty(); }
  size_t size() const { return sites_.size(); }

  // Returns the number of non-dictionary or malformed-wildcard top-level blocks
  // (across all root keys) plus invalid entries (non-canonical or unparseable
  // token key, reserved token 0, or non-string/unrecognized mitigation) in
  // blocks matched for `process_type` that were not shadowed by an earlier
  // valid entry for the same token.
  size_t dropped_entries_count() const { return dropped_entries_count_; }

  std::optional<Mitigation> FindMitigation(
      allocator_shim::AllocToken token) const {
    auto it = sites_.find(token);
    if (it != sites_.end()) {
      return it->second;
    }
    return std::nullopt;
  }

 private:
  base::flat_map<allocator_shim::AllocToken, Mitigation> sites_;
  size_t dropped_entries_count_ = 0;
};

}  // namespace finch_object_sanitizer

#endif  // COMPONENTS_FINCH_OBJECT_SANITIZER_CONFIG_H_

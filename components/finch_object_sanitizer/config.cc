// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/finch_object_sanitizer/config.h"

#include <algorithm>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/json/json_reader.h"
#include "base/logging.h"
#include "base/memory/raw_ref.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"

namespace finch_object_sanitizer {

namespace {

void ParseBlock(
    const base::DictValue& dict,
    std::vector<std::pair<allocator_shim::AllocToken, Mitigation>>& entries,
    base::flat_set<allocator_shim::AllocToken>& seen_tokens,
    size_t& dropped_entries_count) {
  for (const auto [token_str, mit_val] : dict) {
    size_t token_val = 0;
    // Reject non-canonical base-10 forms ("+100", "0100") that StringToSizeT()
    // accepts, so two spellings of the same token cannot silently shadow each
    // other within a block.
    if (token_str.starts_with('+') ||
        (token_str.size() > 1 && token_str.starts_with('0')) ||
        !base::StringToSizeT(token_str, &token_val)) {
      LOG(WARNING) << "FinchObjectSanitizer: invalid alloc_token key '"
                   << token_str << "'";
      dropped_entries_count++;
      continue;
    }

    allocator_shim::AllocToken token(token_val);
    if (token == allocator_shim::kDefaultAllocToken) {
      LOG(WARNING) << "FinchObjectSanitizer: token 0 is reserved and cannot "
                      "be configured";
      dropped_entries_count++;
      continue;
    }

    if (seen_tokens.contains(token)) {
      // Already configured by a higher-precedence block.
      continue;
    }

    if (!mit_val.is_string()) {
      LOG(WARNING)
          << "FinchObjectSanitizer: non-string mitigation value for token "
          << token_val;
      dropped_entries_count++;
      continue;
    }

    std::string_view mit_str = mit_val.GetString();
    std::optional<Mitigation> mit = MitigationFromName(mit_str);
    if (!mit.has_value()) {
      LOG(WARNING) << "FinchObjectSanitizer: unrecognized mitigation '"
                   << mit_str << "' for token " << token_val;
      dropped_entries_count++;
      continue;
    }

    seen_tokens.insert(token);
    entries.emplace_back(token, *mit);
  }
}

struct MatchedBlock {
  raw_ref<const base::DictValue> dict;
  size_t match_len;
  bool is_exact;
};

std::vector<MatchedBlock> CollectProcessBlocks(const base::DictValue& root_dict,
                                               std::string_view process_type) {
  const size_t dot_pos = process_type.find('.');
  const std::string_view base_type = dot_pos != std::string_view::npos
                                         ? process_type.substr(0, dot_pos)
                                         : std::string_view();

  std::vector<MatchedBlock> matches;
  for (const auto [pattern, block_val] : root_dict) {
    if (!block_val.is_dict() || pattern == "*") {
      continue;
    }

    if (pattern == process_type ||
        (!base_type.empty() && pattern == base_type)) {
      matches.push_back(
          {raw_ref(block_val.GetDict()), pattern.size(), /*is_exact=*/true});
      continue;
    }

    if (pattern.size() > 1 && pattern.ends_with('*') &&
        pattern.find('*') == pattern.size() - 1) {
      std::string_view prefix =
          std::string_view(pattern).substr(0, pattern.size() - 1);
      if (process_type.starts_with(prefix)) {
        matches.push_back(
            {raw_ref(block_val.GetDict()), prefix.size(), /*is_exact=*/false});
      }
    }
  }

  std::ranges::sort(matches, [](const MatchedBlock& a, const MatchedBlock& b) {
    if (a.match_len != b.match_len) {
      return a.match_len > b.match_len;
    }
    return a.is_exact && !b.is_exact;
  });

  return matches;
}

}  // namespace

std::optional<Mitigation> MitigationFromName(std::string_view name) {
  if (name == "intended_leak") {
    return Mitigation::kIntendedLeak;
  }
  return std::nullopt;
}

Config::Config() = default;

Config::Config(base::flat_map<allocator_shim::AllocToken, Mitigation> sites,
               size_t dropped_entries_count)
    : sites_(std::move(sites)), dropped_entries_count_(dropped_entries_count) {
  DCHECK(!sites_.contains(allocator_shim::kDefaultAllocToken));
}

Config::~Config() = default;
Config::Config(const Config&) = default;
Config& Config::operator=(const Config&) = default;
Config::Config(Config&&) noexcept = default;
Config& Config::operator=(Config&&) noexcept = default;

// static
std::optional<Config> Config::Create(std::string_view json_string,
                                     std::string_view process_type) {
  auto root_dict =
      base::JSONReader::ReadDict(json_string, base::JSON_PARSE_RFC);
  if (!root_dict.has_value()) {
    return std::nullopt;
  }

  size_t dropped_entries_count = 0;
  for (const auto [pattern, block_val] : *root_dict) {
    if (!block_val.is_dict()) {
      LOG(WARNING) << "FinchObjectSanitizer: non-dictionary block for pattern '"
                   << pattern << "'";
      dropped_entries_count++;
      continue;
    }
    const size_t star_pos = pattern.find('*');
    if (star_pos != std::string::npos && star_pos != pattern.size() - 1) {
      LOG(WARNING) << "FinchObjectSanitizer: wildcard '*' must be at the end "
                      "of pattern '"
                   << pattern << "'";
      dropped_entries_count++;
    }
  }

  std::vector<std::pair<allocator_shim::AllocToken, Mitigation>> entries;
  base::flat_set<allocator_shim::AllocToken> seen_tokens;

  // 1. Matching process-specific, dotted-base, and prefix wildcard blocks in
  // descending specificity order (all taking precedence over "*").
  for (const MatchedBlock& match :
       CollectProcessBlocks(*root_dict, process_type)) {
    ParseBlock(*match.dict, entries, seen_tokens, dropped_entries_count);
  }

  // 2. Global block ("*").
  if (const auto* global_dict = root_dict->FindDict("*")) {
    ParseBlock(*global_dict, entries, seen_tokens, dropped_entries_count);
  }

  return Config(base::flat_map<allocator_shim::AllocToken, Mitigation>(
                    std::move(entries)),
                dropped_entries_count);
}

}  // namespace finch_object_sanitizer

// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/metrics/field_trial_entry.h"

#include <utility>

#include "base/pickle.h"

namespace base::internal {

namespace {

bool ReadStringPair(PickleIterator* iter,
                    std::string_view* first,
                    std::string_view* second) {
  return iter->ReadStringPiece(first) && iter->ReadStringPiece(second);
}

bool ReadHeader(PickleIterator& iter,
                std::string_view& trial_name,
                std::string_view& group_name,
                FieldTrial::OverrideType& override_type) {
  int raw_override_type;
  if (!ReadStringPair(&iter, &trial_name, &group_name) ||
      !iter.ReadInt(&raw_override_type) || raw_override_type < 0 ||
      raw_override_type >
          static_cast<int>(FieldTrial::OverrideType::kMaxValue)) {
    return false;
  }
  override_type = static_cast<FieldTrial::OverrideType>(raw_override_type);
  return true;
}

template <typename Callback>
bool ForEachParam(const FieldTrialEntry& entry, Callback&& callback) {
  PickleIterator iter = PickleIterator::WithData(entry.GetPickledDataAsSpan());
  std::string_view tmp_string;
  FieldTrial::OverrideType tmp_override_type;
  // Skip reading trial and group name, and override_type.
  if (!ReadHeader(iter, tmp_string, tmp_string, tmp_override_type)) {
    return false;
  }

  while (!iter.ReachedEnd()) {
    std::string_view key;
    std::string_view value;
    if (!ReadStringPair(&iter, &key, &value)) {
      return false;
    }
    callback(key, value);
  }
  return true;
}

}  // namespace

// static
std::vector<const FieldTrialEntry*>
FieldTrialEntry::GetAllFieldTrialsFromPersistentAllocator(
    const PersistentMemoryAllocator& allocator) {
  std::vector<const FieldTrialEntry*> entries;
  PersistentMemoryAllocator::Iterator iter(&allocator);
  const FieldTrialEntry* entry;
  while ((entry = iter.GetNextOfObject<FieldTrialEntry>()) != nullptr) {
    entries.push_back(entry);
  }
  return entries;
}

bool FieldTrialEntry::GetState(std::string_view& trial_name,
                               std::string_view& group_name,
                               FieldTrial::OverrideType& override_type) const {
  PickleIterator iter = PickleIterator::WithData(GetPickledDataAsSpan());
  return ReadHeader(iter, trial_name, group_name, override_type);
}

bool FieldTrialEntry::GetParams(FieldTrialParams* params) const {
  FieldTrialParams parsed_params;
  if (!ForEachParam(*this, [&parsed_params](std::string_view key,
                                            std::string_view value) {
        parsed_params[std::string(key)] = std::string(value);
      })) {
    return false;
  }
  *params = std::move(parsed_params);
  return true;
}

std::optional<std::string> FieldTrialEntry::GetParamValue(
    std::string_view param_name) const {
  std::optional<std::string_view> matched_value;
  // Scan to the end so duplicate keys use last-write-wins semantics and
  // trailing malformed/odd entries are rejected, matching GetParams().
  if (!ForEachParam(*this,
                    [&](std::string_view key, std::string_view value) {
                      if (key == param_name) {
                        matched_value = value;
                      }
                    }) ||
      !matched_value.has_value()) {
    return std::nullopt;
  }
  return std::string(*matched_value);
}

}  // namespace base::internal

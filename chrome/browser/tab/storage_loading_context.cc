// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/storage_loading_context.h"

#include <string>
#include <utility>

#include "base/metrics/histogram_macros.h"

namespace tabs {

StorageLoadingContext::StorageLoadingContext(bool defer_uma)
    : defer_uma_(defer_uma) {}
StorageLoadingContext::~StorageLoadingContext() = default;

StorageLoadingContext::StorageLoadingContext(StorageLoadingContext&&) = default;
StorageLoadingContext& StorageLoadingContext::operator=(
    StorageLoadingContext&&) = default;

void StorageLoadingContext::AddWarning(StorageLoadWarningCode status,
                                       std::string message) {
  if (!defer_uma_) {
    UMA_HISTOGRAM_ENUMERATION("Tabs.TabStateStore.LoadWarning", status);
  }
  warnings_.push_back({status, std::move(message)});
}

const std::vector<StorageLoadingContext::Warning>&
StorageLoadingContext::warnings() const {
  return warnings_;
}

void StorageLoadingContext::CommitWarnings(base::PassKey<StorageLoadedData>) {
  if (!defer_uma_) {
    return;
  }
  for (const Warning& warning : warnings_) {
    UMA_HISTOGRAM_ENUMERATION("Tabs.TabStateStore.LoadWarning", warning.status);
  }
  defer_uma_ = false;
}

void StorageLoadingContext::Reset(base::PassKey<TabStateStorageDatabase>) {
  warnings_.clear();
}

}  // namespace tabs

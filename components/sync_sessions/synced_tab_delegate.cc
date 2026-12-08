// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_sessions/synced_tab_delegate.h"

#include <optional>

#include "base/uuid.h"

namespace sync_sessions {

SyncedTabDelegate::SyncedTabDelegate() = default;
SyncedTabDelegate::~SyncedTabDelegate() = default;

std::optional<base::Uuid> SyncedTabDelegate::GetSavedTabGuid() const {
  return std::nullopt;
}

}  // namespace sync_sessions

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/password_store/password_store_context_tracker.h"

#include "base/check.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"

namespace password_manager {

PasswordStoreContextTracker::PasswordStoreContextTracker() = default;

PasswordStoreContextTracker::~PasswordStoreContextTracker() = default;

void PasswordStoreContextTracker::OnContextShutdown(
    const void* context,
    PasswordStoreInterface* store) {
  if (!store) {
    return;
  }
  auto [it, inserted] = stores_.emplace(context, store);
  CHECK(inserted, base::NotFatalUntil::M165);
}

void PasswordStoreContextTracker::OnContextDestroyed(const void* context) {
  auto it = stores_.find(context);
  if (it == stores_.end()) {
    return;
  }
  PasswordStoreInterface* store = it->second;
  stores_.erase(it);
  store->OnContextDestroyed();
}

}  // namespace password_manager

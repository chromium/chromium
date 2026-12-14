// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_STORE_PASSWORD_STORE_CONTEXT_TRACKER_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_STORE_PASSWORD_STORE_CONTEXT_TRACKER_H_

#include "base/containers/flat_map.h"
#include "base/memory/raw_ptr.h"

namespace password_manager {

class PasswordStoreInterface;

// Helper for the password store factories. Remembers the store associated with
// each context between the two phases of KeyedService shutdown, and calls
// `PasswordStoreInterface::OnContextDestroyed()` in the second phase. The store
// can't be looked up from the factory in the second phase because the context
// is already marked as dead by then.
//
// TODO(crbug.com/595110688): Remove once PasswordStoreInterface is a
// KeyedService.
class PasswordStoreContextTracker {
 public:
  PasswordStoreContextTracker();
  PasswordStoreContextTracker(const PasswordStoreContextTracker&) = delete;
  PasswordStoreContextTracker& operator=(const PasswordStoreContextTracker&) =
      delete;
  ~PasswordStoreContextTracker();

  // Must be called during the first shutdown phase of `context`, while the
  // factory still owns `store`. `store` may be null if no store was created
  // for `context`.
  void OnContextShutdown(const void* context, PasswordStoreInterface* store);

  // Must be called during the second shutdown phase of `context`, before the
  // factory releases its reference to the store.
  void OnContextDestroyed(const void* context);

 private:
  // Keys are opaque context addresses and are never dereferenced.
  base::flat_map<const void*, raw_ptr<PasswordStoreInterface>> stores_;
};

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_STORE_PASSWORD_STORE_CONTEXT_TRACKER_H_

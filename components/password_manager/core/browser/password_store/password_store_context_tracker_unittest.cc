// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/password_store/password_store_context_tracker.h"

#include "base/memory/scoped_refptr.h"
#include "components/password_manager/core/browser/password_store/mock_password_store_interface.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace password_manager {
namespace {

// Counts calls to `OnContextDestroyed()`, which MockPasswordStoreInterface
// doesn't mock.
class ContextAwarePasswordStore : public MockPasswordStoreInterface {
 public:
  void OnContextDestroyed() override { ++context_destroyed_calls_; }

  int context_destroyed_calls() const { return context_destroyed_calls_; }

 private:
  ~ContextAwarePasswordStore() override = default;

  int context_destroyed_calls_ = 0;
};

TEST(PasswordStoreContextTrackerTest, NotifiesStoreOnContextDestroyed) {
  auto store = base::MakeRefCounted<ContextAwarePasswordStore>();
  PasswordStoreContextTracker tracker;
  int context = 0;

  tracker.OnContextShutdown(&context, store.get());
  EXPECT_EQ(store->context_destroyed_calls(), 0);

  tracker.OnContextDestroyed(&context);
  EXPECT_EQ(store->context_destroyed_calls(), 1);
}

TEST(PasswordStoreContextTrackerTest, NotifiesOnlyStoreOfDestroyedContext) {
  // The stores must outlive the tracker, which still points to `store1`.
  auto store1 = base::MakeRefCounted<ContextAwarePasswordStore>();
  auto store2 = base::MakeRefCounted<ContextAwarePasswordStore>();
  PasswordStoreContextTracker tracker;
  int context1 = 0;
  int context2 = 0;
  tracker.OnContextShutdown(&context1, store1.get());
  tracker.OnContextShutdown(&context2, store2.get());

  tracker.OnContextDestroyed(&context2);

  EXPECT_EQ(store1->context_destroyed_calls(), 0);
  EXPECT_EQ(store2->context_destroyed_calls(), 1);
}

TEST(PasswordStoreContextTrackerTest, NotifiesStoreOnlyOnce) {
  auto store = base::MakeRefCounted<ContextAwarePasswordStore>();
  PasswordStoreContextTracker tracker;
  int context = 0;
  tracker.OnContextShutdown(&context, store.get());

  tracker.OnContextDestroyed(&context);
  tracker.OnContextDestroyed(&context);

  EXPECT_EQ(store->context_destroyed_calls(), 1);
}

TEST(PasswordStoreContextTrackerTest, IgnoresContextWithoutStore) {
  PasswordStoreContextTracker tracker;
  int context = 0;

  tracker.OnContextShutdown(&context, nullptr);
  tracker.OnContextDestroyed(&context);
}

}  // namespace
}  // namespace password_manager

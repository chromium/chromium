// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/common/memory_coordinator/forwarding_memory_consumer_registry.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/location.h"
#include "base/memory_coordinator/memory_consumer.h"
#include "base/memory_coordinator/memory_consumer_registry.h"
#include "base/memory_coordinator/memory_limit.h"
#include "base/memory_coordinator/test_memory_consumer_registry.h"
#include "base/memory_coordinator/traits.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/threading/thread.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content {

namespace {

constexpr base::MemoryConsumerTraits kTestTraits(
    base::MemoryConsumerTraits::EstimatedMemoryUsage::kSmall,
    base::MemoryConsumerTraits::ReleaseMemoryDataAccess::kNone,
    base::MemoryConsumerTraits::InformationRetention::kLossless,
    base::MemoryConsumerTraits::ExecutionType::kSynchronous);

class TestMemoryConsumer : public base::MemoryConsumer {
 public:
  explicit TestMemoryConsumer(
      std::string_view consumer_name,
      base::MemoryConsumerRegistration::CheckUnregister check_unregister =
          base::MemoryConsumerRegistration::CheckUnregister::kEnabled) {
    registration_.emplace(consumer_name, kTestTraits, this, check_unregister);
  }

  int update_memory_limit_count() const { return update_memory_limit_count_; }
  int release_memory_count() const { return release_memory_count_; }

  // Unregisters this consumer the next time it is asked to release memory.
  void UnregisterOnReleaseMemory() { unregister_on_release_memory_ = true; }

  // base::MemoryConsumer:
  void OnUpdateMemoryLimit() override { ++update_memory_limit_count_; }
  void OnReleaseMemory() override {
    ++release_memory_count_;
    if (unregister_on_release_memory_) {
      registration_.reset();
    }
  }

 private:
  int update_memory_limit_count_ = 0;
  int release_memory_count_ = 0;
  bool unregister_on_release_memory_ = false;
  std::optional<base::MemoryConsumerRegistration> registration_;
};

class ForwardingMemoryConsumerRegistryTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(forwarding_thread_.Start());
    RunOnForwardingThread([&]() {
      // Registries are thread-local.
      EXPECT_FALSE(base::MemoryConsumerRegistry::Exists());
      forwarding_registry_.emplace();
      EXPECT_EQ(&base::MemoryConsumerRegistry::Get(),
                &forwarding_registry_->Get());
    });
  }

  void TearDown() override {
    RunOnForwardingThread([&]() {
      consumers_.clear();
      forwarding_registry_.reset();
    });
    forwarding_thread_.Stop();
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return main_registry_.size() == 0u; }));
  }

  // Runs `lambda` on the forwarding thread, and waits until it is done. Tasks
  // posted to the main thread in the meantime are run.
  template <class Lambda>
  void RunOnForwardingThread(Lambda&& lambda) {
    base::RunLoop run_loop;
    forwarding_thread_.task_runner()->PostTaskAndReply(
        FROM_HERE, base::BindLambdaForTesting(std::forward<Lambda>(lambda)),
        run_loop.QuitClosure());
    run_loop.Run();
  }

  // Must only be accessed on the forwarding thread.
  ForwardingMemoryConsumerRegistry& forwarding_registry() {
    return forwarding_registry_->Get();
  }

  // Adds a consumer on the forwarding thread. Returns its index.
  size_t AddConsumer(std::string_view consumer_name) {
    size_t index = 0;
    RunOnForwardingThread([&]() {
      consumers_.push_back(std::make_unique<TestMemoryConsumer>(consumer_name));
      index = consumers_.size() - 1;
    });
    return index;
  }

  // Waits until the main registry contains `size` consumers.
  [[nodiscard]] bool WaitForMainRegistrySize(size_t size) {
    return base::test::RunUntil(
        [&]() { return main_registry_.size() == size; });
  }

  base::test::TaskEnvironment task_environment_;

  // The registry of the main thread.
  base::TestMemoryConsumerRegistry main_registry_;

  base::Thread forwarding_thread_{"ForwardingThread"};

  // Must only be accessed on `forwarding_thread_`.
  std::optional<
      base::ScopedMemoryConsumerRegistry<ForwardingMemoryConsumerRegistry>>
      forwarding_registry_;
  std::vector<std::unique_ptr<TestMemoryConsumer>> consumers_;
};

}  // namespace

TEST_F(ForwardingMemoryConsumerRegistryTest, RegisterSynchronously) {
  AddConsumer("consumer");
  RunOnForwardingThread(
      [&]() { EXPECT_EQ(forwarding_registry().size_for_testing(), 1u); });

  // The consumer is registered asynchronously with the main registry.
  ASSERT_TRUE(WaitForMainRegistrySize(1u));

  RunOnForwardingThread([&]() { consumers_.clear(); });
  RunOnForwardingThread(
      [&]() { EXPECT_EQ(forwarding_registry().size_for_testing(), 0u); });
  ASSERT_TRUE(WaitForMainRegistrySize(0u));
}

TEST_F(ForwardingMemoryConsumerRegistryTest,
       EachConsumerIsRegisteredSeparately) {
  AddConsumer("consumer");
  AddConsumer("consumer");
  AddConsumer("other_consumer");
  RunOnForwardingThread(
      [&]() { EXPECT_EQ(forwarding_registry().size_for_testing(), 3u); });
  ASSERT_TRUE(WaitForMainRegistrySize(3u));

  RunOnForwardingThread([&]() { consumers_.erase(consumers_.begin()); });
  RunOnForwardingThread(
      [&]() { EXPECT_EQ(forwarding_registry().size_for_testing(), 2u); });
  ASSERT_TRUE(WaitForMainRegistrySize(2u));
}

TEST_F(ForwardingMemoryConsumerRegistryTest, NotificationsAreForwarded) {
  AddConsumer("consumer");
  AddConsumer("consumer");
  ASSERT_TRUE(WaitForMainRegistrySize(2u));

  // The notifications are posted to the forwarding thread synchronously, so
  // they are handled before any task posted afterwards.
  main_registry_.NotifyUpdateMemoryLimit(base::MemoryLimit::FromPercent(50));
  RunOnForwardingThread([&]() {
    for (const auto& consumer : consumers_) {
      EXPECT_EQ(consumer->memory_limit(), base::MemoryLimit::FromPercent(50));
      EXPECT_EQ(consumer->update_memory_limit_count(), 1);
      EXPECT_EQ(consumer->release_memory_count(), 0);
    }
  });

  main_registry_.NotifyReleaseMemory();
  RunOnForwardingThread([&]() {
    for (const auto& consumer : consumers_) {
      EXPECT_EQ(consumer->update_memory_limit_count(), 1);
      EXPECT_EQ(consumer->release_memory_count(), 1);
    }
  });
}

TEST_F(ForwardingMemoryConsumerRegistryTest,
       InitialLimitIsReceivedAsynchronously) {
  main_registry_.NotifyUpdateMemoryLimit(base::MemoryLimit::FromPercent(50));

  // The consumer starts with the default limit...
  RunOnForwardingThread([&]() {
    consumers_.push_back(std::make_unique<TestMemoryConsumer>("consumer"));
    EXPECT_EQ(consumers_.back()->memory_limit(), base::MemoryLimit::Default());
    EXPECT_EQ(consumers_.back()->update_memory_limit_count(), 0);
  });

  // ... and learns about the current limit once it is registered with the main
  // registry.
  ASSERT_TRUE(WaitForMainRegistrySize(1u));
  RunOnForwardingThread([&]() {
    EXPECT_EQ(consumers_.back()->memory_limit(),
              base::MemoryLimit::FromPercent(50));
    EXPECT_EQ(consumers_.back()->update_memory_limit_count(), 1);
  });
}

TEST_F(ForwardingMemoryConsumerRegistryTest, UnregisterDuringNotification) {
  size_t index = AddConsumer("consumer");
  ASSERT_TRUE(WaitForMainRegistrySize(1u));

  RunOnForwardingThread(
      [&]() { consumers_[index]->UnregisterOnReleaseMemory(); });

  main_registry_.NotifyReleaseMemory();
  RunOnForwardingThread([&]() {
    EXPECT_EQ(consumers_[index]->release_memory_count(), 1);
    EXPECT_EQ(forwarding_registry().size_for_testing(), 0u);
  });
  ASSERT_TRUE(WaitForMainRegistrySize(0u));
}

TEST_F(ForwardingMemoryConsumerRegistryTest, DestroyRegistryBeforeConsumers) {
  RunOnForwardingThread([&]() {
    consumers_.push_back(std::make_unique<TestMemoryConsumer>(
        "consumer",
        base::MemoryConsumerRegistration::CheckUnregister::kDisabled));
  });
  ASSERT_TRUE(WaitForMainRegistrySize(1u));

  // The remaining consumers are unregistered, which also destroys their
  // asynchronous registrations.
  RunOnForwardingThread([&]() { forwarding_registry_.reset(); });
  ASSERT_TRUE(WaitForMainRegistrySize(0u));
}

}  // namespace content

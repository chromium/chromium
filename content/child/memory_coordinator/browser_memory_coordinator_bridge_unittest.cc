// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/child/memory_coordinator/browser_memory_coordinator_bridge.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/hash/hash.h"
#include "base/memory/raw_ref.h"
#include "base/memory_coordinator/mock_memory_consumer.h"
#include "base/memory_coordinator/traits.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "content/child/memory_coordinator/child_memory_coordinator.h"
#include "content/common/memory_coordinator/memory_consumer_registry.h"
#include "content/public/common/buildflags.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/memory_coordinator/predicate_memory_coordinator_policy.h"
#include "content/public/common/process_type.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"

namespace content {

namespace {

using ::testing::Mock;
using ::testing::Test;

class DummyChildMemoryConsumerRegistryHost
    : public mojom::ChildMemoryConsumerRegistryHost {
 public:
  explicit DummyChildMemoryConsumerRegistryHost(
      mojo::PendingReceiver<mojom::ChildMemoryConsumerRegistryHost> receiver)
      : receiver_(this, std::move(receiver)) {}

  // mojom::ChildMemoryConsumerRegistryHost:
  void BindCoordinator(
      mojo::PendingAssociatedRemote<mojom::ChildMemoryCoordinator> coordinator)
      override {
    coordinator_.Bind(std::move(coordinator));
  }

  void Register(std::vector<mojom::MemoryConsumerRegistrationPtr> registrations)
      override {
    ++register_count_;
    for (const auto& registration : registrations) {
      auto [_, inserted] = registered_ids_.insert(registration->consumer_id);
      CHECK(inserted);
    }
  }

  void Unregister(const uint32_t consumer_id) override {
    size_t removed = registered_ids_.erase(consumer_id);
    CHECK_EQ(removed, 1u);
  }

  mojom::ChildMemoryCoordinator* coordinator() { return coordinator_.get(); }

  bool IsCoordinatorBound() const { return coordinator_.is_bound(); }

  bool IsRegistered(const uint32_t consumer_id) const {
    return registered_ids_.find(consumer_id) != registered_ids_.end();
  }

  // Number of Register() calls received.
  int register_count() const { return register_count_; }

 private:
  mojo::Receiver<mojom::ChildMemoryConsumerRegistryHost> receiver_;

  mojo::AssociatedRemote<mojom::ChildMemoryCoordinator> coordinator_;
  absl::flat_hash_set<uint32_t> registered_ids_;
  int register_count_ = 0;
};

#if BUILDFLAG(ENABLE_MEMORY_COORDINATOR_INTERNALS)
// Expects every diagnostics report to be about a consumer that `registry_host`
// already knows, like the real browser-side host does.
class FakeMemoryCoordinatorDiagnosticsHost
    : public mojom::MemoryCoordinatorDiagnosticsHost {
 public:
  explicit FakeMemoryCoordinatorDiagnosticsHost(
      const DummyChildMemoryConsumerRegistryHost& registry_host)
      : registry_host_(registry_host) {}

  // Binds a new endpoint and passes its remote. Must be sent over the registry
  // host's pipe to be associated with it.
  mojo::PendingAssociatedRemote<mojom::MemoryCoordinatorDiagnosticsHost>
  BindNewEndpointAndPassRemote() {
    return receiver_.BindNewEndpointAndPassRemote();
  }

  // mojom::MemoryCoordinatorDiagnosticsHost:
  void OnMemoryLimitChanged(uint32_t consumer_id,
                            base::MemoryLimit memory_limit) override {
    EXPECT_TRUE(registry_host_->IsRegistered(consumer_id));
    reported_limits_.push_back(memory_limit);
  }

  const std::vector<base::MemoryLimit>& reported_limits() const {
    return reported_limits_;
  }

 private:
  const raw_ref<const DummyChildMemoryConsumerRegistryHost> registry_host_;
  mojo::AssociatedReceiver<mojom::MemoryCoordinatorDiagnosticsHost> receiver_{
      this};
  std::vector<base::MemoryLimit> reported_limits_;
};
#endif  // BUILDFLAG(ENABLE_MEMORY_COORDINATOR_INTERNALS)

constexpr base::MemoryConsumerTraits kTestTraits1(
    base::MemoryConsumerTraits::EstimatedMemoryUsage::kSmall,
    base::MemoryConsumerTraits::ReleaseMemoryDataAccess::kReads,
    base::MemoryConsumerTraits::InformationRetention::kLossless,
    base::MemoryConsumerTraits::ExecutionType::kSynchronous);

}  // namespace

class BrowserMemoryCoordinatorBridgeTest : public Test {
 protected:
  BrowserMemoryCoordinatorBridgeTest() { coordinator_.InitializePolicies(); }

  ChildMemoryCoordinator& coordinator() { return coordinator_; }
  MemoryConsumerRegistry& registry() { return coordinator_.registry(); }

  std::unique_ptr<DummyChildMemoryConsumerRegistryHost> CreateRegistryHost() {
    return std::make_unique<DummyChildMemoryConsumerRegistryHost>(
        ChildMemoryCoordinator::BindAndPassReceiver());
  }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_;
  ChildMemoryCoordinator coordinator_;
};

// Tests that a consumer is correctly registered with the browser process
// when added after the bind to the browser registry.
TEST_F(BrowserMemoryCoordinatorBridgeTest, BindBrowser_Initial) {
  auto registry_host = CreateRegistryHost();

  base::MockMemoryConsumer consumer;
  const std::string kConsumerName = "consumer";
  const uint32_t kConsumerId = base::PersistentHash(kConsumerName);

  // Add the consumer.
  registry().AddMemoryConsumer(kConsumerName, kTestTraits1, &consumer);
  ASSERT_EQ(registry().size(), 1u);

  // Wait for the Register call.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return registry_host->IsRegistered(kConsumerId); }));

  // Remove the consumer.
  registry().RemoveMemoryConsumer(kConsumerName, &consumer);
  ASSERT_EQ(registry().size(), 0u);

  // Wait for the Unregister call.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !registry_host->IsRegistered(kConsumerId); }));
}

// Tests that a consumer added before the bind to the browser registry is
// correctly registered upon binding.
TEST_F(BrowserMemoryCoordinatorBridgeTest,
       BindBrowser_AfterRegisteredConsumer) {
  base::MockMemoryConsumer consumer;
  const std::string kConsumerName = "consumer";
  const uint32_t kConsumerId = base::PersistentHash(kConsumerName);

  // Add the consumer.
  registry().AddMemoryConsumer(kConsumerName, kTestTraits1, &consumer);
  ASSERT_EQ(registry().size(), 1u);

  auto registry_host = CreateRegistryHost();

  // Wait for the Register call.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return registry_host->IsRegistered(kConsumerId); }));

  // Remove the consumer.
  registry().RemoveMemoryConsumer(kConsumerName, &consumer);
  ASSERT_EQ(registry().size(), 0u);

  // Wait for the Unregister call.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !registry_host->IsRegistered(kConsumerId); }));
}

// Tests that consumers that registered before the host connected are sent to
// the browser in a single batched Register() call.

TEST_F(BrowserMemoryCoordinatorBridgeTest, BindBrowser_BatchesEarlyConsumers) {
  base::MockMemoryConsumer consumer_a;
  base::MockMemoryConsumer consumer_b;
  base::MockMemoryConsumer consumer_c;
  const std::string kNameA = "consumer_a";
  const std::string kNameB = "consumer_b";
  const std::string kNameC = "consumer_c";

  // Register three consumers before the host connects to the browser.
  registry().AddMemoryConsumer(kNameA, kTestTraits1, &consumer_a);
  registry().AddMemoryConsumer(kNameB, kTestTraits1, &consumer_b);
  registry().AddMemoryConsumer(kNameC, kTestTraits1, &consumer_c);
  ASSERT_EQ(registry().size(), 3u);

  auto registry_host = CreateRegistryHost();

  // Wait until all three have reached the browser.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return registry_host->IsRegistered(base::PersistentHash(kNameA)) &&
           registry_host->IsRegistered(base::PersistentHash(kNameB)) &&
           registry_host->IsRegistered(base::PersistentHash(kNameC));
  }));

  // They arrived as a single batched Register().
  EXPECT_EQ(registry_host->register_count(), 1);

  // Cleanup.
  registry().RemoveMemoryConsumer(kNameA, &consumer_a);
  registry().RemoveMemoryConsumer(kNameB, &consumer_b);
  registry().RemoveMemoryConsumer(kNameC, &consumer_c);
}

// Tests that multiple consumers added while connected, within the same task,
// are coalesced into a single batched Register() call.
TEST_F(BrowserMemoryCoordinatorBridgeTest, CoalescesPostConnectBurst) {
  base::HistogramTester histograms;
  auto registry_host = CreateRegistryHost();

  base::MockMemoryConsumer consumer_a;
  base::MockMemoryConsumer consumer_b;
  base::MockMemoryConsumer consumer_c;
  const std::string kNameA = "consumer_a";
  const std::string kNameB = "consumer_b";
  const std::string kNameC = "consumer_c";

  // Add three consumers in one task, while already connected.
  registry().AddMemoryConsumer(kNameA, kTestTraits1, &consumer_a);
  registry().AddMemoryConsumer(kNameB, kTestTraits1, &consumer_b);
  registry().AddMemoryConsumer(kNameC, kTestTraits1, &consumer_c);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return registry_host->IsRegistered(base::PersistentHash(kNameA)) &&
           registry_host->IsRegistered(base::PersistentHash(kNameB)) &&
           registry_host->IsRegistered(base::PersistentHash(kNameC));
  }));

  // The burst coalesced into one Register() and the batch size (3) was
  // recorded.
  EXPECT_EQ(registry_host->register_count(), 1);

  histograms.ExpectUniqueSample("Memory.Coordinator.RegistrationBatchSize", 3,
                                1);

  // Cleanup.
  registry().RemoveMemoryConsumer(kNameA, &consumer_a);
  registry().RemoveMemoryConsumer(kNameB, &consumer_b);
  registry().RemoveMemoryConsumer(kNameC, &consumer_c);
}

// Tests that browser notifications are correctly routed through the bridge to
// the consumer.
TEST_F(BrowserMemoryCoordinatorBridgeTest, BrowserNotification) {
  auto registry_host = CreateRegistryHost();

  base::MockMemoryConsumer consumer;
  const std::string kConsumerName = "consumer";
  const uint32_t kConsumerId = base::PersistentHash(kConsumerName);

  // Add the consumer.
  registry().AddMemoryConsumer(kConsumerName, kTestTraits1, &consumer);

  // Wait for the Register call.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return registry_host->IsRegistered(kConsumerId); }));

  // Registry host notifies through the coordinator.
  base::test::TestFuture<void> release_memory_future;
  EXPECT_CALL(consumer, OnReleaseMemory()).WillOnce([&]() {
    release_memory_future.SetValue();
  });
  registry_host->coordinator()->UpdateConsumers(
      {{kConsumerId, base::MemoryLimit::Default(), true}});

  // Wait for the Mojo call to reach the child and trigger the consumer.
  EXPECT_TRUE(release_memory_future.Wait());

  // Cleanup.
  registry().RemoveMemoryConsumer(kConsumerName, &consumer);
}

// Tests that the browser can reclaim memory in the child process.
TEST_F(BrowserMemoryCoordinatorBridgeTest, ReclaimMemory) {
  auto registry_host = CreateRegistryHost();

  base::test::TestFuture<base::MemoryLimit> future;
  registry().SetReclaimMemoryCallback(
      base::MemoryConsumerTraits::MemoryType::kNativeHeap,
      future.GetRepeatingCallback());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return registry_host->IsCoordinatorBound(); }));

  constexpr base::MemoryLimit kLimit = base::MemoryLimit::FromPercent(20);
  registry_host->coordinator()->ReclaimMemory(
      base::MemoryConsumerTraits::MemoryType::kNativeHeap, kLimit);
  EXPECT_EQ(future.Get(), kLimit);
}

// Tests that setting an override limit from the browser bypasses any
// child-local policies without multiplying them, and that clearing the override
// restores the aggregate limit computed from child-local policies.
TEST_F(BrowserMemoryCoordinatorBridgeTest,
       TestingOverrideBypassesLocalPolicies) {
  auto registry_host = CreateRegistryHost();

  base::MockMemoryConsumer consumer;
  const std::string kConsumerName = "consumer";
  const uint32_t kConsumerId = base::PersistentHash(kConsumerName);

  // 1. Add consumer to the child registry.
  registry().AddMemoryConsumer(kConsumerName, kTestTraits1, &consumer);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return registry_host->IsRegistered(kConsumerId); }));

  // 2. Add a child-local policy requesting 50%.
  base::test::TestFuture<void> local_policy_future;
  EXPECT_CALL(consumer, OnUpdateMemoryLimit()).WillOnce([&]() {
    local_policy_future.SetValue();
  });
  PredicateMemoryCoordinatorPolicy local_policy(
      coordinator().policy_manager(),
      base::BindRepeating([](uint32_t, std::string_view,
                             base::MemoryConsumerTraits, ProcessType,
                             ChildProcessId) { return true; }));
  MemoryCoordinatorPolicyRegistration local_policy_reg(
      coordinator().policy_manager(), local_policy);
  local_policy.SetLimit(base::MemoryLimit::FromPercent(50),
                        /*release_memory=*/false);
  EXPECT_TRUE(local_policy_future.Wait());
  EXPECT_EQ(consumer.memory_limit(), base::MemoryLimit::FromPercent(50));

  // 3. Browser sets an override to 80%. It must bypass the local policy
  // (resulting in 80%, NOT 50% * 80% = 40%).
  base::test::TestFuture<void> override_future;
  EXPECT_CALL(consumer, OnUpdateMemoryLimit()).WillOnce([&]() {
    override_future.SetValue();
  });
  registry_host->coordinator()->SetOverrideLimit(
      kConsumerId, base::MemoryLimit::FromPercent(80));
  EXPECT_TRUE(override_future.Wait());
  EXPECT_EQ(consumer.memory_limit(), base::MemoryLimit::FromPercent(80));

  // 4. Browser clears override (passing browser policy limit 100%).
  // Child limit must revert to the local policy limit (50%).
  base::test::TestFuture<void> clear_override_future;
  EXPECT_CALL(consumer, OnUpdateMemoryLimit()).WillOnce([&]() {
    clear_override_future.SetValue();
  });
  registry_host->coordinator()->ClearOverrideLimit(
      kConsumerId, base::MemoryLimit::Default());
  EXPECT_TRUE(clear_override_future.Wait());
  EXPECT_EQ(consumer.memory_limit(), base::MemoryLimit::FromPercent(50));

  // Cleanup.
  registry().RemoveMemoryConsumer(kConsumerName, &consumer);
}

#if BUILDFLAG(ENABLE_MEMORY_COORDINATOR_INTERNALS)
// Tests that a diagnostics report about a consumer whose registration is still
// buffered doesn't reach the browser before that registration.
TEST_F(BrowserMemoryCoordinatorBridgeTest,
       DiagnosticsReportFollowsRegistration) {
  auto registry_host = CreateRegistryHost();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return registry_host->IsCoordinatorBound(); }));

  FakeMemoryCoordinatorDiagnosticsHost diagnostics_host(*registry_host);
  registry_host->coordinator()->EnableDiagnosticsReporting(
      diagnostics_host.BindNewEndpointAndPassRemote());

  // A child-local policy, added after the bridge, that limits every new
  // consumer group as soon as it is notified of it.
  PredicateMemoryCoordinatorPolicy local_policy(
      coordinator().policy_manager(),
      base::BindRepeating([](uint32_t, std::string_view,
                             base::MemoryConsumerTraits, ProcessType,
                             ChildProcessId) { return true; }));
  MemoryCoordinatorPolicyRegistration local_policy_reg(
      coordinator().policy_manager(), local_policy);
  local_policy.SetLimit(base::MemoryLimit::FromPercent(50),
                        /*release_memory=*/false);

  // Wait for the bridge to receive EnableDiagnosticsReporting().
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return coordinator().policy_manager().HasDiagnosticObservers();
  }));

  base::MockMemoryConsumer consumer;
  const std::string kConsumerName = "consumer";
  const uint32_t kConsumerId = base::PersistentHash(kConsumerName);
  registry().AddMemoryConsumer(kConsumerName, kTestTraits1, &consumer);

  // The report must arrive after the registration.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !diagnostics_host.reported_limits().empty(); }));
  EXPECT_TRUE(registry_host->IsRegistered(kConsumerId));
  EXPECT_THAT(diagnostics_host.reported_limits(),
              ::testing::ElementsAre(base::MemoryLimit::FromPercent(50)));

  // Cleanup.
  registry().RemoveMemoryConsumer(kConsumerName, &consumer);
}
#endif  // BUILDFLAG(ENABLE_MEMORY_COORDINATOR_INTERNALS)

}  // namespace content

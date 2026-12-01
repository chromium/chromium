// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/p2p/empty_network_manager.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/thread_pool.h"
#include "base/test/task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/rtc_base/network.h"

namespace blink {

namespace {

// Minimal stand-in for the IpcNetworkManager that EmptyNetworkManager wraps.
class FakeNetworkManager : public webrtc::NetworkManagerBase {
 public:
  void StartUpdating() override {}
  void StopUpdating() override {}
  std::vector<const webrtc::Network*> GetNetworks() const override {
    return {};
  }

  base::WeakPtr<FakeNetworkManager> AsWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<FakeNetworkManager> weak_factory_{this};
};

}  // namespace

class EmptyNetworkManagerTest : public testing::Test {
 protected:
  // The two-pointer constructor is private; this fixture is a friend.
  std::unique_ptr<EmptyNetworkManager> CreateEmptyNetworkManager() {
    return std::unique_ptr<EmptyNetworkManager>(new EmptyNetworkManager(
        &base_network_manager_, base_network_manager_.AsWeakPtr()));
  }

  base::test::TaskEnvironment task_environment_;
  FakeNetworkManager base_network_manager_;
};

// An EmptyNetworkManager that never started updating (e.g. owned by the port
// allocator of a PeerConnection that WebRTC failed to create) may be destroyed
// on a sequence other than the one the wrapped network manager lives on. It
// must not touch the wrapped manager or its WeakPtrs then.
TEST_F(EmptyNetworkManagerTest, DestroyedOnOtherSequenceWithoutStartUpdating) {
  // Bind the wrapped manager's WeakPtrs to this sequence, as happens for the
  // IpcNetworkManager on the WebRTC network thread.
  base::WeakPtr<FakeNetworkManager> weak_base_network_manager =
      base_network_manager_.AsWeakPtr();
  ASSERT_TRUE(weak_base_network_manager);

  std::unique_ptr<EmptyNetworkManager> empty_network_manager =
      CreateEmptyNetworkManager();

  base::RunLoop run_loop;
  base::ThreadPool::PostTaskAndReply(
      FROM_HERE,
      base::BindOnce(
          [](std::unique_ptr<EmptyNetworkManager> manager) { manager.reset(); },
          std::move(empty_network_manager)),
      run_loop.QuitClosure());
  run_loop.Run();
}

// Once an EmptyNetworkManager is destroyed, later notifications should not
// reach the destroyed instance. StopUpdating() is deliberately not called:
// unsubscribing must not depend on it.
TEST_F(EmptyNetworkManagerTest, NoNotificationAfterDestruction) {
  std::unique_ptr<EmptyNetworkManager> empty_network_manager =
      CreateEmptyNetworkManager();
  int networks_changed_count = 0;
  empty_network_manager->SubscribeNetworksChanged(
      this, [&networks_changed_count] { ++networks_changed_count; });

  empty_network_manager->StartUpdating();
  base_network_manager_.NotifyNetworksChanged();
  EXPECT_EQ(networks_changed_count, 1);

  empty_network_manager.reset();
  // Must not call into the destroyed EmptyNetworkManager.
  base_network_manager_.NotifyNetworksChanged();
  EXPECT_EQ(networks_changed_count, 1);
}

}  // namespace blink

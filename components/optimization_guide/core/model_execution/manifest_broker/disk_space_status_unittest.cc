// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/disk_space_status.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {
namespace {

class FakeManifestMonitorDelegate : public ManifestMonitorDelegate {
 public:
  base::CallbackListSubscription ListenForManifestReady(
      ReadyCallback on_ready) override {
    return base::CallbackListSubscription();
  }

  void GetFreeDiskSpace(base::OnceCallback<void(std::optional<base::ByteSize>)>
                            callback) const override {
    pending_callbacks_.push_back(std::move(callback));
  }

  void GetStagingFreeDiskSpace(
      base::OnceCallback<void(std::optional<base::ByteSize>)> callback)
      const override {
    std::move(callback).Run(std::nullopt);
  }

  size_t pending_count() const { return pending_callbacks_.size(); }

  void ResolveNext(std::optional<base::ByteSize> free_space) {
    ASSERT_FALSE(pending_callbacks_.empty());
    auto callback = std::move(pending_callbacks_.front());
    pending_callbacks_.erase(pending_callbacks_.begin());
    std::move(callback).Run(free_space);
  }

 private:
  mutable std::vector<base::OnceCallback<void(std::optional<base::ByteSize>)>>
      pending_callbacks_;
};

TEST(DiskSpaceStatusTest, EvaluatesDeduplicatesAndExpiresAfterTtl) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  FakeManifestMonitorDelegate delegate;
  std::vector<std::string> events;

  DiskSpaceStatus status(delegate, base::BindLambdaForTesting([&]() {
                           events.push_back("refreshed");
                         }));

  EXPECT_FALSE(status.IsFresh());
  EXPECT_FALSE(status.IsEvaluationPending());
  EXPECT_FALSE(status.IsSufficientForOnDemandInstall());
  EXPECT_EQ(status.free_space(), std::nullopt);
  {
    DiskSpaceStatus::Snapshot snapshot = status.GetSnapshot();
    EXPECT_FALSE(snapshot.is_fresh);
    EXPECT_EQ(snapshot.free_space, std::nullopt);
    EXPECT_FALSE(
        snapshot.HasAtLeast(kDiskSpaceRequiredForOnDeviceModelInstall));
  }

  status.EnsureEvaluated(
      base::BindLambdaForTesting([&]() { events.push_back("cb1"); }));
  EXPECT_TRUE(status.IsEvaluationPending());
  status.EnsureEvaluated(
      base::BindLambdaForTesting([&]() { events.push_back("cb2"); }));
  // Concurrent EnsureEvaluated() calls are deduplicated into one delegate call.
  EXPECT_EQ(delegate.pending_count(), 1u);
  EXPECT_TRUE(events.empty());

  delegate.ResolveNext(base::GiB(25));
  EXPECT_TRUE(status.IsFresh());
  EXPECT_FALSE(status.IsEvaluationPending());
  EXPECT_TRUE(status.IsSufficientForOnDemandInstall());
  EXPECT_EQ(status.free_space(), base::GiB(25));
  {
    DiskSpaceStatus::Snapshot snapshot = status.GetSnapshot();
    EXPECT_TRUE(snapshot.is_fresh);
    EXPECT_EQ(snapshot.free_space, base::GiB(25));
    EXPECT_TRUE(snapshot.HasAtLeast(kDiskSpaceRequiredForOnDeviceModelInstall));
    EXPECT_TRUE(snapshot.HasAtLeast(base::GiB(25)));
    EXPECT_FALSE(snapshot.HasAtLeast(base::GiB(25) + base::ByteSize(1)));
  }
  EXPECT_EQ(events, (std::vector<std::string>{"refreshed", "cb1", "cb2"}));

  // While fresh (< 10s), EnsureEvaluated() runs immediately without querying
  // the delegate.
  events.clear();
  base::test::TestFuture<void> immediate_future;
  status.EnsureEvaluated(immediate_future.GetCallback());
  EXPECT_TRUE(immediate_future.IsReady());
  EXPECT_EQ(delegate.pending_count(), 0u);

  // After the 10s freshness TTL expires, EnsureEvaluated() queries again; even
  // a `std::nullopt` result is treated as fresh for the next 10s window.
  task_environment.FastForwardBy(base::Seconds(11));
  EXPECT_FALSE(status.IsFresh());
  {
    DiskSpaceStatus::Snapshot snapshot = status.GetSnapshot();
    EXPECT_FALSE(snapshot.is_fresh);
    EXPECT_EQ(snapshot.free_space, base::GiB(25));
    EXPECT_TRUE(snapshot.HasAtLeast(kDiskSpaceRequiredForOnDeviceModelInstall));
  }

  base::test::TestFuture<void> nullopt_future;
  status.EnsureEvaluated(nullopt_future.GetCallback());
  EXPECT_EQ(delegate.pending_count(), 1u);
  delegate.ResolveNext(std::nullopt);
  EXPECT_TRUE(nullopt_future.IsReady());
  EXPECT_TRUE(status.IsFresh());
  EXPECT_FALSE(status.IsSufficientForOnDemandInstall());
  EXPECT_EQ(status.free_space(), std::nullopt);
  {
    DiskSpaceStatus::Snapshot snapshot = status.GetSnapshot();
    EXPECT_TRUE(snapshot.is_fresh);
    EXPECT_EQ(snapshot.free_space, std::nullopt);
    EXPECT_FALSE(snapshot.HasAtLeast(base::ByteSize(0)));
  }
}

TEST(DiskSpaceStatusTest, CachesBuildDiskSpaceCheckDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kOnDeviceModelCachesDiskSpaceCheck);

  EXPECT_FALSE(
      IsFreeDiskSpaceTooLowForOnDeviceModelCachesBuild(base::ByteSize(0)));
}

TEST(DiskSpaceStatusTest, CachesBuildDiskSpaceCheckCustomParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kOnDeviceModelCachesDiskSpaceCheck,
      {{"free_space_mb_required_to_build_caches", "2048"}});

  EXPECT_TRUE(
      IsFreeDiskSpaceTooLowForOnDeviceModelCachesBuild(base::MiB(2048)));
  EXPECT_FALSE(IsFreeDiskSpaceTooLowForOnDeviceModelCachesBuild(
      base::MiB(2048) + base::ByteSize(1)));
}

TEST(DiskSpaceStatusTest, SnapshotEquality) {
  constexpr DiskSpaceStatus::Snapshot a{.is_fresh = true,
                                        .free_space = base::GiB(20)};
  constexpr DiskSpaceStatus::Snapshot b{.is_fresh = true,
                                        .free_space = base::GiB(20)};
  constexpr DiskSpaceStatus::Snapshot c{.is_fresh = false,
                                        .free_space = base::GiB(20)};
  constexpr DiskSpaceStatus::Snapshot d{.is_fresh = true,
                                        .free_space = base::GiB(10)};
  constexpr DiskSpaceStatus::Snapshot e{.is_fresh = true,
                                        .free_space = std::nullopt};
  EXPECT_EQ(a, b);
  EXPECT_NE(a, c);
  EXPECT_NE(a, d);
  EXPECT_NE(a, e);
}

TEST(DiskSpaceStatusDeathTest, SynchronousDelegateCrashes) {
  class SyncDelegate : public ManifestMonitorDelegate {
   public:
    base::CallbackListSubscription ListenForManifestReady(
        ReadyCallback on_ready) override {
      return base::CallbackListSubscription();
    }
    void GetFreeDiskSpace(
        base::OnceCallback<void(std::optional<base::ByteSize>)> callback)
        const override {
      std::move(callback).Run(base::GiB(25));
    }
    void GetStagingFreeDiskSpace(
        base::OnceCallback<void(std::optional<base::ByteSize>)> callback)
        const override {
      std::move(callback).Run(std::nullopt);
    }
  };

  base::test::TaskEnvironment task_environment;
  SyncDelegate delegate;
  DiskSpaceStatus status(delegate);
  EXPECT_CHECK_DEATH(status.EnsureEvaluated());
}

}  // namespace
}  // namespace optimization_guide

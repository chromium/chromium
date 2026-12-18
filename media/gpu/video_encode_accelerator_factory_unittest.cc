// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/video_encode_accelerator_factory.h"

#include <atomic>
#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/synchronization/waitable_event.h"
#include "base/threading/simple_thread.h"
#include "media/base/video_codecs.h"
#include "media/base/video_frame.h"
#include "media/video/mock_video_encode_accelerator.h"
#include "media/video/video_encode_accelerator.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {
namespace {

using ::testing::NiceMock;

VideoEncodeAccelerator::SupportedProfiles MakeProfiles(
    VideoCodecProfile profile) {
  VideoEncodeAccelerator::SupportedProfile supported_profile;
  supported_profile.profile = profile;
  return {supported_profile};
}

class FakeVideoEncodeAcceleratorFactory : public VideoEncodeAcceleratorFactory {
 public:
  FakeVideoEncodeAcceleratorFactory() = default;
  ~FakeVideoEncodeAcceleratorFactory() override = default;

  void set_profiles(
      std::optional<VideoEncodeAccelerator::SupportedProfiles> profiles) {
    profiles_ = std::move(profiles);
  }
  void set_return_encoder(bool return_encoder) {
    return_encoder_ = return_encoder;
  }
  int compute_count() const { return compute_count_; }
  int create_count() const { return create_count_; }

 protected:
  // VideoEncodeAcceleratorFactory implementation.
  std::optional<VideoEncodeAccelerator::SupportedProfiles>
  ComputeSupportedProfiles() const override {
    ++compute_count_;
    return profiles_;
  }

  std::unique_ptr<VideoEncodeAccelerator> CreateVEAInternal(
      gpu::Scheduler* gpu_scheduler) const override {
    ++create_count_;
    if (!return_encoder_) {
      return nullptr;
    }
    return base::WrapUnique<VideoEncodeAccelerator>(
        new NiceMock<MockVideoEncodeAccelerator>());
  }

 private:
  std::optional<VideoEncodeAccelerator::SupportedProfiles> profiles_;
  bool return_encoder_ = false;
  mutable int compute_count_ = 0;
  mutable int create_count_ = 0;
};

TEST(VideoEncodeAcceleratorFactoryTest, CachesNonEmptyProfiles) {
  FakeVideoEncodeAcceleratorFactory factory;
  factory.set_profiles(MakeProfiles(H264PROFILE_BASELINE));

  ASSERT_EQ(factory.GetSupportedProfiles().size(), 1u);
  EXPECT_EQ(factory.compute_count(), 1);

  // Later changes in the platform state are not observed once cached.
  factory.set_profiles(MakeProfiles(VP9PROFILE_PROFILE0));
  const auto profiles = factory.GetSupportedProfiles();
  ASSERT_EQ(profiles.size(), 1u);
  EXPECT_EQ(profiles[0].profile, H264PROFILE_BASELINE);
  EXPECT_EQ(factory.compute_count(), 1);
}

TEST(VideoEncodeAcceleratorFactoryTest, CachesEmptyProfiles) {
  FakeVideoEncodeAcceleratorFactory factory;
  factory.set_profiles(VideoEncodeAccelerator::SupportedProfiles{});

  EXPECT_TRUE(factory.GetSupportedProfiles().empty());
  EXPECT_TRUE(factory.GetSupportedProfiles().empty());
  EXPECT_EQ(factory.compute_count(), 1);

  // Even an empty result is cached once ComputeSupportedProfiles() returns an
  // engaged value rather than std::nullopt.
  factory.set_profiles(MakeProfiles(H264PROFILE_BASELINE));
  EXPECT_TRUE(factory.GetSupportedProfiles().empty());
  EXPECT_EQ(factory.compute_count(), 1);
}

TEST(VideoEncodeAcceleratorFactoryTest, DoesNotCacheNullopt) {
  FakeVideoEncodeAcceleratorFactory factory;

  EXPECT_TRUE(factory.GetSupportedProfiles().empty());
  EXPECT_TRUE(factory.GetSupportedProfiles().empty());
  EXPECT_EQ(factory.compute_count(), 2);

  // Profiles that only appear later (after transient std::nullopt results, e.g.
  // because a device showed up) are picked up and then cached.
  factory.set_profiles(MakeProfiles(H264PROFILE_BASELINE));
  EXPECT_EQ(factory.GetSupportedProfiles().size(), 1u);
  EXPECT_EQ(factory.GetSupportedProfiles().size(), 1u);
  EXPECT_EQ(factory.compute_count(), 3);
}

TEST(VideoEncodeAcceleratorFactoryTest, CreateVEADelegatesToSubclass) {
  FakeVideoEncodeAcceleratorFactory factory;
  EXPECT_FALSE(factory.CreateVEA(/*gpu_scheduler=*/nullptr));
  EXPECT_EQ(factory.create_count(), 1);

  factory.set_return_encoder(true);
  EXPECT_TRUE(factory.CreateVEA(/*gpu_scheduler=*/nullptr));
  EXPECT_EQ(factory.create_count(), 2);
}

class ConcurrentVideoEncodeAcceleratorFactory
    : public VideoEncodeAcceleratorFactory {
 public:
  ConcurrentVideoEncodeAcceleratorFactory(
      base::WaitableEvent* slow_probe_started,
      base::WaitableEvent* release_slow_probe)
      : slow_probe_started_(slow_probe_started),
        release_slow_probe_(release_slow_probe) {}
  ~ConcurrentVideoEncodeAcceleratorFactory() override = default;

  int compute_count() const {
    return compute_count_.load(std::memory_order_acquire);
  }

 protected:
  // VideoEncodeAcceleratorFactory implementation.
  std::optional<VideoEncodeAccelerator::SupportedProfiles>
  ComputeSupportedProfiles() const override {
    if (compute_count_.fetch_add(1, std::memory_order_acq_rel) == 0) {
      slow_probe_started_->Signal();
      release_slow_probe_->Wait();
      return MakeProfiles(H264PROFILE_BASELINE);
    }
    return MakeProfiles(VP9PROFILE_PROFILE0);
  }

  std::unique_ptr<VideoEncodeAccelerator> CreateVEAInternal(
      gpu::Scheduler* gpu_scheduler) const override {
    return nullptr;
  }

 private:
  const raw_ptr<base::WaitableEvent> slow_probe_started_;
  const raw_ptr<base::WaitableEvent> release_slow_probe_;
  mutable std::atomic<int> compute_count_{0};
};

class ProbeThreadDelegate : public base::DelegateSimpleThread::Delegate {
 public:
  explicit ProbeThreadDelegate(const VideoEncodeAcceleratorFactory& factory)
      : factory_(factory) {}

  void Run() override { profiles_ = factory_->GetSupportedProfiles(); }

  const VideoEncodeAccelerator::SupportedProfiles& profiles() const {
    return profiles_;
  }

 private:
  const raw_ref<const VideoEncodeAcceleratorFactory> factory_;
  VideoEncodeAccelerator::SupportedProfiles profiles_;
};

TEST(VideoEncodeAcceleratorFactoryTest,
     ComputesSupportedProfilesOutsideLockAndPublishesFirstResult) {
  base::WaitableEvent slow_probe_started;
  base::WaitableEvent release_slow_probe;
  ConcurrentVideoEncodeAcceleratorFactory factory(&slow_probe_started,
                                                  &release_slow_probe);

  ProbeThreadDelegate delegate(factory);
  base::DelegateSimpleThread thread(&delegate, "SlowProbeThread");
  thread.Start();
  base::ScopedClosureRunner release_and_join(base::BindOnce(
      [](base::WaitableEvent* event, base::DelegateSimpleThread* worker) {
        event->Signal();
        worker->Join();
      },
      &release_slow_probe, &thread));

  // Wait until Thread 1 is blocked inside ComputeSupportedProfiles().
  slow_probe_started.Wait();

  // Calling GetSupportedProfiles() on the main thread must not block on Thread
  // 1's slow probe; it computes and publishes {VP9PROFILE_PROFILE0}.
  const auto main_profiles = factory.GetSupportedProfiles();
  ASSERT_EQ(main_profiles.size(), 1u);
  EXPECT_EQ(main_profiles[0].profile, VP9PROFILE_PROFILE0);
  EXPECT_EQ(factory.compute_count(), 2);

  // Subsequent calls hit the cache while Thread 1 is still blocked.
  const auto cached_profiles = factory.GetSupportedProfiles();
  ASSERT_EQ(cached_profiles.size(), 1u);
  EXPECT_EQ(cached_profiles[0].profile, VP9PROFILE_PROFILE0);
  EXPECT_EQ(factory.compute_count(), 2);

  // Unblock Thread 1: it must return the already-published profiles without
  // overwriting the cache.
  release_and_join.RunAndReset();

  ASSERT_EQ(delegate.profiles().size(), 1u);
  EXPECT_EQ(delegate.profiles()[0].profile, VP9PROFILE_PROFILE0);
  EXPECT_EQ(factory.compute_count(), 2);
}

}  // namespace
}  // namespace media

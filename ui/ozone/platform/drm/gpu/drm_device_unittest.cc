// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/drm/gpu/drm_device.h"

#include <drm.h>
#include <unistd.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/message_loop/message_pump_type.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/linux/test/mock_gbm_device.h"
#include "ui/ozone/platform/drm/gpu/fake_drm_device.h"

namespace ui {

namespace {

// Reports whether it was destroyed on `drm_task_runner`'s thread.
class DestructionTrackingDrmDevice : public FakeDrmDevice {
 public:
  DestructionTrackingDrmDevice(
      base::ScopedFD fd,
      scoped_refptr<base::SingleThreadTaskRunner> drm_task_runner,
      std::optional<bool>* destroyed_on_drm_thread)
      : FakeDrmDevice(base::FilePath("/test/dri/card1"),
                      std::move(fd),
                      std::make_unique<MockGbmDevice>(),
                      /*is_primary_device=*/false),
        drm_task_runner_(std::move(drm_task_runner)),
        destroyed_on_drm_thread_(destroyed_on_drm_thread) {}

  using DrmDevice::RegisterPageFlipCallbackForTesting;

 private:
  ~DestructionTrackingDrmDevice() override {
    *destroyed_on_drm_thread_ = drm_task_runner_->RunsTasksInCurrentSequence();
  }

  const scoped_refptr<base::SingleThreadTaskRunner> drm_task_runner_;
  const raw_ptr<std::optional<bool>> destroyed_on_drm_thread_;
};

drm_event_vblank MakeFlipCompleteEvent(uint64_t id) {
  drm_event_vblank event = {};
  event.base.type = DRM_EVENT_FLIP_COMPLETE;
  event.base.length = sizeof(event);
  event.user_data = id;
  return event;
}

}  // namespace

class DrmDeviceTest : public testing::Test {
 protected:
  void SetUp() override {
    base::Thread::Options thread_options;
    thread_options.message_pump_type = base::MessagePumpType::IO;
    ASSERT_TRUE(drm_thread_.StartWithOptions(std::move(thread_options)));

    int fds[2] = {-1, -1};
    ASSERT_EQ(0, pipe(fds));
    drm_read_fd_.reset(fds[0]);
    drm_write_fd_.reset(fds[1]);
  }

  void TearDown() override { drm_thread_.Stop(); }

  scoped_refptr<DestructionTrackingDrmDevice>
  CreateDeviceWithWatcherOnDrmThread() {
    scoped_refptr<DestructionTrackingDrmDevice> device;
    base::WaitableEvent event;
    drm_thread_.task_runner()->PostTask(
        FROM_HERE,
        base::BindLambdaForTesting([&, fd = std::move(drm_read_fd_)]() mutable {
          device = base::MakeRefCounted<DestructionTrackingDrmDevice>(
              std::move(fd), drm_thread_.task_runner(),
              &destroyed_on_drm_thread_);
          device->ResetStateWithDefaultObjects(/*crtc_count=*/1,
                                               /*planes_per_crtc=*/1);
          device->InitializeState(/*use_atomic=*/true);
          device->StartPageFlipWatcherForTesting();
          event.Signal();
        }));
    event.Wait();
    return device;
  }

  // Registers `callback` on the DRM thread and returns its page flip id.
  uint64_t RegisterPageFlip(DestructionTrackingDrmDevice& device,
                            DrmDevice::PageFlipCallback callback) {
    uint64_t id = 0;
    drm_thread_.task_runner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          id = device.RegisterPageFlipCallbackForTesting(/*pending_calls=*/1,
                                                         std::move(callback));
        }));
    drm_thread_.FlushForTesting();
    return id;
  }

  // Waits until the DRM thread has handled pending events on `drm_read_fd_`.
  void FlushFdEvents() {
    // This task may run before the message pump polls the fd.
    drm_thread_.FlushForTesting();
    // The pump polls the fd between tasks, so the events have been handled by
    // the time this second task runs.
    drm_thread_.FlushForTesting();
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  base::Thread drm_thread_{"TestDrmThread"};
  base::ScopedFD drm_read_fd_;
  // Kept open so that `drm_read_fd_` doesn't see EPOLLHUP / EOF, which would
  // make the page flip watcher unregister itself.
  base::ScopedFD drm_write_fd_;
  std::optional<bool> destroyed_on_drm_thread_;
};

// The last reference can be dropped off the DRM thread (e.g. by a
// DrmFramebuffer on the GPU main thread).
TEST_F(DrmDeviceTest, LastRefDroppedOffThread) {
  scoped_refptr<DestructionTrackingDrmDevice> device =
      CreateDeviceWithWatcherOnDrmThread();
  ASSERT_TRUE(device->HasOneRef());

  // Block the DRM thread so that the deletion can only be posted, not run.
  base::WaitableEvent drm_thread_blocked;
  base::WaitableEvent unblock_drm_thread;
  drm_thread_.task_runner()->PostTask(FROM_HERE,
                                      base::BindLambdaForTesting([&]() {
                                        drm_thread_blocked.Signal();
                                        unblock_drm_thread.Wait();
                                      }));
  drm_thread_blocked.Wait();

  device.reset();
  EXPECT_FALSE(destroyed_on_drm_thread_.has_value());

  unblock_drm_thread.Signal();
  drm_thread_.FlushForTesting();

  EXPECT_EQ(destroyed_on_drm_thread_, true);
}

TEST_F(DrmDeviceTest, LastRefDroppedOnDrmThread) {
  scoped_refptr<DestructionTrackingDrmDevice> device =
      CreateDeviceWithWatcherOnDrmThread();
  ASSERT_TRUE(device->HasOneRef());

  drm_thread_.task_runner()->PostTask(
      FROM_HERE,
      base::BindLambdaForTesting([&, device = std::move(device)]() mutable {
        device.reset();
        // Destroyed synchronously, not via a posted task.
        EXPECT_EQ(destroyed_on_drm_thread_, true);
      }));
  drm_thread_.FlushForTesting();

  EXPECT_EQ(destroyed_on_drm_thread_, true);
}

// A page flip callback can hold the last reference to the device. Other events
// from the same read must still be handled safely.
TEST_F(DrmDeviceTest, PageFlipCallbackDropsLastRef) {
  scoped_refptr<DestructionTrackingDrmDevice> device =
      CreateDeviceWithWatcherOnDrmThread();
  bool second_callback_ran = false;
  const uint64_t first_id =
      RegisterPageFlip(*device, base::DoNothingWithBoundArgs(device));
  const uint64_t second_id = RegisterPageFlip(
      *device, base::BindLambdaForTesting([&](unsigned int, base::TimeTicks) {
        second_callback_ran = true;
      }));
  device.reset();
  ASSERT_FALSE(destroyed_on_drm_thread_.has_value());

  // Use a single write so that both events are read together.
  const std::array<drm_event_vblank, 2> events = {
      MakeFlipCompleteEvent(first_id), MakeFlipCompleteEvent(second_id)};
  ASSERT_TRUE(base::WriteFileDescriptor(drm_write_fd_.get(),
                                        base::as_byte_span(events)));
  FlushFdEvents();

  EXPECT_TRUE(second_callback_ran);
  EXPECT_EQ(destroyed_on_drm_thread_, true);
}

// Pending callbacks are dropped without running when the fd hits EOF.
TEST_F(DrmDeviceTest, EofReleasesPendingPageFlipCallback) {
  scoped_refptr<DestructionTrackingDrmDevice> device =
      CreateDeviceWithWatcherOnDrmThread();
  RegisterPageFlip(
      *device, base::BindLambdaForTesting(
                   [device](unsigned int, base::TimeTicks) { ADD_FAILURE(); }));
  device.reset();
  ASSERT_FALSE(destroyed_on_drm_thread_.has_value());

  drm_write_fd_.reset();
  FlushFdEvents();

  EXPECT_EQ(destroyed_on_drm_thread_, true);
}

}  // namespace ui

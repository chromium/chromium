// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/synthetic_video_capturer.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/test_timeouts.h"
#include "base/threading/platform_thread.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_region.h"
#include "third_party/webrtc/modules/desktop_capture/shared_desktop_frame.h"

namespace remoting::test {

namespace {

constexpr int kWidth = 16;
constexpr int kHeight = 16;

struct CapturedEvent {
  webrtc::DesktopCapturer::Result result;
  std::unique_ptr<webrtc::DesktopFrame> frame;
};

class FakeCaptureCallback : public webrtc::DesktopCapturer::Callback {
 public:
  void OnCaptureResult(webrtc::DesktopCapturer::Result result,
                       std::unique_ptr<webrtc::DesktopFrame> frame) override {
    events.push_back(CapturedEvent{result, std::move(frame)});
  }

  std::vector<CapturedEvent> events;
};

std::vector<std::unique_ptr<webrtc::SharedDesktopFrame>> MakeTaggedFrames(
    size_t count) {
  std::vector<std::unique_ptr<webrtc::SharedDesktopFrame>> frames;
  frames.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    auto frame = std::make_unique<webrtc::BasicDesktopFrame>(
        webrtc::DesktopSize(kWidth, kHeight));
    *frame->GetFrameDataAtPos({0, 0}) = static_cast<uint8_t>(i + 1);
    // Give every frame a distinct non-zero capture_time_ms and small partial
    // updated_region so tests catch missing zeroing or full-rect overrides.
    frame->set_capture_time_ms(static_cast<int64_t>(100 + i));
    frame->mutable_updated_region()->SetRect(
        webrtc::DesktopRect::MakeXYWH(static_cast<int>(i), 0, 2, 2));
    frames.push_back(webrtc::SharedDesktopFrame::Wrap(std::move(frame)));
  }
  return frames;
}

class SyntheticDesktopCapturerSequenceTest
    : public ::testing::TestWithParam<size_t> {};

TEST_P(SyntheticDesktopCapturerSequenceTest,
       ReplaysWarmupThenExactSequenceAndNotifiesOnceAfterFinalFrame) {
  const size_t frame_count = GetParam();
  std::vector<std::unique_ptr<webrtc::SharedDesktopFrame>> frames =
      MakeTaggedFrames(frame_count);
  auto controller = base::MakeRefCounted<SyntheticCaptureController>(frames);
  SyntheticDesktopCapturer capturer(controller);
  FakeCaptureCallback callback;
  capturer.Start(&callback);

  // Two warm-up captures replay frames[0] with full-frame updated_region.
  capturer.CaptureFrame();
  capturer.CaptureFrame();
  ASSERT_EQ(callback.events.size(), 2u);
  const webrtc::DesktopRect full_rect =
      webrtc::DesktopRect::MakeWH(kWidth, kHeight);
  for (size_t i = 0; i < 2; ++i) {
    ASSERT_EQ(callback.events[i].result,
              webrtc::DesktopCapturer::Result::SUCCESS);
    ASSERT_NE(callback.events[i].frame, nullptr);
    EXPECT_EQ(*callback.events[i].frame->GetFrameDataAtPos({0, 0}), 1u);
    EXPECT_TRUE(callback.events[i].frame->updated_region().Equals(
        webrtc::DesktopRegion(full_rect)));
    EXPECT_EQ(callback.events[i].frame->capture_time_ms(), 0);
  }

  // Begin timed sequence; stop_and_drain must fire exactly once AFTER the
  // final frame has been delivered to `callback`.
  int drain_calls = 0;
  size_t events_seen_at_drain = 0;
  base::TimeDelta observed_delay;
  controller->BeginTimedSequence(base::BindOnce(
      [](int* calls, size_t* events_at_drain, base::TimeDelta* delay_out,
         const FakeCaptureCallback* cb, base::TimeDelta delay) {
        ++(*calls);
        *events_at_drain = cb->events.size();
        *delay_out = delay;
      },
      &drain_calls, &events_seen_at_drain, &observed_delay, &callback));

  for (size_t i = 0; i < frame_count; ++i) {
    EXPECT_EQ(drain_calls, 0);
    capturer.CaptureFrame();
    const CapturedEvent& ev = callback.events.back();
    ASSERT_EQ(ev.result, webrtc::DesktopCapturer::Result::SUCCESS);
    ASSERT_NE(ev.frame, nullptr);
    EXPECT_EQ(*ev.frame->GetFrameDataAtPos({0, 0}),
              static_cast<uint8_t>(i + 1));
    EXPECT_EQ(ev.frame->capture_time_ms(), 0);
    if (i == 0) {
      EXPECT_TRUE(
          ev.frame->updated_region().Equals(webrtc::DesktopRegion(full_rect)));
    } else {
      EXPECT_TRUE(ev.frame->updated_region().Equals(webrtc::DesktopRegion(
          webrtc::DesktopRect::MakeXYWH(static_cast<int>(i), 0, 2, 2))));
    }
  }

  EXPECT_EQ(drain_calls, 1);
  EXPECT_EQ(events_seen_at_drain, 2u + frame_count);
  EXPECT_EQ(observed_delay,
            SyntheticCaptureController::kDefaultPostSequenceDrainDelay);

  // Subsequent captures return ERROR_TEMPORARY / nullptr and do not re-trigger.
  capturer.CaptureFrame();
  capturer.CaptureFrame();
  EXPECT_EQ(drain_calls, 1);
  ASSERT_EQ(callback.events.size(), 2u + frame_count + 2u);
  for (size_t i = 2u + frame_count; i < callback.events.size(); ++i) {
    EXPECT_EQ(callback.events[i].result,
              webrtc::DesktopCapturer::Result::ERROR_TEMPORARY);
    EXPECT_EQ(callback.events[i].frame, nullptr);
  }

  // Underlying source frames must remain unmodified for reuse across runs.
  for (size_t i = 0; i < frame_count; ++i) {
    EXPECT_TRUE(frames[i]->updated_region().Equals(webrtc::DesktopRegion(
        webrtc::DesktopRect::MakeXYWH(static_cast<int>(i), 0, 2, 2))));
  }
}

INSTANTIATE_TEST_SUITE_P(SequenceLengths,
                         SyntheticDesktopCapturerSequenceTest,
                         ::testing::Values(size_t{1}, size_t{2}, size_t{5}));

TEST(SyntheticDesktopCapturerTest, RespectsCustomDrainDelayAndPreStartNoOp) {
  std::vector<std::unique_ptr<webrtc::SharedDesktopFrame>> frames =
      MakeTaggedFrames(1);
  constexpr base::TimeDelta kCustomDelay = base::Milliseconds(7);
  auto controller =
      base::MakeRefCounted<SyntheticCaptureController>(frames, kCustomDelay);
  SyntheticDesktopCapturer capturer(controller);

  // CaptureFrame() before Start() must safely no-op.
  capturer.CaptureFrame();

  FakeCaptureCallback callback;
  capturer.Start(&callback);
  capturer.CaptureFrame();
  ASSERT_EQ(callback.events.size(), 1u);
  EXPECT_EQ(callback.events[0].result,
            webrtc::DesktopCapturer::Result::SUCCESS);

  base::TimeDelta observed_delay;
  controller->BeginTimedSequence(base::BindOnce(
      [](base::TimeDelta* out, base::TimeDelta delay) { *out = delay; },
      &observed_delay));
  capturer.CaptureFrame();
  EXPECT_EQ(observed_delay, kCustomDelay);
}

TEST(SyntheticDesktopCapturerTest, EmptyFramesReturnsTemporaryErrorAndDrains) {
  std::vector<std::unique_ptr<webrtc::SharedDesktopFrame>> empty_frames;
  auto controller =
      base::MakeRefCounted<SyntheticCaptureController>(empty_frames);
  SyntheticDesktopCapturer capturer(controller);
  FakeCaptureCallback callback;
  capturer.Start(&callback);

  // Warm-up on empty frames returns ERROR_TEMPORARY safely.
  capturer.CaptureFrame();
  ASSERT_EQ(callback.events.size(), 1u);
  EXPECT_EQ(callback.events[0].result,
            webrtc::DesktopCapturer::Result::ERROR_TEMPORARY);
  EXPECT_EQ(callback.events[0].frame, nullptr);

  int drain_calls = 0;
  size_t events_at_drain = 0;
  controller->BeginTimedSequence(base::BindOnce(
      [](int* calls, size_t* seen, const FakeCaptureCallback* cb,
         base::TimeDelta) {
        ++(*calls);
        *seen = cb->events.size();
      },
      &drain_calls, &events_at_drain, &callback));
  capturer.CaptureFrame();
  EXPECT_EQ(drain_calls, 1);
  EXPECT_EQ(events_at_drain, 2u);
  ASSERT_EQ(callback.events.size(), 2u);
  EXPECT_EQ(callback.events[1].result,
            webrtc::DesktopCapturer::Result::ERROR_TEMPORARY);
  EXPECT_EQ(callback.events[1].frame, nullptr);
}

TEST(SyntheticDesktopCapturerTest, GetSourceListPopulatesSingleSource) {
  std::vector<std::unique_ptr<webrtc::SharedDesktopFrame>> frames =
      MakeTaggedFrames(1);
  auto controller = base::MakeRefCounted<SyntheticCaptureController>(frames);
  SyntheticDesktopCapturer capturer(controller);

  webrtc::DesktopCapturer::SourceList sources(2);
  EXPECT_TRUE(capturer.GetSourceList(&sources));
  ASSERT_EQ(sources.size(), 1u);
  EXPECT_EQ(sources[0].id, 0);
  EXPECT_FALSE(sources[0].title.empty());
  EXPECT_TRUE(capturer.SelectSource(sources[0].id));
  EXPECT_TRUE(capturer.GetSourceList(nullptr));
}

TEST(SyntheticDesktopCapturerTest, CrossThreadBeginTimedSequenceIsRaceFree) {
  std::vector<std::unique_ptr<webrtc::SharedDesktopFrame>> frames =
      MakeTaggedFrames(3);
  auto controller = base::MakeRefCounted<SyntheticCaptureController>(frames);
  SyntheticDesktopCapturer capturer(controller);
  FakeCaptureCallback callback;
  capturer.Start(&callback);

  base::Thread trigger_thread("SyntheticCapturerTrigger");
  ASSERT_TRUE(trigger_thread.Start());

  base::WaitableEvent loop_started(
      base::WaitableEvent::ResetPolicy::MANUAL,
      base::WaitableEvent::InitialState::NOT_SIGNALED);
  std::atomic<int> drain_calls{0};
  trigger_thread.task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](scoped_refptr<SyntheticCaptureController> ctrl,
             base::WaitableEvent* started, std::atomic<int>* calls) {
            started->Wait();
            ctrl->BeginTimedSequence(base::BindOnce(
                [](std::atomic<int>* count, base::TimeDelta) {
                  count->fetch_add(1, std::memory_order_release);
                },
                calls));
          },
          controller, base::Unretained(&loop_started), &drain_calls));

  // Pump captures concurrently until the cross-thread BeginTimedSequence
  // completes and all 3 timed frames trigger the drain callback.
  const base::TimeTicks deadline =
      base::TimeTicks::Now() + TestTimeouts::action_timeout();
  capturer.CaptureFrame();
  loop_started.Signal();
  while (drain_calls.load(std::memory_order_acquire) == 0 &&
         base::TimeTicks::Now() < deadline) {
    if (!controller->IsTimedSequenceActive()) {
      callback.events.clear();
      base::PlatformThread::Sleep(base::Milliseconds(1));
    }
    capturer.CaptureFrame();
  }
  trigger_thread.Stop();
  ASSERT_EQ(drain_calls.load(std::memory_order_acquire), 1);
  ASSERT_GE(callback.events.size(), 3u);
  const size_t base_idx = callback.events.size() - 3u;
  for (size_t i = 0; i < 3u; ++i) {
    ASSERT_EQ(callback.events[base_idx + i].result,
              webrtc::DesktopCapturer::Result::SUCCESS);
    ASSERT_NE(callback.events[base_idx + i].frame, nullptr);
    EXPECT_EQ(*callback.events[base_idx + i].frame->GetFrameDataAtPos({0, 0}),
              static_cast<uint8_t>(i + 1));
  }
}

}  // namespace

}  // namespace remoting::test

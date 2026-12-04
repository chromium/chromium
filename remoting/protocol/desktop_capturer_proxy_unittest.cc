// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/protocol/desktop_capturer_proxy.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/task_environment.h"
#include "remoting/protocol/desktop_capturer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

namespace remoting {

namespace {

using ::testing::ElementsAre;

class StubTraceIdDesktopCapturer : public DesktopCapturer {
 public:
  explicit StubTraceIdDesktopCapturer(std::vector<uint64_t> trace_ids)
      : trace_ids_(std::move(trace_ids)) {
    DETACH_FROM_SEQUENCE(sequence_checker_);
  }

  ~StubTraceIdDesktopCapturer() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  }

  void Start(Callback* callback) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    callback_ = callback;
  }

  void CaptureFrame() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (next_index_ < trace_ids_.size()) {
      last_frame_trace_id_ = trace_ids_[next_index_++];
    } else {
      last_frame_trace_id_ = 0;
    }
    callback_->OnFrameCaptureStart();
    auto frame = std::make_unique<webrtc::BasicDesktopFrame>(
        webrtc::DesktopSize(32, 32));
    callback_->OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS,
                               std::move(frame));
  }

  uint64_t GetLastFrameTraceId() const override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return last_frame_trace_id_;
  }

 private:
  const std::vector<uint64_t> trace_ids_;
  size_t next_index_ = 0;
  uint64_t last_frame_trace_id_ = 0;
  raw_ptr<Callback> callback_ = nullptr;
  SEQUENCE_CHECKER(sequence_checker_);
};

class RecordingCapturerCallback : public webrtc::DesktopCapturer::Callback {
 public:
  RecordingCapturerCallback(const DesktopCapturer* capturer,
                            size_t expected_frames,
                            base::OnceClosure on_done)
      : capturer_(capturer),
        expected_frames_(expected_frames),
        on_done_(std::move(on_done)) {}

  void OnFrameCaptureStart() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    start_count_++;
  }

  void OnCaptureResult(webrtc::DesktopCapturer::Result result,
                       std::unique_ptr<webrtc::DesktopFrame> frame) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    EXPECT_EQ(result, webrtc::DesktopCapturer::Result::SUCCESS);
    EXPECT_NE(frame, nullptr);
    observed_trace_ids_.push_back(capturer_->GetLastFrameTraceId());
    if (observed_trace_ids_.size() == expected_frames_ && on_done_) {
      std::move(on_done_).Run();
    }
  }

  int start_count() const { return start_count_; }
  const std::vector<uint64_t>& observed_trace_ids() const {
    return observed_trace_ids_;
  }

 private:
  raw_ptr<const DesktopCapturer> capturer_;
  const size_t expected_frames_;
  base::OnceClosure on_done_;
  int start_count_ = 0;
  std::vector<uint64_t> observed_trace_ids_;
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace

TEST(DesktopCapturerProxyTest, PropagatesLastFrameTraceIdAcrossThreads) {
  base::test::TaskEnvironment task_environment;
  scoped_refptr<base::SequencedTaskRunner> capture_task_runner =
      base::ThreadPool::CreateSingleThreadTaskRunner({});

  DesktopCapturerProxy proxy(capture_task_runner);
  EXPECT_EQ(proxy.GetLastFrameTraceId(), 0u);

  constexpr uint64_t kFirstTraceId = 0x1111222233334444ULL;
  constexpr uint64_t kSecondTraceId = 0x5555666677778888ULL;
  proxy.CreateCapturer(base::BindOnce(
      [](std::vector<uint64_t> ids) -> std::unique_ptr<DesktopCapturer> {
        return std::make_unique<StubTraceIdDesktopCapturer>(std::move(ids));
      },
      std::vector<uint64_t>{kFirstTraceId, kSecondTraceId}));

  base::RunLoop run_loop;
  RecordingCapturerCallback callback(&proxy, /*expected_frames=*/2,
                                     run_loop.QuitClosure());
  proxy.Start(&callback);
  proxy.CaptureFrame();
  proxy.CaptureFrame();
  run_loop.Run();

  EXPECT_EQ(callback.start_count(), 2);
  EXPECT_THAT(callback.observed_trace_ids(),
              ElementsAre(kFirstTraceId, kSecondTraceId));
  EXPECT_EQ(proxy.GetLastFrameTraceId(), kSecondTraceId);
}

}  // namespace remoting

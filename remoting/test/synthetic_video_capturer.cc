// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/synthetic_video_capturer.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

namespace remoting::test {

SyntheticCaptureController::SyntheticCaptureController(
    base::span<const std::unique_ptr<webrtc::SharedDesktopFrame>> frames,
    base::TimeDelta drain_delay)
    : frames_(frames), drain_delay_(drain_delay) {
  for (const auto& frame : frames_) {
    CHECK(frame);
  }
}

SyntheticCaptureController::~SyntheticCaptureController() = default;

void SyntheticCaptureController::BeginTimedSequence(
    StopAndDrainCallback stop_and_drain) {
  base::AutoLock lock(callback_lock_);
  CHECK(!IsTimedSequenceActive());
  stop_and_drain_ = std::move(stop_and_drain);
  timed_sequence_active_.store(true, std::memory_order_release);
}

void SyntheticCaptureController::NotifySequenceComplete() {
  StopAndDrainCallback cb;
  {
    base::AutoLock lock(callback_lock_);
    cb = std::move(stop_and_drain_);
  }
  if (cb) {
    std::move(cb).Run(drain_delay_);
  }
}

bool SyntheticCaptureController::IsTimedSequenceActive() const {
  return timed_sequence_active_.load(std::memory_order_acquire);
}

base::span<const std::unique_ptr<webrtc::SharedDesktopFrame>>
SyntheticCaptureController::frames() const {
  return frames_;
}

SyntheticDesktopCapturer::SyntheticDesktopCapturer(
    scoped_refptr<SyntheticCaptureController> controller)
    : controller_(std::move(controller)) {
  CHECK(controller_);
}

SyntheticDesktopCapturer::~SyntheticDesktopCapturer() = default;

void SyntheticDesktopCapturer::Start(Callback* callback) {
  callback_ = callback;
}

void SyntheticDesktopCapturer::CaptureFrame() {
  if (!callback_) {
    return;
  }

  base::span<const std::unique_ptr<webrtc::SharedDesktopFrame>> frames =
      controller_->frames();
  if (!controller_->IsTimedSequenceActive()) {
    if (frames.empty()) {
      callback_->OnCaptureResult(Result::ERROR_TEMPORARY, nullptr);
      return;
    }
    std::unique_ptr<webrtc::DesktopFrame> warmup_frame = frames[0]->Share();
    warmup_frame->mutable_updated_region()->SetRect(
        webrtc::DesktopRect::MakeSize(warmup_frame->size()));
    warmup_frame->set_capture_time_ms(0);
    callback_->OnCaptureResult(Result::SUCCESS, std::move(warmup_frame));
    return;
  }

  if (next_index_ >= frames.size()) {
    callback_->OnCaptureResult(Result::ERROR_TEMPORARY, nullptr);
    controller_->NotifySequenceComplete();
    return;
  }

  const size_t idx = next_index_++;
  std::unique_ptr<webrtc::DesktopFrame> frame = frames[idx]->Share();
  if (idx == 0) {
    frame->mutable_updated_region()->SetRect(
        webrtc::DesktopRect::MakeSize(frame->size()));
  }

  // Synthetic frame replay has no OS screen capture latency; report 0 ms
  // explicitly rather than measuring SharedDesktopFrame::Share() overhead.
  frame->set_capture_time_ms(0);
  callback_->OnCaptureResult(Result::SUCCESS, std::move(frame));

  if (next_index_ >= frames.size()) {
    controller_->NotifySequenceComplete();
  }
}

bool SyntheticDesktopCapturer::GetSourceList(SourceList* sources) {
  if (sources) {
    sources->clear();
    Source source;
    source.id = 0;
    source.title = "Synthetic";
    sources->push_back(std::move(source));
  }
  return true;
}

bool SyntheticDesktopCapturer::SelectSource(SourceId /*id*/) {
  return true;
}

}  // namespace remoting::test

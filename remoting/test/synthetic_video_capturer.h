// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_TEST_SYNTHETIC_VIDEO_CAPTURER_H_
#define REMOTING_TEST_SYNTHETIC_VIDEO_CAPTURER_H_

#include <atomic>
#include <cstddef>
#include <memory>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_span.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/shared_desktop_frame.h"

namespace remoting::test {

// Shared state coordinating warm-up replay and timed sequence playback between
// the benchmark thread and `SyntheticDesktopCapturer` running on
// `WebrtcVideoStream`'s capture thread.
class SyntheticCaptureController
    : public base::RefCountedThreadSafe<SyntheticCaptureController> {
 public:
  using StopAndDrainCallback = base::OnceCallback<void(base::TimeDelta)>;

  static constexpr base::TimeDelta kDefaultPostSequenceDrainDelay =
      base::Milliseconds(150);

  // `frames` is borrowed via `raw_span` and must outlive this controller and
  // every `SyntheticDesktopCapturer` holding a reference to it.
  explicit SyntheticCaptureController(
      base::span<const std::unique_ptr<webrtc::SharedDesktopFrame>> frames,
      base::TimeDelta drain_delay = kDefaultPostSequenceDrainDelay);

  SyntheticCaptureController(const SyntheticCaptureController&) = delete;
  SyntheticCaptureController& operator=(const SyntheticCaptureController&) =
      delete;

  // Transitions from warm-up replay to timed playback of `frames`. Must only
  // be called once per controller instance. Once the final frame is delivered,
  // `stop_and_drain` is invoked at most once with `drain_delay` synchronously
  // on the capturer's thread from inside `CaptureFrame()` after
  // `OnCaptureResult()` returns; it must not destroy the capturer
  // synchronously.
  void BeginTimedSequence(StopAndDrainCallback stop_and_drain);

  // Invokes the registered `stop_and_drain` callback if not already invoked.
  void NotifySequenceComplete();

  bool IsTimedSequenceActive() const;
  base::span<const std::unique_ptr<webrtc::SharedDesktopFrame>> frames() const;

 private:
  friend class base::RefCountedThreadSafe<SyntheticCaptureController>;
  ~SyntheticCaptureController();

  const base::raw_span<const std::unique_ptr<webrtc::SharedDesktopFrame>>
      frames_;
  const base::TimeDelta drain_delay_;
  base::Lock callback_lock_;
  StopAndDrainCallback stop_and_drain_ GUARDED_BY(callback_lock_);
  std::atomic<bool> timed_sequence_active_{false};
};

// Replays pre-rendered `SharedDesktopFrame`s: repeatedly emits `frames[0]`
// with a full-frame `updated_region()` during warm-up, then delivers frames
// `0..N-1` once `BeginTimedSequence()` is called (forcing a full-frame update
// on frame `0` so the timed run starts with a clean full-frame reference) and
// triggers `NotifySequenceComplete()` after emitting frame `N-1`.
class SyntheticDesktopCapturer : public webrtc::DesktopCapturer {
 public:
  explicit SyntheticDesktopCapturer(
      scoped_refptr<SyntheticCaptureController> controller);
  SyntheticDesktopCapturer(const SyntheticDesktopCapturer&) = delete;
  SyntheticDesktopCapturer& operator=(const SyntheticDesktopCapturer&) = delete;
  ~SyntheticDesktopCapturer() override;

  // webrtc::DesktopCapturer implementation.
  void Start(Callback* callback) override;
  void CaptureFrame() override;
  bool GetSourceList(SourceList* sources) override;
  bool SelectSource(SourceId id) override;

 private:
  const scoped_refptr<SyntheticCaptureController> controller_;
  raw_ptr<Callback> callback_ = nullptr;
  size_t next_index_ = 0;
};

}  // namespace remoting::test

#endif  // REMOTING_TEST_SYNTHETIC_VIDEO_CAPTURER_H_

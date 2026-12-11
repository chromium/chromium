// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/linux/pipewire_desktop_capturer.h"

#include <memory>

#include "base/test/task_environment.h"
#include "remoting/host/linux/fake_capture_stream.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {
namespace {

using ::testing::_;

class PipewireDesktopCapturerTest : public testing::Test {
 protected:
  void ExpectTeardown() {
    EXPECT_CALL(stream_, SetCallback(_));
    EXPECT_CALL(stream_, StopVideoCapture());
    EXPECT_CALL(stream_, SetSharedMemoryFactory(_));
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  testing::StrictMock<FakeCaptureStream> stream_;
  MockCapturerCallback callback_;
};

TEST_F(PipewireDesktopCapturerTest, RedundantUnpauseIsNoOp) {
  auto capturer =
      std::make_unique<PipewireDesktopCapturer>(stream_.GetWeakPtr());

  EXPECT_CALL(stream_, SetCallback(_));
  EXPECT_CALL(stream_, StartVideoCapture());
  capturer->Start(&callback_);

  // Redundant Pause(false) on startup should be a no-op (no spurious 60 FPS
  // renegotiation).
  capturer->Pause(false);

  ExpectTeardown();
  capturer.reset();
}

TEST_F(PipewireDesktopCapturerTest, ForwardsMaxFrameRateWhilePaused) {
  auto capturer =
      std::make_unique<PipewireDesktopCapturer>(stream_.GetWeakPtr());

  EXPECT_CALL(stream_, SetCallback(testing::IsTrue()));
  EXPECT_CALL(stream_, StartVideoCapture());
  capturer->Start(&callback_);

  EXPECT_CALL(stream_, SetCallback(testing::IsFalse()));
  capturer->Pause(true);

  // Frame-rate updates must still be forwarded while paused so the stream
  // carries the new rate without replaying a cached rate on resume.
  EXPECT_CALL(stream_, SetMaxFrameRate(15));
  capturer->SetMaxFrameRate(15);

  EXPECT_CALL(stream_, SetCallback(testing::IsTrue()));
  capturer->Pause(false);

  ExpectTeardown();
  capturer.reset();
}

TEST_F(PipewireDesktopCapturerTest,
       PauseAndResumeDetachesAndReattachesCallback) {
  auto capturer =
      std::make_unique<PipewireDesktopCapturer>(stream_.GetWeakPtr());

  EXPECT_CALL(stream_, SetCallback(testing::IsTrue()));
  EXPECT_CALL(stream_, StartVideoCapture());
  capturer->Start(&callback_);

  // Pausing detaches the frame callback while keeping the PipeWire stream
  // active for resizes and cursor/local-input metadata.
  EXPECT_CALL(stream_, SetCallback(testing::IsFalse()));
  capturer->Pause(true);
  capturer->Pause(true);

  EXPECT_CALL(stream_, SetCallback(testing::IsTrue()));
  capturer->Pause(false);

  ExpectTeardown();
  capturer.reset();
}

TEST_F(PipewireDesktopCapturerTest,
       PauseBeforeStartStartsStreamWithoutAttachingCallback) {
  auto capturer =
      std::make_unique<PipewireDesktopCapturer>(stream_.GetWeakPtr());

  capturer->Pause(true);

  // Start() starts the PipeWire stream so resizes and local-input monitoring
  // remain active, but defers attaching the frame callback until resumed.
  EXPECT_CALL(stream_, StartVideoCapture());
  capturer->Start(&callback_);

  EXPECT_CALL(stream_, SetCallback(testing::IsTrue()));
  capturer->Pause(false);

  ExpectTeardown();
  capturer.reset();
}

TEST_F(PipewireDesktopCapturerTest, ResumeBeforeStartDoesNotAttachCallback) {
  auto capturer =
      std::make_unique<PipewireDesktopCapturer>(stream_.GetWeakPtr());

  capturer->Pause(true);
  // No callback yet, so pausing and resuming before Start() are no-ops on the
  // stream.
  capturer->Pause(false);

  EXPECT_CALL(stream_, SetCallback(testing::IsTrue()));
  EXPECT_CALL(stream_, StartVideoCapture());
  capturer->Start(&callback_);
  testing::Mock::VerifyAndClearExpectations(&stream_);

  ExpectTeardown();
  capturer.reset();
}

TEST_F(PipewireDesktopCapturerTest, CallsAfterStreamDestroyedAreNoOps) {
  auto stream = std::make_unique<testing::StrictMock<FakeCaptureStream>>();
  PipewireDesktopCapturer capturer(stream->GetWeakPtr());
  stream.reset();

  capturer.Pause(true);
  capturer.Pause(false);
  capturer.Start(&callback_);
  capturer.SetMaxFrameRate(30);
}

}  // namespace
}  // namespace remoting

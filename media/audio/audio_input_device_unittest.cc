// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/audio/audio_input_device.h"

#include <stdint.h>

#include <memory>
#include <utility>

#include "base/containers/span.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/unsafe_shared_memory_region.h"
#include "base/process/process_handle.h"
#include "base/run_loop.h"
#include "base/sync_socket.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/threading/thread_restrictions.h"
#include "media/base/audio_glitch_info.h"
#include "media/base/audio_processing_metadata.h"
#include "media/base/audio_processor_controls.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using base::CancelableSyncSocket;
using base::SyncSocket;
using testing::_;
using testing::DoAll;
using testing::Invoke;

namespace media {

namespace {

constexpr size_t kMemorySegmentCount = 10u;
constexpr double kVoiceIsolationEffort = 0.72;

class MockAudioInputIPC : public AudioInputIPC {
 public:
  MockAudioInputIPC() = default;
  ~MockAudioInputIPC() override = default;

  MOCK_METHOD4(CreateStream,
               void(AudioInputIPCDelegate* delegate,
                    const AudioParameters& params,
                    bool automatic_gain_control,
                    uint32_t total_segments));
  MOCK_METHOD0(RecordStream, void());
  MOCK_METHOD1(SetVolume, void(double volume));
  MOCK_METHOD1(SetOutputDeviceForAec, void(const std::string&));
  MOCK_METHOD0(CloseStream, void());
};

class MockCaptureCallback : public AudioCapturerSource::CaptureCallback {
 public:
  MockCaptureCallback() = default;
  ~MockCaptureCallback() override = default;

  MOCK_METHOD0(OnCaptureStarted, void());
  MOCK_METHOD4(Capture,
               void(const AudioBus* audio_source,
                    base::TimeTicks audio_capture_time,
                    const AudioGlitchInfo& glitch_info,
                    double volume));

  MOCK_METHOD2(OnCaptureError,
               void(AudioCapturerSource::ErrorCode code,
                    const std::string& message));
  MOCK_METHOD1(OnCaptureMuted, void(bool is_muted));
  MOCK_METHOD0(OnCaptureStoppedExternally, void());
};

class MockAudioInputIPCWithControls : public MockAudioInputIPC,
                                      public AudioProcessorControls {
 public:
  explicit MockAudioInputIPCWithControls(bool* destroyed)
      : destroyed_(destroyed) {}
  ~MockAudioInputIPCWithControls() override { *destroyed_ = true; }

  AudioProcessorControls* GetProcessorControls() override { return this; }

  MOCK_METHOD1(GetStats, void(GetStatsCB callback));
  MOCK_METHOD1(SetPreferredNumCaptureChannels,
               void(int32_t num_preferred_channels));
  MOCK_METHOD1(SetVoiceIsolation, void(bool enabled));

 private:
  raw_ptr<bool> destroyed_;
};

// Verifies that the capture time, glitch info, and processing metadata passed
// to CaptureWithMetadata() are correct.
class AssertingCaptureCallback : public AudioCapturerSource::CaptureCallback {
 public:
  AssertingCaptureCallback() = default;
  ~AssertingCaptureCallback() override = default;

  MOCK_METHOD(void,
              VerifyCapture,
              (base::TimeTicks audio_capture_time,
               const AudioGlitchInfo& glitch_info,
               const AudioProcessingMetadata& metadata));

  void Capture(const AudioBus* audio_source,
               base::TimeTicks audio_capture_time,
               const AudioGlitchInfo& glitch_info,
               double volume) override {
    ADD_FAILURE() << "Expected CaptureWithMetadata() to be called";
    capture_called_event_.Signal();
  }

  void CaptureWithMetadata(const AudioBus* audio_source,
                           base::TimeTicks audio_capture_time,
                           const AudioGlitchInfo& glitch_info,
                           const AudioProcessingMetadata& metadata,
                           double volume) override {
    VerifyCapture(audio_capture_time, glitch_info, metadata);
    capture_called_event_.Signal();
  }

  void WaitForCapture() { capture_called_event_.Wait(); }

  MOCK_METHOD0(OnCaptureStarted, void());
  MOCK_METHOD2(OnCaptureError,
               void(AudioCapturerSource::ErrorCode code,
                    const std::string& message));
  MOCK_METHOD1(OnCaptureMuted, void(bool is_muted));
  MOCK_METHOD1(OnCaptureProcessorCreated,
               void(AudioProcessorControls* controls));
  MOCK_METHOD0(OnCaptureStoppedExternally, void());

 private:
  base::WaitableEvent capture_called_event_;
};

}  // namespace

class AudioInputDeviceTest
    : public ::testing::TestWithParam<AudioInputDevice::DeadStreamDetection> {
 protected:
  void CreateInputDevice(
      bool expect_close_stream = true,
      std::unique_ptr<MockAudioInputIPC> custom_ipc = nullptr) {
    AudioParameters params(AudioParameters::AUDIO_PCM_LOW_LATENCY,
                           ChannelLayoutConfig::Stereo(), 48000, 480);

    const uint32_t memory_size =
        ComputeAudioInputBufferSize(params, kMemorySegmentCount);

    shared_memory_ = base::UnsafeSharedMemoryRegion::Create(memory_size);
    shared_memory_mapping_ = shared_memory_.Map();
    ASSERT_TRUE(shared_memory_.IsValid());
    ASSERT_TRUE(shared_memory_mapping_.IsValid());
    std::ranges::fill(shared_memory_mapping_, 0xff);

    ASSERT_TRUE(
        CancelableSyncSocket::CreatePair(&browser_socket_, &renderer_socket_));

    auto ipc = custom_ipc ? std::move(custom_ipc)
                          : std::make_unique<MockAudioInputIPC>();
    MockAudioInputIPC* input_ipc = ipc.get();

    device_ = base::MakeRefCounted<AudioInputDevice>(
        std::move(ipc), AudioInputDevice::Purpose::kUserInput,
        AudioInputDeviceTest::GetParam());

    capture_callback_.emplace();
    device_->Initialize(params, &capture_callback_.value());

    EXPECT_CALL(*input_ipc, CreateStream(_, _, _, _))
        .WillOnce([&]() {
          auto duplicated_shared_memory_region = shared_memory_.Duplicate();
          CHECK(duplicated_shared_memory_region.IsValid());
          static_cast<AudioInputIPCDelegate*>(device_.get())
              ->OnStreamCreated(std::move(duplicated_shared_memory_region),
                                renderer_socket_.Take(), false);
        });
    EXPECT_CALL(*input_ipc, RecordStream());
    EXPECT_CALL(*capture_callback_, OnCaptureStarted());
    if (expect_close_stream) {
      EXPECT_CALL(*input_ipc, CloseStream());
    } else {
      EXPECT_CALL(*input_ipc, CloseStream()).Times(0);
    }

    buffer_ = shared_memory_mapping_.GetMemoryAs<AudioInputBuffer>();
    buffer_->params.id = 0;
    buffer_->params.capture_time_us =
        (capture_time_ - base::TimeTicks()).InMicroseconds();
    buffer_->params.glitch_duration_us = glitch_info_.duration.InMicroseconds();
    buffer_->params.glitch_count = glitch_info_.count;
    processing_metadata_.WriteToAudioInputBufferParameters(buffer_->params);
  }

  static constexpr int kNoError = AudioInputDevice::kNoError;

  void CloseIPC(AudioInputDevice* device = nullptr) {
    static_cast<AudioInputIPCDelegate*>(device ? device : device_.get())
        ->OnIPCClosed();
  }

  void ReportError(AudioCapturerSource::ErrorCode code,
                   AudioInputDevice* device = nullptr) {
    static_cast<AudioInputIPCDelegate*>(device ? device : device_.get())
        ->OnError(code);
  }

  void JoinAudioThread() {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_join;
    ASSERT_TRUE(device_->audio_thread_);
    device_->audio_thread_->JoinForTesting();
  }

  // Exits the audio thread via kExitSignal and joins it before tearing down
  // AudioDeviceThread. Matches production InputSyncWriter::Close() and avoids
  // the macOS XNU SyncSocket::Receive() vs Shutdown() race
  // (crbug.com/361250560).
  void SendExitSignalAndJoinAudioThread() {
    EXPECT_EQ(browser_socket_.Send(
                  base::byte_span_from_ref(AudioDeviceThread::kExitSignal)),
              sizeof(AudioDeviceThread::kExitSignal));
    browser_socket_.Close();
    JoinAudioThread();
  }

  bool HasAudioThread() const { return !!device_->audio_thread_; }
  bool HasAudioCallback() const { return !!device_->audio_callback_; }
  bool HasAliveChecker() const { return !!device_->alive_checker_; }

  base::UnsafeSharedMemoryRegion shared_memory_;
  base::WritableSharedMemoryMapping shared_memory_mapping_;
  CancelableSyncSocket browser_socket_;
  CancelableSyncSocket renderer_socket_;
  std::optional<AssertingCaptureCallback> capture_callback_;
  scoped_refptr<AudioInputDevice> device_;
  const base::TimeTicks capture_time_ =
      base::TimeTicks() + base::Microseconds(123);
  const AudioGlitchInfo glitch_info_{.duration = base::Microseconds(20000),
                                     .count = 2};
  const AudioProcessingMetadata processing_metadata_{.voice_isolation_effort =
                                                         kVoiceIsolationEffort};
  raw_ptr<AudioInputBuffer> buffer_;
};

// Regular construction.
TEST_P(AudioInputDeviceTest, Noop) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::SingleThreadTaskEnvironment::MainThreadType::IO);
  MockAudioInputIPC* input_ipc = new MockAudioInputIPC();
  auto device = base::MakeRefCounted<AudioInputDevice>(
      base::WrapUnique(input_ipc), AudioInputDevice::Purpose::kUserInput,
      AudioInputDeviceTest::GetParam());
}

ACTION_P(ReportStateChange, device) {
  static_cast<AudioInputIPCDelegate*>(device)->OnError(
      AudioCapturerSource::ErrorCode::kUnknown);
}

// Verify that we get an OnCaptureError() callback if CreateStream fails.
TEST_P(AudioInputDeviceTest, FailToCreateStream) {
  AudioParameters params(AudioParameters::AUDIO_PCM_LOW_LATENCY,
                         ChannelLayoutConfig::Stereo(), 48000, 480);

  MockCaptureCallback callback;
  MockAudioInputIPC* input_ipc = new MockAudioInputIPC();
  auto device = base::MakeRefCounted<AudioInputDevice>(
      base::WrapUnique(input_ipc), AudioInputDevice::Purpose::kUserInput,
      AudioInputDeviceTest::GetParam());
  device->Initialize(params, &callback);
  EXPECT_CALL(*input_ipc, CreateStream(_, _, _, _))
      .WillOnce(ReportStateChange(device.get()));
  EXPECT_CALL(callback,
              OnCaptureError(AudioCapturerSource::ErrorCode::kUnknown, _));
  EXPECT_CALL(*input_ipc, CloseStream());
  device->Start();
  device->Stop();
}

TEST_P(AudioInputDeviceTest, CreateStream) {
  base::test::TaskEnvironment ste;
  CreateInputDevice();

  device_->Start();
  device_->Stop();
}

TEST_P(AudioInputDeviceTest, CaptureCallback) {
  base::test::TaskEnvironment ste;

  CreateInputDevice();

  // Set the confirmation flag to 1. The AudioInputDevice should reset this to 0
  // after delivering audio.
  std::atomic_ref<uint32_t> has_unread_data(buffer_->params.has_unread_data);
  has_unread_data.store(1, std::memory_order_release);
  uint32_t buffer_index = 0;
  browser_socket_.Send(base::byte_span_from_ref(buffer_index));

  EXPECT_CALL(*capture_callback_, OnCaptureError(_, _)).Times(0);
  EXPECT_CALL(*capture_callback_,
              VerifyCapture(capture_time_, glitch_info_, processing_metadata_));

  device_->Start();
  ste.RunUntilIdle();

  // The capture occurs on another thread, wait for it.
  capture_callback_->WaitForCapture();

  // Wait 10 seconds for the confirmation signal to be written to shared memory.
  // The loop is expected to finish immediately, but we wait 10 seconds to
  // ensure that the test does not become flaky.
  base::TimeTicks started_wait = base::TimeTicks::Now();
  bool got_confirmation_signal = false;
  while (!got_confirmation_signal &&
         base::TimeTicks::Now() - started_wait < base::Seconds(10)) {
    got_confirmation_signal =
        has_unread_data.load(std::memory_order_relaxed) == 0;
  }
  EXPECT_TRUE(got_confirmation_signal);

  // We don't send confirmation signals via the socket.
  EXPECT_EQ(browser_socket_.Peek(), 0u);

  device_->Stop();
}

TEST_P(AudioInputDeviceTest, CaptureCallbackSocketError) {
  base::test::TaskEnvironment ste;
  CreateInputDevice();

  uint32_t buffer_index = 0;
  browser_socket_.Send(base::byte_span_from_ref(buffer_index));

  EXPECT_CALL(*capture_callback_,
              OnCaptureError(AudioCapturerSource::ErrorCode::kSocketError, _))
      .WillOnce(base::test::RunClosure(ste.QuitClosure()));

  device_->Start();
  ste.RunUntilIdle();

  // The capture occurs on another thread, wait for it.
  capture_callback_->WaitForCapture();

  browser_socket_.Close();
  ste.RunUntilQuit();

  device_->Stop();
}

TEST_P(AudioInputDeviceTest,
       CaptureCallbackIgnoresOutOfRangeVoiceIsolationEffort) {
  constexpr double kOutOfRangeEffort = 1.5;
  constexpr uint32_t kBufferIndex = 0u;
  base::test::TaskEnvironment ste;

  CreateInputDevice();
  buffer_->params.voice_isolation_effort = kOutOfRangeEffort;
  browser_socket_.Send(base::byte_span_from_ref(kBufferIndex));

  EXPECT_CALL(*capture_callback_, OnCaptureError(_, _)).Times(0);
  EXPECT_CALL(*capture_callback_, VerifyCapture(capture_time_, glitch_info_,
                                                AudioProcessingMetadata{}));

  device_->Start();

  // The capture occurs on another thread, wait for it.
  capture_callback_->WaitForCapture();

  device_->Stop();
}

TEST_P(AudioInputDeviceTest, CleanExitSignalBeforeIPCClosedDoesNotReportError) {
  base::test::TaskEnvironment ste;
  base::HistogramTester histogram_tester;
  CreateInputDevice(/*expect_close_stream=*/false);

  uint32_t buffer_index = 0;
  browser_socket_.Send(base::byte_span_from_ref(buffer_index));

  EXPECT_CALL(*capture_callback_,
              VerifyCapture(capture_time_, glitch_info_, processing_metadata_));
  EXPECT_CALL(*capture_callback_, OnCaptureError(_, _)).Times(0);
  EXPECT_CALL(*capture_callback_, OnCaptureStoppedExternally());

  device_->Start();
  capture_callback_->WaitForCapture();

  // Simulate server-side silent close where the server writes kExitSignal and
  // closes the SyncSocket before StreamClosed() arrives on IPC. Waiting for
  // the audio thread to exit on its own before CloseIPC()/Stop() sets
  // in_shutdown_ = true ensures a broken exit signal reliably reports an error.
  SendExitSignalAndJoinAudioThread();

  CloseIPC();
  EXPECT_FALSE(HasAudioThread());
  EXPECT_FALSE(HasAudioCallback());
  EXPECT_FALSE(HasAliveChecker());
  // InputStreamDuration ends at OnIPCClosed() when audio_callback_ is reset.
  histogram_tester.ExpectTotalCount("Media.Audio.Capture.InputStreamDuration",
                                    1);

  device_->Stop();
  histogram_tester.ExpectUniqueSample(
      "Media.Audio.Capture.StreamCallbackError2", kNoError, 1);
  if (GetParam() == AudioInputDevice::DeadStreamDetection::kEnabled) {
    histogram_tester.ExpectUniqueSample(
        "Media.Audio.Capture.DetectedMissingCallbacks", false, 1);
  }
}

TEST_P(AudioInputDeviceTest, IPCClosedStopsAudioThreadWithoutReportingError) {
  base::test::TaskEnvironment ste;
  CreateInputDevice(/*expect_close_stream=*/false);

  uint32_t buffer_index = 0;
  browser_socket_.Send(base::byte_span_from_ref(buffer_index));

  EXPECT_CALL(*capture_callback_,
              VerifyCapture(capture_time_, glitch_info_, processing_metadata_));
  EXPECT_CALL(*capture_callback_, OnCaptureError(_, _)).Times(0);
  EXPECT_CALL(*capture_callback_, OnCaptureStoppedExternally())
      .WillOnce([this]() {
        // Audio thread must already be stopped before notifying the callback so
        // no Capture() calls can follow.
        EXPECT_FALSE(HasAudioThread());
        EXPECT_FALSE(HasAudioCallback());
        EXPECT_FALSE(HasAliveChecker());
      });

  device_->Start();
  capture_callback_->WaitForCapture();

  // Simulate server-side silent close where StreamClosed() arrives while
  // audio_thread_ is still running: OnIPCClosed() stops and resets the audio
  // thread, callback, and alive checker without reporting a socket error.
  CloseIPC();

  browser_socket_.Close();
  device_->Stop();
}

TEST_P(AudioInputDeviceTest,
       IPCClosedKeepsProcessorControlsAliveUntilDestruction) {
  base::test::TaskEnvironment ste;
  bool ipc_destroyed = false;
  auto input_ipc_ptr =
      std::make_unique<MockAudioInputIPCWithControls>(&ipc_destroyed);
  MockAudioInputIPCWithControls* input_ipc = input_ipc_ptr.get();
  CreateInputDevice(/*expect_close_stream=*/false, std::move(input_ipc_ptr));

  AudioProcessorControls* received_controls = nullptr;
  EXPECT_CALL(*capture_callback_, OnCaptureProcessorCreated(input_ipc))
      .WillOnce(testing::SaveArg<0>(&received_controls));
  EXPECT_CALL(*capture_callback_, OnCaptureError(_, _)).Times(0);
  EXPECT_CALL(*capture_callback_, OnCaptureStoppedExternally());

  device_->Start();
  ASSERT_EQ(received_controls, input_ipc);

  SendExitSignalAndJoinAudioThread();
  CloseIPC();
  EXPECT_FALSE(ipc_destroyed);

  // Calling through the handed-out AudioProcessorControls* must remain safe
  // between OnIPCClosed() and Stop() / teardown.
  EXPECT_CALL(*input_ipc, SetVoiceIsolation(true));
  received_controls->SetVoiceIsolation(true);

  device_->Stop();
  EXPECT_FALSE(ipc_destroyed);

  device_.reset();
  EXPECT_TRUE(ipc_destroyed);
}

TEST_P(AudioInputDeviceTest, IPCClosedWhileCreatingStreamDoesNotReportError) {
  base::test::TaskEnvironment ste;
  base::HistogramTester histogram_tester;
  AudioParameters params(AudioParameters::AUDIO_PCM_LOW_LATENCY,
                         ChannelLayoutConfig::Stereo(), 48000, 480);

  MockCaptureCallback callback;
  MockAudioInputIPC* input_ipc = new MockAudioInputIPC();
  auto device = base::MakeRefCounted<AudioInputDevice>(
      base::WrapUnique(input_ipc), AudioInputDevice::Purpose::kUserInput,
      AudioInputDeviceTest::GetParam());
  device->Initialize(params, &callback);

  EXPECT_CALL(*input_ipc, CreateStream(_, _, _, _));
  EXPECT_CALL(*input_ipc, CloseStream()).Times(0);
  EXPECT_CALL(callback, OnCaptureStarted()).Times(0);
  EXPECT_CALL(callback, OnCaptureError(_, _)).Times(0);
  EXPECT_CALL(callback, OnCaptureStoppedExternally());

  device->Start();
  CloseIPC(device.get());
  device->Stop();

  histogram_tester.ExpectUniqueSample(
      "Media.Audio.Capture.StreamCallbackError2", kNoError, 1);
}

TEST_P(AudioInputDeviceTest,
       DetectedDeadInputStreamReportsErrorWhileRecording) {
  if (GetParam() != AudioInputDevice::DeadStreamDetection::kEnabled) {
    GTEST_SKIP();
  }
  base::test::TaskEnvironment ste(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  CreateInputDevice();

  EXPECT_CALL(*capture_callback_,
              OnCaptureError(AudioCapturerSource::ErrorCode::kUnknown, _));
  EXPECT_CALL(*capture_callback_, OnCaptureStoppedExternally()).Times(0);

  device_->Start();
  ste.FastForwardBy(base::Seconds(20));

  SendExitSignalAndJoinAudioThread();
  device_->Stop();
}

TEST_P(AudioInputDeviceTest, DetectedDeadInputStreamSuppressedAfterIPCClosed) {
  if (GetParam() != AudioInputDevice::DeadStreamDetection::kEnabled) {
    GTEST_SKIP();
  }
  base::test::TaskEnvironment ste(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  base::HistogramTester histogram_tester;
  CreateInputDevice(/*expect_close_stream=*/false);

  EXPECT_CALL(*capture_callback_, OnCaptureError(_, _)).Times(0);
  EXPECT_CALL(*capture_callback_, OnCaptureStoppedExternally());

  device_->Start();
  SendExitSignalAndJoinAudioThread();
  EXPECT_TRUE(HasAliveChecker());

  CloseIPC();
  EXPECT_FALSE(HasAliveChecker());
  histogram_tester.ExpectTotalCount("Media.Audio.Capture.InputStreamDuration",
                                    1);

  // Advance past AliveChecker's timeout prior to Stop().
  ste.FastForwardBy(base::Seconds(20));

  device_->Stop();
  histogram_tester.ExpectUniqueSample(
      "Media.Audio.Capture.DetectedMissingCallbacks", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Media.Audio.Capture.StreamCallbackError2", kNoError, 1);
}

TEST_P(AudioInputDeviceTest,
       IPCClosedAfterStopOrDuplicateDoesNotNotifyStoppedExternally) {
  base::test::TaskEnvironment ste;
  CreateInputDevice();

  EXPECT_CALL(*capture_callback_, OnCaptureStoppedExternally()).Times(0);

  device_->Start();
  SendExitSignalAndJoinAudioThread();
  device_->Stop();

  // OnIPCClosed() when IDLE (after Stop()) must not notify.
  CloseIPC();
}

TEST_P(AudioInputDeviceTest, IPCClosedAllowsReentrantStopAndCannotRestart) {
  base::test::TaskEnvironment ste;
  CreateInputDevice(/*expect_close_stream=*/false);

  EXPECT_CALL(*capture_callback_, OnCaptureStoppedExternally())
      .WillOnce([this]() { device_->Stop(); });

  device_->Start();
  SendExitSignalAndJoinAudioThread();

  // First OnIPCClosed() notifies once and handles re-entrant Stop(); a second
  // OnIPCClosed() is a no-op and Start() cannot restart the closed source.
  CloseIPC();
  CloseIPC();
  device_->Start();
}

TEST_P(AudioInputDeviceTest,
       IPCClosedAfterErrorDoesNotNotifyStoppedExternally) {
  base::test::TaskEnvironment ste;
  CreateInputDevice(/*expect_close_stream=*/false);

  EXPECT_CALL(*capture_callback_,
              OnCaptureError(AudioCapturerSource::ErrorCode::kUnknown, _));
  EXPECT_CALL(*capture_callback_, OnCaptureStoppedExternally()).Times(0);

  device_->Start();
  ReportError(AudioCapturerSource::ErrorCode::kUnknown);
  SendExitSignalAndJoinAudioThread();

  CloseIPC();
  device_->Stop();
}

TEST_P(AudioInputDeviceTest,
       IPCClosedAfterDeadStreamDoesNotNotifyStoppedExternally) {
  if (GetParam() != AudioInputDevice::DeadStreamDetection::kEnabled) {
    GTEST_SKIP();
  }
  base::test::TaskEnvironment ste(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  CreateInputDevice(/*expect_close_stream=*/false);

  EXPECT_CALL(*capture_callback_,
              OnCaptureError(AudioCapturerSource::ErrorCode::kUnknown, _));
  EXPECT_CALL(*capture_callback_, OnCaptureStoppedExternally()).Times(0);

  device_->Start();
  ste.FastForwardBy(base::Seconds(20));

  SendExitSignalAndJoinAudioThread();
  CloseIPC();
  device_->Stop();
}

INSTANTIATE_TEST_SUITE_P(
    AudioInputDeviceGroup,
    AudioInputDeviceTest,
    ::testing::Values(AudioInputDevice::DeadStreamDetection::kDisabled,
                      AudioInputDevice::DeadStreamDetection::kEnabled));

}  // namespace media

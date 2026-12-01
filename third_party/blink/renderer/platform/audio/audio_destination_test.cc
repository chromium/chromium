// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/audio/audio_destination.h"

#include <array>
#include <memory>
#include <vector>

#include "base/run_loop.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_simple_task_runner.h"
#include "base/thread_annotations.h"
#include "base/threading/thread_restrictions.h"
#include "media/audio/audio_features.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_glitch_info.h"
#include "media/base/audio_timestamp_helper.h"
#include "media/base/limits.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_audio_device.h"
#include "third_party/blink/public/platform/web_audio_latency_hint.h"
#include "third_party/blink/public/platform/web_audio_sink_descriptor.h"
#include "third_party/blink/public/platform/web_runtime_features.h"
#include "third_party/blink/renderer/platform/audio/audio_callback_metric_reporter.h"
#include "third_party/blink/renderer/platform/audio/audio_io_callback.h"
#include "third_party/blink/renderer/platform/audio/audio_utilities.h"
#include "third_party/blink/renderer/platform/scheduler/public/non_main_thread.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"

namespace blink {

namespace {

using ::testing::_;

const LocalFrameToken kFrameToken;

constexpr float kDefaultHardwareSampleRate = 44100;
constexpr int kDefaultHardwareBufferSize = 512;
constexpr int kDefaultHardwareOutputChannelNumber = 2;
constexpr int kWebAudioRenderQuantum = 128;

int RoundUpToRenderQuantum(int requested_frames) {
  return std::ceil(requested_frames /
                   static_cast<double>(kWebAudioRenderQuantum)) *
         kWebAudioRenderQuantum;
}

class MockWebAudioDevice : public WebAudioDevice {
 public:
  explicit MockWebAudioDevice(double sample_rate, int frames_per_buffer)
      : sample_rate_(sample_rate), frames_per_buffer_(frames_per_buffer) {}

  ~MockWebAudioDevice() override {
    if (expected_destruction_thread_id_.has_value()) {
      EXPECT_EQ(base::PlatformThread::CurrentId(),
                expected_destruction_thread_id_.value());
    }
    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

  void ExpectDestructionOnThread(base::PlatformThreadId thread_id) {
    expected_destruction_thread_id_ = thread_id;
  }

  void SetQuitClosure(base::OnceClosure quit_closure) {
    quit_closure_ = std::move(quit_closure);
  }

  MOCK_METHOD(void, Start, (), (override));
  MOCK_METHOD(void, Stop, (), (override));
  MOCK_METHOD(void, Pause, (), (override));
  MOCK_METHOD(void, Resume, (), (override));
  double SampleRate() override { return sample_rate_; }
  int FramesPerBuffer() override { return frames_per_buffer_; }
  int MaxChannelCount() override { return 2; }
  void SetDetectSilence(bool detect_silence) override {}
  media::OutputDeviceStatus MaybeCreateSinkAndGetStatus() override {
    // In this test, we assume the sink creation always succeeds.
    return media::OUTPUT_DEVICE_STATUS_OK;
  }

 private:
  double sample_rate_;
  int frames_per_buffer_;
  std::optional<base::PlatformThreadId> expected_destruction_thread_id_;
  base::OnceClosure quit_closure_;
};

class TestPlatform : public TestingPlatformSupport {
 public:
  TestPlatform() = default;
  ~TestPlatform() override = default;

  void CreateMockWebAudioDevice(float context_sample_rate, int buffer_size) {
    webaudio_device_ =
        std::make_unique<MockWebAudioDevice>(context_sample_rate, buffer_size);
  }

  std::unique_ptr<WebAudioDevice> CreateAudioDevice(
      const WebAudioSinkDescriptor& sink_descriptor,
      unsigned number_of_output_channels,
      const WebAudioLatencyHint& latency_hint,
      std::optional<float> context_sample_rate,
      media::AudioRendererSink::RenderCallback*) override {
    CHECK(webaudio_device_)
        << "CreateMockWebAudioDevice() must be called before each "
           "CreateAudioDevice() (via AudioDestination::Create).";
    return std::move(webaudio_device_);
  }

  double AudioHardwareSampleRate() override {
    return kDefaultHardwareSampleRate;
  }
  size_t AudioHardwareBufferSize() override {
    return kDefaultHardwareBufferSize;
  }
  unsigned AudioHardwareOutputChannels() override {
    return kDefaultHardwareOutputChannelNumber;
  }

  MockWebAudioDevice& web_audio_device() {
    CHECK(webaudio_device_)
        << "Finish setting up expectations before calling CreateAudioDevice "
           "(via AudioDestination::Create).";
    return *webaudio_device_;
  }

 private:
  std::unique_ptr<MockWebAudioDevice> webaudio_device_;
};

class AudioCallback : public AudioIOCallback {
 public:
  void Render(AudioBus* audio_bus,
              uint32_t frames_to_process,
              const AudioIOPosition&,
              const AudioCallbackMetric&,
              base::TimeDelta delay,
              const media::AudioGlitchInfo& glitch_info) override {
    audio_bus->Zero();
    frames_processed_ += frames_to_process;
    latencies_.push_back(delay);
    glitch_accumulator_.Add(glitch_info);
    render_call_count_++;
  }

  MOCK_METHOD(void, OnRenderError, (), (final));

  AudioCallback() = default;
  int frames_processed_ = 0;
  int render_call_count_ = 0;
  media::AudioGlitchInfo::Accumulator glitch_accumulator_;
  // Playout delay of each rendered quantum, in render order.
  std::vector<base::TimeDelta> latencies_;
};

// A custom TaskRunner that intercepts posted tasks and allows the test to
// control the execution flow. Specifically, it can block the calling thread
// (the audio thread) inside `PostDelayedTask` to simulate OS preemption/delay
// before the audio thread can enter `WaitMany` in `AudioDestination::Render`.
class InterceptingTaskRunner : public base::SingleThreadTaskRunner {
 public:
  InterceptingTaskRunner() = default;

  // Intercepts the task, signals `task_posted_event_` to notify the test,
  // and blocks the calling thread if `should_block_calling_thread_` is true.
  bool PostDelayedTask(const base::Location& from_here,
                       base::OnceClosure task,
                       base::TimeDelta delay) override {
    base::AutoLock auto_lock(lock_);
    tasks_.push_back(std::move(task));
    task_posted_event_.Signal();
    if (should_block_calling_thread_) {
      base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
      resume_calling_thread_event_.Wait();
    }
    return true;
  }

  bool PostNonNestableDelayedTask(const base::Location& from_here,
                                  base::OnceClosure task,
                                  base::TimeDelta delay) override {
    return PostDelayedTask(from_here, std::move(task), delay);
  }

  bool RunsTasksInCurrentSequence() const override { return true; }

  // Runs all currently intercepted tasks.
  void RunPendingTasks() {
    std::vector<base::OnceClosure> tasks_to_run;
    {
      base::AutoLock auto_lock(lock_);
      tasks_to_run.swap(tasks_);
    }
    for (auto& task : tasks_to_run) {
      std::move(task).Run();
    }
  }

  // Returns the number of intercepted tasks waiting to be run.
  size_t NumPendingTasks() const {
    base::AutoLock auto_lock(lock_);
    return tasks_.size();
  }

  // Enables or disables blocking the calling thread inside `PostDelayedTask`.
  void SetShouldBlockCallingThread(bool block) {
    should_block_calling_thread_ = block;
  }

  // Signals the calling thread to resume execution if it was blocked.
  void SignalResume() {
    resume_calling_thread_event_.Signal();
  }

  // Blocks the test main thread until a task is posted via `PostDelayedTask`.
  void WaitTaskPosted() {
    task_posted_event_.Wait();
    task_posted_event_.Reset();
  }

 private:
  ~InterceptingTaskRunner() override = default;

  mutable base::Lock lock_;
  std::vector<base::OnceClosure> tasks_ GUARDED_BY(lock_);
  base::WaitableEvent task_posted_event_;
  base::WaitableEvent resume_calling_thread_event_;
  bool should_block_calling_thread_ = false;
};

class AudioDestinationTest
    : public ::testing::TestWithParam<std::optional<float>> {
 public:
  scoped_refptr<AudioDestination> CreateAudioDestination(
      std::optional<float> context_sample_rate,
      WebAudioLatencyHint latency_hint) {
    // Assume the default audio device. (i.e. the empty string)
    WebAudioSinkDescriptor sink_descriptor(WebString(""), kFrameToken);
    const int channel_count =
        Platform::Current()->AudioHardwareOutputChannels();

    return AudioDestination::Create(callback_, sink_descriptor, channel_count,
                                    latency_hint, context_sample_rate,
                                    kWebAudioRenderQuantum);
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  AudioCallback callback_;
};

// This test verifies that resampling occurs correctly when the AudioContext's
// sample rate differs from the hardware's sample rate. We explicitly disable
// kWebAudioRemoveAudioDestinationResampler to ensure the resampler can be
// created.
TEST_P(AudioDestinationTest, ResamplingTest) {
  feature_list_.InitAndDisableFeature(
      features::kWebAudioRemoveAudioDestinationResampler);
  ScopedTestingPlatformSupport<TestPlatform> platform;
  platform->CreateMockWebAudioDevice(kDefaultHardwareSampleRate,
                                     kDefaultHardwareBufferSize);
  EXPECT_CALL(platform->web_audio_device(), Start).Times(1);
  EXPECT_CALL(platform->web_audio_device(), Stop).Times(1);

  scoped_refptr<AudioDestination> audio_destination = CreateAudioDestination(
      GetParam(),
      WebAudioLatencyHint(WebAudioLatencyHint::kCategoryInteractive));

  const int requested_frames = audio_destination->FramesPerBuffer();

  audio_destination->Start();
  audio_destination->Render(
      base::TimeDelta::Min(), base::TimeTicks::Now(), {},
      media::AudioBus::Create(kDefaultHardwareOutputChannelNumber,
                              requested_frames)
          .get());

  int scaled_requested_frames = requested_frames;

  // Check if resampling was performed and calculate the expected frame count.
  if (audio_destination->SampleRate() !=
      Platform::Current()->AudioHardwareSampleRate()) {
    // Resampler should be created when sample rates differ.
    EXPECT_NE(audio_destination->GetResamplerForTesting(), nullptr);

    // Calculate the scaled frame count based on the sample rate difference.
    scaled_requested_frames =
        std::ceil(requested_frames * audio_destination->SampleRate() /
                  Platform::Current()->AudioHardwareSampleRate());

    // The internal resampler requires media::SincResampler::KernelSize() / 2
    // more frames to flush the output. See sinc_resampler.cc for details.
    scaled_requested_frames +=
        media::SincResampler::KernelSizeFromRequestFrames(requested_frames) / 2;
  } else {
    // No resampler should be created when sample rates are the same.
    EXPECT_EQ(audio_destination->GetResamplerForTesting(), nullptr);
  }

  // Verify that the number of frames processed matches the expected count,
  // rounded up to the render quantum.
  const int expected_processed_frames =
      RoundUpToRenderQuantum(scaled_requested_frames);
  EXPECT_EQ(expected_processed_frames, callback_.frames_processed_);
}

TEST_P(AudioDestinationTest, GlitchAndDelay) {
  feature_list_.InitAndDisableFeature(
      features::kWebAudioRemoveAudioDestinationResampler);
  ScopedTestingPlatformSupport<TestPlatform> platform;
  platform->CreateMockWebAudioDevice(kDefaultHardwareSampleRate,
                                     kDefaultHardwareBufferSize);

  EXPECT_CALL(platform->web_audio_device(), Start).Times(1);
  EXPECT_CALL(platform->web_audio_device(), Stop).Times(1);

  scoped_refptr<AudioDestination> audio_destination = CreateAudioDestination(
      GetParam(),
      WebAudioLatencyHint(WebAudioLatencyHint::kCategoryInteractive));
  const int requested_frames = audio_destination->FramesPerBuffer();

  constexpr int kRenderCount = 3;

  auto glitches = std::to_array<media::AudioGlitchInfo>({
      {.duration = base::Milliseconds(120), .count = 3},
      {},
      {.duration = base::Milliseconds(20), .count = 1},
  });

  auto delays = std::to_array<base::TimeDelta>({
      base::Milliseconds(100),
      base::Milliseconds(90),
      base::Milliseconds(80),
  });

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || \
    BUILDFLAG(IS_WIN)
  // Desktop platforms bypass the priming delay in the output buffer.
  constexpr int priming_frames = 0;
#else
  // When creating the AudioDestination, some silence is added to the fifo to
  // prevent an underrun on the first callback. This contributes a constant
  // delay.
  const int priming_frames = RoundUpToRenderQuantum(requested_frames);
#endif
  const double hardware_sample_rate =
      Platform::Current()->AudioHardwareSampleRate();
  const auto priming_delay = media::AudioTimestampHelper::FramesToTime(
      priming_frames, hardware_sample_rate);
  const auto buffer_duration = media::AudioTimestampHelper::FramesToTime(
      requested_frames, hardware_sample_rate);

  auto audio_bus = media::AudioBus::Create(kDefaultHardwareOutputChannelNumber,
                                           requested_frames);

  audio_destination->Start();

  for (int i = 0; i < kRenderCount; ++i) {
    callback_.latencies_.clear();
    audio_destination->Render(delays[i], base::TimeTicks::Now(), glitches[i],
                              audio_bus.get());

    EXPECT_EQ(callback_.glitch_accumulator_.GetAndReset(), glitches[i]);

    ASSERT_FALSE(callback_.latencies_.empty());
    if (audio_destination->SampleRate() != hardware_sample_rate) {
      // The resampler can pull during any quantum in the callback buffer, and
      // its kernel adds a bit of delay.
      for (const auto latency : callback_.latencies_) {
        EXPECT_GE(latency, delays[i] + priming_delay);
        EXPECT_LE(latency, delays[i] + priming_delay + buffer_duration +
                               base::Milliseconds(1));
      }
    } else {
      ASSERT_EQ(callback_.latencies_.size(),
                static_cast<size_t>(requested_frames / kWebAudioRenderQuantum));
      for (size_t q = 0; q < callback_.latencies_.size(); ++q) {
        const auto quantum_offset = media::AudioTimestampHelper::FramesToTime(
            q * kWebAudioRenderQuantum, hardware_sample_rate);
        EXPECT_EQ(callback_.latencies_[q],
                  delays[i] + priming_delay + quantum_offset);
      }
    }
  }

  audio_destination->Stop();
}

// This test verifies that the AudioDestination resampler is correctly removed
// when the kWebAudioRemoveAudioDestinationResampler feature is enabled
// and WebAudioBypassOutputBuffering is also enabled.
TEST_P(AudioDestinationTest, ResamplerIsRemoved) {
  feature_list_.InitAndEnableFeature(
      features::kWebAudioRemoveAudioDestinationResampler);

  // Ideally we should have two separate test for WebAudioBypassOutputBuffering
  // enabled and disabled. The difference here is the
  // `expected_processed_frames` will be different. In FIFO non-bypass case the
  // buffer is primed so expected processed frames will need to account for
  // that. But considering that `WebAudioBypassOutputBuffering` is soon to be
  // default, we only add the bypass buffer enabled test here.
  blink::WebRuntimeFeatures::EnableFeatureFromString(
      "WebAudioBypassOutputBuffering", true);

  float context_sample_rate = GetParam().value_or(kDefaultHardwareSampleRate);

  // Use a non-default buffer size (kFakeScaledSinkBufferSize) to confirm it's
  // correctly applied in AudioDestination. The specific value of
  // kFakeScaledSinkBufferSize is unimportant, as the scaling calculations are
  // verified in RendererWebAudioDeviceImplBufferSizeTest. This test
  // focuses on ensuring the resampler is not created, allowing us to use the
  // original request frames (kFakeScaledSinkBufferSize) when calculating
  // expected_processed_frames.
  constexpr int kFakeScaledSinkBufferSize = 399;

  ScopedTestingPlatformSupport<TestPlatform> platform;
  platform->CreateMockWebAudioDevice(context_sample_rate,
                                     kFakeScaledSinkBufferSize);
  EXPECT_CALL(platform->web_audio_device(), Start).Times(1);
  EXPECT_CALL(platform->web_audio_device(), Stop).Times(1);

  scoped_refptr<AudioDestination> audio_destination = CreateAudioDestination(
      GetParam(),
      WebAudioLatencyHint(WebAudioLatencyHint::kCategoryInteractive));

  EXPECT_EQ(nullptr, audio_destination->GetResamplerForTesting());

  audio_destination->Start();
  audio_destination->Render(
      base::TimeDelta::Min(), base::TimeTicks::Now(), {},
      media::AudioBus::Create(
          Platform::Current()->AudioHardwareOutputChannels(),
          kFakeScaledSinkBufferSize)
          .get());

  // Calculate the expected number of processed frames, rounded up to the render
  // quantum.
  int expected_processed_frames =
      RoundUpToRenderQuantum(audio_destination->FramesPerBuffer());
  EXPECT_EQ(callback_.frames_processed_, expected_processed_frames);
}

INSTANTIATE_TEST_SUITE_P(/* no label */,
                         AudioDestinationTest,
                         ::testing::Values(std::optional<float>(),
                                           8000,
                                           24000,
                                           44100,
                                           48000,
                                           384000));

TEST_F(AudioDestinationTest, NoUnderrunsWithOutputBufferBypass) {
  // Test that calling Render() after the destination is stopped will not
  // generate underruns when the destination is in output buffer bypass mode.
  blink::WebRuntimeFeatures::EnableFeatureFromString(
      "WebAudioBypassOutputBuffering", true);
  ScopedTestingPlatformSupport<TestPlatform> platform;
  platform->CreateMockWebAudioDevice(kDefaultHardwareSampleRate,
                                     kDefaultHardwareBufferSize);

  const std::optional<float> context_sample_rate = 44100;
  scoped_refptr<AudioDestination> audio_destination = CreateAudioDestination(
      context_sample_rate,
      WebAudioLatencyHint(WebAudioLatencyHint::kCategoryInteractive));

  auto audio_bus = media::AudioBus::Create(
      Platform::Current()->AudioHardwareOutputChannels(),
      audio_destination->FramesPerBuffer());

  audio_destination->Start();
  audio_destination->Render(base::Milliseconds(90), base::TimeTicks::Now(),
                            media::AudioGlitchInfo(), audio_bus.get());
  audio_destination->Stop();
  audio_destination->Render(base::Milliseconds(90), base::TimeTicks::Now(),
                            media::AudioGlitchInfo(), audio_bus.get());

  EXPECT_EQ((audio_destination->GetPushPullFIFOStateForTest()).overflow_count,
            unsigned{0});
  EXPECT_EQ((audio_destination->GetPushPullFIFOStateForTest()).underflow_count,
            unsigned{0});
}

// Verifies that orphaned render tasks posted to the worklet thread before the
// destination is stopped do not trigger premature wakeup or unexpected
// terminations when the destination is restarted.
TEST_F(AudioDestinationTest, BypassOutputBufferingOrphanedTask) {
  base::test::TaskEnvironment task_environment;
  blink::WebRuntimeFeatures::EnableFeatureFromString(
      "WebAudioBypassOutputBuffering", true);
  ScopedTestingPlatformSupport<TestPlatform> platform;
  platform->CreateMockWebAudioDevice(kDefaultHardwareSampleRate,
                                     kDefaultHardwareBufferSize);

  // Configure mock device expectations. The mock Stop() must sleep to
  // simulate the real audio thread joining, preventing the stop event from
  // being reset before the simulated audio thread wakes up.
  EXPECT_CALL(platform->web_audio_device(), Start).Times(2);
  EXPECT_CALL(platform->web_audio_device(), Stop)
      .Times(2)
      .WillRepeatedly([]() {
        base::PlatformThread::Sleep(base::Milliseconds(250));
      });

  const std::optional<float> context_sample_rate = 44100;
  scoped_refptr<AudioDestination> audio_destination = CreateAudioDestination(
      context_sample_rate,
      WebAudioLatencyHint(WebAudioLatencyHint::kCategoryInteractive));

  // Use a TestSimpleTaskRunner for the worklet so we can control when tasks
  // run.
  auto worklet_task_runner =
      base::MakeRefCounted<base::TestSimpleTaskRunner>();
  audio_destination->SetWorkletTaskRunner(worklet_task_runner);

  auto audio_bus = media::AudioBus::Create(
      Platform::Current()->AudioHardwareOutputChannels(),
      audio_destination->FramesPerBuffer());

  // Start the destination.
  audio_destination->Start();

  // Run Render() on a separate simulated audio thread using NonMainThread.
  std::unique_ptr<NonMainThread> audio_thread =
      NonMainThread::CreateThread(
          ThreadCreationParams(ThreadType::kTestThread));

  base::WaitableEvent render_finished_event;

  // Post Render() to the audio thread. It will block in WaitMany() because
  // the worklet task runner hasn't executed the RequestRenderWait task yet.
  audio_thread->GetTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](scoped_refptr<AudioDestination> destination,
             media::AudioBus* bus, base::WaitableEvent* event) {
            destination->Render(base::Milliseconds(90), base::TimeTicks::Now(),
                                media::AudioGlitchInfo(), bus);
            event->Signal();
          },
          audio_destination, audio_bus.get(), &render_finished_event));

  // Give the audio thread a moment to block.
  base::PlatformThread::Sleep(base::Milliseconds(250));

  // Verify that the task has been posted to the worklet task runner.
  EXPECT_EQ(worklet_task_runner->NumPendingTasks(), 1u);

  // Now, call Stop() on the main thread. This will signal the stop event,
  // causing the audio thread's Render() call to unblock and return.
  audio_destination->Stop();

  // Wait for the audio thread to finish the Render() call.
  render_finished_event.Wait();

  // The orphaned task is still in the worklet_task_runner queue.
  EXPECT_EQ(worklet_task_runner->NumPendingTasks(), 1u);

  // Now, restart the destination.
  audio_destination->SetWorkletTaskRunner(worklet_task_runner);
  audio_destination->Start();

  base::WaitableEvent second_render_finished_event;

  // Post a new Render() call to the audio thread.
  audio_thread->GetTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](scoped_refptr<AudioDestination> destination,
             media::AudioBus* bus, base::WaitableEvent* event) {
            destination->Render(base::Milliseconds(90), base::TimeTicks::Now(),
                                media::AudioGlitchInfo(), bus);
            event->Signal();
          },
          audio_destination, audio_bus.get(), &second_render_finished_event));

  // Give it a moment to block the audio thread.
  base::PlatformThread::Sleep(base::Milliseconds(250));

  // The queue now contains:
  // 1. The orphaned task from the previous session.
  // 2. The new task from the second Render() call.
  EXPECT_EQ(worklet_task_runner->NumPendingTasks(), 2u);

  // Run the pending tasks.
  // - Without the fix: The orphaned task runs, executes RequestRenderWait,
  //   and signals the wait event. This wakes up the audio thread early,
  //   which finds insufficient frames in the FIFO and crashes (CHECK_GE).
  // - With the fix: The orphaned task detects the session ID mismatch and
  //   discards itself without signaling. Then the new task runs, renders
  //   frames, and signals the event, allowing Render() to complete safely.
  worklet_task_runner->RunPendingTasks();

  // Wait for the audio thread to complete the second Render().
  second_render_finished_event.Wait();

  // Verify that only the second session's task executed.
  // - Without the fix: 8 renders (orphaned task + new task,
  //   each doing 4 quantums).
  // - With the fix: 4 renders (only new task, doing 4 quantums).
  EXPECT_EQ(callback_.render_call_count_, 4);

  // Clean up.
  audio_destination->Stop();
}

// Verifies that the audio thread does not block indefinitely when a
// pause/resume cycle occurs immediately after a render task is posted,
// but before the audio thread enters WaitMany().
//
// The "indefinite hang" (thread leak) is the root cause of the CHECK crash
// reported in crbug.com/528653884. When the audio thread leaks and blocks in
// WaitMany(), it remains alive. During a subsequent session, it wakes up
// unexpectedly when the new task signals the shared wait event, consumes the
// FIFO frames, and leaves the new thread to wake up on Stop() and encounter a
// CHECK crash due to an empty FIFO and no stop state propagation.
//
// This test ensures that the audio thread is correctly unblocked (and does not
// hang) when the in-flight task is discarded due to a session ID mismatch.
TEST_F(AudioDestinationTest,
       BypassOutputBufferingPauseResumeRaceDeterministic) {
  base::test::TaskEnvironment task_environment;
  blink::WebRuntimeFeatures::EnableFeatureFromString(
      "WebAudioBypassOutputBuffering", true);
  ScopedTestingPlatformSupport<TestPlatform> platform;
  platform->CreateMockWebAudioDevice(kDefaultHardwareSampleRate,
                                     kDefaultHardwareBufferSize);

  EXPECT_CALL(platform->web_audio_device(), Start).Times(1);
  EXPECT_CALL(platform->web_audio_device(), Pause).Times(1);
  EXPECT_CALL(platform->web_audio_device(), Resume).Times(1);
  EXPECT_CALL(platform->web_audio_device(), Stop).Times(1);

  const std::optional<float> context_sample_rate = 44100;
  scoped_refptr<AudioDestination> audio_destination = CreateAudioDestination(
      context_sample_rate,
      WebAudioLatencyHint(WebAudioLatencyHint::kCategoryInteractive));

  auto intercepting_task_runner =
      base::MakeRefCounted<InterceptingTaskRunner>();
  audio_destination->SetWorkletTaskRunner(intercepting_task_runner);

  auto audio_bus = media::AudioBus::Create(
      Platform::Current()->AudioHardwareOutputChannels(),
      audio_destination->FramesPerBuffer());

  // Start the destination.
  audio_destination->Start();

  std::unique_ptr<NonMainThread> audio_thread =
      NonMainThread::CreateThread(
          ThreadCreationParams(ThreadType::kTestThread));

  base::WaitableEvent render_finished_event;

  // Instruct the task runner to block the audio thread when it posts the task.
  intercepting_task_runner->SetShouldBlockCallingThread(true);

  // Post Render on the audio thread. It will block inside the TaskRunner's
  // PostDelayedTask before it can return to Render() and enter WaitMany().
  audio_thread->GetTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](scoped_refptr<AudioDestination> destination,
             media::AudioBus* bus, base::WaitableEvent* event) {
            destination->Render(base::Milliseconds(90), base::TimeTicks::Now(),
                                media::AudioGlitchInfo(), bus);
            event->Signal();
          },
          audio_destination, audio_bus.get(), &render_finished_event));

  // Wait until the audio thread has posted the task (and is now blocked inside
  // PostDelayedTask).
  intercepting_task_runner->WaitTaskPosted();

  // Now, pause the destination. This signals the stop event and increments the
  // session ID.
  audio_destination->Pause();

  // Resume the destination. This resets the stop event and increments the
  // session ID again.
  audio_destination->Resume();

  // Let the audio thread resume. It will return from PostDelayedTask and enter
  // WaitMany() inside Render().
  intercepting_task_runner->SignalResume();

  // Wait a moment to ensure the audio thread has entered WaitMany().
  base::PlatformThread::Sleep(base::Milliseconds(100));

  // The queue now contains the orphaned task from the first session
  // (before the pause/resume).
  EXPECT_EQ(intercepting_task_runner->NumPendingTasks(), 1u);

  // Run the pending tasks.
  // - Without the fix: The orphaned task runs, sees the session ID mismatch,
  //   and returns early without signaling output_buffer_bypass_wait_event_.
  //   The audio thread remains blocked in WaitMany() forever
  //   (test hangs/fails).
  // - With the fix: Resume() has already signaled the event, allowing the
  //   audio thread to wake up, detect the session mismatch, set
  //   is_state_change_underrun_in_bypass_mode_ = true, and return safely.
  //   The orphaned task runs here and discards itself without signaling.
  intercepting_task_runner->RunPendingTasks();

  // The Render() call should finish promptly.
  render_finished_event.Wait();

  // Clean up.
  audio_destination->Stop();
}

TEST_F(AudioDestinationTest, SetWorkletTaskRunnerRestartsDevice) {
  ScopedTestingPlatformSupport<TestPlatform> platform;
  platform->CreateMockWebAudioDevice(kDefaultHardwareSampleRate,
                                     kDefaultHardwareBufferSize);
  {
    ::testing::InSequence sequence;
    EXPECT_CALL(platform->web_audio_device(), Start);
    EXPECT_CALL(platform->web_audio_device(), Stop);
    EXPECT_CALL(platform->web_audio_device(), Start);
    EXPECT_CALL(platform->web_audio_device(), Stop);
  }

  scoped_refptr<AudioDestination> audio_destination = CreateAudioDestination(
      kDefaultHardwareSampleRate,
      WebAudioLatencyHint(WebAudioLatencyHint::kCategoryInteractive));
  auto worklet_task_runner = base::MakeRefCounted<base::TestSimpleTaskRunner>();

  audio_destination->Start();
  audio_destination->SetWorkletTaskRunner(worklet_task_runner);
  EXPECT_TRUE(audio_destination->IsPlaying());

  // Setting the same task runner again is a no-op.
  audio_destination->SetWorkletTaskRunner(worklet_task_runner);

  audio_destination->Stop();
}

TEST_F(AudioDestinationTest, SetWorkletTaskRunnerAppliesOnResume) {
  ScopedWebAudioBypassOutputBufferingForTest bypass_output_buffering(false);
  ScopedTestingPlatformSupport<TestPlatform> platform;
  platform->CreateMockWebAudioDevice(kDefaultHardwareSampleRate,
                                     kDefaultHardwareBufferSize);
  EXPECT_CALL(platform->web_audio_device(), Resume).Times(0);
  {
    ::testing::InSequence sequence;
    EXPECT_CALL(platform->web_audio_device(), Start);
    EXPECT_CALL(platform->web_audio_device(), Pause);
    EXPECT_CALL(platform->web_audio_device(), Stop);
    EXPECT_CALL(platform->web_audio_device(), Start);
    EXPECT_CALL(platform->web_audio_device(), Stop);
  }

  scoped_refptr<AudioDestination> audio_destination = CreateAudioDestination(
      kDefaultHardwareSampleRate,
      WebAudioLatencyHint(WebAudioLatencyHint::kCategoryInteractive));
  auto worklet_task_runner = base::MakeRefCounted<base::TestSimpleTaskRunner>();
  auto audio_bus = media::AudioBus::Create(
      Platform::Current()->AudioHardwareOutputChannels(),
      audio_destination->FramesPerBuffer());

  audio_destination->Start();
  audio_destination->Pause();
  audio_destination->SetWorkletTaskRunner(worklet_task_runner);
  audio_destination->SetWorkletTaskRunner(worklet_task_runner);
  EXPECT_FALSE(audio_destination->IsPlaying());
  audio_destination->Render(base::TimeDelta(), base::TimeTicks::Now(), {},
                            audio_bus.get());
  EXPECT_FALSE(worklet_task_runner->HasPendingTask());

  audio_destination->Resume();
  EXPECT_TRUE(audio_destination->IsPlaying());
  audio_destination->Render(base::TimeDelta(), base::TimeTicks::Now(), {},
                            audio_bus.get());
  EXPECT_TRUE(worklet_task_runner->HasPendingTask());

  audio_destination->Stop();
  worklet_task_runner->ClearPendingTasks();
}

TEST_F(AudioDestinationTest, SetWorkletTaskRunnerClearedOnStop) {
  ScopedWebAudioBypassOutputBufferingForTest bypass_output_buffering(false);
  ScopedTestingPlatformSupport<TestPlatform> platform;
  platform->CreateMockWebAudioDevice(kDefaultHardwareSampleRate,
                                     kDefaultHardwareBufferSize);
  EXPECT_CALL(platform->web_audio_device(), Start).Times(2);
  EXPECT_CALL(platform->web_audio_device(), Pause).Times(2);
  EXPECT_CALL(platform->web_audio_device(), Resume).Times(1);
  EXPECT_CALL(platform->web_audio_device(), Stop).Times(2);

  scoped_refptr<AudioDestination> audio_destination = CreateAudioDestination(
      kDefaultHardwareSampleRate,
      WebAudioLatencyHint(WebAudioLatencyHint::kCategoryInteractive));
  auto worklet_task_runner = base::MakeRefCounted<base::TestSimpleTaskRunner>();
  auto audio_bus = media::AudioBus::Create(
      Platform::Current()->AudioHardwareOutputChannels(),
      audio_destination->FramesPerBuffer());

  audio_destination->Start();
  audio_destination->Pause();
  audio_destination->SetWorkletTaskRunner(worklet_task_runner);
  audio_destination->Stop();

  audio_destination->Start();
  audio_destination->Pause();
  audio_destination->Resume();
  audio_destination->Render(base::TimeDelta(), base::TimeTicks::Now(), {},
                            audio_bus.get());
  EXPECT_FALSE(worklet_task_runner->HasPendingTask());

  audio_destination->Stop();
  worklet_task_runner->ClearPendingTasks();
}

TEST_F(AudioDestinationTest, DestructOnMainThread) {
  base::test::TaskEnvironment task_environment;
  ScopedTestingPlatformSupport<TestPlatform> platform;
  platform->CreateMockWebAudioDevice(kDefaultHardwareSampleRate,
                                     kDefaultHardwareBufferSize);

  base::RunLoop run_loop;

  // We expect the mock device (and thus AudioDestination) to be destroyed
  // on the main thread.
  platform->web_audio_device().ExpectDestructionOnThread(
      base::PlatformThread::CurrentId());
  platform->web_audio_device().SetQuitClosure(run_loop.QuitClosure());

  scoped_refptr<AudioDestination> audio_destination = CreateAudioDestination(
      44100, WebAudioLatencyHint(WebAudioLatencyHint::kCategoryInteractive));

  std::unique_ptr<NonMainThread> background_thread =
      NonMainThread::CreateThread(
          ThreadCreationParams(ThreadType::kTestThread));

  base::WaitableEvent release_done;

  // Post a task to background thread to hold a reference.
  background_thread->GetTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](scoped_refptr<AudioDestination> destination,
             base::WaitableEvent* event) {
            // Keep the reference until main thread releases its reference.
            // We use the event to coordinate.
            event->Wait();
            // destination goes out of scope here, releasing the last reference
            // on the background thread.
          },
          audio_destination, &release_done));

  // Release the main thread reference.
  audio_destination = nullptr;

  // Signal the background thread to release its reference.
  release_done.Signal();

  // Wait for the background thread to finish task execution.
  // This ensures the release has happened.
  background_thread.reset();

  // Run the loop. It will be quit when MockWebAudioDevice is destroyed on the
  // main thread.
  run_loop.Run();
}

// Covers sink switches where the two devices run at different sample rates
// while the context rate stays fixed, as with resampling sinks on Android.
class AudioDestinationTransferElapsedFramesTest : public AudioDestinationTest {
 protected:
  static constexpr float kContextSampleRate = 48000;
  static constexpr float kLowDeviceSampleRate = 44100;
  static constexpr float kHighDeviceSampleRate = 48000;
  // 147 @ 44.1 kHz and 160 @ 48 kHz both span 1/300 s (3 callbacks = 10 ms).
  static constexpr int kLowCommensurateBufferSize = 147;
  static constexpr int kHighCommensurateBufferSize = 160;
  // Non-tie counts whose exact scaled values (18.5034 and 39.50625) round up.
  static constexpr int kLowNonCommensurateBufferSize = 17;
  static constexpr int kHighNonCommensurateBufferSize = 43;

  void SetUp() override {
    feature_list_.InitAndDisableFeature(
        features::kWebAudioRemoveAudioDestinationResampler);
  }

  scoped_refptr<AudioDestination> CreateDestination(float device_sample_rate,
                                                    int device_buffer_size) {
    platform_->CreateMockWebAudioDevice(device_sample_rate, device_buffer_size);
    EXPECT_CALL(platform_->web_audio_device(), Start)
        .Times(::testing::AtMost(1));
    EXPECT_CALL(platform_->web_audio_device(), Stop)
        .Times(::testing::AtMost(1));
    return CreateAudioDestination(
        kContextSampleRate,
        WebAudioLatencyHint(WebAudioLatencyHint::kCategoryInteractive));
  }

  void RenderCallbacksAndStop(AudioDestination& destination,
                              int callback_count) {
    auto audio_bus = media::AudioBus::Create(
        kDefaultHardwareOutputChannelNumber, destination.FramesPerBuffer());
    destination.Start();
    for (int i = 0; i < callback_count; ++i) {
      destination.Render(base::TimeDelta(), base::TimeTicks::Now(), {},
                         audio_bus.get());
    }
    destination.Stop();
  }

  ScopedTestingPlatformSupport<TestPlatform> platform_;
};

TEST_F(AudioDestinationTransferElapsedFramesTest, RescalesAcrossRateChanges) {
  scoped_refptr<AudioDestination> first =
      CreateDestination(kLowDeviceSampleRate, kLowCommensurateBufferSize);
  RenderCallbacksAndStop(*first, 3);
  ASSERT_EQ(first->FramesElapsed(), 441u);

  scoped_refptr<AudioDestination> second =
      CreateDestination(kHighDeviceSampleRate, kHighCommensurateBufferSize);
  second->TransferElapsedFramesFrom(first);
  EXPECT_EQ(second->FramesElapsed(), 480u);

  RenderCallbacksAndStop(*second, 3);
  ASSERT_EQ(second->FramesElapsed(), 960u);

  scoped_refptr<AudioDestination> third =
      CreateDestination(kLowDeviceSampleRate, kLowCommensurateBufferSize);
  third->TransferElapsedFramesFrom(second);
  EXPECT_EQ(third->FramesElapsed(), 882u);
}

TEST_F(AudioDestinationTransferElapsedFramesTest, RoundsToNearestFrame) {
  scoped_refptr<AudioDestination> low =
      CreateDestination(kLowDeviceSampleRate, kLowNonCommensurateBufferSize);
  RenderCallbacksAndStop(*low, 1);
  scoped_refptr<AudioDestination> high =
      CreateDestination(kHighDeviceSampleRate, kHighCommensurateBufferSize);
  high->TransferElapsedFramesFrom(low);
  EXPECT_EQ(high->FramesElapsed(), 19u);

  scoped_refptr<AudioDestination> next_high =
      CreateDestination(kHighDeviceSampleRate, kHighNonCommensurateBufferSize);
  RenderCallbacksAndStop(*next_high, 1);
  scoped_refptr<AudioDestination> next_low =
      CreateDestination(kLowDeviceSampleRate, kLowCommensurateBufferSize);
  next_low->TransferElapsedFramesFrom(next_high);
  EXPECT_EQ(next_low->FramesElapsed(), 40u);
}

TEST_F(AudioDestinationTransferElapsedFramesTest, SameRateAndZeroFrames) {
  scoped_refptr<AudioDestination> previous = CreateDestination(
      media::limits::kMaxSampleRate, kHighNonCommensurateBufferSize);
  scoped_refptr<AudioDestination> next = CreateDestination(
      media::limits::kMaxSampleRate, kHighNonCommensurateBufferSize);

  next->TransferElapsedFramesFrom(previous);
  EXPECT_EQ(next->FramesElapsed(), 0u);

  RenderCallbacksAndStop(*previous, 1);
  ASSERT_EQ(previous->FramesElapsed(), 43u);
  next->TransferElapsedFramesFrom(previous);
  EXPECT_EQ(next->FramesElapsed(), 43u);
}

class AudioDestinationSmallRenderQuantumTest
    : public ::testing::TestWithParam<unsigned> {};

TEST_P(AudioDestinationSmallRenderQuantumTest, Resampling) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kWebAudioRemoveAudioDestinationResampler);
  ScopedTestingPlatformSupport<TestPlatform> platform;
  platform->CreateMockWebAudioDevice(kDefaultHardwareSampleRate,
                                     kDefaultHardwareBufferSize);
  EXPECT_CALL(platform->web_audio_device(), Start).Times(1);
  EXPECT_CALL(platform->web_audio_device(), Stop).Times(1);

  WebAudioSinkDescriptor sink_descriptor(WebString(""), kFrameToken);
  const int channel_count = Platform::Current()->AudioHardwareOutputChannels();

  AudioCallback callback;
  const unsigned quantum = GetParam();
  scoped_refptr<AudioDestination> destination = AudioDestination::Create(
      callback, sink_descriptor, channel_count,
      // Pick an unusual context sample rate to force resampling regardless of
      // platform-default hardware sample rate.
      WebAudioLatencyHint(WebAudioLatencyHint::kCategoryInteractive), 40000.0f,
      quantum);
  ASSERT_NE(destination, nullptr);
  EXPECT_NE(destination->GetResamplerForTesting(), nullptr);

  destination->Start();
  auto audio_bus =
      media::AudioBus::Create(channel_count, destination->FramesPerBuffer());
  destination->Render(base::TimeDelta::Min(), base::TimeTicks::Now(), {},
                      audio_bus.get());
  destination->Stop();
}

INSTANTIATE_TEST_SUITE_P(AudioDestinationSmallRenderQuantumTest,
                         AudioDestinationSmallRenderQuantumTest,
                         ::testing::Values(1u, 16u, 32u, 48u, 64u));

}  // namespace

}  // namespace blink

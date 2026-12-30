// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/audio/win/audio_low_latency_input_win.h"

#include <objbase.h>

#include <windows.h>

#include <endpointvolume.h>
#include <ksmedia.h>
#include <mmsystem.h>
#include <stddef.h>
#include <stdint.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/environment.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "base/win/scoped_com_initializer.h"
#include "media/audio/audio_device_description.h"
#include "media/audio/audio_device_info_accessor_for_tests.h"
#include "media/audio/audio_features.h"
#include "media/audio/audio_input_stream_data_interceptor.h"
#include "media/audio/audio_io.h"
#include "media/audio/audio_manager.h"
#include "media/audio/audio_unittest_util.h"
#include "media/audio/test_audio_thread.h"
#include "media/audio/win/core_audio_util_win.h"
#include "media/audio/win/test_support/fake_iaudio_client.h"
#include "media/audio/win/test_support/fake_imm_device.h"
#include "media/audio/win/test_support/fake_win_wasapi_environment.h"
#include "media/audio/win/test_support/wasapi_test_error_code.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_sample_types.h"
#include "media/base/channel_layout.h"
#include "media/base/channel_mixer.h"
#include "media/base/limits.h"
#include "media/base/media_switches.h"
#include "media/base/seekable_buffer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;
using ::testing::AnyNumber;
using ::testing::AtLeast;
using ::testing::DoAll;
using ::testing::Eq;
using ::testing::Gt;
using ::testing::IsFalse;
using ::testing::IsTrue;
using ::testing::NotNull;

namespace media {

using Error = AudioInputStream::AudioInputCallback::Error;

namespace {

constexpr char kMockApplicationLoopbackDeviceId[] = "applicationLoopback:12345";
// When opening a WASAPIAudioInputStream for application loopback capture, it's
// necessary to wait for the activation to complete. This short timeout is used
// to avoid long waits in the timeout test cases.
constexpr base::TimeDelta kShortAsyncActivationTimeoutMs =
    base::Milliseconds(10);

constexpr int kSampleRate44kHz = 44100;
constexpr int kSampleRate48kHz = 48000;

void LogCallbackDummy(const std::string& /* message */) {}

}  // namespace

ACTION_P4(CheckCountAndPostQuitTask, count, limit, task_runner, quit_closure) {
  if (++*count >= limit)
    task_runner->PostTask(FROM_HERE, quit_closure);
}

void FlushTaskRunner(scoped_refptr<base::SingleThreadTaskRunner> task_runner) {
  if (!task_runner->BelongsToCurrentThread()) {
    base::RunLoop run_loop;
    task_runner->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                  run_loop.QuitClosure());
    run_loop.Run();
  }
}

class MockAudioInputCallback : public AudioInputStream::AudioInputCallback {
 public:
  MOCK_METHOD(void,
              OnData,
              (const AudioBus* src,
               base::TimeTicks capture_time,
               double volume,
               const AudioGlitchInfo& glitch_info),
              (override));
  MOCK_METHOD(void, OnError, (Error), (override));
};

class FakeAudioInputCallback : public AudioInputStream::AudioInputCallback {
 public:
  FakeAudioInputCallback()
      : num_received_audio_frames_(0),
        data_event_(base::WaitableEvent::ResetPolicy::AUTOMATIC,
                    base::WaitableEvent::InitialState::NOT_SIGNALED),
        error_event_(base::WaitableEvent::ResetPolicy::AUTOMATIC,
                     base::WaitableEvent::InitialState::NOT_SIGNALED),
        error_(false) {}

  FakeAudioInputCallback(const FakeAudioInputCallback&) = delete;
  FakeAudioInputCallback& operator=(const FakeAudioInputCallback&) = delete;

  bool error() const { return error_.load(); }
  std::optional<Error> last_error_code() const { return last_error_code_; }
  int num_callbacks() const { return num_callbacks_; }
  int num_received_audio_frames() const { return num_received_audio_frames_; }

  // Waits until OnData() is called on another thread.
  void WaitForData() { data_event_.Wait(); }

  // Waits until OnError() is called on another thread.
  void WaitForError() { error_event_.Wait(); }

  // Waits for OnData() to be called on another thread.
  // Returns true if the event is signaled, false if it times out.
  bool WaitForDataWithTimeout(base::TimeDelta timeout) {
    return data_event_.TimedWait(timeout);
  }

  void OnData(const AudioBus* src,
              base::TimeTicks capture_time,
              double volume,
              const AudioGlitchInfo& glitch_info) override {
    EXPECT_GE(capture_time, base::TimeTicks());
    num_callbacks_++;
    num_received_audio_frames_ += src->frames();
    data_event_.Signal();
  }

  void OnError(Error error_code) override {
    last_error_code_ = error_code;
    error_.store(true);
    if (!error_event_.IsSignaled()) {
      error_event_.Signal();
    }
  }

 private:
  int num_callbacks_ = 0;
  int num_received_audio_frames_;
  base::WaitableEvent data_event_;
  base::WaitableEvent error_event_;
  std::atomic<bool> error_;
  std::optional<Error> last_error_code_;
};

// FakeAudioInputCallback that runs a caller-supplied check on every OnData().
class CheckingAudioInputCallback : public FakeAudioInputCallback {
 public:
  explicit CheckingAudioInputCallback(
      base::RepeatingCallback<void(const AudioBus*)> check_callback)
      : check_callback_(std::move(check_callback)) {}

  // FakeAudioInputCallback:
  void OnData(const AudioBus* src,
              base::TimeTicks capture_time,
              double volume,
              const AudioGlitchInfo& glitch_info) override {
    check_callback_.Run(src);
    FakeAudioInputCallback::OnData(src, capture_time, volume, glitch_info);
  }

 private:
  base::RepeatingCallback<void(const AudioBus*)> check_callback_;
};

class FakeAudioOutputCallback : public AudioOutputStream::AudioSourceCallback {
 public:
  FakeAudioOutputCallback()
      : num_rendered_audio_frames_(0),
        data_event_(base::WaitableEvent::ResetPolicy::AUTOMATIC,
                    base::WaitableEvent::InitialState::NOT_SIGNALED),
        error_(false) {}

  FakeAudioOutputCallback(const FakeAudioOutputCallback&) = delete;
  FakeAudioOutputCallback& operator=(const FakeAudioOutputCallback&) = delete;

  bool error() const { return error_; }
  int num_callbacks() const { return num_callbacks_; }
  int num_rendered_audio_frames() const { return num_rendered_audio_frames_; }

  // Waits until OnMoreData() is called on another thread.
  void WaitForMoreData() { data_event_.Wait(); }

  int OnMoreData(base::TimeDelta delay,
                 base::TimeTicks delay_timestamp,
                 const AudioGlitchInfo& glitch_info,
                 AudioBus* dest) override {
    num_callbacks_++;
    num_rendered_audio_frames_ += dest->frames();
    dest->Zero();
    data_event_.Signal();
    return dest->frames();
  }

  void OnError(ErrorType type) override { error_ = true; }

 private:
  int num_callbacks_ = 0;
  int num_rendered_audio_frames_;
  base::WaitableEvent data_event_;
  bool error_;
};

// This audio sink implementation should be used for manual tests only since
// the recorded data is stored on a raw binary data file.
class WriteToFileAudioSink : public AudioInputStream::AudioInputCallback {
 public:
  // Allocate space for ~10 seconds of data @ 48kHz in stereo:
  // 2 bytes per sample, 2 channels, 10ms @ 48kHz, 10 seconds <=> 1920000 bytes.
  static constexpr size_t kMaxBufferSize = 2 * 2 * 480 * 100 * 10;

  explicit WriteToFileAudioSink(const char* file_name)
      : buffer_(0, kMaxBufferSize), bytes_to_write_(0) {
    base::FilePath file_path;
    EXPECT_TRUE(base::PathService::Get(base::DIR_EXE, &file_path));
    file_to_write_ = file_path.AppendASCII(file_name);
  }

  ~WriteToFileAudioSink() override {
    base::File file(file_to_write_,
                    base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
    size_t bytes_written = 0;
    while (bytes_written < bytes_to_write_) {
      // Stop writing if no more data is available.
      const base::span<const uint8_t> chunk = buffer_.GetCurrentChunk();
      bytes_written += chunk.size();
      if (chunk.empty()) {
        break;
      }

      // Write recorded data chunk to the file and prepare for next chunk.
      auto cur_bytes_written = file.WriteAtCurrentPos(chunk);
      if (!cur_bytes_written.has_value()) {
        DLOG(ERROR) << "Failed to write binary PCM data file.";
        break;
      }
      bytes_written += cur_bytes_written.value();
      buffer_.Seek(chunk.size());
    }
  }

  // AudioInputStream::AudioInputCallback implementation.
  void OnData(const AudioBus* src,
              base::TimeTicks capture_time,
              double volume,
              const AudioGlitchInfo& glitch_info) override {
    const int num_samples = src->frames() * src->channels();
    auto interleaved = base::HeapArray<int16_t>::Uninit(num_samples);
    src->ToInterleaved<SignedInt16SampleTypeTraits>(interleaved.as_span());

    // Store data data in a temporary buffer to avoid making blocking
    // fwrite() calls in the audio callback. The complete buffer will be
    // written to file in the destructor.
    const auto byte_span = base::as_bytes(interleaved.as_span());
    if (buffer_.Append(byte_span)) {
      bytes_to_write_ += byte_span.size();
    }
  }

  void OnError(Error error_code) override {}

 private:
  media::SeekableBuffer buffer_;
  base::FilePath file_to_write_;
  size_t bytes_to_write_;
};

static bool HasCoreAudioAndInputDevices(AudioManager* audio_man) {
  // The low-latency (WASAPI-based) version requires Windows Vista or higher.
  // TODO(henrika): note that we use Wave today to query the number of
  // existing input devices.
  return CoreAudioUtil::IsSupported() &&
         AudioDeviceInfoAccessorForTests(audio_man).HasAudioInputDevices();
}

// Convenience method which creates a default AudioInputStream object but
// also allows the user to modify the default settings.
class AudioInputStreamWrapper {
 public:
  explicit AudioInputStreamWrapper(AudioManager* audio_manager)
      : audio_man_(audio_manager) {
    EXPECT_TRUE(SUCCEEDED(CoreAudioUtil::GetPreferredAudioParameters(
        device_id_, false, &default_params_)));
    EXPECT_EQ(format(), AudioParameters::AUDIO_PCM_LOW_LATENCY);
    frames_per_buffer_ = default_params_.frames_per_buffer();
  }

  AudioInputStreamWrapper(AudioManager* audio_manager,
                          const AudioParameters& default_params)
      : audio_man_(audio_manager), default_params_(default_params) {
    EXPECT_EQ(format(), AudioParameters::AUDIO_PCM_LOW_LATENCY);
    frames_per_buffer_ = default_params_.frames_per_buffer();
  }

  AudioInputStreamWrapper(AudioManager* audio_manager,
                          const std::string& device_id)
      : audio_man_(audio_manager), device_id_(device_id) {
    EXPECT_TRUE(SUCCEEDED(CoreAudioUtil::GetPreferredAudioParameters(
        device_id_, false, &default_params_)));
    EXPECT_EQ(format(), AudioParameters::AUDIO_PCM_LOW_LATENCY);
    frames_per_buffer_ = default_params_.frames_per_buffer();
  }

  ~AudioInputStreamWrapper() {}

  // Creates AudioInputStream object using default parameters.
  AudioInputStream* Create() { return CreateInputStream(); }

  // Creates AudioInputStream object using non-default parameters where the
  // frame size is modified.
  AudioInputStream* Create(int frames_per_buffer) {
    frames_per_buffer_ = frames_per_buffer;
    return CreateInputStream();
  }

  AudioParameters::Format format() const { return default_params_.format(); }
  int channels() const {
    return ChannelLayoutToChannelCount(default_params_.channel_layout());
  }
  int sample_rate() const { return default_params_.sample_rate(); }
  int frames_per_buffer() const { return frames_per_buffer_; }
  std::string device_id() const { return device_id_; }

 private:
  AudioInputStream* CreateInputStream() {
    AudioParameters params = default_params_;
    params.set_frames_per_buffer(frames_per_buffer_);
    AudioInputStream* ais = audio_man_->MakeAudioInputStream(
        params, device_id_, base::BindRepeating(&LogCallbackDummy));
    EXPECT_TRUE(ais);
    return ais;
  }

  raw_ptr<AudioManager> audio_man_;
  AudioParameters default_params_;
  std::string device_id_ = AudioDeviceDescription::kDefaultDeviceId;
  int frames_per_buffer_;
};

// Convenience method which creates a default AudioInputStream object.
static AudioInputStream* CreateDefaultAudioInputStream(
    AudioManager* audio_manager) {
  AudioInputStreamWrapper aisw(audio_manager);
  AudioInputStream* ais = aisw.Create();
  return ais;
}

class ScopedAudioInputStream {
 public:
  ScopedAudioInputStream() : stream_(nullptr) {}
  explicit ScopedAudioInputStream(AudioInputStream* stream) : stream_(stream) {}

  ScopedAudioInputStream(const ScopedAudioInputStream&) = delete;
  ScopedAudioInputStream& operator=(const ScopedAudioInputStream&) = delete;

  ~ScopedAudioInputStream() {
    if (stream_)
      stream_->Close();
  }

  void Close() {
    if (stream_)
      stream_->Close();
    stream_ = nullptr;
  }

  AudioInputStream* operator->() { return stream_; }

  AudioInputStream* get() const { return stream_.get(); }

  void Reset(AudioInputStream* new_stream) {
    Close();
    stream_ = new_stream;
  }

 private:
  // TODO(crbug.com/377749732): Fix dangling pointer when used with
  // `AudioInputStreamDataInterceptor`.
  raw_ptr<AudioInputStream, DanglingUntriaged> stream_;
};

class ScopedAudioOutputStream {
 public:
  ScopedAudioOutputStream() : stream_(nullptr) {}
  explicit ScopedAudioOutputStream(AudioOutputStream* stream)
      : stream_(stream) {}

  ScopedAudioOutputStream(const ScopedAudioOutputStream&) = delete;
  ScopedAudioOutputStream& operator=(const ScopedAudioOutputStream&) = delete;

  ~ScopedAudioOutputStream() {
    if (stream_) {
      stream_->Close();
    }
  }

  void Close() {
    if (stream_) {
      stream_->Close();
    }
    stream_ = nullptr;
  }

  AudioOutputStream* operator->() { return stream_; }

  AudioOutputStream* get() const { return stream_; }

  void Reset(AudioOutputStream* new_stream) {
    Close();
    stream_ = new_stream;
  }

 private:
  raw_ptr<AudioOutputStream> stream_;
};

class WinAudioInputTest : public ::testing::Test {
 public:
  WinAudioInputTest() {
    audio_manager_ =
        AudioManager::CreateForTesting(std::make_unique<TestAudioThread>());
    // Ensure that the AudioManager's thread (TestAudioThread) has processed
    // its initial tasks posted during AudioManager::CreateForTesting.
    FlushTaskRunner(audio_manager_->GetTaskRunner());
  }
  ~WinAudioInputTest() override { audio_manager_->Shutdown(); }

 protected:
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<AudioManager> audio_manager_;
};

// Verify that we can retrieve the current hardware/mixing sample rate
// for all available input devices.
TEST_F(WinAudioInputTest, WASAPIAudioInputStreamHardwareSampleRate) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));

  // Retrieve a list of all available input devices.
  media::AudioDeviceDescriptions device_descriptions;
  AudioDeviceInfoAccessorForTests(audio_manager_.get())
      .GetAudioInputDeviceDescriptions(&device_descriptions);

  // Scan all available input devices and repeat the same test for all of them.
  for (const auto& device : device_descriptions) {
    // Retrieve the hardware sample rate given a specified audio input device.
    AudioParameters params;
    ASSERT_TRUE(SUCCEEDED(CoreAudioUtil::GetPreferredAudioParameters(
        device.unique_id, false, &params)));
    EXPECT_GE(params.sample_rate(), 0);
  }
}

// Test effects.
TEST_F(WinAudioInputTest, WASAPIAudioInputStreamEffects) {
  AudioDeviceInfoAccessorForTests device_info_accessor(audio_manager_.get());
  ABORT_AUDIO_TEST_IF_NOT(device_info_accessor.HasAudioInputDevices() &&
                          device_info_accessor.HasAudioOutputDevices() &&
                          CoreAudioUtil::IsSupported());

  // Retrieve a list of all available input devices.
  media::AudioDeviceDescriptions device_descriptions;
  device_info_accessor.GetAudioInputDeviceDescriptions(&device_descriptions);

  // No device should have any effects.
  for (const auto& device : device_descriptions) {
    AudioParameters params =
        device_info_accessor.GetInputStreamParameters(device.unique_id);
    EXPECT_EQ(params.effects(), AudioParameters::NO_EFFECTS);
  }

  // The two loopback devices are not included in the device description list
  // above. They should also have no effects.
  AudioParameters params = device_info_accessor.GetInputStreamParameters(
      AudioDeviceDescription::kLoopbackInputDeviceId);
  EXPECT_EQ(params.effects(), AudioParameters::NO_EFFECTS);

  params = device_info_accessor.GetInputStreamParameters(
      AudioDeviceDescription::kLoopbackWithMuteDeviceId);
  EXPECT_EQ(params.effects(), AudioParameters::NO_EFFECTS);
}

TEST_F(WinAudioInputTest,
       WASAPIAudioInputStreamLoopbackDevicesDoNotSupportSystemEffects) {
  AudioDeviceInfoAccessorForTests device_info_accessor(audio_manager_.get());
  ABORT_AUDIO_TEST_IF_NOT(device_info_accessor.HasAudioInputDevices() &&
                          CoreAudioUtil::IsSupported());

  base::HistogramTester histogram_tester;

  // Loopback devices do not support system effects when asked for its input
  // parameters.
  AudioParameters params = device_info_accessor.GetInputStreamParameters(
      AudioDeviceDescription::kLoopbackInputDeviceId);
  EXPECT_EQ(params.effects(), AudioParameters::NO_EFFECTS);
  histogram_tester.ExpectTotalCount(
      "Media.Audio.Capture.Win.VoiceProcessingEffects", 0);

  // Loopback devices do not support system effects when asked for its input
  // parameters even if we enable the system AEC flag.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kEnforceSystemEchoCancellation);
  params = device_info_accessor.GetInputStreamParameters(
      AudioDeviceDescription::kLoopbackInputDeviceId);
  EXPECT_EQ(params.effects(), AudioParameters::NO_EFFECTS);
  histogram_tester.ExpectTotalCount(
      "Media.Audio.Capture.Win.VoiceProcessingEffects", 0);

  // Loopback devices to not support system AEC when used as device for an
  // input stream even when the system AEC flag is enabled.
  ScopedAudioInputStream stream(audio_manager_->MakeAudioInputStream(
      params, AudioDeviceDescription::kLoopbackInputDeviceId,
      base::BindRepeating(&LogCallbackDummy)));
  EXPECT_EQ(stream->Open(), AudioInputStream::OpenOutcome::kSuccess);
  EXPECT_EQ(params.effects(), AudioParameters::NO_EFFECTS);
  histogram_tester.ExpectTotalCount(
      "Media.Audio.Capture.Win.VoiceProcessingEffects", 0);
}

class WinAudioInputSystemEffectsTest : public WinAudioInputTest {
 public:
  using AP = AudioParameters;
  WinAudioInputSystemEffectsTest()
      : device_info_accessor_(audio_manager_.get()),
        params_(device_info_accessor_.GetInputStreamParameters(
            AudioDeviceDescription::kDefaultDeviceId)) {
    feature_list_.InitAndEnableFeature(media::kEnforceSystemEchoCancellation);
  }

 protected:
  AudioDeviceInfoAccessorForTests device_info_accessor_;
  AudioParameters params_;
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(WinAudioInputSystemEffectsTest,
       ParameterMustContainEchoCancellationToEnableSystemEffects) {
  ABORT_AUDIO_TEST_IF_NOT(device_info_accessor_.HasAudioInputDevices() &&
                          CoreAudioUtil::IsSupported());

  base::HistogramTester histogram_tester;

  static constexpr int kEffectsWithoutAEC[] = {
      AP::NO_EFFECTS, AP::NOISE_SUPPRESSION, AP::AUTOMATIC_GAIN_CONTROL,
      AP::NOISE_SUPPRESSION | AP::AUTOMATIC_GAIN_CONTROL};

  // Emulate that the enumeration found an effect mask *without* AEC and create
  // an input stream based on that. None of these should trigger a
  // VoiceProcessingEffects histogram after the stream has been opened and
  // closed.
  for (const int& effect : kEffectsWithoutAEC) {
    params_.set_effects(effect);
    {
      ScopedAudioInputStream stream(audio_manager_->MakeAudioInputStream(
          params_, AudioDeviceDescription::kDefaultDeviceId,
          base::BindRepeating(&LogCallbackDummy)));
      ASSERT_THAT(stream.get(), NotNull());
      ASSERT_THAT(stream->Open(), Eq(AudioInputStream::OpenOutcome::kSuccess));
    }
    histogram_tester.ExpectTotalCount(
        "Media.Audio.Capture.Win.VoiceProcessingEffects", 0);
  }
}

TEST_F(WinAudioInputSystemEffectsTest,
       ParameterWithEchoCancellationShouldEnableSystemEffects) {
  ABORT_AUDIO_TEST_IF_NOT(device_info_accessor_.HasAudioInputDevices() &&
                          CoreAudioUtil::IsSupported());

  static constexpr int kEffectsWithAEC[] = {
      AP::ECHO_CANCELLER,
      AP::ECHO_CANCELLER | AP::AUTOMATIC_GAIN_CONTROL,
      AP::ECHO_CANCELLER | AP::NOISE_SUPPRESSION,
      AP::ECHO_CANCELLER | AP::AUTOMATIC_GAIN_CONTROL | AP::NOISE_SUPPRESSION,
  };

  // Emulate that the enumeration found an effect mask *with* AEC and create
  // an input stream based on that. All of these effect masks should trigger a
  // VoiceProcessingEffects histogram after the stream has been opened and
  // closed. The exact count can't be predicted.
  for (const int& effect : kEffectsWithAEC) {
    base::HistogramTester histogram_tester;
    params_.set_effects(effect);
    {
      ScopedAudioInputStream stream(audio_manager_->MakeAudioInputStream(
          params_, AudioDeviceDescription::kDefaultDeviceId,
          base::BindRepeating(&LogCallbackDummy)));
      ASSERT_THAT(stream.get(), NotNull());
      ASSERT_THAT(stream->Open(), Eq(AudioInputStream::OpenOutcome::kSuccess));
    }
    EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                    "Media.Audio.Capture.Win.VoiceProcessingEffects"),
                ::testing::Contains(::testing::Pair(
                    "Media.Audio.Capture.Win.VoiceProcessingEffects",
                    ::testing::Gt(0))));
  }
}

// Test Create(), Close() calling sequence.
TEST_F(WinAudioInputTest, WASAPIAudioInputStreamCreateAndClose) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));
  ScopedAudioInputStream ais(
      CreateDefaultAudioInputStream(audio_manager_.get()));
  ais.Close();
}

// Test Open(), Close() calling sequence.
TEST_F(WinAudioInputTest, WASAPIAudioInputStreamOpenAndClose) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));
  ScopedAudioInputStream ais(
      CreateDefaultAudioInputStream(audio_manager_.get()));
  EXPECT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);
  ais.Close();
}

// Test Open(), Close() calling sequences for all available devices.
TEST_F(WinAudioInputTest, WASAPIAudioInputStreamOpenAndCloseForAllDevices) {
  AudioDeviceInfoAccessorForTests device_info_accessor(audio_manager_.get());
  ABORT_AUDIO_TEST_IF_NOT(device_info_accessor.HasAudioInputDevices() &&
                          CoreAudioUtil::IsSupported());

  // Retrieve a list of all available input devices.
  media::AudioDeviceDescriptions device_descriptions;
  device_info_accessor.GetAudioInputDeviceDescriptions(&device_descriptions);

  // Open and close an audio input stream for all available devices.
  for (const auto& device : device_descriptions) {
    AudioInputStreamWrapper aisw(audio_manager_.get(), device.unique_id);
    {
      ScopedAudioInputStream ais(aisw.Create());
      EXPECT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);
    }
  }
}

// Test Open(), Start(), Close() calling sequence.
TEST_F(WinAudioInputTest, WASAPIAudioInputStreamOpenStartAndClose) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));
  ScopedAudioInputStream ais(
      CreateDefaultAudioInputStream(audio_manager_.get()));
  EXPECT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);
  MockAudioInputCallback sink;
  ais->Start(&sink);
  ais.Close();
}

// Test Open(), Start(), Stop(), Close() calling sequence.
TEST_F(WinAudioInputTest, WASAPIAudioInputStreamOpenStartStopAndClose) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));
  ScopedAudioInputStream ais(
      CreateDefaultAudioInputStream(audio_manager_.get()));
  EXPECT_TRUE(ais->SetAutomaticGainControl(true));
  EXPECT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);
  MockAudioInputCallback sink;
  ais->Start(&sink);
  ais->Stop();
  ais.Close();
}

// Verify that histograms are created as expected. Only covers the latest
// histograms.
TEST_F(WinAudioInputTest, WASAPIAudioInputStreamHistograms) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));
  base::HistogramTester histogram_tester;
  ScopedAudioInputStream ais(
      CreateDefaultAudioInputStream(audio_manager_.get()));
  EXPECT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);
  FakeAudioInputCallback sink;
  ais->Start(&sink);
  sink.WaitForData();
  sink.WaitForData();
  ais->Stop();
  ais.Close();
  histogram_tester.ExpectTotalCount("Media.Audio.Capture.EarlyGlitchDetected",
                                    1);
}

// Test some additional calling sequences.
TEST_F(WinAudioInputTest, WASAPIAudioInputStreamMiscCallingSequences) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));
  ScopedAudioInputStream ais(
      CreateDefaultAudioInputStream(audio_manager_.get()));

  // Open(), Open() should fail the second time.
  EXPECT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);
  EXPECT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kAlreadyOpen);

  FakeAudioInputCallback sink;

  // Start(), Start() is a valid calling sequence (second call does nothing).
  ais->Start(&sink);
  sink.WaitForData();
  ais->Start(&sink);
  // Ensure the stream is still started.
  sink.WaitForData();
  sink.WaitForData();

  // Stop(), Stop() is a valid calling sequence (second call does nothing).
  ais->Stop();
  ais->Stop();
  ais.Close();
}

class WinAudioInputStreamErrorTest : public WinAudioInputTest {
 public:
  WinAudioInputStreamErrorTest() : device_info_accessor_(audio_manager_.get()) {
    // Defer stream creation and parameter fetching to SetUp.
  }

 protected:
  WASAPIAudioInputStream* GetUnderlyingWASAPIStream() {
    CHECK(stream_.get());
    // The stream is expected to be an AudioInputStreamDataInterceptor
    // wrapping a WASAPIAudioInputStream.
    auto* interceptor =
        static_cast<AudioInputStreamDataInterceptor*>(stream_.get());
    CHECK(interceptor);
    auto* wasapi_stream = static_cast<WASAPIAudioInputStream*>(
        interceptor->GetUnderlyingStreamForTesting());
    CHECK(wasapi_stream);
    return wasapi_stream;
  }

  void SetUp() override {
    WinAudioInputTest::SetUp();
    // Abort early if requirements are not met.
    bool prerequisites_met = device_info_accessor_.HasAudioInputDevices() &&
                             CoreAudioUtil::IsSupported();
    if (!prerequisites_met) {
      GTEST_SKIP() << "Missing audio input devices or CoreAudio support";
    }

    CreateStream();
  }

  void CreateStream() {
    stream_.Reset(CreateDefaultAudioInputStream(audio_manager_.get()));
    ASSERT_THAT(stream_.get(), NotNull());
    ASSERT_THAT(stream_->Open(), Eq(AudioInputStream::OpenOutcome::kSuccess));
  }

  void TearDown() override {
    if (stream_.get()) {
      stream_->Stop();
      stream_.Close();
    }
    WinAudioInputTest::TearDown();
  }

  // Helper method to call SimulateErrorForTesting on the underlying stream.
  void SimulateErrorOnStream() {
    GetUnderlyingWASAPIStream()->SimulateErrorForTesting();
  }

  AudioDeviceInfoAccessorForTests device_info_accessor_;
  ScopedAudioInputStream stream_;
};

TEST_F(WinAudioInputStreamErrorTest, WASAPIAudioInputStreamOnError) {
  FakeAudioInputCallback sink;
  stream_->Start(&sink);

  // Wait for the first OnData call to ensure the stream is active.
  sink.WaitForData();
  EXPECT_GT(sink.num_callbacks(), 0);
  EXPECT_FALSE(sink.error());

  // Now that the stream is active, use the helper method from the fixture
  // to simulate an error.
  SimulateErrorOnStream();

  // Wait for the OnError call.
  sink.WaitForError();
  EXPECT_TRUE(sink.error());
  EXPECT_EQ(sink.last_error_code(), Error::kRuntimeError);

  // In this state, the inner audio-thread loop should be cancelled due to the
  // previous error. Verify it by waiting for data callbacks and ensure that
  // we time out.
  EXPECT_FALSE(sink.WaitForDataWithTimeout(base::Milliseconds(100)));
}

// Covers the case where the capture thread has already been created but
// starting the underlying audio client fails. In that situation the capture
// thread is already blocked waiting for either `audio_samples_ready_event_` or
// `stop_capture_event_`, but a failed IAudioClient::Start() means the audio
// engine will never signal `audio_samples_ready_event_`. The thread therefore
// cannot make progress or exit on its own, and Stop() / Close() must still
// signal shutdown, join the thread, and avoid hitting a DCHECK.
//
// This test injects a failure into IAudioClient::Start() after
// WASAPIAudioInputStream has already created its capture thread. It then calls
// Start(), verifies that the client reports the failure through OnError(), and
// confirms that the capture thread was still created even though startup
// failed. Then it explicitly calls Stop() to trigger the shutdown sequence and
// verifies that the capture thread was properly joined and cleaned up without
// hitting a DCHECK.
//
// Find more details in https://issues.chromium.org/issues/483430706.
TEST_F(WinAudioInputStreamErrorTest,
       WASAPIAudioInputStreamForceStartFailureStopAndClose) {
  auto* wasapi_stream = GetUnderlyingWASAPIStream();
  wasapi_stream->OverrideAudioClientStartCallbackForTesting(
      base::BindRepeating([](IAudioClient* audio_client) {
        CHECK(audio_client);
        return AUDCLNT_E_DEVICE_INVALIDATED;
      }));

  // Start the stream then expect an error.
  FakeAudioInputCallback sink;
  stream_->Start(&sink);

  // Wait for the OnError call.
  sink.WaitForError();
  EXPECT_TRUE(sink.error());
  EXPECT_EQ(sink.last_error_code(), Error::kStartupFailed);

  // Ensure the capture thread was created even though Start() failed.
  EXPECT_TRUE(wasapi_stream->HasCaptureThreadForTesting());

  // Explicitly trigger the cleanup phase that we are testing.
  stream_->Stop();

  // Cleanly verify that the thread was joined and the resource was freed.
  EXPECT_FALSE(wasapi_stream->HasCaptureThreadForTesting());
}

TEST_F(WinAudioInputTest, WASAPIAudioInputStreamTestPacketSizes) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));

  int count = 0;

  // 10 ms packet size.

  // Create default WASAPI input stream which records in stereo using
  // the shared mixing rate. The default buffer size is 10ms.
  AudioInputStreamWrapper aisw(audio_manager_.get());
  ScopedAudioInputStream ais(aisw.Create());
  EXPECT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);

  MockAudioInputCallback sink;

  {
    // We use 10ms packets and will run the test until ten packets are
    // received. All should contain valid packets of the same size and a valid
    // delay estimate.
    base::RunLoop run_loop;
    EXPECT_CALL(sink, OnData(NotNull(), _, _, _))
        .Times(AtLeast(10))
        .WillRepeatedly(CheckCountAndPostQuitTask(
            &count, 10, task_environment_.GetMainThreadTaskRunner(),
            run_loop.QuitWhenIdleClosure()));
    ais->Start(&sink);
    run_loop.Run();
    ais->Stop();
  }

  // Store current packet size (to be used in the subsequent tests).
  int frames_per_buffer_10ms = aisw.frames_per_buffer();

  ais.Close();

  // 20 ms packet size.

  count = 0;
  ais.Reset(aisw.Create(2 * frames_per_buffer_10ms));
  EXPECT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);

  {
    base::RunLoop run_loop;
    EXPECT_CALL(sink, OnData(NotNull(), _, _, _))
        .Times(AtLeast(10))
        .WillRepeatedly(CheckCountAndPostQuitTask(
            &count, 10, task_environment_.GetMainThreadTaskRunner(),
            run_loop.QuitWhenIdleClosure()));
    ais->Start(&sink);
    run_loop.Run();
    ais->Stop();
    ais.Close();
  }

  // 5 ms packet size.

  count = 0;
  ais.Reset(aisw.Create(frames_per_buffer_10ms / 2));
  EXPECT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);

  {
    base::RunLoop run_loop;
    EXPECT_CALL(sink, OnData(NotNull(), _, _, _))
        .Times(AtLeast(10))
        .WillRepeatedly(CheckCountAndPostQuitTask(
            &count, 10, task_environment_.GetMainThreadTaskRunner(),
            run_loop.QuitWhenIdleClosure()));
    ais->Start(&sink);
    run_loop.Run();
    ais->Stop();
    ais.Close();
  }
}

// Regression test for crbug.com/574898795: verifies that resampling with a
// small caller buffer size (`frames_per_buffer` <
// SincResampler::kMinRequestSize) delivers finite audio samples and stops
// cleanly without underflowing `AudioBlockFifo`.
TEST_F(WinAudioInputTest, WASAPIAudioInputStreamResampleSmallBuffer) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));

  AudioParameters params;
  ASSERT_TRUE(SUCCEEDED(CoreAudioUtil::GetPreferredAudioParameters(
      AudioDeviceDescription::kDefaultDeviceId, false, &params)));

  // Pick a sample rate that differs from the device mix format so WASAPI
  // returns `S_FALSE` in `DesiredFormatIsSupported()` and activates resampling.
  constexpr int kSmallFrames48kHz = 11;
  constexpr int kSmallFrames44kHz = 10;
  const bool is_44khz = params.sample_rate() == kSampleRate44kHz;
  const int target_rate = is_44khz ? kSampleRate48kHz : kSampleRate44kHz;
  const int small_frames = is_44khz ? kSmallFrames48kHz : kSmallFrames44kHz;
  params.Reset(params.format(), params.channel_layout_config(), target_rate,
               small_frames);

  base::HistogramTester histogram_tester;
  AudioInputStreamWrapper aisw(audio_manager_.get(), params);
  ScopedAudioInputStream ais(aisw.Create());
  ASSERT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);
  histogram_tester.ExpectBucketCount(
      "Media.Audio.Capture.Win.Open",
      WASAPIAudioInputStream::OPEN_RESULT_OK_WITH_RESAMPLING, 1);

  MockAudioInputCallback sink;
  base::RunLoop run_loop;
  int count = 0;
  bool saw_corrupt_sample = false;

  EXPECT_CALL(sink, OnError(_)).Times(0);
  EXPECT_CALL(sink, OnData(NotNull(), _, _, _))
      .Times(AtLeast(10))
      .WillRepeatedly(DoAll(
          [&](const AudioBus* src, base::TimeTicks, double,
              const AudioGlitchInfo&) {
            for (auto channel : src->AllChannels()) {
              for (float sample : channel) {
                if (!std::isfinite(sample) || std::abs(sample) > 4.0f) {
                  saw_corrupt_sample = true;
                }
              }
            }
          },
          CheckCountAndPostQuitTask(&count, 10,
                                    task_environment_.GetMainThreadTaskRunner(),
                                    run_loop.QuitWhenIdleClosure())));

  ais->Start(&sink);
  run_loop.Run();
  ais->Stop();
  ais.Close();

  EXPECT_FALSE(saw_corrupt_sample);
}

// Verifies that upsampling with `frames_per_buffer = 1` (where the unrounded
// input frame count is < 1.0) opens and streams cleanly instead of truncating
// input `frames_per_buffer` to 0 and crashing `AudioConverter`.
TEST_F(WinAudioInputTest, WASAPIAudioInputStreamResampleSubFrameBuffer) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));

  AudioParameters params;
  ASSERT_TRUE(SUCCEEDED(CoreAudioUtil::GetPreferredAudioParameters(
      AudioDeviceDescription::kDefaultDeviceId, false, &params)));

  constexpr int kSampleRate96kHz = 96000;
  constexpr int kSampleRate192kHz = 192000;
  const int upsample_rate = params.sample_rate() < kSampleRate96kHz
                                ? kSampleRate96kHz
                                : kSampleRate192kHz;
  params.Reset(params.format(), params.channel_layout_config(), upsample_rate,
               /*frames_per_buffer=*/1);

  AudioInputStreamWrapper aisw(audio_manager_.get(), params);
  ScopedAudioInputStream ais(aisw.Create());
  ASSERT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);

  FakeAudioInputCallback sink;
  ais->Start(&sink);
  sink.WaitForData();
  ais->Stop();
  ais.Close();
  EXPECT_FALSE(sink.error());
}

// Verifies that downsampling with a large `frames_per_buffer` whose scaled
// input size exceeds `limits::kMaxSamplesPerPacket` fails `Open()` cleanly
// instead of crashing `AudioConverter`.
TEST_F(WinAudioInputTest, WASAPIAudioInputStreamResampleExcessiveBufferFails) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));

  AudioParameters params;
  ASSERT_TRUE(SUCCEEDED(CoreAudioUtil::GetPreferredAudioParameters(
      AudioDeviceDescription::kDefaultDeviceId, false, &params)));

  params.Reset(params.format(), params.channel_layout_config(),
               /*sample_rate=*/3000, /*frames_per_buffer=*/500000);

  AudioInputStreamWrapper aisw(audio_manager_.get(), params);
  ScopedAudioInputStream ais(aisw.Create());
  EXPECT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kFailed);
  ais.Close();
}

// Verifies that when capture processing stalls briefly on a resampled stream,
// `PullCaptureDataAndPushToSink()` drains all queued WASAPI packets
// back-to-back via `GetNextPacketSize()`, and that `Stop()` -> `Start()` resets
// `converter_` and resumes streaming cleanly.
TEST_F(WinAudioInputTest,
       WASAPIAudioInputStreamResampleDrainsBacklogAndRestarts) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));

  AudioParameters params;
  ASSERT_TRUE(SUCCEEDED(CoreAudioUtil::GetPreferredAudioParameters(
      AudioDeviceDescription::kDefaultDeviceId, false, &params)));

  const int target_rate = params.sample_rate() == kSampleRate44kHz
                              ? kSampleRate48kHz
                              : kSampleRate44kHz;
  params.Reset(params.format(), params.channel_layout_config(), target_rate,
               /*frames_per_buffer=*/target_rate / 100);

  base::HistogramTester histogram_tester;
  AudioInputStreamWrapper aisw(audio_manager_.get(), params);
  ScopedAudioInputStream ais(aisw.Create());
  ASSERT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);
  histogram_tester.ExpectBucketCount(
      "Media.Audio.Capture.Win.Open",
      WASAPIAudioInputStream::OPEN_RESULT_OK_WITH_RESAMPLING, 1);

  constexpr base::TimeDelta kStallDuration = base::Milliseconds(60);
  constexpr base::TimeDelta kMaxBacklogDrainTime = base::Milliseconds(35);
  constexpr int kQueuedCallbacksToDrain = 5;

  MockAudioInputCallback sink;
  base::TimeTicks post_stall_time;
  base::RunLoop run_loop;
  int callback_count = 0;

  EXPECT_CALL(sink, OnData(NotNull(), _, _, _))
      .WillOnce([&]() {
        // Stall once for 60 ms so ~6 packets (10 ms each) queue up in WASAPI's
        // endpoint buffer behind a single auto-reset event signal.
        base::PlatformThread::Sleep(kStallDuration);
        post_stall_time = base::TimeTicks::Now();
      })
      .WillRepeatedly(
          CheckCountAndPostQuitTask(&callback_count, kQueuedCallbacksToDrain,
                                    task_environment_.GetMainThreadTaskRunner(),
                                    run_loop.QuitWhenIdleClosure()));

  ais->Start(&sink);
  run_loop.Run();
  const base::TimeDelta drain_elapsed =
      base::TimeTicks::Now() - post_stall_time;
  ais->Stop();

  // Five 10 ms callbacks would take ~50 ms if read one packet per event, but
  // should drain immediately from the queued backlog.
  EXPECT_LT(drain_elapsed, kMaxBacklogDrainTime);

  // Verify `Stop()` -> `Start()` re-entrancy after `converter_->Reset()` +
  // `PrimeWithSilence()`.
  FakeAudioInputCallback restart_sink;
  ais->Start(&restart_sink);
  restart_sink.WaitForData();
  restart_sink.WaitForData();
  ais->Stop();
  ais.Close();
  EXPECT_FALSE(restart_sink.error());
}

// Verifies same-rate channel mixing (`need_resampler == false`,
// `min_blocks_for_convert_ == 1`) with odd buffer sizes (`31` at 48 kHz, `43`
// at 44.1 kHz) that previously truncated by 1 frame under double division.
TEST_F(WinAudioInputTest, WASAPIAudioInputStreamChannelMixOddBufferSize) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));

  AudioParameters params;
  ASSERT_TRUE(SUCCEEDED(CoreAudioUtil::GetPreferredAudioParameters(
      AudioDeviceDescription::kDefaultDeviceId, false, &params)));

  const auto alt_layout = params.channels() == 1 ? ChannelLayoutConfig::Stereo()
                                                 : ChannelLayoutConfig::Mono();
  const int odd_fpb = params.sample_rate() == kSampleRate44kHz ? 43 : 31;
  params.Reset(params.format(), alt_layout, params.sample_rate(), odd_fpb);

  AudioInputStreamWrapper aisw(audio_manager_.get(), params);
  ScopedAudioInputStream ais(aisw.Create());
  ASSERT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);

  FakeAudioInputCallback sink;
  ais->Start(&sink);
  sink.WaitForData();
  ais->Stop();
  ais.Close();
  EXPECT_FALSE(sink.error());
}

namespace {

// Starts `stream`, waits for two callbacks while running `check_callback` on
// each `AudioBus`, closes `stream`, and verifies no errors occurred.
void CaptureAndCheck(
    ScopedAudioInputStream& stream,
    base::RepeatingCallback<void(const AudioBus*)> check_callback) {
  CheckingAudioInputCallback sink(std::move(check_callback));
  stream->Start(&sink);
  // Always call `stream.Close()` before `sink` goes out of scope so the
  // capture thread cannot dereference a destroyed `sink_`.
  if (!sink.error()) {
    sink.WaitForData();
    sink.WaitForData();
  }
  stream.Close();
  EXPECT_GE(sink.num_callbacks(), 2);
  EXPECT_GT(sink.num_received_audio_frames(), 0);
  EXPECT_FALSE(sink.error());
}

}  // namespace

class WinAudioInputLoopbackTest : public WinAudioInputTest {
 public:
  WinAudioInputLoopbackTest() : device_info_accessor_(audio_manager_.get()) {
    // Defer stream creation and parameter fetching to SetUp.
  }

  void SetUp() override {
    // Abort early if requirements are not met.
    bool prerequisites_met = device_info_accessor_.HasAudioOutputDevices() &&
                             CoreAudioUtil::IsSupported();
    if (!prerequisites_met) {
      GTEST_SKIP() << "Missing audio output devices or CoreAudio support";
    }

    CreateParameters();
    CreateStreams();
  }

  void CreateParameters() {
    params_ = device_info_accessor_.GetInputStreamParameters(
        AudioDeviceDescription::kLoopbackInputDeviceId);
    output_params_ =
        device_info_accessor_.GetOutputStreamParameters(std::string());
  }

  void CreateStreams() {
    stream_.Reset(audio_manager_->MakeAudioInputStream(
        params_, AudioDeviceDescription::kLoopbackInputDeviceId,
        base::BindRepeating(&LogCallbackDummy)));
    output_stream_.Reset(audio_manager_->MakeAudioOutputStream(
        output_params_, std::string(), base::BindRepeating(&LogCallbackDummy)));

    ASSERT_THAT(stream_.get(), NotNull());
    ASSERT_THAT(stream_->Open(), Eq(AudioInputStream::OpenOutcome::kSuccess));
    ASSERT_THAT(output_stream_.get(), NotNull());
    ASSERT_TRUE(output_stream_->Open());
  }

 protected:
  AudioDeviceInfoAccessorForTests device_info_accessor_;
  AudioParameters params_;
  AudioParameters output_params_;
  ScopedAudioInputStream stream_;
  ScopedAudioOutputStream output_stream_;
};

TEST_F(WinAudioInputLoopbackTest, ValidateMatchingInputOutputParameters) {
  // Input parameters should be the same as default output parameters in
  // loopback capturing mode.
  ASSERT_THAT(params_.sample_rate(), Eq(output_params_.sample_rate()));
  ASSERT_THAT(params_.channel_layout(), Eq(output_params_.channel_layout()));
}

TEST_F(WinAudioInputLoopbackTest,
       LoopbackEventsWhenDefaultOutputDeviceIsRenderingAudio) {
  // Start a silent output stream and ensure that rendering starts.
  FakeAudioOutputCallback source;
  output_stream_->Start(&source);
  output_stream_->SetVolume(0.0);
  source.WaitForMoreData();

  EXPECT_EQ(source.num_callbacks(), 1);
  EXPECT_GT(source.num_rendered_audio_frames(), 0);
  EXPECT_FALSE(source.error());

  // Start the loopback stream and verify that loopback events are now fired
  // since the default audio output device plays out audio.
  FakeAudioInputCallback sink;
  stream_->Start(&sink);
  ASSERT_FALSE(sink.error());
  sink.WaitForData();
  sink.WaitForData();
  stream_.Close();
  output_stream_.Close();

  EXPECT_EQ(sink.num_callbacks(), 2);
  EXPECT_GT(sink.num_received_audio_frames(), 0);
  EXPECT_FALSE(sink.error());
}

// Verifies endpoint loopback conversion against the real default render
// endpoint (skipped on bots without audio hardware; the FakeIMMDevice tests
// below run on all bots without hardware).
TEST_F(WinAudioInputLoopbackTest, LoopbackWithChannelCountMismatch) {
  // Force a channel mismatch against the real output device (mono on a stereo
  // speaker, or stereo on a multichannel/mono device) so loopback must open in
  // the endpoint's mix format and convert with AudioConverter.
  const ChannelLayoutConfig alt_layout = output_params_.channels() == 2
                                             ? ChannelLayoutConfig::Mono()
                                             : ChannelLayoutConfig::Stereo();
  AudioParameters mismatched_params(AudioParameters::AUDIO_PCM_LOW_LATENCY,
                                    alt_layout, output_params_.sample_rate(),
                                    output_params_.frames_per_buffer());

  ScopedAudioInputStream mismatched_stream(audio_manager_->MakeAudioInputStream(
      mismatched_params, AudioDeviceDescription::kLoopbackInputDeviceId,
      base::BindRepeating(&LogCallbackDummy)));
  ASSERT_THAT(mismatched_stream.get(), NotNull());
  base::HistogramTester histogram_tester;
  ASSERT_EQ(mismatched_stream->Open(), AudioInputStream::OpenOutcome::kSuccess);
  histogram_tester.ExpectUniqueSample(
      "Media.Audio.Capture.Win.Open",
      WASAPIAudioInputStream::OPEN_RESULT_OK_WITH_RESAMPLING, 1);
  histogram_tester.ExpectUniqueSample(
      "Media.Audio.Capture.Win.EndpointLoopbackMixFormatResult",
      WASAPIAudioInputStream::EndpointLoopbackMixFormatResult::
          kChannelConversion,
      1);

  // Start a muted playback stream on the default output device so loopback has
  // live rendered audio to capture.
  FakeAudioOutputCallback source;
  output_stream_->Start(&source);
  output_stream_->SetVolume(0.0);
  source.WaitForMoreData();

  // Capture at least two callbacks and verify each arrives converted to the
  // requested channel count without errors.
  const int expected_channels = alt_layout.channels();
  CaptureAndCheck(
      mismatched_stream,
      base::BindLambdaForTesting([expected_channels](const AudioBus* src) {
        EXPECT_EQ(src->channels(), expected_channels);
      }));
  output_stream_.Close();
}

namespace {

// Builds a WAVEFORMATEXTENSIBLE mix format (32-bit float by default, or PCM
// with custom container/valid bit depths such as 24-in-32).
WAVEFORMATEXTENSIBLE MakeExtensibleFormat(
    WORD channels,
    DWORD sample_rate,
    DWORD channel_mask,
    GUID sub_format = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT,
    WORD container_bits = 32,
    WORD valid_bits = 32) {
  WAVEFORMATEXTENSIBLE format = {};
  format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
  format.Format.nChannels = channels;
  format.Format.nSamplesPerSec = sample_rate;
  format.Format.wBitsPerSample = container_bits;
  format.Format.nBlockAlign = (container_bits / 8) * channels;
  format.Format.nAvgBytesPerSec = sample_rate * format.Format.nBlockAlign;
  format.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
  format.Samples.wValidBitsPerSample = valid_bits;
  format.dwChannelMask = channel_mask;
  format.SubFormat = sub_format;
  return format;
}

// Builds a plain 32-bit float WAVEFORMATEX (`cbSize == 0`, no channel mask).
WAVEFORMATEXTENSIBLE MakeNonExtensibleFloatFormat(WORD channels,
                                                  DWORD sample_rate) {
  WAVEFORMATEXTENSIBLE format =
      MakeExtensibleFormat(channels, sample_rate, /*channel_mask=*/0);
  format.Format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
  format.Format.cbSize = 0;
  format.Samples.wValidBitsPerSample = 0;
  format.SubFormat = {};
  return format;
}

// Serializes one float audio frame to raw bytes for FakeIAudioCaptureClient
// (`allow_nonunique_obj` is required because `float` lacks unique object
// representations, e.g. +0.0 vs -0.0).
std::vector<uint8_t> MakeFloatFrameBytes(base::span<const float> samples) {
  const auto bytes = base::as_byte_span(base::allow_nonunique_obj, samples);
  return {bytes.begin(), bytes.end()};
}

// Creates a FakeIMMDevice whose loopback client requires the exact mix format
// and matching channel mask. Defaults `is_format_supported_result` to
// `E_NOTIMPL` so tests prove `IsFormatSupported()` is not called unless
// explicitly overridden.
Microsoft::WRL::ComPtr<FakeIMMDevice> MakeLoopbackDevice(
    WAVEFORMATEXTENSIBLE mix_format,
    std::vector<uint8_t> frame_bytes = {},
    HRESULT is_format_supported_result = E_NOTIMPL) {
  FakeIAudioClient::Config config;
  config.mix_format = mix_format;
  config.frame_bytes = std::move(frame_bytes);
  config.is_format_supported_result = is_format_supported_result;
  config.require_mix_format_for_loopback = true;
  config.require_matching_channel_mask = true;
  return Microsoft::WRL::Make<FakeIMMDevice>(std::move(config));
}

// Creates a 10 ms AudioInputStream backed by `fake_device` instead of a real
// Windows audio endpoint (defaults to endpoint loopback).
AudioInputStream* CreateFakeEndpointStream(
    AudioManager& audio_manager,
    const Microsoft::WRL::ComPtr<FakeIMMDevice>& fake_device,
    ChannelLayoutConfig layout,
    int sample_rate,
    const char* device_id = AudioDeviceDescription::kLoopbackInputDeviceId) {
  AudioParameters params(AudioParameters::AUDIO_PCM_LOW_LATENCY, layout,
                         sample_rate, sample_rate / 100);
  AudioInputStream* stream = audio_manager.MakeAudioInputStream(
      params, device_id, base::BindRepeating(&LogCallbackDummy));
  CHECK(stream);
  auto* interceptor = static_cast<AudioInputStreamDataInterceptor*>(stream);
  auto* wasapi_stream = static_cast<WASAPIAudioInputStream*>(
      interceptor->GetUnderlyingStreamForTesting());
  CHECK(wasapi_stream);
  wasapi_stream->SetEndpointDeviceForTesting(fake_device);
  return stream;
}

// Verifies endpoint loopback activated both the capture client (`[0]`) and the
// event-driven render helper (`[1]`) initialized with `expected_format`.
void ExpectLoopbackClientsInitializedWith(
    const Microsoft::WRL::ComPtr<FakeIMMDevice>& fake_device,
    const WAVEFORMATEXTENSIBLE& expected_format,
    std::optional<DWORD> expected_channel_mask = std::nullopt) {
  const bool is_extensible =
      expected_format.Format.wFormatTag == WAVE_FORMAT_EXTENSIBLE;
  const DWORD mask =
      expected_channel_mask.value_or(expected_format.dwChannelMask);
  const WORD valid_bits = is_extensible
                              ? expected_format.Samples.wValidBitsPerSample
                              : expected_format.Format.wBitsPerSample;
  ASSERT_EQ(fake_device->activated_clients().size(), 2u);
  for (const auto& client : fake_device->activated_clients()) {
    ASSERT_TRUE(client->initialized_format().has_value());
    const WAVEFORMATEXTENSIBLE& actual = *client->initialized_format();
    EXPECT_EQ(actual.Format.nChannels, expected_format.Format.nChannels);
    EXPECT_EQ(actual.Format.nSamplesPerSec,
              expected_format.Format.nSamplesPerSec);
    EXPECT_EQ(actual.dwChannelMask, mask);
    EXPECT_EQ(actual.Samples.wValidBitsPerSample, valid_bits);
    if (is_extensible) {
      EXPECT_TRUE(IsEqualGUID(actual.SubFormat, expected_format.SubFormat));
    }
  }
  EXPECT_TRUE(fake_device->activated_clients()[0]->initialized_flags() &
              AUDCLNT_STREAMFLAGS_LOOPBACK);
  EXPECT_TRUE(fake_device->activated_clients()[1]->initialized_flags() &
              AUDCLNT_STREAMFLAGS_EVENTCALLBACK);
}

void ExpectLoopbackOpenUma(
    const base::HistogramTester& histogram_tester,
    WASAPIAudioInputStream::StreamOpenResult open_result,
    std::optional<WASAPIAudioInputStream::EndpointLoopbackMixFormatResult>
        mix_format_result = std::nullopt) {
  histogram_tester.ExpectUniqueSample("Media.Audio.Capture.Win.Open",
                                      open_result, 1);
  if (mix_format_result) {
    histogram_tester.ExpectUniqueSample(
        "Media.Audio.Capture.Win.EndpointLoopbackMixFormatResult",
        *mix_format_result, 1);
  } else {
    histogram_tester.ExpectTotalCount(
        "Media.Audio.Capture.Win.EndpointLoopbackMixFormatResult", 0);
  }
}

}  // namespace

// Regression test for https://crbug.com/598678876: verifies endpoint loopback
// opens in the multichannel mix format (without calling `IsFormatSupported()`)
// and downmixes to stereo using `dwChannelMask`. Covers both 7.1 (44.1 kHz)
// and 4-channel `KSAUDIO_SPEAKER_SURROUND` (48 kHz), where `FromChannelMask()`
// selects `CHANNEL_LAYOUT_4_0` (channel 2 = FC, mixed into both L and R)
// whereas `Guess(4)` would select `QUAD` (channel 2 = BL, leaving R at -0.25).
TEST_F(WinAudioInputTest,
       EndpointLoopbackMultichannelMixFormatDownmixesToStereo) {
  struct Case {
    const char* name;
    WORD channels;
    int sample_rate;
    DWORD channel_mask;
  };
  constexpr Case kCases[] = {
      {"7.1_surround", 8, kSampleRate44kHz, KSAUDIO_SPEAKER_7POINT1_SURROUND},
      {"4.0_surround_mask", 4, kSampleRate48kHz, KSAUDIO_SPEAKER_SURROUND},
  };

  for (const Case& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    base::HistogramTester histogram_tester;
    const WAVEFORMATEXTENSIBLE mix_format = MakeExtensibleFormat(
        test_case.channels, test_case.sample_rate, test_case.channel_mask);
    // FL = 0.25, FR = -0.25, FC = 0.5, remaining channels = 0.
    std::vector<float> frame(test_case.channels, 0.0f);
    frame[0] = 0.25f;
    frame[1] = -0.25f;
    frame[2] = 0.5f;
    auto fake_device =
        MakeLoopbackDevice(mix_format, MakeFloatFrameBytes(frame));

    ScopedAudioInputStream stream(CreateFakeEndpointStream(
        *audio_manager_, fake_device, ChannelLayoutConfig::Stereo(),
        test_case.sample_rate));

    ASSERT_EQ(stream->Open(), AudioInputStream::OpenOutcome::kSuccess);
    ExpectLoopbackOpenUma(
        histogram_tester,
        WASAPIAudioInputStream::OPEN_RESULT_OK_WITH_RESAMPLING,
        WASAPIAudioInputStream::EndpointLoopbackMixFormatResult::
            kChannelConversion);
    ExpectLoopbackClientsInitializedWith(fake_device, mix_format);

    const int expected_frames = test_case.sample_rate / 100;
    CaptureAndCheck(
        stream,
        base::BindLambdaForTesting([expected_frames](const AudioBus* src) {
          EXPECT_EQ(src->channels(), 2);
          EXPECT_EQ(src->frames(), expected_frames);
          // Center mixes into L and R at ChannelMixer::kHalfPower.
          EXPECT_NEAR(src->channel(0)[0],
                      0.25f + 0.5f * ChannelMixer::kHalfPower, 1.0e-4f);
          EXPECT_NEAR(src->channel(1)[0],
                      -0.25f + 0.5f * ChannelMixer::kHalfPower, 1.0e-4f);
        }));
  }
}

// Covers the remaining Open-only mix-format variants against a stereo 48 kHz
// request without calling `IsFormatSupported()`: stereo float and 24-in-32 PCM
// exact matches, mask-0 8-channel 44.1 kHz combined conversion, and plain
// non-extensible (`cbSize == 0`) 2-channel and 8-channel mix formats.
TEST_F(WinAudioInputTest, EndpointLoopbackMixFormatMatrix) {
  using MixFormatResult =
      WASAPIAudioInputStream::EndpointLoopbackMixFormatResult;
  struct Case {
    const char* name;
    WAVEFORMATEXTENSIBLE mix_format;
    WASAPIAudioInputStream::StreamOpenResult open_result;
    MixFormatResult mix_format_result;
    std::optional<DWORD> expected_channel_mask = std::nullopt;
  };
  const Case cases[] = {
      {"stereo_float",
       MakeExtensibleFormat(/*channels=*/2, kSampleRate48kHz,
                            KSAUDIO_SPEAKER_STEREO),
       WASAPIAudioInputStream::OPEN_RESULT_OK, MixFormatResult::kDirectMatch},
      {"stereo_pcm_24in32",
       MakeExtensibleFormat(/*channels=*/2, kSampleRate48kHz,
                            KSAUDIO_SPEAKER_STEREO, KSDATAFORMAT_SUBTYPE_PCM,
                            /*container_bits=*/32, /*valid_bits=*/24),
       WASAPIAudioInputStream::OPEN_RESULT_OK, MixFormatResult::kDirectMatch},
      {"zero_mask_8ch_44k",
       MakeExtensibleFormat(/*channels=*/8, kSampleRate44kHz,
                            /*channel_mask=*/0),
       WASAPIAudioInputStream::OPEN_RESULT_OK_WITH_RESAMPLING,
       MixFormatResult::kChannelAndSampleRateConversion},
      {"non_extensible_stereo",
       MakeNonExtensibleFloatFormat(/*channels=*/2, kSampleRate48kHz),
       WASAPIAudioInputStream::OPEN_RESULT_OK, MixFormatResult::kDirectMatch,
       KSAUDIO_SPEAKER_STEREO},
      {"non_extensible_8ch",
       MakeNonExtensibleFloatFormat(/*channels=*/8, kSampleRate48kHz),
       WASAPIAudioInputStream::OPEN_RESULT_OK_WITH_RESAMPLING,
       MixFormatResult::kChannelConversion, KSAUDIO_SPEAKER_DIRECTOUT},
  };

  for (const Case& test_case : cases) {
    SCOPED_TRACE(test_case.name);
    base::HistogramTester histogram_tester;
    auto fake_device = MakeLoopbackDevice(test_case.mix_format);
    ScopedAudioInputStream stream(CreateFakeEndpointStream(
        *audio_manager_, fake_device, ChannelLayoutConfig::Stereo(),
        kSampleRate48kHz));

    ASSERT_EQ(stream->Open(), AudioInputStream::OpenOutcome::kSuccess);
    ExpectLoopbackOpenUma(histogram_tester, test_case.open_result,
                          test_case.mix_format_result);
    ExpectLoopbackClientsInitializedWith(fake_device, test_case.mix_format,
                                         test_case.expected_channel_mask);
    stream.Close();
  }
}

// Verifies that an endpoint loopback mix format exceeding
// `limits::kMaxChannels` fails cleanly during `Open()` without initializing the
// audio client.
TEST_F(WinAudioInputTest, EndpointLoopbackUnsupportedChannelCountFailsOpen) {
  base::HistogramTester histogram_tester;
  auto fake_device = MakeLoopbackDevice(MakeExtensibleFormat(
      static_cast<WORD>(limits::kMaxChannels + 1), kSampleRate48kHz,
      /*channel_mask=*/0));

  ScopedAudioInputStream stream(CreateFakeEndpointStream(
      *audio_manager_, fake_device, ChannelLayoutConfig::Stereo(),
      kSampleRate48kHz));

  EXPECT_EQ(stream->Open(), AudioInputStream::OpenOutcome::kFailed);
  ExpectLoopbackOpenUma(
      histogram_tester,
      WASAPIAudioInputStream::OPEN_RESULT_FORMAT_NOT_SUPPORTED,
      WASAPIAudioInputStream::EndpointLoopbackMixFormatResult::
          kUnsupportedForConversion);
  ASSERT_EQ(fake_device->activated_clients().size(), 1u);
  EXPECT_FALSE(fake_device->activated_clients()[0]->initialized_format());
  stream.Close();
}

// Verifies `kLoopbackWithMuteDeviceId` on an 8-channel 24-in-32 PCM surround
// mix format preserves `wValidBitsPerSample`, downmixes to stereo, and mutes
// the endpoint during `Start()` / unmutes on `Stop()`.
TEST_F(WinAudioInputTest,
       EndpointLoopbackWithMuteMultichannelPcmOpensAndMutes) {
  base::HistogramTester histogram_tester;
  const WAVEFORMATEXTENSIBLE mix_format = MakeExtensibleFormat(
      /*channels=*/8, kSampleRate48kHz, KSAUDIO_SPEAKER_7POINT1_SURROUND,
      KSDATAFORMAT_SUBTYPE_PCM, /*container_bits=*/32, /*valid_bits=*/24);
  auto fake_device = MakeLoopbackDevice(mix_format);

  Microsoft::WRL::ComPtr<IAudioEndpointVolume> endpoint_volume;
  ASSERT_EQ(fake_device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL,
                                  nullptr, &endpoint_volume),
            S_OK);

  ScopedAudioInputStream stream(CreateFakeEndpointStream(
      *audio_manager_, fake_device, ChannelLayoutConfig::Stereo(),
      kSampleRate48kHz, AudioDeviceDescription::kLoopbackWithMuteDeviceId));

  ASSERT_EQ(stream->Open(), AudioInputStream::OpenOutcome::kSuccess);
  ExpectLoopbackOpenUma(
      histogram_tester, WASAPIAudioInputStream::OPEN_RESULT_OK_WITH_RESAMPLING,
      WASAPIAudioInputStream::EndpointLoopbackMixFormatResult::
          kChannelConversion);
  ExpectLoopbackClientsInitializedWith(fake_device, mix_format);

  FakeAudioInputCallback sink;
  stream->Start(&sink);
  BOOL muted = FALSE;
  EXPECT_EQ(endpoint_volume->GetMute(&muted), S_OK);
  EXPECT_TRUE(muted);
  if (!sink.error()) {
    sink.WaitForData();
  }
  stream->Stop();
  EXPECT_EQ(endpoint_volume->GetMute(&muted), S_OK);
  EXPECT_FALSE(muted);
  stream.Close();
  EXPECT_FALSE(sink.error());
}

// Verifies endpoint loopback sample-rate mismatch (44.1 kHz mix vs 48 kHz
// requested) engages `AudioConverter` resampling and delivers non-zero samples.
TEST_F(WinAudioInputTest, EndpointLoopbackSampleRateMismatchResamples) {
  base::HistogramTester histogram_tester;
  const WAVEFORMATEXTENSIBLE mix_format = MakeExtensibleFormat(
      /*channels=*/2, kSampleRate44kHz, KSAUDIO_SPEAKER_STEREO);
  constexpr std::array<float, 2> kFrameSamples = {0.5f, -0.5f};
  auto fake_device =
      MakeLoopbackDevice(mix_format, MakeFloatFrameBytes(kFrameSamples));

  ScopedAudioInputStream stream(CreateFakeEndpointStream(
      *audio_manager_, fake_device, ChannelLayoutConfig::Stereo(),
      kSampleRate48kHz));

  ASSERT_EQ(stream->Open(), AudioInputStream::OpenOutcome::kSuccess);
  ExpectLoopbackOpenUma(
      histogram_tester, WASAPIAudioInputStream::OPEN_RESULT_OK_WITH_RESAMPLING,
      WASAPIAudioInputStream::EndpointLoopbackMixFormatResult::
          kSampleRateConversion);
  ExpectLoopbackClientsInitializedWith(fake_device, mix_format);

  CaptureAndCheck(stream, base::BindLambdaForTesting([](const AudioBus* src) {
                    EXPECT_EQ(src->channels(), 2);
                    EXPECT_EQ(src->frames(), kSampleRate48kHz / 100);
                    // Check the tail frame, past the initial PrimeWithSilence()
                    // ramp-up in SincResampler.
                    const int last_frame = src->frames() - 1;
                    EXPECT_NEAR(src->channel(0)[last_frame], 0.5f, 1.0e-2f);
                    EXPECT_NEAR(src->channel(1)[last_frame], -0.5f, 1.0e-2f);
                  }));
}

// Verifies disabling `kWasapiEndpointLoopbackUseMixFormat` restores the legacy
// `IsFormatSupported()` path.
TEST_F(WinAudioInputTest, EndpointLoopbackKillswitchUsesIsFormatSupported) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kWasapiEndpointLoopbackUseMixFormat);
  base::HistogramTester histogram_tester;
  auto fake_device = MakeLoopbackDevice(
      MakeExtensibleFormat(/*channels=*/8, kSampleRate44kHz,
                           KSAUDIO_SPEAKER_7POINT1_SURROUND),
      /*frame_bytes=*/{}, /*is_format_supported_result=*/S_OK);

  ScopedAudioInputStream stream(CreateFakeEndpointStream(
      *audio_manager_, fake_device, ChannelLayoutConfig::Stereo(),
      kSampleRate44kHz));

  EXPECT_EQ(stream->Open(), AudioInputStream::OpenOutcome::kFailed);
  ExpectLoopbackOpenUma(
      histogram_tester,
      WASAPIAudioInputStream::OPEN_RESULT_AUDIO_CLIENT_INIT_FAILED);
  stream.Close();
}

// Verifies regular microphone capture (`eCapture`) does not use the endpoint
// loopback mix-format path: it still evaluates `IsFormatSupported()` and opens
// in the requested mono, stereo, or discrete format with the matching channel
// mask instead of adopting an 8-channel mix format.
TEST_F(WinAudioInputTest, RegularCaptureUsesRequestedFormatWhenSupported) {
  struct Case {
    const char* name;
    ChannelLayoutConfig layout;
    DWORD expected_channel_mask;
  };
  const Case cases[] = {
      {"mono", ChannelLayoutConfig::Mono(), KSAUDIO_SPEAKER_MONO},
      {"stereo", ChannelLayoutConfig::Stereo(), KSAUDIO_SPEAKER_STEREO},
      {"discrete_2ch", ChannelLayoutConfig(CHANNEL_LAYOUT_DISCRETE, 2),
       KSAUDIO_SPEAKER_DIRECTOUT},
  };

  for (const Case& test_case : cases) {
    SCOPED_TRACE(test_case.name);
    base::HistogramTester histogram_tester;

    // Give the fake device an 8-channel mix format while `IsFormatSupported()`
    // accepts the requested format. If regular capture wrongly took the
    // loopback mix-format path, it would open in 8 channels and create an
    // `AudioConverter`.
    auto fake_device = MakeLoopbackDevice(
        MakeExtensibleFormat(/*channels=*/8, kSampleRate48kHz,
                             KSAUDIO_SPEAKER_7POINT1_SURROUND),
        /*frame_bytes=*/{}, /*is_format_supported_result=*/S_OK);

    // Open a non-loopback (`kDefaultDeviceId`) capture stream and confirm it
    // opens directly without conversion (`OPEN_RESULT_OK`).
    ScopedAudioInputStream stream(CreateFakeEndpointStream(
        *audio_manager_, fake_device, test_case.layout, kSampleRate48kHz,
        AudioDeviceDescription::kDefaultDeviceId));

    ASSERT_EQ(stream->Open(), AudioInputStream::OpenOutcome::kSuccess);
    ExpectLoopbackOpenUma(histogram_tester,
                          WASAPIAudioInputStream::OPEN_RESULT_OK);

    // Regular capture activates only one `IAudioClient` (no loopback render
    // helper), initialized in the requested format without `LOOPBACK`.
    ASSERT_EQ(fake_device->activated_clients().size(), 1u);
    const auto& client = fake_device->activated_clients()[0];
    ASSERT_TRUE(client->initialized_format());
    EXPECT_EQ(client->initialized_format()->Format.nChannels,
              static_cast<WORD>(test_case.layout.channels()));
    EXPECT_EQ(client->initialized_format()->dwChannelMask,
              test_case.expected_channel_mask);
    EXPECT_FALSE(client->initialized_flags() & AUDCLNT_STREAMFLAGS_LOOPBACK);
    stream.Close();
  }
}

class WinAudioProcessLoopbackTest
    : public ::testing::TestWithParam<std::string> {
 public:
  WinAudioProcessLoopbackTest()
      : audio_manager_(AudioManager::CreateForTesting(
            std::make_unique<TestAudioThread>())),
        device_info_accessor_(audio_manager_.get()) {
    // Ensure that the AudioManager's thread (TestAudioThread) has processed
    // its initial tasks posted during AudioManager::CreateForTesting.
    FlushTaskRunner(audio_manager_->GetTaskRunner());
    // Defer stream creation and parameter fetching to SetUp.
  }

  ~WinAudioProcessLoopbackTest() override {
    CHECK_DEREF(audio_manager_.get()).Shutdown();
  }

  void SetUp() override {
    // Abort early if requirements are not met.
    bool prerequisites_met = CoreAudioUtil::IsSupported();
    if (!prerequisites_met) {
      GTEST_SKIP() << "Missing audio output devices or CoreAudio support";
    }

    CreateParameters();
    CreateStream();
  }

  void CreateParameters() {
    params_ = device_info_accessor_.GetInputStreamParameters(GetParam());
  }

  void CreateStream() {
    std::string device_id =
        GetParam() == AudioDeviceDescription::kApplicationLoopbackDeviceId
            ? kMockApplicationLoopbackDeviceId
            : GetParam();
    stream_.Reset(audio_manager_->MakeAudioInputStream(
        params_, device_id, base::BindRepeating(&LogCallbackDummy)));
    EXPECT_THAT(stream_.get(), NotNull());
  }

  void OverrideAsyncActivationTimeout(base::TimeDelta timeout_ms) {
    AudioInputStreamDataInterceptor* audio_input_stream_data_interceptor =
        static_cast<AudioInputStreamDataInterceptor*>(stream_.get());
    static_cast<WASAPIAudioInputStream*>(
        audio_input_stream_data_interceptor->GetUnderlyingStreamForTesting())
        ->OverrideAsyncActivationTimeoutForTesting(timeout_ms);
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<AudioManager> audio_manager_;
  AudioDeviceInfoAccessorForTests device_info_accessor_;
  AudioParameters params_;
  ScopedAudioInputStream stream_;
  FakeWinWASAPIEnvironment fake_wasapi_environment_;
  base::HistogramTester histogram_tester_;
};

TEST_P(WinAudioProcessLoopbackTest, OpenStreamSuccess) {
  ASSERT_THAT(stream_->Open(), Eq(AudioInputStream::OpenOutcome::kSuccess));
  histogram_tester_.ExpectTotalCount(
      "Media.Audio.Capture.Win.TimeToGetAudioClient", 1);
  histogram_tester_.ExpectBucketCount(
      "Media.Audio.Capture.Win.GetAudioClientTimedOut", false, 1);
}

TEST_P(WinAudioProcessLoopbackTest,
       OpenStreamActivateAudioInterfaceAsyncFailed) {
  fake_wasapi_environment_.SimulateError(
      WASAPITestErrorCode::kActivateAudioInterfaceAsyncFailed);
  EXPECT_EQ(stream_->Open(), AudioInputStream::OpenOutcome::kFailed);
  histogram_tester_.ExpectTotalCount(
      "Media.Audio.Capture.Win.TimeToGetAudioClient", 0);
  histogram_tester_.ExpectTotalCount(
      "Media.Audio.Capture.Win.GetAudioClientTimedOut", 0);
}

TEST_P(WinAudioProcessLoopbackTest,
       OpenInputStreamActivateAudioInterfaceAsyncOperationTimedOut) {
  fake_wasapi_environment_.SimulateError(
      WASAPITestErrorCode::kAudioClientActivationTimeout);
  // Override the default timeout so that this test can run quickly. The
  // default timeout is 10 seconds.
  OverrideAsyncActivationTimeout(kShortAsyncActivationTimeoutMs);
  EXPECT_EQ(stream_->Open(), AudioInputStream::OpenOutcome::kFailed);
  histogram_tester_.ExpectTotalCount(
      "Media.Audio.Capture.Win.TimeToGetAudioClient", 0);
  histogram_tester_.ExpectBucketCount(
      "Media.Audio.Capture.Win.GetAudioClientTimedOut", true, 1);
}

TEST_P(WinAudioProcessLoopbackTest,
       OpenStreamAudioClientActivationAsyncOperationFailed) {
  fake_wasapi_environment_.SimulateError(
      WASAPITestErrorCode::kAudioClientActivationAsyncOperationFailed);
  // Override the default timeout so that this test can run quickly. The
  // default timeout is 10 seconds.
  OverrideAsyncActivationTimeout(kShortAsyncActivationTimeoutMs);
  EXPECT_EQ(stream_->Open(), AudioInputStream::OpenOutcome::kFailed);
  histogram_tester_.ExpectTotalCount(
      "Media.Audio.Capture.Win.TimeToGetAudioClient", 0);
  histogram_tester_.ExpectBucketCount(
      "Media.Audio.Capture.Win.GetAudioClientTimedOut", true, 1);
}

TEST_P(WinAudioProcessLoopbackTest, OpenStreamAudioClientActivationFailed) {
  fake_wasapi_environment_.SimulateError(
      WASAPITestErrorCode::kAudioClientActivationFailed);
  EXPECT_EQ(stream_->Open(), AudioInputStream::OpenOutcome::kFailed);
  histogram_tester_.ExpectTotalCount(
      "Media.Audio.Capture.Win.TimeToGetAudioClient", 1);
  histogram_tester_.ExpectBucketCount(
      "Media.Audio.Capture.Win.GetAudioClientTimedOut", false, 1);
}


TEST_P(WinAudioProcessLoopbackTest, SuccessfulCapture) {
  ASSERT_THAT(stream_->Open(), Eq(AudioInputStream::OpenOutcome::kSuccess));

  FakeAudioInputCallback sink;
  stream_->Start(&sink);
  ASSERT_FALSE(sink.error());
  sink.WaitForData();
  sink.WaitForData();
  stream_.Close();

  EXPECT_EQ(sink.num_callbacks(), 2);
  EXPECT_GT(sink.num_received_audio_frames(), 0);
  EXPECT_FALSE(sink.error());
  histogram_tester_.ExpectTotalCount(
      "Media.Audio.Capture.Win.TimeToGetAudioClient", 1);
  histogram_tester_.ExpectBucketCount(
      "Media.Audio.Capture.Win.GetAudioClientTimedOut", false, 1);
}

INSTANTIATE_TEST_SUITE_P(
    ProcessLoopbackDevices,
    WinAudioProcessLoopbackTest,
    ::testing::Values(AudioDeviceDescription::kApplicationLoopbackDeviceId,
                      AudioDeviceDescription::kLoopbackWithoutChromeId,
                      AudioDeviceDescription::kLoopbackAllDevicesId),
    [](const testing::TestParamInfo<WinAudioProcessLoopbackTest::ParamType>&
           info) {
      return info.param == AudioDeviceDescription::kApplicationLoopbackDeviceId
                 ? "ApplicationLoopback"
                 : (info.param ==
                            AudioDeviceDescription::kLoopbackWithoutChromeId
                        ? "LoopbackWithoutChromeId"
                        : "LoopbackAllDevices");
    });

// This test is intended for manual tests and should only be enabled
// when it is required to store the captured data on a local file.
// By default, GTest will print out YOU HAVE 1 DISABLED TEST.
// To include disabled tests in test execution, just invoke the test program
// with --gtest_also_run_disabled_tests or set the
// GTEST_ALSO_RUN_DISABLED_TESTS environment variable to a value greater than
// 0.
TEST_F(WinAudioInputTest, DISABLED_WASAPIAudioInputStreamRecordToFile) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));

  // Name of the output PCM file containing captured data. The output file
  // will be stored in the directory containing 'media_unittests.exe'.
  // Example of full name: \src\build\Debug\out_stereo_10sec.pcm.
  const char* file_name = "out_10sec.pcm";

  AudioInputStreamWrapper aisw(audio_manager_.get());
  ScopedAudioInputStream ais(aisw.Create());
  EXPECT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);

  VLOG(0) << ">> Sample rate: " << aisw.sample_rate() << " [Hz]";
  WriteToFileAudioSink file_sink(file_name);
  VLOG(0) << ">> Speak into the default microphone while recording.";
  ais->Start(&file_sink);
  base::PlatformThread::Sleep(TestTimeouts::action_timeout());
  ais->Stop();
  VLOG(0) << ">> Recording has stopped.";
  ais.Close();
}

// As above, intended for manual testing only but this time using the raw
// capture mode.
TEST_F(WinAudioInputTest, DISABLED_WASAPIAudioInputStreamRecordToFileRAW) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));

  // Name of the output PCM file containing captured data. The output file
  // will be stored in the directory containing 'media_unittests.exe'.
  // Example of full name: \src\build\Debug\out_stereo_10sec_raw.pcm.
  const char* file_name = "out_10sec_raw.pcm";

  AudioInputStreamWrapper aisw(audio_manager_.get());
  ScopedAudioInputStream ais(aisw.Create());
  EXPECT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);

  VLOG(0) << ">> Sample rate: " << aisw.sample_rate() << " [Hz]";
  WriteToFileAudioSink file_sink(file_name);
  VLOG(0) << ">> Speak into the default microphone while recording.";
  ais->Start(&file_sink);
  base::PlatformThread::Sleep(TestTimeouts::action_timeout());
  ais->Stop();
  VLOG(0) << ">> Recording has stopped.";
  ais.Close();
}

TEST_F(WinAudioInputTest, DISABLED_WASAPIAudioInputStreamResampleToFile) {
  ABORT_AUDIO_TEST_IF_NOT(HasCoreAudioAndInputDevices(audio_manager_.get()));

  // This is basically the same test as WASAPIAudioInputStreamRecordToFile
  // except it forces use of a different sample rate than is preferred by
  // the hardware.  This functionality is offered while we still have code
  // that doesn't ask the lower levels for what the preferred audio parameters
  // are (and previously depended on the old Wave API to do this
  // automatically).

  struct TestData {
    const int rate;
    const int frames;
    ChannelLayoutConfig layout;
  } tests[] = {
      {8000, 80, media::ChannelLayoutConfig::Mono()},
      {8000, 80, media::ChannelLayoutConfig::Stereo()},
      {44100, 441, media::ChannelLayoutConfig::Mono()},
      {44100, 1024, media::ChannelLayoutConfig::Stereo()},
  };

  for (const auto& test : tests) {
    AudioParameters params;
    ASSERT_TRUE(SUCCEEDED(CoreAudioUtil::GetPreferredAudioParameters(
        AudioDeviceDescription::kDefaultDeviceId, false, &params)));

    VLOG(0) << ">> Hardware sample rate: " << params.sample_rate() << " [Hz]";
    VLOG(0) << ">> Hardware channel layout: "
            << ChannelLayoutToString(params.channel_layout());

    // Pick a somewhat difficult sample rate to convert too.
    // If the sample rate is 8kHz, 16kHz, 32kHz, 48kHz etc, we convert to
    // 44.1kHz.
    // Otherwise (e.g. 44.1kHz, 22.05kHz etc) we convert to 48kHz.
    const int hw_sample_rate = params.sample_rate();
    params.Reset(params.format(), test.layout, test.rate, test.frames);

    std::string file_name(base::StringPrintf(
        "resampled_10sec_%i_to_%i_%s.pcm", hw_sample_rate, params.sample_rate(),
        ChannelLayoutToString(params.channel_layout())));

    AudioInputStreamWrapper aisw(audio_manager_.get(), params);
    ScopedAudioInputStream ais(aisw.Create());
    EXPECT_EQ(ais->Open(), AudioInputStream::OpenOutcome::kSuccess);

    VLOG(0) << ">> Resampled rate will be: " << aisw.sample_rate() << " [Hz]";
    VLOG(0) << ">> New layout will be: "
            << ChannelLayoutToString(params.channel_layout());
    WriteToFileAudioSink file_sink(file_name.c_str());
    VLOG(0) << ">> Speak into the default microphone while recording.";
    ais->Start(&file_sink);
    base::PlatformThread::Sleep(TestTimeouts::action_timeout());
    ais->Stop();
    VLOG(0) << ">> Recording has stopped.";
    ais.Close();
  }
}

}  // namespace media

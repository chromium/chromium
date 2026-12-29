// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.


#include "third_party/blink/renderer/modules/media/audio/audio_renderer_mixer_input.h"

#include <stddef.h>

#include <array>
#include <memory>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_latency.h"
#include "media/base/fake_audio_render_callback.h"
#include "media/base/media_switches.h"
#include "media/base/mock_audio_renderer_sink.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/modules/media/audio/audio_renderer_mixer.h"
#include "third_party/blink/renderer/modules/media/audio/audio_renderer_mixer_pool.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

using testing::_;

namespace blink {

constexpr int kSampleRate = 48000;
constexpr int kBufferSize = 8192;
constexpr media::ChannelLayout kChannelLayout = media::CHANNEL_LAYOUT_STEREO;
constexpr char kDefaultDeviceId[] = "default";
constexpr char kAnotherDeviceId[] = "another";
constexpr char kUnauthorizedDeviceId[] = "unauthorized";
constexpr char kNonexistentDeviceId[] = "nonexistent";

class AudioRendererMixerInputTest : public testing::Test,
                                    public AudioRendererMixerPool {
 public:
  AudioRendererMixerInputTest() {
    audio_parameters_ = media::AudioParameters(
        media::AudioParameters::AUDIO_PCM_LINEAR,
        media::ChannelLayoutConfig::FromLayout<kChannelLayout>(), kSampleRate,
        kBufferSize);

    CreateMixerInput(kDefaultDeviceId);
    fake_callback_ =
        std::make_unique<media::FakeAudioRenderCallback>(0, kSampleRate);
    audio_bus_ = media::AudioBus::Create(audio_parameters_);
  }

  AudioRendererMixerInputTest(const AudioRendererMixerInputTest&) = delete;
  AudioRendererMixerInputTest& operator=(const AudioRendererMixerInputTest&) =
      delete;

  void CreateMixerInput(const std::string& device_id) {
    mixer_input_ = base::MakeRefCounted<AudioRendererMixerInput>(
        this, LocalFrameToken(), FrameToken(), device_id,
        media::AudioLatency::Type::kPlayback);
    mixer_input_->GetOutputDeviceInfoAsync(base::DoNothing());
    task_environment_.RunUntilIdle();
  }

  AudioRendererMixer* GetMixer(
      const LocalFrameToken&,
      const FrameToken&,
      const media::AudioParameters& params,
      media::AudioLatency::Type,
      const media::OutputDeviceInfo& sink_info,
      scoped_refptr<media::AudioRendererSink> sink) override {
    EXPECT_TRUE(params.IsValid());
    size_t idx = (sink_info.device_id() == kDefaultDeviceId) ? 0 : 1;
    if (!mixers_[idx]) {
      EXPECT_CALL(*static_cast<media::MockAudioRendererSink*>(sink.get()),
                  Start());

      mixers_[idx] = std::make_unique<AudioRendererMixer>(audio_parameters_,
                                                          std::move(sink));
    }
    EXPECT_CALL(*this, ReturnMixer(mixers_[idx].get()));
    return mixers_[idx].get();
  }

  double ProvideInput() {
    return mixer_input_->ProvideInput(audio_bus_.get(), 0, {});
  }

  scoped_refptr<media::AudioRendererSink> GetSink(
      const LocalFrameToken&,
      const FrameToken&,
      std::string_view device_id) override {
    media::OutputDeviceStatus status = media::OUTPUT_DEVICE_STATUS_OK;
    if (device_id == kNonexistentDeviceId) {
      status = media::OUTPUT_DEVICE_STATUS_ERROR_NOT_FOUND;
    } else if (device_id == kUnauthorizedDeviceId) {
      status = media::OUTPUT_DEVICE_STATUS_ERROR_NOT_AUTHORIZED;
    }
    auto sink = base::MakeRefCounted<media::MockAudioRendererSink>(
        std::string(device_id), status);
    EXPECT_CALL(*sink, Stop());
    last_created_sink_ = sink;
    return sink;
  }

  MOCK_METHOD1(ReturnMixer, void(AudioRendererMixer*));

  MOCK_METHOD1(SwitchCallbackCalled, void(media::OutputDeviceStatus));
  MOCK_METHOD1(OnDeviceInfoReceived, void(media::OutputDeviceInfo));

  void SwitchCallback(base::RunLoop* loop, media::OutputDeviceStatus result) {
    SwitchCallbackCalled(result);
    loop->Quit();
  }

  AudioRendererMixer* GetInputMixer() { return mixer_input_->mixer_; }
  media::MockAudioRendererSink* GetMockSink() const {
    return static_cast<media::MockAudioRendererSink*>(
        mixer_input_->sink_.get());
  }

 protected:
  ~AudioRendererMixerInputTest() override = default;

  base::test::SingleThreadTaskEnvironment task_environment_;
  media::AudioParameters audio_parameters_;
  std::array<std::unique_ptr<AudioRendererMixer>, 2> mixers_;
  scoped_refptr<AudioRendererMixerInput> mixer_input_;
  scoped_refptr<media::MockAudioRendererSink> last_created_sink_;
  std::unique_ptr<media::FakeAudioRenderCallback> fake_callback_;
  std::unique_ptr<media::AudioBus> audio_bus_;
};

// Test that getting and setting the volume work as expected.  The volume is
// returned from ProvideInput() only when playing.
TEST_F(AudioRendererMixerInputTest, GetSetVolume) {
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  mixer_input_->Play();

  // Starting volume should be 1.0.
  EXPECT_DOUBLE_EQ(ProvideInput(), 1);

  const double kVolume = 0.5;
  EXPECT_TRUE(mixer_input_->SetVolume(kVolume));
  EXPECT_DOUBLE_EQ(ProvideInput(), kVolume);

  mixer_input_->Stop();
}

// Test Start()/Play()/Pause()/Stop()/playing() all work as expected.  Also
// implicitly tests that AddMixerInput() and RemoveMixerInput() work without
// crashing; functional tests for these methods are in AudioRendererMixerTest.
TEST_F(AudioRendererMixerInputTest, StartPlayPauseStopPlaying) {
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  mixer_input_->Play();
  EXPECT_DOUBLE_EQ(ProvideInput(), 1);
  mixer_input_->Pause(media::AudioRendererSink::PauseReason::kPlaybackPaused);
  mixer_input_->Play();
  EXPECT_DOUBLE_EQ(ProvideInput(), 1);
  mixer_input_->Stop();
}

// Test that Stop() can be called before Initialize() and Start().
TEST_F(AudioRendererMixerInputTest, StopBeforeInitializeOrStart) {
  mixer_input_->Stop();

  // Verify Stop() works without Initialize() or Start().
  CreateMixerInput(kDefaultDeviceId);
  mixer_input_->Stop();
}

// Test that Start() can be called after Stop().
TEST_F(AudioRendererMixerInputTest, StartAfterStop) {
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Stop();

  mixer_input_->GetOutputDeviceInfoAsync(base::DoNothing());
  task_environment_.RunUntilIdle();

  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  mixer_input_->Stop();
}

// Test that Initialize() can be called again after Stop().
TEST_F(AudioRendererMixerInputTest, InitializeAfterStop) {
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  mixer_input_->Stop();

  mixer_input_->GetOutputDeviceInfoAsync(base::DoNothing());
  task_environment_.RunUntilIdle();
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Stop();
}

// Test SwitchOutputDevice().
TEST_F(AudioRendererMixerInputTest, SwitchOutputDevice) {
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  const std::string kDeviceId("mock-device-id");
  EXPECT_CALL(*this, SwitchCallbackCalled(media::OUTPUT_DEVICE_STATUS_OK));
  AudioRendererMixer* old_mixer = GetInputMixer();
  EXPECT_EQ(old_mixer, mixers_[0].get());
  base::RunLoop run_loop;
  mixer_input_->SwitchOutputDevice(
      kDeviceId,
      blink::BindOnce(&AudioRendererMixerInputTest::SwitchCallback,
                      Unretained(this), blink::Unretained(&run_loop)));
  run_loop.Run();
  AudioRendererMixer* new_mixer = GetInputMixer();
  EXPECT_EQ(new_mixer, mixers_[1].get());
  EXPECT_NE(old_mixer, new_mixer);
  mixer_input_->Stop();
}

TEST_F(AudioRendererMixerInputTest, StopDuringSwitchOutputDevice) {
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  const std::string kDeviceId("mock-device-id");
  EXPECT_CALL(*this,
              SwitchCallbackCalled(media::OUTPUT_DEVICE_STATUS_ERROR_INTERNAL));
  base::RunLoop run_loop;
  mixer_input_->SwitchOutputDevice(
      kDeviceId,
      blink::BindOnce(&AudioRendererMixerInputTest::SwitchCallback,
                      Unretained(this), blink::Unretained(&run_loop)));
  mixer_input_->Stop();
  run_loop.Run();
}

// Test SwitchOutputDevice() to the same device as the current (default) device
TEST_F(AudioRendererMixerInputTest, SwitchOutputDeviceToSameDevice) {
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  EXPECT_CALL(*this, SwitchCallbackCalled(media::OUTPUT_DEVICE_STATUS_OK));
  AudioRendererMixer* old_mixer = GetInputMixer();
  base::RunLoop run_loop;
  mixer_input_->SwitchOutputDevice(
      kDefaultDeviceId,
      blink::BindOnce(&AudioRendererMixerInputTest::SwitchCallback,
                      Unretained(this), blink::Unretained(&run_loop)));
  run_loop.Run();
  AudioRendererMixer* new_mixer = GetInputMixer();
  EXPECT_EQ(old_mixer, new_mixer);
  mixer_input_->Stop();
}

// Test SwitchOutputDevice() to the new device
TEST_F(AudioRendererMixerInputTest, SwitchOutputDeviceToAnotherDevice) {
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  EXPECT_CALL(*this, SwitchCallbackCalled(media::OUTPUT_DEVICE_STATUS_OK));
  AudioRendererMixer* old_mixer = GetInputMixer();
  base::RunLoop run_loop;
  mixer_input_->SwitchOutputDevice(
      kAnotherDeviceId,
      blink::BindOnce(&AudioRendererMixerInputTest::SwitchCallback,
                      Unretained(this), blink::Unretained(&run_loop)));
  run_loop.Run();
  AudioRendererMixer* new_mixer = GetInputMixer();
  EXPECT_NE(old_mixer, new_mixer);
  mixer_input_->Stop();
}

// Test that SwitchOutputDevice() to a nonexistent device fails.
TEST_F(AudioRendererMixerInputTest, SwitchOutputDeviceToNonexistentDevice) {
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  EXPECT_CALL(
      *this, SwitchCallbackCalled(media::OUTPUT_DEVICE_STATUS_ERROR_NOT_FOUND));
  base::RunLoop run_loop;
  mixer_input_->SwitchOutputDevice(
      kNonexistentDeviceId,
      blink::BindOnce(&AudioRendererMixerInputTest::SwitchCallback,
                      Unretained(this), blink::Unretained(&run_loop)));
  run_loop.Run();
  mixer_input_->Stop();
}

// Test that SwitchOutputDevice() to an unauthorized device fails.
TEST_F(AudioRendererMixerInputTest, SwitchOutputDeviceToUnauthorizedDevice) {
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  EXPECT_CALL(*this, SwitchCallbackCalled(
                         media::OUTPUT_DEVICE_STATUS_ERROR_NOT_AUTHORIZED));
  base::RunLoop run_loop;
  mixer_input_->SwitchOutputDevice(
      kUnauthorizedDeviceId,
      blink::BindOnce(&AudioRendererMixerInputTest::SwitchCallback,
                      Unretained(this), blink::Unretained(&run_loop)));
  run_loop.Run();
  mixer_input_->Stop();
}

// Test that calling SwitchOutputDevice() before Start() succeeds.
TEST_F(AudioRendererMixerInputTest, SwitchOutputDeviceBeforeStart) {
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  base::RunLoop run_loop;
  EXPECT_CALL(*this, SwitchCallbackCalled(media::OUTPUT_DEVICE_STATUS_OK));
  mixer_input_->SwitchOutputDevice(
      kAnotherDeviceId,
      blink::BindOnce(&AudioRendererMixerInputTest::SwitchCallback,
                      Unretained(this), blink::Unretained(&run_loop)));
  mixer_input_->Start();
  run_loop.Run();
  mixer_input_->Stop();
}

// Test that calling SwitchOutputDevice() succeeds even if Start() is never
// called.
TEST_F(AudioRendererMixerInputTest, SwitchOutputDeviceWithoutStart) {
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  base::RunLoop run_loop;
  EXPECT_CALL(*this, SwitchCallbackCalled(media::OUTPUT_DEVICE_STATUS_OK));
  mixer_input_->SwitchOutputDevice(
      kAnotherDeviceId,
      blink::BindOnce(&AudioRendererMixerInputTest::SwitchCallback,
                      Unretained(this), blink::Unretained(&run_loop)));
  run_loop.Run();
  mixer_input_->Stop();
}

// Test that calling SwitchOutputDevice() works after calling Stop(), and that
// restarting works after the call to SwitchOutputDevice().
TEST_F(AudioRendererMixerInputTest, SwitchOutputDeviceAfterStopBeforeRestart) {
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  mixer_input_->Stop();

  base::RunLoop run_loop;
  EXPECT_CALL(*this, SwitchCallbackCalled(media::OUTPUT_DEVICE_STATUS_OK));
  mixer_input_->SwitchOutputDevice(
      kAnotherDeviceId,
      blink::BindOnce(&AudioRendererMixerInputTest::SwitchCallback,
                      Unretained(this), blink::Unretained(&run_loop)));
  run_loop.Run();

  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  mixer_input_->Stop();
}

// Test that calling SwitchOutputDevice() works before calling Initialize(),
// and that initialization and restart work after the call to
// SwitchOutputDevice().
TEST_F(AudioRendererMixerInputTest, SwitchOutputDeviceBeforeInitialize) {
  base::RunLoop run_loop;
  EXPECT_CALL(*this, SwitchCallbackCalled(media::OUTPUT_DEVICE_STATUS_OK));
  mixer_input_->SwitchOutputDevice(
      kAnotherDeviceId,
      blink::BindOnce(&AudioRendererMixerInputTest::SwitchCallback,
                      Unretained(this), blink::Unretained(&run_loop)));
  run_loop.Run();

  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  mixer_input_->Stop();
}

// Test that calling SwitchOutputDevice() before
// GetOutputDeviceInfoAsync() works correctly.
TEST_F(AudioRendererMixerInputTest, SwitchOutputDeviceBeforeGODIA) {
  mixer_input_->Stop();
  mixer_input_ = base::MakeRefCounted<AudioRendererMixerInput>(
      this, LocalFrameToken(), FrameToken(), kDefaultDeviceId,
      media::AudioLatency::Type::kPlayback);

  base::RunLoop run_loop;
  EXPECT_CALL(*this, SwitchCallbackCalled(media::OUTPUT_DEVICE_STATUS_OK));
  mixer_input_->SwitchOutputDevice(
      kAnotherDeviceId,
      blink::BindOnce(&AudioRendererMixerInputTest::SwitchCallback,
                      Unretained(this), blink::Unretained(&run_loop)));
  run_loop.Run();
  mixer_input_->Stop();
}

// Test that calling SwitchOutputDevice() during an ongoing
// GetOutputDeviceInfoAsync() call works correctly.
TEST_F(AudioRendererMixerInputTest, SwitchOutputDeviceDuringGODIA) {
  mixer_input_->Stop();
  mixer_input_ = base::MakeRefCounted<AudioRendererMixerInput>(
      this, LocalFrameToken(), FrameToken(), kDefaultDeviceId,
      media::AudioLatency::Type::kPlayback);

  mixer_input_->GetOutputDeviceInfoAsync(BindOnce(
      &AudioRendererMixerInputTest::OnDeviceInfoReceived, Unretained(this)));
  mixer_input_->SwitchOutputDevice(
      kAnotherDeviceId,
      BindOnce(&AudioRendererMixerInputTest::SwitchCallbackCalled,
               Unretained(this)));
  {
    // Verify that first the GODIA call returns, then the SwitchOutputDevice().
    testing::InSequence sequence_required;
    media::OutputDeviceInfo info;
    constexpr auto kExpectedStatus = media::OUTPUT_DEVICE_STATUS_OK;
    EXPECT_CALL(*this, OnDeviceInfoReceived(_))
        .WillOnce(testing::SaveArg<0>(&info));
    EXPECT_CALL(*this, SwitchCallbackCalled(media::OUTPUT_DEVICE_STATUS_OK));
    task_environment_.RunUntilIdle();
    EXPECT_EQ(kExpectedStatus, info.device_status());
    EXPECT_EQ(kDefaultDeviceId, info.device_id());
  }

  mixer_input_->Stop();
}

// Test that calling GetOutputDeviceInfoAsync() during an ongoing
// SwitchOutputDevice() call works correctly.
TEST_F(AudioRendererMixerInputTest, GODIADuringSwitchOutputDevice) {
  mixer_input_->Stop();
  mixer_input_ = base::MakeRefCounted<AudioRendererMixerInput>(
      this, LocalFrameToken(), FrameToken(), kDefaultDeviceId,
      media::AudioLatency::Type::kPlayback);

  mixer_input_->SwitchOutputDevice(
      kAnotherDeviceId,
      BindOnce(&AudioRendererMixerInputTest::SwitchCallbackCalled,
               Unretained(this)));
  mixer_input_->GetOutputDeviceInfoAsync(BindOnce(
      &AudioRendererMixerInputTest::OnDeviceInfoReceived, Unretained(this)));

  {
    // Verify that first the SwitchOutputDevice call returns, then the GODIA().
    testing::InSequence sequence_required;
    EXPECT_CALL(*this, SwitchCallbackCalled(media::OUTPUT_DEVICE_STATUS_OK));
    media::OutputDeviceInfo info;
    constexpr auto kExpectedStatus = media::OUTPUT_DEVICE_STATUS_OK;
    EXPECT_CALL(*this, OnDeviceInfoReceived(_))
        .WillOnce(testing::SaveArg<0>(&info));
    task_environment_.RunUntilIdle();
    EXPECT_EQ(kExpectedStatus, info.device_status());
    EXPECT_EQ(kAnotherDeviceId, info.device_id());
  }

  mixer_input_->Stop();
}

// Test that calling GetOutputDeviceInfoAsync() during an ongoing
// SwitchOutputDevice() call which eventually fails works correctly.
TEST_F(AudioRendererMixerInputTest, GODIADuringSwitchOutputDeviceWhichFails) {
  mixer_input_->Stop();
  mixer_input_ = base::MakeRefCounted<AudioRendererMixerInput>(
      this, LocalFrameToken(), FrameToken(), kDefaultDeviceId,
      media::AudioLatency::Type::kPlayback);

  mixer_input_->SwitchOutputDevice(
      kNonexistentDeviceId,
      BindOnce(&AudioRendererMixerInputTest::SwitchCallbackCalled,
               Unretained(this)));
  mixer_input_->GetOutputDeviceInfoAsync(BindOnce(
      &AudioRendererMixerInputTest::OnDeviceInfoReceived, Unretained(this)));

  {
    // Verify that first the SwitchOutputDevice call returns, then the GODIA().
    testing::InSequence sequence_required;
    EXPECT_CALL(*this, SwitchCallbackCalled(
                           media::OUTPUT_DEVICE_STATUS_ERROR_NOT_FOUND));
    media::OutputDeviceInfo info;
    constexpr auto kExpectedStatus = media::OUTPUT_DEVICE_STATUS_OK;
    EXPECT_CALL(*this, OnDeviceInfoReceived(_))
        .WillOnce(testing::SaveArg<0>(&info));
    task_environment_.RunUntilIdle();
    EXPECT_EQ(kExpectedStatus, info.device_status());
    EXPECT_EQ(kDefaultDeviceId, info.device_id());
  }

  mixer_input_->Stop();
}

// Test that a second GetOutputDeviceInfoAsync() after Stop() waits for the
// in-flight GetOutputDeviceInfoAsync() to complete rather than dropping and
// recreating `sink_`.
TEST_F(AudioRendererMixerInputTest, StopDuringGODIA) {
  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  mixer_input_->Stop();
  mixers_[0].reset();

  mixer_input_->GetOutputDeviceInfoAsync(BindOnce(
      &AudioRendererMixerInputTest::OnDeviceInfoReceived, Unretained(this)));
  auto first_sink = last_created_sink_;
  ASSERT_TRUE(first_sink);

  // Stop() followed by new GetOutputDeviceInfoAsync() calls before the first
  // request completes must wait on the existing sink rather than overwriting
  // it.
  mixer_input_->Stop();
  mixer_input_->GetOutputDeviceInfoAsync(BindOnce(
      &AudioRendererMixerInputTest::OnDeviceInfoReceived, Unretained(this)));
  mixer_input_->Stop();
  mixer_input_->GetOutputDeviceInfoAsync(BindOnce(
      &AudioRendererMixerInputTest::OnDeviceInfoReceived, Unretained(this)));
  EXPECT_EQ(first_sink, last_created_sink_);

  media::OutputDeviceInfo first_info;
  media::OutputDeviceInfo second_info;
  media::OutputDeviceInfo third_info;
  base::RunLoop run_loop;
  {
    testing::InSequence sequence_required;
    EXPECT_CALL(*this, OnDeviceInfoReceived(_))
        .WillOnce(testing::SaveArg<0>(&first_info));
    EXPECT_CALL(*this, OnDeviceInfoReceived(_))
        .WillOnce(testing::SaveArg<0>(&second_info));
    EXPECT_CALL(*this, OnDeviceInfoReceived(_))
        .WillOnce([&](media::OutputDeviceInfo info) {
          third_info = std::move(info);
          run_loop.Quit();
        });
    run_loop.Run();
  }
  EXPECT_EQ(media::OUTPUT_DEVICE_STATUS_OK, first_info.device_status());
  EXPECT_EQ(kDefaultDeviceId, first_info.device_id());
  EXPECT_EQ(media::OUTPUT_DEVICE_STATUS_OK, second_info.device_status());
  EXPECT_EQ(kDefaultDeviceId, second_info.device_id());
  EXPECT_EQ(media::OUTPUT_DEVICE_STATUS_OK, third_info.device_status());
  EXPECT_EQ(kDefaultDeviceId, third_info.device_id());

  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();
  mixer_input_->Stop();
}

// Test that a pending SwitchOutputDevice() still completes cleanly after
// GetOutputDeviceInfoAsync() finishes when Stop() and a second
// GetOutputDeviceInfoAsync() occur mid-authorization.
TEST_F(AudioRendererMixerInputTest,
       StopDuringGODIAWithPendingSwitchOutputDevice) {
  mixer_input_->Stop();
  mixer_input_ = base::MakeRefCounted<AudioRendererMixerInput>(
      this, LocalFrameToken(), FrameToken(), kDefaultDeviceId,
      media::AudioLatency::Type::kPlayback);

  mixer_input_->GetOutputDeviceInfoAsync(BindOnce(
      &AudioRendererMixerInputTest::OnDeviceInfoReceived, Unretained(this)));
  auto first_sink = last_created_sink_;
  ASSERT_TRUE(first_sink);

  mixer_input_->SwitchOutputDevice(
      kAnotherDeviceId,
      BindOnce(&AudioRendererMixerInputTest::SwitchCallbackCalled,
               Unretained(this)));

  mixer_input_->Stop();
  mixer_input_->GetOutputDeviceInfoAsync(BindOnce(
      &AudioRendererMixerInputTest::OnDeviceInfoReceived, Unretained(this)));
  EXPECT_EQ(first_sink, last_created_sink_);

  media::OutputDeviceInfo first_info;
  media::OutputDeviceInfo second_info;
  base::RunLoop run_loop;
  {
    testing::InSequence sequence_required;
    EXPECT_CALL(*this, OnDeviceInfoReceived(_))
        .WillOnce(testing::SaveArg<0>(&first_info));
    EXPECT_CALL(*this, OnDeviceInfoReceived(_))
        .WillOnce(testing::SaveArg<0>(&second_info));
    EXPECT_CALL(*this, SwitchCallbackCalled(media::OUTPUT_DEVICE_STATUS_OK))
        .WillOnce([&](media::OutputDeviceStatus) { run_loop.Quit(); });
    run_loop.Run();
  }
  EXPECT_EQ(media::OUTPUT_DEVICE_STATUS_OK, first_info.device_status());
  EXPECT_EQ(kDefaultDeviceId, first_info.device_id());
  EXPECT_EQ(media::OUTPUT_DEVICE_STATUS_OK, second_info.device_status());
  EXPECT_EQ(kDefaultDeviceId, second_info.device_id());

  mixer_input_->Stop();
}

// Test that SwitchOutputDevice() -> GetOutputDeviceInfoAsync() -> Stop() ->
// GetOutputDeviceInfoAsync() aborts the switch and resolves both device info
// callbacks via the single post-Stop() authorization.
TEST_F(AudioRendererMixerInputTest, StopAndGODIADuringSwitchOutputDevice) {
  mixer_input_->Stop();
  mixer_input_ = base::MakeRefCounted<AudioRendererMixerInput>(
      this, LocalFrameToken(), FrameToken(), kDefaultDeviceId,
      media::AudioLatency::Type::kPlayback);

  mixer_input_->SwitchOutputDevice(
      kAnotherDeviceId,
      BindOnce(&AudioRendererMixerInputTest::SwitchCallbackCalled,
               Unretained(this)));
  mixer_input_->GetOutputDeviceInfoAsync(BindOnce(
      &AudioRendererMixerInputTest::OnDeviceInfoReceived, Unretained(this)));

  mixer_input_->Stop();

  mixer_input_->GetOutputDeviceInfoAsync(BindOnce(
      &AudioRendererMixerInputTest::OnDeviceInfoReceived, Unretained(this)));
  auto second_godia_sink = last_created_sink_;
  ASSERT_TRUE(second_godia_sink);

  media::OutputDeviceInfo first_info;
  media::OutputDeviceInfo second_info;
  base::RunLoop run_loop;
  {
    testing::InSequence sequence_required;
    EXPECT_CALL(*this, SwitchCallbackCalled(
                           media::OUTPUT_DEVICE_STATUS_ERROR_INTERNAL));
    EXPECT_CALL(*this, OnDeviceInfoReceived(_))
        .WillOnce(testing::SaveArg<0>(&first_info));
    EXPECT_CALL(*this, OnDeviceInfoReceived(_))
        .WillOnce([&](media::OutputDeviceInfo info) {
          second_info = std::move(info);
          run_loop.Quit();
        });
    run_loop.Run();
  }
  EXPECT_EQ(second_godia_sink, last_created_sink_);
  EXPECT_EQ(media::OUTPUT_DEVICE_STATUS_OK, first_info.device_status());
  EXPECT_EQ(kDefaultDeviceId, first_info.device_id());
  EXPECT_EQ(media::OUTPUT_DEVICE_STATUS_OK, second_info.device_status());
  EXPECT_EQ(kDefaultDeviceId, second_info.device_id());

  mixer_input_->Stop();
}

// Test that calling SwitchOutputDevice() with an empty device id does nothing
// when we're already on the default device.
TEST_F(AudioRendererMixerInputTest, SwitchOutputDeviceEmptyDeviceId) {
  EXPECT_CALL(*this, SwitchCallbackCalled(media::OUTPUT_DEVICE_STATUS_OK));
  mixer_input_->SwitchOutputDevice(
      std::string(),
      BindOnce(&AudioRendererMixerInputTest::SwitchCallbackCalled,
               Unretained(this)));

  // No RunUntilIdle() since switch should immediately return success.
  testing::Mock::VerifyAndClear(this);

  mixer_input_->Stop();
}

// Test that Pause(kPlaybackPaused) immediately pauses the underlying sink when
// the input is playing, whereas Pause(kWaitingForData) retains mixer playback.
TEST_F(AudioRendererMixerInputTest, PauseImmediateAndDelayed) {
  base::test::ScopedFeatureList feature_list(
      media::kAudioRendererMixerImmediatePause);

  // gMock requires expectations to be set before a mock is passed to an API,
  // so set them before Start() hands the sink to the mixer.
  ASSERT_TRUE(last_created_sink_);
  int pause_count = 0;
  int play_count = 0;
  EXPECT_CALL(*last_created_sink_,
              Pause(media::AudioRendererSink::PauseReason::kPlaybackPaused))
      .WillRepeatedly([&pause_count]() { ++pause_count; });
  EXPECT_CALL(*last_created_sink_, Play()).WillRepeatedly([&play_count]() {
    ++play_count;
  });

  mixer_input_->Initialize(audio_parameters_, fake_callback_.get());
  mixer_input_->Start();

  // Calling Pause() after Start() but before Play() (as in
  // MaybeStartRealSink()) is a no-op; the auto-started mixer keeps running
  // until its delayed pause kicks in.
  mixer_input_->Pause(media::AudioRendererSink::PauseReason::kPlaybackPaused);
  EXPECT_EQ(0, pause_count);

  // The mixer is still playing, so adding the input does not call Play().
  mixer_input_->Play();
  EXPECT_EQ(0, play_count);

  // Pause(kWaitingForData) should remove the input without immediately pausing
  // the underlying sink.
  mixer_input_->Pause(media::AudioRendererSink::PauseReason::kWaitingForData);
  EXPECT_EQ(0, pause_count);

  // Playing again and calling Pause(kPlaybackPaused) should immediately pause
  // the underlying sink.
  mixer_input_->Play();
  mixer_input_->Pause(media::AudioRendererSink::PauseReason::kPlaybackPaused);
  EXPECT_EQ(1, pause_count);

  mixer_input_->Stop();
  EXPECT_EQ(1, pause_count);
}

}  // namespace blink

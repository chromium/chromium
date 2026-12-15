// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/audio/cras/audio_manager_cras.h"

#include <atomic>
#include <memory>
#include <optional>

#include "base/command_line.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "media/audio/audio_device_description.h"
#include "media/audio/audio_io.h"
#include "media/audio/cras/cras_util.h"
#include "media/audio/fake_audio_log_factory.h"
#include "media/audio/test_audio_thread.h"
#include "media/base/audio_parameters.h"
#include "media/base/channel_layout.h"
#include "media/base/limits.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using testing::StrictMock;

namespace media {

namespace {

class MockCrasUtil : public CrasUtil {
 public:
  MOCK_METHOD(std::optional<std::vector<CrasDevice>>,
              CrasGetAudioDevices,
              (DeviceType type),
              (override));
  MOCK_METHOD(int, CrasGetAecSupported, (), (override));
  MOCK_METHOD(int, CrasGetAecGroupId, (), (override));
  MOCK_METHOD(int, CrasGetDefaultOutputBufferSize, (), (override));
  MOCK_METHOD(int, CrasGetNsSupported, (), (override));
  MOCK_METHOD(int, CrasGetAgcSupported, (), (override));
};

class AudioManagerCrasUnderTest : public AudioManagerCras {
 public:
  AudioManagerCrasUnderTest()
      : AudioManagerCras(std::make_unique<TestAudioThread>(),
                         &fake_audio_log_factory_) {}
  ~AudioManagerCrasUnderTest() override = default;
  void SetCrasUtil(std::unique_ptr<CrasUtil> util) {
    cras_util_ = std::move(util);
  }
  using AudioManagerCras::GetPreferredOutputStreamParameters;

 private:
  FakeAudioLogFactory fake_audio_log_factory_;
};

class AudioManagerCrasTest : public testing::Test {
 protected:
  AudioManagerCrasTest() {
    audio_manager_.reset(new StrictMock<AudioManagerCrasUnderTest>());
    base::RunLoop().RunUntilIdle();
  }
  ~AudioManagerCrasTest() override { audio_manager_->Shutdown(); }

  base::test::SingleThreadTaskEnvironment task_environment_;
  std::unique_ptr<StrictMock<AudioManagerCrasUnderTest>> audio_manager_ =
      nullptr;
};

TEST_F(AudioManagerCrasTest, HasAudioInputDevices) {
  std::unique_ptr<MockCrasUtil> util = std::make_unique<MockCrasUtil>();
  std::vector<CrasDevice> devices;
  CrasDevice dev;
  dev.type = DeviceType::kInput;
  devices.emplace_back(dev);
  EXPECT_CALL(*util, CrasGetAudioDevices(DeviceType::kInput))
      .WillOnce(testing::Return(devices));
  audio_manager_->SetCrasUtil(std::move(util));
  auto ret = audio_manager_->HasAudioInputDevices();
  EXPECT_EQ(ret, true);
}

TEST_F(AudioManagerCrasTest, CheckDefaultNoDevice) {
  std::unique_ptr<MockCrasUtil> util = std::make_unique<MockCrasUtil>();
  std::vector<CrasDevice> devices;
  AudioDeviceNames device_names;
  EXPECT_CALL(*util, CrasGetAudioDevices(DeviceType::kInput))
      .WillOnce(testing::Return(devices));
  EXPECT_CALL(*util, CrasGetAudioDevices(DeviceType::kOutput))
      .WillOnce(testing::Return(devices));
  audio_manager_->SetCrasUtil(std::move(util));
  audio_manager_->GetAudioInputDeviceNames(&device_names);
  EXPECT_EQ(device_names.empty(), true);
  audio_manager_->GetAudioOutputDeviceNames(&device_names);
  EXPECT_EQ(device_names.empty(), true);
}

TEST_F(AudioManagerCrasTest, CheckDefaultDevice) {
  std::unique_ptr<MockCrasUtil> util = std::make_unique<MockCrasUtil>();
  std::vector<CrasDevice> devices;
  AudioDeviceNames device_names;
  CrasDevice dev;
  dev.type = DeviceType::kInput;
  devices.emplace_back(dev);
  EXPECT_CALL(*util, CrasGetAudioDevices(DeviceType::kInput))
      .WillOnce(testing::Return(devices));
  audio_manager_->SetCrasUtil(std::move(util));
  audio_manager_->GetAudioInputDeviceNames(&device_names);
  EXPECT_EQ(device_names.size(), 2u);
}

TEST_F(AudioManagerCrasTest, MaxChannel) {
  std::unique_ptr<MockCrasUtil> util = std::make_unique<MockCrasUtil>();
  std::vector<CrasDevice> devices;
  CrasDevice dev;
  dev.type = DeviceType::kOutput;
  dev.id = 123;
  dev.max_supported_channels = 6;
  devices.emplace_back(dev);
  EXPECT_CALL(*util, CrasGetDefaultOutputBufferSize());
  EXPECT_CALL(*util, CrasGetAudioDevices(DeviceType::kOutput))
      .WillRepeatedly(testing::Return(devices));
  audio_manager_->SetCrasUtil(std::move(util));
  auto params = audio_manager_->GetPreferredOutputStreamParameters(
      "123", AudioParameters());
  EXPECT_EQ(params.channels(), 6);
}

TEST_F(AudioManagerCrasTest, UnsupportedMaxChannelsDefaultsToStereo) {
  std::unique_ptr<MockCrasUtil> util = std::make_unique<MockCrasUtil>();
  std::vector<CrasDevice> devices;
  CrasDevice dev;
  dev.type = DeviceType::kOutput;
  dev.id = 123;
  dev.max_supported_channels = 100;
  devices.emplace_back(dev);
  EXPECT_CALL(*util, CrasGetDefaultOutputBufferSize());
  EXPECT_CALL(*util, CrasGetAudioDevices(DeviceType::kOutput))
      .WillRepeatedly(testing::Return(devices));
  audio_manager_->SetCrasUtil(std::move(util));
  auto params = audio_manager_->GetPreferredOutputStreamParameters(
      "123", AudioParameters());
  EXPECT_EQ(params.channel_layout(), ChannelLayout::CHANNEL_LAYOUT_STEREO);
}

const CrasDevice kInternalSpeaker(DeviceType::kOutput,
                                  0,
                                  0,
                                  2,
                                  true,
                                  false,
                                  "INTERNAL_SPEAKER",
                                  "Internal Speaker",
                                  "Fake Soundcard");

const CrasDevice kInternalMic(DeviceType::kInput,
                              1,
                              1,
                              2,
                              true,
                              false,
                              "INTERNAL_MIC",
                              "Internal Mic",
                              "Fake Soundcard");

const CrasDevice kHeadphone(DeviceType::kOutput,
                            2,
                            2,
                            2,
                            true,
                            false,
                            "HEADPHONE",
                            "Headphone",
                            "Fake Soundcard");

const CrasDevice kExternalMic(DeviceType::kInput,
                              3,
                              3,
                              2,
                              true,
                              false,
                              "MIC",
                              "Mic",
                              "Fake Soundcard");

const CrasDevice
    kUSB(DeviceType::kOutput, 4, 4, 2, true, false, "USB", "USB", "Fake USB");

const CrasDevice kUSB_6CH(DeviceType::kOutput,
                          5,
                          5,
                          6,
                          true,
                          false,
                          "USB",
                          "USB 6ch",
                          "Fake USB 6ch");

const CrasDevice kHDMI(DeviceType::kOutput,
                       6,
                       6,
                       8,
                       true,
                       false,
                       "HDMI",
                       "HDMI",
                       "Fake HDMI");
void CheckDeviceNames(const AudioDeviceNames& device_names,
                      const std::map<uint64_t, std::string>& expectation) {
  EXPECT_EQ(device_names.empty(), expectation.empty());
  if (device_names.empty()) {
    return;
  }

  AudioDeviceNames::const_iterator it = device_names.begin();

  // The first device in the list should always be the default device.
  EXPECT_TRUE(AudioDeviceDescription::IsDefaultDevice(it->unique_id));
  it++;

  while (it != device_names.end()) {
    uint64_t key;
    EXPECT_TRUE(base::StringToUint64(it->unique_id, &key));
    EXPECT_TRUE(expectation.find(key) != expectation.end());
    EXPECT_EQ(expectation.find(key)->second, it->device_name);
    it++;
  }
}

TEST_F(AudioManagerCrasTest, EnumerateInputDevices) {
  std::unique_ptr<MockCrasUtil> util = std::make_unique<MockCrasUtil>();
  std::vector<CrasDevice> devices;
  std::map<uint64_t, std::string> expectation;
  devices.emplace_back(kInternalMic);
  devices.emplace_back(kExternalMic);
  expectation[kInternalMic.id] = kInternalMic.name;
  expectation[kExternalMic.id] = kExternalMic.name;

  EXPECT_CALL(*util, CrasGetAudioDevices(DeviceType::kInput))
      .WillRepeatedly(testing::Return(devices));
  audio_manager_->SetCrasUtil(std::move(util));

  AudioDeviceNames device_names;
  audio_manager_->GetAudioInputDeviceNames(&device_names);
  CheckDeviceNames(device_names, expectation);
}

TEST_F(AudioManagerCrasTest, EnumerateOutputDevices) {
  std::unique_ptr<MockCrasUtil> util = std::make_unique<MockCrasUtil>();
  std::vector<CrasDevice> devices;
  std::map<uint64_t, std::string> expectation;
  devices.emplace_back(kInternalSpeaker);
  devices.emplace_back(kHeadphone);
  expectation[kInternalSpeaker.id] = kInternalSpeaker.name;
  expectation[kHeadphone.id] = kHeadphone.name;

  EXPECT_CALL(*util, CrasGetAudioDevices(DeviceType::kOutput))
      .WillRepeatedly(testing::Return(devices));
  audio_manager_->SetCrasUtil(std::move(util));

  AudioDeviceNames device_names;
  audio_manager_->GetAudioOutputDeviceNames(&device_names);
  CheckDeviceNames(device_names, expectation);
}

AudioParameters GetPreferredOutputStreamParameters(
    ChannelLayoutConfig channel_layout_config,
    int32_t user_buffer_size = 0) {
  // Generated AudioParameters should follow the same rule as in
  // AudioManagerCras::GetPreferredOutputStreamParameters().
  int sample_rate = 48000;  // kDefaultSampleRate
  int32_t buffer_size = user_buffer_size;
  if (buffer_size == 0) {  // Not user-provided.
    buffer_size = 512;     // kDefaultOutputBufferSize
  }
  return AudioParameters(
      AudioParameters::AUDIO_PCM_LOW_LATENCY, channel_layout_config,
      sample_rate, buffer_size,
      AudioParameters::HardwareCapabilities(limits::kMinAudioBufferSize,
                                            limits::kMaxAudioBufferSize));
}

TEST_F(AudioManagerCrasTest, CheckOutputStreamParameters) {
  std::unique_ptr<MockCrasUtil> util = std::make_unique<MockCrasUtil>();
  std::vector<CrasDevice> devices;
  devices.emplace_back(kInternalSpeaker);
  devices.emplace_back(kUSB_6CH);
  devices.emplace_back(kHDMI);

  EXPECT_CALL(*util, CrasGetAudioDevices(DeviceType::kOutput))
      .WillRepeatedly(testing::Return(devices));
  EXPECT_CALL(*util, CrasGetDefaultOutputBufferSize())
      .WillRepeatedly(testing::Return(512));
  audio_manager_->SetCrasUtil(std::move(util));

  AudioParameters params, golden_params;

  // channel_layout:
  //   kInternalSpeaker (2-channel): CHANNEL_LAYOUT_STEREO
  //   kUSB_6CH (6-channel): CHANNEL_LAYOUT_5_1
  //   HDMI (8-channel): CHANNEL_LAYOUT_7_1
  params = audio_manager_->GetPreferredOutputStreamParameters(
      base::NumberToString(kInternalSpeaker.id), AudioParameters());
  golden_params =
      GetPreferredOutputStreamParameters(ChannelLayoutConfig::Stereo());
  EXPECT_TRUE(params.Equals(golden_params));
  params = audio_manager_->GetPreferredOutputStreamParameters(
      base::NumberToString(kUSB_6CH.id), AudioParameters());
  golden_params = GetPreferredOutputStreamParameters(
      ChannelLayoutConfig::FromLayout<ChannelLayout::CHANNEL_LAYOUT_5_1>());
  EXPECT_TRUE(params.Equals(golden_params));
  params = audio_manager_->GetPreferredOutputStreamParameters(
      base::NumberToString(kHDMI.id), AudioParameters());
  golden_params = GetPreferredOutputStreamParameters(
      ChannelLayoutConfig::FromLayout<ChannelLayout::CHANNEL_LAYOUT_7_1>());
  EXPECT_TRUE(params.Equals(golden_params));

  // Set user-provided audio buffer size by command line, then check the buffer
  // size in stream parameters is equal to the user-provided one.
  int argc = 2;
  char const* argv0 = "dummy";
  char const* argv1 = "--audio-buffer-size=2048";
  const char* argv[] = {argv0, argv1, 0};
  base::CommandLine::Reset();
  EXPECT_TRUE(base::CommandLine::Init(argc, argv));
  params = audio_manager_->GetPreferredOutputStreamParameters(
      base::NumberToString(kInternalSpeaker.id), AudioParameters());
  golden_params =
      GetPreferredOutputStreamParameters(ChannelLayoutConfig::Stereo(), 2048);
  EXPECT_TRUE(params.Equals(golden_params));
  params = audio_manager_->GetPreferredOutputStreamParameters(
      base::NumberToString(kUSB_6CH.id), AudioParameters());
  golden_params = GetPreferredOutputStreamParameters(
      ChannelLayoutConfig::FromLayout<ChannelLayout::CHANNEL_LAYOUT_5_1>(),
      2048);
  EXPECT_TRUE(params.Equals(golden_params));
  params = audio_manager_->GetPreferredOutputStreamParameters(
      base::NumberToString(kHDMI.id), AudioParameters());
  golden_params = GetPreferredOutputStreamParameters(
      ChannelLayoutConfig::FromLayout<ChannelLayout::CHANNEL_LAYOUT_7_1>(),
      2048);
  EXPECT_TRUE(params.Equals(golden_params));
}

TEST_F(AudioManagerCrasTest, LookupDefaultInputDeviceWithProperGroupId) {
  std::unique_ptr<MockCrasUtil> util = std::make_unique<MockCrasUtil>();
  std::vector<CrasDevice> devices;
  devices.emplace_back(kInternalMic);
  devices.emplace_back(kExternalMic);
  devices[1].active = true;

  EXPECT_CALL(*util, CrasGetAudioDevices(DeviceType::kInput))
      .WillRepeatedly(testing::Return(devices));
  audio_manager_->SetCrasUtil(std::move(util));

  auto default_group_id = audio_manager_->GetGroupIDInput(
      audio_manager_->GetDefaultInputDeviceID());
  auto expected_group_id =
      audio_manager_->GetGroupIDInput(base::NumberToString(kExternalMic.id));
  EXPECT_EQ(default_group_id, expected_group_id);
}

TEST_F(AudioManagerCrasTest, LookupDefaultOutputDeviceWithProperGroupId) {
  std::unique_ptr<MockCrasUtil> util = std::make_unique<MockCrasUtil>();
  std::vector<CrasDevice> devices;
  devices.emplace_back(kInternalSpeaker);
  devices.emplace_back(kHeadphone);
  devices[1].active = true;

  EXPECT_CALL(*util, CrasGetAudioDevices(DeviceType::kOutput))
      .WillRepeatedly(testing::Return(devices));
  audio_manager_->SetCrasUtil(std::move(util));

  auto default_group_id = audio_manager_->GetGroupIDOutput(
      audio_manager_->GetDefaultOutputDeviceID());
  auto expected_group_id =
      audio_manager_->GetGroupIDOutput(base::NumberToString(kHeadphone.id));
  EXPECT_EQ(default_group_id, expected_group_id);
}

constexpr int kAecTestGroupId = 9;
constexpr int kNoAecFlaggedGroupId = 0;

bool AecActive(const AudioParameters& params) {
  return params.effects() & AudioParameters::ECHO_CANCELLER;
}

bool NsActive(const AudioParameters& params) {
  return params.effects() & AudioParameters::NOISE_SUPPRESSION;
}

bool AgcActive(const AudioParameters& params) {
  return params.effects() & AudioParameters::AUTOMATIC_GAIN_CONTROL;
}

bool DspAecAllowed(const AudioParameters& params) {
  return params.effects() & AudioParameters::ALLOW_DSP_ECHO_CANCELLER &&
         params.effects() & AudioParameters::ECHO_CANCELLER;
}

bool DspNsAllowed(const AudioParameters& params) {
  return params.effects() & AudioParameters::ALLOW_DSP_NOISE_SUPPRESSION &&
         params.effects() & AudioParameters::NOISE_SUPPRESSION;
}

bool DspAgcAllowed(const AudioParameters& params) {
  return params.effects() & AudioParameters::ALLOW_DSP_AUTOMATIC_GAIN_CONTROL &&
         params.effects() & AudioParameters::AUTOMATIC_GAIN_CONTROL;
}

class AudioManagerCrasTestAEC
    : public AudioManagerCrasTest,
      public ::testing::WithParamInterface<std::tuple<bool, bool, bool, bool>> {
 protected:
  void SetUp() override {
    std::unique_ptr<MockCrasUtil> util = std::make_unique<MockCrasUtil>();
    auto aec_supported = std::get<0>(GetParam());
    auto aec_group = std::get<1>(GetParam());
    auto ns_supported = std::get<2>(GetParam());
    auto agc_supported = std::get<3>(GetParam());

    EXPECT_CALL(*util, CrasGetAecSupported())
        .WillOnce(testing::Return(aec_supported));
    EXPECT_CALL(*util, CrasGetAecGroupId())
        .WillOnce(testing::Return(aec_group));
    if (!aec_supported) {
      EXPECT_CALL(*util, CrasGetNsSupported())
          .WillOnce(testing::Return(ns_supported));
      EXPECT_CALL(*util, CrasGetAgcSupported())
          .WillOnce(testing::Return(agc_supported));
    }

    audio_manager_->SetCrasUtil(std::move(util));
  }
};

INSTANTIATE_TEST_SUITE_P(
    AllInputParameters,
    AudioManagerCrasTestAEC,
    ::testing::Combine(::testing::Values(false, true),
                       ::testing::Values(kNoAecFlaggedGroupId, kAecTestGroupId),
                       ::testing::Values(false, true),
                       ::testing::Values(false, true)));

TEST_P(AudioManagerCrasTestAEC, DefaultBehavior) {
  AudioParameters params = audio_manager_->GetInputStreamParameters("");
  EXPECT_TRUE(AecActive(params));
  EXPECT_EQ(params.channel_layout(), ChannelLayout::CHANNEL_LAYOUT_STEREO);
  EXPECT_EQ(params.channels(), 2);
  auto aec_supported = std::get<0>(GetParam());
  auto ns_supported = std::get<2>(GetParam());
  auto agc_supported = std::get<3>(GetParam());

  // The current implementation is such that noise suppression and gain
  // control are not applied in CRAS if a tuned AEC is used.
  EXPECT_EQ(NsActive(params), ns_supported && (!aec_supported));
  EXPECT_EQ(AgcActive(params), agc_supported && (!aec_supported));
}

class AudioManagerCrasTestDSP : public AudioManagerCrasTest {
 protected:
  void SetUp() override {
    std::unique_ptr<MockCrasUtil> util = std::make_unique<MockCrasUtil>();

    EXPECT_CALL(*util, CrasGetAecSupported()).WillOnce(testing::Return(false));
    EXPECT_CALL(*util, CrasGetAecGroupId()).WillOnce(testing::Return(0));
    EXPECT_CALL(*util, CrasGetNsSupported()).WillOnce(testing::Return(false));
    EXPECT_CALL(*util, CrasGetAgcSupported()).WillOnce(testing::Return(false));

    audio_manager_->SetCrasUtil(std::move(util));
  }
};

TEST_F(AudioManagerCrasTestDSP, BehaviorWithoutAnyEnforcedEffects) {
  AudioParameters params = audio_manager_->GetInputStreamParameters("");

  EXPECT_TRUE(DspAecAllowed(params));
  EXPECT_FALSE(DspNsAllowed(params));
  EXPECT_FALSE(DspAgcAllowed(params));
}

TEST(AudioManagerCrasShutdownTest, ShutdownSkipsCrasConnections) {
  class UnblockingAudioThread : public AudioThread {
   public:
    explicit UnblockingAudioThread(base::WaitableEvent* unblock_event)
        : unblock_event_(unblock_event) {}
    void Stop() override {
      unblock_event_->Signal();
      inner_.Stop();
    }
    bool IsHung() const override { return inner_.IsHung(); }
    base::SingleThreadTaskRunner* GetTaskRunner() override {
      return inner_.GetTaskRunner();
    }
    base::SingleThreadTaskRunner* GetWorkerTaskRunner() override {
      return inner_.GetWorkerTaskRunner();
    }

   private:
    TestAudioThread inner_{/*use_real_thread=*/true};
    raw_ptr<base::WaitableEvent> unblock_event_;
  };

  base::test::SingleThreadTaskEnvironment task_environment;
  base::HistogramTester histogram_tester;
  FakeAudioLogFactory fake_audio_log_factory;
  base::WaitableEvent task_started(
      base::WaitableEvent::ResetPolicy::MANUAL,
      base::WaitableEvent::InitialState::NOT_SIGNALED);
  base::WaitableEvent unblock_audio_thread(
      base::WaitableEvent::ResetPolicy::MANUAL,
      base::WaitableEvent::InitialState::NOT_SIGNALED);

  auto manager = std::make_unique<AudioManagerCras>(
      std::make_unique<UnblockingAudioThread>(&unblock_audio_thread),
      &fake_audio_log_factory);

  EXPECT_FALSE(manager->IsShuttingDown());

  std::atomic<bool> task_ran{false};

  manager->GetTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WaitableEvent* started, base::WaitableEvent* unblock) {
            started->Signal();
            unblock->Wait();
          },
          &task_started, &unblock_audio_thread));

  manager->GetTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](AudioManagerCras* mgr, std::atomic<bool>* ran) {
            EXPECT_TRUE(mgr->IsShuttingDown());

            AudioDeviceNames device_names;
            EXPECT_FALSE(mgr->GetAudioOutputDeviceNames(&device_names));
            EXPECT_TRUE(device_names.empty());

            AudioParameters params(AudioParameters::AUDIO_PCM_LOW_LATENCY,
                                   ChannelLayoutConfig::Stereo(), 48000, 512);
            AudioOutputStream* out_stream = mgr->MakeAudioOutputStream(
                params, AudioDeviceDescription::kDefaultDeviceId,
                AudioManager::LogCallback());
            ASSERT_NE(out_stream, nullptr);
            EXPECT_FALSE(out_stream->Open());
            out_stream->Close();

            AudioInputStream* in_stream = mgr->MakeAudioInputStream(
                params, AudioDeviceDescription::kDefaultDeviceId,
                AudioManager::LogCallback());
            ASSERT_NE(in_stream, nullptr);
            EXPECT_EQ(in_stream->Open(),
                      AudioInputStream::OpenOutcome::kFailed);
            in_stream->Close();

            ran->store(true);
          },
          base::Unretained(manager.get()), &task_ran));

  task_started.Wait();

  EXPECT_TRUE(manager->Shutdown());
  EXPECT_TRUE(manager->IsShuttingDown());
  EXPECT_TRUE(task_ran.load());
  histogram_tester.ExpectTotalCount("Media.Audio.CrasUnifiedStreamOpenSuccess",
                                    0);
  histogram_tester.ExpectTotalCount("Media.Audio.CrasInputStreamOpenSuccess",
                                    0);
}

// Verifies that CrasUtil queries fail fast with fallback values when the CRAS
// control socket does not exist yet (such as during early boot), instead of
// blocking for kCrasConnectTimeoutMs on each call.
TEST_F(AudioManagerCrasTest, FailsFastWhenSocketMissing) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  CrasUtil util(audio_manager_.get());
  util.SetCrasSocketPathForTesting(
      temp_dir.GetPath().Append("missing_cras_socket"));

  base::ElapsedTimer timer;
  EXPECT_EQ(util.CrasGetAudioDevices(DeviceType::kInput), std::nullopt);
  EXPECT_EQ(util.CrasGetAudioDevices(DeviceType::kOutput), std::nullopt);
  EXPECT_EQ(util.CrasGetAecSupported(), 0);
  EXPECT_EQ(util.CrasGetAgcSupported(), 0);
  EXPECT_EQ(util.CrasGetNsSupported(), 0);
  EXPECT_EQ(util.CrasGetVoiceIsolationSupported(), 0);
  EXPECT_EQ(util.CrasGetAecGroupId(), -1);
  EXPECT_EQ(util.CrasGetDefaultOutputBufferSize(), 0);

  // Without fast-failing, the 8 connection attempts above would block for
  // 8 * kCrasConnectTimeoutMs (8 seconds).
  EXPECT_LT(timer.Elapsed(), base::Milliseconds(kCrasConnectTimeoutMs));
}

}  // namespace

}  // namespace media

// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/media/media_devices_manager.h"

#include <memory>
#include <string>
#include <string_view>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/system/system_monitor.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "content/browser/media/media_devices_permission_checker.h"
#include "content/browser/renderer_host/media/mock_video_capture_provider.h"
#include "content/browser/renderer_host/media/video_capture_manager.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/test/test_web_contents.h"
#include "media/audio/audio_device_name.h"
#include "media/audio/audio_system_impl.h"
#include "media/audio/fake_audio_log_factory.h"
#include "media/audio/fake_audio_manager.h"
#include "media/audio/test_audio_thread.h"
#include "media/base/device_enumeration_outcome.h"
#include "media/base/video_facing.h"
#include "media/base/video_types.h"
#include "media/capture/mojom/video_capture_types.mojom.h"
#include "media/capture/video/fake_video_capture_device_factory.h"
#include "media/capture/video/video_capture_device_descriptor.h"
#include "media/capture/video/video_capture_device_enumeration_mode_util.h"
#include "media/capture/video/video_capture_system_impl.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/media/capture_handle_config.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_devices.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_WIN)
#include "media/capture/capture_switches.h"
#endif

using base::HistogramTester;
using blink::mojom::MediaDeviceType;
using media::mojom::DeviceEnumerationResult;
using media::mojom::SubCaptureTargetType;
using media::mojom::VideoCaptureDeviceEnumerationMode;
using ::testing::_;
using ::testing::AtLeast;
using ::testing::Invoke;
using ::testing::NiceMock;
using ::testing::SaveArg;

namespace content {

namespace {

constexpr std::string_view kDevicesWithCapabilitiesSuffix =
    ".DevicesWithCapabilities";
constexpr std::string_view kDevicesOnlySuffix = ".DevicesOnly";

std::string_view GetDefaultVideoEnumerationModeSuffix() {
  return media::GetDefaultVideoEnumerationMode() ==
                 VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities
             ? kDevicesWithCapabilitiesSuffix
             : kDevicesOnlySuffix;
}

const int kRenderProcessId = 1;
const int kRenderFrameId = 3;
const GlobalRenderFrameHostId kRenderFrameHostId{kRenderProcessId,
                                                 kRenderFrameId};

// Number of client enumerations to simulate on each test run.
// This allows testing that a single call to low-level enumeration functions
// is performed when cache is enabled, regardless of the number of client calls.
const int kNumCalls = 3;

const size_t kNumAudioInputDevices = 2;

const auto kIgnoreLogMessageCB = base::DoNothing();

std::string salt = "fake_media_device_salt";
void GetSaltAndOrigin(GlobalRenderFrameHostId,
                      MediaDeviceSaltAndOriginCallback callback) {
  std::move(callback).Run(MediaDeviceSaltAndOrigin(
      salt, url::Origin::Create(GURL("https://test.com")), "fake_group_id_salt",
      /*has_focus=*/true, /*is_background=*/false));
}

std::string GetAudioDeviceName(size_t suffix) {
  return "fake_device_name_" + base::NumberToString(suffix);
}

std::string GetAudioDeviceId(size_t suffix) {
  return "fake_device_id_" + base::NumberToString(suffix);
}

std::string GetVideoDeviceName(size_t suffix) {
  return "fake_device_" + base::NumberToString(suffix);
}

std::string GetVideoDeviceId(size_t suffix) {
  return "/dev/video" + base::NumberToString(suffix);
}

// This class mocks the audio manager and overrides some methods to ensure that
// we can run simulate device changes.
class MockAudioManager : public media::FakeAudioManager {
 public:
  MockAudioManager()
      : FakeAudioManager(std::make_unique<media::TestAudioThread>(),
                         &fake_audio_log_factory_) {}

  MockAudioManager(const MockAudioManager&) = delete;
  MockAudioManager& operator=(const MockAudioManager&) = delete;

  ~MockAudioManager() override {}

  MOCK_METHOD1(MockGetAudioInputDeviceNames, void(media::AudioDeviceNames*));
  MOCK_METHOD1(MockGetAudioOutputDeviceNames, void(media::AudioDeviceNames*));

  std::string GetDefaultInputDeviceID() override { return default_device_id_; }

  std::string GetCommunicationsInputDeviceID() override {
    return communications_device_id_;
  }

  bool GetAudioInputDeviceNames(
      media::AudioDeviceNames* device_names) override {
    DCHECK(device_names->empty());
    if (default_device_id_ != std::string()) {
      device_names->push_back(media::AudioDeviceName(
          media::AudioDeviceDescription::kDefaultDeviceId,
          media::AudioDeviceDescription::kDefaultDeviceId));
    }
    if (communications_device_id_ != std::string()) {
      device_names->push_back(media::AudioDeviceName(
          std::string(),
          media::AudioDeviceDescription::kCommunicationsDeviceId));
    }

    size_t num_devices_to_create = num_input_devices_;
    size_t start_id_trailer = 0;
    while (num_devices_to_create > 0) {
      size_t trailer = start_id_trailer++;
      std::string id("fake_device_id_" + base::NumberToString(trailer));
      if (removed_input_audio_device_ids_.contains(id))
        continue;

      device_names->push_back(media::AudioDeviceName(
          std::string("fake_device_name_") + base::NumberToString(trailer),
          id));
      --num_devices_to_create;
    }
    MockGetAudioInputDeviceNames(device_names);
    if (bogus_invalidation_closure_) {
      bogus_invalidation_closure_.Run();
    }

    return true;
  }

  bool GetAudioOutputDeviceNames(
      media::AudioDeviceNames* device_names) override {
    DCHECK(device_names->empty());
    for (size_t i = 0; i < num_output_devices_; i++) {
      device_names->push_back(media::AudioDeviceName(
          std::string("fake_device_name_") + base::NumberToString(i),
          std::string("fake_device_id_") + base::NumberToString(i)));
    }
    MockGetAudioOutputDeviceNames(device_names);

    return true;
  }

  media::AudioParameters GetOutputStreamParameters(
      const std::string& device_id) override {
    return media::AudioParameters(media::AudioParameters::AUDIO_PCM_LOW_LATENCY,
                                  media::ChannelLayoutConfig::Stereo(), 48000,
                                  128);
  }

  void RemoveInputAudioDeviceById(const std::string& device_id) {
    --num_input_devices_;
    removed_input_audio_device_ids_.insert(device_id);
    if (device_id == default_device_id_)
      default_device_id_ = std::string();
    if (device_id == communications_device_id_)
      communications_device_id_ = std::string();
  }

  void SetNumAudioOutputDevices(size_t num_devices) {
    num_output_devices_ = num_devices;
  }

  void SetNumAudioInputDevices(size_t num_devices) {
    num_input_devices_ = num_devices;
  }

  void SetDefaultDeviceToId(const std::string& device_id) {
    default_device_id_ = device_id;
  }

  void SetCommunicationsDeviceToId(const std::string& device_id) {
    communications_device_id_ = device_id;
  }

  void SetBogusInvalidationClosure(base::RepeatingClosure closure) {
    bogus_invalidation_closure_ = std::move(closure);
  }

 private:
  media::FakeAudioLogFactory fake_audio_log_factory_;
  size_t num_output_devices_ = 2;
  size_t num_input_devices_ = kNumAudioInputDevices;
  std::string default_device_id_;
  std::string communications_device_id_;
  std::set<std::string> removed_input_audio_device_ids_;
  base::RepeatingClosure bogus_invalidation_closure_;
};

// This class mocks the video capture device factory and overrides some methods
// to ensure that we can simulate device changes.
class MockVideoCaptureDeviceFactory
    : public media::FakeVideoCaptureDeviceFactory {
 public:
  MockVideoCaptureDeviceFactory() = default;
  ~MockVideoCaptureDeviceFactory() override = default;

  MOCK_METHOD0(MockGetDevicesInfo, void());
  void GetDevicesInfo(GetDevicesInfoCallback callback) override {
    media::FakeVideoCaptureDeviceFactory::GetDevicesInfo(std::move(callback));
    MockGetDevicesInfo();
  }
};

class MockMediaDevicesListener : public blink::mojom::MediaDevicesListener {
 public:
  MockMediaDevicesListener() = default;

  MOCK_METHOD3(OnDevicesChanged,
               void(MediaDeviceType,
                    const blink::WebMediaDeviceInfoArray&,
                    bool));

  mojo::PendingRemote<blink::mojom::MediaDevicesListener>
  CreateInterfacePtrAndBind() {
    mojo::PendingRemote<blink::mojom::MediaDevicesListener> listener;
    receivers_.Add(this, listener.InitWithNewPipeAndPassReceiver());
    return listener;
  }

  void FlushForTesting() { receivers_.FlushForTesting(); }

 private:
  mojo::ReceiverSet<blink::mojom::MediaDevicesListener> receivers_;
};

class MockMediaDevicesManagerClient {
 public:
  MOCK_METHOD2(StopRemovedInputDevice,
               void(MediaDeviceType type,
                    const blink::WebMediaDeviceInfo& media_device_info));
  MOCK_METHOD2(InputDevicesChangedUI,
               void(MediaDeviceType stream_type,
                    const blink::WebMediaDeviceInfoArray& devices));
  MOCK_METHOD2(UpdateMediaCaptureDevicesCache,
               void(MediaDeviceType device_type,
                    const blink::WebMediaDeviceInfoArray& devices));
};

void VerifyDeviceAndGroupID(
    const std::vector<blink::WebMediaDeviceInfoArray>& array) {
  for (const auto& device_infos : array) {
    for (const auto& device_info : device_infos) {
      EXPECT_FALSE(device_info.device_id.empty());
      EXPECT_FALSE(device_info.group_id.empty());
    }
  }
}

class MockMediaDevicesDispatcherHost
    : public blink::mojom::MediaDevicesDispatcherHost {
  MOCK_METHOD(void,
              EnumerateDevices,
              (bool request_audio_input,
               bool request_video_input,
               bool request_audio_output,
               bool request_video_input_capabilities,
               bool request_audio_input_capabilities,
               EnumerateDevicesCallback callback));
  MOCK_METHOD(void,
              GetVideoInputCapabilities,
              (GetVideoInputCapabilitiesCallback callback));
  MOCK_METHOD(void,
              GetAllVideoInputDeviceFormats,
              (const std::string& device_id,
               GetAllVideoInputDeviceFormatsCallback callback));
  MOCK_METHOD(void,
              GetAvailableVideoInputDeviceFormats,
              (const std::string& device_id,
               GetAvailableVideoInputDeviceFormatsCallback callback));
  MOCK_METHOD(void,
              GetAudioInputCapabilities,
              (GetAudioInputCapabilitiesCallback callback));
  MOCK_METHOD(void,
              SelectAudioOutput,
              (const std::string& device_id,
               SelectAudioOutputCallback callback));
  MOCK_METHOD(
      void,
      AddMediaDevicesListener,
      (bool subscribe_audio_input,
       bool subscribe_video_input,
       bool subscribe_audio_output,
       mojo::PendingRemote<blink::mojom::MediaDevicesListener> listener));
  MOCK_METHOD(void,
              SetCaptureHandleConfig,
              (::blink::mojom::CaptureHandleConfigPtr config));
  MOCK_METHOD(void,
              SetPreferredSinkId,
              (const std::string& sink_id,
               SetPreferredSinkIdCallback callback));
  MOCK_METHOD(void, CloseFocusWindowOfOpportunity, (const std::string& label));
  MOCK_METHOD(void,
              ProduceSubCaptureTargetId,
              (SubCaptureTargetType type,
               ProduceSubCaptureTargetIdCallback callback));
};

class MockBrowserClient : public ContentBrowserClient {
 public:
  MOCK_METHOD(void,
              PreferenceRankAudioDeviceInfos,
              (BrowserContext * browser_context,
               blink::WebMediaDeviceInfoArray& infos),
              (override));
  MOCK_METHOD(void,
              PreferenceRankVideoDeviceInfos,
              (BrowserContext * browser_context,
               blink::WebMediaDeviceInfoArray& infos),
              (override));
};

}  // namespace

class MediaDevicesManagerTest : public ::testing::Test {
 public:
  MediaDevicesManagerTest() = default;

  MediaDevicesManagerTest(const MediaDevicesManagerTest&) = delete;
  MediaDevicesManagerTest& operator=(const MediaDevicesManagerTest&) = delete;

  ~MediaDevicesManagerTest() override { audio_manager_->Shutdown(); }

  MOCK_METHOD1(MockCallback, void(const MediaDeviceEnumeration&));

  void TrackRemovedDevice(MediaDeviceType type,
                          const blink::WebMediaDeviceInfo& media_device_info) {
    removed_device_ids_.insert(media_device_info.device_id);
  }

  void RunEnumerateDevices() {
    MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
    devices_to_enumerate[static_cast<size_t>(
        MediaDeviceType::kMediaAudioInput)] = true;

    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
  }

  void EnumerateCallback(base::RunLoop* run_loop,
                         const MediaDeviceEnumeration& result) {
    for (int i = 0; i < static_cast<int>(MediaDeviceType::kNumMediaDeviceTypes);
         ++i) {
      for (const auto& device_info : result[i]) {
        EXPECT_FALSE(device_info.device_id.empty());
        EXPECT_FALSE(device_info.group_id.empty());
      }
    }
    MockCallback(result);
    run_loop->Quit();
  }

  void EnumerateWithCapabilitiesCallback(
      const std::vector<media::FakeVideoCaptureDeviceSettings>&
          expected_video_capture_device_settings,
      base::RunLoop* run_loop,
      const std::vector<blink::WebMediaDeviceInfoArray>& devices,
      std::vector<VideoInputDeviceCapabilitiesPtr> video_capabilities,
      std::vector<AudioInputDeviceCapabilitiesPtr> audio_capabilities) {
    EXPECT_EQ(video_capabilities.size(),
              expected_video_capture_device_settings.size());
    for (size_t i = 0; i < video_capabilities.size(); ++i) {
      EXPECT_EQ(
          video_capabilities[i]->formats.size(),
          expected_video_capture_device_settings[i].supported_formats.size());
      for (size_t j = 0; j < video_capabilities[i]->formats.size(); ++j) {
        EXPECT_EQ(
            video_capabilities[i]->formats[j],
            expected_video_capture_device_settings[i].supported_formats[j]);
      }
      EXPECT_EQ(
          video_capabilities[i]->availability.has_value(),
          expected_video_capture_device_settings[i].availability.has_value());
      if (video_capabilities[i]->availability.has_value()) {
        EXPECT_EQ(static_cast<media::CameraAvailability>(
                      *video_capabilities[i]->availability),
                  *expected_video_capture_device_settings[i].availability);
      }
    }
    EXPECT_EQ(audio_capabilities.size(), kNumAudioInputDevices);
    for (size_t i = 0; i < audio_capabilities.size(); ++i) {
      EXPECT_TRUE(audio_capabilities[i]->parameters.IsValid());
      EXPECT_EQ(audio_capabilities[i]->parameters.channel_layout(),
                media::CHANNEL_LAYOUT_STEREO);
      EXPECT_EQ(audio_capabilities[i]->parameters.sample_rate(),
                media::AudioParameters::kAudioCDSampleRate);
      EXPECT_EQ(audio_capabilities[i]->parameters.frames_per_buffer(),
                media::AudioParameters::kAudioCDSampleRate / 100);
    }
    run_loop->Quit();
  }

 protected:
  struct VideoEnumerationCounts {
    int success_with_devices = 0;
    int success_without_devices = 0;
    int failures = 0;
  };

  void SetUp() override {
    SetBrowserClientForTesting(&browser_client_);
    audio_manager_ = std::make_unique<MockAudioManager>();
    audio_system_ =
        std::make_unique<media::AudioSystemImpl>(audio_manager_.get());
    auto video_capture_device_factory =
        std::make_unique<MockVideoCaptureDeviceFactory>();
    video_capture_device_factory_ = video_capture_device_factory.get();
    video_capture_system_ = std::make_unique<media::VideoCaptureSystemImpl>(
        std::move(video_capture_device_factory));

    auto mock_video_capture_provider =
        std::make_unique<NiceMock<MockVideoCaptureProvider>>();
    mock_video_capture_provider_ = mock_video_capture_provider.get();
    // By default, forward calls to the real video_capture_system.
    ON_CALL(*mock_video_capture_provider_, DoGetDeviceInfosAsync(_, _))
        .WillByDefault(
            [&](VideoCaptureDeviceEnumerationMode enumeration_mode,
                VideoCaptureProvider::GetDeviceInfosCallback result_callback) {
              video_capture_system_->GetDeviceInfosAsync(
                  enumeration_mode,
                  base::BindOnce(
                      std::move(result_callback),
                      media::mojom::DeviceEnumerationResult::kSuccess));
            });

    video_capture_manager_ = new VideoCaptureManager(
        std::move(mock_video_capture_provider), kIgnoreLogMessageCB);
    media_devices_manager_ = std::make_unique<MediaDevicesManager>(
        audio_system_.get(), video_capture_manager_,
        base::BindRepeating(
            &MockMediaDevicesManagerClient::StopRemovedInputDevice,
            base::Unretained(&media_devices_manager_client_)),
        base::BindRepeating(
            &MockMediaDevicesManagerClient::InputDevicesChangedUI,
            base::Unretained(&media_devices_manager_client_)),
        base::BindRepeating(
            &MockMediaDevicesManagerClient::UpdateMediaCaptureDevicesCache,
            base::Unretained(&media_devices_manager_client_)));
    media_devices_manager_->set_get_salt_and_origin_cb_for_testing(
        base::BindRepeating(&GetSaltAndOrigin));
    media_devices_manager_->SetPermissionChecker(
        std::make_unique<MediaDevicesPermissionChecker>(true));
    media_devices_manager_->StartMonitoringAndPopulateCache(
        /*request_id=*/0,
        MediaDevicesManager::DeviceStartMonitoringMode::kStartAudioAndVideo);
  }

  void TearDown() override {
    video_capture_device_factory_ = nullptr;
    media_devices_manager_ = nullptr;
  }

  void EnableCache(MediaDeviceType type) {
    media_devices_manager_->SetCachePolicy(
        type, MediaDevicesManager::CachePolicy::SYSTEM_MONITOR);
  }

  MediaDevicesManager::CachePolicy GetCachePolicy(MediaDeviceType type) {
    return media_devices_manager_->cache_policies_[static_cast<size_t>(type)];
  }

  VideoCaptureDeviceEnumerationMode GetVideoEnumerationMode() const {
    return media_devices_manager_->video_enumeration_mode_;
  }

  // Expects `counts` for the default video enumeration mode and no
  // enumerations for the other mode.
  void ExpectVideoEnumerationHistogramCounts(
      const VideoEnumerationCounts& counts) {
    if (media::GetDefaultVideoEnumerationMode() ==
        VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities) {
      ExpectVideoEnumerationHistogramCounts(counts, {});
    } else {
      ExpectVideoEnumerationHistogramCounts({}, counts);
    }
  }

  void ExpectVideoEnumerationHistogramCounts(
      const VideoEnumerationCounts& devices_with_capabilities,
      const VideoEnumerationCounts& devices_only) {
    ExpectVideoEnumerationHistogramCountsForSuffix(
        kDevicesWithCapabilitiesSuffix, devices_with_capabilities);
    ExpectVideoEnumerationHistogramCountsForSuffix(kDevicesOnlySuffix,
                                                   devices_only);
  }

  void ExpectVideoEnumerationHistogramCountsForSuffix(
      std::string_view suffix,
      const VideoEnumerationCounts& counts) {
    const int successes =
        counts.success_with_devices + counts.success_without_devices;
    const int total = successes + counts.failures;
    histogram_tester_.ExpectUniqueSample(
        base::StrCat(
            {"Media.MediaDevicesManager.VideoDeviceEnumeration.Start", suffix}),
        true, total);
    const std::string result = base::StrCat(
        {"Media.MediaDevicesManager.VideoDeviceEnumeration.Result", suffix});
    histogram_tester_.ExpectTotalCount(result, total);
    histogram_tester_.ExpectBucketCount(
        result, DeviceEnumerationResult::kSuccess, successes);
    const std::string outcome =
        base::StrCat({"Media.Video.InputDeviceEnumerationOutcome", suffix});
    histogram_tester_.ExpectTotalCount(outcome, total);
    histogram_tester_.ExpectBucketCount(
        outcome, media::DeviceEnumerationOutcome::kSuccessNonEmptyResult,
        counts.success_with_devices);
    histogram_tester_.ExpectBucketCount(
        outcome, media::DeviceEnumerationOutcome::kSuccessEmptyResult,
        counts.success_without_devices);
    histogram_tester_.ExpectBucketCount(
        outcome, media::DeviceEnumerationOutcome::kFailureEmptyResult,
        counts.failures);
  }

  void InitializeRenderFrameHost() {
    web_contents_ = TestWebContents::Create(
        &browser_context_, SiteInstanceImpl::Create(&browser_context_));
    render_frame_host_ = web_contents_->GetPrimaryMainFrame();
  }

  void FireDevicesChanged(base::SystemMonitor::DeviceType type) {
    media_devices_manager_->OnDevicesChanged(type);
    task_environment_.RunUntilIdle();
  }
  const base::flat_map<
      GlobalRenderFrameHostId,
      std::set<blink::WebMediaDeviceInfo,
               MediaDevicesManager::WebMediaDeviceInfoComparator>>&
  GetAudioDeviceOriginMap() {
    return media_devices_manager_->audio_device_origin_map_;
  }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  void InitVideoCaptureDevicesChangedObserver() {
    media_devices_manager_->video_capture_service_device_changed_observer_ =
        std::make_unique<
            MediaDevicesManager::VideoCaptureDevicesChangedObserver>(
            /*invalidate_cache_cb=*/base::BindRepeating([]() {}),
            /*enumerate_system_devices_cb=*/base::BindRepeating([]() {}),
            /*listener_cb=*/base::BindRepeating([]() {}));
  }

  bool IsDisconnectVideoSourceProviderTimerRunning() {
    return media_devices_manager_->disconnect_video_source_provider_timer_
        .IsRunning();
  }

  bool IsVideoCaptureServiceDeviceChangedObserverInitialized() {
    return media_devices_manager_
               ->video_capture_service_device_changed_observer_ != nullptr;
  }

  base::test::ScopedFeatureList scoped_feature_list_;
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

  // Must outlive MediaDevicesManager as ~MediaDevicesManager() verifies it's
  // running on the IO thread.
  BrowserTaskEnvironment task_environment_{
      BrowserTaskEnvironment::IO_MAINLOOP,
      BrowserTaskEnvironment::TimeSource::MOCK_TIME};

  std::unique_ptr<MediaDevicesManager> media_devices_manager_;
  scoped_refptr<VideoCaptureManager> video_capture_manager_;
  raw_ptr<MockVideoCaptureDeviceFactory> video_capture_device_factory_ =
      nullptr;
  std::unique_ptr<MockAudioManager> audio_manager_;
  std::unique_ptr<media::AudioSystem> audio_system_;
  testing::StrictMock<MockMediaDevicesManagerClient>
      media_devices_manager_client_;
  std::set<std::string> removed_device_ids_;
  raw_ptr<NiceMock<MockVideoCaptureProvider>> mock_video_capture_provider_ =
      nullptr;
  std::unique_ptr<media::VideoCaptureSystemImpl> video_capture_system_;
  HistogramTester histogram_tester_;
  RenderViewHostTestEnabler rvh_test_enabler_;
  MockBrowserClient browser_client_;
  // Must be destroyed before `browser_client_`, since `BrowserContext`
  // destruction can use the `ContentBrowserClient`.
  TestBrowserContext browser_context_;
  std::unique_ptr<TestWebContents> web_contents_;
  raw_ptr<TestRenderFrameHost> render_frame_host_;
};

TEST_F(MediaDevicesManagerTest, EnumerateNoCacheAudioInput) {
  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_))
      .Times(kNumCalls);
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(0);
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_)).Times(0);
  EXPECT_CALL(*this, MockCallback(_)).Times(kNumCalls);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaAudioInput)] =
      true;
  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
  }
  ExpectVideoEnumerationHistogramCounts({});
}

TEST_F(MediaDevicesManagerTest, EnumerateNoCacheVideoInput) {
  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_)).Times(0);
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo())
      .Times(kNumCalls);
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_)).Times(0);
  EXPECT_CALL(*this, MockCallback(_)).Times(kNumCalls);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
  }
  ExpectVideoEnumerationHistogramCounts({.success_with_devices = kNumCalls});
}

TEST_F(MediaDevicesManagerTest, EnumerateNoCacheVideoEmptyResult) {
  video_capture_device_factory_->SetToDefaultDevicesConfig(0);
  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_)).Times(0);
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo())
      .Times(kNumCalls);
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_)).Times(0);
  EXPECT_CALL(*this, MockCallback(_)).Times(kNumCalls);
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
  }
  ExpectVideoEnumerationHistogramCounts({.success_without_devices = kNumCalls});
}

TEST_F(MediaDevicesManagerTest, EnumerateNoCacheAudioOutput) {
  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_)).Times(0);
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(0);
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_))
      .Times(kNumCalls);
  EXPECT_CALL(*this, MockCallback(_)).Times(kNumCalls);
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaAudioOutput)] =
      true;
  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
  }
}

TEST_F(MediaDevicesManagerTest, EnumerateNoCacheAudio) {
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_))
      .Times(kNumCalls);
  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_))
      .Times(kNumCalls);
  EXPECT_CALL(*this, MockCallback(_)).Times(kNumCalls);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaAudioInput)] =
      true;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaAudioOutput)] =
      true;
  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
  }
}

TEST_F(MediaDevicesManagerTest, EnumerateNoCacheAudioInputRanked) {
  InitializeRenderFrameHost();
  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_))
      .Times(kNumCalls);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));
  const size_t kNumDevices = 3;
  audio_manager_->SetNumAudioInputDevices(kNumDevices);
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaAudioInput)] =
      true;

  blink::WebMediaDeviceInfoArray audio_devices;
  for (size_t i = 0; i < kNumDevices; ++i) {
    audio_devices.emplace_back(GetAudioDeviceId(i), GetAudioDeviceName(i),
                               /*group_id=*/"");
  }

  for (int i = 0; i < kNumCalls; i++) {
    EXPECT_CALL(browser_client_, PreferenceRankAudioDeviceInfos(
                                     &browser_context_, audio_devices));
    base::RunLoop run_loop;
    media_devices_manager_->HandleEnumerateDevicesRequest(
        render_frame_host_->GetGlobalId(), devices_to_enumerate,
        /*request_video_input_capabilities=*/false,
        /*request_audio_input_capabilities=*/true,
        base::BindLambdaForTesting(
            [&run_loop, kNumDevices](
                const std::vector<blink::WebMediaDeviceInfoArray>& devices,
                std::vector<VideoInputDeviceCapabilitiesPtr> video_capabilities,
                std::vector<AudioInputDeviceCapabilitiesPtr>
                    audio_capabilities) {
              ASSERT_EQ(kNumDevices,
                        devices[static_cast<size_t>(
                                    MediaDeviceType::kMediaAudioInput)]
                            .size());

              run_loop.Quit();
            }));
    run_loop.Run();
  }
}

TEST_F(MediaDevicesManagerTest, EnumerateNoCacheVideoInputRanked) {
  InitializeRenderFrameHost();
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo())
      .Times(kNumCalls);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _))
      .Times(2);
  const size_t kNumDevices = 3;
  video_capture_device_factory_->SetToDefaultDevicesConfig(kNumDevices);
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;

  blink::WebMediaDeviceInfoArray video_devices;
  for (size_t i = 0; i < kNumDevices; ++i) {
    video_devices.emplace_back(media::VideoCaptureDeviceDescriptor{
        GetVideoDeviceName(i), GetVideoDeviceId(i)});
  }

  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    EXPECT_CALL(browser_client_, PreferenceRankVideoDeviceInfos(
                                     &browser_context_, video_devices));
    media_devices_manager_->HandleEnumerateDevicesRequest(
        render_frame_host_->GetGlobalId(), devices_to_enumerate, true, false,
        base::BindLambdaForTesting(
            [&run_loop, kNumDevices](
                const std::vector<blink::WebMediaDeviceInfoArray>& devices,
                std::vector<VideoInputDeviceCapabilitiesPtr> video_capabilities,
                std::vector<AudioInputDeviceCapabilitiesPtr>
                    audio_capabilities) {
              ASSERT_EQ(kNumDevices,
                        devices[static_cast<size_t>(
                                    MediaDeviceType::kMediaVideoInput)]
                            .size());

              run_loop.Quit();
            }));
    run_loop.Run();
    ASSERT_TRUE(mock_video_capture_provider_->last_enumeration_mode());
    EXPECT_EQ(*mock_video_capture_provider_->last_enumeration_mode(),
              VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities);
  }
}

#if BUILDFLAG(IS_WIN)
class MediaDevicesManagerWinEnumerateWithoutActivationFeatureEnabledTest
    : public MediaDevicesManagerTest,
      public testing::WithParamInterface<MediaDevicesManager::CachePolicy> {
 public:
  MediaDevicesManagerWinEnumerateWithoutActivationFeatureEnabledTest() {
    scoped_feature_list_.InitFromCommandLine(
        /*enable_features=*/
        "RunVideoCaptureServiceInBrowserProcess,"
        "WinDeviceEnumerationWithoutActivation",
        /*disable_features=*/"AudioServiceOutOfProcess");
  }
};

TEST_P(MediaDevicesManagerWinEnumerateWithoutActivationFeatureEnabledTest,
       OngoingDevicesOnlyScanCompletesBeforeCapabilitiesRequest) {
  VideoCaptureProvider::GetDeviceInfosCallback devices_only_callback;
  VideoCaptureProvider::GetDeviceInfosCallback capabilities_callback;
  testing::Sequence enumeration_sequence;
  EXPECT_CALL(
      *mock_video_capture_provider_,
      DoGetDeviceInfosAsync(VideoCaptureDeviceEnumerationMode::kDevicesOnly, _))
      .InSequence(enumeration_sequence)
      .WillOnce([&](VideoCaptureDeviceEnumerationMode,
                    VideoCaptureProvider::GetDeviceInfosCallback callback) {
        devices_only_callback = std::move(callback);
      });
  EXPECT_CALL(
      *mock_video_capture_provider_,
      DoGetDeviceInfosAsync(
          VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities, _))
      .InSequence(enumeration_sequence)
      .WillOnce([&](VideoCaptureDeviceEnumerationMode,
                    VideoCaptureProvider::GetDeviceInfosCallback callback) {
        capabilities_callback = std::move(callback);
      });

  MediaDevicesManager::BoolDeviceTypes requested_types;
  requested_types[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  if (GetParam() == MediaDevicesManager::CachePolicy::SYSTEM_MONITOR) {
    // Enabling the cache also starts a devices-only enumeration.
    EnableCache(MediaDeviceType::kMediaVideoInput);
    ASSERT_TRUE(devices_only_callback);
  }

  std::vector<int> callback_order;
  base::RunLoop devices_only_run_loop;
  media_devices_manager_->EnumerateDevices(
      requested_types,
      base::BindLambdaForTesting([&](const MediaDeviceEnumeration&) {
        callback_order.push_back(0);
        devices_only_run_loop.Quit();
      }));
  ASSERT_TRUE(devices_only_callback);

  media_devices_manager_->SetVideoEnumerationModeToDevicesWithCapabilities();
  base::RunLoop capabilities_run_loop;
  media_devices_manager_->EnumerateDevices(
      requested_types,
      base::BindLambdaForTesting([&](const MediaDeviceEnumeration&) {
        callback_order.push_back(1);
        capabilities_run_loop.Quit();
      }));
  EXPECT_FALSE(capabilities_callback);

  std::move(devices_only_callback)
      .Run(media::mojom::DeviceEnumerationResult::kSuccess, {});
  devices_only_run_loop.Run();
  EXPECT_EQ(callback_order, std::vector<int>({0}));
  ExpectVideoEnumerationHistogramCountsForSuffix(
      kDevicesOnlySuffix, {.success_without_devices = 1});
  ASSERT_TRUE(capabilities_callback);

  std::move(capabilities_callback)
      .Run(media::mojom::DeviceEnumerationResult::kSuccess, {});
  capabilities_run_loop.Run();
  EXPECT_EQ(callback_order, (std::vector<int>{0, 1}));
  ExpectVideoEnumerationHistogramCounts({.success_without_devices = 1},
                                        {.success_without_devices = 1});
}

INSTANTIATE_TEST_SUITE_P(
    ,
    MediaDevicesManagerWinEnumerateWithoutActivationFeatureEnabledTest,
    testing::Values(MediaDevicesManager::CachePolicy::NO_CACHE,
                    MediaDevicesManager::CachePolicy::SYSTEM_MONITOR),
    [](const testing::TestParamInfo<MediaDevicesManager::CachePolicy>& info) {
      return info.param == MediaDevicesManager::CachePolicy::NO_CACHE
                 ? "NoCache"
                 : "SystemMonitor";
    });

TEST_F(MediaDevicesManagerWinEnumerateWithoutActivationFeatureEnabledTest,
       EnumerateVideoWithoutBrowserPermissionRequestsDevicesOnly) {
  InitializeRenderFrameHost();
  media_devices_manager_->SetPermissionChecker(
      std::make_unique<MediaDevicesPermissionChecker>(
          /*override_value=*/false));
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaAudioInput, _))
      .Times(1);
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaVideoInput, _))
      .Times(1);

  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;

  base::RunLoop run_loop;
  media_devices_manager_->HandleEnumerateDevicesRequest(
      render_frame_host_->GetGlobalId(), devices_to_enumerate,
      /*request_video_input_capabilities=*/true,
      /*request_audio_input_capabilities=*/false,
      base::BindLambdaForTesting(
          [&run_loop](const std::vector<blink::WebMediaDeviceInfoArray>&,
                      std::vector<VideoInputDeviceCapabilitiesPtr>,
                      std::vector<AudioInputDeviceCapabilitiesPtr>) {
            run_loop.Quit();
          }));
  run_loop.Run();

  ExpectVideoEnumerationHistogramCounts({}, {.success_with_devices = 1});
  ASSERT_TRUE(mock_video_capture_provider_->last_enumeration_mode());
  EXPECT_EQ(*mock_video_capture_provider_->last_enumeration_mode(),
            VideoCaptureDeviceEnumerationMode::kDevicesOnly);
}

TEST_F(
    MediaDevicesManagerWinEnumerateWithoutActivationFeatureEnabledTest,
    EnumerateVideoWithBrowserPermissionWithoutCapabilitiesRequestsDevicesOnly) {
  InitializeRenderFrameHost();
  media_devices_manager_->SetPermissionChecker(
      std::make_unique<MediaDevicesPermissionChecker>(
          /*override_value=*/true));
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaAudioInput, _))
      .Times(1);
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaVideoInput, _))
      .Times(1);

  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;

  base::RunLoop run_loop;
  media_devices_manager_->HandleEnumerateDevicesRequest(
      render_frame_host_->GetGlobalId(), devices_to_enumerate,
      /*request_video_input_capabilities=*/false,
      /*request_audio_input_capabilities=*/false,
      base::BindLambdaForTesting(
          [&run_loop](const std::vector<blink::WebMediaDeviceInfoArray>&,
                      std::vector<VideoInputDeviceCapabilitiesPtr>,
                      std::vector<AudioInputDeviceCapabilitiesPtr>) {
            run_loop.Quit();
          }));
  run_loop.Run();

  ASSERT_TRUE(mock_video_capture_provider_->last_enumeration_mode());
  EXPECT_EQ(*mock_video_capture_provider_->last_enumeration_mode(),
            VideoCaptureDeviceEnumerationMode::kDevicesOnly);
}

TEST_F(MediaDevicesManagerWinEnumerateWithoutActivationFeatureEnabledTest,
       EnumerateVideoWhenSystemMayPromptRequestsDevicesOnly) {
  InitializeRenderFrameHost();
  media_devices_manager_->SetPermissionChecker(
      std::make_unique<MediaDevicesPermissionChecker>(
          /*override_value=*/true,
          /*override_system_may_prompt=*/true));
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaAudioInput, _))
      .Times(1);
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaVideoInput, _))
      .Times(1);

  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;

  base::RunLoop run_loop;
  media_devices_manager_->HandleEnumerateDevicesRequest(
      render_frame_host_->GetGlobalId(), devices_to_enumerate,
      /*request_video_input_capabilities=*/true,
      /*request_audio_input_capabilities=*/false,
      base::BindLambdaForTesting(
          [&run_loop](const std::vector<blink::WebMediaDeviceInfoArray>&,
                      std::vector<VideoInputDeviceCapabilitiesPtr>,
                      std::vector<AudioInputDeviceCapabilitiesPtr>) {
            run_loop.Quit();
          }));
  run_loop.Run();

  ASSERT_TRUE(mock_video_capture_provider_->last_enumeration_mode());
  EXPECT_EQ(*mock_video_capture_provider_->last_enumeration_mode(),
            VideoCaptureDeviceEnumerationMode::kDevicesOnly);
}

TEST_F(MediaDevicesManagerWinEnumerateWithoutActivationFeatureEnabledTest,
       VideoEnumerationUpgradePersistsAfterPermissionChanges) {
  InitializeRenderFrameHost();
  // Without browser permission, a capabilities request uses devices only.
  media_devices_manager_->SetPermissionChecker(
      std::make_unique<MediaDevicesPermissionChecker>(
          /*override_value=*/false));
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaAudioInput, _))
      .Times(1);
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaVideoInput, _))
      .Times(1);

  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;

  base::RunLoop devices_only_run_loop;
  media_devices_manager_->HandleEnumerateDevicesRequest(
      render_frame_host_->GetGlobalId(), devices_to_enumerate,
      /*request_video_input_capabilities=*/true,
      /*request_audio_input_capabilities=*/false,
      base::BindLambdaForTesting(
          [&devices_only_run_loop](
              const std::vector<blink::WebMediaDeviceInfoArray>&,
              std::vector<VideoInputDeviceCapabilitiesPtr>,
              std::vector<AudioInputDeviceCapabilitiesPtr>) {
            devices_only_run_loop.Quit();
          }));
  devices_only_run_loop.Run();
  EXPECT_THAT(
      mock_video_capture_provider_->enumeration_modes(),
      testing::ElementsAre(VideoCaptureDeviceEnumerationMode::kDevicesOnly));

  // Granting browser permission lets the next capabilities request upgrade to
  // devices with capabilities enumeration.
  media_devices_manager_->SetPermissionChecker(
      std::make_unique<MediaDevicesPermissionChecker>(
          /*override_value=*/true));
  base::RunLoop capabilities_run_loop;
  media_devices_manager_->HandleEnumerateDevicesRequest(
      render_frame_host_->GetGlobalId(), devices_to_enumerate,
      /*request_video_input_capabilities=*/true,
      /*request_audio_input_capabilities=*/false,
      base::BindLambdaForTesting(
          [&capabilities_run_loop](
              const std::vector<blink::WebMediaDeviceInfoArray>&,
              std::vector<VideoInputDeviceCapabilitiesPtr>,
              std::vector<AudioInputDeviceCapabilitiesPtr>) {
            capabilities_run_loop.Quit();
          }));
  capabilities_run_loop.Run();

  EXPECT_THAT(mock_video_capture_provider_->enumeration_modes(),
              testing::ElementsAre(
                  VideoCaptureDeviceEnumerationMode::kDevicesOnly,
                  VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities));

  // After the upgrade, we continue to use devices with capabilities enumeration
  // even without browser permission and when the system may prompt.
  media_devices_manager_->SetPermissionChecker(
      std::make_unique<MediaDevicesPermissionChecker>(
          /*override_value=*/false,
          /*override_system_may_prompt=*/true));
  base::RunLoop subsequent_run_loop;
  media_devices_manager_->HandleEnumerateDevicesRequest(
      render_frame_host_->GetGlobalId(), devices_to_enumerate,
      /*request_video_input_capabilities=*/true,
      /*request_audio_input_capabilities=*/false,
      base::BindLambdaForTesting(
          [&subsequent_run_loop](
              const std::vector<blink::WebMediaDeviceInfoArray>&,
              std::vector<VideoInputDeviceCapabilitiesPtr>,
              std::vector<AudioInputDeviceCapabilitiesPtr>) {
            subsequent_run_loop.Quit();
          }));
  subsequent_run_loop.Run();
  EXPECT_THAT(mock_video_capture_provider_->enumeration_modes(),
              testing::ElementsAre(
                  VideoCaptureDeviceEnumerationMode::kDevicesOnly,
                  VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities,
                  VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities));
}

TEST_F(MediaDevicesManagerWinEnumerateWithoutActivationFeatureEnabledTest,
       DevicesWithCapabilitiesCacheReusedAfterUpgrade) {
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(2);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));

  // Enabling the cache starts a devices-only enumeration. Wait for it to
  // complete before upgrading to capabilities.
  EnableCache(MediaDeviceType::kMediaVideoInput);

  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;

  base::RunLoop devices_only_run_loop;
  media_devices_manager_->EnumerateDevices(
      devices_to_enumerate,
      base::BindLambdaForTesting([&](const MediaDeviceEnumeration&) {
        devices_only_run_loop.Quit();
      }));
  devices_only_run_loop.Run();

  media_devices_manager_->SetVideoEnumerationModeToDevicesWithCapabilities();
  base::RunLoop capabilities_run_loop;
  media_devices_manager_->EnumerateDevices(
      devices_to_enumerate,
      base::BindLambdaForTesting([&](const MediaDeviceEnumeration&) {
        capabilities_run_loop.Quit();
      }));
  capabilities_run_loop.Run();

  base::RunLoop subsequent_run_loop;
  media_devices_manager_->EnumerateDevices(
      devices_to_enumerate,
      base::BindLambdaForTesting(
          [&](const MediaDeviceEnumeration&) { subsequent_run_loop.Quit(); }));
  subsequent_run_loop.Run();

  ASSERT_EQ(mock_video_capture_provider_->enumeration_modes().size(), 2u);
  EXPECT_EQ(mock_video_capture_provider_->enumeration_modes().front(),
            VideoCaptureDeviceEnumerationMode::kDevicesOnly);
  EXPECT_EQ(mock_video_capture_provider_->enumeration_modes().back(),
            VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities);
}

TEST_F(MediaDevicesManagerWinEnumerateWithoutActivationFeatureEnabledTest,
       DevicesOnlyCacheUpgradeUpdatesVideoControlSupport) {
  media::VideoCaptureDeviceInfo descriptor_only_device_info(
      media::VideoCaptureDeviceDescriptor(
          "test_device_name", "test_device_id",
          media::VideoCaptureApi::WIN_MEDIA_FOUNDATION));
  media::VideoCaptureDeviceInfo device_with_capabilities_info =
      descriptor_only_device_info;
  media::VideoCaptureControlSupport control_support;
  control_support.pan = true;
  control_support.tilt = true;
  control_support.zoom = true;
  device_with_capabilities_info.descriptor.set_control_support(control_support);

  EXPECT_CALL(
      *mock_video_capture_provider_,
      DoGetDeviceInfosAsync(VideoCaptureDeviceEnumerationMode::kDevicesOnly, _))
      .WillOnce(testing::WithArg<1>(
          [&](VideoCaptureProvider::GetDeviceInfosCallback callback) {
            std::move(callback).Run(DeviceEnumerationResult::kSuccess,
                                    {descriptor_only_device_info});
          }));
  EXPECT_CALL(
      *mock_video_capture_provider_,
      DoGetDeviceInfosAsync(
          VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities, _))
      .WillOnce(testing::WithArg<1>(
          [&](VideoCaptureProvider::GetDeviceInfosCallback callback) {
            std::move(callback).Run(DeviceEnumerationResult::kSuccess,
                                    {device_with_capabilities_info});
          }));

  // Populate the system-monitor cache with a devices-only result.
  ASSERT_EQ(GetCachePolicy(MediaDeviceType::kMediaVideoInput),
            MediaDevicesManager::CachePolicy::NO_CACHE);
  // The initial devices-only result adds a camera to the device list.
  base::RunLoop initial_enumeration_run_loop;
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaVideoInput, _))
      .WillOnce([&](MediaDeviceType, const blink::WebMediaDeviceInfoArray&) {
        initial_enumeration_run_loop.Quit();
      });
  EnableCache(MediaDeviceType::kMediaVideoInput);
  initial_enumeration_run_loop.Run();
  ASSERT_TRUE(testing::Mock::VerifyAndClearExpectations(
      &media_devices_manager_client_));

  // Devices-only results contain identity but no capabilities.
  blink::WebMediaDeviceInfoArray cached_devices =
      media_devices_manager_->GetCachedDeviceInfo(
          MediaDeviceType::kMediaVideoInput);
  ASSERT_EQ(cached_devices.size(), 1u);
  const std::string inferred_group_id = cached_devices[0].group_id;
  ASSERT_FALSE(inferred_group_id.empty());
  EXPECT_FALSE(cached_devices[0].video_control_support.pan);
  EXPECT_FALSE(cached_devices[0].video_control_support.tilt);
  EXPECT_FALSE(cached_devices[0].video_control_support.zoom);

  MockMediaDevicesListener listener;
  MediaDevicesManager::BoolDeviceTypes device_types_to_subscribe;
  device_types_to_subscribe[static_cast<size_t>(
      MediaDeviceType::kMediaVideoInput)] = true;
  media_devices_manager_->SubscribeDeviceChangeNotifications(
      kRenderFrameHostId, device_types_to_subscribe,
      listener.CreateInterfacePtrAndBind());
  // A PTZ-only update must not notify this listener.
  EXPECT_CALL(listener,
              OnDevicesChanged(MediaDeviceType::kMediaVideoInput, _, _))
      .Times(0);

  // A capability-only upgrade must not notify media observers of a device-list
  // change.
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaVideoInput, _))
      .Times(0);
  blink::WebMediaDeviceInfoArray updated_input_devices;
  EXPECT_CALL(
      media_devices_manager_client_,
      UpdateMediaCaptureDevicesCache(MediaDeviceType::kMediaVideoInput, _))
      .WillOnce(SaveArg<1>(&updated_input_devices));

  // Upgrade the same camera to full capabilities.
  media_devices_manager_->SetVideoEnumerationModeToDevicesWithCapabilities();
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  base::RunLoop enumerate_with_capabilities_run_loop;
  media_devices_manager_->EnumerateDevices(
      devices_to_enumerate,
      base::BindLambdaForTesting([&](const MediaDeviceEnumeration&) {
        enumerate_with_capabilities_run_loop.Quit();
      }));
  enumerate_with_capabilities_run_loop.Run();
  listener.FlushForTesting();
  ASSERT_TRUE(testing::Mock::VerifyAndClearExpectations(&listener));

  // The manager's cached snapshot has PTZ support and keeps its group ID.
  cached_devices = media_devices_manager_->GetCachedDeviceInfo(
      MediaDeviceType::kMediaVideoInput);
  ASSERT_EQ(cached_devices.size(), 1u);
  EXPECT_EQ(cached_devices[0].group_id, inferred_group_id);
  EXPECT_TRUE(cached_devices[0].video_control_support.pan);
  EXPECT_TRUE(cached_devices[0].video_control_support.tilt);
  EXPECT_TRUE(cached_devices[0].video_control_support.zoom);

  // The supplied callback receives updated PTZ support. In production, it is
  // bound to `MediaStreamManager::UpdateMediaCaptureDevicesCache()`.
  ASSERT_EQ(updated_input_devices.size(), 1u);
  EXPECT_EQ(updated_input_devices[0].group_id, inferred_group_id);
  EXPECT_TRUE(updated_input_devices[0].video_control_support.pan);
  EXPECT_TRUE(updated_input_devices[0].video_control_support.tilt);
  EXPECT_TRUE(updated_input_devices[0].video_control_support.zoom);

  ASSERT_TRUE(testing::Mock::VerifyAndClearExpectations(
      &media_devices_manager_client_));

  // Simulate adding a second camera to trigger the expected listener
  // notification.
  media::VideoCaptureDeviceInfo second_device_info(
      media::VideoCaptureDeviceDescriptor("added camera", "added_device_id"));
  EXPECT_CALL(
      *mock_video_capture_provider_,
      DoGetDeviceInfosAsync(
          VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities, _))
      .WillOnce(testing::WithArg<1>(
          [&](VideoCaptureProvider::GetDeviceInfosCallback callback) {
            std::move(callback).Run(
                DeviceEnumerationResult::kSuccess,
                {device_with_capabilities_info, second_device_info});
          }));
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaVideoInput, _));
  base::RunLoop device_change_run_loop;
  EXPECT_CALL(listener,
              OnDevicesChanged(MediaDeviceType::kMediaVideoInput, _, _))
      .Times(1)
      .WillOnce([&](MediaDeviceType,
                    const blink::WebMediaDeviceInfoArray& devices,
                    bool /*has_permission*/) {
        EXPECT_EQ(devices.size(), 2u);
        device_change_run_loop.Quit();
      });
  media_devices_manager_->OnDevicesChanged(
      base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);
  device_change_run_loop.Run();
  listener.FlushForTesting();
  EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(&listener));
}

TEST_F(MediaDevicesManagerWinEnumerateWithoutActivationFeatureEnabledTest,
       DevicesOnlyCacheUpgradeWithUnchangedDeviceListAndControlSupport) {
  media::VideoCaptureDeviceInfo device_info(media::VideoCaptureDeviceDescriptor(
      "test_device_name", "test_device_id"));
  EXPECT_CALL(
      *mock_video_capture_provider_,
      DoGetDeviceInfosAsync(VideoCaptureDeviceEnumerationMode::kDevicesOnly, _))
      .WillOnce(testing::WithArg<1>(
          [&](VideoCaptureProvider::GetDeviceInfosCallback callback) {
            std::move(callback).Run(DeviceEnumerationResult::kSuccess,
                                    {device_info});
          }));
  EXPECT_CALL(
      *mock_video_capture_provider_,
      DoGetDeviceInfosAsync(
          VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities, _))
      .WillOnce(testing::WithArg<1>(
          [&](VideoCaptureProvider::GetDeviceInfosCallback callback) {
            std::move(callback).Run(DeviceEnumerationResult::kSuccess,
                                    {device_info});
          }));
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaVideoInput, _))
      .Times(1);

  EnableCache(MediaDeviceType::kMediaVideoInput);
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  base::RunLoop devices_only_run_loop;
  media_devices_manager_->EnumerateDevices(
      devices_to_enumerate,
      base::BindLambdaForTesting([&](const MediaDeviceEnumeration&) {
        devices_only_run_loop.Quit();
      }));
  devices_only_run_loop.Run();

  const auto cached_devices_before =
      media_devices_manager_->GetCachedDeviceInfo(
          MediaDeviceType::kMediaVideoInput);
  ASSERT_EQ(cached_devices_before.size(), 1u);
  EXPECT_FALSE(cached_devices_before[0].video_control_support.pan);
  EXPECT_FALSE(cached_devices_before[0].video_control_support.tilt);
  EXPECT_FALSE(cached_devices_before[0].video_control_support.zoom);
  ASSERT_TRUE(testing::Mock::VerifyAndClearExpectations(
      &media_devices_manager_client_));

  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaVideoInput, _))
      .Times(0);
  EXPECT_CALL(
      media_devices_manager_client_,
      UpdateMediaCaptureDevicesCache(MediaDeviceType::kMediaVideoInput, _))
      .Times(0);
  media_devices_manager_->SetVideoEnumerationModeToDevicesWithCapabilities();
  base::RunLoop capabilities_run_loop;
  media_devices_manager_->EnumerateDevices(
      devices_to_enumerate,
      base::BindLambdaForTesting([&](const MediaDeviceEnumeration&) {
        capabilities_run_loop.Quit();
      }));
  capabilities_run_loop.Run();

  const auto cached_devices_after = media_devices_manager_->GetCachedDeviceInfo(
      MediaDeviceType::kMediaVideoInput);
  ASSERT_EQ(cached_devices_after.size(), 1u);
  EXPECT_EQ(cached_devices_after[0].device_id,
            cached_devices_before[0].device_id);
  EXPECT_EQ(cached_devices_after[0].group_id,
            cached_devices_before[0].group_id);
  EXPECT_EQ(cached_devices_after[0].video_control_support.pan,
            cached_devices_before[0].video_control_support.pan);
  EXPECT_EQ(cached_devices_after[0].video_control_support.tilt,
            cached_devices_before[0].video_control_support.tilt);
  EXPECT_EQ(cached_devices_after[0].video_control_support.zoom,
            cached_devices_before[0].video_control_support.zoom);
}

TEST_F(MediaDevicesManagerWinEnumerateWithoutActivationFeatureEnabledTest,
       FailedEnumerationRetainsVideoEnumerationMode) {
  video_capture_device_factory_->SetToDefaultDevicesConfig(/*device_count=*/0);
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  base::RunLoop initial_enumeration_run_loop;
  media_devices_manager_->EnumerateDevices(
      devices_to_enumerate,
      base::BindLambdaForTesting([&](const MediaDeviceEnumeration&) {
        initial_enumeration_run_loop.Quit();
      }));
  initial_enumeration_run_loop.Run();

  EXPECT_EQ(GetVideoEnumerationMode(),
            VideoCaptureDeviceEnumerationMode::kDevicesOnly);
  media_devices_manager_->SetVideoEnumerationModeToDevicesWithCapabilities();
  EXPECT_CALL(
      *mock_video_capture_provider_,
      DoGetDeviceInfosAsync(
          VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities, _))
      .Times(2)
      .WillOnce(testing::WithArg<1>(
          [](VideoCaptureProvider::GetDeviceInfosCallback callback) {
            std::move(callback).Run(DeviceEnumerationResult::kUnknownError, {});
          }))
      .WillOnce(testing::WithArg<1>(
          [](VideoCaptureProvider::GetDeviceInfosCallback callback) {
            std::move(callback).Run(DeviceEnumerationResult::kSuccess, {});
          }));

  for (int i = 0; i < 2; ++i) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindLambdaForTesting(
            [&](const MediaDeviceEnumeration&) { run_loop.Quit(); }));
    run_loop.Run();
  }

  ExpectVideoEnumerationHistogramCounts(
      {.success_without_devices = 1, .failures = 1},
      {.success_without_devices = 1});
  histogram_tester_.ExpectBucketCount(
      base::StrCat({"Media.MediaDevicesManager.VideoDeviceEnumeration.Result",
                    kDevicesWithCapabilitiesSuffix}),
      DeviceEnumerationResult::kUnknownError, 1);
}

#endif  // BUILDFLAG(IS_WIN)

TEST_F(MediaDevicesManagerTest,
       OnlyVideoControlSupportChangedOnSubsequentWithCapabilitiesEnumeration) {
  media::VideoCaptureDeviceInfo device_info(media::VideoCaptureDeviceDescriptor(
      "test_device_name", "test_device_id"));
  EXPECT_CALL(
      *mock_video_capture_provider_,
      DoGetDeviceInfosAsync(
          VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities, _))
      .Times(2)
      .WillRepeatedly(testing::WithArg<1>(
          [&](VideoCaptureProvider::GetDeviceInfosCallback callback) {
            std::move(callback).Run(DeviceEnumerationResult::kSuccess,
                                    {device_info});
          }));
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaVideoInput, _))
      .Times(1);
  blink::WebMediaDeviceInfoArray updated_input_devices;
  EXPECT_CALL(
      media_devices_manager_client_,
      UpdateMediaCaptureDevicesCache(MediaDeviceType::kMediaVideoInput, _))
      .WillOnce(SaveArg<1>(&updated_input_devices));

  media_devices_manager_->SetVideoEnumerationModeToDevicesWithCapabilities();
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  for (bool supports_pan : {false, true}) {
    media::VideoCaptureControlSupport control_support;
    control_support.pan = supports_pan;
    device_info.descriptor.set_control_support(control_support);

    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindLambdaForTesting(
            [&](const MediaDeviceEnumeration&) { run_loop.Quit(); }));
    run_loop.Run();

    auto cached_devices = media_devices_manager_->GetCachedDeviceInfo(
        MediaDeviceType::kMediaVideoInput);
    ASSERT_EQ(cached_devices.size(), 1u);
    EXPECT_EQ(cached_devices[0].video_control_support.pan, supports_pan);
  }
  ASSERT_EQ(updated_input_devices.size(), 1u);
  EXPECT_TRUE(updated_input_devices[0].video_control_support.pan);
}

TEST_F(MediaDevicesManagerTest, EnumerateCacheAudio) {
  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_)).Times(1);
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(0);
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_)).Times(1);
  EXPECT_CALL(*this, MockCallback(_)).Times(kNumCalls);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));
  EnableCache(MediaDeviceType::kMediaAudioInput);
  EnableCache(MediaDeviceType::kMediaAudioOutput);
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaAudioInput)] =
      true;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaAudioOutput)] =
      true;
  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
  }
}

TEST_F(MediaDevicesManagerTest, EnumerateCacheVideo) {
  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_)).Times(0);
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(1);
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_)).Times(0);
  EXPECT_CALL(*this, MockCallback(_)).Times(kNumCalls);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));
  EnableCache(MediaDeviceType::kMediaVideoInput);
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
  }
  ExpectVideoEnumerationHistogramCounts({.success_with_devices = 1});
}

TEST_F(MediaDevicesManagerTest, EnumerateCacheAudioWithDeviceChanges) {
  MediaDeviceEnumeration enumeration;
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_)).Times(3);
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(0);
  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_)).Times(3);
  EXPECT_CALL(*this, MockCallback(_))
      .Times(3 * kNumCalls)
      .WillRepeatedly(SaveArg<0>(&enumeration));
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));
  size_t num_audio_input_devices = 5;
  size_t num_audio_output_devices = 3;
  audio_manager_->SetNumAudioInputDevices(num_audio_input_devices);
  audio_manager_->SetNumAudioOutputDevices(num_audio_output_devices);
  EnableCache(MediaDeviceType::kMediaAudioInput);
  EnableCache(MediaDeviceType::kMediaAudioOutput);
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaAudioInput)] =
      true;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaAudioOutput)] =
      true;
  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
    EXPECT_EQ(
        num_audio_input_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaAudioInput)]
            .size());
    EXPECT_EQ(
        num_audio_output_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaAudioOutput)]
            .size());
  }

  // Simulate removal of devices.
  size_t old_num_audio_input_devices = num_audio_input_devices;
  num_audio_input_devices = 3;
  num_audio_output_devices = 2;
  ASSERT_LT(num_audio_input_devices, old_num_audio_input_devices);
  size_t num_removed_audio_input_devices =
      old_num_audio_input_devices - num_audio_input_devices;
  EXPECT_CALL(media_devices_manager_client_, StopRemovedInputDevice(_, _))
      .Times(num_removed_audio_input_devices);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));

  audio_manager_->SetNumAudioInputDevices(num_audio_input_devices);
  audio_manager_->SetNumAudioOutputDevices(num_audio_output_devices);
  FireDevicesChanged(base::SystemMonitor::DEVTYPE_AUDIO);
  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
    EXPECT_EQ(
        num_audio_input_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaAudioInput)]
            .size());
    EXPECT_EQ(
        num_audio_output_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaAudioOutput)]
            .size());
  }

  // Simulate addition of devices.
  old_num_audio_input_devices = num_audio_input_devices;
  num_audio_input_devices = 4;
  num_audio_output_devices = 3;
  ASSERT_GT(num_audio_input_devices, old_num_audio_input_devices);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));

  audio_manager_->SetNumAudioInputDevices(num_audio_input_devices);
  audio_manager_->SetNumAudioOutputDevices(num_audio_output_devices);
  FireDevicesChanged(base::SystemMonitor::DEVTYPE_AUDIO);
  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
    EXPECT_EQ(
        num_audio_input_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaAudioInput)]
            .size());
    EXPECT_EQ(
        num_audio_output_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaAudioOutput)]
            .size());
  }
}

TEST_F(MediaDevicesManagerTest, EnumerateCacheVideoWithDeviceChanges) {
  MediaDeviceEnumeration enumeration;
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_)).Times(0);
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(3);
  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_)).Times(0);
  EXPECT_CALL(*this, MockCallback(_))
      .Times(3 * kNumCalls)
      .WillRepeatedly(SaveArg<0>(&enumeration));
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));

  // First enumeration.
  size_t num_video_input_devices = 5;
  video_capture_device_factory_->SetToDefaultDevicesConfig(
      num_video_input_devices);
  EnableCache(MediaDeviceType::kMediaVideoInput);
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
    EXPECT_EQ(
        num_video_input_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)]
            .size());
  }

  // Simulate addition of devices.
  size_t old_num_video_input_devices = num_video_input_devices;
  num_video_input_devices = 9;
  ASSERT_GT(num_video_input_devices, old_num_video_input_devices);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));
  video_capture_device_factory_->SetToDefaultDevicesConfig(
      num_video_input_devices);
  FireDevicesChanged(base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);

  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
    EXPECT_EQ(
        num_video_input_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)]
            .size());
  }

  // Simulate removal of devices.
  old_num_video_input_devices = num_video_input_devices;
  num_video_input_devices = 7;
  ASSERT_LT(num_video_input_devices, old_num_video_input_devices);
  size_t num_removed_video_input_devices =
      old_num_video_input_devices - num_video_input_devices;
  EXPECT_CALL(media_devices_manager_client_, StopRemovedInputDevice(_, _))
      .Times(num_removed_video_input_devices);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));
  video_capture_device_factory_->SetToDefaultDevicesConfig(
      num_video_input_devices);
  FireDevicesChanged(base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);

  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
    EXPECT_EQ(
        num_video_input_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)]
            .size());
  }
}

TEST_F(MediaDevicesManagerTest, EnumerateCacheAllWithDeviceChanges) {
  MediaDeviceEnumeration enumeration;
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_)).Times(2);
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(2);
  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_)).Times(2);
  EXPECT_CALL(*this, MockCallback(_))
      .Times(2 * kNumCalls)
      .WillRepeatedly(SaveArg<0>(&enumeration));
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _))
      .Times(2);

  size_t num_audio_input_devices = 5;
  size_t num_video_input_devices = 4;
  size_t num_audio_output_devices = 3;
  audio_manager_->SetNumAudioInputDevices(num_audio_input_devices);
  video_capture_device_factory_->SetToDefaultDevicesConfig(
      num_video_input_devices);
  audio_manager_->SetNumAudioOutputDevices(num_audio_output_devices);
  EnableCache(MediaDeviceType::kMediaAudioInput);
  EnableCache(MediaDeviceType::kMediaAudioOutput);
  EnableCache(MediaDeviceType::kMediaVideoInput);
  task_environment_.RunUntilIdle();

  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaAudioInput)] =
      true;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaAudioOutput)] =
      true;
  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
    EXPECT_EQ(
        num_audio_input_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaAudioInput)]
            .size());
    EXPECT_EQ(
        num_video_input_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)]
            .size());
    EXPECT_EQ(
        num_audio_output_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaAudioOutput)]
            .size());
  }

  // Simulate device changes
  size_t old_num_audio_input_devices = num_audio_input_devices;
  size_t old_num_video_input_devices = num_video_input_devices;
  num_audio_input_devices = 3;
  num_video_input_devices = 2;
  num_audio_output_devices = 4;
  ASSERT_LT(num_audio_input_devices, old_num_audio_input_devices);
  ASSERT_LT(num_video_input_devices, old_num_video_input_devices);
  size_t num_removed_input_devices =
      old_num_audio_input_devices - num_audio_input_devices +
      old_num_video_input_devices - num_video_input_devices;
  EXPECT_CALL(media_devices_manager_client_, StopRemovedInputDevice(_, _))
      .Times(num_removed_input_devices);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _))
      .Times(2);
  audio_manager_->SetNumAudioInputDevices(num_audio_input_devices);
  video_capture_device_factory_->SetToDefaultDevicesConfig(
      num_video_input_devices);
  audio_manager_->SetNumAudioOutputDevices(num_audio_output_devices);
  FireDevicesChanged(base::SystemMonitor::DEVTYPE_AUDIO);
  FireDevicesChanged(base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);

  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
    EXPECT_EQ(
        num_audio_input_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaAudioInput)]
            .size());
    EXPECT_EQ(
        num_video_input_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)]
            .size());
    EXPECT_EQ(
        num_audio_output_devices,
        enumeration[static_cast<size_t>(MediaDeviceType::kMediaAudioOutput)]
            .size());
  }
}

TEST_F(MediaDevicesManagerTest, SubscribeDeviceChanges) {
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_)).Times(3);
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(3);
  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_)).Times(3);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _))
      .Times(2);

  size_t num_audio_input_devices = 5;
  size_t num_video_input_devices = 4;
  size_t num_audio_output_devices = 3;
  audio_manager_->SetNumAudioInputDevices(num_audio_input_devices);
  video_capture_device_factory_->SetToDefaultDevicesConfig(
      num_video_input_devices);
  audio_manager_->SetNumAudioOutputDevices(num_audio_output_devices);

  // Run an enumeration to make sure |media_devices_manager_| has the new
  // configuration.
  EXPECT_CALL(*this, MockCallback(_));
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaAudioInput)] =
      true;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaAudioOutput)] =
      true;
  base::RunLoop run_loop;
  media_devices_manager_->EnumerateDevices(
      devices_to_enumerate,
      base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                     base::Unretained(this), &run_loop));
  run_loop.Run();

  InitializeRenderFrameHost();

  // Add device-change event listeners.
  MockMediaDevicesListener listener_audio_input;
  MediaDevicesManager::BoolDeviceTypes audio_input_devices_to_subscribe;
  audio_input_devices_to_subscribe[static_cast<size_t>(
      MediaDeviceType::kMediaAudioInput)] = true;
  uint32_t audio_input_subscription_id =
      media_devices_manager_->SubscribeDeviceChangeNotifications(
          kRenderFrameHostId, audio_input_devices_to_subscribe,
          listener_audio_input.CreateInterfacePtrAndBind());

  MockMediaDevicesListener listener_video_input;
  MediaDevicesManager::BoolDeviceTypes video_input_devices_to_subscribe;
  video_input_devices_to_subscribe[static_cast<size_t>(
      MediaDeviceType::kMediaVideoInput)] = true;
  uint32_t video_input_subscription_id =
      media_devices_manager_->SubscribeDeviceChangeNotifications(
          kRenderFrameHostId, video_input_devices_to_subscribe,
          listener_video_input.CreateInterfacePtrAndBind());

  MockMediaDevicesListener listener_audio_output;
  MediaDevicesManager::BoolDeviceTypes audio_output_devices_to_subscribe;
  audio_output_devices_to_subscribe[static_cast<size_t>(
      MediaDeviceType::kMediaAudioOutput)] = true;
  uint32_t audio_output_subscription_id =
      media_devices_manager_->SubscribeDeviceChangeNotifications(
          kRenderFrameHostId, audio_output_devices_to_subscribe,
          listener_audio_output.CreateInterfacePtrAndBind());

  MockMediaDevicesListener listener_all;
  MediaDevicesManager::BoolDeviceTypes all_devices_to_subscribe;
  all_devices_to_subscribe[static_cast<size_t>(
      MediaDeviceType::kMediaAudioInput)] = true;
  all_devices_to_subscribe[static_cast<size_t>(
      MediaDeviceType::kMediaVideoInput)] = true;
  all_devices_to_subscribe[static_cast<size_t>(
      MediaDeviceType::kMediaAudioOutput)] = true;
  media_devices_manager_->SubscribeDeviceChangeNotifications(
      kRenderFrameHostId, all_devices_to_subscribe,
      listener_all.CreateInterfacePtrAndBind());

  blink::WebMediaDeviceInfoArray notification_audio_input;
  blink::WebMediaDeviceInfoArray notification_video_input;
  blink::WebMediaDeviceInfoArray notification_audio_output;
  blink::WebMediaDeviceInfoArray notification_all_audio_input;
  blink::WebMediaDeviceInfoArray notification_all_video_input;
  blink::WebMediaDeviceInfoArray notification_all_audio_output;
  EXPECT_CALL(listener_audio_input,
              OnDevicesChanged(MediaDeviceType::kMediaAudioInput, _, _))
      .Times(1)
      .WillOnce(SaveArg<1>(&notification_audio_input));
  EXPECT_CALL(listener_video_input,
              OnDevicesChanged(MediaDeviceType::kMediaVideoInput, _, _))
      .Times(1)
      .WillOnce(SaveArg<1>(&notification_video_input));
  EXPECT_CALL(listener_audio_output,
              OnDevicesChanged(MediaDeviceType::kMediaAudioOutput, _, _))
      .Times(1)
      .WillOnce(SaveArg<1>(&notification_audio_output));
  EXPECT_CALL(listener_all,
              OnDevicesChanged(MediaDeviceType::kMediaAudioInput, _, _))
      .Times(2)
      .WillRepeatedly(SaveArg<1>(&notification_all_audio_input));
  EXPECT_CALL(listener_all,
              OnDevicesChanged(MediaDeviceType::kMediaVideoInput, _, _))
      .Times(2)
      .WillRepeatedly(SaveArg<1>(&notification_all_video_input));
  EXPECT_CALL(listener_all,
              OnDevicesChanged(MediaDeviceType::kMediaAudioOutput, _, _))
      .Times(2)
      .WillRepeatedly(SaveArg<1>(&notification_all_audio_output));

  // Simulate device changes.
  size_t old_num_audio_input_devices = num_audio_input_devices;
  size_t old_num_video_input_devices = num_video_input_devices;
  num_audio_input_devices = 3;
  num_video_input_devices = 2;
  num_audio_output_devices = 4;
  ASSERT_LT(num_audio_input_devices, old_num_audio_input_devices);
  ASSERT_LT(num_video_input_devices, old_num_video_input_devices);
  size_t num_removed_input_devices =
      old_num_audio_input_devices - num_audio_input_devices +
      old_num_video_input_devices - num_video_input_devices;
  EXPECT_CALL(media_devices_manager_client_, StopRemovedInputDevice(_, _))
      .Times(num_removed_input_devices);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _))
      .Times(2);
  audio_manager_->SetNumAudioInputDevices(num_audio_input_devices);
  video_capture_device_factory_->SetToDefaultDevicesConfig(
      num_video_input_devices);
  audio_manager_->SetNumAudioOutputDevices(num_audio_output_devices);
  FireDevicesChanged(base::SystemMonitor::DEVTYPE_AUDIO);
  FireDevicesChanged(base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);

  EXPECT_EQ(num_audio_input_devices, notification_audio_input.size());
  EXPECT_EQ(num_video_input_devices, notification_video_input.size());
  EXPECT_EQ(num_audio_output_devices, notification_audio_output.size());
  EXPECT_EQ(num_audio_input_devices, notification_all_audio_input.size());
  EXPECT_EQ(num_video_input_devices, notification_all_video_input.size());
  EXPECT_EQ(num_audio_output_devices, notification_all_audio_output.size());
  VerifyDeviceAndGroupID(
      {notification_audio_input, notification_video_input,
       notification_audio_output, notification_all_audio_input,
       notification_all_video_input, notification_all_audio_output});

  media_devices_manager_->UnsubscribeDeviceChangeNotifications(
      audio_input_subscription_id);
  media_devices_manager_->UnsubscribeDeviceChangeNotifications(
      video_input_subscription_id);
  media_devices_manager_->UnsubscribeDeviceChangeNotifications(
      audio_output_subscription_id);

  // Simulate further device changes. Only the objects still subscribed to the
  // device-change events will receive notifications.
  old_num_audio_input_devices = num_audio_input_devices;
  old_num_video_input_devices = num_video_input_devices;
  num_audio_input_devices = 2;
  num_video_input_devices = 1;
  num_audio_output_devices = 3;
  ASSERT_LT(num_audio_input_devices, old_num_audio_input_devices);
  ASSERT_LT(num_video_input_devices, old_num_video_input_devices);
  num_removed_input_devices =
      old_num_audio_input_devices - num_audio_input_devices +
      old_num_video_input_devices - num_video_input_devices;
  EXPECT_CALL(media_devices_manager_client_, StopRemovedInputDevice(_, _))
      .Times(num_removed_input_devices);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _))
      .Times(2);
  audio_manager_->SetNumAudioInputDevices(num_audio_input_devices);
  video_capture_device_factory_->SetToDefaultDevicesConfig(
      num_video_input_devices);
  audio_manager_->SetNumAudioOutputDevices(num_audio_output_devices);
  FireDevicesChanged(base::SystemMonitor::DEVTYPE_AUDIO);
  FireDevicesChanged(base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);

  EXPECT_EQ(num_audio_input_devices, notification_all_audio_input.size());
  EXPECT_EQ(num_video_input_devices, notification_all_video_input.size());
  EXPECT_EQ(num_audio_output_devices, notification_all_audio_output.size());
  VerifyDeviceAndGroupID({notification_all_audio_input,
                          notification_all_video_input,
                          notification_all_audio_output});
}

TEST_F(MediaDevicesManagerTest, EnumerateDevicesWithCapabilities) {
  // Audio is enumerated due to heuristics to compute video group IDs.
  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_));
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaAudioInput, _));
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo());
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaVideoInput, _));
  // Configure fake devices with video formats different from the fallback
  // formats to make sure that expected capabilities are what devices actually
  // report.
  media::FakeVideoCaptureDeviceSettings fake_device1;
  fake_device1.device_id = "fake_id_1";
  fake_device1.delivery_mode =
      media::FakeVideoCaptureDevice::DeliveryMode::USE_DEVICE_INTERNAL_BUFFERS;
  fake_device1.supported_formats = {
      {{1000, 1000}, 60.0, media::PIXEL_FORMAT_I420},
      {{2000, 2000}, 120.0, media::PIXEL_FORMAT_I420}};
  fake_device1.availability = media::CameraAvailability::kAvailable;

  media::FakeVideoCaptureDeviceSettings fake_device2;
  fake_device2.device_id = "fake_id_2";
  fake_device2.delivery_mode =
      media::FakeVideoCaptureDevice::DeliveryMode::USE_DEVICE_INTERNAL_BUFFERS;
  fake_device2.supported_formats = {
      {{100, 100}, 6.0, media::PIXEL_FORMAT_I420},
      {{200, 200}, 12.0, media::PIXEL_FORMAT_I420}};

  std::vector<media::FakeVideoCaptureDeviceSettings>
      fake_capture_device_settings = {fake_device1, fake_device2};
  video_capture_device_factory_->SetToCustomDevicesConfig(
      fake_capture_device_settings);

  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaAudioInput)] =
      true;

  InitializeRenderFrameHost();

  base::RunLoop run_loop;
  media_devices_manager_->HandleEnumerateDevicesRequest(
      {-1, -1}, devices_to_enumerate, true, true,
      base::BindOnce(
          &MediaDevicesManagerTest::EnumerateWithCapabilitiesCallback,
          base::Unretained(this), fake_capture_device_settings, &run_loop));
  run_loop.Run();
}

TEST_F(MediaDevicesManagerTest, EnumerateDevicesUnplugDefaultDevice) {
  // This tests does not apply to CrOS, which is to seamlessly switch device.
#if !BUILDFLAG(IS_CHROMEOS)
  std::string default_device_id("fake_device_id_1");
  std::string new_default_device_id("fake_device_id_2");

  EXPECT_EQ(removed_device_ids_.size(), 0u);

  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_)).Times(2);
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(0);
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_)).Times(0);
  EXPECT_CALL(*this, MockCallback(_)).Times(2);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _))
      .Times(2);
  // Since we will be removing the default device, we expect that we will remove
  // both the actual device as well as the old instance of the device with
  // 'default' ID.
  blink::WebMediaDeviceInfo removed_devices;
  EXPECT_CALL(media_devices_manager_client_, StopRemovedInputDevice(_, _))
      .Times(2)
      .WillRepeatedly(
          Invoke(this, &MediaDevicesManagerTest::TrackRemovedDevice));

  // Setup the configuration and run the devices.
  audio_manager_->SetDefaultDeviceToId(default_device_id);
  RunEnumerateDevices();

  // Unplug the default device and switch default to a different device.
  audio_manager_->RemoveInputAudioDeviceById(default_device_id);
  audio_manager_->SetDefaultDeviceToId(new_default_device_id);
  RunEnumerateDevices();

  EXPECT_EQ(removed_device_ids_.size(), 2u);
  EXPECT_TRUE(removed_device_ids_.contains(default_device_id));
  EXPECT_TRUE(removed_device_ids_.contains(
      media::AudioDeviceDescription::kDefaultDeviceId));
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

TEST_F(MediaDevicesManagerTest, EnumerateDevicesUnplugCommunicationsDevice) {
  // This test has only significance on Windows devices, since communication
  // devices can only be found on windows.
#if BUILDFLAG(IS_WIN)
  std::string communications_device_id("fake_device_id_1");
  std::string new_communications_device_id("fake_device_id_2");

  EXPECT_EQ(removed_device_ids_.size(), 0u);

  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_)).Times(2);
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(0);
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_)).Times(0);
  EXPECT_CALL(*this, MockCallback(_)).Times(2);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _))
      .Times(2);
  // Since we will be removing the communications device, we expect that we will
  // remove both the actual device as well as the old instance of the device
  // with 'communications' ID.
  blink::WebMediaDeviceInfo removed_devices;
  EXPECT_CALL(media_devices_manager_client_, StopRemovedInputDevice(_, _))
      .Times(2)
      .WillRepeatedly(
          Invoke(this, &MediaDevicesManagerTest::TrackRemovedDevice));

  // Setup the configuration and run the devices.
  audio_manager_->SetCommunicationsDeviceToId(communications_device_id);
  RunEnumerateDevices();

  // Unplug the default device and switch default to a different device.
  audio_manager_->RemoveInputAudioDeviceById(communications_device_id);
  audio_manager_->SetCommunicationsDeviceToId(new_communications_device_id);
  RunEnumerateDevices();

  EXPECT_EQ(removed_device_ids_.size(), 2u);
  EXPECT_TRUE(removed_device_ids_.contains(communications_device_id));
  EXPECT_TRUE(removed_device_ids_.contains(
      media::AudioDeviceDescription::kCommunicationsDeviceId));
#endif  // BUILDFLAG(IS_WIN)
}

TEST_F(MediaDevicesManagerTest,
       EnumerateDevicesUnplugDefaultAndCommunicationsDevice) {
  // This test has only significance on Windows devices, since communication
  // devices can only be found on windows.
#if BUILDFLAG(IS_WIN)
  // The two device IDs that will be used as 'default' and 'communications'
  // devices.
  std::string target_device_id("fake_device_id_1");
  std::string new_target_device_id("fake_device_id_2");

  EXPECT_EQ(removed_device_ids_.size(), 0u);

  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_)).Times(2);
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(0);
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_)).Times(0);
  EXPECT_CALL(*this, MockCallback(_)).Times(2);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _))
      .Times(2);
  // Since we will be removing the device identified as 'default' and
  // 'communications, we expect that we will
  // remove the actual device as well as the old instances of the device
  // with 'communications' and 'default' IDs.
  blink::WebMediaDeviceInfo removed_devices;
  EXPECT_CALL(media_devices_manager_client_, StopRemovedInputDevice(_, _))
      .Times(3)
      .WillRepeatedly(
          Invoke(this, &MediaDevicesManagerTest::TrackRemovedDevice));

  // Setup the configuration and run the devices.
  audio_manager_->SetDefaultDeviceToId(target_device_id);
  audio_manager_->SetCommunicationsDeviceToId(target_device_id);
  RunEnumerateDevices();

  // Unplug the default device and switch default to a different device.
  audio_manager_->RemoveInputAudioDeviceById(target_device_id);
  audio_manager_->SetDefaultDeviceToId(new_target_device_id);
  audio_manager_->SetCommunicationsDeviceToId(new_target_device_id);
  RunEnumerateDevices();

  EXPECT_EQ(removed_device_ids_.size(), 3u);
  EXPECT_TRUE(removed_device_ids_.contains(target_device_id));
  EXPECT_TRUE(removed_device_ids_.contains(
      media::AudioDeviceDescription::kDefaultDeviceId));
  EXPECT_TRUE(removed_device_ids_.contains(
      media::AudioDeviceDescription::kCommunicationsDeviceId));
#endif  // BUILDFLAG(IS_WIN)
}

TEST_F(MediaDevicesManagerTest, GuessVideoGroupID) {
  blink::WebMediaDeviceInfoArray audio_devices = {
      {media::AudioDeviceDescription::kDefaultDeviceId,
       "Default - Unique USB Mic (1234:5678)", "group_1"},
      {media::AudioDeviceDescription::kCommunicationsDeviceId,
       "communications - Unique USB Mic (1234:5678)", "group_1"},
      {"device_id_1", "Microphone (Logitech Webcam C930e)", "group_1"},
      {"device_id_2", "HD Pro Webcam C920", "group_2"},
      {"device_id_3", "Microsoft® LifeCam Cinema(TM)", "group_3"},
      {"device_id_4", "Repeated webcam", "group_4"},
      {"device_id_5", "Repeated webcam", "group_5"},
      {"device_id_6", "Dual-mic webcam device", "group_6"},
      {"device_id_7", "Dual-mic webcam device", "group_6"},
      {"device_id_8", "Repeated dual-mic webcam device", "group_7"},
      {"device_id_9", "Repeated dual-mic webcam device", "group_7"},
      {"device_id_10", "Repeated dual-mic webcam device", "group_8"},
      {"device_id_11", "Repeated dual-mic webcam device", "group_8"},
      {"device_id_12", "Unique USB Mic (1234:5678)", "group_1"},
      {"device_id_13", "Another Unique USB Mic (5678:9abc)", "group_9"},
      {"device_id_14", "Repeated USB Mic (8765:4321)", "group_10"},
      {"device_id_15", "Repeated USB Mic (8765:4321)", "group_11"},
      // Extra entry for communications device added here just to make sure
      // that it is not incorrectly detected as an extra real device. Real
      // enumerations contain only the first entry for the communications
      // device.
      {media::AudioDeviceDescription::kCommunicationsDeviceId,
       "communications - Unique USB Mic (1234:5678)", "group_1"},
  };

  blink::WebMediaDeviceInfo logitech_video(
      "logitech_video", "Logitech Webcam C930e (046d:0843)", "");
  blink::WebMediaDeviceInfo hd_pro_video("hd_pro_video",
                                         "HD Pro Webcam C920 (046d:082d)", "");
  blink::WebMediaDeviceInfo lifecam_video(
      "lifecam_video", "Microsoft® LifeCam Cinema(TM) (045e:075d)", "");
  blink::WebMediaDeviceInfo repeated_webcam1_video("repeated_webcam_1",
                                                   "Repeated webcam", "");
  blink::WebMediaDeviceInfo repeated_webcam2_video("repeated_webcam_2",
                                                   "Repeated webcam", "");
  blink::WebMediaDeviceInfo dual_mic_video(
      "dual_mic_video", "Dual-mic webcam device (1111:1111)", "");
  blink::WebMediaDeviceInfo webcam_only_video("webcam_only_video",
                                              "Webcam-only device", "");
  blink::WebMediaDeviceInfo repeated_dual_mic1_video(
      "repeated_dual_mic1_video", "Repeated dual-mic webcam device", "");
  blink::WebMediaDeviceInfo repeated_dual_mic2_video(
      "repeated_dual_mic2_video", "Repeated dual-mic webcam device", "");
  blink::WebMediaDeviceInfo short_label_video("short_label_video", " ()", "");
  blink::WebMediaDeviceInfo unique_usb_video(
      "unique_usb_video", "Unique USB webcam (1234:5678)", "");
  blink::WebMediaDeviceInfo another_unique_usb_video(
      "another_unique_usb_video", "Another Unique USB webcam (5678:9abc)", "");
  blink::WebMediaDeviceInfo repeated_usb1_video(
      "repeated_usb1_video", "Repeated USB webcam (8765:4321)", "");
  blink::WebMediaDeviceInfo repeated_usb2_video(
      "repeated_usb2_video", "Repeated USB webcam (8765:4321)", "");

  EXPECT_EQ(GuessVideoGroupID(audio_devices, logitech_video), "group_1");
  EXPECT_EQ(GuessVideoGroupID(audio_devices, hd_pro_video), "group_2");
  EXPECT_EQ(GuessVideoGroupID(audio_devices, lifecam_video), "group_3");
  EXPECT_EQ(GuessVideoGroupID(audio_devices, repeated_webcam1_video),
            repeated_webcam1_video.device_id);
  EXPECT_EQ(GuessVideoGroupID(audio_devices, repeated_webcam2_video),
            repeated_webcam2_video.device_id);
  EXPECT_EQ(GuessVideoGroupID(audio_devices, dual_mic_video), "group_6");
  EXPECT_EQ(GuessVideoGroupID(audio_devices, webcam_only_video),
            webcam_only_video.device_id);
  EXPECT_EQ(GuessVideoGroupID(audio_devices, repeated_dual_mic1_video),
            repeated_dual_mic1_video.device_id);
  EXPECT_EQ(GuessVideoGroupID(audio_devices, repeated_dual_mic2_video),
            repeated_dual_mic2_video.device_id);
  EXPECT_EQ(GuessVideoGroupID(audio_devices, short_label_video),
            short_label_video.device_id);
  EXPECT_EQ(GuessVideoGroupID(audio_devices, unique_usb_video), "group_1");
  EXPECT_EQ(GuessVideoGroupID(audio_devices, another_unique_usb_video),
            "group_9");
  EXPECT_EQ(GuessVideoGroupID(audio_devices, repeated_usb1_video),
            repeated_usb1_video.device_id);
  EXPECT_EQ(GuessVideoGroupID(audio_devices, repeated_usb2_video),
            repeated_usb2_video.device_id);
}

TEST_F(MediaDevicesManagerTest, DeviceIdSaltReset) {
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(2);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _))
      .Times(1);

  size_t num_video_input_devices = 4;
  video_capture_device_factory_->SetToDefaultDevicesConfig(
      num_video_input_devices);

  // Run an enumeration to make sure |media_devices_manager_| has the new
  // configuration.
  EXPECT_CALL(*this, MockCallback(_));
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  base::RunLoop run_loop;
  media_devices_manager_->EnumerateDevices(
      devices_to_enumerate,
      base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                     base::Unretained(this), &run_loop));
  run_loop.Run();

  InitializeRenderFrameHost();

  // Add device-change event listener.
  MockMediaDevicesListener listener_video_input;
  MediaDevicesManager::BoolDeviceTypes video_input_devices_to_subscribe;
  video_input_devices_to_subscribe[static_cast<size_t>(
      MediaDeviceType::kMediaVideoInput)] = true;
  media_devices_manager_->SubscribeDeviceChangeNotifications(
      kRenderFrameHostId, video_input_devices_to_subscribe,
      listener_video_input.CreateInterfacePtrAndBind());

  // Expect an OnDevicesChanged event.
  blink::WebMediaDeviceInfoArray notification_video_input;
  EXPECT_CALL(listener_video_input,
              OnDevicesChanged(MediaDeviceType::kMediaVideoInput, _, _))
      .Times(1)
      .WillOnce(SaveArg<1>(&notification_video_input));

  base::RunLoop().RunUntilIdle();

  // Set a new salt and notify MDM.
  salt = "new-device-id-salt";
  FireDevicesChanged(base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);

  EXPECT_EQ(num_video_input_devices, notification_video_input.size());
}

TEST_F(MediaDevicesManagerTest, EnumerateVideoInputFailsOnce) {
  // Inject an UnknownError on the first call to GetDeviceInfosAsync, otherwise
  // fall through to the video_capture_system_.
  EXPECT_CALL(*mock_video_capture_provider_, DoGetDeviceInfosAsync(_, _))
      .Times(kNumCalls)
      .WillOnce(
          [&](VideoCaptureDeviceEnumerationMode,
              VideoCaptureProvider::GetDeviceInfosCallback result_callback) {
            std::move(result_callback)
                .Run(DeviceEnumerationResult::kUnknownError, {});
          })
      .WillRepeatedly(
          [&](VideoCaptureDeviceEnumerationMode enumeration_mode,
              VideoCaptureProvider::GetDeviceInfosCallback result_callback) {
            video_capture_system_->GetDeviceInfosAsync(
                enumeration_mode,
                base::BindOnce(
                    std::move(result_callback),
                    media::mojom::DeviceEnumerationResult::kSuccess));
          });
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo())
      .Times(kNumCalls - 1);

  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_)).Times(0);
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_)).Times(0);
  EXPECT_CALL(*this, MockCallback(_)).Times(kNumCalls);
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  for (int i = 0; i < kNumCalls; i++) {
    base::RunLoop run_loop;
    media_devices_manager_->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                       base::Unretained(this), &run_loop));
    run_loop.Run();
  }
  ExpectVideoEnumerationHistogramCounts(
      {.success_with_devices = kNumCalls - 1, .failures = 1});
  histogram_tester_.ExpectBucketCount(
      base::StrCat({"Media.MediaDevicesManager.VideoDeviceEnumeration.Result",
                    GetDefaultVideoEnumerationModeSuffix()}),
      DeviceEnumerationResult::kUnknownError, 1);
}

TEST_F(MediaDevicesManagerTest, EnumerateVideoInputServiceDroppedRequest) {
  EXPECT_CALL(*mock_video_capture_provider_,
              DoGetDeviceInfosAsync(media::GetDefaultVideoEnumerationMode(), _))
      .WillOnce(testing::WithArg<1>(
          [](VideoCaptureProvider::GetDeviceInfosCallback callback) {
            std::move(callback).Run(
                DeviceEnumerationResult::kErrorCaptureServiceDroppedRequest,
                {});
          }));
  EXPECT_CALL(*this, MockCallback(_));
  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  base::RunLoop run_loop;
  media_devices_manager_->EnumerateDevices(
      devices_to_enumerate,
      base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                     base::Unretained(this), &run_loop));
  run_loop.Run();

  histogram_tester_.ExpectUniqueSample(
      base::StrCat({"Media.MediaDevicesManager.VideoDeviceEnumeration.Result",
                    GetDefaultVideoEnumerationModeSuffix()}),
      DeviceEnumerationResult::kErrorCaptureServiceDroppedRequest, 1);
  ExpectVideoEnumerationHistogramCounts({.failures = 1});
}

TEST_F(MediaDevicesManagerTest,
       EnumerateVideoInputInvalidatedDuringEnumeration) {
  VideoCaptureProvider::GetDeviceInfosCallback saved_callback;
  EXPECT_CALL(*mock_video_capture_provider_, DoGetDeviceInfosAsync(_, _))
      .WillOnce([&](VideoCaptureDeviceEnumerationMode,
                    VideoCaptureProvider::GetDeviceInfosCallback callback) {
        saved_callback = std::move(callback);
      })
      .WillRepeatedly(
          [](VideoCaptureDeviceEnumerationMode,
             VideoCaptureProvider::GetDeviceInfosCallback callback) {});

  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;

  EXPECT_CALL(*this, MockCallback(_));
  base::RunLoop run_loop;
  media_devices_manager_->EnumerateDevices(
      devices_to_enumerate,
      base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                     base::Unretained(this), &run_loop));

  // Simulate an invalidation while GetDeviceInfosAsync is pending.
  media_devices_manager_->OnDevicesChanged(
      base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);

  // Now respond to the pending GetDeviceInfosAsync.
  std::move(saved_callback)
      .Run(DeviceEnumerationResult::kErrorCaptureServiceCrash, {});

  // The client request callback should still be invoked (not hang).
  run_loop.Run();
}

TEST_F(MediaDevicesManagerTest, RegisterUnregisterDispatcherHosts) {
  mojo::Remote<blink::mojom::MediaDevicesDispatcherHost> client1;
  media_devices_manager_->RegisterDispatcherHost(
      std::make_unique<MockMediaDevicesDispatcherHost>(),
      client1.BindNewPipeAndPassReceiver());
  EXPECT_EQ(media_devices_manager_->num_registered_dispatcher_hosts(), 1u);

  mojo::Remote<blink::mojom::MediaDevicesDispatcherHost> client2;
  media_devices_manager_->RegisterDispatcherHost(
      std::make_unique<MockMediaDevicesDispatcherHost>(),
      client2.BindNewPipeAndPassReceiver());
  EXPECT_EQ(media_devices_manager_->num_registered_dispatcher_hosts(), 2u);

  // Closing a pipe deregisters the corresponding dispatcher host.
  client1.reset();
  task_environment_.RunUntilIdle();
  EXPECT_EQ(media_devices_manager_->num_registered_dispatcher_hosts(), 1u);

  // Destroying the MediaDevicesManager disconnects the remaining pipe.
  EXPECT_TRUE(client2.is_connected());
  media_devices_manager_ = nullptr;
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(client2.is_connected());
}

TEST_F(MediaDevicesManagerTest, DevicePropertyChanges) {
  EXPECT_CALL(*audio_manager_, MockGetAudioOutputDeviceNames(_)).Times(0);
  EXPECT_CALL(*audio_manager_, MockGetAudioInputDeviceNames(_)).Times(0);
  EXPECT_CALL(media_devices_manager_client_, StopRemovedInputDevice(_, _));
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));

  std::vector<media::FakeVideoCaptureDeviceSettings> device_config(1);
  device_config[0].device_id = "device_id";
  device_config[0].availability = media::CameraAvailability::kAvailable;

  video_capture_device_factory_->SetToCustomDevicesConfig(device_config);

  // Run an enumeration to make sure |media_devices_manager_| has the new
  // configuration.
  MediaDeviceEnumeration enumeration;
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo());
  EXPECT_CALL(*this, MockCallback(_)).WillRepeatedly(SaveArg<0>(&enumeration));

  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  base::RunLoop run_loop;
  media_devices_manager_->EnumerateDevices(
      devices_to_enumerate,
      base::BindOnce(&MediaDevicesManagerTest::EnumerateCallback,
                     base::Unretained(this), &run_loop));
  run_loop.Run();
  blink::WebMediaDeviceInfoArray& video_devices =
      enumeration[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)];
  EXPECT_EQ(video_devices.size(), 1u);
  EXPECT_EQ(video_devices[0].device_id, device_config[0].device_id);
  EXPECT_EQ(video_devices[0].availability, device_config[0].availability);

  // Add device-change event listener.
  MockMediaDevicesListener listener;
  MediaDevicesManager::BoolDeviceTypes video_input_devices_to_subscribe;
  video_input_devices_to_subscribe[static_cast<size_t>(
      MediaDeviceType::kMediaVideoInput)] = true;
  media_devices_manager_->SubscribeDeviceChangeNotifications(
      kRenderFrameHostId, video_input_devices_to_subscribe,
      listener.CreateInterfacePtrAndBind());

  // Change device availability
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo());
  blink::WebMediaDeviceInfoArray notification_video_input;
  EXPECT_CALL(listener,
              OnDevicesChanged(MediaDeviceType::kMediaVideoInput, _, _))
      .WillOnce(SaveArg<1>(&notification_video_input));

  device_config[0].availability =
      media::CameraAvailability::kUnavailableExclusivelyUsedByOtherApplication;
  video_capture_device_factory_->SetToCustomDevicesConfig(device_config);
  FireDevicesChanged(base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);

  EXPECT_EQ(notification_video_input.size(), device_config.size());
  EXPECT_EQ(notification_video_input[0].availability,
            device_config[0].availability);

  // Change device ID
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo());
  EXPECT_CALL(listener,
              OnDevicesChanged(MediaDeviceType::kMediaVideoInput, _, _))
      .WillOnce(SaveArg<1>(&notification_video_input));

  device_config[0].device_id = "new_device_id";
  video_capture_device_factory_->SetToCustomDevicesConfig(device_config);
  FireDevicesChanged(base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);
  EXPECT_EQ(notification_video_input.size(), 1u);
  // Not expecting equality between the configured device ID and the one in the
  // notification because the notification's device ID is hashed.

  // Change supported formats. Expect no notification.
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo());
  EXPECT_CALL(listener, OnDevicesChanged(_, _, _)).Times(0);
  device_config[0].supported_formats.emplace_back(gfx::Size(100, 100), 10.0f,
                                                  media::PIXEL_FORMAT_I420);
  video_capture_device_factory_->SetToCustomDevicesConfig(device_config);
  FireDevicesChanged(base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);
}

TEST_F(MediaDevicesManagerTest, RelaxedCacheMode) {
  if (!MediaDevicesManager::IsRelaxedCacheFeatureEnabled()) {
    return;
  }

  // Enable the cache, which triggers an initial enumeration.
  EXPECT_CALL(media_devices_manager_client_, InputDevicesChangedUI(_, _));
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo());
  EnableCache(MediaDeviceType::kMediaVideoInput);

  // Fire enough spurious invalidations to make the cache enter relaxed mode.
  // These invalidations trigger enumerations.
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo())
      .Times(MediaDevicesManager::kMaxSpuriousInvalidations);
  for (int i = 0; i < MediaDevicesManager::kMaxSpuriousInvalidations; i++) {
    media_devices_manager_->OnDevicesChanged(
        base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);
    task_environment_.RunUntilIdle();
  }

  // In relaxed mode, invalidations should not trigger enumerations.
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(0);
  media_devices_manager_->OnDevicesChanged(
      base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);
  task_environment_.RunUntilIdle();

  // Move time shortly before the relaxed mode expire time. Invalidations should
  // still not trigger enumerations.
  task_environment_.FastForwardBy(
      MediaDevicesManager::kExpireTimeInRelaxedMode - base::Milliseconds(1));
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo()).Times(0);
  media_devices_manager_->OnDevicesChanged(
      base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);
  task_environment_.RunUntilIdle();

  // Move time shortly past the expiration time of relaxed mode. Invalidations
  // trigger enumerations again.
  task_environment_.FastForwardBy(base::Milliseconds(2));
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo());
  media_devices_manager_->OnDevicesChanged(
      base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);
  task_environment_.RunUntilIdle();
}

TEST_F(MediaDevicesManagerTest, AddAudioDeviceToOriginMap) {
  blink::WebMediaDeviceInfo device_info;
  device_info.device_id = "test_device_id";

  media_devices_manager_->AddAudioDeviceToOriginMap(kRenderFrameHostId,
                                                    device_info);

  // Access the map using the helper function.
  const auto& map = GetAudioDeviceOriginMap();

  auto it = map.find(kRenderFrameHostId);
  ASSERT_NE(it, map.end());
  EXPECT_EQ(it->second.size(), 1u);
  EXPECT_EQ(it->second.begin()->device_id, "test_device_id");
}

#if BUILDFLAG(IS_WIN)
TEST_F(MediaDevicesManagerWinEnumerateWithoutActivationFeatureEnabledTest,
       VideoSubscriptionStartsDevicesOnlyMonitoring) {
  auto system_monitor = std::make_unique<base::SystemMonitor>();
  mock_video_capture_provider_->clear_enumeration_modes();
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo());

  MockMediaDevicesListener listener;
  MediaDevicesManager::BoolDeviceTypes devices_to_subscribe;
  devices_to_subscribe[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  media_devices_manager_->SubscribeDeviceChangeNotifications(
      kRenderFrameHostId, devices_to_subscribe,
      listener.CreateInterfacePtrAndBind());

  ASSERT_TRUE(mock_video_capture_provider_->last_enumeration_mode());
  EXPECT_EQ(*mock_video_capture_provider_->last_enumeration_mode(),
            VideoCaptureDeviceEnumerationMode::kDevicesOnly);
}

class MediaDevicesManagerWinEnumerateWithoutActivationFeatureDisabledTest
    : public MediaDevicesManagerTest {
 public:
  MediaDevicesManagerWinEnumerateWithoutActivationFeatureDisabledTest() {
    scoped_feature_list_.InitFromCommandLine(
        /*enable_features=*/"RunVideoCaptureServiceInBrowserProcess",
        /*disable_features=*/
        "AudioServiceOutOfProcess,WinDeviceEnumerationWithoutActivation");
  }
};

TEST_F(MediaDevicesManagerWinEnumerateWithoutActivationFeatureDisabledTest,
       VideoSubscriptionUsesFullEnumerationWhenFeatureDisabled) {
  auto system_monitor = std::make_unique<base::SystemMonitor>();
  mock_video_capture_provider_->clear_enumeration_modes();
  EXPECT_CALL(*video_capture_device_factory_, MockGetDevicesInfo());

  MockMediaDevicesListener listener;
  MediaDevicesManager::BoolDeviceTypes devices_to_subscribe;
  devices_to_subscribe[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;
  media_devices_manager_->SubscribeDeviceChangeNotifications(
      kRenderFrameHostId, devices_to_subscribe,
      listener.CreateInterfacePtrAndBind());

  ASSERT_TRUE(mock_video_capture_provider_->last_enumeration_mode());
  EXPECT_EQ(*mock_video_capture_provider_->last_enumeration_mode(),
            VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities);
}

TEST_F(MediaDevicesManagerWinEnumerateWithoutActivationFeatureDisabledTest,
       AlwaysEnumeratesWithCapabilities) {
  InitializeRenderFrameHost();
  media_devices_manager_->SetPermissionChecker(
      std::make_unique<MediaDevicesPermissionChecker>(
          /*override_value=*/false));
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaAudioInput, _))
      .Times(1);
  EXPECT_CALL(media_devices_manager_client_,
              InputDevicesChangedUI(MediaDeviceType::kMediaVideoInput, _))
      .Times(1);

  MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
  devices_to_enumerate[static_cast<size_t>(MediaDeviceType::kMediaVideoInput)] =
      true;

  base::RunLoop run_loop;
  media_devices_manager_->HandleEnumerateDevicesRequest(
      render_frame_host_->GetGlobalId(), devices_to_enumerate,
      /*request_video_input_capabilities=*/true,
      /*request_audio_input_capabilities=*/false,
      base::BindLambdaForTesting(
          [&run_loop](const std::vector<blink::WebMediaDeviceInfoArray>&,
                      std::vector<VideoInputDeviceCapabilitiesPtr>,
                      std::vector<AudioInputDeviceCapabilitiesPtr>) {
            run_loop.Quit();
          }));
  run_loop.Run();

  ExpectVideoEnumerationHistogramCounts({.success_with_devices = 1});
  ASSERT_TRUE(mock_video_capture_provider_->last_enumeration_mode());
  EXPECT_EQ(*mock_video_capture_provider_->last_enumeration_mode(),
            VideoCaptureDeviceEnumerationMode::kDevicesWithCapabilities);
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
TEST_F(MediaDevicesManagerTest, VideoSourceProviderTimer) {
  InitVideoCaptureDevicesChangedObserver();

  scoped_feature_list_.Reset();
  scoped_feature_list_
      .InitFromCommandLine(/*enable_features=*/
                           "ReleaseVideoSourceProviderIfNotInUse",
                           /*disable_features=*/"");

  // The timer should not be running initially.
  EXPECT_FALSE(IsDisconnectVideoSourceProviderTimerRunning());

  media_devices_manager_->UpdateVideoCaptureHostsEmptyState(false);
  EXPECT_FALSE(IsDisconnectVideoSourceProviderTimerRunning());

  // With VideoCaptureHosts set is empty, the timer should be started.
  media_devices_manager_->UpdateVideoCaptureHostsEmptyState(true);
  EXPECT_TRUE(IsDisconnectVideoSourceProviderTimerRunning());

  media_devices_manager_->UpdateVideoCaptureHostsEmptyState(false);
  EXPECT_FALSE(IsDisconnectVideoSourceProviderTimerRunning());

  // Add device-change event listeners.
  MockMediaDevicesListener listener_all;
  MediaDevicesManager::BoolDeviceTypes all_devices_to_subscribe;
  all_devices_to_subscribe[static_cast<size_t>(
      MediaDeviceType::kMediaAudioInput)] = true;
  all_devices_to_subscribe[static_cast<size_t>(
      MediaDeviceType::kMediaVideoInput)] = true;
  all_devices_to_subscribe[static_cast<size_t>(
      MediaDeviceType::kMediaAudioOutput)] = true;
  uint32_t subscription_id =
      media_devices_manager_->SubscribeDeviceChangeNotifications(
          kRenderFrameHostId, all_devices_to_subscribe,
          listener_all.CreateInterfacePtrAndBind());
  EXPECT_FALSE(IsDisconnectVideoSourceProviderTimerRunning());

  MockMediaDevicesListener listener_video;
  MediaDevicesManager::BoolDeviceTypes video_devices_to_subscribe;
  video_devices_to_subscribe[static_cast<size_t>(
      MediaDeviceType::kMediaVideoInput)] = true;
  uint32_t video_subscription_id =
      media_devices_manager_->SubscribeDeviceChangeNotifications(
          kRenderFrameHostId, all_devices_to_subscribe,
          listener_video.CreateInterfacePtrAndBind());
  EXPECT_FALSE(IsDisconnectVideoSourceProviderTimerRunning());

  media_devices_manager_->UnsubscribeDeviceChangeNotifications(subscription_id);
  EXPECT_FALSE(IsDisconnectVideoSourceProviderTimerRunning());

  // VideoCaptureHosts set is empty, but subscriptions is not empty, the timer
  // should not be running
  media_devices_manager_->UpdateVideoCaptureHostsEmptyState(true);
  EXPECT_FALSE(IsDisconnectVideoSourceProviderTimerRunning());

  // Both VideoCaptureHosts set and subscriptions are empty, the timer should be
  // running
  media_devices_manager_->UnsubscribeDeviceChangeNotifications(
      video_subscription_id);
  EXPECT_TRUE(IsDisconnectVideoSourceProviderTimerRunning());
}

TEST_F(MediaDevicesManagerTest, StartAndStopMonitoringWithModes) {
  // Adjusting features in order to skip calling
  // VideoCaptureDevicesChangedObserver and AudioServiceDeviceListener in
  // order not to start service processes.
  scoped_feature_list_.Reset();
  scoped_feature_list_
      .InitFromCommandLine(/*enable_features=*/
                           "RunVideoCaptureServiceInBrowserProcess",
                           /*disable_features=*/"AudioServiceOutOfProcess");
  auto system_monitor = std::make_unique<base::SystemMonitor>();

  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaAudioInput),
            MediaDevicesManager::CachePolicy::NO_CACHE);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaAudioOutput),
            MediaDevicesManager::CachePolicy::NO_CACHE);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaVideoInput),
            MediaDevicesManager::CachePolicy::NO_CACHE);

  // Monitor video only.
  media_devices_manager_->StartMonitoringAndPopulateCache(
      /*request_id=*/0,
      MediaDevicesManager::DeviceStartMonitoringMode::kStartVideo);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaAudioInput),
            MediaDevicesManager::CachePolicy::NO_CACHE);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaAudioOutput),
            MediaDevicesManager::CachePolicy::NO_CACHE);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaVideoInput),
            MediaDevicesManager::CachePolicy::SYSTEM_MONITOR);

  // Monitor audio only on top of the video monitoring.
  media_devices_manager_->StartMonitoringAndPopulateCache(
      /*request_id=*/0,
      MediaDevicesManager::DeviceStartMonitoringMode::kStartAudio);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaAudioInput),
            MediaDevicesManager::CachePolicy::SYSTEM_MONITOR);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaAudioOutput),
            MediaDevicesManager::CachePolicy::SYSTEM_MONITOR);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaVideoInput),
            MediaDevicesManager::CachePolicy::SYSTEM_MONITOR);

  // Stop monitoring video only.
  media_devices_manager_->StopMonitoring(
      MediaDevicesManager::DeviceStopMonitoringMode::kStopVideo);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaAudioInput),
            MediaDevicesManager::CachePolicy::SYSTEM_MONITOR);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaAudioOutput),
            MediaDevicesManager::CachePolicy::SYSTEM_MONITOR);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaVideoInput),
            MediaDevicesManager::CachePolicy::NO_CACHE);

  // Stop audio.
  media_devices_manager_->StopMonitoring(
      MediaDevicesManager::DeviceStopMonitoringMode::kStopAudio);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaAudioInput),
            MediaDevicesManager::CachePolicy::NO_CACHE);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaAudioOutput),
            MediaDevicesManager::CachePolicy::NO_CACHE);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaVideoInput),
            MediaDevicesManager::CachePolicy::NO_CACHE);

  // Start audio and video monitoring.
  media_devices_manager_->StartMonitoringAndPopulateCache(
      /*request_id=*/0,
      MediaDevicesManager::DeviceStartMonitoringMode::kStartAudioAndVideo);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaAudioInput),
            MediaDevicesManager::CachePolicy::SYSTEM_MONITOR);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaAudioOutput),
            MediaDevicesManager::CachePolicy::SYSTEM_MONITOR);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaVideoInput),
            MediaDevicesManager::CachePolicy::SYSTEM_MONITOR);

  // Stop audio and video will reset all.
  media_devices_manager_->StopMonitoring(
      MediaDevicesManager::DeviceStopMonitoringMode::kStopAudioAndVideo);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaAudioInput),
            MediaDevicesManager::CachePolicy::NO_CACHE);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaAudioOutput),
            MediaDevicesManager::CachePolicy::NO_CACHE);
  EXPECT_EQ(GetCachePolicy(MediaDeviceType::kMediaVideoInput),
            MediaDevicesManager::CachePolicy::NO_CACHE);
}

TEST_F(MediaDevicesManagerTest, StopMonitoringReleaseVideoChangedObserver) {
  // Tests that VideoCaptureDevicesChangedObserver is released when
  // StopMonitoring is called.
  scoped_feature_list_.Reset();
  scoped_feature_list_
      .InitFromCommandLine(/*enable_features=*/
                           "RunVideoCaptureServiceInBrowserProcess,"
                           "ReleaseVideoSourceProviderIfNotInUse",
                           /*disable_features=*/"AudioServiceOutOfProcess");

  // StopMonitoring will reset VideoChangedObserver as well as its
  // disconnect video source provider timer.
  auto system_monitor = std::make_unique<base::SystemMonitor>();
  media_devices_manager_->StartMonitoringAndPopulateCache(
      /*request_id=*/0,
      MediaDevicesManager::DeviceStartMonitoringMode::kStartVideo);

  // Create VideoCaptureDevicesChangedObserver manually.
  InitVideoCaptureDevicesChangedObserver();
  EXPECT_TRUE(IsVideoCaptureServiceDeviceChangedObserverInitialized());

  // With VideoCaptureHosts set is empty, the timer should be started.
  media_devices_manager_->UpdateVideoCaptureHostsEmptyState(true);
  EXPECT_TRUE(IsDisconnectVideoSourceProviderTimerRunning());

  // StopMonitoring will reset VideoCaptureDevicesChangedObserver and
  // disconnect video source provider timer.
  media_devices_manager_->StopMonitoring(
      MediaDevicesManager::DeviceStopMonitoringMode::kStopVideo);

  EXPECT_FALSE(IsVideoCaptureServiceDeviceChangedObserverInitialized());
  EXPECT_FALSE(IsDisconnectVideoSourceProviderTimerRunning());
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

}  // namespace content

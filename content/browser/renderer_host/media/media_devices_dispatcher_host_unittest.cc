// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/media/media_devices_dispatcher_host.h"

#include <stddef.h>

#include <algorithm>
#include <memory>
#include <queue>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "content/browser/bad_message.h"
#include "content/browser/media/media_devices_permission_checker.h"
#include "content/browser/renderer_host/media/audio_output_authorization_handler.h"
#include "content/browser/renderer_host/media/fake_video_capture_provider.h"
#include "content/browser/renderer_host/media/in_process_video_capture_provider.h"
#include "content/browser/renderer_host/media/media_stream_manager.h"
#include "content/browser/renderer_host/media/media_stream_ui_proxy.h"
#include "content/browser/renderer_host/media/mock_preferred_audio_output_device_manager.h"
#include "content/browser/renderer_host/media/preferred_audio_output_device_manager.h"
#include "content/browser/renderer_host/media/video_capture_manager.h"
#include "content/browser/renderer_host/media/video_capture_provider_switcher.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "content/test/test_web_contents.h"
#include "media/audio/audio_device_description.h"
#include "media/audio/audio_system_impl.h"
#include "media/audio/mock_audio_manager.h"
#include "media/audio/test_audio_thread.h"
#include "media/base/audio_parameters.h"
#include "media/base/media_switches.h"
#include "media/base/output_device_info.h"
#include "media/capture/video/fake_video_capture_device_factory.h"
#include "media/capture/video/video_capture_system_impl.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/system/functions.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/media/capture_handle_config.mojom.h"
#include "url/origin.h"

using blink::mojom::MediaDeviceType;
using testing::_;
using testing::SaveArg;

namespace content {

namespace {

const size_t kNumFakeVideoDevices = 3;
const char kNormalVideoDeviceID[] = "/dev/video0";
const char kNoFormatsVideoDeviceID[] = "/dev/video1";
const char kZeroResolutionVideoDeviceID[] = "/dev/video2";
const char* const kDefaultVideoDeviceID = kZeroResolutionVideoDeviceID;
const char kDefaultAudioDeviceID[] = "fake_audio_input_2";
const char kHashedDeviceId[] =
    "6e8234b71bf42fc1be87430dd3305da590577819e2bacef805b2cab540fd291e";
const char kRawDeviceId[] = "Speaker (High Definition Audio)";

void PhysicalDevicesEnumerated(base::OnceClosure quit_closure,
                               MediaDeviceEnumeration* out,
                               const MediaDeviceEnumeration& enumeration) {
  *out = enumeration;
  std::move(quit_closure).Run();
}

class MockMediaDevicesListener : public blink::mojom::MediaDevicesListener {
 public:
  MockMediaDevicesListener() = default;

  MOCK_METHOD3(OnDevicesChanged,
               void(MediaDeviceType,
                    const blink::WebMediaDeviceInfoArray&,
                    bool));

  mojo::PendingRemote<blink::mojom::MediaDevicesListener>
  CreatePendingRemoteAndBind() {
    mojo::PendingRemote<blink::mojom::MediaDevicesListener> listener;
    receivers_.Add(this, listener.InitWithNewPipeAndPassReceiver());
    return listener;
  }

 private:
  mojo::ReceiverSet<blink::mojom::MediaDevicesListener> receivers_;
};

std::u16string MaxLengthCaptureHandle() {
  static_assert(sizeof(std::u16string::value_type) == 2, "");
  std::u16string maxHandle = u"0123456789abcdef";  // 16 characters.
  maxHandle.reserve(1024);
  while (maxHandle.length() < 1024) {
    maxHandle += maxHandle;
  }
  CHECK_EQ(maxHandle.length(), 1024u) << "Malformed test.";
  return maxHandle;
}

class FakeContentBrowserClient : public ContentBrowserClient {
 public:
  FakeContentBrowserClient() = default;

  void PreferenceRankAudioDeviceInfos(
      BrowserContext* browser_context,
      blink::WebMediaDeviceInfoArray& infos) override {
    PreferenceRankDeviceInfos(browser_context, kDefaultAudioDeviceID, infos);
  }

  void PreferenceRankVideoDeviceInfos(
      BrowserContext* browser_context,
      blink::WebMediaDeviceInfoArray& infos) override {
    PreferenceRankDeviceInfos(browser_context, kDefaultVideoDeviceID, infos);
  }

  void set_expected_browser_context(BrowserContext* browser_context) {
    expected_browser_context_ = browser_context;
  }

 private:
  void PreferenceRankDeviceInfos(BrowserContext* browser_context,
                                 const std::string& default_device_id,
                                 blink::WebMediaDeviceInfoArray& infos) {
    CHECK(expected_browser_context_ == browser_context);
    const auto iter = std::find_if(infos.begin(), infos.end(),
                                   [default_device_id](const auto& info) {
                                     return info.device_id == default_device_id;
                                   });
    CHECK(iter < infos.end());
    auto default_device = *iter;
    infos.erase(iter);
    infos.insert(infos.begin(), default_device);
  }

  raw_ptr<BrowserContext> expected_browser_context_;
};

}  // namespace

class MockAudioOutputAuthorizationHandler
    : public AudioOutputAuthorizationHandler {
 public:
  MockAudioOutputAuthorizationHandler(
      MediaStreamManager* media_stream_manager,
      GlobalRenderFrameHostId render_frame_host_id)
      : AudioOutputAuthorizationHandler(/*media::AudioSystem*=*/nullptr,
                                        media_stream_manager,
                                        render_frame_host_id) {}
  ~MockAudioOutputAuthorizationHandler() override = default;
  MOCK_METHOD(void,
              RequestDeviceAuthorization,
              (const base::UnguessableToken&,
               const std::string&,
               AudioOutputAuthorizationHandler::AuthorizationCompletedCallback),
              (const, override));
};

class MediaDevicesDispatcherHostTest
    : public testing::TestWithParam<std::string> {
 public:
  MediaDevicesDispatcherHostTest()
      : task_environment_(content::BrowserTaskEnvironment::IO_MAINLOOP),
        origin_(url::Origin::Create(GURL(GetParam()))) {

    // Make sure we use fake devices to avoid long delays.
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        switches::kUseFakeDeviceForMediaStream);
    audio_manager_ = std::make_unique<media::MockAudioManager>(
        std::make_unique<media::TestAudioThread>());
    audio_system_ =
        std::make_unique<media::AudioSystemImpl>(audio_manager_.get());

    auto video_capture_device_factory =
        std::make_unique<media::FakeVideoCaptureDeviceFactory>();
    video_capture_device_factory_ = video_capture_device_factory.get();
    auto fake_video_capture_provider =
        std::make_unique<FakeVideoCaptureProvider>(
            std::move(video_capture_device_factory));
    auto screencapture_video_capture_provider =
        InProcessVideoCaptureProvider::CreateInstanceForScreenCapture(
            base::SingleThreadTaskRunner::GetCurrentDefault());
    auto video_capture_provider_switcher =
        std::make_unique<VideoCaptureProviderSwitcher>(
            std::move(fake_video_capture_provider),
            std::move(screencapture_video_capture_provider));

    media_stream_manager_ = std::make_unique<MediaStreamManager>(
        audio_system_.get(), std::move(video_capture_provider_switcher));

    InitializeRenderFrameHost();
    host_ = std::make_unique<MediaDevicesDispatcherHost>(
        render_frame_host_->GetMainFrame()->GetGlobalFrameToken(),
        render_frame_host_->GetGlobalId(), media_stream_manager_.get(),
        true /* is_outermost_main_frame */);
    media_stream_manager_->media_devices_manager()
        ->set_get_salt_and_origin_cb_for_testing(base::BindRepeating(
            &MediaDevicesDispatcherHostTest::GetSaltAndOrigin,
            base::Unretained(this)));
    host_->SetBadMessageCallbackForTesting(
        base::BindRepeating(&MediaDevicesDispatcherHostTest::MockOnBadMessage,
                            base::Unretained(this)));
    host_->SetCaptureHandleConfigCallbackForTesting(base::BindRepeating(
        &MediaDevicesDispatcherHostTest::OnCaptureHandleConfigAccepted,
        base::Unretained(this)));

    host_->SetAuthorizationForTesting(base::BindRepeating(
        &MediaDevicesDispatcherHostTest::CreateAuthorizationHandler,
        base::Unretained(this)));
  }
  ~MediaDevicesDispatcherHostTest() override {
    audio_manager_->Shutdown();
    EXPECT_FALSE(expected_set_capture_handle_config_);
    browser_client_.set_expected_browser_context(nullptr);
  }

  void SetUp() override {
    SetBrowserClientForTesting(&browser_client_);
    browser_client_.set_expected_browser_context(&browser_context_);
    std::vector<media::FakeVideoCaptureDeviceSettings> fake_video_devices(
        kNumFakeVideoDevices);
    // A regular video device
    fake_video_devices[0].device_id = kNormalVideoDeviceID;
    fake_video_devices[0].supported_formats = {
        {gfx::Size(640, 480), 30.0, media::PIXEL_FORMAT_I420},
        {gfx::Size(800, 600), 30.0, media::PIXEL_FORMAT_I420},
        {gfx::Size(1020, 780), 30.0, media::PIXEL_FORMAT_I420},
        {gfx::Size(1920, 1080), 20.0, media::PIXEL_FORMAT_I420},
    };
    expected_video_capture_formats_ = {
        media::VideoCaptureFormat(gfx::Size(640, 480), 30.0,
                                  media::PIXEL_FORMAT_I420),
        media::VideoCaptureFormat(gfx::Size(800, 600), 30.0,
                                  media::PIXEL_FORMAT_I420),
        media::VideoCaptureFormat(gfx::Size(1020, 780), 30.0,
                                  media::PIXEL_FORMAT_I420),
        media::VideoCaptureFormat(gfx::Size(1920, 1080), 20.0,
                                  media::PIXEL_FORMAT_I420)};
    // A video device that does not report any formats
    fake_video_devices[1].device_id = kNoFormatsVideoDeviceID;
    ASSERT_TRUE(fake_video_devices[1].supported_formats.empty());
    // A video device that reports a 0x0 resolution.
    fake_video_devices[2].device_id = kZeroResolutionVideoDeviceID;
    fake_video_devices[2].supported_formats = {
        {gfx::Size(0, 0), 0.0, media::PIXEL_FORMAT_I420},
    };
    video_capture_device_factory_->SetToCustomDevicesConfig(fake_video_devices);

    base::RunLoop run_loop;
    MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
    devices_to_enumerate[static_cast<size_t>(
        MediaDeviceType::kMediaAudioInput)] = true;
    devices_to_enumerate[static_cast<size_t>(
        MediaDeviceType::kMediaVideoInput)] = true;
    devices_to_enumerate[static_cast<size_t>(
        MediaDeviceType::kMediaAudioOutput)] = true;
    media_stream_manager_->media_devices_manager()
        ->SetVideoEnumerationModeToDevicesWithCapabilities();
    media_stream_manager_->media_devices_manager()->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&PhysicalDevicesEnumerated, run_loop.QuitClosure(),
                       &physical_devices_));
    run_loop.Run();

    ASSERT_GT(physical_devices_[static_cast<size_t>(
                                    MediaDeviceType::kMediaAudioInput)]
                  .size(),
              0u);
    ASSERT_GT(physical_devices_[static_cast<size_t>(
                                    MediaDeviceType::kMediaVideoInput)]
                  .size(),
              0u);
    ASSERT_GT(physical_devices_[static_cast<size_t>(
                                    MediaDeviceType::kMediaAudioOutput)]
                  .size(),
              0u);
  }

  MOCK_METHOD1(
      UniqueOriginCallback,
      void(const std::vector<std::vector<blink::WebMediaDeviceInfo>>&));
  MOCK_METHOD1(
      ValidOriginCallback,
      void(const std::vector<std::vector<blink::WebMediaDeviceInfo>>&));
  MOCK_METHOD0(MockVideoInputCapabilitiesCallback, void());
  MOCK_METHOD0(MockAudioInputCapabilitiesCallback, void());
  MOCK_METHOD0(MockAllVideoInputDeviceFormatsCallback, void());
  MOCK_METHOD0(MockAvailableVideoInputDeviceFormatsCallback, void());
  MOCK_METHOD2(MockOnBadMessage,
               void(ChildProcessId, bad_message::BadMessageReason));

  void OnCaptureHandleConfigAccepted(
      ChildProcessId render_process_id,
      int render_frame_id,
      blink::mojom::CaptureHandleConfigPtr config) {
    ASSERT_TRUE(expected_set_capture_handle_config_.has_value());

    EXPECT_EQ(render_process_id,
              expected_set_capture_handle_config_->render_process_id);
    EXPECT_EQ(render_frame_id,
              expected_set_capture_handle_config_->render_frame_id);
    EXPECT_EQ(config, expected_set_capture_handle_config_->config);

    expected_set_capture_handle_config_ = std::nullopt;
  }

  void ExpectOnCaptureHandleConfigAccepted(
      ChildProcessId render_process_id,
      int render_frame_id,
      blink::mojom::CaptureHandleConfigPtr config) {
    ASSERT_FALSE(expected_set_capture_handle_config_);
    expected_set_capture_handle_config_.emplace();
    expected_set_capture_handle_config_->render_process_id = render_process_id;
    expected_set_capture_handle_config_->render_frame_id = render_frame_id;
    expected_set_capture_handle_config_->config = std::move(config);
  }

  void ExpectVideoCaptureFormats(
      const std::vector<media::VideoCaptureFormat>& formats) {
    expected_video_capture_formats_ = formats;
  }

  void VideoInputCapabilitiesCallback(
      std::vector<blink::mojom::VideoInputDeviceCapabilitiesPtr> capabilities) {
    MockVideoInputCapabilitiesCallback();
    base::test::TestFuture<const MediaDeviceSaltAndOrigin&> future;
    GetMediaDeviceSaltAndOrigin(GlobalRenderFrameHostId(-1, -1),
                                future.GetCallback());
    MediaDeviceSaltAndOrigin salt_and_origin = future.Get();
    std::string expected_first_device_id =
        GetHMACForRawMediaDeviceID(salt_and_origin, kDefaultVideoDeviceID);
    EXPECT_EQ(kNumFakeVideoDevices, capabilities.size());
    EXPECT_EQ(expected_first_device_id, capabilities[0]->device_id);
    for (const auto& capability : capabilities) {
      // Always expect at least one format
      EXPECT_GT(capability->formats.size(), 1u);
      for (auto& format : capability->formats) {
        EXPECT_GE(format.frame_size.width(), 1);
        EXPECT_GE(format.frame_size.height(), 1);
        EXPECT_GE(format.frame_rate, 0.0);
      }
    }
  }

  void VideoInputCapabilitiesUniqueOriginCallback(
      std::vector<blink::mojom::VideoInputDeviceCapabilitiesPtr> capabilities) {
    MockVideoInputCapabilitiesCallback();
    EXPECT_EQ(0U, capabilities.size());
  }

  void AudioInputCapabilitiesCallback(
      std::vector<blink::mojom::AudioInputDeviceCapabilitiesPtr> capabilities) {
    MockAudioInputCapabilitiesCallback();
    // MediaDevicesManager always returns 3 fake audio input devices.
    const size_t kNumExpectedEntries = 3;
    EXPECT_EQ(kNumExpectedEntries, capabilities.size());
    base::test::TestFuture<const MediaDeviceSaltAndOrigin&> future;
    GetMediaDeviceSaltAndOrigin(GlobalRenderFrameHostId(-1, -1),
                                future.GetCallback());
    MediaDeviceSaltAndOrigin salt_and_origin = future.Get();
    std::string expected_first_device_id =
        GetHMACForRawMediaDeviceID(salt_and_origin, kDefaultAudioDeviceID);
    EXPECT_EQ(expected_first_device_id, capabilities[0]->device_id);
    for (const auto& capability : capabilities)
      EXPECT_TRUE(capability->parameters.IsValid());
  }

  void AllVideoInputDeviceFormatsCallback(
      const std::vector<media::VideoCaptureFormat>& formats) {
    MockAllVideoInputDeviceFormatsCallback();
    EXPECT_GT(formats.size(), 0U);
    for (const auto& format : formats) {
      EXPECT_GT(format.frame_size.GetArea(), 0);
      EXPECT_GE(format.frame_rate, 0.0);
    }
  }

  void AvailableVideoInputDeviceFormatsCallback(
      const std::vector<media::VideoCaptureFormat>& formats) {
    MockAvailableVideoInputDeviceFormatsCallback();
    EXPECT_EQ(formats, expected_video_capture_formats_);
  }

  std::unique_ptr<AudioOutputAuthorizationHandler>
  CreateAuthorizationHandler() {
    EXPECT_TRUE(mock_authorization_handler_);
    return std::move(mock_authorization_handler_);
  }

 protected:
  void DevicesEnumerated(
      base::OnceClosure closure_after,
      const std::vector<std::vector<blink::WebMediaDeviceInfo>>& devices,
      std::vector<blink::mojom::VideoInputDeviceCapabilitiesPtr>
          video_input_capabilities,
      std::vector<blink::mojom::AudioInputDeviceCapabilitiesPtr>
          audio_input_capabilities) {
    enumerated_devices_ = devices;
    std::move(closure_after).Run();
  }

  void EnumerateDevicesAndWaitForResult(bool enumerate_audio_input,
                                        bool enumerate_video_input,
                                        bool enumerate_audio_output,
                                        bool permission_override_value = true) {
    media_stream_manager_->media_devices_manager()->SetPermissionChecker(
        std::make_unique<MediaDevicesPermissionChecker>(
            permission_override_value));
    base::RunLoop run_loop;
    host_->EnumerateDevices(
        enumerate_audio_input, enumerate_video_input, enumerate_audio_output,
        false, false,
        base::BindOnce(&MediaDevicesDispatcherHostTest::DevicesEnumerated,
                       base::Unretained(this), run_loop.QuitClosure()));
    run_loop.Run();

    EXPECT_FALSE(enumerated_devices_.empty());
    if (enumerate_audio_input)
      EXPECT_FALSE(enumerated_devices_[static_cast<size_t>(
                                           MediaDeviceType::kMediaAudioInput)]
                       .empty());
    if (enumerate_video_input)
      EXPECT_FALSE(enumerated_devices_[static_cast<size_t>(
                                           MediaDeviceType::kMediaVideoInput)]
                       .empty());
    if (enumerate_audio_output)
      EXPECT_FALSE(enumerated_devices_[static_cast<size_t>(
                                           MediaDeviceType::kMediaAudioOutput)]
                       .empty());

    EXPECT_FALSE(DoesContainRawIds(enumerated_devices_));
    EXPECT_EQ(DoesEveryDeviceMapToRawId(enumerated_devices_),
              permission_override_value);
  }

  bool DoesContainRawIds(
      const std::vector<std::vector<blink::WebMediaDeviceInfo>>& enumeration) {
    for (size_t i = 0;
         i < static_cast<size_t>(MediaDeviceType::kNumMediaDeviceTypes); ++i) {
      for (const auto& device_info : enumeration[i]) {
        for (const auto& raw_device_info : physical_devices_[i]) {
          // Skip default and communications audio devices, whose IDs are not
          // translated.
          if (device_info.device_id ==
                  media::AudioDeviceDescription::kDefaultDeviceId ||
              device_info.device_id ==
                  media::AudioDeviceDescription::kCommunicationsDeviceId) {
            continue;
          }
          if (device_info.device_id == raw_device_info.device_id)
            return true;
        }
      }
    }
    return false;
  }

  bool DoesEveryDeviceMapToRawId(
      const std::vector<std::vector<blink::WebMediaDeviceInfo>>& enumeration) {
    base::test::TestFuture<const MediaDeviceSaltAndOrigin&> future;
    GetMediaDeviceSaltAndOrigin(GlobalRenderFrameHostId(-1, -1),
                                future.GetCallback());
    MediaDeviceSaltAndOrigin salt_and_origin = future.Get();
    for (size_t i = 0;
         i < static_cast<size_t>(MediaDeviceType::kNumMediaDeviceTypes); ++i) {
      for (const auto& device_info : enumeration[i]) {
        bool found_match = false;
        for (const auto& raw_device_info : physical_devices_[i]) {
          if (DoesRawMediaDeviceIDMatchHMAC(salt_and_origin,
                                            device_info.device_id,
                                            raw_device_info.device_id)) {
            EXPECT_FALSE(found_match);
            found_match = true;
          }
        }
        if (!found_match) {
          return false;
        }
      }
    }
    return true;
  }

  // Returns true if all devices have labels, false otherwise.
  bool DoesContainLabels(const blink::WebMediaDeviceInfoArray& device_infos) {
    for (const auto& device_info : device_infos) {
      if (device_info.label.empty())
        return false;
    }
    return true;
  }

  // Returns true if all devices have labels, false otherwise.
  bool DoesContainLabels(
      const std::vector<blink::WebMediaDeviceInfoArray>& enumeration) {
    for (const auto& device_infos : enumeration) {
      if (!DoesContainLabels(device_infos))
        return false;
    }
    return true;
  }

  // Returns true if no devices have labels, false otherwise.
  bool DoesNotContainLabels(
      const blink::WebMediaDeviceInfoArray& device_infos) {
    for (const auto& device_info : device_infos) {
      if (!device_info.label.empty())
        return false;
    }
    return true;
  }

  // Returns true if no devices have labels, false otherwise.
  bool DoesNotContainLabels(
      const std::vector<std::vector<blink::WebMediaDeviceInfo>>& enumeration) {
    for (const auto& device_infos : enumeration) {
      if (!DoesNotContainLabels(device_infos))
        return false;
    }
    return true;
  }

  std::string TranslateHMACToRawId(const std::string& hmac_device_id) {
    base::test::TestFuture<const MediaDeviceSaltAndOrigin&> salt_future;
    GetMediaDeviceSaltAndOrigin(GlobalRenderFrameHostId(-1, -1),
                                salt_future.GetCallback());
    MediaDeviceSaltAndOrigin salt_and_origin = salt_future.Get();

    base::test::TestFuture<const std::optional<std::string>&> translate_future;
    GetRawDeviceIDForMediaDeviceHMAC(
        MediaDeviceType::kMediaAudioOutput, salt_and_origin, hmac_device_id,
        base::SequencedTaskRunner::GetCurrentDefault(),
        translate_future.GetCallback());
    std::optional<std::string> raw_device_id = translate_future.Get();

    CHECK(raw_device_id.has_value());
    return *raw_device_id;
  }

  void EnumerateAudioOutputDevicesAndWaitForResult(
      bool permission_override_value = true) {
    media_stream_manager_->media_devices_manager()->SetPermissionChecker(
        std::make_unique<MediaDevicesPermissionChecker>(
            permission_override_value));
    base::RunLoop run_loop;
    host_->EnumerateDevices(
        /*request_audio_input=*/false, /*request_video_input=*/false,
        /*request_audio_output=*/true,
        /*request_video_input_capabilities=*/false,
        /*request_audio_input_capabilities=*/false,
        base::BindOnce(&MediaDevicesDispatcherHostTest::DevicesEnumerated,
                       base::Unretained(this), run_loop.QuitClosure()));
    run_loop.Run();
  }

  void SubscribeAndWaitForResult(bool has_permission) {
    media_stream_manager_->media_devices_manager()->SetPermissionChecker(
        std::make_unique<MediaDevicesPermissionChecker>(has_permission));
    MockMediaDevicesListener device_change_listener;
    for (size_t i = 0;
         i < static_cast<size_t>(MediaDeviceType::kNumMediaDeviceTypes); ++i) {
      MediaDeviceType type = static_cast<MediaDeviceType>(i);
      host_->AddMediaDevicesListener(
          type == MediaDeviceType::kMediaAudioInput,
          type == MediaDeviceType::kMediaVideoInput,
          type == MediaDeviceType::kMediaAudioOutput,
          device_change_listener.CreatePendingRemoteAndBind());
      blink::WebMediaDeviceInfoArray changed_devices;
      EXPECT_CALL(device_change_listener,
                  OnDevicesChanged(type, _, has_permission))
          .WillRepeatedly(SaveArg<1>(&changed_devices));

      // Simulate device-change notification
      media_stream_manager_->media_devices_manager()->OnDevicesChanged(
          base::SystemMonitor::DEVTYPE_AUDIO);
      media_stream_manager_->media_devices_manager()->OnDevicesChanged(
          base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);
      base::RunLoop().RunUntilIdle();

      if (has_permission)
        EXPECT_TRUE(DoesContainLabels(changed_devices));
      else
        EXPECT_TRUE(DoesNotContainLabels(changed_devices));
    }
  }

  void GetSaltAndOrigin(GlobalRenderFrameHostId /* render_frame_host_id */,
                        MediaDeviceSaltAndOriginCallback callback) {
    GetMediaDeviceSaltAndOrigin(GlobalRenderFrameHostId(-1, -1),
                                std::move(callback));
  }

  void SetAuthorizationHandler(
      std::unique_ptr<AudioOutputAuthorizationHandler> authorization_handler) {
    mock_authorization_handler_ = std::move(authorization_handler);
  }

  void InitializeRenderFrameHost() {
    web_contents_ = TestWebContents::Create(
        &browser_context_, SiteInstanceImpl::Create(&browser_context_));
    render_frame_host_ = web_contents_->GetPrimaryMainFrame();
  }

  std::unique_ptr<media::AudioManager> audio_manager_;
  std::unique_ptr<media::AudioSystem> audio_system_;

  // The order of these members is important on teardown:
  // MediaDevicesDispatcherHost expects to be destroyed on the IO thread while
  // MediaStreamManager expects to be destroyed after the IO thread has been
  // uninitialized.
  std::unique_ptr<MediaStreamManager> media_stream_manager_;
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<MediaDevicesDispatcherHost> host_;

  raw_ptr<media::FakeVideoCaptureDeviceFactory> video_capture_device_factory_;
  MediaDeviceEnumeration physical_devices_;
  url::Origin origin_;

  std::vector<blink::WebMediaDeviceInfoArray> enumerated_devices_;

  struct ExpectedCaptureHandleConfig {
    ChildProcessId render_process_id;
    int render_frame_id;
    blink::mojom::CaptureHandleConfigPtr config;
  };
  std::optional<ExpectedCaptureHandleConfig>
      expected_set_capture_handle_config_;
  std::vector<media::VideoCaptureFormat> expected_video_capture_formats_;
  RenderViewHostTestEnabler rvh_test_enabler_;
  FakeContentBrowserClient browser_client_;
  TestBrowserContext browser_context_;
  std::unique_ptr<TestWebContents> web_contents_;
  std::unique_ptr<AudioOutputAuthorizationHandler> mock_authorization_handler_;
  raw_ptr<TestRenderFrameHost> render_frame_host_;
};

TEST_P(MediaDevicesDispatcherHostTest, EnumerateAudioInputDevices) {
  EnumerateDevicesAndWaitForResult(true, false, false);
  EXPECT_TRUE(DoesContainLabels(enumerated_devices_));
}

TEST_P(MediaDevicesDispatcherHostTest, EnumerateVideoInputDevices) {
  EnumerateDevicesAndWaitForResult(false, true, false);
  EXPECT_TRUE(DoesContainLabels(enumerated_devices_));
}

TEST_P(MediaDevicesDispatcherHostTest, EnumerateAudioOutputDevices) {
  EnumerateDevicesAndWaitForResult(false, false, true);
  EXPECT_TRUE(DoesContainLabels(enumerated_devices_));
}

TEST_P(MediaDevicesDispatcherHostTest, EnumerateAllDevices) {
  EnumerateDevicesAndWaitForResult(true, true, true);
  EXPECT_TRUE(DoesContainLabels(enumerated_devices_));
}

TEST_P(MediaDevicesDispatcherHostTest, EnumerateAudioInputDevicesNoAccess) {
  EnumerateDevicesAndWaitForResult(true, false, false, false);
  EXPECT_TRUE(DoesNotContainLabels(enumerated_devices_));
}

TEST_P(MediaDevicesDispatcherHostTest, EnumerateVideoInputDevicesNoAccess) {
  EnumerateDevicesAndWaitForResult(false, true, false, false);
  EXPECT_TRUE(DoesNotContainLabels(enumerated_devices_));
}

TEST_P(MediaDevicesDispatcherHostTest, EnumerateAudioOutputDevicesNoAccess) {
  EnumerateDevicesAndWaitForResult(false, false, true, false);
  EXPECT_TRUE(DoesNotContainLabels(enumerated_devices_));
}

TEST_P(MediaDevicesDispatcherHostTest, EnumerateAllDevicesNoAccess) {
  EnumerateDevicesAndWaitForResult(true, true, true, false);
  EXPECT_TRUE(DoesNotContainLabels(enumerated_devices_));
}

TEST_P(MediaDevicesDispatcherHostTest,
       EnumerateAuthorizedAudioOutputDeviceAndNoAudioInputPermission) {
  constexpr size_t kAudioOutputDeviceIndex =
      static_cast<size_t>(MediaDeviceType::kMediaAudioOutput);

  EnumerateAudioOutputDevicesAndWaitForResult(
      /*permission_override_value=*/false);
  EXPECT_EQ(enumerated_devices_[kAudioOutputDeviceIndex].size(), 1u);
  EXPECT_TRUE(
      enumerated_devices_[kAudioOutputDeviceIndex][0].device_id.empty());

  EnumerateAudioOutputDevicesAndWaitForResult(
      /*permission_override_value=*/true);
  // Get an existing device from a full enumeration of output devices and
  // authorize it individually by adding it to the map. Use the last device to
  // ensure it is not the default device, which is always authorized.
  ASSERT_TRUE(!enumerated_devices_.empty());
  auto hmac_device_info = enumerated_devices_[kAudioOutputDeviceIndex].back();
  EXPECT_FALSE(hmac_device_info.device_id.empty());
  EXPECT_FALSE(hmac_device_info.label.empty());
  EXPECT_FALSE(media::AudioDeviceDescription::IsDefaultDevice(
      hmac_device_info.device_id));

  auto raw_device_info = hmac_device_info;
  raw_device_info.device_id = TranslateHMACToRawId(raw_device_info.device_id);

  media_stream_manager_->media_devices_manager()->AddAudioDeviceToOriginMap(
      render_frame_host_->GetGlobalId(), raw_device_info);

  EnumerateAudioOutputDevicesAndWaitForResult(
      /*permission_override_value=*/false);
  const auto& audio_output_devices =
      enumerated_devices_[kAudioOutputDeviceIndex];

  ASSERT_EQ(audio_output_devices.size(), 1u);
  EXPECT_EQ(audio_output_devices[0].device_id, hmac_device_info.device_id);
  EXPECT_EQ(audio_output_devices[0].label, hmac_device_info.label);
}

TEST_P(MediaDevicesDispatcherHostTest,
       EnumerateTwoAuthorizedAudioOutputDevicesAndNoAudioInputPermission) {
  constexpr size_t kAudioOutputDeviceIndex =
      static_cast<size_t>(MediaDeviceType::kMediaAudioOutput);

  EnumerateAudioOutputDevicesAndWaitForResult(
      /*permission_override_value=*/true);

  ASSERT_GE(enumerated_devices_[kAudioOutputDeviceIndex].size(), 3u);
  auto hmac_device_info1 = enumerated_devices_[kAudioOutputDeviceIndex][1];
  auto hmac_device_info2 = enumerated_devices_[kAudioOutputDeviceIndex][2];
  EXPECT_FALSE(hmac_device_info1.device_id.empty());
  EXPECT_FALSE(hmac_device_info2.device_id.empty());
  EXPECT_NE(hmac_device_info1.device_id, hmac_device_info2.device_id);

  auto raw_device_info1 = hmac_device_info1;
  raw_device_info1.device_id = TranslateHMACToRawId(raw_device_info1.device_id);
  auto raw_device_info2 = hmac_device_info2;
  raw_device_info2.device_id = TranslateHMACToRawId(raw_device_info2.device_id);

  // Authorize both devices by adding them to the map.
  media_stream_manager_->media_devices_manager()->AddAudioDeviceToOriginMap(
      render_frame_host_->GetGlobalId(), raw_device_info1);
  media_stream_manager_->media_devices_manager()->AddAudioDeviceToOriginMap(
      render_frame_host_->GetGlobalId(), raw_device_info2);

  // Enumerate again without permissions.
  EnumerateAudioOutputDevicesAndWaitForResult(
      /*permission_override_value=*/false);
  const auto& audio_output_devices =
      enumerated_devices_[kAudioOutputDeviceIndex];

  // Verify that both added devices are present and only those.
  ASSERT_EQ(audio_output_devices.size(), 2u);

  EXPECT_TRUE(std::ranges::contains(audio_output_devices, hmac_device_info1));
  EXPECT_TRUE(std::ranges::contains(audio_output_devices, hmac_device_info2));
}

TEST_P(MediaDevicesDispatcherHostTest, SubscribeDeviceChange) {
  SubscribeAndWaitForResult(true);
}

TEST_P(MediaDevicesDispatcherHostTest, SubscribeDeviceChangeNoAccess) {
  SubscribeAndWaitForResult(false);
}

TEST_P(MediaDevicesDispatcherHostTest, GetVideoInputCapabilities) {
  base::RunLoop run_loop;
  EXPECT_CALL(*this, MockVideoInputCapabilitiesCallback())
      .WillOnce([&run_loop]() { run_loop.Quit(); });
  host_->GetVideoInputCapabilities(base::BindOnce(
      &MediaDevicesDispatcherHostTest::VideoInputCapabilitiesCallback,
      base::Unretained(this)));
  run_loop.Run();
}

TEST_P(MediaDevicesDispatcherHostTest, GetAudioInputCapabilities) {
  base::RunLoop run_loop;
  EXPECT_CALL(*this, MockAudioInputCapabilitiesCallback())
      .WillOnce([&run_loop]() { run_loop.Quit(); });
  host_->GetAudioInputCapabilities(base::BindOnce(
      &MediaDevicesDispatcherHostTest::AudioInputCapabilitiesCallback,
      base::Unretained(this)));
  run_loop.Run();
}

TEST_P(MediaDevicesDispatcherHostTest, GetAllVideoInputDeviceFormats) {
  base::RunLoop run_loop;
  EXPECT_CALL(*this, MockAllVideoInputDeviceFormatsCallback())
      .WillOnce([&run_loop]() { run_loop.Quit(); });
  base::test::TestFuture<const MediaDeviceSaltAndOrigin&> future;
  GetMediaDeviceSaltAndOrigin(GlobalRenderFrameHostId(-1, -1),
                              future.GetCallback());
  MediaDeviceSaltAndOrigin salt_and_origin = future.Get();
  host_->GetAllVideoInputDeviceFormats(
      GetHMACForRawMediaDeviceID(salt_and_origin, kDefaultVideoDeviceID),
      base::BindOnce(
          &MediaDevicesDispatcherHostTest::AllVideoInputDeviceFormatsCallback,
          base::Unretained(this)));
  run_loop.Run();
}

TEST_P(MediaDevicesDispatcherHostTest, GetAvailableVideoInputDeviceFormats) {
  base::RunLoop run_loop;
  EXPECT_CALL(*this, MockAvailableVideoInputDeviceFormatsCallback())
      .WillOnce([&run_loop]() { run_loop.Quit(); });
  base::test::TestFuture<const MediaDeviceSaltAndOrigin&> future;
  GetMediaDeviceSaltAndOrigin(GlobalRenderFrameHostId(-1, -1),
                              future.GetCallback());
  MediaDeviceSaltAndOrigin salt_and_origin = future.Get();
  host_->GetAvailableVideoInputDeviceFormats(
      GetHMACForRawMediaDeviceID(salt_and_origin, kNormalVideoDeviceID),
      base::BindOnce(&MediaDevicesDispatcherHostTest::
                         AvailableVideoInputDeviceFormatsCallback,
                     base::Unretained(this)));
  run_loop.Run();
}

TEST_P(MediaDevicesDispatcherHostTest, SetCaptureHandleConfigWithNullptr) {
  EXPECT_CALL(*this,
              MockOnBadMessage(render_frame_host_->GetGlobalId().child_id,
                               bad_message::MDDH_NULL_CAPTURE_HANDLE_CONFIG));
  host_->SetCaptureHandleConfig(nullptr);
}

TEST_P(MediaDevicesDispatcherHostTest,
       SetCaptureHandleConfigWithExcessivelLongHandle) {
  auto config = blink::mojom::CaptureHandleConfig::New();
  config->capture_handle = MaxLengthCaptureHandle() + u"a";  // Max exceeded.
  EXPECT_CALL(*this,
              MockOnBadMessage(render_frame_host_->GetGlobalId().child_id,
                               bad_message::MDDH_INVALID_CAPTURE_HANDLE));
  host_->SetCaptureHandleConfig(std::move(config));
}

TEST_P(MediaDevicesDispatcherHostTest,
       SetCaptureHandleConfigWithAllPermittedAndSpecificallyPermitted) {
  auto config = blink::mojom::CaptureHandleConfig::New();
  config->all_origins_permitted = true;
  config->permitted_origins = {
      url::Origin::Create(GURL("https://chromium.org:123"))};
  EXPECT_CALL(
      *this, MockOnBadMessage(render_frame_host_->GetGlobalId().child_id,
                              bad_message::MDDH_INVALID_ALL_ORIGINS_PERMITTED));
  host_->SetCaptureHandleConfig(std::move(config));
}

TEST_P(MediaDevicesDispatcherHostTest, SetCaptureHandleConfigWithBadOrigin) {
  auto config = blink::mojom::CaptureHandleConfig::New();
  config->permitted_origins = {
      url::Origin::Create(GURL("https://chromium.org:999999"))  // Invalid.
  };
  EXPECT_CALL(*this,
              MockOnBadMessage(render_frame_host_->GetGlobalId().child_id,
                               bad_message::MDDH_INVALID_PERMITTED_ORIGIN));
  host_->SetCaptureHandleConfig(std::move(config));
}

TEST_P(MediaDevicesDispatcherHostTest,
       SetCaptureHandleConfigWithMaxHandleLengthAllowed) {
  auto config = blink::mojom::CaptureHandleConfig::New();
  // Valid (and max-length) handle.
  config->capture_handle = MaxLengthCaptureHandle();
  config->permitted_origins = {
      url::Origin::Create(GURL("https://chromium.org:123")),
      url::Origin::Create(GURL("ftp://google.com:321"))};
  EXPECT_CALL(*this, MockOnBadMessage(_, _)).Times(0);
  ExpectOnCaptureHandleConfigAccepted(
      render_frame_host_->GetGlobalId().child_id,
      render_frame_host_->GetGlobalId().frame_routing_id, config->Clone());
  host_->SetCaptureHandleConfig(std::move(config));
}

TEST_P(MediaDevicesDispatcherHostTest,
       SetCaptureHandleConfigWithSpecificOriginsAllowed) {
  auto config = blink::mojom::CaptureHandleConfig::New();
  config->capture_handle = u"0123456789abcdef";
  config->permitted_origins = {
      url::Origin::Create(GURL("https://chromium.org:123")),
      url::Origin::Create(GURL("ftp://google.com:321"))};
  EXPECT_CALL(*this, MockOnBadMessage(_, _)).Times(0);
  ExpectOnCaptureHandleConfigAccepted(
      render_frame_host_->GetGlobalId().child_id,
      render_frame_host_->GetGlobalId().frame_routing_id, config->Clone());
  host_->SetCaptureHandleConfig(std::move(config));
}

TEST_P(MediaDevicesDispatcherHostTest,
       SetCaptureHandleConfigWithAllOriginsAllowed) {
  EXPECT_CALL(*this, MockOnBadMessage(_, _)).Times(0);
  auto config = blink::mojom::CaptureHandleConfig::New();
  config->capture_handle = u"0123456789abcdef";
  config->all_origins_permitted = true;
  EXPECT_CALL(*this, MockOnBadMessage(_, _)).Times(0);
  ExpectOnCaptureHandleConfigAccepted(
      render_frame_host_->GetGlobalId().child_id,
      render_frame_host_->GetGlobalId().frame_routing_id, config->Clone());
  host_->SetCaptureHandleConfig(std::move(config));
}

TEST_P(MediaDevicesDispatcherHostTest,
       GetAvailableVideoInputDeviceFormatsUnfoundDevice) {
  base::RunLoop run_loop;
  // Expect an empty list of supported formats for an unfound device.
  ExpectVideoCaptureFormats({});
  EXPECT_CALL(*this, MockAvailableVideoInputDeviceFormatsCallback())
      .WillOnce([&run_loop]() { run_loop.Quit(); });
  host_->GetAvailableVideoInputDeviceFormats(
      "UnknownHashedDeviceId",
      base::BindOnce(&MediaDevicesDispatcherHostTest::
                         AvailableVideoInputDeviceFormatsCallback,
                     base::Unretained(this)));
  run_loop.Run();
}

TEST_P(MediaDevicesDispatcherHostTest,
       GetAllVideoInputDeviceFormatsUnfoundDevice) {
  base::RunLoop run_loop;
  // Expect an empty list of supported formats for an unfound device.
  ExpectVideoCaptureFormats({});
  EXPECT_CALL(*this, MockAvailableVideoInputDeviceFormatsCallback())
      .WillOnce([&run_loop]() { run_loop.Quit(); });
  host_->GetAllVideoInputDeviceFormats(
      "UnknownHashedDeviceId",
      base::BindOnce(&MediaDevicesDispatcherHostTest::
                         AvailableVideoInputDeviceFormatsCallback,
                     base::Unretained(this)));
  run_loop.Run();
}

TEST_P(MediaDevicesDispatcherHostTest,
       RegisterAndUnregisterWithMediaDevicesManager) {
  {
    mojo::Remote<blink::mojom::MediaDevicesDispatcherHost> client;
    MediaDevicesDispatcherHost::Create(
        render_frame_host_->GetMainFrame()->GetGlobalFrameToken(),
        render_frame_host_->GetGlobalId(), media_stream_manager_.get(),
        true /* is_outermost_main_frame */,
        client.BindNewPipeAndPassReceiver());
    EXPECT_TRUE(client.is_bound());
    EXPECT_EQ(media_stream_manager_->media_devices_manager()
                  ->num_registered_dispatcher_hosts(),
              1u);
  }
  task_environment_.RunUntilIdle();
  // At this point the dispatcher created by MediaDevicesDispatcherHost::Create
  // should be destroyed and unregistered from MediaDevicesManager.
  EXPECT_EQ(media_stream_manager_->media_devices_manager()
                ->num_registered_dispatcher_hosts(),
            0u);
}

TEST_P(MediaDevicesDispatcherHostTest, SetPreferredSinkIdNoFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      blink::features::kPreferredAudioOutputDevices);
  EXPECT_CALL(*this,
              MockOnBadMessage(
                  render_frame_host_->GetGlobalId().child_id,
                  bad_message::MDDH_SET_PREFERRED_SINK_ID_WITHOUT_FEATURE));
  host_->SetPreferredSinkId(kDefaultAudioDeviceID, base::DoNothing());
}

TEST_P(MediaDevicesDispatcherHostTest, SetPreferredSinkIdNotMainFrame) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kPreferredAudioOutputDevices);

  std::string received_error;
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler(
      base::BindLambdaForTesting(
          [&](const std::string& error) { received_error = error; }));

  mojo::Remote<blink::mojom::MediaDevicesDispatcherHost> client;
  MediaDevicesDispatcherHost::Create(
      render_frame_host_->GetMainFrame()->GetGlobalFrameToken(),
      render_frame_host_->GetGlobalId(), media_stream_manager_.get(),
      /*is_outermost_main_frame=*/false, client.BindNewPipeAndPassReceiver());

  base::test::TestFuture<media::OutputDeviceStatus> future;
  client->SetPreferredSinkId(kDefaultAudioDeviceID, future.GetCallback());

  EXPECT_EQ(
      future.Get(),
      media::OutputDeviceStatus::OUTPUT_DEVICE_STATUS_ERROR_NOT_AUTHORIZED);
  EXPECT_EQ(
      received_error,
      "setPreferredSinkId can only be called from the top-level document.");
}

TEST_P(MediaDevicesDispatcherHostTest, SelectAudioOutputNoFeature) {
  EXPECT_CALL(
      *this,
      MockOnBadMessage(render_frame_host_->GetGlobalId().child_id,
                       bad_message::MDDH_SELECT_AUDIO_OUTPUT_WITHOUT_FEATURE));
  host_->SelectAudioOutput(kDefaultAudioDeviceID, base::DoNothing());
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_FUCHSIA)
class SelectAudioOutputTest : public MediaDevicesDispatcherHostTest {
 public:
  SelectAudioOutputTest()
      : feature_list_(blink::features::kSelectAudioOutput) {}
 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(SelectAudioOutputTest, SelectAudioOutputNoUserActivation) {
  base::test::TestFuture<blink::mojom::SelectAudioOutputResultPtr> future;
  host_->SelectAudioOutput(kDefaultAudioDeviceID, future.GetCallback());

  blink::mojom::SelectAudioOutputResultPtr result = future.Take();
  EXPECT_EQ(result->status, blink::mojom::AudioOutputStatus::kNoUserActivation);
  EXPECT_TRUE(result->device_info.device_id.empty());
  EXPECT_TRUE(result->device_info.group_id.empty());
  EXPECT_TRUE(result->device_info.label.empty());
}

TEST_P(SelectAudioOutputTest, SelectAudioOutputNoPermission) {
  render_frame_host_->SimulateUserActivation();

  media_stream_manager_->media_devices_manager()->SetPermissionChecker(
      std::make_unique<MediaDevicesPermissionChecker>(false));

  base::test::TestFuture<blink::mojom::SelectAudioOutputResultPtr> future;
  host_->SelectAudioOutput(kDefaultAudioDeviceID, future.GetCallback());

  blink::mojom::SelectAudioOutputResultPtr result = future.Take();
  EXPECT_EQ(result->status, blink::mojom::AudioOutputStatus::kNoPermission);
  EXPECT_TRUE(result->device_info.device_id.empty());
  EXPECT_TRUE(result->device_info.group_id.empty());
  EXPECT_TRUE(result->device_info.label.empty());
}

TEST_P(SelectAudioOutputTest, SelectAudioOutputSuccess) {
  render_frame_host_->SimulateUserActivation();
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kUseFakeUIForMediaStream);

  media_stream_manager_->media_devices_manager()->SetPermissionChecker(
      std::make_unique<MediaDevicesPermissionChecker>(true));

  base::test::TestFuture<blink::mojom::SelectAudioOutputResultPtr> future;

  EnumerateDevicesAndWaitForResult(false, false, true);

  std::string last_audio_output_device_id;
  last_audio_output_device_id =
      enumerated_devices_[static_cast<size_t>(
                              MediaDeviceType::kMediaAudioOutput)]
          .back()
          .device_id;
  host_->SelectAudioOutput(last_audio_output_device_id, future.GetCallback());

  blink::mojom::SelectAudioOutputResultPtr result = future.Take();
  base::test::TestFuture<const MediaDeviceSaltAndOrigin&> salt_future;

  GetMediaDeviceSaltAndOrigin(render_frame_host_->GetGlobalId(),
                              salt_future.GetCallback());
  MediaDeviceSaltAndOrigin salt_and_origin = salt_future.Get();

  EXPECT_EQ(result->status, blink::mojom::AudioOutputStatus::kSuccess);
  EXPECT_EQ(result->device_info.device_id, last_audio_output_device_id);
}

TEST_P(SelectAudioOutputTest, SelectAudioOutputForwardsRequestToUIProxy) {
  // When no authorized device ID is provided, MediaDevicesDispatcherHost
  // delegates the selection request to MediaStreamUIProxy on the UI thread.
  //
  // To avoid cross-thread Use-After-Free races where the host is destroyed on
  // the IO thread while the UI thread executes the callback, the reply must be
  // posted back to the IO task runner via BindPostTaskToCurrentDefault rather
  // than executed synchronously within the UI proxy's call stack.
  //
  // In this single-threaded test harness, we verify this asynchronous contract:
  // We post a probe task to the task runner during the salt/origin lookup. At
  // that moment, the SelectAudioOutput result must NOT be ready yet (it should
  // only arrive after subsequent posted tasks run).
  render_frame_host_->SimulateUserActivation();
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kUseFakeUIForMediaStream);

  MediaDevicesManager* const devices_manager =
      media_stream_manager_->media_devices_manager();
  devices_manager->SetPermissionChecker(
      std::make_unique<MediaDevicesPermissionChecker>(true));

  base::test::TestFuture<blink::mojom::SelectAudioOutputResultPtr> future;
  std::optional<bool> result_ready_before_reply;

  // Intercept the salt/origin lookup—the earliest asynchronous checkpoint in
  // device selection—to schedule a probe task into the sequence queue ahead
  // of any posted reply from the UI proxy.
  devices_manager->set_get_salt_and_origin_cb_for_testing(
      base::BindLambdaForTesting(
          [&](GlobalRenderFrameHostId, MediaDeviceSaltAndOriginCallback cb) {
            // 1. Complete the expected salt and origin lookup.
            GetMediaDeviceSaltAndOrigin(GlobalRenderFrameHostId(-1, -1),
                                        std::move(cb));

            // 2. Post a probe task to check if the SelectAudioOutput result was
            //    delivered synchronously.
            auto check_readiness = base::BindLambdaForTesting([&]() {
              result_ready_before_reply = future.IsReady();
            });

            base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE, std::move(check_readiness));
          }));

  // Trigger the audio output selection request.
  host_->SelectAudioOutput(std::string(), future.GetCallback());

  // Wait for the result and verify the async contract and outcome.
  blink::mojom::SelectAudioOutputResultPtr result = future.Take();
  EXPECT_EQ(result->status, blink::mojom::AudioOutputStatus::kNoPermission);
  EXPECT_TRUE(result->device_info.device_id.empty());

  // Confirm that the result was delivered via posted task (not synchronously).
  ASSERT_TRUE(result_ready_before_reply.has_value());
  EXPECT_FALSE(*result_ready_before_reply);
}

INSTANTIATE_TEST_SUITE_P(All,
                         SelectAudioOutputTest,
                         testing::Values(std::string(), "https://test.com"));

#endif

INSTANTIATE_TEST_SUITE_P(All,
                         MediaDevicesDispatcherHostTest,
                         testing::Values(std::string(), "https://test.com"));

class SetPreferredSinkIdTest : public MediaDevicesDispatcherHostTest {
 public:
  SetPreferredSinkIdTest()
      : feature_list_(blink::features::kPreferredAudioOutputDevices) {}

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(SetPreferredSinkIdTest, DispatchPreferredAudioOutputDeviceManager) {
  auto mock_preferred_audio_output_device_manager =
      std::make_unique<MockPreferredAudioOutputDeviceManager>();
  MockPreferredAudioOutputDeviceManager* manager =
      mock_preferred_audio_output_device_manager.get();

  media_stream_manager_->SetPreferredAudioOutputDeviceManagerForTesting(
      std::move(mock_preferred_audio_output_device_manager));

  auto authorization_handler =
      std::make_unique<MockAudioOutputAuthorizationHandler>(
          media_stream_manager_.get(), render_frame_host_->GetGlobalId());
  MockAudioOutputAuthorizationHandler* mock_authorization_handler =
      authorization_handler.get();
  SetAuthorizationHandler(std::move(authorization_handler));

  EXPECT_CALL(*mock_authorization_handler,
              RequestDeviceAuthorization(_, kHashedDeviceId, _))
      .WillOnce(base::test::RunOnceCallback<2>(
          media::OutputDeviceStatus::OUTPUT_DEVICE_STATUS_OK,
          media::AudioParameters(), kRawDeviceId, ""));

  EXPECT_CALL(*manager, SetPreferredSinkId(_, kRawDeviceId, _)).Times(1);
  host_->SetPreferredSinkId(kHashedDeviceId, base::DoNothing());
}

TEST_P(SetPreferredSinkIdTest,
       DispatchPreferredAudioOutputDeviceManagerNoAuthorization) {
  auto mock_preferred_audio_output_device_manager =
      std::make_unique<MockPreferredAudioOutputDeviceManager>();
  MockPreferredAudioOutputDeviceManager* manager =
      mock_preferred_audio_output_device_manager.get();

  media_stream_manager_->SetPreferredAudioOutputDeviceManagerForTesting(
      std::move(mock_preferred_audio_output_device_manager));

  auto authorization_handler =
      std::make_unique<MockAudioOutputAuthorizationHandler>(
          media_stream_manager_.get(), render_frame_host_->GetGlobalId());
  MockAudioOutputAuthorizationHandler* mock_authorization_handler =
      authorization_handler.get();
  SetAuthorizationHandler(std::move(authorization_handler));

  EXPECT_CALL(*mock_authorization_handler,
              RequestDeviceAuthorization(_, kHashedDeviceId, _))
      .WillOnce(base::test::RunOnceCallback<2>(
          media::OutputDeviceStatus::OUTPUT_DEVICE_STATUS_ERROR_NOT_AUTHORIZED,
          media::AudioParameters(), kRawDeviceId, ""));

  EXPECT_CALL(*manager, SetPreferredSinkId(_, kRawDeviceId, _)).Times(0);
  host_->SetPreferredSinkId(kHashedDeviceId, base::DoNothing());
}

INSTANTIATE_TEST_SUITE_P(All,
                         SetPreferredSinkIdTest,
                         testing::Values(std::string(), "https://test.com"));

}  // namespace content

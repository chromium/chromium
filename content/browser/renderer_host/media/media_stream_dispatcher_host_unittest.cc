// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/media/media_stream_dispatcher_host.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/containers/fixed_flat_set.h"
#include "base/containers/queue.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/system/system_monitor.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_move_support.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "content/browser/bad_message.h"
#include "content/browser/media/media_devices_util.h"
#include "content/browser/renderer_host/media/audio_input_device_manager.h"
#include "content/browser/renderer_host/media/document_media_stream_host_tracker.h"
#include "content/browser/renderer_host/media/media_stream_manager.h"
#include "content/browser/renderer_host/media/media_stream_ui_proxy.h"
#include "content/browser/renderer_host/media/mock_video_capture_provider.h"
#include "content/browser/renderer_host/media/video_capture_manager.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/common/features.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/media_device_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/common/buildflags.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_captured_surface_controller.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "media/audio/audio_device_description.h"
#include "media/audio/audio_system_impl.h"
#include "media/audio/mock_audio_manager.h"
#include "media/audio/test_audio_thread.h"
#include "media/base/media_switches.h"
#include "media/capture/mojom/video_capture.mojom.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/navigation/navigation_params.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ash/components/audio/cras_audio_handler.h"
#include "chromeos/ash/components/dbus/audio/cras_audio_client.h"
#endif

using ::blink::mojom::CapturedSurfaceControlResult;
using ::blink::mojom::MediaStreamRequestResult;
using ::blink::mojom::MediaStreamType;
using ::testing::_;
using ::testing::Bool;
using ::testing::InSequence;
using ::testing::InvokeWithoutArgs;
using ::testing::Return;

using UIThreadCheckResult =
    ::base::expected<::content::MediaDeviceSaltAndOrigin,
                     ::blink::mojom::MediaStreamRequestResult>;

namespace content {

namespace {

constexpr int kRequesterId = 7;
constexpr int kPageRequestId = 8;
constexpr const char* kRegularVideoDeviceId1 = "stub_device_1";
constexpr const char* kRegularVideoDeviceId2 = "stub_device_2";
constexpr const char* kDepthVideoDeviceId = "stub_device_1 (depth)";
constexpr media::VideoCaptureApi kStubCaptureApi =
    media::VideoCaptureApi::LINUX_V4L2_SINGLE_PLANE;

bool DoStreamDevicesHaveSameTypes(const blink::mojom::StreamDevices& lhs,
                                  const blink::mojom::StreamDevices& rhs) {
  return lhs.audio_device.has_value() == rhs.audio_device.has_value() &&
         lhs.video_device.has_value() == rhs.video_device.has_value();
}

MATCHER_P(SameTypesAs,
          expected_stream_devices_set_ref,
          "Compares if two StreamDevices objects contain the same number and "
          "type of MediaStreamDevice objects.") {
  const blink::mojom::StreamDevicesSet& stream_devices_set = arg;
  const blink::mojom::StreamDevicesSet& expected_stream_devices_set =
      expected_stream_devices_set_ref.get();

  if (stream_devices_set.stream_devices.size() !=
      expected_stream_devices_set.stream_devices.size()) {
    return false;
  }

  for (size_t i = 0; i < stream_devices_set.stream_devices.size(); ++i) {
    if (!DoStreamDevicesHaveSameTypes(
            *stream_devices_set.stream_devices[i],
            *expected_stream_devices_set.stream_devices[i])) {
      return false;
    }
  }

  return true;
}

void AudioInputDevicesEnumerated(base::OnceClosure quit_closure,
                                 media::AudioDeviceDescriptions* out,
                                 const MediaDeviceEnumeration& enumeration) {
  for (const auto& info : enumeration[static_cast<size_t>(
           blink::mojom::MediaDeviceType::kMediaAudioInput)]) {
    out->emplace_back(info.label, info.device_id, info.group_id);
  }
  std::move(quit_closure).Run();
}

}  // anonymous namespace

class MockMediaStreamDispatcherHost
    : public MediaStreamDispatcherHost,
      public blink::mojom::MediaStreamDeviceObserver {
 public:
  MockMediaStreamDispatcherHost(GlobalRenderFrameHostId render_frame_host_id,
                                MediaStreamManager* manager,
                                const blink::DocumentToken& document_token)
      : MediaStreamDispatcherHost(render_frame_host_id,
                                  manager,
                                  document_token),
        task_runner_(base::SingleThreadTaskRunner::GetCurrentDefault()) {}
  // Requests that are still pending are failed when the host is destroyed,
  // which calls into this mock. Fail them while the mock is still intact.
  ~MockMediaStreamDispatcherHost() override { CancelAllRequests(); }

  // A list of mock methods.
  MOCK_METHOD2(OnStreamGenerationSuccess,
               void(int request_id,
                    const blink::mojom::StreamDevicesSet& stream_devices_set));
  MOCK_METHOD2(OnStreamGenerationFailure,
               void(int request_id, MediaStreamRequestResult result));
  MOCK_METHOD0(OnDeviceStopSuccess, void());

  // Accessor to private functions.
  void CancelAllRequests() { MediaStreamDispatcherHost::CancelAllRequests(); }

  size_t num_requests_waiting_for_focus() const {
    return pending_requests_.size();
  }

  void OnGenerateStreams(int page_request_id,
                         const blink::StreamControls& controls) {
    MediaStreamDispatcherHost::GenerateStreams(
        page_request_id, controls, false,
        blink::mojom::StreamSelectionInfo::NewSearchOnlyByDeviceId({}),
        base::DoNothing());
  }

  void OnGenerateStreams(int page_request_id,
                         const blink::StreamControls& controls,
                         base::OnceClosure quit_closure) {
    quit_closures_.push(std::move(quit_closure));
    MediaStreamDispatcherHost::GenerateStreams(
        page_request_id, controls, false,
        blink::mojom::StreamSelectionInfo::NewSearchOnlyByDeviceId({}),
        base::BindOnce(&MockMediaStreamDispatcherHost::OnStreamsGenerated,
                       base::Unretained(this), page_request_id));
  }

  void OnStopStreamDevice(const std::string& device_id,
                          const base::UnguessableToken& session_id) {
    MediaStreamDispatcherHost::StopStreamDevice(device_id, session_id);
  }

  // mojom::MediaStreamDeviceObserver implementation.
  void OnDeviceStopped(const std::string& label,
                       const blink::MediaStreamDevice& device) override {
    OnDeviceStoppedInternal(label, device);
  }
  void OnDeviceChanged(const std::string& label,
                       const blink::MediaStreamDevice& old_device,
                       const blink::MediaStreamDevice& new_device) override {}
  void OnDeviceCaptureConfigurationChange(
      const std::string& label,
      const blink::MediaStreamDevice& device) override {}
  void OnDeviceCaptureHandleChange(
      const std::string& label,
      const blink::MediaStreamDevice& device) override {}
  void OnZoomLevelChange(const std::string& label,
                         const blink::MediaStreamDevice& device,
                         int zoom_level) override {}
  void OnDeviceRequestStateChange(
      const std::string& label,
      const blink::MediaStreamDevice& device,
      const blink::mojom::MediaStreamStateChange new_state) override {}

  mojo::PendingRemote<blink::mojom::MediaStreamDeviceObserver>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void ResetDeviceObserver() {
    receiver_.reset();
    media_stream_device_observer_.reset();
  }
  bool IsDeviceObserverBound() const {
    return media_stream_device_observer_.is_bound();
  }
  bool IsDeviceObserverConnected() const {
    return media_stream_device_observer_.is_connected();
  }

  std::string label_;
  blink::mojom::StreamDevicesSetPtr stream_devices_set_;

 private:
  // These handler methods do minimal things and delegate to the mock methods.
  void OnStreamsGenerated(int request_id,
                          MediaStreamRequestResult result,
                          const std::string& label,
                          blink::mojom::StreamDevicesSetPtr stream_devices_set,
                          bool pan_tilt_zoom_allowed) {
    if (result != MediaStreamRequestResult::OK) {
      DCHECK(!stream_devices_set);
      OnStreamGenerationFailed(request_id, result);
      return;
    }

    OnStreamGenerationSuccess(request_id, *stream_devices_set);

    // Notify that the event have occurred.
    task_runner_->PostTask(FROM_HERE, std::move(quit_closures_.front()));
    quit_closures_.pop();

    label_ = label;
    stream_devices_set_ = std::move(stream_devices_set);
  }

  void OnStreamGenerationFailed(int request_id,
                                MediaStreamRequestResult result) {
    OnStreamGenerationFailure(request_id, result);
    if (!quit_closures_.empty()) {
      task_runner_->PostTask(FROM_HERE, std::move(quit_closures_.front()));
      quit_closures_.pop();
    }

    label_.clear();
  }

  void OnDeviceStoppedInternal(const std::string& label,
                               const blink::MediaStreamDevice& device) {
    if (blink::IsVideoInputMediaType(device.type)) {
      EXPECT_TRUE(device.IsSameDevice(
          stream_devices_set_->stream_devices[0]->video_device.value()));
    }
    if (blink::IsAudioInputMediaType(device.type)) {
      EXPECT_TRUE(device.IsSameDevice(
          stream_devices_set_->stream_devices[0]->audio_device.value()));
    }

    OnDeviceStopSuccess();
  }

  const scoped_refptr<base::SingleThreadTaskRunner> task_runner_;
  base::queue<base::OnceClosure> quit_closures_;
  mojo::Receiver<blink::mojom::MediaStreamDeviceObserver> receiver_{this};
};

class MockMediaStreamUIProxy : public FakeMediaStreamUIProxy {
 public:
  MockMediaStreamUIProxy()
      : FakeMediaStreamUIProxy(/*tests_use_fake_render_frame_hosts=*/true) {}
  void OnStarted(
      base::OnceClosure stop,
      MediaStreamUI::SourceCallback source,
      MediaStreamUIProxy::WindowIdCallback window_id_callback,
      const std::string& label,
      std::vector<DesktopMediaID> screen_share_ids,
      MediaStreamUI::StateChangeCallback state_change_callback) override {
    // gmock cannot handle move-only types, so no std::move().
    MockOnStarted(stop);
  }

  MOCK_METHOD1(MockOnStarted, void(base::OnceClosure& stop));
};

class MockContentBrowserClient : public ContentBrowserClient {
 public:
  MOCK_METHOD(bool,
              IsMultiCaptureAllowed,
              (RenderFrameHost * render_frame_host),
              (override));
  bool ShouldUrlUseApplicationIsolationLevel(BrowserContext* browser_context,
                                             const GURL& url) override {
    return url.host() == "isolated.app";
  }
  bool AreIsolatedWebAppsEnabled(BrowserContext*) override { return true; }
  bool SupportsBaselinePermissionsPolicyForIsolatedApp() override {
    return true;
  }
  std::vector<blink::mojom::IsolatedAppPermissionPolicyEntryPtr>
  GetBaselinePermissionsPolicyForIsolatedApp(
      BrowserContext* browser_context,
      const url::Origin& app_origin) override {
    std::vector<blink::mojom::IsolatedAppPermissionPolicyEntryPtr> policy;
    policy.push_back(blink::mojom::IsolatedAppPermissionPolicyEntry::New(
        "cross-origin-isolated", std::vector<std::string>()));
    return policy;
  }
};

class MediaStreamDispatcherHostTest : public RenderViewHostTestHarness {
 public:
  MediaStreamDispatcherHostTest()
      : RenderViewHostTestHarness(
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN)
            base::test::TaskEnvironment::MainThreadType::UI),
#else
            base::test::TaskEnvironment::MainThreadType::IO),
#endif
        salt_and_origin_(CreateRandomMediaDeviceIDSalt(),
                         url::Origin::Create(GURL("https://test.com"))) {
    SetBrowserClientForTesting(&content_browser_client_);

    scoped_feature_list_
        .InitFromCommandLine(/*enable_features=*/
                             "UserMediaCaptureOnFocus,GetAllScreensMedia",
                             /*disable_features=*/"");
    audio_manager_ = std::make_unique<media::MockAudioManager>(
        std::make_unique<media::TestAudioThread>());
    audio_system_ =
        std::make_unique<media::AudioSystemImpl>(audio_manager_.get());
    ResetMediaDeviceIDSalt();
    // Make sure we use fake devices to avoid long delays.
    base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
        switches::kUseFakeDeviceForMediaStream,
        base::StringPrintf("display-media-type=browser"));
    auto mock_video_capture_provider =
        std::make_unique<MockVideoCaptureProvider>();
    mock_video_capture_provider_ = mock_video_capture_provider.get();
    // Create our own MediaStreamManager.
    media_stream_manager_ = std::make_unique<MediaStreamManager>(
        audio_system_.get(), std::move(mock_video_capture_provider));
    salt_and_origin_.set_has_focus(true);
    salt_and_origin_.set_is_background(false);
  }

  ~MediaStreamDispatcherHostTest() override {}

  void SetUp() override {
    RenderViewHostTestHarness::SetUp();
    RenderFrameHostTester::For(main_rfh())->InitializeRenderFrameIfNeeded();

    host_ = std::make_unique<MockMediaStreamDispatcherHost>(
        main_rfh()->GetGlobalId(), media_stream_manager_.get(),
        main_rfh()->GetDocumentToken());
    host_->set_get_salt_and_origin_cb_for_testing(
        base::BindRepeating(&MediaStreamDispatcherHostTest::GetSaltAndOrigin,
                            base::Unretained(this)));
    host_->SetMediaStreamDeviceObserverForTesting(
        host_->BindNewPipeAndPassRemote());
    host_->SetBadMessageCallbackForTesting(
        base::BindRepeating(&MediaStreamDispatcherHostTest::MockOnBadMessage,
                            base::Unretained(this)));

#if BUILDFLAG(IS_CHROMEOS)
    ash::CrasAudioClient::InitializeFake();
    ash::CrasAudioHandler::InitializeForTesting();
#endif

    stub_video_device_ids_.emplace_back(kRegularVideoDeviceId1);
    stub_video_device_ids_.emplace_back(kDepthVideoDeviceId);
    ON_CALL(
        *mock_video_capture_provider_,
        DoGetDeviceInfosAsync(media::mojom::VideoCaptureDeviceEnumerationMode::
                                  kDevicesWithCapabilities,
                              _))
        .WillByDefault(testing::WithArg<1>(
            [this](
                VideoCaptureProvider::GetDeviceInfosCallback result_callback) {
              std::vector<media::VideoCaptureDeviceInfo> result;
              for (const auto& device_id : stub_video_device_ids_) {
                media::VideoCaptureDeviceInfo info;
                info.descriptor.device_id = device_id;
                info.descriptor.capture_api = kStubCaptureApi;
                result.push_back(info);
              }
              std::move(result_callback)
                  .Run(media::mojom::DeviceEnumerationResult::kSuccess, result);
            }));

    base::RunLoop run_loop;
    MediaDevicesManager::BoolDeviceTypes devices_to_enumerate;
    devices_to_enumerate[static_cast<size_t>(
        blink::mojom::MediaDeviceType::kMediaAudioInput)] = true;
    media_stream_manager_->media_devices_manager()->EnumerateDevices(
        devices_to_enumerate,
        base::BindOnce(&AudioInputDevicesEnumerated, run_loop.QuitClosure(),
                       &audio_device_descriptions_));
    run_loop.Run();

    ASSERT_GT(audio_device_descriptions_.size(), 0u);
  }

  void TearDown() override {
    mock_video_capture_provider_ = nullptr;

    host_->CancelAllRequests();
    host_.reset();

    audio_manager_->Shutdown();
#if BUILDFLAG(IS_CHROMEOS)
    ash::CrasAudioHandler::Shutdown();
    ash::CrasAudioClient::Shutdown();
#endif

    RenderViewHostTestHarness::TearDown();
  }

  void GetSaltAndOrigin(GlobalRenderFrameHostId,
                        MediaDeviceSaltAndOriginCallback callback) {
    std::move(callback).Run(salt_and_origin_);
  }

  MOCK_METHOD2(MockOnBadMessage,
               void(ChildProcessId, bad_message::BadMessageReason));

 protected:
  std::unique_ptr<FakeMediaStreamUIProxy> CreateMockUI(bool expect_started) {
    std::unique_ptr<MockMediaStreamUIProxy> fake_ui =
        std::make_unique<MockMediaStreamUIProxy>();

    if (expect_started) {
      EXPECT_CALL(*fake_ui, MockOnStarted(_));
    }
    return fake_ui;
  }

  virtual void SetupFakeUI(
      bool expect_started,
      const std::vector<std::pair<std::string, std::string>>&
          devices_ids_to_select = {}) {
    media_stream_manager_->UseFakeUIFactoryForTests(
        base::BindRepeating(&MediaStreamDispatcherHostTest::CreateMockUI,
                            base::Unretained(this), expect_started));
  }

  void GenerateStreamAndWaitForResult(
      int page_request_id,
      const blink::StreamControls& controls,
      const blink::mojom::StreamDevicesSet& expectation) {
    base::RunLoop run_loop;
    EXPECT_CALL(*host_,
                OnStreamGenerationSuccess(page_request_id,
                                          SameTypesAs(std::ref(expectation))));
    host_->OnGenerateStreams(page_request_id, controls, run_loop.QuitClosure());
    run_loop.Run();
    for (const blink::mojom::StreamDevicesPtr& stream_devices :
         host_->stream_devices_set_->stream_devices) {
      EXPECT_FALSE(DoesContainRawIds(stream_devices->audio_device));
      EXPECT_FALSE(DoesContainRawIds(stream_devices->video_device));
      EXPECT_TRUE(DoesEveryDeviceMapToRawId(stream_devices->audio_device));
      EXPECT_TRUE(DoesEveryDeviceMapToRawId(stream_devices->video_device));
    }
  }

  void GenerateStreamAndWaitForFailure(
      int page_request_id,
      const blink::StreamControls& controls,
      MediaStreamRequestResult expected_result) {
    base::RunLoop run_loop;
    EXPECT_CALL(*host_,
                OnStreamGenerationFailure(page_request_id, expected_result));
    host_->OnGenerateStreams(page_request_id, controls, run_loop.QuitClosure());
    run_loop.Run();
  }

  bool DoesContainRawIds(
      const std::optional<blink::MediaStreamDevice>& optional_device) {
    if (!optional_device.has_value()) {
      return false;
    }
    const blink::MediaStreamDevice& device = optional_device.value();
    if (device.id != media::AudioDeviceDescription::kDefaultDeviceId &&
        device.id != media::AudioDeviceDescription::kCommunicationsDeviceId) {
      for (const auto& audio_device : audio_device_descriptions_) {
        if (audio_device.unique_id == device.id) {
          return true;
        }
      }
    }
    for (const std::string& device_id : stub_video_device_ids_) {
      if (device_id == device.id) {
        return true;
      }
    }
    return false;
  }

  bool DoesEveryDeviceMapToRawId(
      const std::optional<blink::MediaStreamDevice>& optional_device) {
    if (!optional_device.has_value()) {
      return true;
    }
    const blink::MediaStreamDevice& device = optional_device.value();
    if (device.type != blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE &&
        device.type != blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE) {
      return true;
    }
    bool found_match = false;
    media::AudioDeviceDescriptions::const_iterator audio_it =
        audio_device_descriptions_.begin();
    for (; audio_it != audio_device_descriptions_.end(); ++audio_it) {
      if (DoesRawMediaDeviceIDMatchHMAC(salt_and_origin_, device.id,
                                        audio_it->unique_id)) {
        EXPECT_FALSE(found_match) << "Multiple matches found.";
        found_match = true;
      }
    }
    for (const std::string& device_id : stub_video_device_ids_) {
      if (DoesRawMediaDeviceIDMatchHMAC(salt_and_origin_, device.id,
                                        device_id)) {
        EXPECT_FALSE(found_match) << "Multiple matches found.";
        found_match = true;
      }
    }
    return found_match;
  }

  void GetOpenDevice(
      int32_t request_id,
      const base::UnguessableToken& session_id,
      const base::UnguessableToken& transfer_id,
      MediaStreamDispatcherHost::GetOpenDeviceCallback callback) {
    host_->GetOpenDevice(request_id, session_id, transfer_id,
                         std::move(callback));
  }

  void KeepDeviceAliveForTransfer(
      const base::UnguessableToken& session_id,
      const base::UnguessableToken& transfer_id,
      MediaStreamDispatcherHost::KeepDeviceAliveForTransferCallback callback) {
    host_->KeepDeviceAliveForTransfer(session_id, transfer_id,
                                      std::move(callback));
  }

  const std::optional<blink::MediaStreamDevice>& audio_device(
      size_t stream_index) const {
    DCHECK_LT(stream_index, host_->stream_devices_set_->stream_devices.size());
    return host_->stream_devices_set_->stream_devices[stream_index]
        ->audio_device;
  }

  const std::optional<blink::MediaStreamDevice>& video_device(
      size_t stream_index) const {
    DCHECK_LT(stream_index, host_->stream_devices_set_->stream_devices.size());
    return host_->stream_devices_set_->stream_devices[stream_index]
        ->video_device;
  }

  void ResetMediaDeviceIDSalt() {
    salt_and_origin_.set_device_id_salt(CreateRandomMediaDeviceIDSalt());
  }

  base::expected<std::string, MediaStreamRequestResult> GenerateDisplayStream(
      mojo::Remote<blink::mojom::MediaStreamDispatcherHost>& remote,
      int request_id) {
    blink::StreamControls controls(/*request_audio=*/false,
                                   /*request_video=*/true);
    controls.video.stream_type =
        blink::mojom::MediaStreamType::DISPLAY_VIDEO_CAPTURE_THIS_TAB;
    base::test::TestFuture<MediaStreamRequestResult, const std::string&,
                           blink::mojom::StreamDevicesSetPtr, bool>
        future;
    remote->GenerateStreams(
        request_id, controls, /*user_gesture=*/true,
        blink::mojom::StreamSelectionInfo::NewSearchOnlyByDeviceId(
            blink::mojom::SearchOnlyByDeviceId::New()),
        future.GetCallback());
    if (future.Get<0>() != MediaStreamRequestResult::OK) {
      return base::unexpected(future.Get<0>());
    }
    return future.Get<1>();
  }

  // Creates a mock host for the current document of main_rfh() and registers
  // it the way MediaStreamDispatcherHost::CreateForDocument() registers a real
  // host. The host is owned by `media_stream_manager_` and reports
  // `salt_and_origin_`.
  MockMediaStreamDispatcherHost* CreateRegisteredHost(
      mojo::Remote<blink::mojom::MediaStreamDispatcherHost>& remote) {
    auto host = std::make_unique<MockMediaStreamDispatcherHost>(
        main_rfh()->GetGlobalId(), media_stream_manager_.get(),
        main_rfh()->GetDocumentToken());
    MockMediaStreamDispatcherHost* const raw_host = host.get();
    raw_host->set_get_salt_and_origin_cb_for_testing(
        base::BindRepeating(&MediaStreamDispatcherHostTest::GetSaltAndOrigin,
                            base::Unretained(this)));
    raw_host->SetMediaStreamDeviceObserverForTesting(
        raw_host->BindNewPipeAndPassRemote());
    MediaStreamDispatcherHost::Register(std::move(host),
                                        remote.BindNewPipeAndPassReceiver());
    return raw_host;
  }

  // Runs the tasks that are already posted to the UI thread, and the replies
  // that they post back to this thread. This relies on the UI and IO threads
  // sharing one thread in this fixture, so that tasks run in the order in
  // which they were posted. Use it only to give something that should have no
  // visible effect the chance to run. To wait for a condition, use
  // base::test::RunUntil().
  void RunPostedUIThreadTasksAndReplies() {
    base::RunLoop run_loop;
    GetUIThreadTaskRunner({})->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                                run_loop.QuitClosure());
    run_loop.Run();
  }

  // Puts main_rfh() in the back/forward cache, which makes its document
  // inactive.
  void EnterBackForwardCache() {
    RenderFrameHostImpl::From(main_rfh())
        ->SetLifecycleState(
            RenderFrameHostLifecycleStateImpl::kInBackForwardCache);
  }

  // Makes main_rfh() active again after EnterBackForwardCache().
  void RestoreFromBackForwardCache() {
    RenderFrameHostImpl::From(main_rfh())
        ->SetLifecycleState(RenderFrameHostLifecycleStateImpl::kActive);
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<MockMediaStreamDispatcherHost> host_;
  std::unique_ptr<MediaStreamManager> media_stream_manager_;
  std::unique_ptr<media::AudioManager> audio_manager_;
  std::unique_ptr<media::AudioSystem> audio_system_;
  MediaDeviceSaltAndOrigin salt_and_origin_;
  media::AudioDeviceDescriptions audio_device_descriptions_;
  std::vector<std::string> stub_video_device_ids_;
  raw_ptr<MockVideoCaptureProvider> mock_video_capture_provider_;
  MockContentBrowserClient content_browser_client_;
};

TEST_F(MediaStreamDispatcherHostTest, GenerateStreamWithVideoOnly) {
  stub_video_device_ids_.emplace_back(kRegularVideoDeviceId2);
  blink::StreamControls controls(false, true);

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      std::nullopt, blink::MediaStreamDevice()));
  SetupFakeUI(true);
  GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);

  EXPECT_FALSE(audio_device(/*stream_index=*/0u).has_value());
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());
}

TEST_F(MediaStreamDispatcherHostTest,
       GenerateStreamsEagerlyBindsDeviceObserver) {
  // Clear the pre-bound test observer set in SetUp() so GenerateStreams() must
  // bind MediaStreamDeviceObserver itself.
  host_->ResetDeviceObserver();
  ASSERT_FALSE(host_->IsDeviceObserverBound());

  mojo::ScopedMessagePipeHandle bound_observer_pipe;
  service_manager::InterfaceProvider::TestApi interface_provider_test_api(
      main_rfh()->GetRemoteInterfaces());
  interface_provider_test_api.SetBinderForName(
      blink::mojom::MediaStreamDeviceObserver::Name_,
      base::BindLambdaForTesting([&](mojo::ScopedMessagePipeHandle handle) {
        bound_observer_pipe = std::move(handle);
      }));

  stub_video_device_ids_.emplace_back(kRegularVideoDeviceId2);
  blink::StreamControls controls(false, true);
  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      std::nullopt, blink::MediaStreamDevice()));
  SetupFakeUI(true);
  GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);

  EXPECT_TRUE(host_->IsDeviceObserverBound());
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return bound_observer_pipe.is_valid(); }));
  EXPECT_TRUE(host_->IsDeviceObserverConnected());

  interface_provider_test_api.ClearBinderForName(
      blink::mojom::MediaStreamDeviceObserver::Name_);
}

TEST_F(MediaStreamDispatcherHostTest, GenerateStreamWithAudioOnly) {
  blink::StreamControls controls(true, false);

  SetupFakeUI(true);

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      blink::MediaStreamDevice(), std::nullopt));
  GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);

  EXPECT_TRUE(audio_device(/*stream_index=*/0u).has_value());
  EXPECT_FALSE(video_device(/*stream_index=*/0u).has_value());
}

TEST_F(MediaStreamDispatcherHostTest,
       BadMessageIfAudioNotRequestedAndSuppressLocalAudioPlayback) {
  blink::StreamControls controls;
  controls.audio.stream_type = MediaStreamType::NO_SERVICE;
  controls.video.stream_type = MediaStreamType::DISPLAY_VIDEO_CAPTURE;
  controls.suppress_local_audio_playback = true;

  SetupFakeUI(true);

  EXPECT_CALL(
      *this,
      MockOnBadMessage(
          main_rfh()->GetGlobalId().child_id,
          bad_message::
              MSDH_SUPPRESS_LOCAL_AUDIO_PLAYBACK_BUT_AUDIO_NOT_REQUESTED))
      .Times(1);
  host_->OnGenerateStreams(kPageRequestId, controls);
}

TEST_F(MediaStreamDispatcherHostTest,
       BadMessageIfAudioNotRequestedAndDisableLocalEcho) {
  blink::StreamControls controls;
  controls.audio.stream_type = MediaStreamType::NO_SERVICE;
  controls.video.stream_type = MediaStreamType::DISPLAY_VIDEO_CAPTURE;
  controls.disable_local_echo = true;

  SetupFakeUI(true);

  EXPECT_CALL(*this,
              MockOnBadMessage(
                  main_rfh()->GetGlobalId().child_id,
                  bad_message::MSDH_DISABLE_LOCAL_ECHO_BUT_AUDIO_NOT_REQUESTED))
      .Times(1);
  host_->OnGenerateStreams(kPageRequestId, controls);
}

// The browser ignores `restrict_own_audio` if the platform does not support
// it. It does not kill the renderer. See https://crbug.com/578099459.
TEST_F(MediaStreamDispatcherHostTest,
       NoBadMessageIfRestrictOwnAudioWhenNotSupported) {
  blink::StreamControls controls;
  controls.audio.stream_type = MediaStreamType::DISPLAY_AUDIO_CAPTURE;
  controls.video.stream_type = MediaStreamType::DISPLAY_VIDEO_CAPTURE;
  controls.restrict_own_audio = true;
  SetupFakeUI(/*expect_started=*/true);

  EXPECT_CALL(*this, MockOnBadMessage(_, _)).Times(0);
  host_->OnGenerateStreams(kPageRequestId, controls);
}

TEST_F(MediaStreamDispatcherHostTest,
       BadMessageIfRequestAllScreensWithoutVideoCaptureSet) {
  blink::StreamControls controls;
  controls.audio.stream_type = MediaStreamType::NO_SERVICE;
  controls.video.stream_type = MediaStreamType::DISPLAY_VIDEO_CAPTURE;
  controls.request_all_screens = true;

  SetupFakeUI(/*expect_started=*/true);

  EXPECT_CALL(
      *this,
      MockOnBadMessage(
          main_rfh()->GetGlobalId().child_id,
          bad_message::MSDH_REQUEST_ALL_SCREENS_WITH_INVALID_STREAM_TYPE))
      .Times(1);
  host_->OnGenerateStreams(kPageRequestId, controls);
}

// This test simulates a shutdown scenario: we don't setup a fake UI proxy for
// MediaStreamManager, so it will create an ordinary one which will not find
// a RenderFrameHostDelegate. This normally should only be the case at shutdown.
TEST_F(MediaStreamDispatcherHostTest, GenerateStreamWithNothing) {
  blink::StreamControls controls(false, false);

  GenerateStreamAndWaitForFailure(
      kPageRequestId, controls,
      MediaStreamRequestResult::
          FAILED_DUE_TO_SHUTDOWN_WEB_CONTENTS_NO_DELEGATE);
}

TEST_F(MediaStreamDispatcherHostTest, GenerateStreamWithAudioAndVideo) {
  blink::StreamControls controls(true, true);

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      blink::MediaStreamDevice(), blink::MediaStreamDevice()));
  SetupFakeUI(true);
  GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);

  EXPECT_TRUE(audio_device(/*stream_index=*/0u).has_value());
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());
}

TEST_F(MediaStreamDispatcherHostTest, GenerateStreamWithDepthVideo) {
  // We specify to generate both audio and video stream.
  blink::StreamControls controls(true, true);
  std::string source_id =
      GetHMACForRawMediaDeviceID(salt_and_origin_, kDepthVideoDeviceId);
  // |source_id| corresponds to the depth device. As we can generate only one
  // video stream using GenerateStreamAndWaitForResult, we use
  // controls.video.source_id to specify that the stream is depth video.
  // See also MediaStreamManager::GenerateStream and other tests here.
  controls.video.device_ids = {source_id};

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      blink::MediaStreamDevice(), blink::MediaStreamDevice()));
  SetupFakeUI(true);
  GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);

  // We specified the generation and expect to get
  // one audio and one depth video stream.
  EXPECT_TRUE(audio_device(/*stream_index=*/0u).has_value());
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());
}

// This test generates two streams with video only using the same render frame
// id. The same capture device with the same device and session id is expected
// to be used.
TEST_F(MediaStreamDispatcherHostTest, GenerateStreamsFromSameRenderId) {
  blink::StreamControls controls(false, true);

  // Generate first stream.
  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      std::nullopt, blink::MediaStreamDevice()));
  SetupFakeUI(true);
  GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);

  // Check the latest generated stream.
  EXPECT_FALSE(audio_device(/*stream_index=*/0u).has_value());
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());
  const std::string label1 = host_->label_;
  const std::string device_id1 = video_device(/*stream_index=*/0u).value().id;
  const base::UnguessableToken session_id1 =
      host_->stream_devices_set_->stream_devices[0]
          ->video_device.value()
          .session_id();

  // Generate second stream.
  GenerateStreamAndWaitForResult(kPageRequestId + 1, controls, expectation);

  // Check the latest generated stream.
  EXPECT_FALSE(audio_device(/*stream_index=*/0u).has_value());
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());
  const std::string label2 = host_->label_;
  const std::string device_id2 = video_device(/*stream_index=*/0u).value().id;
  const base::UnguessableToken session_id2 =
      host_->stream_devices_set_->stream_devices[0]
          ->video_device.value()
          .session_id();
  EXPECT_EQ(device_id1, device_id2);
  EXPECT_EQ(session_id1, session_id2);
  EXPECT_NE(label1, label2);
}

// This test generates two streams with video only using two separate render
// frame ids. The same device id but different session ids are expected.
TEST_F(MediaStreamDispatcherHostTest, GenerateStreamsDifferentRenderId) {
  blink::StreamControls controls(false, true);

  // Generate first stream.
  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      std::nullopt, blink::MediaStreamDevice()));
  SetupFakeUI(true);
  GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);

  // Check the latest generated stream.
  EXPECT_FALSE(audio_device(/*stream_index=*/0u).has_value());
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());
  const std::string label1 = host_->label_;
  const std::string device_id1 = video_device(/*stream_index=*/0u).value().id;
  const base::UnguessableToken session_id1 =
      video_device(/*stream_index=*/0u).value().session_id();

  // Generate second stream from another render frame.
  std::unique_ptr<WebContents> other_tab = CreateTestWebContents();
  RenderFrameHost* const other_rfh = other_tab->GetPrimaryMainFrame();
  RenderFrameHostTester::For(other_rfh)->InitializeRenderFrameIfNeeded();

  host_ = std::make_unique<MockMediaStreamDispatcherHost>(
      other_rfh->GetGlobalId(), media_stream_manager_.get(),
      other_rfh->GetDocumentToken());
  host_->set_get_salt_and_origin_cb_for_testing(
      base::BindRepeating(&MediaStreamDispatcherHostTest::GetSaltAndOrigin,
                          base::Unretained(this)));
  host_->SetMediaStreamDeviceObserverForTesting(
      host_->BindNewPipeAndPassRemote());

  GenerateStreamAndWaitForResult(kPageRequestId + 1, controls, expectation);

  // Check the latest generated stream.
  EXPECT_FALSE(audio_device(/*stream_index=*/0u).has_value());
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());
  const std::string label2 = host_->label_;
  const std::string device_id2 = video_device(/*stream_index=*/0u).value().id;
  const base::UnguessableToken session_id2 =
      host_->stream_devices_set_->stream_devices[0]
          ->video_device.value()
          .session_id();
  EXPECT_EQ(device_id1, device_id2);
  EXPECT_NE(session_id1, session_id2);
  EXPECT_NE(label1, label2);
}

TEST_F(MediaStreamDispatcherHostTest, WebContentsNotFocused) {
  blink::StreamControls controls(true, false);

  salt_and_origin_.set_has_focus(false);
  host_->set_get_salt_and_origin_cb_for_testing(
      base::BindRepeating(&MediaStreamDispatcherHostTest::GetSaltAndOrigin,
                          base::Unretained(this)));

  base::RunLoop run_loop;
  EXPECT_CALL(*host_, OnStreamGenerationFailure(
                          kPageRequestId,
                          MediaStreamRequestResult::
                              FAILED_DUE_TO_SHUTDOWN_NO_RFH_CANCELLED_REQUEST));
  host_->OnGenerateStreams(kPageRequestId, controls, run_loop.QuitClosure());
  run_loop.RunUntilIdle();
}

TEST_F(MediaStreamDispatcherHostTest, WebContentsNotFocusedInBackgroundPage) {
  blink::StreamControls controls(true, true);

  SetupFakeUI(true);

  salt_and_origin_.set_has_focus(false);
  salt_and_origin_.set_is_background(true);
  host_->set_get_salt_and_origin_cb_for_testing(
      base::BindRepeating(&MediaStreamDispatcherHostTest::GetSaltAndOrigin,
                          base::Unretained(this)));

  base::RunLoop run_loop;
  host_->OnGenerateStreams(kPageRequestId, controls, run_loop.QuitClosure());

  std::optional<blink::MediaStreamDevice> expected_audio_device;
  if (controls.audio.requested() && !audio_device_descriptions_.empty()) {
    expected_audio_device = blink::MediaStreamDevice();
  }

  std::optional<blink::MediaStreamDevice> expected_video_device;
  if (controls.video.requested() && !stub_video_device_ids_.empty()) {
    expected_video_device = blink::MediaStreamDevice();
  }

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      expected_audio_device, expected_video_device));
  EXPECT_CALL(*host_, OnStreamGenerationSuccess(
                          kPageRequestId, SameTypesAs(std::ref(expectation))))
      .Times(1);

  run_loop.Run();
  EXPECT_TRUE(audio_device(/*stream_index=*/0u).has_value());
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());
}

TEST_F(MediaStreamDispatcherHostTest, WebContentsFocused) {
  blink::StreamControls controls(true, true);

  SetupFakeUI(true);

  salt_and_origin_.set_has_focus(false);
  host_->set_get_salt_and_origin_cb_for_testing(
      base::BindRepeating(&MediaStreamDispatcherHostTest::GetSaltAndOrigin,
                          base::Unretained(this)));

  base::RunLoop run_loop;
  host_->OnGenerateStreams(kPageRequestId, controls, run_loop.QuitClosure());
  run_loop.RunUntilIdle();

  std::optional<blink::MediaStreamDevice> expected_audio_device;
  if (controls.audio.requested() && !audio_device_descriptions_.empty()) {
    expected_audio_device = blink::MediaStreamDevice();
  }

  std::optional<blink::MediaStreamDevice> expected_video_device;
  if (controls.video.requested() && !stub_video_device_ids_.empty()) {
    expected_video_device = blink::MediaStreamDevice();
  }

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      expected_audio_device, expected_video_device));
  EXPECT_CALL(*host_, OnStreamGenerationSuccess(
                          kPageRequestId, SameTypesAs(std::ref(expectation))))
      .Times(1);

  salt_and_origin_.set_has_focus(true);
  host_->set_get_salt_and_origin_cb_for_testing(
      base::BindRepeating(&MediaStreamDispatcherHostTest::GetSaltAndOrigin,
                          base::Unretained(this)));
  host_->OnWebContentsFocused();

  run_loop.Run();
  EXPECT_TRUE(audio_device(/*stream_index=*/0u).has_value());
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());
}

// This test request two streams with video only without waiting for the first
// stream to be generated before requesting the second.
// The same device id and session ids are expected.
TEST_F(MediaStreamDispatcherHostTest, GenerateStreamsWithoutWaiting) {
  blink::StreamControls controls(false, true);

  // Generate first stream.
  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      std::nullopt, blink::MediaStreamDevice()));
  SetupFakeUI(true);
  {
    InSequence s;
    EXPECT_CALL(*host_,
                OnStreamGenerationSuccess(kPageRequestId,
                                          SameTypesAs(std::ref(expectation))));

    // Generate second stream.
    EXPECT_CALL(*host_,
                OnStreamGenerationSuccess(kPageRequestId + 1,
                                          SameTypesAs(std::ref(expectation))));
  }
  base::RunLoop run_loop1;
  base::RunLoop run_loop2;
  host_->OnGenerateStreams(kPageRequestId, controls, run_loop1.QuitClosure());
  host_->OnGenerateStreams(kPageRequestId + 1, controls,
                           run_loop2.QuitClosure());

  run_loop1.Run();
  run_loop2.Run();
}

// Test that we can generate streams where a sourceId is specified in
// the request.
TEST_F(MediaStreamDispatcherHostTest, GenerateStreamsWithSourceId) {
  ASSERT_GE(audio_device_descriptions_.size(), 1u);
  ASSERT_GE(stub_video_device_ids_.size(), 1u);

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      blink::MediaStreamDevice(), blink::MediaStreamDevice()));

  media::AudioDeviceDescriptions::const_iterator audio_it =
      audio_device_descriptions_.begin();
  for (; audio_it != audio_device_descriptions_.end(); ++audio_it) {
    std::string source_id =
        GetHMACForRawMediaDeviceID(salt_and_origin_, audio_it->unique_id);
    ASSERT_FALSE(source_id.empty());
    blink::StreamControls controls(true, true);
    controls.audio.device_ids = {source_id};

    SetupFakeUI(true);
    GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);
    EXPECT_EQ(audio_device(/*stream_index=*/0u).value().id, source_id);
  }

  for (const std::string& device_id : stub_video_device_ids_) {
    std::string source_id =
        GetHMACForRawMediaDeviceID(salt_and_origin_, device_id);
    ASSERT_FALSE(source_id.empty());
    blink::StreamControls controls(true, true);
    controls.video.device_ids = {source_id};

    GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);
    EXPECT_EQ(video_device(/*stream_index=*/0u).value().id, source_id);
  }
}

// Test that generating a stream with an invalid video source id fail.
TEST_F(MediaStreamDispatcherHostTest, GenerateStreamsWithInvalidVideoSourceId) {
  blink::StreamControls controls(true, true);
  controls.video.device_ids = {"invalid source id"};

  GenerateStreamAndWaitForFailure(kPageRequestId, controls,
                                  MediaStreamRequestResult::NO_HARDWARE);
}

// Test that generating a stream with an invalid audio source id fail.
TEST_F(MediaStreamDispatcherHostTest, GenerateStreamsWithInvalidAudioSourceId) {
  blink::StreamControls controls(true, true);
  controls.audio.device_ids = {"invalid source id"};

  GenerateStreamAndWaitForFailure(kPageRequestId, controls,
                                  MediaStreamRequestResult::NO_HARDWARE);
}

TEST_F(MediaStreamDispatcherHostTest, GenerateStreamsNoAvailableVideoDevice) {
  stub_video_device_ids_.clear();
  blink::StreamControls controls(true, true);

  SetupFakeUI(false);
  GenerateStreamAndWaitForFailure(kPageRequestId, controls,
                                  MediaStreamRequestResult::NO_HARDWARE);
}

TEST_F(MediaStreamDispatcherHostTest, StopDeviceInStreamAndRestart) {
  blink::StreamControls controls(true, true);

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      blink::MediaStreamDevice(), blink::MediaStreamDevice()));
  SetupFakeUI(true);
  GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);

  std::string request_label1 = host_->label_;
  blink::MediaStreamDevice current_video_device =
      video_device(/*stream_index=*/0u).value();
  // Expect that 1 audio and 1 video device has been opened.
  EXPECT_EQ(
      2u,
      media_stream_manager_->GetDevicesOpenedByRequest(request_label1).size());

  host_->OnStopStreamDevice(current_video_device.id,
                            current_video_device.session_id());
  EXPECT_EQ(
      1u,
      media_stream_manager_->GetDevicesOpenedByRequest(request_label1).size());

  GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);
  std::string request_label2 = host_->label_;

  blink::MediaStreamDevices request1_devices =
      media_stream_manager_->GetDevicesOpenedByRequest(request_label1);
  blink::MediaStreamDevices request2_devices =
      media_stream_manager_->GetDevicesOpenedByRequest(request_label2);

  ASSERT_EQ(1u, request1_devices.size());
  ASSERT_EQ(2u, request2_devices.size());

  // Test that the same audio device has been opened in both streams.
  EXPECT_TRUE(request1_devices[0].IsSameDevice(request2_devices[0]) ||
              request1_devices[0].IsSameDevice(request2_devices[1]));
}

TEST_F(MediaStreamDispatcherHostTest,
       GenerateTwoStreamsAndStopDeviceWhileWaitingForSecondStream) {
  blink::StreamControls controls(false, true);

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      std::nullopt, blink::MediaStreamDevice()));

  SetupFakeUI(true);
  GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());

  // Generate a second stream.
  EXPECT_CALL(*host_,
              OnStreamGenerationSuccess(kPageRequestId + 1,
                                        SameTypesAs(std::ref(expectation))));

  base::RunLoop run_loop1;
  host_->OnGenerateStreams(kPageRequestId + 1, controls,
                           run_loop1.QuitClosure());

  // Stop the video stream device from stream 1 while waiting for the
  // second stream to be generated.
  host_->OnStopStreamDevice(video_device(/*stream_index=*/0u).value().id,
                            host_->stream_devices_set_->stream_devices[0]
                                ->video_device.value()
                                .session_id());
  run_loop1.Run();

  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());
}

TEST_F(MediaStreamDispatcherHostTest, CancelPendingStreams) {
  blink::StreamControls controls(false, true);

  base::RunLoop run_loop;

  // Create multiple GenerateStream requests.
  size_t streams = 5;
  for (size_t i = 1; i <= streams; ++i) {
    host_->OnGenerateStreams(kPageRequestId + i, controls,
                             run_loop.QuitClosure());
  }

  media_stream_manager_->CancelAllRequests(main_rfh()->GetGlobalId(),
                                           kRequesterId);
  run_loop.RunUntilIdle();
}

TEST_F(MediaStreamDispatcherHostTest, StopGeneratedStreams) {
  blink::StreamControls controls(false, true);

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      std::nullopt, blink::MediaStreamDevice()));

  SetupFakeUI(true);

  // Create first group of streams.
  size_t generated_streams = 3;
  for (size_t i = 0; i < generated_streams; ++i) {
    GenerateStreamAndWaitForResult(kPageRequestId + i, controls, expectation);
  }

  media_stream_manager_->CancelAllRequests(main_rfh()->GetGlobalId(),
                                           kRequesterId);
  base::RunLoop().RunUntilIdle();
}

TEST_F(MediaStreamDispatcherHostTest, CloseFromUI) {
  blink::StreamControls controls(false, true);

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      std::nullopt, blink::MediaStreamDevice()));

  base::OnceClosure close_callback;
  media_stream_manager_->UseFakeUIFactoryForTests(base::BindRepeating(
      [](base::OnceClosure* close_callback) {
        std::unique_ptr<FakeMediaStreamUIProxy> stream_ui =
            std::make_unique<MockMediaStreamUIProxy>();
        EXPECT_CALL(*static_cast<MockMediaStreamUIProxy*>(stream_ui.get()),
                    MockOnStarted(_))
            .WillOnce(MoveArg<0>(close_callback));
        return stream_ui;
      },
      &close_callback));

  GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);

  EXPECT_FALSE(audio_device(/*stream_index=*/0u).has_value());
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());

  ASSERT_TRUE(close_callback);
  EXPECT_CALL(*host_, OnDeviceStopSuccess());
  std::move(close_callback).Run();
  base::RunLoop().RunUntilIdle();
}

// Test that the observer is notified if a video device that is in use is
// being unplugged.
TEST_F(MediaStreamDispatcherHostTest, VideoDeviceUnplugged) {
  blink::StreamControls controls(true, true);

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      blink::MediaStreamDevice(), blink::MediaStreamDevice()));

  SetupFakeUI(true);
  GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);
  EXPECT_TRUE(audio_device(/*stream_index=*/0u).has_value());
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());

  stub_video_device_ids_.clear();

  base::RunLoop run_loop;
  EXPECT_CALL(*host_, OnDeviceStopSuccess())
      .WillOnce(InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  media_stream_manager_->media_devices_manager()->OnDevicesChanged(
      base::SystemMonitor::DEVTYPE_VIDEO_CAPTURE);

  run_loop.Run();
}

// Test that changing the salt invalidates device IDs. Attempts to open an
// invalid device ID result in failure.
TEST_F(MediaStreamDispatcherHostTest, Salt) {
  SetupFakeUI(true);
  blink::StreamControls controls(false, true);

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      std::nullopt, blink::MediaStreamDevice()));

  // Generate first stream.
  GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);
  EXPECT_FALSE(audio_device(/*stream_index=*/0u).has_value());
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());
  const std::string label1 = host_->label_;
  const std::string device_id1 = video_device(/*stream_index=*/0u).value().id;
  EXPECT_TRUE(host_->stream_devices_set_->stream_devices[0]
                  ->video_device.value()
                  .group_id.has_value());
  const std::string group_id1 = *host_->stream_devices_set_->stream_devices[0]
                                     ->video_device.value()
                                     .group_id;
  EXPECT_FALSE(group_id1.empty());

  // Generate second stream with the hashed device ID of the first stream.
  controls.video.device_ids = {device_id1};
  GenerateStreamAndWaitForResult(kPageRequestId + 1, controls, expectation);
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());
  const std::string device_id2 = video_device(/*stream_index=*/0u).value().id;
  EXPECT_TRUE(video_device(/*stream_index=*/0u).value().group_id.has_value());
  const std::string group_id2 =
      *video_device(/*stream_index=*/0u).value().group_id;
  EXPECT_FALSE(group_id2.empty());
  const std::string label2 = host_->label_;
  EXPECT_EQ(device_id1, device_id2);
  EXPECT_EQ(group_id1, group_id2);
  EXPECT_NE(label1, label2);

  // Reset salt and try to generate third stream with the invalidated device ID.
  ResetMediaDeviceIDSalt();
  GenerateStreamAndWaitForFailure(kPageRequestId + 2, controls,
                                  MediaStreamRequestResult::NO_HARDWARE);
}

TEST_F(MediaStreamDispatcherHostTest, GetOpenDeviceWithoutFeatureFails) {
  EXPECT_CALL(
      *this,
      MockOnBadMessage(main_rfh()->GetGlobalId().child_id,
                       bad_message::MSDH_GET_OPEN_DEVICE_USE_WITHOUT_FEATURE));

  base::RunLoop loop;
  GetOpenDevice(/*request_id=*/0,
                /*session_id=*/base::UnguessableToken(),
                /*transfer_id=*/base::UnguessableToken(),
                base::BindOnce([](MediaStreamRequestResult result,
                                  blink::mojom::GetOpenDeviceResponsePtr ptr) {
                  EXPECT_EQ(MediaStreamRequestResult::NOT_SUPPORTED, result);
                  EXPECT_FALSE(ptr);
                }).Then(loop.QuitClosure()));
  loop.Run();
}

TEST_F(MediaStreamDispatcherHostTest, GetOpenDeviceSucceeds) {
  scoped_feature_list_.Reset();
  scoped_feature_list_
      .InitFromCommandLine(/*enable_features=*/
                           "UserMediaCaptureOnFocus,GetAllScreensMedia,"
                           "MediaStreamTrackTransfer",
                           /*disable_features=*/"");
  base::RunLoop loop;

  // Generate stream.
  SetupFakeUI(true);
  blink::StreamControls controls(false, true);
  controls.video.stream_type =
      blink::mojom::MediaStreamType::DISPLAY_VIDEO_CAPTURE;

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      std::nullopt, blink::MediaStreamDevice()));
  GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);
  EXPECT_TRUE(video_device(/*stream_index=*/0u).has_value());
  blink::MediaStreamDevice current_video_device =
      video_device(/*stream_index=*/0u).value();
  const base::UnguessableToken session_id = current_video_device.session_id();

  // Get stream generated above.
  base::UnguessableToken transfer_id = base::UnguessableToken::Create();
  GetOpenDevice(/*request_id=*/1, session_id, transfer_id,
                base::BindOnce(
                    [](const std::string device_id,
                       const base::UnguessableToken& session_id,
                       MediaStreamRequestResult result,
                       blink::mojom::GetOpenDeviceResponsePtr ptr) {
                      EXPECT_EQ(MediaStreamRequestResult::OK, result);
                      EXPECT_TRUE(ptr);
                      EXPECT_EQ(ptr->device.id, device_id);
                      EXPECT_NE(ptr->device.session_id(), session_id);
                    },
                    current_video_device.id, session_id)
                    .Then(loop.QuitClosure()));

  // Keep MediaStreamDevice alive for GetOpenDevice to complete.
  KeepDeviceAliveForTransfer(
      session_id, transfer_id, base::BindOnce([](bool device_found) {
                                 EXPECT_TRUE(device_found);
                               }).Then(base::BindLambdaForTesting([&]() {
        host_->OnStopStreamDevice(current_video_device.id, session_id);
      })));
  loop.Run();
}

TEST_F(MediaStreamDispatcherHostTest,
       RegisterAndUnregisterWithMediaStreamManager) {
  {
    mojo::Remote<blink::mojom::MediaStreamDispatcherHost> client;
    MediaStreamDispatcherHost::Create(main_rfh()->GetGlobalId(),
                                      media_stream_manager_.get(),
                                      client.BindNewPipeAndPassReceiver());
    EXPECT_TRUE(client.is_bound());
    EXPECT_EQ(media_stream_manager_->num_dispatcher_hosts(), 1u);
  }

  task_environment()->RunUntilIdle();
  // At this point, the pipe is closed and the MediaStreamDispatcherHost should
  // be removed from MediaStreamManager.
  EXPECT_EQ(media_stream_manager_->num_dispatcher_hosts(), 0u);
}

// A host that is created for a document is closed when MediaStreamManager
// closes the hosts of that document, even though its pipe is still open.
TEST_F(MediaStreamDispatcherHostTest,
       HostCreatedForDocumentIsClosedWithItsDocument) {
  const blink::DocumentToken document_token = main_rfh()->GetDocumentToken();
  const blink::DocumentToken other_document_token;
  mojo::Remote<blink::mojom::MediaStreamDispatcherHost> document_client;
  base::test::TestFuture<void> document_client_closed;
  MediaStreamDispatcherHost::CreateForDocument(
      main_rfh()->GetGlobalId(), media_stream_manager_.get(), document_token,
      document_client.BindNewPipeAndPassReceiver());
  document_client.set_disconnect_handler(document_client_closed.GetCallback());

  mojo::Remote<blink::mojom::MediaStreamDispatcherHost> other_client;
  MediaStreamDispatcherHost::CreateForDocument(
      main_rfh()->GetGlobalId(), media_stream_manager_.get(),
      other_document_token, other_client.BindNewPipeAndPassReceiver());
  EXPECT_EQ(media_stream_manager_->num_dispatcher_hosts(), 2u);

  media_stream_manager_->CloseHostsAndRequestsForDocument(document_token);
  EXPECT_EQ(media_stream_manager_->num_dispatcher_hosts(), 1u);
  EXPECT_TRUE(document_client_closed.Wait());
  other_client.FlushForTesting();
  EXPECT_TRUE(other_client.is_connected());
}

// A request that waits for its tab to get focus is held by the host, not by
// MediaStreamManager. MediaStreamManager has to tell the host to fail it when
// the requests of the host's document are cancelled.
TEST_F(MediaStreamDispatcherHostTest,
       CancelAllRequestsForDocumentFailsRequestWaitingForFocus) {
  salt_and_origin_.set_has_focus(false);
  mojo::Remote<blink::mojom::MediaStreamDispatcherHost> remote;
  MockMediaStreamDispatcherHost* const host = CreateRegisteredHost(remote);

  blink::StreamControls controls(/*request_audio=*/true,
                                 /*request_video=*/false);
  base::RunLoop run_loop;
  EXPECT_CALL(*host, OnStreamGenerationSuccess(_, _)).Times(0);
  EXPECT_CALL(*host, OnStreamGenerationFailure(_, _)).Times(0);
  host->OnGenerateStreams(kPageRequestId, controls, run_loop.QuitClosure());
  // Wait until the request has passed its checks and waits for focus.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return host->num_requests_waiting_for_focus() == 1u; }));
  testing::Mock::VerifyAndClearExpectations(host);

  EXPECT_CALL(*host, OnStreamGenerationFailure(
                         kPageRequestId,
                         MediaStreamRequestResult::
                             FAILED_DUE_TO_SHUTDOWN_NO_RFH_CANCELLED_REQUEST));
  media_stream_manager_->CancelAllRequestsForDocument(
      main_rfh()->GetDocumentToken());
  run_loop.Run();
  // The host stays registered, so that its document can use it again.
  EXPECT_EQ(media_stream_manager_->num_dispatcher_hosts(), 1u);
}

// A GenerateStreams() request whose UI-thread checks are still in flight when
// CancelAllRequestsForDocument() runs must fail when it returns to the IO
// thread, while leaving the host usable for later requests.
TEST_F(MediaStreamDispatcherHostTest,
       CancelAllRequestsForDocumentFailsInFlightGenerateStreams) {
  const blink::DocumentToken document_token = main_rfh()->GetDocumentToken();
  mojo::Remote<blink::mojom::MediaStreamDispatcherHost> remote;
  MockMediaStreamDispatcherHost* const host = CreateRegisteredHost(remote);

  blink::StreamControls controls(/*request_audio=*/true,
                                 /*request_video=*/false);
  base::RunLoop cancel_loop;
  EXPECT_CALL(*host, OnStreamGenerationFailure(
                         kPageRequestId,
                         MediaStreamRequestResult::
                             FAILED_DUE_TO_SHUTDOWN_NO_RFH_CANCELLED_REQUEST));
  host->OnGenerateStreams(kPageRequestId, controls, cancel_loop.QuitClosure());

  // Cancel while the UI-thread check / salt lookup is still in flight.
  media_stream_manager_->CancelAllRequestsForDocument(document_token);
  cancel_loop.Run();
  EXPECT_EQ(media_stream_manager_->num_dispatcher_hosts(), 1u);

  // A subsequent request on the same host succeeds.
  SetupFakeUI(true);
  base::RunLoop next_loop;
  EXPECT_CALL(*host, OnStreamGenerationSuccess(kPageRequestId + 1, _));
  host->OnGenerateStreams(kPageRequestId + 1, controls,
                          next_loop.QuitClosure());
  next_loop.Run();
}

// A GetOpenDevice() request whose UI-thread lookup is still in flight when
// CancelAllRequestsForDocument() runs must fail when it returns to the IO
// thread.
TEST_F(MediaStreamDispatcherHostTest,
       CancelAllRequestsForDocumentFailsInFlightGetOpenDevice) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitFromCommandLine(
      /*enable_features=*/
      "UserMediaCaptureOnFocus,GetAllScreensMedia,MediaStreamTrackTransfer",
      /*disable_features=*/"");

  const blink::DocumentToken document_token = main_rfh()->GetDocumentToken();
  mojo::Remote<blink::mojom::MediaStreamDispatcherHost> remote;
  MockMediaStreamDispatcherHost* const host = CreateRegisteredHost(remote);

  base::test::TestFuture<MediaStreamRequestResult,
                         blink::mojom::GetOpenDeviceResponsePtr>
      future;
  static_cast<blink::mojom::MediaStreamDispatcherHost*>(host)->GetOpenDevice(
      kPageRequestId, base::UnguessableToken::Create(),
      base::UnguessableToken::Create(), future.GetCallback());

  // Cancel while the UI-thread salt lookup is still in flight.
  media_stream_manager_->CancelAllRequestsForDocument(document_token);

  EXPECT_EQ(future.Get<0>(),
            MediaStreamRequestResult::
                FAILED_DUE_TO_SHUTDOWN_NO_RFH_CANCELLED_REQUEST);
  EXPECT_FALSE(future.Get<1>());
  EXPECT_EQ(media_stream_manager_->num_dispatcher_hosts(), 1u);
}

// TODO(crbug.com/40216442): Add test cases for multi stream generation.

class MediaStreamDispatcherHostActiveRfhTest
    : public MediaStreamDispatcherHostTest,
      public ::testing::WithParamInterface<bool> {
 public:
  MediaStreamDispatcherHostActiveRfhTest() : active_rfh_(GetParam()) {}
  ~MediaStreamDispatcherHostActiveRfhTest() override = default;

 protected:
  const bool active_rfh_;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    MediaStreamDispatcherHostActiveRfhTest,
    Bool(),
    [](const testing::TestParamInfo<
        MediaStreamDispatcherHostActiveRfhTest::ParamType>& info) {
      return info.param ? "Active" : "Inactive";
    });

TEST_P(MediaStreamDispatcherHostActiveRfhTest,
       CanOnlyGenerateStreamsIfRfhActive) {
  stub_video_device_ids_.emplace_back(kRegularVideoDeviceId2);
  blink::StreamControls controls(/*request_audio=*/false,
                                 /*request_video=*/true);

  blink::mojom::StreamDevicesSet expectation;
  expectation.stream_devices.emplace_back(blink::mojom::StreamDevices::New(
      std::nullopt, blink::MediaStreamDevice()));
  SetupFakeUI(true);

  if (active_rfh_) {
    GenerateStreamAndWaitForResult(kPageRequestId, controls, expectation);
  } else {
    EnterBackForwardCache();
    GenerateStreamAndWaitForFailure(
        kPageRequestId, controls,
        MediaStreamRequestResult::FAILED_DUE_TO_SHUTDOWN_NO_RFH_IN_DISPATCHER);
  }
}

TEST_F(MediaStreamDispatcherHostTest, GetOpenDeviceRejectedWhenRfhInactive) {
  base::test::ScopedFeatureList feature_list(
      features::kMediaStreamTrackTransfer);

  EnterBackForwardCache();

  base::test::TestFuture<MediaStreamRequestResult,
                         blink::mojom::GetOpenDeviceResponsePtr>
      future;
  GetOpenDevice(/*request_id=*/1, base::UnguessableToken::Create(),
                base::UnguessableToken::Create(), future.GetCallback());
  EXPECT_EQ(
      future.Get<0>(),
      MediaStreamRequestResult::FAILED_DUE_TO_SHUTDOWN_NO_RFH_IN_DISPATCHER);
  EXPECT_FALSE(future.Get<1>());
}

TEST_F(MediaStreamDispatcherHostTest,
       GetOpenDeviceRejectedWhenDocumentReplaced) {
  base::test::ScopedFeatureList feature_list(
      features::kMediaStreamTrackTransfer);

  base::test::TestFuture<MediaStreamRequestResult,
                         blink::mojom::GetOpenDeviceResponsePtr>
      future;
  GetOpenDevice(/*request_id=*/1, base::UnguessableToken::Create(),
                base::UnguessableToken::Create(), future.GetCallback());

  // Replace the document before the UI-thread check runs.
  RenderFrameHostImpl::From(main_rfh())
      ->ReinitializeDocumentAssociatedDataForTesting();

  EXPECT_EQ(
      future.Get<0>(),
      MediaStreamRequestResult::FAILED_DUE_TO_SHUTDOWN_NO_RFH_IN_DISPATCHER);
  EXPECT_FALSE(future.Get<1>());
}

constexpr auto kAllMediaStreamTypes = [] {
  constexpr size_t kNumTypes =
      static_cast<size_t>(blink::mojom::MediaStreamType::NUM_MEDIA_TYPES) -
      static_cast<size_t>(blink::mojom::MediaStreamType::NO_SERVICE);
  std::array<blink::mojom::MediaStreamType, kNumTypes> types{};
  for (size_t i = 0; i < kNumTypes; ++i) {
    types[i] = static_cast<blink::mojom::MediaStreamType>(
        static_cast<size_t>(blink::mojom::MediaStreamType::NO_SERVICE) + i);
  }
  return types;
}();

class MediaStreamDispatcherHostStreamTypeCombinationTest
    : public MediaStreamDispatcherHostTest,
      public ::testing::WithParamInterface<
          std::tuple<blink::mojom::MediaStreamType,
                     blink::mojom::MediaStreamType>> {};

TEST_P(MediaStreamDispatcherHostStreamTypeCombinationTest,
       GenerateStreamWithStreamTypeCombination) {
  using enum blink::mojom::MediaStreamType;

  constexpr auto kValidCombinations = base::MakeFixedFlatSet<ParamType>({
      {NO_SERVICE, NO_SERVICE},
      {NO_SERVICE, DEVICE_VIDEO_CAPTURE},
      {NO_SERVICE, GUM_TAB_VIDEO_CAPTURE},
      {NO_SERVICE, GUM_DESKTOP_VIDEO_CAPTURE},
      {NO_SERVICE, DISPLAY_VIDEO_CAPTURE},
      {NO_SERVICE, DISPLAY_VIDEO_CAPTURE_SET},
      {NO_SERVICE, DISPLAY_VIDEO_CAPTURE_THIS_TAB},
      {DEVICE_AUDIO_CAPTURE, NO_SERVICE},
      {DEVICE_AUDIO_CAPTURE, DEVICE_VIDEO_CAPTURE},
      {GUM_TAB_AUDIO_CAPTURE, NO_SERVICE},
      {GUM_TAB_AUDIO_CAPTURE, GUM_TAB_VIDEO_CAPTURE},
      {GUM_DESKTOP_AUDIO_CAPTURE, GUM_DESKTOP_VIDEO_CAPTURE},
      {DISPLAY_AUDIO_CAPTURE, NO_SERVICE},
      {DISPLAY_AUDIO_CAPTURE, DISPLAY_VIDEO_CAPTURE},
      {DISPLAY_AUDIO_CAPTURE, DISPLAY_VIDEO_CAPTURE_THIS_TAB},
  });

  blink::StreamControls controls;
  std::tie(controls.audio.stream_type, controls.video.stream_type) = GetParam();

  SetupFakeUI(true);

  const bool is_valid = kValidCombinations.contains(GetParam());
  EXPECT_CALL(*this, MockOnBadMessage(
                         main_rfh()->GetGlobalId().child_id,
                         bad_message::MSDH_INVALID_STREAM_TYPE_COMBINATION))
      .Times(is_valid ? 0 : 1);

  host_->OnGenerateStreams(kPageRequestId, controls);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    MediaStreamDispatcherHostStreamTypeCombinationTest,
    ::testing::Combine(::testing::ValuesIn(kAllMediaStreamTypes),
                       ::testing::ValuesIn(kAllMediaStreamTypes)));

class DocumentMediaStreamHostTrackerTest
    : public MediaStreamDispatcherHostTest {
 protected:
  template <typename Interface>
  struct BoundHost {
    mojo::Remote<Interface> remote;
    base::test::TestFuture<void> disconnected;
  };

  std::unique_ptr<BoundHost<blink::mojom::MediaStreamDispatcherHost>>
  BindDispatcherHost(RenderFrameHost* rfh) {
    auto host =
        std::make_unique<BoundHost<blink::mojom::MediaStreamDispatcherHost>>();
    DocumentMediaStreamHostTracker::BindMediaStreamDispatcherHost(
        rfh, host->remote.BindNewPipeAndPassReceiver());
    host->remote.set_disconnect_handler(host->disconnected.GetCallback());
    return host;
  }

  std::unique_ptr<BoundHost<media::mojom::VideoCaptureHost>>
  BindVideoCaptureHost(RenderFrameHost* rfh) {
    auto host = std::make_unique<BoundHost<media::mojom::VideoCaptureHost>>();
    DocumentMediaStreamHostTracker::BindVideoCaptureHost(
        rfh, host->remote.BindNewPipeAndPassReceiver());
    host->remote.set_disconnect_handler(host->disconnected.GetCallback());
    return host;
  }
};

TEST_F(DocumentMediaStreamHostTrackerTest,
       CancelActiveStreamsAndKeepPipeOnBackForwardCacheEntryAndRestore) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://test.com/page1.html"));
  SetupFakeUI(true);

  auto dispatcher = BindDispatcherHost(main_rfh());
  auto video_capture = BindVideoCaptureHost(main_rfh());

  auto first_result = GenerateDisplayStream(dispatcher->remote, kPageRequestId);
  ASSERT_TRUE(first_result.has_value());
  EXPECT_EQ(
      media_stream_manager_->GetDevicesOpenedByRequest(*first_result).size(),
      1u);
  EXPECT_EQ(media_stream_manager_->num_dispatcher_hosts(), 1u);
  EXPECT_EQ(media_stream_manager_->num_video_capture_hosts(), 1u);

  // Entering BackForwardCache cancels active captures while keeping the idle
  // MediaStreamDispatcherHost pipe connected for potential restoration.
  EnterBackForwardCache();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return media_stream_manager_->GetDevicesOpenedByRequest(*first_result)
        .empty();
  }));
  dispatcher->remote.FlushForTesting();
  EXPECT_TRUE(dispatcher->remote.is_connected());
  video_capture->remote.FlushForTesting();
  EXPECT_TRUE(video_capture->remote.is_connected());
  EXPECT_EQ(media_stream_manager_->num_video_capture_hosts(), 1u);

  // Requests sent while in BackForwardCache are rejected.
  EXPECT_EQ(GenerateDisplayStream(dispatcher->remote, kPageRequestId + 1),
            base::unexpected(MediaStreamRequestResult::
                                 FAILED_DUE_TO_SHUTDOWN_NO_RFH_IN_DISPATCHER));

  // Restoring from BackForwardCache allows the existing remote to be reused.
  SetupFakeUI(true);
  RestoreFromBackForwardCache();
  auto restored_result =
      GenerateDisplayStream(dispatcher->remote, kPageRequestId + 2);
  ASSERT_TRUE(restored_result.has_value());
  EXPECT_EQ(
      media_stream_manager_->GetDevicesOpenedByRequest(*restored_result).size(),
      1u);
}

// A document that starts to run its unload handlers is on its way out. Its
// hosts are closed and its streams are cancelled, even though their pipes are
// still open.
TEST_F(DocumentMediaStreamHostTrackerTest, CloseHostsAndCancelStreamsOnUnload) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://test.com/page1.html"));
  SetupFakeUI(true);

  auto dispatcher = BindDispatcherHost(main_rfh());
  auto video_capture = BindVideoCaptureHost(main_rfh());

  auto result = GenerateDisplayStream(dispatcher->remote, kPageRequestId);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(media_stream_manager_->GetDevicesOpenedByRequest(*result).size(),
            1u);

  RenderFrameHostImpl::From(main_rfh())
      ->SetLifecycleState(
          RenderFrameHostLifecycleStateImpl::kRunningUnloadHandlers);
  ASSERT_TRUE(dispatcher->disconnected.Wait());
  ASSERT_TRUE(video_capture->disconnected.Wait());

  EXPECT_TRUE(
      media_stream_manager_->GetDevicesOpenedByRequest(*result).empty());
  EXPECT_EQ(media_stream_manager_->num_dispatcher_hosts(), 0u);
  EXPECT_EQ(media_stream_manager_->num_video_capture_hosts(), 0u);
}

TEST_F(DocumentMediaStreamHostTrackerTest,
       CloseHostsAndCancelStreamsOnNavigation) {
  web_contents()->GetController().GetBackForwardCache().DisableForTesting(
      BackForwardCache::TEST_REQUIRES_NO_CACHING);
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://test.com/page1.html"));

  auto main_dispatcher = BindDispatcherHost(main_rfh());
  auto main_video = BindVideoCaptureHost(main_rfh());

  std::unique_ptr<WebContents> other_tab = CreateTestWebContents();
  NavigationSimulator::NavigateAndCommitFromBrowser(
      other_tab.get(), GURL("https://other-tab.com/index.html"));
  auto other_dispatcher = BindDispatcherHost(other_tab->GetPrimaryMainFrame());

  SetupFakeUI(true);
  auto main_result =
      GenerateDisplayStream(main_dispatcher->remote, kPageRequestId);
  ASSERT_TRUE(main_result.has_value());

  SetupFakeUI(true);
  auto other_result =
      GenerateDisplayStream(other_dispatcher->remote, kPageRequestId + 1);
  ASSERT_TRUE(other_result.has_value());

  // Same-document navigation preserves active streams and Mojo pipes.
  NavigationSimulator::CreateRendererInitiated(
      GURL("https://test.com/page1.html#section"), main_rfh())
      ->CommitSameDocument();
  main_dispatcher->remote.FlushForTesting();
  main_video->remote.FlushForTesting();

  EXPECT_EQ(
      media_stream_manager_->GetDevicesOpenedByRequest(*main_result).size(),
      1u);
  EXPECT_TRUE(main_dispatcher->remote.is_connected());
  EXPECT_TRUE(main_video->remote.is_connected());

  // Cross-document navigation cancels main_rfh's stream and closes its pipes,
  // even though main_dispatcher and main_video are held open, while leaving
  // other_tab's stream and pipe intact.
  NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://other.example/page.html"), main_rfh());
  ASSERT_TRUE(main_dispatcher->disconnected.Wait());
  ASSERT_TRUE(main_video->disconnected.Wait());

  EXPECT_TRUE(
      media_stream_manager_->GetDevicesOpenedByRequest(*main_result).empty());
  EXPECT_EQ(
      media_stream_manager_->GetDevicesOpenedByRequest(*other_result).size(),
      1u);
  other_dispatcher->remote.FlushForTesting();
  EXPECT_TRUE(other_dispatcher->remote.is_connected());
}

// Closing a tab deletes its frames. The hosts of their documents are closed
// and their streams are cancelled, even though their pipes are still open.
TEST_F(DocumentMediaStreamHostTrackerTest,
       CloseHostsAndCancelStreamsOnFrameDeletion) {
  std::unique_ptr<WebContents> other_tab = CreateTestWebContents();
  NavigationSimulator::NavigateAndCommitFromBrowser(
      other_tab.get(), GURL("https://other-tab.com/index.html"));
  auto dispatcher = BindDispatcherHost(other_tab->GetPrimaryMainFrame());

  SetupFakeUI(true);
  auto result = GenerateDisplayStream(dispatcher->remote, kPageRequestId);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(media_stream_manager_->GetDevicesOpenedByRequest(*result).size(),
            1u);

  other_tab.reset();
  ASSERT_TRUE(dispatcher->disconnected.Wait());
  EXPECT_TRUE(
      media_stream_manager_->GetDevicesOpenedByRequest(*result).empty());
}

TEST_F(DocumentMediaStreamHostTrackerTest,
       SameRfhDocumentReplacementDoesNotCancelNewDocumentStream) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://test.com/doc1.html"));

  auto doc1 = BindDispatcherHost(main_rfh());

  SetupFakeUI(true);
  auto doc1_result = GenerateDisplayStream(doc1->remote, kPageRequestId);
  ASSERT_TRUE(doc1_result.has_value());

  // Simulate replacing DocumentAssociatedData on the exact same RenderFrameHost
  // (identical GlobalRenderFrameHostId) and immediately binding and starting a
  // stream for the new document before queued IO tasks run.
  RenderFrameHostImpl::From(main_rfh())
      ->ReinitializeDocumentAssociatedDataForTesting();

  auto doc2 = BindDispatcherHost(main_rfh());

  SetupFakeUI(true);
  auto doc2_result = GenerateDisplayStream(doc2->remote, kPageRequestId + 1);
  ASSERT_TRUE(doc2_result.has_value());
  ASSERT_TRUE(doc1->disconnected.Wait());

  EXPECT_TRUE(
      media_stream_manager_->GetDevicesOpenedByRequest(*doc1_result).empty());
  EXPECT_EQ(
      media_stream_manager_->GetDevicesOpenedByRequest(*doc2_result).size(),
      1u);
  doc2->remote.FlushForTesting();
  EXPECT_TRUE(doc2->remote.is_connected());
}

// A renderer that crashes takes its RenderFrame with it, but the
// RenderFrameHost and its document data stay around until the next navigation.
// The hosts must be closed even if their pipes are still open.
TEST_F(DocumentMediaStreamHostTrackerTest,
       CloseHostsAndCancelStreamsOnRendererCrash) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://test.com/page1.html"));
  SetupFakeUI(true);

  auto dispatcher = BindDispatcherHost(main_rfh());
  auto video_capture = BindVideoCaptureHost(main_rfh());

  auto result = GenerateDisplayStream(dispatcher->remote, kPageRequestId);
  ASSERT_TRUE(result.has_value());

  process()->SimulateCrash();
  ASSERT_TRUE(dispatcher->disconnected.Wait());
  ASSERT_TRUE(video_capture->disconnected.Wait());

  EXPECT_TRUE(
      media_stream_manager_->GetDevicesOpenedByRequest(*result).empty());
  EXPECT_EQ(media_stream_manager_->num_dispatcher_hosts(), 0u);
  EXPECT_EQ(media_stream_manager_->num_video_capture_hosts(), 0u);

  // Binding new hosts on the crashed frame is rejected because the RenderFrame
  // is no longer live.
  auto crashed_msdh = BindDispatcherHost(main_rfh());
  auto crashed_vch = BindVideoCaptureHost(main_rfh());

  ASSERT_TRUE(crashed_msdh->disconnected.Wait());
  ASSERT_TRUE(crashed_vch->disconnected.Wait());
  EXPECT_EQ(media_stream_manager_->num_dispatcher_hosts(), 0u);
  EXPECT_EQ(media_stream_manager_->num_video_capture_hosts(), 0u);
}

TEST_F(DocumentMediaStreamHostTrackerTest, RejectBindingWhenInactive) {
  EnterBackForwardCache();

  auto inactive_msdh = BindDispatcherHost(main_rfh());
  auto inactive_vch = BindVideoCaptureHost(main_rfh());

  ASSERT_TRUE(inactive_msdh->disconnected.Wait());
  ASSERT_TRUE(inactive_vch->disconnected.Wait());
  EXPECT_EQ(media_stream_manager_->num_dispatcher_hosts(), 0u);
  EXPECT_EQ(media_stream_manager_->num_video_capture_hosts(), 0u);
}

// A request that waits for its tab to get focus is held by the host, not by
// MediaStreamManager, so the host has to be told to fail it when its document
// stops being active.
TEST_F(MediaStreamDispatcherHostTest, CancelPendingFocusRequestsWhenInactive) {
  salt_and_origin_.set_has_focus(false);
  // Create the tracker as BindMediaStreamDispatcherHost() does in production.
  DocumentMediaStreamHostTracker::GetOrCreateForCurrentDocument(main_rfh());
  mojo::Remote<blink::mojom::MediaStreamDispatcherHost> remote;
  MockMediaStreamDispatcherHost* const host = CreateRegisteredHost(remote);

  blink::StreamControls controls(/*request_audio=*/true,
                                 /*request_video=*/false);
  base::RunLoop run_loop;
  EXPECT_CALL(*host, OnStreamGenerationFailure(
                         kPageRequestId,
                         MediaStreamRequestResult::
                             FAILED_DUE_TO_SHUTDOWN_NO_RFH_CANCELLED_REQUEST));
  host->OnGenerateStreams(kPageRequestId, controls, run_loop.QuitClosure());
  // Wait until the request has passed its checks and waits for focus.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return host->num_requests_waiting_for_focus() == 1u; }));

  EnterBackForwardCache();
  run_loop.Run();
}

// A document can enter the back/forward cache while its host is being bound.
// The host is kept for when the document is restored, so it must still be told
// when its tab gets focus.
TEST_F(MediaStreamDispatcherHostTest,
       RequestGetsFocusAfterBackForwardCacheEntryDuringBind) {
  salt_and_origin_.set_has_focus(false);
  mojo::Remote<blink::mojom::MediaStreamDispatcherHost> remote;
  MockMediaStreamDispatcherHost* const host = CreateRegisteredHost(remote);

  // The host starts to observe its WebContents from a task on the UI thread.
  // Enter the cache before that task runs.
  EnterBackForwardCache();
  RunPostedUIThreadTasksAndReplies();
  RestoreFromBackForwardCache();

  SetupFakeUI(true);
  blink::StreamControls controls(/*request_audio=*/false,
                                 /*request_video=*/true);
  base::RunLoop run_loop;
  EXPECT_CALL(*host, OnStreamGenerationSuccess(kPageRequestId, _));
  host->OnGenerateStreams(kPageRequestId, controls, run_loop.QuitClosure());
  // Wait until the request has passed its checks and waits for focus.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return host->num_requests_waiting_for_focus() == 1u; }));

  static_cast<WebContentsImpl*>(web_contents())
      ->NotifyWebContentsFocused(main_rfh()->GetRenderWidgetHost());
  run_loop.Run();
}

// A tab can get focus while one of its documents is in the back/forward cache.
// That must not start a request of the cached document that waits for focus.
TEST_F(MediaStreamDispatcherHostTest, FocusIsIgnoredWhileInBackForwardCache) {
  salt_and_origin_.set_has_focus(false);
  mojo::Remote<blink::mojom::MediaStreamDispatcherHost> remote;
  MockMediaStreamDispatcherHost* const host = CreateRegisteredHost(remote);

  SetupFakeUI(true);
  blink::StreamControls controls(/*request_audio=*/false,
                                 /*request_video=*/true);
  base::RunLoop run_loop;
  host->OnGenerateStreams(kPageRequestId, controls, run_loop.QuitClosure());
  // Wait until the request has passed its checks and waits for focus.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return host->num_requests_waiting_for_focus() == 1u; }));

  // This document has no DocumentMediaStreamHostTracker, so entering the cache
  // does not cancel the request.
  EnterBackForwardCache();
  static_cast<WebContentsImpl*>(web_contents())
      ->NotifyWebContentsFocused(main_rfh()->GetRenderWidgetHost());
  RunPostedUIThreadTasksAndReplies();
  EXPECT_EQ(host->num_requests_waiting_for_focus(), 1u);

  RestoreFromBackForwardCache();
  EXPECT_CALL(*host, OnStreamGenerationSuccess(kPageRequestId, _));
  static_cast<WebContentsImpl*>(web_contents())
      ->NotifyWebContentsFocused(main_rfh()->GetRenderWidgetHost());
  run_loop.Run();
}

// A frame can commit another document between the moment a request is sent and
// the moment it is checked on the UI thread. The request must not be served on
// behalf of the new document.
TEST_F(MediaStreamDispatcherHostTest,
       RejectRequestSentBeforeDocumentWasReplaced) {
  mojo::Remote<blink::mojom::MediaStreamDispatcherHost> remote;
  MockMediaStreamDispatcherHost* const host = CreateRegisteredHost(remote);

  blink::StreamControls controls(/*request_audio=*/false,
                                 /*request_video=*/true);
  base::RunLoop run_loop;
  EXPECT_CALL(*host, OnStreamGenerationFailure(
                         kPageRequestId,
                         MediaStreamRequestResult::
                             FAILED_DUE_TO_SHUTDOWN_NO_RFH_IN_DISPATCHER));
  host->OnGenerateStreams(kPageRequestId, controls, run_loop.QuitClosure());

  // The request is checked by a task on the UI thread. Replace the document
  // before that task runs.
  RenderFrameHostImpl::From(main_rfh())
      ->ReinitializeDocumentAssociatedDataForTesting();
  run_loop.Run();
}

TEST_F(MediaStreamDispatcherHostTest, RejectInFlightSaltLookupWhenDeactivated) {
  base::test::TestFuture<MediaDeviceSaltAndOriginCallback> salt_lookup_future;
  host_->set_get_salt_and_origin_cb_for_testing(base::BindLambdaForTesting(
      [&](GlobalRenderFrameHostId, MediaDeviceSaltAndOriginCallback cb) {
        salt_lookup_future.SetValue(std::move(cb));
      }));

  blink::StreamControls controls(/*request_audio=*/true,
                                 /*request_video=*/false);
  base::RunLoop run_loop;
  EXPECT_CALL(*host_, OnStreamGenerationFailure(
                          kPageRequestId,
                          MediaStreamRequestResult::
                              FAILED_DUE_TO_SHUTDOWN_NO_RFH_IN_DISPATCHER));
  host_->OnGenerateStreams(kPageRequestId, controls, run_loop.QuitClosure());
  MediaDeviceSaltAndOriginCallback deferred_salt_cb = salt_lookup_future.Take();

  // Deactivate the frame while the async salt lookup is in flight.
  EnterBackForwardCache();

  // Completing the in-flight salt lookup now fails because the frame is no
  // longer active.
  std::move(deferred_salt_cb).Run(salt_and_origin_);
  run_loop.Run();
}

class MediaStreamDispatcherHostMultiCaptureTest
    : public RenderViewHostTestHarness {
 public:
  MediaStreamDispatcherHostMultiCaptureTest() {
    SetBrowserClientForTesting(&content_browser_client_);
  }

  void SetUp() override {
    RenderViewHostTestHarness::SetUp();
    RenderFrameHostTester::For(main_rfh())->InitializeRenderFrameIfNeeded();
  }

  void NavigateToIsolatedApp() {
    auto simulator = NavigationSimulator::CreateBrowserInitiated(
        GURL("https://isolated.app"), web_contents());
    auto headers =
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
    headers->AddHeader("Cross-Origin-Embedder-Policy", "require-corp");
    headers->AddHeader("Cross-Origin-Opener-Policy", "same-origin");
    simulator->SetResponseHeaders(headers);
    simulator->SetPermissionsPolicyHeader(
        {network::ParsedPermissionsPolicyDeclaration(
            network::mojom::PermissionsPolicyFeature::kCrossOriginIsolated,
            /*allowed_origins=*/{},
            /*self_if_matches=*/std::nullopt,
            /*matches_all_origins=*/true,
            /*matches_opaque_src=*/false)});
    simulator->Commit();
  }

 protected:
  GlobalRenderFrameHostId global_rfh_id() {
    return static_cast<RenderFrameHostImpl*>(main_rfh())->GetGlobalId();
  }

  MockContentBrowserClient content_browser_client_;
};

TEST_F(MediaStreamDispatcherHostMultiCaptureTest,
       NoRenderFrameHostMultiCaptureNotAllowed) {
  GlobalRenderFrameHostId main_rfh_global_id = global_rfh_id();
  // Use a wrong id
  auto main_render_process_id = ChildProcessId::FromUnsafeValue(
      main_rfh_global_id.child_id.GetUnsafeValue() - 1);
  int render_frame_id = main_rfh_global_id.frame_routing_id - 1;

  base::test::TestFuture<UIThreadCheckResult> future;
  MediaStreamDispatcherHost::CheckRequestAllScreensAllowed(
      /*get_salt_and_origin_cb=*/
      base::BindOnce([](MediaDeviceSaltAndOriginCallback callback) {
        std::move(callback).Run(
            MediaDeviceSaltAndOrigin(/*device_id_salt=*/"", url::Origin()));
      }),
      future.GetCallback(),
      RenderFrameHost::FromID({main_render_process_id, render_frame_id}));
  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get<UIThreadCheckResult>().has_value());
}

TEST_F(MediaStreamDispatcherHostMultiCaptureTest,
       RenderFrameHostExistsButNoPolicySetMultiCaptureNotAllowed) {
  NavigateToIsolatedApp();
  EXPECT_CALL(content_browser_client_, IsMultiCaptureAllowed(_))
      .Times(1)
      .WillOnce(Return(false));

  base::test::TestFuture<UIThreadCheckResult> future;
  MediaStreamDispatcherHost::CheckRequestAllScreensAllowed(
      /*get_salt_and_origin_cb=*/
      base::BindOnce([](MediaDeviceSaltAndOriginCallback callback) {
        std::move(callback).Run(
            MediaDeviceSaltAndOrigin(/*device_id_salt=*/"", url::Origin()));
      }),
      future.GetCallback(), main_rfh());
  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get<UIThreadCheckResult>().has_value());
}

TEST_F(MediaStreamDispatcherHostMultiCaptureTest,
       PolicySetMultiCaptureAllowed) {
  NavigateToIsolatedApp();
  EXPECT_CALL(content_browser_client_, IsMultiCaptureAllowed(_))
      .Times(1)
      .WillOnce(Return(true));

  base::test::TestFuture<UIThreadCheckResult> future;
  MediaStreamDispatcherHost::CheckRequestAllScreensAllowed(
      /*get_salt_and_origin_cb=*/
      base::BindOnce([](MediaDeviceSaltAndOriginCallback callback) {
        std::move(callback).Run(
            MediaDeviceSaltAndOrigin(/*device_id_salt=*/"", url::Origin()));
      }),
      future.GetCallback(), main_rfh());
  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get<UIThreadCheckResult>().has_value());
}

TEST_F(MediaStreamDispatcherHostMultiCaptureTest,
       NotIsolatedContextMultiCaptureNotAllowed) {
  EXPECT_CALL(content_browser_client_, IsMultiCaptureAllowed(_)).Times(0);

  base::test::TestFuture<UIThreadCheckResult> future;
  MediaStreamDispatcherHost::CheckRequestAllScreensAllowed(
      /*get_salt_and_origin_cb=*/
      base::BindOnce([](MediaDeviceSaltAndOriginCallback callback) {
        std::move(callback).Run(
            MediaDeviceSaltAndOrigin(/*device_id_salt=*/"", url::Origin()));
      }),
      future.GetCallback(), main_rfh());
  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get<UIThreadCheckResult>().has_value());
}

#if BUILDFLAG(ENABLE_SCREEN_CAPTURE) && !BUILDFLAG(IS_ANDROID) && \
    !BUILDFLAG(IS_IOS)
class MediaStreamDispatcherHostCapturedSurfaceControlTest
    : public MediaStreamDispatcherHostTest {
 public:
  MediaStreamDispatcherHostCapturedSurfaceControlTest() {
    media_stream_manager_->SetCapturedSurfaceControllerFactoryForTesting(
        base::BindRepeating(
            [](GlobalRenderFrameHostId gdm_rfhid,
               WebContentsMediaCaptureId captured_wc_id,
               base::RepeatingCallback<void(int)> zoom_level_callback)
                -> std::unique_ptr<CapturedSurfaceController> {
              auto captured_surface_controller =
                  std::make_unique<MockCapturedSurfaceController>(
                      gdm_rfhid, captured_wc_id);
              captured_surface_controller->SetRequestPermissionResponse(
                  CapturedSurfaceControlResult::kSuccess);
              return captured_surface_controller;
            }));
  }

 protected:
  base::UnguessableToken SimulateGetDisplayMedia() {
    media_stream_manager_->UseFakeUIFactoryForTests(
        base::BindRepeating([]() {
          auto fake_ui = std::make_unique<FakeMediaStreamUIProxy>(
              /*tests_use_fake_render_frame_hosts=*/true);
          return std::unique_ptr<FakeMediaStreamUIProxy>(std::move(fake_ui));
        }),
        /*use_for_gum_desktop_capture=*/false,
        /*captured_tab_id=*/std::nullopt);

    blink::StreamControls controls(/*request_audio=*/false,
                                   /*request_video=*/true);
    controls.video.stream_type =
        blink::mojom::MediaStreamType::DISPLAY_VIDEO_CAPTURE;

    base::test::TestFuture<MediaStreamRequestResult, const std::string&,
                           blink::mojom::StreamDevicesSetPtr, bool>
        future;
    media_stream_manager_->GenerateStreams(
        main_rfh()->GetGlobalId(), /*requester_id=*/1,
        /*page_request_id=*/1, controls, MediaDeviceSaltAndOrigin::Empty(),
        /*user_gesture=*/true,
        blink::mojom::StreamSelectionInfo::NewSearchOnlyByDeviceId({}),
        future.GetCallback(),
        /*device_stopped_callback=*/base::DoNothing(),
        /*device_changed_callback=*/base::DoNothing(),
        /*device_request_state_change_callback=*/base::DoNothing(),
        /*device_capture_configuration_change_callback=*/base::DoNothing(),
        /*device_capture_handle_change_callback=*/base::DoNothing(),
        /*zoom_level_change_callback=*/base::DoNothing());

    return future.Get<2>()->stream_devices[0]->video_device->session_id();
  }
};

TEST_F(MediaStreamDispatcherHostCapturedSurfaceControlTest,
       RequestPermissionIsForwarded) {
  base::UnguessableToken session_id = SimulateGetDisplayMedia();
  blink::mojom::MediaStreamDispatcherHost* msdh = host_.get();
  base::test::TestFuture<CapturedSurfaceControlResult> future;
  msdh->RequestCapturedSurfaceControlPermission(session_id,
                                                future.GetCallback());
  EXPECT_EQ(future.Get(), CapturedSurfaceControlResult::kSuccess);
}
#endif  // BUILDFLAG(ENABLE_SCREEN_CAPTURE) && !BUILDFLAG(IS_ANDROID) &&
        // !BUILDFLAG(IS_IOS)

}  // namespace content

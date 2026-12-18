// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/webaudio/audio_context.h"

#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/memory/stack_allocated.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "media/audio/audio_features.h"
#include "media/base/audio_timestamp_helper.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/remote_set.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/frame/lifecycle.mojom-blink.h"
#include "third_party/blink/public/mojom/media/capture_handle_config.mojom-blink.h"
#include "third_party/blink/public/mojom/permissions/permission.mojom-blink.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom-blink.h"
#include "third_party/blink/public/platform/web_audio_device.h"
#include "third_party/blink/public/platform/web_audio_latency_hint.h"
#include "third_party/blink/public/platform/web_audio_sink_descriptor.h"
#include "third_party/blink/public/platform/web_runtime_features.h"
#include "third_party/blink/public/web/web_heap.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/serialization/serialized_script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_initializer.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_worklet_options.h"
#include "third_party/blink/renderer/bindings/core/v8/worker_or_worklet_script_controller.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_audio_sink_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_audiocontextlatencycategory_double.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_audiocontextrendersizecategory_unsignedlong.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_audiosinkoptions_string.h"
#include "third_party/blink/renderer/core/core_initializer.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_high_res_time_stamp.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/media/autoplay_policy.h"
#include "third_party/blink/renderer/core/messaging/message_channel.h"
#include "third_party/blink/renderer/core/messaging/message_port.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/performance.h"
#include "third_party/blink/renderer/core/timing/window_performance.h"
#include "third_party/blink/renderer/core/timing/worklet_performance.h"
#include "third_party/blink/renderer/core/workers/worker_thread.h"
#include "third_party/blink/renderer/modules/mediastream/sub_capture_target.h"
#include "third_party/blink/renderer/modules/peerconnection/peer_connection_dependency_factory.h"
#include "third_party/blink/renderer/modules/webaudio/analyser_node.h"
#include "third_party/blink/renderer/modules/webaudio/audio_listener.h"
#include "third_party/blink/renderer/modules/webaudio/audio_listener_handler.h"
#include "third_party/blink/renderer/modules/webaudio/audio_playback_stats.h"
#include "third_party/blink/renderer/modules/webaudio/audio_worklet.h"
#include "third_party/blink/renderer/modules/webaudio/audio_worklet_global_scope.h"
#include "third_party/blink/renderer/modules/webaudio/audio_worklet_handler.h"
#include "third_party/blink/renderer/modules/webaudio/audio_worklet_messaging_proxy.h"
#include "third_party/blink/renderer/modules/webaudio/audio_worklet_node.h"
#include "third_party/blink/renderer/modules/webaudio/cross_thread_audio_worklet_processor_info.h"
#include "third_party/blink/renderer/modules/webaudio/delay_node.h"
#include "third_party/blink/renderer/modules/webaudio/media_stream_audio_destination_node.h"
#include "third_party/blink/renderer/modules/webaudio/offline_audio_context.h"
#include "third_party/blink/renderer/modules/webaudio/realtime_audio_destination_handler.h"
#include "third_party/blink/renderer/modules/webaudio/realtime_audio_destination_node.h"
#include "third_party/blink/renderer/modules/webaudio/testing/fake_audio_thread.h"
#include "third_party/blink/renderer/modules/webrtc/webrtc_audio_device_impl.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/instrumentation/instance_counters.h"
#include "third_party/blink/renderer/platform/scheduler/public/event_loop.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/scoped_mocked_url.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-promise.h"

namespace blink {

namespace {

constexpr char kFakeAudioOutput1[] = "fake_audio_output_1";
constexpr char kFakeAudioOutput2[] = "fake_audio_output_2";
constexpr char kInvalidAudioOutput[] = "INVALID_AUDIO_OUTPUT";
constexpr char kSecurityOrigin[] = "https://example.com";
constexpr char kTestData[] = "simple_div.html";
constexpr char kDefaultDeviceId[] = "";

bool web_audio_device_paused_;

class MockMediaDevicesDispatcherHost final
    : public mojom::blink::MediaDevicesDispatcherHost {
 public:
  MockMediaDevicesDispatcherHost()
      : enumeration_(
            {{},
             {},
             {
                 {kFakeAudioOutput1, "Fake Audio Output 1", "common_group_1"},
                 {kFakeAudioOutput2, "Fake Audio Output 2", "common_group_2"},
             }}) {}

  ~MockMediaDevicesDispatcherHost() override = default;

  void BindRequest(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(
        this, mojo::PendingReceiver<mojom::blink::MediaDevicesDispatcherHost>(
                  std::move(handle)));
  }

  void Flush() {
    receivers_.FlushForTesting();
    listeners_.FlushForTesting();
  }

  void EnumerateDevices(bool request_audio_input,
                        bool request_video_input,
                        bool request_audio_output,
                        bool request_video_input_capabilities,
                        bool request_audio_input_capabilities,
                        EnumerateDevicesCallback callback) override {
    Vector<Vector<WebMediaDeviceInfo>> enumeration(static_cast<size_t>(
        blink::mojom::blink::MediaDeviceType::kNumMediaDeviceTypes));
    Vector<mojom::blink::VideoInputDeviceCapabilitiesPtr>
        video_input_capabilities;
    Vector<mojom::blink::AudioInputDeviceCapabilitiesPtr>
        audio_input_capabilities;
    if (request_audio_output) {
      wtf_size_t index = static_cast<wtf_size_t>(
          blink::mojom::blink::MediaDeviceType::kMediaAudioOutput);
      enumeration[index] = enumeration_[index];
    }
    std::move(callback).Run(std::move(enumeration),
                            std::move(video_input_capabilities),
                            std::move(audio_input_capabilities));
  }
  void SelectAudioOutput(const String& device_id,
                         SelectAudioOutputCallback callback) override {}

  void GetVideoInputCapabilities(GetVideoInputCapabilitiesCallback) override {}

  void GetAllVideoInputDeviceFormats(
      const String&,
      GetAllVideoInputDeviceFormatsCallback) override {}

  void GetAvailableVideoInputDeviceFormats(
      const String&,
      GetAvailableVideoInputDeviceFormatsCallback) override {}

  void GetAudioInputCapabilities(GetAudioInputCapabilitiesCallback) override {}

  void AddMediaDevicesListener(
      bool subscribe_audio_input,
      bool subscribe_video_input,
      bool subscribe_audio_output,
      mojo::PendingRemote<mojom::blink::MediaDevicesListener> listener)
      override {
    listeners_.Add(std::move(listener));
  }

  void SetCaptureHandleConfig(
      mojom::blink::CaptureHandleConfigPtr config) override {}

  void SetPreferredSinkId(const String& sink_id,
                          SetPreferredSinkIdCallback callback) override {}

  void CloseFocusWindowOfOpportunity(const String& label) override {}

  void ProduceSubCaptureTargetId(
      SubCaptureTarget::Type type,
      ProduceSubCaptureTargetIdCallback callback) override {}

 private:
  mojo::RemoteSet<mojom::blink::MediaDevicesListener> listeners_;
  mojo::ReceiverSet<mojom::blink::MediaDevicesDispatcherHost> receivers_;

  Vector<Vector<WebMediaDeviceInfo>> enumeration_{static_cast<size_t>(
      blink::mojom::blink::MediaDeviceType::kNumMediaDeviceTypes)};
};

class MockPermissionService final : public mojom::blink::PermissionService {
 public:
  MockPermissionService() = default;
  ~MockPermissionService() override = default;

  void BindRequest(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(
        this, mojo::PendingReceiver<mojom::blink::PermissionService>(
                  std::move(handle)));
  }

  void Flush() {
    receivers_.FlushForTesting();
    if (observer_.is_bound()) {
      observer_.FlushForTesting();
    }
  }

  // mojom::blink::PermissionService implementation
  void HasPermission(mojom::blink::PermissionDescriptorPtr permission,
                     HasPermissionCallback callback) override {
    EXPECT_EQ(permission->name, mojom::blink::PermissionName::AUDIO_CAPTURE);
    std::move(callback).Run(
        mojom::blink::PermissionStatusWithDetails::New(permission_, nullptr));
  }

  void RegisterPageEmbeddedPermissionControl(
      Vector<mojom::blink::PermissionDescriptorPtr> permissions,
      mojom::blink::EmbeddedPermissionRequestDescriptorPtr descriptor,
      mojo::PendingRemote<mojom::blink::EmbeddedPermissionControlClient> client)
      override {}

  void RequestPageEmbeddedPermission(
      Vector<mojom::blink::PermissionDescriptorPtr> descriptors,
      mojom::blink::EmbeddedPermissionRequestDescriptorPtr permissions,
      RequestPageEmbeddedPermissionCallback callback) override {}

  void RequestPermission(mojom::blink::PermissionDescriptorPtr permission,
                         RequestPermissionCallback callback) override {}

  void RequestPermissions(
      Vector<mojom::blink::PermissionDescriptorPtr> permissions,
      RequestPermissionsCallback callback) override {}

  void RevokePermission(mojom::blink::PermissionDescriptorPtr permission,
                        RevokePermissionCallback callback) override {}

  void AddPermissionObserver(
      mojom::blink::PermissionDescriptorPtr permission,
      mojom::blink::PermissionStatusWithDetailsPtr last_known_status,
      mojo::PendingRemote<mojom::blink::PermissionObserver> observer) override {
    EXPECT_EQ(permission->name, mojom::blink::PermissionName::AUDIO_CAPTURE);
    observer_.Bind(std::move(observer));
  }

  void AddPageEmbeddedPermissionObserver(
      mojom::blink::PermissionDescriptorPtr permission,
      mojom::blink::PermissionStatus last_known_status,
      mojo::PendingRemote<mojom::blink::PermissionObserver> observer) override {
  }

  void NotifyEventListener(mojom::blink::PermissionDescriptorPtr permission,
                           const String& event_type,
                           bool is_added) override {}

  void NotifyObserver() {
    CHECK(observer_.is_bound());
    observer_->OnPermissionStatusChange(
        mojom::blink::PermissionStatusWithDetails::New(permission_, nullptr));
  }

  mojom::blink::PermissionStatus permission_ =
      mojom::blink::PermissionStatus::DENIED;

 private:
  mojo::ReceiverSet<mojom::blink::PermissionService> receivers_;
  mojo::Remote<mojom::blink::PermissionObserver> observer_;
};

class MockWebAudioDeviceForAudioContext : public WebAudioDevice {
 public:
  explicit MockWebAudioDeviceForAudioContext(double sample_rate,
                                             int frames_per_buffer)
      : sample_rate_(sample_rate), frames_per_buffer_(frames_per_buffer) {}
  ~MockWebAudioDeviceForAudioContext() override = default;

  void Start() override {}
  void Stop() override {}
  void Pause() override { web_audio_device_paused_ = true; }
  void Resume() override { web_audio_device_paused_ = false; }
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
};

class AudioContextTestPlatform : public TestingPlatformSupport {
 public:
  std::unique_ptr<WebAudioDevice> CreateAudioDevice(
      const WebAudioSinkDescriptor& sink_descriptor,
      unsigned number_of_output_channels,
      const WebAudioLatencyHint& latency_hint,
      std::optional<float> context_sample_rate,
      media::AudioRendererSink::RenderCallback*) override {
    double buffer_size = 0;
    const double interactive_size = AudioHardwareBufferSize();
    const double balanced_size = AudioHardwareBufferSize() * 2;
    const double playback_size = AudioHardwareBufferSize() * 4;
    switch (latency_hint.Category()) {
      case WebAudioLatencyHint::kCategoryInteractive:
        buffer_size = interactive_size;
        break;
      case WebAudioLatencyHint::kCategoryBalanced:
        buffer_size = balanced_size;
        break;
      case WebAudioLatencyHint::kCategoryPlayback:
        buffer_size = playback_size;
        break;
      case WebAudioLatencyHint::kCategoryExact:
        buffer_size =
            ClampTo(latency_hint.Seconds() * AudioHardwareSampleRate(),
                    static_cast<double>(AudioHardwareBufferSize()),
                    static_cast<double>(playback_size));
        break;
      default:
        NOTREACHED();
    }

    return std::make_unique<MockWebAudioDeviceForAudioContext>(
        context_sample_rate.value_or(AudioHardwareSampleRate()), buffer_size);
  }

  double AudioHardwareSampleRate() override { return 44100; }
  size_t AudioHardwareBufferSize() override { return 128; }
};

String GetAecDevice(ExecutionContext* execution_context) {
  return PeerConnectionDependencyFactory::From(*execution_context)
      .GetWebRtcAudioDevice()
      ->GetOutputDeviceForAecForTesting();
}

// Mock implementation of the AudioContextManager Mojo service. This mock
// tracks the start/stop notifications received from the AudioContext and
// records their invocation counts to verify correct audibility state
// reporting.
class MockAudioContextManager : public mojom::blink::AudioContextManager {
 public:
  MockAudioContextManager() = default;
  ~MockAudioContextManager() override = default;

  void BindRequest(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(
        this, mojo::PendingReceiver<mojom::blink::AudioContextManager>(
                  std::move(handle)));
  }

  void AudioContextAudiblePlaybackStarted(uint32_t id) override {
    started_count_++;
  }
  void AudioContextAudiblePlaybackStopped(uint32_t id) override {
    stopped_count_++;
  }
  void AudioContextCreated(uint32_t id) override {}
  void AudioContextClosed(uint32_t id) override { ++closed_count_; }

  int started_count() const { return started_count_; }
  int stopped_count() const { return stopped_count_; }
  int closed_count() const { return closed_count_; }
  void reset() {
    started_count_ = 0;
    stopped_count_ = 0;
    closed_count_ = 0;
  }

 private:
  int started_count_ = 0;
  int stopped_count_ = 0;
  int closed_count_ = 0;
  mojo::ReceiverSet<mojom::blink::AudioContextManager> receivers_;
};

// Records the settlements of suspend(), resume() and close() promises in order,
// each with the context state at that time, or "rejected" for a rejected
// promise. Also records the number of statechange events and the context state
// at the last one.
class SettlementLog final : public GarbageCollected<SettlementLog> {
 public:
  void Trace(Visitor*) const {}

  Vector<String> entries;
  int statechange_count = 0;
  String last_statechange_state;
};

class RecordFulfillment final
    : public ThenCallable<IDLUndefined, RecordFulfillment> {
 public:
  RecordFulfillment(AudioContext* context,
                    SettlementLog* log,
                    const String& name)
      : context_(context), log_(log), name_(name) {}

  void React(ScriptState*) {
    log_->entries.push_back(
        StrCat({name_, " : ",
                V8AudioContextState(context_->ContextState()).AsStringView()}));
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(context_);
    visitor->Trace(log_);
    ThenCallable<IDLUndefined, RecordFulfillment>::Trace(visitor);
  }

 private:
  Member<AudioContext> context_;
  Member<SettlementLog> log_;
  String name_;
};

class RecordRejection final : public ThenCallable<IDLAny, RecordRejection> {
 public:
  RecordRejection(SettlementLog* log, const String& name)
      : log_(log), name_(name) {}

  void React(ScriptState*, ScriptValue) {
    log_->entries.push_back(StrCat({name_, " : rejected"}));
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(log_);
    ThenCallable<IDLAny, RecordRejection>::Trace(visitor);
  }

 private:
  Member<SettlementLog> log_;
  String name_;
};

class RecordStateChange final : public NativeEventListener {
 public:
  RecordStateChange(AudioContext* context, SettlementLog* log)
      : context_(context), log_(log) {}

  void Invoke(ExecutionContext*, Event*) override {
    ++log_->statechange_count;
    log_->last_statechange_state =
        V8AudioContextState(context_->ContextState()).AsString();
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(context_);
    visitor->Trace(log_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<AudioContext> context_;
  Member<SettlementLog> log_;
};

void RecordWhenSettled(ScriptState* script_state,
                       ScriptPromise<IDLUndefined> promise,
                       AudioContext* context,
                       SettlementLog* log,
                       const String& name) {
  promise.Then(script_state,
               MakeGarbageCollected<RecordFulfillment>(context, log, name),
               MakeGarbageCollected<RecordRejection>(log, name));
}

v8::Local<v8::Promise> SetSinkIdPromise(AudioContext* context,
                                        ScriptState* script_state,
                                        const StringView& sink_id) {
  return context
      ->setSinkId(script_state,
                  MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(
                      sink_id.ToString()),
                  ASSERT_NO_EXCEPTION)
      .V8Promise();
}

class ChainSetSinkId final : public ThenCallable<IDLUndefined, ChainSetSinkId> {
 public:
  ChainSetSinkId(AudioContext* context, String sink_id)
      : context_(context), sink_id_(std::move(sink_id)) {}

  void React(ScriptState* script_state) {
    EXPECT_EQ(context_->ContextState(), V8AudioContextState::Enum::kSuspended);
    SetSinkIdPromise(context_, script_state, sink_id_);
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(context_);
    ThenCallable<IDLUndefined, ChainSetSinkId>::Trace(visitor);
  }

 private:
  Member<AudioContext> context_;
  String sink_id_;
};

// Runs `callback` once on the first promise rejected without a handler.
class ScopedPromiseRejectCallback {
  STACK_ALLOCATED();

 public:
  ScopedPromiseRejectCallback(v8::Isolate* isolate, base::OnceClosure callback)
      : isolate_(isolate), callback_(std::move(callback)) {
    CHECK(!current_);
    current_ = this;
    isolate_->SetPromiseRejectCallback(&OnPromiseReject);
  }
  ~ScopedPromiseRejectCallback() {
    isolate_->SetPromiseRejectCallback(
        &V8Initializer::PromiseRejectHandlerInMainThread);
    current_ = nullptr;
  }

 private:
  static void OnPromiseReject(v8::PromiseRejectMessage message) {
    ScopedPromiseRejectCallback* self = current_;
    if (self && message.GetEvent() == v8::kPromiseRejectWithNoHandler) {
      current_ = nullptr;
      std::move(self->callback_).Run();
    }
  }

  v8::Isolate* const isolate_;
  base::OnceClosure callback_;
  static inline ScopedPromiseRejectCallback* current_ = nullptr;
};

}  // namespace

class AudioContextTest : public PageTestBase {
 protected:
  AudioContextTest() {
    mock_media_devices_dispatcher_host_ =
        std::make_unique<MockMediaDevicesDispatcherHost>();
    mock_audio_context_manager_ =
        std::make_unique<MockAudioContextManager>();
  }

  ~AudioContextTest() override = default;

  void FlushMediaDevicesDispatcherHost() {
    mock_media_devices_dispatcher_host_->Flush();
  }

  void SetUp() override {
    web_audio_device_paused_ = false;
    PageTestBase::SetUp(gfx::Size());
    CoreInitializer::GetInstance().ProvideModulesToPage(GetPage(),
                                                        std::string());

    GetFrame().DomWindow()->GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::MediaDevicesDispatcherHost::Name_,
        BindRepeating(&MockMediaDevicesDispatcherHost::BindRequest,
                      Unretained(mock_media_devices_dispatcher_host_.get())));
    GetFrame().DomWindow()->GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::AudioContextManager::Name_,
        BindRepeating(&MockAudioContextManager::BindRequest,
                      Unretained(mock_audio_context_manager_.get())));
  }

  void TearDown() override {
    GetFrame().DomWindow()->GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::MediaDevicesDispatcherHost::Name_, {});
    GetFrame().DomWindow()->GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::AudioContextManager::Name_, {});
  }

  void ResetAudioContextManagerForAudioContext(AudioContext* audio_context) {
    audio_context->audio_context_manager_.reset();
  }

  void SetContextState(AudioContext* audio_context,
                       V8AudioContextState::Enum state) {
    audio_context->SetContextState(state);
  }

  void UninitializeAudioContext(AudioContext* audio_context) {
    audio_context->Uninitialize();
  }

  void ClearAudibilityState(AudioContext* audio_context)
      NO_THREAD_SAFETY_ANALYSIS {
    audio_context->ClearAudibilityState();
  }

  void ExpectContextBecomesRunningAsync(AudioContext* audio_context) {
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return audio_context->ContextState() ==
             V8AudioContextState::Enum::kRunning;
    }));
    EXPECT_EQ(audio_context->ContextState(),
              V8AudioContextState::Enum::kRunning);
  }

  void ExpectContextRunning(AudioContext* audio_context) {
    EXPECT_EQ(audio_context->ContextState(),
              V8AudioContextState::Enum::kRunning);
    EXPECT_TRUE(audio_context->destinationNode()
                    ->GetAudioDestinationHandler()
                    .get_platform_destination_is_playing_for_testing());
  }

  void ExpectContextBecomesSuspendedAsync(AudioContext* audio_context) {
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return audio_context->ContextState() ==
             V8AudioContextState::Enum::kSuspended;
    }));
    EXPECT_EQ(audio_context->ContextState(),
              V8AudioContextState::Enum::kSuspended);
  }

  void ExpectContextSuspended(AudioContext* audio_context) {
    EXPECT_EQ(audio_context->ContextState(),
              V8AudioContextState::Enum::kSuspended);
    EXPECT_FALSE(audio_context->destinationNode()
                     ->GetAudioDestinationHandler()
                     .get_platform_destination_is_playing_for_testing());
  }

  void ExpectContextInterrupted(AudioContext* audio_context) {
    EXPECT_EQ(audio_context->ContextState(),
              V8AudioContextState::Enum::kInterrupted);
    EXPECT_FALSE(audio_context->destinationNode()
                     ->GetAudioDestinationHandler()
                     .get_platform_destination_is_playing_for_testing());
  }

  AudioContextTestPlatform* platform() {
    return platform_.GetTestingPlatformSupport();
  }

  MockAudioContextManager* mock_audio_context_manager() const {
    return mock_audio_context_manager_.get();
  }

  void ClearAudioContextAsyncStateUseCounters() {
    GetDocument().ClearUseCounterForTesting(
        WebFeature::kAudioContextAsyncStateTransitions);
    GetDocument().ClearUseCounterForTesting(
        WebFeature::kAudioContextAsyncTransitionToRunningStateRead);
    GetDocument().ClearUseCounterForTesting(
        WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead);
  }

  // Disables 'media-playback-while-not-visible' so that an AudioContext defers
  // resume() while the frame visibility is unknown.
  void DisableMediaPlaybackWhileNotVisible() {
    ExecutionContext* execution_context = GetFrame().DomWindow();
    SecurityContext& security_context = execution_context->GetSecurityContext();
    security_context.SetSecurityOriginForTesting(nullptr);
    security_context.SetSecurityOrigin(
        SecurityOrigin::CreateFromString(kSecurityOrigin));

    network::ParsedPermissionsPolicy policy;
    policy.emplace_back(
        network::mojom::PermissionsPolicyFeature::kMediaPlaybackWhileNotVisible,
        /*allowed_origins=*/
        std::vector<network::OriginWithPossibleWildcards>(),
        /*self_if_matches=*/std::nullopt,
        /*matches_all_origins=*/false,
        /*matches_opaque_src=*/false);
    security_context.SetPermissionsPolicy(
        network::PermissionsPolicy::CreateFromParsedPolicy(
            policy, security_context.GetSecurityOrigin()->ToUrlOrigin()));
    ASSERT_FALSE(execution_context->IsFeatureEnabled(
        network::mojom::PermissionsPolicyFeature::
            kMediaPlaybackWhileNotVisible));
    ASSERT_FALSE(GetFrame().IsHiddenForMediaPlayback().has_value());
  }

  // Defers two resume() calls, runs `trigger`, and runs `on_reject` on the
  // first rejection. Expects both promises to be rejected in call order.
  void RejectDeferredResume(base::FunctionRef<void(AudioContext*)> trigger,
                            base::FunctionRef<void(AudioContext*)> on_reject) {
    ASSERT_NO_FATAL_FAILURE(DisableMediaPlaybackWhileNotVisible());
    ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
    ScriptState::Scope scope(script_state);
    auto* context = AudioContext::Create(GetFrame().DomWindow(),
                                         AudioContextOptions::Create(),
                                         ASSERT_NO_EXCEPTION);
    ExpectContextBecomesRunningAsync(context);
    v8::Local<v8::Promise> first =
        context->resumeContext(script_state, ASSERT_NO_EXCEPTION).V8Promise();
    v8::Local<v8::Promise> second =
        context->resumeContext(script_state, ASSERT_NO_EXCEPTION).V8Promise();
    ASSERT_EQ(first->State(), v8::Promise::kPending);
    ASSERT_EQ(second->State(), v8::Promise::kPending);
    bool on_reject_called = false;
    {
      ScopedPromiseRejectCallback scoped(
          script_state->GetIsolate(), base::BindLambdaForTesting([&] {
            EXPECT_EQ(second->State(), v8::Promise::kPending);
            on_reject_called = true;
            on_reject(context);
          }));
      trigger(context);
    }
    EXPECT_TRUE(on_reject_called);
    EXPECT_EQ(first->State(), v8::Promise::kRejected);
    EXPECT_EQ(second->State(), v8::Promise::kRejected);
  }

  AudioContext* CreateAudioContextWithSecurityOrigin() {
    LocalDOMWindow* window = GetFrame().DomWindow();
    SecurityContext& security_context = window->GetSecurityContext();
    security_context.SetSecurityOriginForTesting(nullptr);
    security_context.SetSecurityOrigin(
        SecurityOrigin::CreateFromString(kSecurityOrigin));
    return AudioContext::Create(window, AudioContextOptions::Create(),
                                ASSERT_NO_EXCEPTION);
  }

  struct CallSettlementsTestCase {
    std::string initial_state;  // "running" or "suspended".

    std::vector<std::string> calls;  // "suspend", "resume" or "close".

    // Whether to add idle between each call, so that the pending transitions
    // finish before the next call. Otherwise all the calls are invoked in the
    // same task.
    bool idle_between_calls = false;
  };

  // Creates an AudioContext, waits for the state in test_case.initial_state,
  // calls the audio context methods described in test_case.calls, and returns
  // the settlements of the promises of the method calls in order, followed by
  // the number of statechange events and the state at the last one.
  Vector<String> RecordCallSettlements(
      const CallSettlementsTestCase& test_case) {
    SCOPED_TRACE(testing::Message()
                 << "initial_state: " << test_case.initial_state
                 << ", calls: " << testing::PrintToString(test_case.calls)
                 << ", idle_between_calls: " << test_case.idle_between_calls);
    ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
    ScriptState::Scope scope(script_state);
    AudioContext* context = AudioContext::Create(GetFrame().DomWindow(),
                                                 AudioContextOptions::Create(),
                                                 ASSERT_NO_EXCEPTION);
    ExpectContextBecomesRunningAsync(context);
    if (test_case.initial_state == "suspended") {
      context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
      ExpectContextBecomesSuspendedAsync(context);
    } else {
      CHECK_EQ(test_case.initial_state, "running");
    }

    // Let the statechange events of the setup fire before recording.
    test::RunPendingTasks();

    auto* log = MakeGarbageCollected<SettlementLog>();
    context->addEventListener(
        event_type_names::kStatechange,
        MakeGarbageCollected<RecordStateChange>(context, log));

    int promise_id = 0;
    for (const std::string& call : test_case.calls) {
      ScriptPromise<IDLUndefined> promise;
      if (call == "suspend") {
        promise = context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
      } else if (call == "resume") {
        promise = context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
      } else {
        CHECK_EQ(call, "close");
        promise = context->closeContext(script_state, ASSERT_NO_EXCEPTION);
      }
      RecordWhenSettled(script_state, promise, context, log,
                        StrCat({"promise #", String::Number(++promise_id),
                                " - ", String::FromUtf8(call), "()"}));
      if (test_case.idle_between_calls) {
        test::RunPendingTasks();
      }
    }

    test::RunPendingTasks();
    ToEventLoop(script_state).PerformMicrotaskCheckpoint();
    EXPECT_EQ(context->PendingPromiseResolverCountForTesting(), 0u);
    // The destination renders if and only if the state at the last statechange
    // event is "running".
    if (!log->last_statechange_state.empty()) {
      EXPECT_EQ(context->IsPullingAudioGraph(),
                log->last_statechange_state == "running");
    }

    Vector<String> logs = log->entries;
    logs.push_back(StrCat(
        {"onstatechange - count : ", String::Number(log->statechange_count),
         ", last state : ", log->last_statechange_state}));
    return logs;
  }

 private:
  ScopedTestingPlatformSupport<AudioContextTestPlatform> platform_;
  std::unique_ptr<MockMediaDevicesDispatcherHost>
      mock_media_devices_dispatcher_host_;
  std::unique_ptr<MockAudioContextManager> mock_audio_context_manager_;
};

TEST_F(AudioContextTest, DisposeOrphansHandlerWhenInterrupted) {
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

  context->StartContextInterruption();

  scoped_refptr<AudioHandler> handler;
  {
    DelayNode* node = context->createDelay(ASSERT_NO_EXCEPTION);
    handler = &node->Handler();
  }

  // Before GC, handler should have 1 ref (held by us, as the node itself is
  // still alive in Oilpan but we have no Persistent handle to it).
  // In Oilpan tests, a garbage collection cycle must be forced to destroy
  // the node.
  WebHeap::CollectAllGarbageForTesting();

  // If the node was orphaned, its handler will be added to the
  // DeferredTaskHandler's orphan list, meaning it will have at least one ref
  // there, plus our 'handler' ref. (2 refs)
  //
  // If it was NOT orphaned, it would have been destroyed if we didn't hold it,
  // OR it has only our ref. (HasOneRef() == true) Thus this will fail.
  EXPECT_FALSE(handler->HasOneRef());
}

TEST_F(AudioContextTest, DisposeOrphansHandlerWhenRunningWithoutPulling) {
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(context);
  ExpectContextRunning(context);

  RealtimeAudioDestinationHandler* dest_handler =
      &context->destinationNode()->GetAudioDestinationHandler();
  FakeAudioThread audio_thread(ThreadType::kRealtimeAudioWorkletThread);
  {
    DelayNode* node = context->createDelay(ASSERT_NO_EXCEPTION);
    node->connect(context->destinationNode(), 0, 0, ASSERT_NO_EXCEPTION);

    // Run a render cycle so the summing junction updates its rendering state.
    audio_thread.RunOnAudioThreadWithContext(
        context,
        CrossThreadBindOnce(
            [](RealtimeAudioDestinationHandler* handler) {
              const AudioIOPosition pos{0, 0, 0};
              const AudioCallbackMetric metric;
              scoped_refptr<AudioBus> bus =
                  AudioBus::Create(2, 128, /*create_memory=*/true);
              handler->Render(bus.get(), 128, pos, metric, base::TimeDelta(),
                              {});
            },
            CrossThreadUnretained(dest_handler)));
  }

  // Stop pulling the graph while the context state remains kRunning.
  dest_handler->StopRendering();
  ASSERT_EQ(context->ContextState(), V8AudioContextState::Enum::kRunning);
  ASSERT_FALSE(context->IsPullingAudioGraph());

  WebHeap::CollectAllGarbageForTesting();

  // Resume rendering and verify the destination renders cleanly while the
  // graph lock is held on the main thread.
  dest_handler->StartRendering();
  {
    DeferredTaskHandler::GraphAutoLocker locker(
        context->GetDeferredTaskHandler());
    audio_thread.RunOnAudioThread(CrossThreadBindOnce(
        [](RealtimeAudioDestinationHandler* handler) {
          const AudioIOPosition pos{0, 0, 0};
          const AudioCallbackMetric metric;
          scoped_refptr<AudioBus> bus =
              AudioBus::Create(2, 128, /*create_memory=*/true);
          handler->Render(bus.get(), 128, pos, metric, base::TimeDelta(), {});
        },
        CrossThreadUnretained(dest_handler)));
  }
}

TEST_F(AudioContextTest, AudioContextOptions_WebAudioLatencyHint) {
  AudioContextOptions* interactive_options = AudioContextOptions::Create();
  interactive_options->setLatencyHint(
      MakeGarbageCollected<V8UnionAudioContextLatencyCategoryOrDouble>(
          V8AudioContextLatencyCategory(
              V8AudioContextLatencyCategory::Enum::kInteractive)));
  AudioContext* interactive_context = AudioContext::Create(
      GetFrame().DomWindow(), interactive_options, ASSERT_NO_EXCEPTION);

  AudioContextOptions* balanced_options = AudioContextOptions::Create();
  balanced_options->setLatencyHint(
      MakeGarbageCollected<V8UnionAudioContextLatencyCategoryOrDouble>(
          V8AudioContextLatencyCategory(
              V8AudioContextLatencyCategory::Enum::kBalanced)));
  AudioContext* balanced_context = AudioContext::Create(
      GetFrame().DomWindow(), balanced_options, ASSERT_NO_EXCEPTION);
  EXPECT_GT(balanced_context->baseLatency(),
            interactive_context->baseLatency());

  AudioContextOptions* playback_options = AudioContextOptions::Create();
  playback_options->setLatencyHint(
      MakeGarbageCollected<V8UnionAudioContextLatencyCategoryOrDouble>(
          V8AudioContextLatencyCategory(
              V8AudioContextLatencyCategory::Enum::kPlayback)));
  AudioContext* playback_context = AudioContext::Create(
      GetFrame().DomWindow(), playback_options, ASSERT_NO_EXCEPTION);
  EXPECT_GT(playback_context->baseLatency(), balanced_context->baseLatency());

  AudioContextOptions* exact_too_small_options = AudioContextOptions::Create();
  exact_too_small_options->setLatencyHint(
      MakeGarbageCollected<V8UnionAudioContextLatencyCategoryOrDouble>(
          interactive_context->baseLatency() / 2));
  AudioContext* exact_too_small_context = AudioContext::Create(
      GetFrame().DomWindow(), exact_too_small_options, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(exact_too_small_context->baseLatency(),
            interactive_context->baseLatency());

  const double exact_latency_sec =
      (interactive_context->baseLatency() + playback_context->baseLatency()) /
      2;
  AudioContextOptions* exact_ok_options = AudioContextOptions::Create();
  exact_ok_options->setLatencyHint(
      MakeGarbageCollected<V8UnionAudioContextLatencyCategoryOrDouble>(
          exact_latency_sec));
  AudioContext* exact_ok_context = AudioContext::Create(
      GetFrame().DomWindow(), exact_ok_options, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(exact_ok_context->baseLatency(), exact_latency_sec);

  AudioContextOptions* exact_too_big_options = AudioContextOptions::Create();
  exact_too_big_options->setLatencyHint(
      MakeGarbageCollected<V8UnionAudioContextLatencyCategoryOrDouble>(
          playback_context->baseLatency() * 2));
  AudioContext* exact_too_big_context = AudioContext::Create(
      GetFrame().DomWindow(), exact_too_big_options, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(exact_too_big_context->baseLatency(),
            playback_context->baseLatency());
}

TEST_F(AudioContextTest, AudioContextAudibility_ServiceUnbind) {
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

  audio_context->set_was_audible_for_testing(true);
  ResetAudioContextManagerForAudioContext(audio_context);
  SetContextState(audio_context, V8AudioContextState::Enum::kSuspended);

  platform()->RunUntilIdle();
}

TEST_F(AudioContextTest, ExecutionContextPaused) {
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

  audio_context->set_was_audible_for_testing(true);
  EXPECT_FALSE(web_audio_device_paused_);
  GetFrame().DomWindow()->SetLifecycleState(
      mojom::FrameLifecycleState::kFrozen);
  EXPECT_TRUE(web_audio_device_paused_);
  GetFrame().DomWindow()->SetLifecycleState(
      mojom::FrameLifecycleState::kRunning);
  EXPECT_FALSE(web_audio_device_paused_);
}

TEST_F(AudioContextTest, FrozenLifecycleClearsAudibility) {
  AudioContext* audio_context =
      AudioContext::Create(GetFrame().DomWindow(),
                           AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(audio_context);

  FakeAudioThread audio_thread;
  scoped_refptr<AudioBus> audible_bus = AudioBus::Create(1, 128);
  audible_bus->Channel(0)->MutableSpan()[0] = 1.0f;
  auto feed_audible = [&]() {
    audio_thread.RunOnAudioThreadWithContext(
        audio_context,
        CrossThreadBindOnce(&AudioContext::HandleAudibility,
                            WrapCrossThreadPersistent(audio_context),
                            CrossThreadUnretained(audible_bus.get())));
  };

  feed_audible();
  test::RunPendingTasks();
  EXPECT_EQ(mock_audio_context_manager()->started_count(), 1);
  EXPECT_EQ(mock_audio_context_manager()->stopped_count(), 0);

  // Freezing pauses rendering and clears audibility state.
  GetFrame().DomWindow()->SetLifecycleState(
      mojom::FrameLifecycleState::kFrozen);
  test::RunPendingTasks();
  EXPECT_TRUE(web_audio_device_paused_);
  EXPECT_EQ(mock_audio_context_manager()->stopped_count(), 1);

  // Restoring to kRunning allows audible rendering to report start again.
  GetFrame().DomWindow()->SetLifecycleState(
      mojom::FrameLifecycleState::kRunning);
  feed_audible();
  test::RunPendingTasks();
  EXPECT_FALSE(web_audio_device_paused_);
  EXPECT_EQ(mock_audio_context_manager()->started_count(), 2);
}

TEST_F(AudioContextTest, CloseWhileFrozenStopsDestination) {
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(audio_context);
  ExpectContextRunning(audio_context);

  RealtimeAudioDestinationHandler* dest_handler =
      &audio_context->destinationNode()->GetAudioDestinationHandler();

  GetFrame().DomWindow()->SetLifecycleState(
      mojom::FrameLifecycleState::kFrozen);
  EXPECT_TRUE(web_audio_device_paused_);
  EXPECT_FALSE(dest_handler->get_platform_destination_is_playing_for_testing());

  {
    V8TestingScope scope;
    audio_context->closeContext(scope.GetScriptState(),
                                scope.GetExceptionState());
  }
  EXPECT_EQ(audio_context->ContextState(), V8AudioContextState::Enum::kClosed);
  EXPECT_FALSE(audio_context->IsPullingAudioGraph());

  // Thawing the frame after closing must not resume the stopped destination.
  GetFrame().DomWindow()->SetLifecycleState(
      mojom::FrameLifecycleState::kRunning);
  EXPECT_FALSE(dest_handler->get_platform_destination_is_playing_for_testing());
  EXPECT_TRUE(web_audio_device_paused_);

  // Verify that if Render() runs while pulling the audio graph is disabled,
  // automatic pull nodes do not pull disposed upstream nodes.
  FakeAudioThread audio_thread(ThreadType::kRealtimeAudioWorkletThread);
  Persistent<AnalyserNode> analyser =
      audio_context->createAnalyser(ASSERT_NO_EXCEPTION);
  {
    DelayNode* node = audio_context->createDelay(ASSERT_NO_EXCEPTION);
    node->connect(analyser.Get(), 0, 0, ASSERT_NO_EXCEPTION);

    // Flush the automatic pull handler list to
    // `rendering_automatic_pull_handlers_` while the upstream `DelayNode` is
    // still alive.
    audio_thread.RunOnAudioThreadWithContext(
        audio_context, CrossThreadBindOnce(
                           [](RealtimeAudioDestinationHandler* handler) {
                             const AudioIOPosition pos{0, 0, 0};
                             const AudioCallbackMetric metric;
                             scoped_refptr<AudioBus> bus =
                                 AudioBus::Create(2, 128, /*allocate=*/true);
                             handler->Render(bus.get(), 128, pos, metric,
                                             base::TimeDelta(), {});
                           },
                           CrossThreadUnretained(dest_handler)));
  }

  WebHeap::CollectAllGarbageForTesting();

  {
    // Hold the graph lock so `UpdateAutomaticPullNodes()` is skipped and
    // `rendering_automatic_pull_handlers_` retains `AnalyserHandler` after its
    // upstream `DelayNode` has been collected and disposed.
    DeferredTaskHandler::GraphAutoLocker locker(
        audio_context->GetDeferredTaskHandler());
    audio_thread.RunOnAudioThread(CrossThreadBindOnce(
        [](RealtimeAudioDestinationHandler* handler) {
          const AudioIOPosition pos{0, 0, 0};
          const AudioCallbackMetric metric;
          scoped_refptr<AudioBus> bus =
              AudioBus::Create(2, 128, /*allocate=*/true);
          handler->Render(bus.get(), 128, pos, metric, base::TimeDelta(), {});
        },
        CrossThreadUnretained(dest_handler)));
  }
}

// Test that the AudioContext correctly handles audibility state transitions
// and implements the 2-second silence hysteresis.
TEST_F(AudioContextTest, AudioContextAudibilityHysteresis) {
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

  SetContextState(audio_context, V8AudioContextState::Enum::kRunning);
  ExpectContextBecomesRunningAsync(audio_context);

  // Create a background thread to simulate the audio thread.
  std::unique_ptr<NonMainThread> audio_thread = NonMainThread::CreateThread(
      ThreadCreationParams(ThreadType::kTestThread));

  auto run_on_audio_thread = [&](CrossThreadOnceClosure closure) {
    base::WaitableEvent event;
    PostCrossThreadTask(
        *audio_thread->GetTaskRunner(), FROM_HERE,
        CrossThreadBindOnce(
            [](CrossThreadOnceClosure closure, base::WaitableEvent* event) {
              std::move(closure).Run();
              event->Signal();
            },
            std::move(closure), CrossThreadUnretained(&event)));
    event.Wait();
  };

  // Register the background thread as the audio thread.
  run_on_audio_thread(CrossThreadBindOnce(
      [](AudioContext* context) {
        context->GetDeferredTaskHandler().SetAudioThreadToCurrentThread();
      },
      WrapCrossThreadPersistent(audio_context)));

  auto feed_audio = [&](AudioBus* bus) {
    run_on_audio_thread(CrossThreadBindOnce(
        [](AudioContext* context, AudioBus* bus) {
          context->HandleAudibility(bus);
        },
        WrapCrossThreadPersistent(audio_context), CrossThreadUnretained(bus)));
  };

  auto sync_main_thread = [&]() {
    bool task_run = false;
    PostCrossThreadTask(
        *GetFrame().DomWindow()->GetTaskRunner(TaskType::kInternalMedia),
        FROM_HERE,
        CrossThreadBindOnce([](bool* task_run) { *task_run = true; },
                            CrossThreadUnretained(&task_run)));
    EXPECT_TRUE(base::test::RunUntil([&]() { return task_run; }));
  };

  scoped_refptr<AudioBus> audible_bus = AudioBus::Create(1, 128);
  audible_bus->Channel(0)->MutableSpan()[0] = 1.0f;

  scoped_refptr<AudioBus> silent_bus = AudioBus::Create(1, 128);

  // Initially, audibility is false and no starts/stops should be called.
  EXPECT_EQ(mock_audio_context_manager()->started_count(), 0);
  EXPECT_EQ(mock_audio_context_manager()->stopped_count(), 0);

  // 1. Transitioning to audible should immediately trigger a start
  // notification.
  feed_audio(audible_bus.get());
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return mock_audio_context_manager()->started_count() == 1;
  }));
  EXPECT_EQ(mock_audio_context_manager()->stopped_count(), 0);

  // 2. A short duration of silence should NOT trigger a stop notification
  // (hysteresis).
  for (int i = 0; i < 10; ++i) {
    feed_audio(silent_bus.get());
  }
  sync_main_thread();
  EXPECT_EQ(mock_audio_context_manager()->started_count(), 1);
  EXPECT_EQ(mock_audio_context_manager()->stopped_count(), 0);

  // 3. Resuming audible audio before the threshold resets the silence timer.
  feed_audio(audible_bus.get());
  sync_main_thread();
  EXPECT_EQ(mock_audio_context_manager()->started_count(), 1);
  EXPECT_EQ(mock_audio_context_manager()->stopped_count(), 0);

  // 4. A prolonged period of silence exceeding the threshold triggers a stop.
  for (int i = 0; i < 700; ++i) {
    feed_audio(silent_bus.get());
  }
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return mock_audio_context_manager()->stopped_count() == 1;
  }));
  EXPECT_EQ(mock_audio_context_manager()->started_count(), 1);

  // 5. Playing audible sound again immediately starts.
  feed_audio(audible_bus.get());
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return mock_audio_context_manager()->started_count() == 2;
  }));
  EXPECT_EQ(mock_audio_context_manager()->stopped_count(), 1);

  // 6. Suspending the context should immediately stop the audibility,
  // bypassing the hysteresis.
  {
    V8TestingScope scope;
    audio_context->suspendContext(scope.GetScriptState(),
                                  scope.GetExceptionState());
  }
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return mock_audio_context_manager()->stopped_count() == 2;
  }));
  EXPECT_EQ(mock_audio_context_manager()->started_count(), 2);

  // Clean up the background thread registration.
  run_on_audio_thread(CrossThreadBindOnce(
      [](AudioContext* context) {
        // Clear the audio thread registration by setting it to
        // nullptr/empty task runner context. Or simply let the
        // thread be destroyed.
      },
      WrapCrossThreadPersistent(audio_context)));
}

// Test that when the audibility hysteresis feature flag is disabled,
// transitioning to silence immediately triggers a stop notification.
TEST_F(AudioContextTest, AudioContextAudibilityNoHysteresis) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      blink::features::kWebAudioAudibilityHysteresis);

  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

  SetContextState(audio_context, V8AudioContextState::Enum::kRunning);
  ExpectContextBecomesRunningAsync(audio_context);

  // Create a background thread to simulate the audio thread.
  std::unique_ptr<NonMainThread> audio_thread = NonMainThread::CreateThread(
      ThreadCreationParams(ThreadType::kTestThread));

  auto run_on_audio_thread = [&](CrossThreadOnceClosure closure) {
    base::WaitableEvent event;
    PostCrossThreadTask(
        *audio_thread->GetTaskRunner(), FROM_HERE,
        CrossThreadBindOnce(
            [](CrossThreadOnceClosure closure, base::WaitableEvent* event) {
              std::move(closure).Run();
              event->Signal();
            },
            std::move(closure), CrossThreadUnretained(&event)));
    event.Wait();
  };

  // Register the background thread as the audio thread.
  run_on_audio_thread(CrossThreadBindOnce(
      [](AudioContext* context) {
        context->GetDeferredTaskHandler().SetAudioThreadToCurrentThread();
      },
      WrapCrossThreadPersistent(audio_context)));

  auto feed_audio = [&](AudioBus* bus) {
    run_on_audio_thread(CrossThreadBindOnce(
        [](AudioContext* context, AudioBus* bus) {
          context->HandleAudibility(bus);
        },
        WrapCrossThreadPersistent(audio_context), CrossThreadUnretained(bus)));
  };

  scoped_refptr<AudioBus> audible_bus = AudioBus::Create(1, 128);
  audible_bus->Channel(0)->MutableSpan()[0] = 1.0f;

  scoped_refptr<AudioBus> silent_bus = AudioBus::Create(1, 128);

  // Initially, audibility is false and no starts/stops should be called.
  EXPECT_EQ(mock_audio_context_manager()->started_count(), 0);
  EXPECT_EQ(mock_audio_context_manager()->stopped_count(), 0);

  // 1. Transitioning to audible should immediately trigger a start.
  feed_audio(audible_bus.get());
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return mock_audio_context_manager()->started_count() == 1;
  }));
  EXPECT_EQ(mock_audio_context_manager()->stopped_count(), 0);

  // 2. Feeding a single silent block should immediately trigger a stop
  // (no hysteresis).
  feed_audio(silent_bus.get());
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return mock_audio_context_manager()->stopped_count() == 1;
  }));
  EXPECT_EQ(mock_audio_context_manager()->started_count(), 1);
}

// Test that stale asynchronous audibility tasks posted from the audio thread
// are discarded if a lifecycle reset (ClearAudibilityState) occurs before
// they execute.
TEST_F(AudioContextTest, AudioContextAudibilitySequenceFiltering) {
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

  SetContextState(audio_context, V8AudioContextState::Enum::kRunning);
  ExpectContextBecomesRunningAsync(audio_context);

  // Create a background thread to simulate the audio thread.
  std::unique_ptr<NonMainThread> audio_thread = NonMainThread::CreateThread(
      ThreadCreationParams(ThreadType::kTestThread));

  auto run_on_audio_thread = [&](CrossThreadOnceClosure closure) {
    base::WaitableEvent event;
    PostCrossThreadTask(
        *audio_thread->GetTaskRunner(), FROM_HERE,
        CrossThreadBindOnce(
            [](CrossThreadOnceClosure closure, base::WaitableEvent* event) {
              std::move(closure).Run();
              event->Signal();
            },
            std::move(closure), CrossThreadUnretained(&event)));
    event.Wait();
  };

  // Register the background thread as the audio thread.
  run_on_audio_thread(CrossThreadBindOnce(
      [](AudioContext* context) {
        context->GetDeferredTaskHandler().SetAudioThreadToCurrentThread();
      },
      WrapCrossThreadPersistent(audio_context)));

  auto feed_audio = [&](AudioBus* bus) {
    run_on_audio_thread(CrossThreadBindOnce(
        [](AudioContext* context, AudioBus* bus) {
          context->HandleAudibility(bus);
        },
        WrapCrossThreadPersistent(audio_context), CrossThreadUnretained(bus)));
  };

  auto sync_main_thread = [&]() {
    bool task_run = false;
    PostCrossThreadTask(
        *GetFrame().DomWindow()->GetTaskRunner(TaskType::kInternalMedia),
        FROM_HERE,
        CrossThreadBindOnce([](bool* task_run) { *task_run = true; },
                            CrossThreadUnretained(&task_run)));
    EXPECT_TRUE(base::test::RunUntil([&]() { return task_run; }));
  };

  scoped_refptr<AudioBus> audible_bus = AudioBus::Create(1, 128);
  audible_bus->Channel(0)->MutableSpan()[0] = 1.0f;

  // Initially, audibility is false.
  EXPECT_EQ(mock_audio_context_manager()->started_count(), 0);
  EXPECT_EQ(mock_audio_context_manager()->stopped_count(), 0);

  // 1. Feed audible audio. This posts NotifyAudibleAudioStarted(sequence_id=0)
  // to the main thread, but we do NOT run the main thread loop yet.
  feed_audio(audible_bus.get());

  // 2. Call ClearAudibilityState() synchronously. This resets was_audible_ to
  // false and increments the sequence ID to 1.
  ClearAudibilityState(audio_context);

  // 4. Feed audible audio again. This posts
  // NotifyAudibleAudioStarted(sequence_id=1).
  feed_audio(audible_bus.get());

  // 5. Now run the main thread task runner.
  // The first task (sequence_id=0) should be discarded because its sequence ID
  // (0) does not match the current audibility_sequence_id (1).
  // The second task (sequence_id=1) should be processed because it matches.
  // Therefore, started_count() should be exactly 1, and no crashes should occur.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return mock_audio_context_manager()->started_count() == 1;
  }));
  sync_main_thread();

  EXPECT_EQ(mock_audio_context_manager()->started_count(), 1);
  EXPECT_EQ(mock_audio_context_manager()->stopped_count(), 0);

  // Clean up the background thread registration.
  run_on_audio_thread(CrossThreadBindOnce(
      [](AudioContext* context) {
        // Clear the audio thread registration by setting it to
        // nullptr/empty task runner context. Or simply let the
        // thread be destroyed.
      },
      WrapCrossThreadPersistent(audio_context)));
}

// Test initialization/uninitialization of MediaDeviceService.
TEST_F(AudioContextTest, MediaDevicesService) {
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

  EXPECT_FALSE(audio_context->is_media_device_service_initialized_);
  audio_context->InitializeMediaDeviceService();
  EXPECT_TRUE(audio_context->is_media_device_service_initialized_);
  audio_context->UninitializeMediaDeviceService();
  EXPECT_FALSE(audio_context->media_device_service_.is_bound());
  EXPECT_FALSE(audio_context->media_device_service_receiver_.is_bound());
}

TEST_F(AudioContextTest, OnRenderErrorFromPlatformDestination) {
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(audio_context);
  ExpectContextRunning(audio_context);

  audio_context->invoke_onrendererror_from_platform_for_testing();
  EXPECT_TRUE(audio_context->render_error_occurred_);
}

class ContextRenderer : public GarbageCollected<ContextRenderer> {
 public:
  explicit ContextRenderer(AudioContext* context)
      : context_(context),
        audio_thread_(ThreadType::kRealtimeAudioWorkletThread) {}
  ~ContextRenderer() = default;

  void Init() {
    audio_thread_.RunOnAudioThreadWithContext(
        context_.Get(),
        CrossThreadBindOnce([]() {}));
  }

  void Render(uint32_t frames_to_process,
              base::TimeDelta playout_delay,
              const media::AudioGlitchInfo& glitch_info) {
    audio_thread_.RunOnAudioThread(
        CrossThreadBindOnce(&ContextRenderer::RenderOnAudioThread,
                            WrapCrossThreadWeakPersistent(this),
                            frames_to_process, playout_delay, glitch_info));
  }

  void Trace(Visitor* visitor) const { visitor->Trace(context_); }

  AudioPlaybackStats* GetPlaybackStats() {
    return static_cast<AudioContext*>(context_)->playbackStats();
  }

 private:
  void RenderOnAudioThread(uint32_t frames_to_process,
                           base::TimeDelta playout_delay,
                           const media::AudioGlitchInfo& glitch_info) {
    const AudioIOPosition output_position{0, 0, 0};
    const AudioCallbackMetric audio_callback_metric;
    static_cast<AudioContext*>(context_)->HandlePreRenderTasks(
        frames_to_process, &output_position, &audio_callback_metric,
        playout_delay, glitch_info);
  }

  WeakMember<AudioContext> context_;
  FakeAudioThread audio_thread_;
};

class AudioContextStatsTest : public AudioContextTest, public base::TickClock {
 protected:
  AudioContextStatsTest() {
    mock_permission_service_ = std::make_unique<MockPermissionService>();
  }

  ~AudioContextStatsTest() override = default;

  void FlushPermissionService(AudioContext* audio_context) {
    // It is necessary to flush the components twice to ensure that the
    // subscription mechanism has finished setting up.
    mock_permission_service_->Flush();
    audio_context->permission_service_.FlushForTesting();
    mock_permission_service_->Flush();
    audio_context->permission_service_.FlushForTesting();
  }

  void SetUp() override {
    AudioContextTest::SetUp();
    GetFrame().DomWindow()->GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::PermissionService::Name_,
        BindRepeating(&MockPermissionService::BindRequest,
                      Unretained(mock_permission_service_.get())));
  }

  void TearDown() override {
    AudioContextTest::TearDown();
    GetFrame().DomWindow()->GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::PermissionService::Name_, {});
  }

  void VerifyPlaybackStats(AudioPlaybackStats* playback_stats,
                           ScriptState* script_state,
                           int total_processed_frames,
                           const media::AudioGlitchInfo& total_glitches,
                           base::TimeDelta average_delay,
                           base::TimeDelta min_delay,
                           base::TimeDelta max_delay,
                           int source_line) {
    ExecutionContext* execution_context = ExecutionContext::From(script_state);
    bool cross_origin_isolated =
        execution_context ? execution_context->CrossOriginIsolatedCapability()
                          : false;

    EXPECT_EQ(playback_stats->underrunEvents(script_state),
              total_glitches.count)
        << " LINE " << source_line;
    EXPECT_FLOAT_EQ(
        playback_stats->underrunDuration(script_state),
        ConvertDOMHighResTimeStampToSeconds(Performance::ClampTimeResolution(
            total_glitches.duration, cross_origin_isolated)))
        << " LINE " << source_line;
    EXPECT_FLOAT_EQ(
        playback_stats->averageLatency(script_state),
        ConvertDOMHighResTimeStampToSeconds(Performance::ClampTimeResolution(
            average_delay, cross_origin_isolated)))
        << " LINE " << source_line;
    EXPECT_FLOAT_EQ(
        playback_stats->minimumLatency(script_state),
        ConvertDOMHighResTimeStampToSeconds(Performance::ClampTimeResolution(
            min_delay, cross_origin_isolated)))
        << " LINE " << source_line;
    EXPECT_FLOAT_EQ(
        playback_stats->maximumLatency(script_state),
        ConvertDOMHighResTimeStampToSeconds(Performance::ClampTimeResolution(
            max_delay, cross_origin_isolated)))
        << " LINE " << source_line;

    base::TimeDelta expected_total_duration =
        media::AudioTimestampHelper::FramesToTime(
            total_processed_frames, platform()->AudioHardwareSampleRate()) +
        total_glitches.duration;
    double coarsened_expected = ConvertDOMHighResTimeStampToSeconds(
        Performance::ClampTimeResolution(expected_total_duration,
                                         cross_origin_isolated));
    EXPECT_NEAR(playback_stats->totalDuration(script_state),
                coarsened_expected, 0.00011)
        << " LINE " << source_line;
  }

  void RenderAndCheckIfPlaybackStatsChanged(base::TimeDelta render_duration,
                                            ContextRenderer* renderer,
                                            ScriptState* script_state,
                                            bool expect_change) {
    fake_time_now_ += render_duration;

    AudioPlaybackStats* playback_stats = renderer->GetPlaybackStats();
    int glitches_before = playback_stats->underrunEvents(script_state);
    double duration_before = playback_stats->totalDuration(script_state);
    double latency_before = playback_stats->averageLatency(script_state);

    renderer->Render(
        1000,
        base::Milliseconds(50) + (fake_time_now_ - base::TimeTicks()) / 10,
        media::AudioGlitchInfo{.duration = base::Milliseconds(10), .count = 1});
    ToEventLoop(script_state).PerformMicrotaskCheckpoint();

    int glitches_after = playback_stats->underrunEvents(script_state);
    double duration_after = playback_stats->totalDuration(script_state);
    double latency_after = playback_stats->averageLatency(script_state);
    EXPECT_EQ(glitches_before != glitches_after, expect_change);
    EXPECT_EQ(duration_before != duration_after, expect_change);
    EXPECT_EQ(latency_before != latency_after, expect_change);
  }

  // TickClock implementation
  base::TimeTicks NowTicks() const override { return fake_time_now_; }

  base::TimeTicks fake_time_now_;

  std::unique_ptr<MockPermissionService> mock_permission_service_;
};

TEST_F(AudioContextStatsTest, PlaybackStatsValues) {
  blink::WebRuntimeFeatures::EnableFeatureFromString(
      "AudioContextPlaybackStats", true);
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  audio_context->set_clock_for_testing(this);

  constexpr int kNumberOfRenderEvents = 9;
  std::array<uint32_t, kNumberOfRenderEvents> frames_to_process{
      100, 200, 300, 10, 500, 120, 120, 30, 100};
  std::array<base::TimeDelta, kNumberOfRenderEvents> playback_delay{
      base::Milliseconds(10),  base::Milliseconds(20), base::Milliseconds(300),
      base::Milliseconds(107), base::Milliseconds(17), base::Milliseconds(3),
      base::Milliseconds(500), base::Milliseconds(10),
      base::Milliseconds(112)};
  const std::array<media::AudioGlitchInfo, kNumberOfRenderEvents> glitch_info{
      media::AudioGlitchInfo{.duration = base::Milliseconds(5), .count = 1},
      {},
      {.duration = base::Milliseconds(60), .count = 3},
      {},
      {.duration = base::Milliseconds(600), .count = 20},
      {.duration = base::Milliseconds(200), .count = 5},
      {},
      {.duration = base::Milliseconds(2), .count = 1},
      {.duration = base::Milliseconds(15), .count = 5}};

  media::AudioGlitchInfo total_glitches;
  int total_processed_frames = 0;
  int interval_processed_frames = 0;
  base::TimeDelta interval_delay_sum;
  base::TimeDelta last_delay;
  base::TimeDelta max_delay;
  base::TimeDelta min_delay = base::TimeDelta::Max();

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  AudioPlaybackStats* playback_stats = audio_context->playbackStats();

  ContextRenderer* renderer =
      MakeGarbageCollected<ContextRenderer>(audio_context);
  renderer->Init();

  // Empty stats in be beginning, all latencies are zero.
  VerifyPlaybackStats(playback_stats, script_state, total_processed_frames,
                      total_glitches, last_delay, last_delay, last_delay,
                      __LINE__);

  int i = 0;
  for (; i < 3; ++i) {
    fake_time_now_ += base::Seconds(1);
    // Do some rendering.
    renderer->Render(frames_to_process[i], playback_delay[i], glitch_info[i]);

    total_glitches += glitch_info[i];
    last_delay = playback_delay[i];
    total_processed_frames += frames_to_process[i];
    interval_processed_frames += frames_to_process[i];
    interval_delay_sum += playback_delay[i] * frames_to_process[i];
    max_delay = std::max<base::TimeDelta>(max_delay, playback_delay[i]);
    min_delay = std::min<base::TimeDelta>(min_delay, playback_delay[i]);

    // New execution cycle.
    ToEventLoop(script_state).PerformMicrotaskCheckpoint();

    // Stats updated.
    VerifyPlaybackStats(playback_stats, script_state, total_processed_frames,
                        total_glitches,
                        interval_delay_sum / interval_processed_frames,
                        min_delay, max_delay, __LINE__);
  }

  // Same stats, since we are within the same execution cycle.
  VerifyPlaybackStats(playback_stats, script_state, total_processed_frames,
                      total_glitches,
                      interval_delay_sum / interval_processed_frames, min_delay,
                      max_delay, __LINE__);

  // Reset stats.
  playback_stats->resetLatency(script_state);

  min_delay = base::TimeDelta::Max();
  max_delay = base::TimeDelta();
  interval_processed_frames = 0;
  interval_delay_sum = base::TimeDelta();

  // Getting reset stats.
  VerifyPlaybackStats(playback_stats, script_state, total_processed_frames,
                      total_glitches, last_delay, last_delay, last_delay,
                      __LINE__);

  // New execution cycle.
  ToEventLoop(script_state).PerformMicrotaskCheckpoint();

  // Stats are still the same, since there have been no rendering yet.
  VerifyPlaybackStats(playback_stats, script_state, total_processed_frames,
                      total_glitches, last_delay, last_delay, last_delay,
                      __LINE__);

  for (; i < 4; ++i) {
    fake_time_now_ += base::Seconds(1);
    // Do some rendering after reset.
    renderer->Render(frames_to_process[i], playback_delay[i], glitch_info[i]);

    total_glitches += glitch_info[i];
    last_delay = playback_delay[i];
    total_processed_frames += frames_to_process[i];
    interval_processed_frames += frames_to_process[i];
    interval_delay_sum += playback_delay[i] * frames_to_process[i];
    max_delay = std::max<base::TimeDelta>(max_delay, playback_delay[i]);
    min_delay = std::min<base::TimeDelta>(min_delay, playback_delay[i]);

    // New execution cycle.
    ToEventLoop(script_state).PerformMicrotaskCheckpoint();

    // Stats reflect the state after the last reset.
    VerifyPlaybackStats(playback_stats, script_state, total_processed_frames,
                        total_glitches,
                        interval_delay_sum / interval_processed_frames,
                        min_delay, max_delay, __LINE__);
  }

  // Cache the current state: we'll be doing rendering several times without
  // advancing to the next execution cycle.
  const media::AudioGlitchInfo observed_total_glitches = total_glitches;
  const int observed_total_processed_frames = total_processed_frames;
  const base::TimeDelta observed_average_delay =
      interval_delay_sum / interval_processed_frames;
  const base::TimeDelta observed_max_delay = max_delay;
  const base::TimeDelta observed_min_delay = min_delay;

  VerifyPlaybackStats(playback_stats, script_state,
                      observed_total_processed_frames, observed_total_glitches,
                      observed_average_delay, observed_min_delay,
                      observed_max_delay, __LINE__);

  // Starting the execution cycle.
  ToEventLoop(script_state).PerformMicrotaskCheckpoint();

  // Still same stats: there has been no new rendering.
  VerifyPlaybackStats(playback_stats, script_state,
                      observed_total_processed_frames, observed_total_glitches,
                      observed_average_delay, observed_min_delay,
                      observed_max_delay, __LINE__);

  for (; i < 8; ++i) {
    fake_time_now_ += base::Seconds(1);
    // Render.
    renderer->Render(frames_to_process[i], playback_delay[i], glitch_info[i]);

    // Still same stats: we are in the same execution cycle.
    VerifyPlaybackStats(playback_stats, script_state,
                        observed_total_processed_frames,
                        observed_total_glitches, observed_average_delay,
                        observed_min_delay, observed_max_delay, __LINE__);

    total_glitches += glitch_info[i];
    last_delay = playback_delay[i];
    total_processed_frames += frames_to_process[i];
    interval_processed_frames += frames_to_process[i];
    interval_delay_sum += playback_delay[i] * frames_to_process[i];
    max_delay = std::max<base::TimeDelta>(max_delay, playback_delay[i]);
    min_delay = std::min<base::TimeDelta>(min_delay, playback_delay[i]);
  }

  // New execution cycle.
  ToEventLoop(script_state).PerformMicrotaskCheckpoint();

  // Stats are updated with all the new info.
  VerifyPlaybackStats(playback_stats, script_state, total_processed_frames,
                      total_glitches,
                      interval_delay_sum / interval_processed_frames, min_delay,
                      max_delay, __LINE__);

  // Reset stats.
  playback_stats->resetLatency(script_state);

  // Cache the current state: we'll be doing rendering several times without
  // advancing to the next execution cycle.
  const media::AudioGlitchInfo reset_total_glitches = total_glitches;
  const int reset_total_processed_frames = total_processed_frames;
  const base::TimeDelta reset_average_delay = last_delay;
  const base::TimeDelta reset_max_delay = last_delay;
  const base::TimeDelta reset_min_delay = last_delay;

  // Still same stats: we are in the same execution cycle.
  VerifyPlaybackStats(
      playback_stats, script_state, reset_total_processed_frames,
      reset_total_glitches, reset_average_delay, reset_min_delay,
      reset_max_delay, __LINE__);

  min_delay = base::TimeDelta::Max();
  max_delay = base::TimeDelta();
  interval_processed_frames = 0;
  interval_delay_sum = base::TimeDelta();

  // Render while in the same execution cycle.
  for (; i < kNumberOfRenderEvents; ++i) {
    fake_time_now_ += base::Seconds(1);
    renderer->Render(frames_to_process[i], playback_delay[i], glitch_info[i]);

    // Still same stats we got after reset: we are in the same execution cycle.
    VerifyPlaybackStats(playback_stats, script_state,
                        reset_total_processed_frames, reset_total_glitches,
                        reset_average_delay, reset_min_delay, reset_max_delay,
                        __LINE__);

    total_glitches += glitch_info[i];
    last_delay = playback_delay[i];
    total_processed_frames += frames_to_process[i];
    interval_processed_frames += frames_to_process[i];
    interval_delay_sum += playback_delay[i] * frames_to_process[i];
    max_delay = std::max<base::TimeDelta>(max_delay, playback_delay[i]);
    min_delay = std::min<base::TimeDelta>(min_delay, playback_delay[i]);
  }

  // New execution cycle.
  ToEventLoop(script_state).PerformMicrotaskCheckpoint();

  // In the new execution cycle stats have all the info received after the last
  // reset.
  VerifyPlaybackStats(playback_stats, script_state, total_processed_frames,
                      total_glitches,
                      interval_delay_sum / interval_processed_frames, min_delay,
                      max_delay, __LINE__);
}

TEST_F(AudioContextStatsTest, PlaybackStatsUpdateRateRestriction) {
  blink::WebRuntimeFeatures::EnableFeatureFromString(
      "AudioContextPlaybackStats", true);
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  audio_context->set_clock_for_testing(this);
  FlushPermissionService(audio_context);

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ContextRenderer* renderer =
      MakeGarbageCollected<ContextRenderer>(audio_context);
  renderer->Init();

  // 0.5s interval is too short for the stats to update.
  RenderAndCheckIfPlaybackStatsChanged(base::Seconds(0.5), renderer,
                                       script_state,
                                       /*expect_change=*/false);

  // 1s interval is long enough for the stats to update.
  RenderAndCheckIfPlaybackStatsChanged(base::Seconds(1), renderer, script_state,
                                       /*expect_change=*/true);

  // 0.5s interval is too short for the stats to update.
  RenderAndCheckIfPlaybackStatsChanged(base::Seconds(0.5), renderer,
                                       script_state,
                                       /*expect_change=*/false);
}

TEST_F(AudioContextStatsTest, PlaybackStatsVisibilityRestriction) {
  blink::WebRuntimeFeatures::EnableFeatureFromString(
      "AudioContextPlaybackStats", true);
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  audio_context->set_clock_for_testing(this);
  FlushPermissionService(audio_context);

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ContextRenderer* renderer =
      MakeGarbageCollected<ContextRenderer>(audio_context);
  renderer->Init();

  // The page is visible by default.
  RenderAndCheckIfPlaybackStatsChanged(base::Seconds(1), renderer, script_state,
                                       /*expect_change=*/true);

  // Hide the page.
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               /*is_initial_state=*/false);

  // Now that the page is hidden, the stats will not be updated.
  RenderAndCheckIfPlaybackStatsChanged(base::Seconds(1), renderer, script_state,
                                       /*expect_change=*/false);

  // Make the page visible again.
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kVisible,
                               /*is_initial_state=*/false);

  // Now that the page is visible again, the stats will be updated.
  RenderAndCheckIfPlaybackStatsChanged(base::Seconds(1), renderer, script_state,
                                       /*expect_change=*/true);
}

TEST_F(AudioContextStatsTest, PlaybackStatsVisibilityDataDiscard) {
  blink::WebRuntimeFeatures::EnableFeatureFromString(
      "AudioContextPlaybackStats", true);
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  audio_context->set_clock_for_testing(this);
  FlushPermissionService(audio_context);

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ContextRenderer* renderer =
      MakeGarbageCollected<ContextRenderer>(audio_context);
  renderer->Init();

  // 1. Page is visible by default. Render some baseline audio.
  RenderAndCheckIfPlaybackStatsChanged(
      base::Seconds(1), renderer, script_state, /*expect_change=*/true);

  AudioPlaybackStats* playback_stats = audio_context->playbackStats();
  int glitches_before = playback_stats->underrunEvents(script_state);

  // 2. Hide the page.
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               /*is_initial_state=*/false);

  // 3. Render audio with glitches while hidden.
  fake_time_now_ += base::Seconds(1);
  renderer->Render(
      1000, base::Milliseconds(50),
      media::AudioGlitchInfo{.duration = base::Milliseconds(10), .count = 1});
  ToEventLoop(script_state).PerformMicrotaskCheckpoint();

  // 4. Make the page visible again.
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kVisible,
                               /*is_initial_state=*/false);

  // 5. Render one quantum without glitches to trigger stats update.
  fake_time_now_ += base::Seconds(1);
  renderer->Render(1000, base::Milliseconds(50), media::AudioGlitchInfo{});
  ToEventLoop(script_state).PerformMicrotaskCheckpoint();

  // 6. Verify that stats did NOT increase by the glitches or the duration from
  // the hidden period.
  int glitches_after = playback_stats->underrunEvents(script_state);
  EXPECT_EQ(glitches_before, glitches_after);
  ExecutionContext* execution_context = ExecutionContext::From(script_state);
  bool cross_origin_isolated =
      execution_context ? execution_context->CrossOriginIsolatedCapability()
                        : false;

  base::TimeDelta expected_total_duration =
      media::AudioTimestampHelper::FramesToTime(
          2000, audio_context->sampleRate()) +
      base::Milliseconds(10);  // 10ms baseline glitch
  double duration_after = ConvertDOMHighResTimeStampToSeconds(
      Performance::ClampTimeResolution(expected_total_duration,
                                       cross_origin_isolated));
  // We use EXPECT_NEAR with a 110 microseconds tolerance (0.00011s) to
  // allow for coarsening grid alignment and sub-microsecond rounding errors.
  EXPECT_NEAR(playback_stats->totalDuration(script_state), duration_after,
              0.00011);
}

TEST_F(AudioContextStatsTest, PlaybackStatsMicrophoneRestrictionStartsDenied) {
  blink::WebRuntimeFeatures::EnableFeatureFromString(
      "AudioContextPlaybackStats", true);
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  audio_context->set_clock_for_testing(this);
  FlushPermissionService(audio_context);

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ContextRenderer* renderer =
      MakeGarbageCollected<ContextRenderer>(audio_context);
  renderer->Init();

  // Since we want to test that the microphone permission allows stat updates,
  // the page needs to be hidden.
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               /*is_initial_state=*/false);

  // There is no microphone permission, so stats will not be updated.
  RenderAndCheckIfPlaybackStatsChanged(base::Seconds(1), renderer, script_state,
                                       /*expect_change=*/false);

  mock_permission_service_->permission_ =
      mojom::blink::PermissionStatus::GRANTED;
  mock_permission_service_->NotifyObserver();
  FlushPermissionService(audio_context);

  // Now that we have microphone permission, the stats will be updated.
  RenderAndCheckIfPlaybackStatsChanged(base::Seconds(1), renderer, script_state,
                                       /*expect_change=*/true);
}

TEST_F(AudioContextStatsTest, PlaybackStatsMicrophoneRestrictionStartsGranted) {
  blink::WebRuntimeFeatures::EnableFeatureFromString(
      "AudioContextPlaybackStats", true);
  AudioContextOptions* options = AudioContextOptions::Create();

  // Grant microphone permission before creating the AudioContext.
  mock_permission_service_->permission_ =
      mojom::blink::PermissionStatus::GRANTED;

  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  audio_context->set_clock_for_testing(this);
  FlushPermissionService(audio_context);

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ContextRenderer* renderer =
      MakeGarbageCollected<ContextRenderer>(audio_context);
  renderer->Init();

  // Since we want to test that the microphone permission allows stat updates,
  // the page needs to be hidden.
  GetPage().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               /*is_initial_state=*/false);

  // Since we have microphone permission, the stats will be updated.
  RenderAndCheckIfPlaybackStatsChanged(base::Seconds(1), renderer, script_state,
                                       /*expect_change=*/true);
}

// Test that HasPendingActivity returns false after closeContext() is called,
// even if the permission receiver is bound (which previously caused a leak).
TEST_F(AudioContextStatsTest, HasPendingActivityAfterClose) {
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

  // Flush the permission service to ensure the receiver becomes bound.
  FlushPermissionService(audio_context);
  EXPECT_TRUE(audio_context->HasPendingActivity());

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  DummyExceptionStateForTesting exception_state;
  audio_context->closeContext(script_state, exception_state);

  EXPECT_FALSE(audio_context->HasPendingActivity());
}

// Test that closed AudioContext instances are reclaimed by Oilpan garbage
// collection, even if closeContext() is called before the permission service
// finishes its initial check.
TEST_F(AudioContextTest, ClosedAudioContextReclaimedByGarbageCollection) {
  WeakPersistent<AudioContext> weak_context;
  {
    AudioContextOptions* options = AudioContextOptions::Create();
    AudioContext* audio_context = AudioContext::Create(
        GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
    weak_context = audio_context;

    ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
    ScriptState::Scope scope(script_state);
    DummyExceptionStateForTesting exception_state;
    audio_context->closeContext(script_state, exception_state);
  }

  test::RunPendingTasks();
  WebHeap::CollectAllGarbageForTesting();
  EXPECT_EQ(weak_context.Get(), nullptr);
}

// Test that a closed AudioContext is reclaimed by garbage collection even if
// the permission service check completed before closeContext() was called.
TEST_F(AudioContextStatsTest, ClosedAudioContextReclaimedAfterPermissionBound) {
  WeakPersistent<AudioContext> weak_context;
  {
    AudioContextOptions* options = AudioContextOptions::Create();
    AudioContext* audio_context = AudioContext::Create(
        GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
    weak_context = audio_context;

    FlushPermissionService(audio_context);
    EXPECT_TRUE(audio_context->HasPendingActivity());

    ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
    ScriptState::Scope scope(script_state);
    DummyExceptionStateForTesting exception_state;
    audio_context->closeContext(script_state, exception_state);
    EXPECT_FALSE(audio_context->HasPendingActivity());
  }

  test::RunPendingTasks();
  WebHeap::CollectAllGarbageForTesting();
  EXPECT_EQ(weak_context.Get(), nullptr);
}

// Test that tearing down the frame/context on an already-closed AudioContext
// (where audio_context_manager_ was reset) does not re-execute DidClose() or
// crash when GetWindow()->GetFrame() is null.
TEST_F(AudioContextTest, ClosedAudioContextContextDestroyedDoesNotCrash) {
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  DummyExceptionStateForTesting exception_state;
  audio_context->closeContext(script_state, exception_state);
  EXPECT_EQ(audio_context->ContextState(), V8AudioContextState::Enum::kClosed);
  test::RunPendingTasks();
  EXPECT_EQ(mock_audio_context_manager()->closed_count(), 1);

  GetFrame().DomWindow()->FrameDestroyed();
  test::RunPendingTasks();
  EXPECT_EQ(mock_audio_context_manager()->closed_count(), 1);
}

TEST_F(AudioContextStatsTest, PlaybackStatsCoarsening) {
  blink::WebRuntimeFeatures::EnableFeatureFromString(
      "AudioContextPlaybackStats", true);
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  audio_context->set_clock_for_testing(this);

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  AudioPlaybackStats* playback_stats = audio_context->playbackStats();

  ContextRenderer* renderer =
      MakeGarbageCollected<ContextRenderer>(audio_context);
  renderer->Init();

  // Advance time to allow updates.
  fake_time_now_ += base::Seconds(1);

  // Render with a very specific "fine" latency: 10.123 ms = 10123 us.
  base::TimeDelta fine_delay = base::Microseconds(10123);
  renderer->Render(100, fine_delay, media::AudioGlitchInfo{});

  ToEventLoop(script_state).PerformMicrotaskCheckpoint();

  double max_latency = playback_stats->maximumLatency(script_state);
  int64_t max_latency_us = std::round(max_latency * 1000000.0);

  // It should be a multiple of 100 us (0.1 ms).
  EXPECT_EQ(max_latency_us % 100, 0) << "max_latency: " << max_latency;
  EXPECT_TRUE(max_latency_us == 10100 || max_latency_us == 10200)
      << "max_latency_us: " << max_latency_us;
}

// Test that AudioWorklet and its messaging proxy are signaled to terminate
// when the AudioContext is closed.
TEST_F(AudioContextTest, AudioWorkletTerminatedOnClose) {
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  // Trigger proxy creation directly via friend access.
  auto* audio_worklet = audio_context->audioWorklet();
  audio_worklet->proxies_.push_back(audio_worklet->CreateGlobalScope());

  auto* proxy = audio_worklet->GetMessagingProxy();
  ASSERT_TRUE(proxy);
  // Ensure the proxy is not requested to terminate initially.
  EXPECT_FALSE(proxy->AskedToTerminate());

  DummyExceptionStateForTesting exception_state;
  audio_context->closeContext(script_state, exception_state);

  EXPECT_TRUE(proxy->AskedToTerminate());

  // Wait for worker thread to shut down to avoid race on g_platform.
  proxy->GetBackingWorkerThread()->WaitForShutdownForTesting();
}

// Verifies WindowPerformance::timeOrigin() propagates through
// ThreadedWorkletMessagingProxy::Initialize() to WorkletPerformance.
TEST_F(AudioContextTest, AudioWorkletPerformanceTimeOrigin) {
  ScopedAudioWorkletPerformanceForTest scoped_performance(true);
  ScopedAudioWorkletPerformanceTimeOriginForTest scoped_time_origin(true);

  AudioContext* audio_context =
      AudioContext::Create(GetFrame().DomWindow(),
                           AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  auto* audio_worklet = audio_context->audioWorklet();
  audio_worklet->proxies_.push_back(audio_worklet->CreateGlobalScope());
  WorkerThread* worker_thread =
      audio_worklet->GetMessagingProxy()->GetBackingWorkerThread();
  ASSERT_TRUE(worker_thread);

  DOMHighResTimeStamp worklet_time_origin = 0.0;
  base::WaitableEvent done;
  PostCrossThreadTask(
      *worker_thread->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(
          [](WorkerThread* thread, DOMHighResTimeStamp* out_time_origin,
             base::WaitableEvent* event) {
            absl::Cleanup signal_on_exit = [event] { event->Signal(); };
            auto* global_scope =
                To<AudioWorkletGlobalScope>(thread->GlobalScope());
            ASSERT_NE(global_scope->performance(), nullptr);
            *out_time_origin = global_scope->performance()->timeOrigin();
          },
          CrossThreadUnretained(worker_thread),
          CrossThreadUnretained(&worklet_time_origin),
          CrossThreadUnretained(&done)));
  done.Wait();

  EXPECT_GT(worklet_time_origin, 0.0);
  EXPECT_EQ(
      worklet_time_origin,
      DOMWindowPerformance::performance(*GetFrame().DomWindow())->timeOrigin());

  DummyExceptionStateForTesting exception_state;
  audio_context->closeContext(script_state, exception_state);
  worker_thread->WaitForShutdownForTesting();
}

// Test that releasing the last reference to an AudioWorkletHandler during
// CreateProcessor teardown safely executes on the main thread instead of
// running ~AudioHandler on the AudioWorklet thread (which triggers
// DCHECK(IsMainThread())).
TEST_F(AudioContextTest, AudioWorkletCreateProcessorTeardownOnMainThread) {
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  auto* audio_worklet = audio_context->audioWorklet();
  audio_worklet->proxies_.push_back(audio_worklet->CreateGlobalScope());

  auto* proxy = audio_worklet->GetMessagingProxy();
  ASSERT_TRUE(proxy);

  WorkerThread* worker_thread = proxy->GetBackingWorkerThread();
  ASSERT_TRUE(worker_thread);

  // Register dummy-processor in the AudioWorkletGlobalScope.
  base::WaitableEvent registration_event;
  PostCrossThreadTask(
      *worker_thread->GetTaskRunner(TaskType::kMiscPlatformAPI), FROM_HERE,
      CrossThreadBindOnce(
          [](WorkerThread* thread, base::WaitableEvent* event) {
            auto* global_scope =
                To<AudioWorkletGlobalScope>(thread->GlobalScope());
            ScriptState* script_state =
                global_scope->ScriptController()->GetScriptState();
            ScriptState::Scope scope(script_state);
            String source_code =
                "class DummyProcessor extends AudioWorkletProcessor {"
                "  process() { return true; }"
                "};"
                "registerProcessor('dummy-processor', DummyProcessor);";
            ClassicScript::CreateUnspecifiedScript(source_code)
                ->RunScriptOnScriptState(script_state);
            event->Signal();
          },
          CrossThreadUnretained(worker_thread),
          CrossThreadUnretained(&registration_event)));
  registration_event.Wait();

  AudioWorkletNodeOptions* node_options = AudioWorkletNodeOptions::Create();
  auto* node = MakeGarbageCollected<AudioWorkletNode>(
      *audio_context, "dummy-processor", node_options,
      Vector<CrossThreadAudioParamInfo>(), nullptr);
  scoped_refptr<AudioWorkletHandler> handler =
      WrapRefCounted(&static_cast<AudioWorkletHandler&>(node->Handler()));

  auto* channel = MakeGarbageCollected<MessageChannel>(
      audio_context->GetExecutionContext());
  MessagePortChannel processor_port_channel = channel->port2()->Disentangle();

  handler->MarkProcessorInactiveOnMainThread();

  WeakPersistent<AudioWorkletNode> weak_node = node;

  // Block the worker thread until the main thread has dropped all references.
  base::WaitableEvent worker_block_event;
  PostCrossThreadTask(
      *worker_thread->GetTaskRunner(TaskType::kMiscPlatformAPI), FROM_HERE,
      CrossThreadBindOnce([](base::WaitableEvent* event) { event->Wait(); },
                          CrossThreadUnretained(&worker_block_event)));

  // Dispatch CreateProcessor and drop all main thread references.
  proxy->CreateProcessor(handler, std::move(processor_port_channel),
                         SerializedScriptValue::NullValue());
  EXPECT_EQ(proxy->pending_create_processor_handlers_.size(), 1u);
  handler = nullptr;
  node = nullptr;
  WebHeap::CollectAllGarbageForTesting();
  EXPECT_EQ(weak_node.Get(), nullptr);
  audio_context->GetDeferredTaskHandler().ClearHandlersToBeDeleted();

  // Unblock worker thread so CreateProcessor runs.
  worker_block_event.Signal();

  // Flush the worker thread task queue and run main thread tasks.
  base::WaitableEvent wait_event;
  PostCrossThreadTask(
      *worker_thread->GetTaskRunner(TaskType::kMiscPlatformAPI), FROM_HERE,
      CrossThreadBindOnce(&base::WaitableEvent::Signal,
                          CrossThreadUnretained(&wait_event)));
  wait_event.Wait();
  test::RunPendingTasks();
  EXPECT_TRUE(proxy->pending_create_processor_handlers_.empty());

  DummyExceptionStateForTesting exception_state;
  audio_context->closeContext(script_state, exception_state);
  worker_thread->WaitForShutdownForTesting();
}

// Test that an active AudioWorklet shared MessagePort keeps neither its
// associated AudioWorklet nor the BaseAudioContext alive, and that the port is
// collected after its peer disconnects without an explicit close() call.
TEST_F(AudioContextTest, AudioWorkletSharedPortGCWithoutExplicitClose) {
  ScopedAudioWorkletSharedPortForTest scoped_feature(true);
  WeakPersistent<OfflineAudioContext> weak_context;
  WeakPersistent<AudioWorklet> weak_worklet;
  WeakPersistent<MessagePort> weak_port;

  {
    auto* context = OfflineAudioContext::Create(
        GetFrame().DomWindow(), /*number_of_channels=*/1,
        /*number_of_frames=*/128, /*sample_rate=*/44100.0f,
        ASSERT_NO_EXCEPTION);
    ASSERT_TRUE(context);

    auto* worklet = context->audioWorklet();
    ASSERT_TRUE(worklet);

    MessagePort* port = worklet->port();
    ASSERT_TRUE(port);

    EXPECT_FALSE(port->Started());
    EXPECT_FALSE(port->HasPendingActivity());

    port->start();
    EXPECT_TRUE(port->Started());
    EXPECT_TRUE(port->HasPendingActivity());

    weak_context = context;
    weak_worklet = worklet;
    weak_port = port;

    EXPECT_NE(weak_context.Get(), nullptr);
    EXPECT_NE(weak_worklet.Get(), nullptr);
    EXPECT_NE(weak_port.Get(), nullptr);
  }

  WebHeap::CollectAllGarbageForTesting();

  EXPECT_EQ(weak_context.Get(), nullptr);
  EXPECT_EQ(weak_worklet.Get(), nullptr);

  // ActiveScriptWrappableManager keeps the port alive while its
  // ExecutionContext is live and the port has pending activity.
  Persistent<MessagePort> port = weak_port.Get();
  ASSERT_TRUE(port);
  EXPECT_TRUE(port->HasPendingActivity());

  // Process the asynchronous connection error, which closes the port.
  test::RunPendingTasks();
  EXPECT_FALSE(port->HasPendingActivity());

  port.Clear();
  WebHeap::CollectAllGarbageForTesting();
  EXPECT_EQ(weak_port.Get(), nullptr);
}

TEST_F(AudioContextTest, InitialAutoplayRestrictionReleaseAllowsResume) {
  GetFrame().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kNoUserGestureRequired);
  GetFrame().GetPage()->SetInitialAutoplayRestrictionForTesting(true);
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  AudioContext* context =
      AudioContext::Create(GetFrame().DomWindow(),
                           AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  auto pending_resume =
      context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
  test::RunPendingTasks();
  ExpectContextSuspended(context);
  EXPECT_EQ(pending_resume.V8Promise()->State(), v8::Promise::kPending);

  GetFrame().GetPage()->SetInitialAutoplayRestrictionForTesting(false);
  test::RunPendingTasks();
  ExpectContextSuspended(context);
  EXPECT_EQ(pending_resume.V8Promise()->State(), v8::Promise::kPending);
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(&GetFrame()));

  auto resumed = context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
  ContextRenderer* renderer = MakeGarbageCollected<ContextRenderer>(context);
  renderer->Init();
  renderer->Render(128, base::Milliseconds(0), {});
  ExpectContextBecomesRunningAsync(context);
  ExpectContextRunning(context);
  EXPECT_EQ(pending_resume.V8Promise()->State(), v8::Promise::kFulfilled);
  EXPECT_EQ(resumed.V8Promise()->State(), v8::Promise::kFulfilled);
}

TEST_F(AudioContextTest,
       InitialAutoplayRestrictionReleasePreservesResumePolicy) {
  GetFrame().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  GetFrame().GetPage()->SetInitialAutoplayRestrictionForTesting(true);
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  AudioContext* context =
      AudioContext::Create(GetFrame().DomWindow(),
                           AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  auto pending_resume =
      context->resumeContext(script_state, ASSERT_NO_EXCEPTION);

  GetFrame().GetPage()->SetInitialAutoplayRestrictionForTesting(false);
  auto blocked_resume =
      context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
  test::RunPendingTasks();
  ExpectContextSuspended(context);
  EXPECT_EQ(pending_resume.V8Promise()->State(), v8::Promise::kPending);
  EXPECT_EQ(blocked_resume.V8Promise()->State(), v8::Promise::kPending);
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(&GetFrame()));

  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto resumed = context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
  ContextRenderer* renderer = MakeGarbageCollected<ContextRenderer>(context);
  renderer->Init();
  renderer->Render(128, base::Milliseconds(0), {});
  ExpectContextBecomesRunningAsync(context);
  ExpectContextRunning(context);
  EXPECT_EQ(pending_resume.V8Promise()->State(), v8::Promise::kFulfilled);
  EXPECT_EQ(blocked_resume.V8Promise()->State(), v8::Promise::kFulfilled);
  EXPECT_EQ(resumed.V8Promise()->State(), v8::Promise::kFulfilled);
}

TEST_F(AudioContextTest, ChannelCountRunning) {
  // Changing the channel count on a running AudioContext should result in a
  // running context and running platform destination.
  test::ScopedMockedURLLoad scoped_mocked_url_load(
      KURL(kSecurityOrigin), test::CoreTestDataPath(kTestData));
  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view_impl =
      web_view_helper.InitializeAndLoad(kSecurityOrigin);
  LocalFrame* main_frame = web_view_impl->MainFrameImpl()->GetFrame();
  ScriptState* script_state = ToScriptStateForMainWorld(main_frame);
  ScriptState::Scope scope(script_state);
  ExecutionContext* execution_context = main_frame->DomWindow();
  SecurityContext& security_context = execution_context->GetSecurityContext();
  security_context.SetSecurityOriginForTesting(nullptr);
  security_context.SetSecurityOrigin(
      SecurityOrigin::CreateFromString(kSecurityOrigin));

  // Creating an AudioContext should result in the context running and the
  // destination playing.
  AudioContext* context = AudioContext::Create(
      execution_context, AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(context);
  ExpectContextRunning(context);

  // Changing the channel count should should result in the same running and
  // playing state.
  context->destinationNode()->setChannelCount(
      context->destinationNode()->maxChannelCount(), ASSERT_NO_EXCEPTION);
  EXPECT_EQ(context->ContextState(), V8AudioContextState::Enum::kRunning);
  EXPECT_TRUE(context->destinationNode()
                  ->GetAudioDestinationHandler()
                  .get_platform_destination_is_playing_for_testing());
}

TEST_F(AudioContextTest, ChannelCountSuspended) {
  // Changing the channel count on suspended AudioContexts should not cause the
  // destination to start.
  test::ScopedMockedURLLoad scoped_mocked_url_load(
      KURL(kSecurityOrigin), test::CoreTestDataPath(kTestData));
  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view_impl =
      web_view_helper.InitializeAndLoad(kSecurityOrigin);
  LocalFrame* main_frame = web_view_impl->MainFrameImpl()->GetFrame();
  ScriptState* script_state = ToScriptStateForMainWorld(main_frame);
  ScriptState::Scope scope(script_state);
  ExecutionContext* execution_context = main_frame->DomWindow();
  SecurityContext& security_context = execution_context->GetSecurityContext();
  security_context.SetSecurityOriginForTesting(nullptr);
  security_context.SetSecurityOrigin(
      SecurityOrigin::CreateFromString(kSecurityOrigin));

  // Creating an AudioContext should result in the context running and the
  // destination playing.
  AudioContext* context = AudioContext::Create(
      execution_context, AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(context);
  ExpectContextRunning(context);

  // Suspending the AudioContext should result in the context being suspended
  // and the destination not playing.
  context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesSuspendedAsync(context);
  ExpectContextSuspended(context);

  // Changing the channel count on a suspended context should not change the
  // suspended or playing states.
  context->destinationNode()->setChannelCount(
      context->destinationNode()->maxChannelCount(), ASSERT_NO_EXCEPTION);
  ExpectContextSuspended(context);

  // Resuming the context should make everything start playing again.
  context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
  ContextRenderer* renderer = MakeGarbageCollected<ContextRenderer>(context);
  renderer->Init();
  renderer->Render(128, base::Milliseconds(0), {});
  platform()->RunUntilIdle();
  EXPECT_EQ(context->ContextState(), V8AudioContextState::Enum::kRunning);
  EXPECT_TRUE(context->destinationNode()
                  ->GetAudioDestinationHandler()
                  .get_platform_destination_is_playing_for_testing());
}

TEST_F(AudioContextTest, SetSinkIdRunning) {
  // Calling setSinkId on a running AudioContext should result in a running
  // context and running platform destination.
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  ExecutionContext* execution_context = GetFrame().DomWindow();
  SecurityContext& security_context = execution_context->GetSecurityContext();
  security_context.SetSecurityOriginForTesting(nullptr);
  security_context.SetSecurityOrigin(
      SecurityOrigin::CreateFromString(kSecurityOrigin));

  // Creating an AudioContext should result in the context running and the
  // destination playing.
  AudioContext* context = AudioContext::Create(
      execution_context, AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  ExpectContextBecomesRunningAsync(context);
  ExpectContextRunning(context);

  // Calling setSinkId with a valid device ID should result in the same running
  // and playing state.
  context->setSinkId(
      script_state,
      MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(kFakeAudioOutput1),
      ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(context->ContextState(), V8AudioContextState::Enum::kRunning);
  EXPECT_TRUE(context->destinationNode()
                  ->GetAudioDestinationHandler()
                  .get_platform_destination_is_playing_for_testing());
}

// Consecutive setSinkId() calls on a running AudioContext must wait for the
// pending sinkchange task to restore running state.
TEST_F(AudioContextTest, SetSinkIdConsecutiveWhileRunning) {
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  AudioContext* context = CreateAudioContextWithSecurityOrigin();
  ExpectContextBecomesRunningAsync(context);
  ExpectContextRunning(context);

  // Back-to-back queued calls.
  v8::Local<v8::Promise> first =
      SetSinkIdPromise(context, script_state, kFakeAudioOutput1);
  v8::Local<v8::Promise> second =
      SetSinkIdPromise(context, script_state, kFakeAudioOutput2);
  FlushMediaDevicesDispatcherHost();
  test::RunPendingTasks();
  EXPECT_EQ(first->State(), v8::Promise::kFulfilled);
  EXPECT_EQ(second->State(), v8::Promise::kFulfilled);
  EXPECT_EQ(context->GetSinkDescriptor().SinkId(), kFakeAudioOutput2);
  ExpectContextRunning(context);

  // Calling setSinkId() from a fulfillment microtask (before the pending
  // sinkchange task restores running state).
  context
      ->setSinkId(script_state,
                  MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(
                      kFakeAudioOutput1),
                  ASSERT_NO_EXCEPTION)
      .Then(script_state, MakeGarbageCollected<ChainSetSinkId>(
                              context, String(kFakeAudioOutput2)));
  test::RunPendingTasks();
  EXPECT_EQ(context->GetSinkDescriptor().SinkId(), kFakeAudioOutput2);
  EXPECT_TRUE(context->GetSetSinkIdResolver().empty());
  ExpectContextRunning(context);
}

TEST_F(AudioContextTest, SetSinkIdSuspended) {
  // Calling setSinkId on suspended AudioContexts should not cause the
  // destination to start.
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  ExecutionContext* execution_context = GetFrame().DomWindow();
  SecurityContext& security_context = execution_context->GetSecurityContext();
  security_context.SetSecurityOriginForTesting(nullptr);
  security_context.SetSecurityOrigin(
      SecurityOrigin::CreateFromString(kSecurityOrigin));

  // Creating an AudioContext should result in the context running and the
  // destination playing.
  AudioContext* context = AudioContext::Create(
      execution_context, AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  ExpectContextBecomesRunningAsync(context);
  ExpectContextRunning(context);

  // Suspending the AudioContext should result in the context being suspended
  // and the destination not playing.
  context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  ExpectContextBecomesSuspendedAsync(context);
  ExpectContextSuspended(context);

  // Calling setSinkId with an invalid device ID on a suspended context should
  // not change the suspended or playing states.
  context->setSinkId(script_state,
                     MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(
                         kInvalidAudioOutput),
                     ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  ExpectContextSuspended(context);

  // Calling setSinkId with a valid device ID on a suspended context should not
  // change the suspended or playing states.
  context->setSinkId(
      script_state,
      MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(kFakeAudioOutput1),
      ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(context->ContextState(), V8AudioContextState::Enum::kSuspended);
  EXPECT_FALSE(context->destinationNode()
                   ->GetAudioDestinationHandler()
                   .get_platform_destination_is_playing_for_testing());

  // Resuming the context should make everything start playing again.
  context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  ContextRenderer* renderer = MakeGarbageCollected<ContextRenderer>(context);
  renderer->Init();
  renderer->Render(128, base::Milliseconds(0), {});
  platform()->RunUntilIdle();
  EXPECT_EQ(context->ContextState(), V8AudioContextState::Enum::kRunning);
  EXPECT_TRUE(context->destinationNode()
                  ->GetAudioDestinationHandler()
                  .get_platform_destination_is_playing_for_testing());
}

TEST_F(AudioContextTest, AecConstructor) {
  // Constructing AudioContexts with different sinkId values should update the
  // acoustic echo cancellation output device.
  ExecutionContext* execution_context = GetFrame().DomWindow();
  SecurityContext& security_context = execution_context->GetSecurityContext();
  security_context.SetSecurityOriginForTesting(nullptr);
  security_context.SetSecurityOrigin(
      SecurityOrigin::CreateFromString(kSecurityOrigin));

  // Creating an AudioContext with no options should not change the AEC device.
  const String initial_aec_device = GetAecDevice(execution_context);
  AudioContextOptions* options_empty = AudioContextOptions::Create();
  AudioContext::Create(execution_context, options_empty, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(GetAecDevice(execution_context), initial_aec_device);

  // Creating an AudioContext with a null sink should not change the AEC device.
  AudioContextOptions* options_null = AudioContextOptions::Create();
  options_null->setSinkId(MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(
      MakeGarbageCollected<AudioSinkOptions>()));
  AudioContext::Create(execution_context, options_null, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(GetAecDevice(execution_context), initial_aec_device);

  // A specific valid ID should change the AEC device.
  AudioContextOptions* options_a = AudioContextOptions::Create();
  options_a->setSinkId(
      MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(kFakeAudioOutput1));
  AudioContext::Create(execution_context, options_a, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(GetAecDevice(execution_context), kFakeAudioOutput1);

  // A different specific valid ID on a different AudioContext should change the
  // AEC device again.
  AudioContextOptions* options_b = AudioContextOptions::Create();
  options_b->setSinkId(
      MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(kFakeAudioOutput2));
  AudioContext::Create(execution_context, options_b, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(GetAecDevice(execution_context), kFakeAudioOutput2);

  // Creating another AudioContext with no options should not change the AEC
  // device.
  AudioContext::Create(execution_context, options_empty, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(GetAecDevice(execution_context), kFakeAudioOutput2);

  // An explicit default will set the AEC device to default.
  AudioContextOptions* options_explicit_default = AudioContextOptions::Create();
  options_explicit_default->setSinkId(
      MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(kDefaultDeviceId));
  AudioContext::Create(execution_context, options_explicit_default,
                       ASSERT_NO_EXCEPTION);
  EXPECT_EQ(GetAecDevice(execution_context), kDefaultDeviceId);
}

TEST_F(AudioContextTest, AecSetSinkIdSuspended) {
  // Calling setSinkId on suspended AudioContexts should not update the acoustic
  // echo cancellation output device until the contexts are resumed.
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  ExecutionContext* execution_context = GetFrame().DomWindow();
  SecurityContext& security_context = execution_context->GetSecurityContext();
  security_context.SetSecurityOriginForTesting(nullptr);
  security_context.SetSecurityOrigin(
      SecurityOrigin::CreateFromString(kSecurityOrigin));

  // Creating AudioContexts with no options should not change the AEC device.
  const String initial_aec_device = GetAecDevice(execution_context);
  AudioContextOptions* options_empty = AudioContextOptions::Create();
  AudioContext* context_a = AudioContext::Create(
      execution_context, options_empty, ASSERT_NO_EXCEPTION);
  context_a->suspendContext(script_state, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesSuspendedAsync(context_a);
  AudioContext* context_b = AudioContext::Create(
      execution_context, options_empty, ASSERT_NO_EXCEPTION);
  context_b->suspendContext(script_state, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesSuspendedAsync(context_b);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(GetAecDevice(execution_context), initial_aec_device);

  // Calling setSinkId with a valid device ID on a suspended context should not
  // change the AEC device.
  context_a->setSinkId(
      script_state,
      MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(kFakeAudioOutput1),
      ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(GetAecDevice(execution_context), initial_aec_device);

  // Calling setSinkId on a different suspended context with a valid device ID
  // should not change the AEC device.
  context_b->setSinkId(
      script_state,
      MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(kFakeAudioOutput2),
      ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(GetAecDevice(execution_context), initial_aec_device);

  // Resuming a suspended AudioContext changes the AEC device.
  context_b->resumeContext(script_state, ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(GetAecDevice(execution_context), kFakeAudioOutput2);

  // Resuming the other suspended AudioContext should also change the AEC
  // device.
  context_a->resumeContext(script_state, ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(GetAecDevice(execution_context), kFakeAudioOutput1);

  // Suspending the first audio context should not change the AEC reference
  // again.
  context_b->suspendContext(script_state, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesSuspendedAsync(context_b);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(GetAecDevice(execution_context), kFakeAudioOutput1);

  // Resuming the first audio context should not change the AEC reference again.
  context_b->resumeContext(script_state, ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(GetAecDevice(execution_context), kFakeAudioOutput1);
}

TEST_F(AudioContextTest, AecSetSinkIdMultiple) {
  // Calling setSinkId multiple times on the same AudioContext should update the
  // acoustic echo cancellation output device each time.
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  ExecutionContext* execution_context = GetFrame().DomWindow();
  SecurityContext& security_context = execution_context->GetSecurityContext();
  security_context.SetSecurityOriginForTesting(nullptr);
  security_context.SetSecurityOrigin(
      SecurityOrigin::CreateFromString(kSecurityOrigin));

  // Creating an AudioContext with no options should not change the AEC device.
  const String initial_aec_device = GetAecDevice(execution_context);
  AudioContextOptions* options_empty = AudioContextOptions::Create();
  AudioContext* context = AudioContext::Create(execution_context, options_empty,
                                               ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(GetAecDevice(execution_context), initial_aec_device);

  // Calling setSinkId with a valid device ID should change the AEC device.
  context->setSinkId(
      script_state,
      MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(kFakeAudioOutput1),
      ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(GetAecDevice(execution_context), kFakeAudioOutput1);

  // Calling setSinkId with an invalid device ID should not change the AEC
  // device.
  context->setSinkId(script_state,
                     MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(
                         kInvalidAudioOutput),
                     ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(GetAecDevice(execution_context), kFakeAudioOutput1);

  // Calling setSinkId with another valid device ID on the same context should
  // change the AEC device again.
  context->setSinkId(
      script_state,
      MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(kFakeAudioOutput2),
      ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(GetAecDevice(execution_context), kFakeAudioOutput2);
}

TEST_F(AudioContextTest, AecSetSinkIdAfterConstructor) {
  // Calling setSinkId after constructing an AudioContext with an explicit
  // device ID should update the acoustic echo cancellation output device each
  // time.
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  ExecutionContext* execution_context = GetFrame().DomWindow();
  SecurityContext& security_context = execution_context->GetSecurityContext();
  security_context.SetSecurityOriginForTesting(nullptr);
  security_context.SetSecurityOrigin(
      SecurityOrigin::CreateFromString(kSecurityOrigin));

  // Creating an AudioContext with a specific ID should change the AEC device.
  AudioContextOptions* options = AudioContextOptions::Create();
  options->setSinkId(
      MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(kFakeAudioOutput1));
  AudioContext* context =
      AudioContext::Create(execution_context, options, ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(GetAecDevice(execution_context), kFakeAudioOutput1);

  // Calling setSinkId with a valid device ID should change the AEC device.
  context->setSinkId(
      script_state,
      MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(kFakeAudioOutput2),
      ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  EXPECT_EQ(GetAecDevice(execution_context), kFakeAudioOutput2);
}

TEST_F(AudioContextTest, InterruptionWhileRunning) {
  // If an interruption occurs while the AudioContext is running, the context
  // should be put into the interrupted state and the platform destination
  // should stop playing.
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(audio_context);
  ExpectContextRunning(audio_context);

  audio_context->StartContextInterruption();
  ExpectContextInterrupted(audio_context);

  audio_context->EndContextInterruption();
  ExpectContextRunning(audio_context);
}

TEST_F(AudioContextTest, InterruptionWhileSuspended) {
  // If an interruption occurs while the AudioContext is suspended, the context
  // should remain in the suspended state and the platform destination should
  // not start playing.
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(audio_context);
  ExpectContextRunning(audio_context);

  audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesSuspendedAsync(audio_context);
  ExpectContextSuspended(audio_context);

  // Starting and ending an interruption while the context is "suspended" should
  // not change the user-facing state.
  audio_context->StartContextInterruption();
  ExpectContextSuspended(audio_context);

  audio_context->EndContextInterruption();
  ExpectContextSuspended(audio_context);
}

TEST_F(AudioContextTest, ResumingSuspendedContextWhileInterrupted) {
  // If an interruption occurs while the AudioContext is suspended, the context
  // should remain in the suspended state and the platform destination should
  // not start playing.
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(audio_context);
  ExpectContextRunning(audio_context);

  audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesSuspendedAsync(audio_context);
  ExpectContextSuspended(audio_context);

  audio_context->StartContextInterruption();
  ExpectContextSuspended(audio_context);

  // Resuming a "suspended" context while there is an ongoing interruption
  // should change the state to "interrupted" and no audio should be played.
  audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
  ExpectContextInterrupted(audio_context);

  // Ending the interruption should bring the context back to the running
  // state.
  audio_context->EndContextInterruption();
  ExpectContextRunning(audio_context);
}

TEST_F(AudioContextTest, SuspendingRunningContextWhileInterrupted) {
  // If an interruption happens while the AudioContext is running, the context
  // should be put in the interrupted state. If the context is then suspended,
  // the context should be put in the suspended state immediately.
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(audio_context);
  ExpectContextRunning(audio_context);

  audio_context->StartContextInterruption();
  ExpectContextInterrupted(audio_context);

  audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesSuspendedAsync(audio_context);
  ExpectContextSuspended(audio_context);

  audio_context->EndContextInterruption();
  ExpectContextSuspended(audio_context);

  audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();
  ContextRenderer* renderer =
      MakeGarbageCollected<ContextRenderer>(audio_context);
  renderer->Init();
  renderer->Render(128, base::Milliseconds(0), {});
  ExpectContextBecomesRunningAsync(audio_context);
  ExpectContextRunning(audio_context);
}

TEST_F(AudioContextTest, RenderSizeHint) {
  V8TestingScope scope;

  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* context = AudioContext::Create(GetFrame().DomWindow(), options,
                                               ASSERT_NO_EXCEPTION);
  EXPECT_EQ(context->renderQuantumSize(), 128u);

  options = AudioContextOptions::Create();
  options->setSampleRate(44100.0);
  options->setRenderSizeHint(
      MakeGarbageCollected<V8UnionAudioContextRenderSizeCategoryOrUnsignedLong>(
          0u));
  DummyExceptionStateForTesting exception_state_zero_hint;
  context = AudioContext::Create(GetFrame().DomWindow(), options,
                                 exception_state_zero_hint);
  EXPECT_TRUE(exception_state_zero_hint.HadException());
  EXPECT_EQ(exception_state_zero_hint.CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kNotSupportedError);

  options = AudioContextOptions::Create();
  options->setSampleRate(44100.0);
  options->setRenderSizeHint(
      MakeGarbageCollected<V8UnionAudioContextRenderSizeCategoryOrUnsignedLong>(
          264601u));
  DummyExceptionStateForTesting exception_state_too_large;
  context = AudioContext::Create(GetFrame().DomWindow(), options,
                                 exception_state_too_large);
  EXPECT_TRUE(exception_state_too_large.HadException());
  EXPECT_EQ(exception_state_too_large.CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kNotSupportedError);

  options = AudioContextOptions::Create();
  options->setSampleRate(44100.0);
  options->setRenderSizeHint(
      MakeGarbageCollected<V8UnionAudioContextRenderSizeCategoryOrUnsignedLong>(
          1u));
  context = AudioContext::Create(GetFrame().DomWindow(), options,
                                 ASSERT_NO_EXCEPTION);
  EXPECT_EQ(context->renderQuantumSize(), 1u);

  options = AudioContextOptions::Create();
  options->setSampleRate(44100.0);
  options->setRenderSizeHint(
      MakeGarbageCollected<V8UnionAudioContextRenderSizeCategoryOrUnsignedLong>(
          16385u));
  context = AudioContext::Create(GetFrame().DomWindow(), options,
                                 ASSERT_NO_EXCEPTION);
  EXPECT_EQ(context->renderQuantumSize(), 16385u);

  options = AudioContextOptions::Create();
  options->setSampleRate(44100.0);
  options->setRenderSizeHint(
      MakeGarbageCollected<V8UnionAudioContextRenderSizeCategoryOrUnsignedLong>(
          256u));
  context = AudioContext::Create(GetFrame().DomWindow(), options,
                                 ASSERT_NO_EXCEPTION);
  EXPECT_EQ(context->renderQuantumSize(), 256u);
}

TEST_F(AudioContextTest, RenderSizeHintWithoutSampleRate) {
  // Under this policy the constructor provisionally records an autoplay
  // failure, which a rejected context must not report.
  GetFrame().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  base::HistogramTester histogram_tester;
  const int baseline_observers = InstanceCounters::CounterValue(
      InstanceCounters::kContextLifecycleStateObserverCounter);

  // Coarse pre-validation rejects 0, uint32_t(-1), and > 6 * max_sample_rate
  // before constructing AudioContext even when sampleRate is omitted.
  for (uint32_t invalid_hint :
       {0u, std::numeric_limits<uint32_t>::max(), 4608001u}) {
    AudioContextOptions* options = AudioContextOptions::Create();
    options->setRenderSizeHint(
        MakeGarbageCollected<
            V8UnionAudioContextRenderSizeCategoryOrUnsignedLong>(invalid_hint));
    DummyExceptionStateForTesting exception_state;
    AudioContext* context =
        AudioContext::Create(GetFrame().DomWindow(), options, exception_state);
    EXPECT_EQ(context, nullptr);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kNotSupportedError);
    EXPECT_EQ(InstanceCounters::CounterValue(
                  InstanceCounters::kContextLifecycleStateObserverCounter),
              baseline_observers);
  }
  EXPECT_EQ(mock_audio_context_manager()->closed_count(), 0);

  // A hint within the coarse bound [1, 4608000] but exceeding 6 * 44100
  // (the mock hardware sample rate) fails post-construction validation,
  // uninitializes cleanly, and becomes eligible for Oilpan collection.
  {
    AudioContextOptions* options = AudioContextOptions::Create();
    options->setRenderSizeHint(
        MakeGarbageCollected<
            V8UnionAudioContextRenderSizeCategoryOrUnsignedLong>(264601u));
    DummyExceptionStateForTesting exception_state;
    AudioContext* context =
        AudioContext::Create(GetFrame().DomWindow(), options, exception_state);
    EXPECT_EQ(context, nullptr);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kNotSupportedError);
  }

  test::RunPendingTasks();
  EXPECT_EQ(mock_audio_context_manager()->closed_count(), 1);
  WebHeap::CollectAllGarbageForTesting();
  EXPECT_EQ(InstanceCounters::CounterValue(
                InstanceCounters::kContextLifecycleStateObserverCounter),
            baseline_observers);

  // Trigger another post-construction rejection without running GC before
  // TearDown so ContextDestroyed() exercises Uninitialize() idempotency.
  AudioContextOptions* options = AudioContextOptions::Create();
  options->setRenderSizeHint(
      MakeGarbageCollected<V8UnionAudioContextRenderSizeCategoryOrUnsignedLong>(
          264601u));
  DummyExceptionStateForTesting exception_state;
  EXPECT_EQ(
      AudioContext::Create(GetFrame().DomWindow(), options, exception_state),
      nullptr);
  EXPECT_TRUE(exception_state.HadException());

  // Script never observed the rejected contexts, so they must not contribute
  // autoplay metrics.
  histogram_tester.ExpectTotalCount("WebAudio.Autoplay", 0);
}

TEST_F(AudioContextTest, AllocationFailureCleansUpWithoutCrash) {
  AudioContext* valid_context =
      AudioContext::Create(GetFrame().DomWindow(),
                           AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  AudioListener* listener = valid_context->listener();
  ASSERT_NE(listener, nullptr);

  // Verify AudioListenerHandler falls back cleanly instead of hitting CHECK
  // when AudioFloatArray allocation fails.
  scoped_refptr<AudioListenerHandler> failed_listener_handler =
      AudioListenerHandler::Create(
          listener->positionX()->Handler(), listener->positionY()->Handler(),
          listener->positionZ()->Handler(), listener->forwardX()->Handler(),
          listener->forwardY()->Handler(), listener->forwardZ()->Handler(),
          listener->upX()->Handler(), listener->upY()->Handler(),
          listener->upZ()->Handler(), std::numeric_limits<unsigned>::max());
  EXPECT_TRUE(failed_listener_handler->HasAllocationFailed());
  {
    DeferredTaskHandler::GraphAutoLocker locker(
        valid_context->GetDeferredTaskHandler());
    failed_listener_handler.reset();
  }

  // Verify an AudioContext whose internal allocations fail cleans up cleanly
  // via Uninitialize() and is collected by Oilpan.
  WeakPersistent<AudioContext> weak_failed_context;
  {
    AudioContext* failed_context = MakeGarbageCollected<AudioContext>(
        *GetFrame().DomWindow(),
        WebAudioLatencyHint(WebAudioLatencyHint::kCategoryInteractive),
        /*sample_rate=*/std::nullopt,
        WebAudioSinkDescriptor(g_empty_string,
                               GetFrame().DomWindow()->GetLocalFrameToken()),
        /*update_echo_cancellation_on_first_start=*/false,
        std::numeric_limits<uint32_t>::max());
    failed_context->UpdateStateIfNeeded();
    EXPECT_TRUE(failed_context->HasAllocationFailed());
    EXPECT_DOUBLE_EQ(failed_context->baseLatency(), 0.0);
    // The destination has no platform destination. The inspector reads these
    // through BuildProtocolContext() on creation and on the state change in
    // Uninitialize() when the DevTools WebAudio panel is open.
    EXPECT_EQ(failed_context->MaxChannelCount(), 0);
    EXPECT_EQ(failed_context->CallbackBufferSize(), 0);
    EXPECT_TRUE(failed_context->PlatformBufferDuration().is_zero());
    UninitializeAudioContext(failed_context);
    EXPECT_FALSE(failed_context->HasPendingActivity());
    weak_failed_context = failed_context;
  }

  test::RunPendingTasks();
  WebHeap::CollectAllGarbageForTesting();
  EXPECT_FALSE(weak_failed_context);
}

TEST_F(AudioContextTest, RenderSizeHintWithResampler) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      ::features::kWebAudioRemoveAudioDestinationResampler);
  V8TestingScope scope;

  for (unsigned quantum : {1u, 16u, 32u, 48u, 64u}) {
    AudioContextOptions* options = AudioContextOptions::Create();
    // Pick an unusual context sample rate to force resampling regardless of
    // platform-default hardware sample rate.
    options->setSampleRate(40000.0);
    options->setRenderSizeHint(
        MakeGarbageCollected<
            V8UnionAudioContextRenderSizeCategoryOrUnsignedLong>(quantum));
    AudioContext* context = AudioContext::Create(GetFrame().DomWindow(),
                                                 options, ASSERT_NO_EXCEPTION);
    EXPECT_EQ(context->renderQuantumSize(), quantum);
  }
}

// The state of AudioContext is "suspended" immediately after construction
// and transitions to "running" asynchronously.
// https://webaudio.github.io/web-audio-api/#AudioContext-constructors
TEST_F(AudioContextTest, InitialStateSuspended) {
  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

  // State is "suspended" after construction but playback starts immediately;
  EXPECT_EQ(audio_context->ContextState(),
            V8AudioContextState::Enum::kSuspended);
  EXPECT_TRUE(audio_context->destinationNode()
                  ->GetAudioDestinationHandler()
                  .get_platform_destination_is_playing_for_testing());

  // The state transition to "running" happens asynchronously.
  ExpectContextBecomesRunningAsync(audio_context);
}

// Tests the scenario where suspend() is called immediately after construction,
// before the async transition to the "running" state has completed.
TEST_F(AudioContextTest, SuspendCancelsInitialTransition) {
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

  // State is "suspended" after construction but playback starts immediately.
  EXPECT_EQ(audio_context->ContextState(),
            V8AudioContextState::Enum::kSuspended);
  EXPECT_TRUE(audio_context->destinationNode()
                  ->GetAudioDestinationHandler()
                  .get_platform_destination_is_playing_for_testing());

  // Now suspend before the async transition to "running" completes.
  audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);

  // State should be suspended.
  ExpectContextBecomesSuspendedAsync(audio_context);

  // Platform destination should have stopped.
  EXPECT_FALSE(audio_context->destinationNode()
                   ->GetAudioDestinationHandler()
                   .get_platform_destination_is_playing_for_testing());
}

// Tests the scenario where suspend() is called after resume() but before the
// async transition to the "running" state has completed.
TEST_F(AudioContextTest, SuspendCancelsResumeTransition) {
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(audio_context);
  ExpectContextRunning(audio_context);

  // Suspend the context.
  audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesSuspendedAsync(audio_context);
  ExpectContextSuspended(audio_context);

  // Resume starts the async transition to "running".
  audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION);

  // Playback starts immediately.
  EXPECT_TRUE(audio_context->destinationNode()
                  ->GetAudioDestinationHandler()
                  .get_platform_destination_is_playing_for_testing());

  // The state transition is scheduled to happen asynchronously.
  EXPECT_EQ(audio_context->ContextState(),
            V8AudioContextState::Enum::kSuspended);

  // Now suspend again before the async transition to "running" completes.
  audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);

  // State should remain suspended.
  ExpectContextBecomesSuspendedAsync(audio_context);

  // Platform destination should have stopped.
  EXPECT_FALSE(audio_context->destinationNode()
                   ->GetAudioDestinationHandler()
                   .get_platform_destination_is_playing_for_testing());
}

// Tests that suspend() prevents the context from transitioning to "running"
// after an interruption ends.
TEST_F(AudioContextTest, SuspendWhileInterruptedStaysSuspended) {
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  AudioContextOptions* options = AudioContextOptions::Create();
  AudioContext* audio_context = AudioContext::Create(
      GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(audio_context);
  ExpectContextRunning(audio_context);

  // Suspend the context.
  audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesSuspendedAsync(audio_context);
  ExpectContextSuspended(audio_context);

  // Start an interruption while suspended.
  audio_context->StartContextInterruption();

  // The state remains suspended.
  ExpectContextSuspended(audio_context);

  // Now resume while interrupted
  audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION);

  // The state becomes "interrupted" .
  ExpectContextInterrupted(audio_context);

  // Suspend while still interrupted. State becomes "suspended".
  audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesSuspendedAsync(audio_context);
  ExpectContextSuspended(audio_context);

  // End the interruption.
  audio_context->EndContextInterruption();

  // Context stays suspended.
  ExpectContextSuspended(audio_context);
}

// Verifies that resume() is rejected when an interruption starts before the
// call or after it but before its transition to "running", and that the
// context stays interrupted, without rendering, until the interruption ends.
TEST_F(AudioContextTest, InterruptionBeforeAndAfterResume) {
  ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(true);
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  for (bool interruption_before_resume : {true, false}) {
    SCOPED_TRACE(interruption_before_resume ? "interruption before resume()"
                                            : "interruption after resume()");
    AudioContext* audio_context = AudioContext::Create(
        GetFrame().DomWindow(), AudioContextOptions::Create(),
        ASSERT_NO_EXCEPTION);
    ExpectContextBecomesRunningAsync(audio_context);
    audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
    ExpectContextBecomesSuspendedAsync(audio_context);
    ExpectContextSuspended(audio_context);

    if (interruption_before_resume) {
      audio_context->StartContextInterruption();
    }

    ScriptPromiseTester resume_tester(
        script_state,
        audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION));

    if (!interruption_before_resume) {
      audio_context->StartContextInterruption();
    }

    resume_tester.WaitUntilSettled();
    EXPECT_TRUE(resume_tester.IsRejected());
    ExpectContextInterrupted(audio_context);

    // The context becomes running when the interruption ends.
    audio_context->EndContextInterruption();
    ExpectContextRunning(audio_context);
  }
}

// Verifies that a resume() promise blocked by autoplay resolves before a later
// resume() promise whose transition runs when the context is already running.
TEST_F(AudioContextTest,
       PendingResumeResolvesBeforeLaterResumeWhenAlreadyRunning) {
  ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(true);
  GetFrame().GetSettings()->SetAutoplayPolicy(
      AutoplayPolicy::Type::kDocumentUserActivationRequired);
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  AudioContext* audio_context =
      AudioContext::Create(GetFrame().DomWindow(),
                           AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  auto* log = MakeGarbageCollected<SettlementLog>();

  // Under kDocumentUserActivationRequired, the context is not allowed to
  // start before user activation, so resume() keeps its promise pending
  // instead of queueing a transition to "running".
  auto promise_1 =
      audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(audio_context->ContextState(),
            V8AudioContextState::Enum::kSuspended);
  EXPECT_EQ(promise_1.V8Promise()->State(), v8::Promise::kPending);
  RecordWhenSettled(script_state, promise_1, audio_context, log,
                    "promise #1 - resume()");

  // An interruption while suspended doesn't change the state until resume()
  // is called. Then resume() makes the context interrupted, rejects its
  // promise, and marks the context to become running when the interruption
  // ends.
  audio_context->StartContextInterruption();
  auto promise_2 =
      audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(audio_context->ContextState(),
            V8AudioContextState::Enum::kInterrupted);
  EXPECT_EQ(promise_2.V8Promise()->State(), v8::Promise::kRejected);
  RecordWhenSettled(script_state, promise_2, audio_context, log,
                    "promise #2 - resume()");

  // User activation allows the context to start, and ending the interruption
  // makes the context running.
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  audio_context->EndContextInterruption();
  EXPECT_EQ(audio_context->ContextState(), V8AudioContextState::Enum::kRunning);
  EXPECT_EQ(promise_1.V8Promise()->State(), v8::Promise::kPending);

  auto promise_3 =
      audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(promise_3.V8Promise()->State(), v8::Promise::kPending);
  RecordWhenSettled(script_state, promise_3, audio_context, log,
                    "promise #3 - resume()");

  test::RunPendingTasks();
  ToEventLoop(script_state).PerformMicrotaskCheckpoint();

  EXPECT_THAT(log->entries,
              testing::ElementsAre("promise #2 - resume() : rejected",
                                   "promise #1 - resume() : running",
                                   "promise #3 - resume() : running"));
}

// Internal logging must not record the AudioContext async-state
// UseCounters. AudioContext::SendLogMessage() and the constructor of
// MediaStreamAudioDestinationNode get the context state for the log
// messages. To format a log message without recording the counters,
// they read it via GetStateStringForLogMessage() which uses the
// non-counting state getter (BaseAudioContext::state()) instead of
// AudioContext::state().
TEST_F(AudioContextTest, AsyncStateUseCountersLogMessage) {
  for (bool feature_enabled : {true, false}) {
    SCOPED_TRACE(testing::Message() << "feature_enabled: " << feature_enabled);

    ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(
        feature_enabled);

    AudioContextOptions* options = AudioContextOptions::Create();

    AudioContext* audio_context = AudioContext::Create(
        GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

    ClearAudioContextAsyncStateUseCounters();

    audio_context->SendLogMessage("function_name", "log_message");

    // AudioContext::SendLogMessage() must not record UseCounters.
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncStateTransitions));
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
    ClearAudioContextAsyncStateUseCounters();

    MediaStreamAudioDestinationNode::Create(*audio_context, 2,
                                            ASSERT_NO_EXCEPTION);

    // MediaStreamAudioDestinationNode::Create() must not record counters.
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncStateTransitions));
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
  }
}

// Tests that kAudioContextAsyncStateTransitions is recorded when
// an AudioContext is created and begins the initial transition to
// running, regardless of the feature.
TEST_F(AudioContextTest, AsyncStateUseCountersInitialTransitionToRunning) {
  for (bool feature_enabled : {true, false}) {
    SCOPED_TRACE(testing::Message() << "feature_enabled: " << feature_enabled);

    ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(
        feature_enabled);

    AudioContextOptions* options = AudioContextOptions::Create();

    ClearAudioContextAsyncStateUseCounters();

    AudioContext::Create(GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

    // kAudioContextAsyncStateTransitions should be recorded when an
    // AudioContext is created and allowed to start, regardless of the
    // feature.
    EXPECT_TRUE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncStateTransitions));
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
  }
}

// Tests that kAudioContextAsyncTransitionToRunningStateRead is recorded when
// AudioContext::state() is called within the window of the initial transition
// to "running".
TEST_F(AudioContextTest, AsyncStateUseCountersReadWhileInitialTransition) {
  for (bool feature_enabled : {true, false}) {
    SCOPED_TRACE(testing::Message() << "feature_enabled: " << feature_enabled);

    ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(
        feature_enabled);

    AudioContextOptions* options = AudioContextOptions::Create();

    AudioContext* audio_context = AudioContext::Create(
        GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

    ClearAudioContextAsyncStateUseCounters();

    // Get state right after the AudioContext is created. When the feature
    // is enabled, the state is "suspended" after construction but playback
    // starts immediately. When the feature is disabled the state is already
    // "running", but ScheduleInitialTransitionToRunning() still posts an
    // async task that only clears the pending flag, keeping the window open
    // so a state() read is counted here as well.
    EXPECT_EQ(audio_context->state().AsEnum(),
              feature_enabled ? V8AudioContextState::Enum::kSuspended
                              : V8AudioContextState::Enum::kRunning);

    // kAudioContextAsyncTransitionToRunningStateRead must be recorded
    // when AudioContext::state() is called within the initial transition
    // window, regardless of the feature.
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncStateTransitions));
    EXPECT_TRUE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
    ClearAudioContextAsyncStateUseCounters();

    EXPECT_TRUE(audio_context->destinationNode()
                    ->GetAudioDestinationHandler()
                    .get_platform_destination_is_playing_for_testing());

    // Wait until the state becomes "running".
    ExpectContextBecomesRunningAsync(audio_context);

    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncStateTransitions));
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
    ClearAudioContextAsyncStateUseCounters();

    // Call AudioContext::state() after the initial transition window.
    EXPECT_EQ(audio_context->state().AsEnum(),
              V8AudioContextState::Enum::kRunning);

    // kAudioContextAsyncTransitionToRunningStateRead must not be recorded
    // when AudioContext::state() is called after the initial transition
    // finished.
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncStateTransitions));
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
    EXPECT_FALSE(GetDocument().IsUseCounted(
        WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
    ClearAudioContextAsyncStateUseCounters();
  }
}

// Tests that kAudioContextAsyncTransitionToSuspendedStateRead is recorded
// when AudioContext::state() is called within the window of the state
// transition to "suspended" after the suspend() call.
TEST_F(AudioContextTest, AsyncStateUseCountersReadWhileSuspendTransition) {
  enum TestType {
    kSuspendBeforeInitialTransition,
    kSuspendAfterInitialTransition
  };
  for (bool feature_enabled : {true, false}) {
    for (TestType test_type :
         {kSuspendBeforeInitialTransition, kSuspendAfterInitialTransition}) {
      SCOPED_TRACE(testing::Message() << "feature_enabled: " << feature_enabled
                                      << ", test_type: " << test_type);

      ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(
          feature_enabled);

      ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
      ScriptState::Scope scope(script_state);
      AudioContextOptions* options = AudioContextOptions::Create();

      AudioContext* audio_context = AudioContext::Create(
          GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

      EXPECT_EQ(audio_context->ContextState(),
                feature_enabled ? V8AudioContextState::Enum::kSuspended
                                : V8AudioContextState::Enum::kRunning);

      EXPECT_TRUE(audio_context->destinationNode()
                      ->GetAudioDestinationHandler()
                      .get_platform_destination_is_playing_for_testing());

      ClearAudioContextAsyncStateUseCounters();

      switch (test_type) {
        case kSuspendBeforeInitialTransition:
          // Suspend right after the AudioContext is created.
          audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);

          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncStateTransitions));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
          ClearAudioContextAsyncStateUseCounters();

          // Get state right after the suspend call.
          EXPECT_EQ(audio_context->state().AsEnum(),
                    V8AudioContextState::Enum::kSuspended);
          break;
        case kSuspendAfterInitialTransition:
          // Wait until "running".
          ExpectContextBecomesRunningAsync(audio_context);

          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncStateTransitions));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
          ClearAudioContextAsyncStateUseCounters();

          // Get state after "running".
          EXPECT_EQ(audio_context->state().AsEnum(),
                    V8AudioContextState::Enum::kRunning);

          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncStateTransitions));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
          ClearAudioContextAsyncStateUseCounters();

          // Suspend after the "running" state.
          audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);

          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncStateTransitions));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
          ClearAudioContextAsyncStateUseCounters();

          // Get state right after the suspend call.
          EXPECT_EQ(audio_context->state().AsEnum(),
                    feature_enabled ? V8AudioContextState::Enum::kRunning
                                    : V8AudioContextState::Enum::kSuspended);
          break;
      }

      // kAudioContextAsyncTransitionToSuspendedStateRead should be recorded.
      EXPECT_FALSE(GetDocument().IsUseCounted(
          WebFeature::kAudioContextAsyncStateTransitions));
      EXPECT_FALSE(GetDocument().IsUseCounted(
          WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
      EXPECT_TRUE(GetDocument().IsUseCounted(
          WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
      ClearAudioContextAsyncStateUseCounters();

      // State should be suspended.
      ExpectContextBecomesSuspendedAsync(audio_context);

      EXPECT_FALSE(GetDocument().IsUseCounted(
          WebFeature::kAudioContextAsyncStateTransitions));
      EXPECT_FALSE(GetDocument().IsUseCounted(
          WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
      EXPECT_FALSE(GetDocument().IsUseCounted(
          WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
      ClearAudioContextAsyncStateUseCounters();

      // Get state after "suspended".
      EXPECT_EQ(audio_context->state().AsEnum(),
                V8AudioContextState::Enum::kSuspended);

      EXPECT_FALSE(GetDocument().IsUseCounted(
          WebFeature::kAudioContextAsyncStateTransitions));
      EXPECT_FALSE(GetDocument().IsUseCounted(
          WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
      EXPECT_FALSE(GetDocument().IsUseCounted(
          WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
      ClearAudioContextAsyncStateUseCounters();

      EXPECT_FALSE(audio_context->destinationNode()
                       ->GetAudioDestinationHandler()
                       .get_platform_destination_is_playing_for_testing());
    }
  }
}

// Tests that kAudioContextAsyncTransitionToSuspendedStateRead is not
// recorded when the AudioContext is closed or has an error while the
// state transition to "suspended" after the suspend() call.
TEST_F(AudioContextTest,
       AsyncStateUseCountersCloseOrErrorDuringPendingSuspend) {
  enum TestType { kCloseDuringPending, kErrorDuringPending };
  for (bool feature_enabled : {true, false}) {
    for (TestType test_type : {kCloseDuringPending, kErrorDuringPending}) {
      SCOPED_TRACE(testing::Message() << "feature_enabled: " << feature_enabled
                                      << ", test_type: " << test_type);

      ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(
          feature_enabled);

      ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
      ScriptState::Scope scope(script_state);
      AudioContextOptions* options = AudioContextOptions::Create();

      AudioContext* audio_context = AudioContext::Create(
          GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

      // Wait until "running".
      ExpectContextBecomesRunningAsync(audio_context);

      // Suspend after the "running" state.
      audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);

      EXPECT_EQ(audio_context->ContextState(),
                feature_enabled ? V8AudioContextState::Enum::kRunning
                                : V8AudioContextState::Enum::kSuspended);

      ClearAudioContextAsyncStateUseCounters();

      switch (test_type) {
        case kCloseDuringPending:
          audio_context->closeContext(script_state, ASSERT_NO_EXCEPTION);

          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncStateTransitions));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
          ClearAudioContextAsyncStateUseCounters();

          // Get state right after close() invoked.
          EXPECT_EQ(audio_context->state().AsEnum(),
                    V8AudioContextState::Enum::kClosed);

          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncStateTransitions));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
          break;
        case kErrorDuringPending:
          audio_context->invoke_onrendererror_from_platform_for_testing();

          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncStateTransitions));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
          ClearAudioContextAsyncStateUseCounters();

          EXPECT_EQ(audio_context->ContextState(),
                    feature_enabled ? V8AudioContextState::Enum::kRunning
                                    : V8AudioContextState::Enum::kSuspended);

          // Wait until "suspended".
          ExpectContextBecomesSuspendedAsync(audio_context);
          EXPECT_TRUE(audio_context->render_error_occurred_);

          // Get state after suspended.
          EXPECT_EQ(audio_context->state().AsEnum(),
                    V8AudioContextState::Enum::kSuspended);

          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncStateTransitions));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
          break;
      }
    }
  }
}

// Tests that kAudioContextAsyncTransitionToSuspendedStateRead is not
// recorded when the AudioContext::resumeContext() is called after the
// suspend() call.
TEST_F(AudioContextTest, AsyncStateUseCountersResumeAfterSuspend) {
  enum SuspendTiming {
    kSuspendBeforeInitialTransition,
    kSuspendAfterInitialTransition
  };
  enum ResumeTiming {
    kResumeBeforeSuspendTransition,
    kResumeAfterSuspendTransition,
  };
  for (bool feature_enabled : {true, false}) {
    for (SuspendTiming suspend_timing :
         {kSuspendBeforeInitialTransition, kSuspendAfterInitialTransition}) {
      for (ResumeTiming resume_timing :
           {kResumeBeforeSuspendTransition, kResumeAfterSuspendTransition}) {
        SCOPED_TRACE(testing::Message()
                     << "feature_enabled: " << feature_enabled
                     << ", suspend_timing: " << suspend_timing
                     << ", resume_timing: " << resume_timing);

        ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(
            feature_enabled);

        ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
        ScriptState::Scope scope(script_state);
        AudioContextOptions* options = AudioContextOptions::Create();

        AudioContext* audio_context = AudioContext::Create(
            GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

        if (suspend_timing == kSuspendAfterInitialTransition) {
          // Wait until "running".
          ExpectContextBecomesRunningAsync(audio_context);
        }

        audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);

        if (resume_timing == kResumeAfterSuspendTransition) {
          // Wait until "suspended".
          ExpectContextBecomesSuspendedAsync(audio_context);
        }

        ClearAudioContextAsyncStateUseCounters();

        audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION);

        // resume() itself must not record any counter.
        EXPECT_FALSE(GetDocument().IsUseCounted(
            WebFeature::kAudioContextAsyncStateTransitions));
        EXPECT_FALSE(GetDocument().IsUseCounted(
            WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
        EXPECT_FALSE(GetDocument().IsUseCounted(
            WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
        ClearAudioContextAsyncStateUseCounters();

        auto expected_state_after_resume =
            V8AudioContextState::Enum::kSuspended;
        switch (resume_timing) {
          case kResumeAfterSuspendTransition:
            EXPECT_EQ(audio_context->state().AsEnum(),
                      expected_state_after_resume);

            EXPECT_FALSE(GetDocument().IsUseCounted(
                WebFeature::kAudioContextAsyncStateTransitions));
            EXPECT_FALSE(GetDocument().IsUseCounted(
                WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
            EXPECT_FALSE(GetDocument().IsUseCounted(
                WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
            ClearAudioContextAsyncStateUseCounters();
            break;
          case kResumeBeforeSuspendTransition:
            // With the feature off, suspend() is synchronous. So by resume
            // time the state is already "suspended", not "running". With the
            // feature on, only when the context is suspended after the
            // initial transition, the status is "running".
            expected_state_after_resume =
                (feature_enabled &&
                 suspend_timing == kSuspendAfterInitialTransition)
                    ? V8AudioContextState::Enum::kRunning
                    : V8AudioContextState::Enum::kSuspended;

            EXPECT_EQ(audio_context->state().AsEnum(),
                      expected_state_after_resume);

            EXPECT_FALSE(GetDocument().IsUseCounted(
                WebFeature::kAudioContextAsyncStateTransitions));
            // Since resume() after suspend() is always async regardless of
            // the AudioContextAsyncStateTransitions flag, we don't need to
            // record the use counter here.
            EXPECT_FALSE(GetDocument().IsUseCounted(
                WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
            // Since the state is retrieved within the suspend state transition
            // window, kAudioContextAsyncTransitionToSuspendedStateRead should
            // be recorded.
            EXPECT_TRUE(GetDocument().IsUseCounted(
                WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
            ClearAudioContextAsyncStateUseCounters();
        }

        if (expected_state_after_resume ==
            V8AudioContextState::Enum::kSuspended) {
          // Resuming the context should make everything start playing again.
          ContextRenderer* renderer =
              MakeGarbageCollected<ContextRenderer>(audio_context);
          renderer->Init();
          renderer->Render(128, base::Milliseconds(0), {});

          // Rendering drives the context to "running" asynchronously.
          ExpectContextBecomesRunningAsync(audio_context);

          // Resuming must not record counters.
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncStateTransitions));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
          ClearAudioContextAsyncStateUseCounters();

          // Get state after resumed.
          EXPECT_EQ(audio_context->state().AsEnum(),
                    V8AudioContextState::Enum::kRunning);

          // Counters must not be recorded after resumed.
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncStateTransitions));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToRunningStateRead));
          EXPECT_FALSE(GetDocument().IsUseCounted(
              WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead));
          ClearAudioContextAsyncStateUseCounters();
        }
      }
    }
  }
}

// Verifies the suspend() promise settles correctly.
TEST_F(AudioContextTest, TestPromiseWhenSuspend) {
  enum SuspendTiming {
    kSuspendBeforeInitialTransition,
    kSuspendAfterInitialTransition
  };
  for (bool feature_enabled : {true, false}) {
    for (SuspendTiming suspend_timing :
         {kSuspendBeforeInitialTransition, kSuspendAfterInitialTransition}) {
      for (bool close_before_suspended : {true, false}) {
        SCOPED_TRACE(testing::Message()
                     << "feature_enabled: " << feature_enabled
                     << ", suspend_timing: " << suspend_timing
                     << ", close_before_suspended: " << close_before_suspended);
        ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(
            feature_enabled);

        ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
        ScriptState::Scope scope(script_state);
        AudioContextOptions* options = AudioContextOptions::Create();

        AudioContext* audio_context = AudioContext::Create(
            GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

        if (suspend_timing == kSuspendAfterInitialTransition) {
          // Wait until "running".
          ExpectContextBecomesRunningAsync(audio_context);
        }

        auto suspend_promise =
            audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
        ScriptPromiseTester suspend_tester(script_state, suspend_promise);

        if (close_before_suspended) {
          auto close_promise =
              audio_context->closeContext(script_state, ASSERT_NO_EXCEPTION);
          ScriptPromiseTester close_tester(script_state, close_promise);

          close_tester.WaitUntilSettled();
          EXPECT_TRUE(close_tester.IsFulfilled());

          suspend_tester.WaitUntilSettled();
          EXPECT_TRUE(feature_enabled ? suspend_tester.IsRejected()
                                      : suspend_tester.IsFulfilled());
        } else {
          // Wait until "suspended".
          ExpectContextBecomesSuspendedAsync(audio_context);

          suspend_tester.WaitUntilSettled();
          EXPECT_TRUE(suspend_tester.IsFulfilled());
        }
      }
    }
  }
}

// Verifies that RejectPendingResolvers() rejects the pending promise
// resolvers stored in BaseAudioContext.
TEST_F(AudioContextTest, RejectPendingResolvers) {
  enum SuspendTiming {
    kSuspendBeforeInitialTransition,
    kSuspendAfterInitialTransition
  };
  for (bool feature_enabled : {true, false}) {
    for (SuspendTiming suspend_timing :
         {kSuspendBeforeInitialTransition, kSuspendAfterInitialTransition}) {
      SCOPED_TRACE(testing::Message()
                   << "feature_enabled: " << feature_enabled
                   << ", suspend_timing: " << suspend_timing);
      ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(
          feature_enabled);

      ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
      ScriptState::Scope scope(script_state);
      AudioContextOptions* options = AudioContextOptions::Create();

      AudioContext* audio_context = AudioContext::Create(
          GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

      if (suspend_timing == kSuspendAfterInitialTransition) {
        // Wait until "running".
        ExpectContextBecomesRunningAsync(audio_context);
      }

      ScriptPromiseTester suspend_tester(
          script_state,
          audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION));

      // With the feature flag set, suspend() enqueues a pending resolver
      // into pending_promise_resolvers_. Otherwise the promise is resolved
      // synchronously and nothing is enqueued.
      EXPECT_EQ(audio_context->PendingPromiseResolverCountForTesting(),
                feature_enabled ? 1u : 0u);

      audio_context->RejectPendingPromiseResolversWithException(
          "Audio context is going away");

      EXPECT_EQ(audio_context->PendingPromiseResolverCountForTesting(), 0u);

      // With the feature flag set, RejectPendingResolvers() rejects the
      // enqueued pending promise resolvers. Otherwise the promise was
      // already resolved by suspend().
      suspend_tester.WaitUntilSettled();
      EXPECT_TRUE(feature_enabled ? suspend_tester.IsRejected()
                                  : suspend_tester.IsFulfilled());
    }
  }
}

// Verifies the suspend() and resume() promises settle correctly when both are
// pending.
TEST_F(AudioContextTest, TestPromiseWhenSuspendAndResume) {
  enum SuspendTiming {
    kSuspendBeforeInitialTransition,
    kSuspendAfterInitialTransition
  };
  enum ResumeTiming {
    kResumeBeforeSuspendTransition,
    kResumeAfterSuspendTransition,
  };
  for (bool feature_enabled : {true, false}) {
    for (SuspendTiming suspend_timing :
         {kSuspendBeforeInitialTransition, kSuspendAfterInitialTransition}) {
      for (ResumeTiming resume_timing :
           {kResumeBeforeSuspendTransition, kResumeAfterSuspendTransition}) {
        for (bool close_before_resumed : {true, false}) {
          SCOPED_TRACE(testing::Message()
                       << "feature_enabled: " << feature_enabled
                       << ", suspend_timing: " << suspend_timing
                       << ", resume_timing: " << resume_timing
                       << ", close_before_resumed: " << close_before_resumed);
          ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(
              feature_enabled);

          ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
          ScriptState::Scope scope(script_state);
          AudioContextOptions* options = AudioContextOptions::Create();

          AudioContext* audio_context = AudioContext::Create(
              GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

          if (suspend_timing == kSuspendAfterInitialTransition) {
            // Wait until "running".
            ExpectContextBecomesRunningAsync(audio_context);
          }

          auto suspend_promise =
              audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
          ScriptPromiseTester suspend_tester(script_state, suspend_promise);

          if (resume_timing == kResumeAfterSuspendTransition) {
            // Wait until "suspended".
            ExpectContextBecomesSuspendedAsync(audio_context);
          }

          auto resume_promise =
              audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
          ScriptPromiseTester resume_tester(script_state, resume_promise);
          // Resuming the context should make everything start playing again.
          ContextRenderer* renderer =
              MakeGarbageCollected<ContextRenderer>(audio_context);
          renderer->Init();
          renderer->Render(128, base::Milliseconds(0), {});

          if (close_before_resumed) {
            auto close_promise =
                audio_context->closeContext(script_state, ASSERT_NO_EXCEPTION);
            ScriptPromiseTester close_tester(script_state, close_promise);

            close_tester.WaitUntilSettled();
            EXPECT_TRUE(close_tester.IsFulfilled());

            suspend_tester.WaitUntilSettled();
            if (resume_timing == kResumeAfterSuspendTransition) {
              EXPECT_TRUE(suspend_tester.IsFulfilled());
            } else {
              // With the feature disabled, suspend() is synchronous, so its
              // promise is already fulfilled before close() is called.
              EXPECT_TRUE(feature_enabled ? suspend_tester.IsRejected()
                                          : suspend_tester.IsFulfilled());
            }

            // A resume() waiting for its transition is rejected by close().
            resume_tester.WaitUntilSettled();
            EXPECT_TRUE(resume_tester.IsRejected());
          } else {
            // Wait until "running".
            ExpectContextBecomesRunningAsync(audio_context);

            suspend_tester.WaitUntilSettled();
            EXPECT_TRUE(suspend_tester.IsFulfilled());

            resume_tester.WaitUntilSettled();
            EXPECT_TRUE(resume_tester.IsFulfilled());
          }
        }
      }
    }
  }
}

// Verifies that rapidly repeated suspend()/resume() calls settle their promises
// correctly. Without close(), each promise is fulfilled as its transition
// completes. A close() beforehand rejects all pending promises.
TEST_F(AudioContextTest, TestPromiseWhenRepeatingSuspendAndResume) {
  for (bool feature_enabled : {true, false}) {
    for (bool close_before_last_resumed : {true, false}) {
      SCOPED_TRACE(testing::Message() << "feature_enabled: " << feature_enabled
                                      << ", close_before_last_resumed: "
                                      << close_before_last_resumed);
      ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(
          feature_enabled);

      ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
      ScriptState::Scope scope(script_state);
      AudioContextOptions* options = AudioContextOptions::Create();

      AudioContext* audio_context = AudioContext::Create(
          GetFrame().DomWindow(), options, ASSERT_NO_EXCEPTION);

      auto suspend_1_promise =
          audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
      ScriptPromiseTester suspend_1_tester(script_state, suspend_1_promise);

      auto resume_1_promise =
          audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
      ScriptPromiseTester resume_1_tester(script_state, resume_1_promise);
      // Resuming the context should make everything start playing again.
      ContextRenderer* renderer =
          MakeGarbageCollected<ContextRenderer>(audio_context);
      renderer->Init();
      renderer->Render(128, base::Milliseconds(0), {});

      auto suspend_2_promise =
          audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
      ScriptPromiseTester suspend_2_tester(script_state, suspend_2_promise);

      auto resume_2_promise =
          audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION);
      ScriptPromiseTester resume_2_tester(script_state, resume_2_promise);
      // Resuming the context should make everything start playing again.
      renderer = MakeGarbageCollected<ContextRenderer>(audio_context);
      renderer->Init();
      renderer->Render(128, base::Milliseconds(0), {});

      if (close_before_last_resumed) {
        auto close_promise =
            audio_context->closeContext(script_state, ASSERT_NO_EXCEPTION);
        ScriptPromiseTester close_tester(script_state, close_promise);

        close_tester.WaitUntilSettled();
        EXPECT_TRUE(close_tester.IsFulfilled());

        // With the feature disabled, suspend() is synchronous, so its promise
        // is already fulfilled before close() is called. Resume promises are
        // always rejected by close() since resume() is always async.
        suspend_1_tester.WaitUntilSettled();
        EXPECT_TRUE(feature_enabled ? suspend_1_tester.IsRejected()
                                    : suspend_1_tester.IsFulfilled());
        resume_1_tester.WaitUntilSettled();
        EXPECT_TRUE(resume_1_tester.IsRejected());
        suspend_2_tester.WaitUntilSettled();
        EXPECT_TRUE(feature_enabled ? suspend_2_tester.IsRejected()
                                    : suspend_2_tester.IsFulfilled());
        resume_2_tester.WaitUntilSettled();
        EXPECT_TRUE(resume_2_tester.IsRejected());
      } else {
        // Wait until "running".
        ExpectContextBecomesRunningAsync(audio_context);

        suspend_1_tester.WaitUntilSettled();
        EXPECT_TRUE(suspend_1_tester.IsFulfilled());
        resume_1_tester.WaitUntilSettled();
        EXPECT_TRUE(resume_1_tester.IsFulfilled());
        suspend_2_tester.WaitUntilSettled();
        EXPECT_TRUE(suspend_2_tester.IsFulfilled());
        resume_2_tester.WaitUntilSettled();
        EXPECT_TRUE(resume_2_tester.IsFulfilled());
      }
    }
  }
}

// Verifies that each suspend() transition task resolves only its own promise.
TEST_F(AudioContextTest, TestSuspendTransitionResolvesOnlyItsOwnPromise) {
  ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(true);
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  AudioContext* audio_context =
      AudioContext::Create(GetFrame().DomWindow(),
                           AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(audio_context);

  ScriptPromiseTester suspend_1_tester(
      script_state,
      audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION));
  // Quits after the first transition task and before the second one.
  base::RunLoop run_loop;
  GetFrame()
      .DomWindow()
      ->GetTaskRunner(TaskType::kMediaElementEvent)
      ->PostTask(FROM_HERE, run_loop.QuitClosure());
  ScriptPromiseTester suspend_2_tester(
      script_state,
      audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION));

  run_loop.Run();
  ToEventLoop(script_state).PerformMicrotaskCheckpoint();
  EXPECT_TRUE(suspend_1_tester.IsFulfilled());
  EXPECT_FALSE(suspend_2_tester.IsFulfilled());
  EXPECT_FALSE(suspend_2_tester.IsRejected());

  suspend_2_tester.WaitUntilSettled();
  EXPECT_TRUE(suspend_2_tester.IsFulfilled());
}

// Verifies that promises of suspend(), resume() and close() settle in the
// order of the calls, for each initial state and with or without idle time
// between the calls, and verifies the number of statechange events and the
// state at the last one.
TEST_F(AudioContextTest, SuspendResumeClosePromisesSettleInCallOrder) {
  ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(true);

  for (bool idle_between_calls : {false, true}) {
    SCOPED_TRACE(testing::Message()
                 << "idle_between_calls: " << idle_between_calls);
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"suspend", "resume"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - suspend() : suspended",
                    "promise #2 - resume() : running",
                    "onstatechange - count : 2, last state : running",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"suspend", "resume", "suspend"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - suspend() : suspended",
                    "promise #2 - resume() : running",
                    "promise #3 - suspend() : suspended",
                    "onstatechange - count : 3, last state : suspended",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"suspend", "resume", "suspend", "resume"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - suspend() : suspended",
                    "promise #2 - resume() : running",
                    "promise #3 - suspend() : suspended",
                    "promise #4 - resume() : running",
                    "onstatechange - count : 4, last state : running",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"resume", "suspend"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - resume() : running",
                    "promise #2 - suspend() : suspended",
                    "onstatechange - count : 2, last state : suspended",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"resume", "suspend", "resume"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - resume() : running",
                    "promise #2 - suspend() : suspended",
                    "promise #3 - resume() : running",
                    "onstatechange - count : 3, last state : running",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"resume", "suspend", "resume", "suspend"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - resume() : running",
                    "promise #2 - suspend() : suspended",
                    "promise #3 - resume() : running",
                    "promise #4 - suspend() : suspended",
                    "onstatechange - count : 4, last state : suspended",
                }));

    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"suspend", "suspend"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - suspend() : suspended",
                    "promise #2 - suspend() : suspended",
                    "onstatechange - count : 1, last state : suspended",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"resume", "resume"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - resume() : running",
                    "promise #2 - resume() : running",
                    "onstatechange - count : 1, last state : running",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"suspend", "suspend", "resume", "resume"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - suspend() : suspended",
                    "promise #2 - suspend() : suspended",
                    "promise #3 - resume() : running",
                    "promise #4 - resume() : running",
                    "onstatechange - count : 2, last state : running",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"resume", "resume", "suspend", "suspend"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - resume() : running",
                    "promise #2 - resume() : running",
                    "promise #3 - suspend() : suspended",
                    "promise #4 - suspend() : suspended",
                    "onstatechange - count : 2, last state : suspended",
                }));

    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"suspend"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - suspend() : suspended",
                    "onstatechange - count : 0, last state : ",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"suspend", "resume"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - suspend() : suspended",
                    "promise #2 - resume() : running",
                    "onstatechange - count : 1, last state : running",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"suspend", "resume", "suspend"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - suspend() : suspended",
                    "promise #2 - resume() : running",
                    "promise #3 - suspend() : suspended",
                    "onstatechange - count : 2, last state : suspended",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"suspend", "suspend", "resume"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - suspend() : suspended",
                    "promise #2 - suspend() : suspended",
                    "promise #3 - resume() : running",
                    "onstatechange - count : 1, last state : running",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"resume"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - resume() : running",
                    "onstatechange - count : 0, last state : ",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"resume", "suspend"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - resume() : running",
                    "promise #2 - suspend() : suspended",
                    "onstatechange - count : 1, last state : suspended",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"resume", "suspend", "resume"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - resume() : running",
                    "promise #2 - suspend() : suspended",
                    "promise #3 - resume() : running",
                    "onstatechange - count : 2, last state : running",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"resume", "resume", "suspend"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    "promise #1 - resume() : running",
                    "promise #2 - resume() : running",
                    "promise #3 - suspend() : suspended",
                    "onstatechange - count : 1, last state : suspended",
                }));

    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"suspend", "close"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    idle_between_calls ? "promise #1 - suspend() : suspended"
                                       : "promise #1 - suspend() : rejected",
                    "promise #2 - close() : closed",
                    idle_between_calls
                        ? "onstatechange - count : 2, last state : closed"
                        : "onstatechange - count : 1, last state : closed",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"suspend", "resume", "close"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    idle_between_calls ? "promise #1 - suspend() : suspended"
                                       : "promise #1 - suspend() : rejected",
                    idle_between_calls ? "promise #2 - resume() : running"
                                       : "promise #2 - resume() : rejected",
                    "promise #3 - close() : closed",
                    idle_between_calls
                        ? "onstatechange - count : 3, last state : closed"
                        : "onstatechange - count : 1, last state : closed",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"suspend", "resume", "suspend", "close"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    idle_between_calls ? "promise #1 - suspend() : suspended"
                                       : "promise #1 - suspend() : rejected",
                    idle_between_calls ? "promise #2 - resume() : running"
                                       : "promise #2 - resume() : rejected",
                    idle_between_calls ? "promise #3 - suspend() : suspended"
                                       : "promise #3 - suspend() : rejected",
                    "promise #4 - close() : closed",
                    idle_between_calls
                        ? "onstatechange - count : 4, last state : closed"
                        : "onstatechange - count : 1, last state : closed",
                }));
    EXPECT_THAT(
        RecordCallSettlements({
            /*initial_state=*/"running",
            /*calls=*/{"suspend", "resume", "suspend", "resume", "close"},
            idle_between_calls,
        }),
        testing::ElementsAreArray({
            idle_between_calls ? "promise #1 - suspend() : suspended"
                               : "promise #1 - suspend() : rejected",
            idle_between_calls ? "promise #2 - resume() : running"
                               : "promise #2 - resume() : rejected",
            idle_between_calls ? "promise #3 - suspend() : suspended"
                               : "promise #3 - suspend() : rejected",
            idle_between_calls ? "promise #4 - resume() : running"
                               : "promise #4 - resume() : rejected",
            "promise #5 - close() : closed",
            idle_between_calls
                ? "onstatechange - count : 5, last state : closed"
                : "onstatechange - count : 1, last state : closed",
        }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"resume", "close"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    idle_between_calls ? "promise #1 - resume() : running"
                                       : "promise #1 - resume() : rejected",
                    "promise #2 - close() : closed",
                    idle_between_calls
                        ? "onstatechange - count : 2, last state : closed"
                        : "onstatechange - count : 1, last state : closed",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"resume", "suspend", "close"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    idle_between_calls ? "promise #1 - resume() : running"
                                       : "promise #1 - resume() : rejected",
                    idle_between_calls ? "promise #2 - suspend() : suspended"
                                       : "promise #2 - suspend() : rejected",
                    "promise #3 - close() : closed",
                    idle_between_calls
                        ? "onstatechange - count : 3, last state : closed"
                        : "onstatechange - count : 1, last state : closed",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"resume", "suspend", "resume", "close"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    idle_between_calls ? "promise #1 - resume() : running"
                                       : "promise #1 - resume() : rejected",
                    idle_between_calls ? "promise #2 - suspend() : suspended"
                                       : "promise #2 - suspend() : rejected",
                    idle_between_calls ? "promise #3 - resume() : running"
                                       : "promise #3 - resume() : rejected",
                    "promise #4 - close() : closed",
                    idle_between_calls
                        ? "onstatechange - count : 4, last state : closed"
                        : "onstatechange - count : 1, last state : closed",
                }));
    EXPECT_THAT(
        RecordCallSettlements({
            /*initial_state=*/"suspended",
            /*calls=*/{"resume", "suspend", "resume", "suspend", "close"},
            idle_between_calls,
        }),
        testing::ElementsAreArray({
            idle_between_calls ? "promise #1 - resume() : running"
                               : "promise #1 - resume() : rejected",
            idle_between_calls ? "promise #2 - suspend() : suspended"
                               : "promise #2 - suspend() : rejected",
            idle_between_calls ? "promise #3 - resume() : running"
                               : "promise #3 - resume() : rejected",
            idle_between_calls ? "promise #4 - suspend() : suspended"
                               : "promise #4 - suspend() : rejected",
            "promise #5 - close() : closed",
            idle_between_calls
                ? "onstatechange - count : 5, last state : closed"
                : "onstatechange - count : 1, last state : closed",
        }));

    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"suspend", "close"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    idle_between_calls ? "promise #1 - suspend() : suspended"
                                       : "promise #1 - suspend() : rejected",
                    "promise #2 - close() : closed",
                    "onstatechange - count : 1, last state : closed",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"suspend", "resume", "close"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    idle_between_calls ? "promise #1 - suspend() : suspended"
                                       : "promise #1 - suspend() : rejected",
                    idle_between_calls ? "promise #2 - resume() : running"
                                       : "promise #2 - resume() : rejected",
                    "promise #3 - close() : closed",
                    idle_between_calls
                        ? "onstatechange - count : 2, last state : closed"
                        : "onstatechange - count : 1, last state : closed",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"suspend", "resume", "suspend", "close"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    idle_between_calls ? "promise #1 - suspend() : suspended"
                                       : "promise #1 - suspend() : rejected",
                    idle_between_calls ? "promise #2 - resume() : running"
                                       : "promise #2 - resume() : rejected",
                    idle_between_calls ? "promise #3 - suspend() : suspended"
                                       : "promise #3 - suspend() : rejected",
                    "promise #4 - close() : closed",
                    idle_between_calls
                        ? "onstatechange - count : 3, last state : closed"
                        : "onstatechange - count : 1, last state : closed",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"suspended",
                    /*calls=*/{"suspend", "suspend", "resume", "close"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    idle_between_calls ? "promise #1 - suspend() : suspended"
                                       : "promise #1 - suspend() : rejected",
                    idle_between_calls ? "promise #2 - suspend() : suspended"
                                       : "promise #2 - suspend() : rejected",
                    idle_between_calls ? "promise #3 - resume() : running"
                                       : "promise #3 - resume() : rejected",
                    "promise #4 - close() : closed",
                    idle_between_calls
                        ? "onstatechange - count : 2, last state : closed"
                        : "onstatechange - count : 1, last state : closed",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"resume", "close"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    idle_between_calls ? "promise #1 - resume() : running"
                                       : "promise #1 - resume() : rejected",
                    "promise #2 - close() : closed",
                    "onstatechange - count : 1, last state : closed",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"resume", "suspend", "close"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    idle_between_calls ? "promise #1 - resume() : running"
                                       : "promise #1 - resume() : rejected",
                    idle_between_calls ? "promise #2 - suspend() : suspended"
                                       : "promise #2 - suspend() : rejected",
                    "promise #3 - close() : closed",
                    idle_between_calls
                        ? "onstatechange - count : 2, last state : closed"
                        : "onstatechange - count : 1, last state : closed",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"resume", "suspend", "resume", "close"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    idle_between_calls ? "promise #1 - resume() : running"
                                       : "promise #1 - resume() : rejected",
                    idle_between_calls ? "promise #2 - suspend() : suspended"
                                       : "promise #2 - suspend() : rejected",
                    idle_between_calls ? "promise #3 - resume() : running"
                                       : "promise #3 - resume() : rejected",
                    "promise #4 - close() : closed",
                    idle_between_calls
                        ? "onstatechange - count : 3, last state : closed"
                        : "onstatechange - count : 1, last state : closed",
                }));
    EXPECT_THAT(RecordCallSettlements({
                    /*initial_state=*/"running",
                    /*calls=*/{"resume", "resume", "suspend", "close"},
                    idle_between_calls,
                }),
                testing::ElementsAreArray({
                    idle_between_calls ? "promise #1 - resume() : running"
                                       : "promise #1 - resume() : rejected",
                    idle_between_calls ? "promise #2 - resume() : running"
                                       : "promise #2 - resume() : rejected",
                    idle_between_calls ? "promise #3 - suspend() : suspended"
                                       : "promise #3 - suspend() : rejected",
                    "promise #4 - close() : closed",
                    idle_between_calls
                        ? "onstatechange - count : 2, last state : closed"
                        : "onstatechange - count : 1, last state : closed",
                }));
  }
}

// Verifies that a resume() deferred while the frame visibility is unknown is
// tracked as a pending promise resolver once the visibility becomes known, so
// that RejectPendingPromiseResolversWithException() rejects it.
TEST_F(AudioContextTest, DeferredResumeRegistersPendingPromiseResolver) {
  ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(true);
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  ExecutionContext* execution_context = GetFrame().DomWindow();
  ASSERT_NO_FATAL_FAILURE(DisableMediaPlaybackWhileNotVisible());

  AudioContext* audio_context = AudioContext::Create(
      execution_context, AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(audio_context);

  ScriptPromiseTester suspend_tester(
      script_state,
      audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION));
  suspend_tester.WaitUntilSettled();
  EXPECT_TRUE(suspend_tester.IsFulfilled());
  ExpectContextSuspended(audio_context);
  EXPECT_EQ(audio_context->PendingPromiseResolverCountForTesting(), 0u);

  // The frame visibility is unknown, so resume() is deferred.
  ScriptPromiseTester resume_tester(
      script_state,
      audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION));
  EXPECT_EQ(audio_context->PendingPromiseResolverCountForTesting(), 0u);

  // Once the frame becomes visible, the deferred resume() starts the
  // transition to "running" and its resolver becomes a pending one.
  GetFrame().OnFrameVisibilityChangedForMediaPlayback(/*is_hidden=*/false);
  EXPECT_EQ(audio_context->PendingPromiseResolverCountForTesting(), 1u);

  audio_context->RejectPendingPromiseResolversWithException(
      "Audio context is going away");
  EXPECT_EQ(audio_context->PendingPromiseResolverCountForTesting(), 0u);

  resume_tester.WaitUntilSettled();
  EXPECT_TRUE(resume_tester.IsRejected());
}

// Verifies that a resume() deferred while the frame visibility is unknown
// settles after an earlier suspend(), and the context ends up "running".
TEST_F(AudioContextTest, DeferredResumeSettlesAfterEarlierSuspend) {
  ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(true);
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  ExecutionContext* execution_context = GetFrame().DomWindow();
  ASSERT_NO_FATAL_FAILURE(DisableMediaPlaybackWhileNotVisible());

  AudioContext* audio_context = AudioContext::Create(
      execution_context, AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(audio_context);

  auto* log = MakeGarbageCollected<SettlementLog>();
  RecordWhenSettled(
      script_state,
      audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION),
      audio_context, log, "promise #1 - suspend()");
  // The frame visibility is unknown, so resume() is deferred.
  RecordWhenSettled(
      script_state,
      audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION),
      audio_context, log, "promise #2 - resume()");

  // The deferred resume() queues its transition to "running" after the
  // transition to "suspended" queued by suspend().
  GetFrame().OnFrameVisibilityChangedForMediaPlayback(/*is_hidden=*/false);

  test::RunPendingTasks();
  ToEventLoop(script_state).PerformMicrotaskCheckpoint();

  EXPECT_THAT(log->entries,
              testing::ElementsAre("promise #1 - suspend() : suspended",
                                   "promise #2 - resume() : running"));
  ExpectContextRunning(audio_context);
  EXPECT_EQ(audio_context->PendingPromiseResolverCountForTesting(), 0u);
}

// Verifies that a resume() deferred while the frame visibility is unknown
// settles before a suspend() called after the visibility becomes known, and
// the context ends up "suspended".
TEST_F(AudioContextTest, DeferredResumeSettlesBeforeLaterSuspend) {
  ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(true);
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  ExecutionContext* execution_context = GetFrame().DomWindow();
  ASSERT_NO_FATAL_FAILURE(DisableMediaPlaybackWhileNotVisible());

  AudioContext* audio_context = AudioContext::Create(
      execution_context, AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(audio_context);

  audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION);
  ExpectContextBecomesSuspendedAsync(audio_context);
  auto* log = MakeGarbageCollected<SettlementLog>();

  // The frame visibility is unknown, so resume() is deferred.
  RecordWhenSettled(
      script_state,
      audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION),
      audio_context, log, "promise #1 - resume()");

  // The deferred resume() queues its transition to "running" before the
  // transition to "suspended" queued by the following suspend().
  GetFrame().OnFrameVisibilityChangedForMediaPlayback(/*is_hidden=*/false);
  RecordWhenSettled(
      script_state,
      audio_context->suspendContext(script_state, ASSERT_NO_EXCEPTION),
      audio_context, log, "promise #2 - suspend()");

  test::RunPendingTasks();
  ToEventLoop(script_state).PerformMicrotaskCheckpoint();

  EXPECT_THAT(log->entries,
              testing::ElementsAre("promise #1 - resume() : running",
                                   "promise #2 - suspend() : suspended"));
  ExpectContextSuspended(audio_context);
  EXPECT_EQ(audio_context->PendingPromiseResolverCountForTesting(), 0u);
}

// Deferred resume() promises are rejected when the frame becomes hidden.
TEST_F(AudioContextTest, DeferredResumeRejectedWhenFrameHidden) {
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  RejectDeferredResume(
      [&](AudioContext* context) {
        GetFrame().OnFrameVisibilityChangedForMediaPlayback(/*is_hidden=*/true);
        EXPECT_EQ(context->ContextState(), V8AudioContextState::Enum::kClosed);
      },
      [&](AudioContext* context) {
        context->closeContext(script_state, ASSERT_NO_EXCEPTION);
      });
}

// close() rejects deferred resume() promises and reports the closure once.
TEST_F(AudioContextTest, CloseRejectsDeferredResume) {
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  RejectDeferredResume(
      [&](AudioContext* context) {
        context->closeContext(script_state, ASSERT_NO_EXCEPTION);
      },
      [](AudioContext* context) { context->ContextDestroyed(); });
  test::RunPendingTasks();
  EXPECT_EQ(mock_audio_context_manager()->closed_count(), 1);
}

TEST_F(AudioContextTest, SetSinkIdPermissionsPolicy) {
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  ExecutionContext* execution_context = GetFrame().DomWindow();
  SecurityContext& security_context = execution_context->GetSecurityContext();
  security_context.SetSecurityOriginForTesting(nullptr);
  security_context.SetSecurityOrigin(
      SecurityOrigin::CreateFromString(kSecurityOrigin));

  // 'speaker-selection' should be enabled by default for self without needing
  // experimental runtime flags.
  EXPECT_TRUE(execution_context->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSpeakerSelection));

  AudioContext* context = AudioContext::Create(
      execution_context, AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  FlushMediaDevicesDispatcherHost();

  // With policy enabled, setSinkId to default device should not be rejected
  // with NotAllowedError.
  {
    auto promise = context->setSinkId(
        script_state,
        MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(""),
        ASSERT_NO_EXCEPTION);
    ScriptPromiseTester tester(script_state, promise);
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsFulfilled());
  }

  // When policy explicitly disables speaker-selection, setSinkId should
  // reject with NotAllowedError.
  {
    network::ParsedPermissionsPolicy policy;
    policy.emplace_back(
        network::mojom::PermissionsPolicyFeature::kSpeakerSelection,
        /*allowed_origins=*/
        std::vector<network::OriginWithPossibleWildcards>(),
        /*self_if_matches=*/std::nullopt,
        /*matches_all_origins=*/false,
        /*matches_opaque_src=*/false);
    security_context.SetPermissionsPolicy(
        network::PermissionsPolicy::CreateFromParsedPolicy(
            policy, security_context.GetSecurityOrigin()->ToUrlOrigin()));
    EXPECT_FALSE(execution_context->IsFeatureEnabled(
        network::mojom::PermissionsPolicyFeature::kSpeakerSelection));

    auto promise = context->setSinkId(
        script_state,
        MakeGarbageCollected<V8UnionAudioSinkOptionsOrString>(""),
        ASSERT_NO_EXCEPTION);
    ScriptPromiseTester tester(script_state, promise);
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsRejected());
    auto* dom_exception = V8DOMException::ToWrappable(
        script_state->GetIsolate(), tester.Value().V8Value());
    ASSERT_TRUE(dom_exception);
    EXPECT_EQ(dom_exception->name(), "NotAllowedError");
  }
}

// An invalid setSinkId() request rejects while another request is queued.
TEST_F(AudioContextTest, InvalidSetSinkIdRejectsWithQueuedRequest) {
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  AudioContext* context = CreateAudioContextWithSecurityOrigin();

  // Queue an invalid sink followed by a valid sink while device enumeration is
  // pending, so flushing triggers rejection of `first` with `second` queued.
  v8::Local<v8::Promise> first =
      SetSinkIdPromise(context, script_state, kInvalidAudioOutput);
  v8::Local<v8::Promise> second =
      SetSinkIdPromise(context, script_state, kFakeAudioOutput2);
  ASSERT_EQ(first->State(), v8::Promise::kPending);
  ASSERT_EQ(second->State(), v8::Promise::kPending);

  bool did_call_on_reject = false;
  {
    ScopedPromiseRejectCallback scoped(
        script_state->GetIsolate(), base::BindLambdaForTesting([&] {
          EXPECT_EQ(second->State(), v8::Promise::kPending);
          did_call_on_reject = true;
          context->closeContext(script_state, ASSERT_NO_EXCEPTION);
        }));
    FlushMediaDevicesDispatcherHost();
  }
  test::RunPendingTasks();
  EXPECT_TRUE(did_call_on_reject);
  EXPECT_EQ(first->State(), v8::Promise::kRejected);
  EXPECT_EQ(second->State(), v8::Promise::kRejected);
  EXPECT_EQ(context->ContextState(), V8AudioContextState::Enum::kClosed);
  EXPECT_TRUE(context->GetSetSinkIdResolver().empty());
}

// close() rejects pending setSinkId() promises and reports the closure once.
TEST_F(AudioContextTest, CloseRejectsPendingSetSinkId) {
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  AudioContext* context = CreateAudioContextWithSecurityOrigin();

  v8::Local<v8::Promise> first =
      SetSinkIdPromise(context, script_state, kFakeAudioOutput1);
  v8::Local<v8::Promise> second =
      SetSinkIdPromise(context, script_state, kFakeAudioOutput2);
  ASSERT_EQ(first->State(), v8::Promise::kPending);
  ASSERT_EQ(second->State(), v8::Promise::kPending);

  bool did_call_on_reject = false;
  {
    ScopedPromiseRejectCallback scoped(
        script_state->GetIsolate(), base::BindLambdaForTesting([&] {
          EXPECT_EQ(second->State(), v8::Promise::kPending);
          EXPECT_TRUE(context->GetSetSinkIdResolver().empty());
          did_call_on_reject = true;
          context->ContextDestroyed();
        }));
    context->closeContext(script_state, ASSERT_NO_EXCEPTION);
  }
  test::RunPendingTasks();
  EXPECT_TRUE(did_call_on_reject);
  EXPECT_EQ(first->State(), v8::Promise::kRejected);
  EXPECT_EQ(second->State(), v8::Promise::kRejected);
  EXPECT_TRUE(context->GetSetSinkIdResolver().empty());
  EXPECT_EQ(mock_audio_context_manager()->closed_count(), 1);
}

// close() rejects pending suspend() and deferred resume() promises.
TEST_F(AudioContextTest, CloseRejectsSuspendAndDeferredResume) {
  ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(true);
  ASSERT_NO_FATAL_FAILURE(DisableMediaPlaybackWhileNotVisible());
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);
  auto* context =
      AudioContext::Create(GetFrame().DomWindow(),
                           AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  ExpectContextBecomesRunningAsync(context);

  v8::Local<v8::Promise> suspend_promise =
      context->suspendContext(script_state, ASSERT_NO_EXCEPTION).V8Promise();
  v8::Local<v8::Promise> deferred_resume_promise =
      context->resumeContext(script_state, ASSERT_NO_EXCEPTION).V8Promise();
  ASSERT_EQ(suspend_promise->State(), v8::Promise::kPending);
  ASSERT_EQ(deferred_resume_promise->State(), v8::Promise::kPending);

  bool did_call_on_reject = false;
  {
    ScopedPromiseRejectCallback scoped(
        script_state->GetIsolate(), base::BindLambdaForTesting([&] {
          did_call_on_reject = true;
          GetFrame().OnFrameVisibilityChangedForMediaPlayback(
              /*is_hidden=*/false);
        }));
    context->closeContext(script_state, ASSERT_NO_EXCEPTION);
  }
  test::RunPendingTasks();
  EXPECT_TRUE(did_call_on_reject);
  EXPECT_EQ(suspend_promise->State(), v8::Promise::kRejected);
  EXPECT_EQ(deferred_resume_promise->State(), v8::Promise::kRejected);
  EXPECT_EQ(context->PendingPromiseResolverCountForTesting(), 0u);
}

TEST_F(AudioContextTest, AudioContextGCWhilePendingPromise) {
  ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(true);
  V8TestingScope scope;
  {
    AudioContext* audio_context = AudioContext::Create(
        GetFrame().DomWindow(), AudioContextOptions::Create(),
        ASSERT_NO_EXCEPTION);

    // Create a pending promise in AudioContext (pending_promise_resolvers_).
    audio_context->suspendContext(scope.GetScriptState(), ASSERT_NO_EXCEPTION);
    EXPECT_EQ(audio_context->PendingPromiseResolverCountForTesting(), 1u);
  }
  // Trigger GC. BaseAudioContextTest tests the actual collection and Dispose()
  // path since AudioContext::HasPendingActivity() keeps AudioContext alive
  // while unclosed.
  ThreadState::Current()->CollectAllGarbageForTesting();
}

// Verifies resuming while hidden stops rendering and clears audibility state.
TEST_F(AudioContextTest, ResumeWhileHiddenStopsRenderingAndClearsAudibility) {
  ScopedAudioContextAsyncStateTransitionsForTest scoped_feature(true);
  ASSERT_NO_FATAL_FAILURE(DisableMediaPlaybackWhileNotVisible());
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  AudioContext* audio_context =
      AudioContext::Create(GetFrame().DomWindow(),
                           AudioContextOptions::Create(), ASSERT_NO_EXCEPTION);
  ASSERT_EQ(audio_context->ContextState(),
            V8AudioContextState::Enum::kSuspended);
  ASSERT_TRUE(audio_context->destinationNode()
                  ->GetAudioDestinationHandler()
                  .get_platform_destination_is_playing_for_testing());
  ASSERT_TRUE(audio_context->IsPullingAudioGraph());

  FakeAudioThread audio_thread;
  scoped_refptr<AudioBus> audible_bus = AudioBus::Create(1, 128);
  audible_bus->Channel(0)->MutableSpan()[0] = 1.0f;
  auto feed_audible = [&]() {
    audio_thread.RunOnAudioThreadWithContext(
        audio_context,
        CrossThreadBindOnce(&AudioContext::HandleAudibility,
                            WrapCrossThreadPersistent(audio_context),
                            CrossThreadUnretained(audible_bus.get())));
  };
  feed_audible();

  audio_context->OnFrameHidden();
  ScriptPromiseTester resume_tester(
      script_state,
      audio_context->resumeContext(script_state, ASSERT_NO_EXCEPTION));
  resume_tester.WaitUntilSettled();

  EXPECT_TRUE(resume_tester.IsRejected());
  EXPECT_EQ(mock_audio_context_manager()->started_count(), 0);
  ExpectContextInterrupted(audio_context);
  EXPECT_FALSE(audio_context->IsPullingAudioGraph());

  audio_context->OnFrameShown();
  ExpectContextRunning(audio_context);

  feed_audible();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return mock_audio_context_manager()->started_count() == 1; }));
}

}  // namespace blink

// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/mediastream/user_media_client.h"

#include <stddef.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/singleton.h"
#include "base/rand_util.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "media/audio/audio_device_description.h"
#include "media/base/audio_capturer_source.h"
#include "media/base/audio_parameters.h"
#include "media/base/media_switches.h"
#include "media/capture/mojom/video_capture_types.mojom-blink.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/mediastream/media_device_id.h"
#include "third_party/blink/public/common/mediastream/media_devices.h"
#include "third_party/blink/public/mojom/media/capture_handle_config.mojom-blink.h"
#include "third_party/blink/public/mojom/mediastream/media_devices.mojom-blink.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom-blink.h"
#include "third_party/blink/public/platform/modules/mediastream/web_media_stream_source.h"
#include "third_party/blink/public/platform/modules/mediastream/web_media_stream_track.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/modules/mediastream/web_media_stream_device_observer.h"
#include "third_party/blink/public/web/web_heap.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_boolean_string.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_media_stream_track_state.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_media_track_capabilities.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_media_track_settings.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/modules/mediastream/media_constraints.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_audio_processing_layout.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_constraints_util.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_constraints_util_video_content.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_track_impl.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_video_track.h"
#include "third_party/blink/renderer/modules/mediastream/mock_constraint_factory.h"
#include "third_party/blink/renderer/modules/mediastream/mock_media_stream_video_source.h"
#include "third_party/blink/renderer/modules/mediastream/mock_mojo_media_stream_dispatcher_host.h"
#include "third_party/blink/renderer/modules/mediastream/processed_local_audio_source.h"
#include "third_party/blink/renderer/modules/mediastream/user_media_request.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_processor_options.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_source.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_track.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_component.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_descriptor.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_track_platform.h"
#include "third_party/blink/renderer/platform/testing/io_task_runner_testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/shared_buffer.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "ui/display/screen_info.h"

using media::mojom::SubCaptureTargetType;
using ::testing::_;
using ::testing::Mock;

namespace blink {

namespace {
enum class SourceCreationStatus { kOk, kFailed, kFailedSystemPermissionError };

class FakeAudioCapturerSource : public media::AudioCapturerSource {
 public:
  FakeAudioCapturerSource() = default;
  void Initialize(const media::AudioParameters& params,
                  CaptureCallback* callback) override {}
  void Start() override {}
  void Stop() override {}
  void SetAutomaticGainControl(bool enable) override {}
  void SetVolume(double volume) override {}
  void SetOutputDeviceForAec(const std::string& output_device_id) override {}

 protected:
  ~FakeAudioCapturerSource() override = default;
};

class UserMediaTestingPlatformSupport
    : public IOTaskRunnerTestingPlatformSupport {
 public:
  scoped_refptr<media::AudioCapturerSource> NewAudioCapturerSource(
      WebLocalFrame* web_frame,
      const media::AudioSourceParameters& params) override {
    return base::MakeRefCounted<FakeAudioCapturerSource>();
  }
};

MediaConstraints CreateDefaultConstraints() {
  blink::MockConstraintFactory factory;
  factory.AddAdvanced();
  return factory.CreateMediaConstraints();
}

MediaConstraints CreateDeviceConstraints(
    const String& basic_exact_value,
    const String& basic_ideal_value = g_empty_string,
    const String& advanced_exact_value = g_empty_string) {
  blink::MockConstraintFactory factory;
  if (!basic_exact_value.empty()) {
    factory.basic().device_id.SetExact(basic_exact_value);
  }
  if (!basic_ideal_value.empty()) {
    factory.basic().device_id.SetIdeal(Vector({basic_ideal_value}));
  }

  auto& advanced = factory.AddAdvanced();
  if (!advanced_exact_value.empty()) {
    advanced.device_id.SetExact(advanced_exact_value);
  }

  return factory.CreateMediaConstraints();
}

MediaConstraints CreateFacingModeConstraints(
    const char* basic_exact_value,
    const char* basic_ideal_value = nullptr,
    const char* advanced_exact_value = nullptr) {
  blink::MockConstraintFactory factory;
  if (basic_exact_value) {
    factory.basic().facing_mode.SetExact(String::FromUtf8(basic_exact_value));
  }
  if (basic_ideal_value) {
    factory.basic().device_id.SetIdeal(Vector<String>({basic_ideal_value}));
  }

  auto& advanced = factory.AddAdvanced();
  if (advanced_exact_value) {
    String value = String::FromUtf8(advanced_exact_value);
    advanced.device_id.SetExact(value);
  }

  return factory.CreateMediaConstraints();
}

void CheckVideoSource(blink::MediaStreamVideoSource* source,
                      int expected_source_width,
                      int expected_source_height,
                      double expected_source_frame_rate) {
  EXPECT_TRUE(source->IsRunning());
  EXPECT_TRUE(source->GetCurrentFormat().has_value());
  media::VideoCaptureFormat format = *source->GetCurrentFormat();
  EXPECT_EQ(format.frame_size.width(), expected_source_width);
  EXPECT_EQ(format.frame_size.height(), expected_source_height);
  EXPECT_EQ(format.frame_rate, expected_source_frame_rate);
}

void CheckVideoSourceAndTrack(blink::MediaStreamVideoSource* source,
                              int expected_source_width,
                              int expected_source_height,
                              double expected_source_frame_rate,
                              MediaStreamComponent* component,
                              int expected_track_width,
                              int expected_track_height,
                              double expected_track_frame_rate) {
  CheckVideoSource(source, expected_source_width, expected_source_height,
                   expected_source_frame_rate);
  EXPECT_EQ(component->GetReadyState(), MediaStreamSource::kReadyStateLive);
  MediaStreamVideoTrack* track = MediaStreamVideoTrack::From(component);
  EXPECT_EQ(track->source(), source);

  MediaStreamTrackPlatform::Settings settings;
  track->GetSettings(settings);
  EXPECT_EQ(settings.width, expected_track_width);
  EXPECT_EQ(settings.height, expected_track_height);
  EXPECT_EQ(settings.frame_rate, expected_track_frame_rate);
}

class MockLocalMediaStreamAudioSource : public blink::MediaStreamAudioSource {
 public:
  MockLocalMediaStreamAudioSource()
      : blink::MediaStreamAudioSource(
            blink::scheduler::GetSingleThreadTaskRunnerForTesting(),
            true /* is_local_source */) {}

  MOCK_METHOD0(EnsureSourceIsStopped, void());

  void ChangeSourceImpl(const blink::MediaStreamDevice& new_device) override {
    EnsureSourceIsStopped();
  }
  void StopSourceDueToPermissionError() {
    StopSourceOnError(media::AudioCapturerSource::ErrorCode::kSystemPermissions,
                      "");
  }
};

class MockMediaStreamVideoCapturerSource
    : public blink::MockMediaStreamVideoSource {
 public:
  MockMediaStreamVideoCapturerSource(const blink::MediaStreamDevice& device,
                                     SourceStoppedCallback stop_callback)
      : blink::MockMediaStreamVideoSource() {
    SetDevice(device);
    SetStopCallback(std::move(stop_callback));
  }

  MOCK_METHOD0(EnsureSourceIsStopped, void());

  void ChangeSourceImpl(const blink::MediaStreamDevice& new_device) override {
    SetDevice(new_device);
    EnsureSourceIsStopped();
  }
};

String MakeValidDeviceId(std::string_view id) {
  std::string padding = base::HexEncodeLower(base::RandBytesAsVector(32));
  std::string padded_id = base::StrCat({id, padding}).substr(0, 64);
  CHECK(blink::IsValidMediaDeviceId(padded_id));
  return String(padded_id);
}

class FakeDeviceIds {
 public:
  static FakeDeviceIds* GetInstance() {
    return base::Singleton<FakeDeviceIds>::get();
  }

  const String invalid_device = MakeValidDeviceId("invalid");
  const String audio_input_1 = MakeValidDeviceId("fakeaudioinput1");
  const String audio_input_2 = MakeValidDeviceId("fakeaudioinput2");
  const String video_input_1 = MakeValidDeviceId("fakevideoinput1");
  const String video_input_2 = MakeValidDeviceId("fakevideoinput2");
  const String video_input_3 = MakeValidDeviceId("fakevideoinput3");
};

class MediaDevicesDispatcherHostMock
    : public mojom::blink::MediaDevicesDispatcherHost {
 public:
  explicit MediaDevicesDispatcherHostMock() {}
  void EnumerateDevices(bool request_audio_input,
                        bool request_video_input,
                        bool request_audio_output,
                        bool request_video_input_capabilities,
                        bool request_audio_input_capabilities,
                        EnumerateDevicesCallback callback) override {
    NOTREACHED();
  }

  void GetVideoInputCapabilities(
      GetVideoInputCapabilitiesCallback client_callback) override {
    NOTREACHED();
  }

  void GetAudioInputCapabilities(
      GetAudioInputCapabilitiesCallback client_callback) override {
    NOTREACHED();
  }

  void SelectAudioOutput(const String& device_id,
                         SelectAudioOutputCallback callback) override {
    NOTREACHED();
  }

  void AddMediaDevicesListener(
      bool subscribe_audio_input,
      bool subscribe_video_input,
      bool subscribe_audio_output,
      mojo::PendingRemote<blink::mojom::blink::MediaDevicesListener> listener)
      override {
    NOTREACHED();
  }

  void SetCaptureHandleConfig(mojom::blink::CaptureHandleConfigPtr) override {
    NOTREACHED();
  }

  void SetPreferredSinkId(const String& sink_id,
                          SetPreferredSinkIdCallback callback) override {
    NOTREACHED();
  }

  void CloseFocusWindowOfOpportunity(const String& label) override {
    NOTREACHED();
  }

  void ProduceSubCaptureTargetId(
      SubCaptureTargetType type,
      ProduceSubCaptureTargetIdCallback callback) override {
    NOTREACHED();
  }

  void GetAllVideoInputDeviceFormats(
      const String& device_id,
      GetAllVideoInputDeviceFormatsCallback callback) override {
    devices_count_++;
  }

  void GetAvailableVideoInputDeviceFormats(
      const String& device_id,
      GetAvailableVideoInputDeviceFormatsCallback callback) override {
    devices_count_++;
  }

  size_t devices_count() const { return devices_count_; }

 private:
  size_t devices_count_ = 0;
};

class MockMediaDevicesDispatcherHost
    : public mojom::blink::MediaDevicesDispatcherHost {
 public:
  MockMediaDevicesDispatcherHost() {
    audio_parameters_.set_effects(
        media::AudioParameters::PlatformEffectsMask::ECHO_CANCELLER);
  }
  void EnumerateDevices(bool request_audio_input,
                        bool request_video_input,
                        bool request_audio_output,
                        bool request_video_input_capabilities,
                        bool request_audio_input_capabilities,
                        EnumerateDevicesCallback callback) override {
    NOTREACHED();
  }

  void SetVideoInputCapabilities(
      Vector<blink::mojom::blink::VideoInputDeviceCapabilitiesPtr>
          capabilities) {
    video_input_capabilities_ = std::move(capabilities);
  }

  void GetVideoInputCapabilities(
      GetVideoInputCapabilitiesCallback client_callback) override {
    if (!video_input_capabilities_.empty()) {
      // blink::mojom::blink::VideoInputDeviceCapabilitiesPtr disallows copy so
      // we move our capabilities.
      std::move(client_callback).Run(std::move(video_input_capabilities_));
      // Clear moved `video_input_capabilities_`.
      video_input_capabilities_ =
          Vector<blink::mojom::blink::VideoInputDeviceCapabilitiesPtr>();
      return;
    }
    blink::mojom::blink::VideoInputDeviceCapabilitiesPtr device =
        blink::mojom::blink::VideoInputDeviceCapabilities::New();
    device->device_id = FakeDeviceIds::GetInstance()->video_input_1;
    device->group_id = String("dummy");
    device->facing_mode = mojom::blink::FacingMode::kUser;
    if (!video_source_ || !video_source_->IsRunning() ||
        !video_source_->GetCurrentFormat()) {
      device->formats.push_back(media::VideoCaptureFormat(
          gfx::Size(640, 480), 30.0f, media::PIXEL_FORMAT_I420));
      device->formats.push_back(media::VideoCaptureFormat(
          gfx::Size(800, 600), 30.0f, media::PIXEL_FORMAT_I420));
      device->formats.push_back(media::VideoCaptureFormat(
          gfx::Size(1024, 768), 20.0f, media::PIXEL_FORMAT_I420));
    } else {
      device->formats.push_back(*video_source_->GetCurrentFormat());
    }
    Vector<blink::mojom::blink::VideoInputDeviceCapabilitiesPtr> result;
    result.push_back(std::move(device));

    device = blink::mojom::blink::VideoInputDeviceCapabilities::New();
    device->device_id = FakeDeviceIds::GetInstance()->video_input_2;
    device->group_id = String("dummy");
    device->facing_mode = mojom::blink::FacingMode::kEnvironment;
    device->formats.push_back(media::VideoCaptureFormat(
        gfx::Size(640, 480), 30.0f, media::PIXEL_FORMAT_I420));
    result.push_back(std::move(device));

    std::move(client_callback).Run(std::move(result));
  }

  void GetAudioInputCapabilities(
      GetAudioInputCapabilitiesCallback client_callback) override {
    ++audio_input_capabilities_counter_;
    Vector<blink::mojom::blink::AudioInputDeviceCapabilitiesPtr> result;
    blink::mojom::blink::AudioInputDeviceCapabilitiesPtr device =
        blink::mojom::blink::AudioInputDeviceCapabilities::New();
    device->device_id = media::AudioDeviceDescription::kDefaultDeviceId;
    device->group_id = String("dummy");
    device->parameters = audio_parameters_;
    result.push_back(std::move(device));

    device = blink::mojom::blink::AudioInputDeviceCapabilities::New();
    device->device_id = FakeDeviceIds::GetInstance()->audio_input_1;
    device->group_id = String("dummy");
    device->parameters = audio_parameters_;
    result.push_back(std::move(device));

    device = blink::mojom::blink::AudioInputDeviceCapabilities::New();
    device->device_id = FakeDeviceIds::GetInstance()->audio_input_2;
    device->group_id = String("dummy");
    device->parameters = audio_parameters_;
    result.push_back(std::move(device));

    std::move(client_callback).Run(std::move(result));
  }

  media::AudioParameters& AudioParameters() { return audio_parameters_; }

  // The number of times the audio input capabilities have been queried. The
  // processing of a request for audio from a device starts with this query.
  int AudioInputCapabilitiesCounter() const {
    return audio_input_capabilities_counter_;
  }

  void AddMediaDevicesListener(
      bool subscribe_audio_input,
      bool subscribe_video_input,
      bool subscribe_audio_output,
      mojo::PendingRemote<blink::mojom::blink::MediaDevicesListener> listener)
      override {
    NOTREACHED();
  }

  void SelectAudioOutput(const String& device_id,
                         SelectAudioOutputCallback callback) override {
    NOTREACHED();
  }

  void SetCaptureHandleConfig(mojom::blink::CaptureHandleConfigPtr) override {
    NOTREACHED();
  }

  void SetPreferredSinkId(const String& sink_id,
                          SetPreferredSinkIdCallback callback) override {
    NOTREACHED();
  }

  void CloseFocusWindowOfOpportunity(const String& label) override {
    NOTREACHED();
  }

  void ProduceSubCaptureTargetId(
      SubCaptureTargetType type,
      ProduceSubCaptureTargetIdCallback callback) override {
    std::move(callback).Run("");
  }

  void GetAllVideoInputDeviceFormats(
      const String&,
      GetAllVideoInputDeviceFormatsCallback callback) override {
    Vector<media::VideoCaptureFormat> formats;
    formats.push_back(media::VideoCaptureFormat(gfx::Size(640, 480), 30.0f,
                                                media::PIXEL_FORMAT_I420));
    formats.push_back(media::VideoCaptureFormat(gfx::Size(800, 600), 30.0f,
                                                media::PIXEL_FORMAT_I420));
    formats.push_back(media::VideoCaptureFormat(gfx::Size(1024, 768), 20.0f,
                                                media::PIXEL_FORMAT_I420));
    std::move(callback).Run(formats);
  }

  void GetAvailableVideoInputDeviceFormats(
      const String& device_id,
      GetAvailableVideoInputDeviceFormatsCallback callback) override {
    if (!video_source_ || !video_source_->IsRunning() ||
        !video_source_->GetCurrentFormat()) {
      GetAllVideoInputDeviceFormats(device_id, std::move(callback));
      return;
    }

    Vector<media::VideoCaptureFormat> formats;
    formats.push_back(*video_source_->GetCurrentFormat());
    std::move(callback).Run(formats);
  }

  void SetVideoSource(blink::MediaStreamVideoSource* video_source) {
    video_source_ = video_source;
  }

 private:
  int audio_input_capabilities_counter_ = 0;
  media::AudioParameters audio_parameters_ =
      media::AudioParameters::UnavailableDeviceParams();
  raw_ptr<blink::MediaStreamVideoSource, DanglingUntriaged> video_source_ =
      nullptr;
  // If set, overrides the default ones otherwise returned by
  // GetVideoInputCapabilities()
  Vector<blink::mojom::blink::VideoInputDeviceCapabilitiesPtr>
      video_input_capabilities_;
};

enum RequestState {
  kRequestNotStarted,
  kRequestNotComplete,
  kRequestSucceeded,
  kRequestFailed,
};

class UserMediaProcessorUnderTest : public UserMediaProcessor {
 public:
  UserMediaProcessorUnderTest(
      LocalFrame* frame,
      std::unique_ptr<blink::WebMediaStreamDeviceObserver>
          media_stream_device_observer,
      mojo::PendingRemote<blink::mojom::blink::MediaDevicesDispatcherHost>
          media_devices_dispatcher,
      RequestState* state)
      : UserMediaProcessor(
            frame,
            BindRepeating(
                // Note: this uses a lambda because binding a non-static method
                // with a weak receiver triggers special cancellation handling,
                // which cannot handle non-void return types.
                [](UserMediaProcessorUnderTest* processor)
                    -> blink::mojom::blink::MediaDevicesDispatcherHost* {
                  // In a test, `processor` should always be kept alive.
                  CHECK(processor);
                  return processor->media_devices_dispatcher_.get();
                },
                WrapWeakPersistent(this)),
            blink::scheduler::GetSingleThreadTaskRunnerForTesting()),
        media_stream_device_observer_(std::move(media_stream_device_observer)),
        media_devices_dispatcher_(frame->DomWindow()),
        state_(state) {
    media_devices_dispatcher_.Bind(
        std::move(media_devices_dispatcher),
        blink::scheduler::GetSingleThreadTaskRunnerForTesting());
    SetMediaStreamDeviceObserverForTesting(media_stream_device_observer_.get());
  }

  MockMediaStreamVideoCapturerSource* last_created_video_source() const {
    return video_source_;
  }
  MockLocalMediaStreamAudioSource* last_created_local_audio_source() const {
    return local_audio_source_;
  }

  void SetAudioSourceCreationStatus(SourceCreationStatus status) {
    source_creation_status_ = status;
  }

  // Makes an audio source that is created successfully stay in the starting
  // state until SignalHeldAudioSourceReady() is called.
  void HoldAudioSourceReady() { hold_audio_source_ready_ = true; }
  void SignalHeldAudioSourceReady() {
    CHECK(held_audio_source_ready_);
    std::move(held_audio_source_ready_).Run();
  }

  MediaStreamDescriptor* last_generated_descriptor() {
    return last_generated_descriptor_.Get();
  }
  void ClearLastGeneratedStream() { last_generated_descriptor_ = nullptr; }

  blink::AudioCaptureSettings AudioSettings() const {
    return AudioCaptureSettingsForTesting();
  }
  const Vector<blink::AudioCaptureSettings>& EligibleAudioSettings() const {
    return EligibleAudioCaptureSettingsForTesting();
  }
  blink::VideoCaptureSettings VideoSettings() const {
    return VideoCaptureSettingsForTesting();
  }
  const Vector<blink::VideoCaptureSettings> EligibleVideoSettings() const {
    return EligibleVideoCaptureSettingsForTesting();
  }
  using UserMediaProcessor::IsDispatcherHostBoundForTesting;

  blink::mojom::blink::MediaStreamRequestResult error_reason() const {
    return result_;
  }
  String constraint_name() const { return constraint_name_; }

  // UserMediaProcessor overrides.
  std::unique_ptr<blink::MediaStreamVideoSource> CreateVideoSource(
      const blink::MediaStreamDevice& device,
      blink::WebPlatformMediaStreamSource::SourceStoppedCallback stop_callback)
      override {
    video_source_ = new MockMediaStreamVideoCapturerSource(
        device, std::move(stop_callback));
    return base::WrapUnique(video_source_.get());
  }

  std::unique_ptr<blink::MediaStreamAudioSource> CreateAudioSource(
      const blink::MediaStreamDevice& device,
      blink::WebPlatformMediaStreamSource::ConstraintsRepeatingCallback
          source_ready) override {
    std::unique_ptr<blink::MediaStreamAudioSource> source;
    MediaStreamDevice modified_device = device;
    if (source_creation_status_ == SourceCreationStatus::kFailed) {
      class FailedAtLifeAudioSource : public blink::MediaStreamAudioSource {
       public:
        FailedAtLifeAudioSource()
            : blink::MediaStreamAudioSource(
                  blink::scheduler::GetSingleThreadTaskRunnerForTesting(),
                  true) {}
        ~FailedAtLifeAudioSource() override {}

       protected:
        bool EnsureSourceIsStarted() override { return false; }
      };
      source = std::make_unique<FailedAtLifeAudioSource>();
    }
    // TODO(crbug.com/410466097): Remove extra `DISPLAY_AUDIO_CAPTURE` condition
    // once `kDisplayAudioCaptureKillSwitch` is removed.
    else if (blink::IsDesktopCaptureMediaType(device.type) ||
             device.type == mojom::MediaStreamType::DISPLAY_AUDIO_CAPTURE) {
      local_audio_source_ = new MockLocalMediaStreamAudioSource();
      source = base::WrapUnique(local_audio_source_.get());
    } else if (device.type == mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE) {
      // MockMediaDevicesDispatcherHost advertises ECHO_CANCELLER by default
      // during constraint selection; mirror that on the opened device when
      // EchoCancellationMode::kAll is selected.
      if (AudioSettings().HasValue() &&
          AudioSettings()
                  .audio_processing_properties()
                  .echo_cancellation_mode == EchoCancellationMode::kAll) {
        modified_device.input.set_effects(
            modified_device.input.effects() |
            media::AudioParameters::ECHO_CANCELLER);
      }
      source =
          UserMediaProcessor::CreateAudioSource(modified_device, source_ready);
      if (auto* processed_source =
              ProcessedLocalAudioSource::From(source.get())) {
        processed_source->SetAllowInvalidRenderFrameIdForTesting(true);
      }
    } else {
      source = std::make_unique<MediaStreamAudioSource>(
          blink::scheduler::GetSingleThreadTaskRunnerForTesting(), true);
    }

    source->SetDevice(modified_device);

    if (source_creation_status_ == SourceCreationStatus::kOk) {
      base::OnceClosure signal_ready =
          blink::BindOnce(&UserMediaProcessorUnderTest::SignalSourceReady,
                          std::move(source_ready), Unretained(source.get()));
      if (hold_audio_source_ready_) {
        held_audio_source_ready_ = std::move(signal_ready);
      } else {
        // RunUntilIdle is required for this task to complete.
        blink::scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
            FROM_HERE, std::move(signal_ready));
      }
    } else if (source_creation_status_ ==
                   SourceCreationStatus::kFailedSystemPermissionError &&
               local_audio_source_) {
      blink::scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
          FROM_HERE,
          BindOnce(&UserMediaProcessorUnderTest::SignalSystemPermissionError,
                   Unretained(local_audio_source_.get())));
    }

    return source;
  }

  void GetUserMediaRequestSucceeded(
      GCedMediaStreamDescriptorVector* descriptors,
      UserMediaRequest* request_info) override {
    // TODO(crbug.com/1300883): Generalize to multiple streams.
    DCHECK_EQ(descriptors->size(), 1u);
    last_generated_descriptor_ = (*descriptors)[0];
    *state_ = kRequestSucceeded;
    UserMediaProcessor::GetUserMediaRequestSucceeded(descriptors, request_info);
  }

  void GetUserMediaRequestFailed(
      blink::mojom::blink::MediaStreamRequestResult result,
      const String& constraint_name) override {
    last_generated_descriptor_ = nullptr;
    *state_ = kRequestFailed;
    result_ = result;
    constraint_name_ = constraint_name;
    UserMediaProcessor::GetUserMediaRequestFailed(result, constraint_name);
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(media_devices_dispatcher_);
    visitor->Trace(last_generated_descriptor_);
    UserMediaProcessor::Trace(visitor);
  }

 private:
  static void SignalSourceReady(
      blink::WebPlatformMediaStreamSource::ConstraintsOnceCallback source_ready,
      blink::WebPlatformMediaStreamSource* source) {
    std::move(source_ready)
        .Run(source, blink::mojom::blink::MediaStreamRequestResult::OK, "");
  }

  static void SignalSystemPermissionError(
      MockLocalMediaStreamAudioSource* local_source) {
    local_source->StopSourceDueToPermissionError();
  }

  std::unique_ptr<WebMediaStreamDeviceObserver> media_stream_device_observer_;
  HeapMojoRemote<blink::mojom::blink::MediaDevicesDispatcherHost>
      media_devices_dispatcher_;
  raw_ptr<MockMediaStreamVideoCapturerSource, DanglingUntriaged> video_source_ =
      nullptr;
  raw_ptr<MockLocalMediaStreamAudioSource, DanglingUntriaged>
      local_audio_source_ = nullptr;
  SourceCreationStatus source_creation_status_ = SourceCreationStatus::kOk;
  bool hold_audio_source_ready_ = false;
  base::OnceClosure held_audio_source_ready_;
  Member<MediaStreamDescriptor> last_generated_descriptor_;
  blink::mojom::blink::MediaStreamRequestResult result_;
  String constraint_name_;
  raw_ptr<RequestState> state_;
};

class UserMediaClientUnderTest : public UserMediaClient {
 public:
  UserMediaClientUnderTest(LocalFrame* frame,
                           UserMediaProcessor* user_media_processor,
                           UserMediaProcessor* display_user_media_processor,
                           RequestState* state)
      : UserMediaClient(
            frame,
            user_media_processor,
            display_user_media_processor,
            blink::scheduler::GetSingleThreadTaskRunnerForTesting()),
        state_(state) {}

  void RequestUserMediaForTest(UserMediaRequest* user_media_request) {
    *state_ = kRequestNotComplete;
    RequestUserMedia(user_media_request);
    base::RunLoop().RunUntilIdle();
  }

  void RequestUserMediaForTest(bool is_user_media = true) {
    UserMediaRequest* user_media_request = UserMediaRequest::CreateForTesting(
        CreateDefaultConstraints(), CreateDefaultConstraints(), is_user_media);
    RequestUserMediaForTest(user_media_request);
  }

 private:
  raw_ptr<RequestState> state_;
};

class UserMediaChromeClient : public EmptyChromeClient {
 public:
  UserMediaChromeClient() {
    screen_info_.rect = gfx::Rect(blink::kDefaultScreenCastWidth,
                                  blink::kDefaultScreenCastHeight);
  }
  const display::ScreenInfo& GetScreenInfo(LocalFrame&) const override {
    return screen_info_;
  }

 private:
  display::ScreenInfo screen_info_;
};

std::optional<EchoCancellationMode> ToEchoCancellationMode(
    V8UnionBooleanOrString* value) {
  if (value->IsBoolean()) {
    return value->GetAsBoolean() ? EchoCancellationMode::kBrowserDecides
                                 : EchoCancellationMode::kDisabled;
  }
  CHECK(value->IsString());
  const String& string_value = value->GetAsString();
  if (string_value == "all") {
    return EchoCancellationMode::kAll;
  }
  if (string_value == "remote-only") {
    return EchoCancellationMode::kRemoteOnly;
  }
  return std::nullopt;
}

}  // namespace

class UserMediaClientTest : public ::testing::Test {
 public:
  UserMediaClientTest()
      : user_media_processor_receiver_(&media_devices_dispatcher_),
        display_user_media_processor_receiver_(&media_devices_dispatcher_),
        user_media_client_receiver_(&media_devices_dispatcher_) {}

  void SetUp() override {
    // Create our test object.
    auto* msd_observer = new blink::WebMediaStreamDeviceObserver(nullptr);

    ChromeClient* chrome_client = MakeGarbageCollected<UserMediaChromeClient>();
    dummy_page_holder_ =
        std::make_unique<DummyPageHolder>(gfx::Size(1, 1), chrome_client);

    user_media_processor_ = MakeGarbageCollected<UserMediaProcessorUnderTest>(
        &(dummy_page_holder_->GetFrame()), base::WrapUnique(msd_observer),
        user_media_processor_receiver_.BindNewPipeAndPassRemote(), &state_);
    user_media_processor_->set_media_stream_dispatcher_host_for_testing(
        mock_dispatcher_host_.CreatePendingRemoteAndBind());

    auto* display_msd_observer =
        new blink::WebMediaStreamDeviceObserver(nullptr);
    display_user_media_processor_ =
        MakeGarbageCollected<UserMediaProcessorUnderTest>(
            &(dummy_page_holder_->GetFrame()),
            base::WrapUnique(display_msd_observer),
            display_user_media_processor_receiver_.BindNewPipeAndPassRemote(),
            &state_);
    display_user_media_processor_->set_media_stream_dispatcher_host_for_testing(
        display_mock_dispatcher_host_.CreatePendingRemoteAndBind());

    user_media_client_impl_ = MakeGarbageCollected<UserMediaClientUnderTest>(
        &(dummy_page_holder_->GetFrame()), user_media_processor_,
        display_user_media_processor_, &state_);

    user_media_client_impl_->SetMediaDevicesDispatcherForTesting(
        user_media_client_receiver_.BindNewPipeAndPassRemote());
  }

  void FlushIOThread() {
    base::test::TestFuture<void> io_flushed;
    testing_platform_->GetIOTaskRunner()->PostTaskAndReply(
        FROM_HERE, base::DoNothing(), io_flushed.GetCallback());
    ASSERT_TRUE(io_flushed.Wait());
  }

  void TearDown() override {
    user_media_client_impl_->ContextDestroyed();
    user_media_client_impl_ = nullptr;
    dummy_page_holder_.reset();

    // Drain pending IO/main-thread tasks so no callbacks keep Oilpan objects
    // alive past GC, collect them while the IO thread is still running, and
    // drain any teardown tasks (e.g. VideoTrackAdapter::RemoveTrack) posted
    // during GC before tearing down the IO thread and TaskEnvironment.
    FlushIOThread();
    blink::WebHeap::CollectAllGarbageForTesting();
    FlushIOThread();
  }

  void LoadNewDocumentInFrame() {
    user_media_client_impl_->ContextDestroyed();
    base::RunLoop().RunUntilIdle();
  }

  // Dispatches the unload events of the frame's document.
  void UnloadDocument() {
    Document& document = dummy_page_holder_->GetDocument();
    document.DispatchUnloadEvents(
        /*unload_timing_info=*/nullptr,
        /*will_commit_new_document_in_this_frame=*/false);
    ASSERT_TRUE(document.UnloadStarted());
  }

  // Dispatches the unload events of the frame's document, then closes the
  // browser end of the dispatcher host connection and waits until the
  // processor has noticed.
  void UnloadDocumentAndCloseDispatcherHost() {
    ASSERT_NO_FATAL_FAILURE(UnloadDocument());

    mock_dispatcher_host_.ResetReceiver();
    ASSERT_TRUE(base::test::RunUntil([&] {
      return !user_media_processor_->IsDispatcherHostBoundForTesting();
    }));
  }

  MediaStreamTrack* RequestLocalAudioTrack(
      const MediaConstraints& audio_constraints) {
    UserMediaRequest* user_media_request = UserMediaRequest::CreateForTesting(
        audio_constraints, MediaConstraints());
    user_media_client_impl_->RequestUserMediaForTest(user_media_request);
    if (request_state() != kRequestSucceeded) {
      return nullptr;
    }
    MediaStreamDescriptor* desc =
        user_media_processor_->last_generated_descriptor();
    return MakeGarbageCollected<MediaStreamTrackImpl>(
        /*execution_context=*/nullptr, desc->AudioComponents()[0]);
  }

  MediaStreamDescriptor* RequestLocalMediaStream() {
    user_media_client_impl_->RequestUserMediaForTest();
    StartMockedVideoSource(user_media_processor_);

    EXPECT_EQ(kRequestSucceeded, request_state());

    MediaStreamDescriptor* desc =
        user_media_processor_->last_generated_descriptor();
    auto audio_components = desc->AudioComponents();
    auto video_components = desc->VideoComponents();

    EXPECT_EQ(1u, audio_components.size());
    EXPECT_EQ(1u, video_components.size());
    EXPECT_NE(audio_components[0]->Id(), video_components[0]->Id());
    return desc;
  }

  MediaStreamTrackImpl* RequestLocalVideoTrack() {
    UserMediaRequest* user_media_request = UserMediaRequest::CreateForTesting(
        MediaConstraints(), CreateDefaultConstraints());
    user_media_client_impl_->RequestUserMediaForTest(user_media_request);
    StartMockedVideoSource(user_media_processor_);
    EXPECT_EQ(kRequestSucceeded, request_state());

    MediaStreamDescriptor* descriptor =
        user_media_processor_->last_generated_descriptor();
    auto audio_components = descriptor->AudioComponents();
    auto video_components = descriptor->VideoComponents();

    EXPECT_EQ(audio_components.size(), 0U);
    EXPECT_EQ(video_components.size(), 1U);

    return MakeGarbageCollected<MediaStreamTrackImpl>(
        /*execution_context=*/nullptr, video_components[0]);
  }

  MediaStreamComponent* RequestLocalAudioTrackWithAssociatedSink(
      bool render_to_associated_sink) {
    blink::MockConstraintFactory constraint_factory;
    constraint_factory.basic().render_to_associated_sink.SetExact(
        render_to_associated_sink);
    UserMediaRequest* user_media_request = UserMediaRequest::CreateForTesting(
        constraint_factory.CreateMediaConstraints(), MediaConstraints());
    user_media_client_impl_->RequestUserMediaForTest(user_media_request);

    EXPECT_EQ(kRequestSucceeded, request_state());

    MediaStreamDescriptor* desc =
        user_media_processor_->last_generated_descriptor();
    auto audio_components = desc->AudioComponents();
    auto video_components = desc->VideoComponents();

    EXPECT_EQ(audio_components.size(), 1u);
    EXPECT_TRUE(video_components.empty());

    return audio_components[0].Get();
  }

  MediaStreamTrack* RequestLocalAudioTrackWithEchoCancellationMode(
      EchoCancellationMode ec_mode) {
    blink::MockConstraintFactory constraint_factory;
    constraint_factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    switch (ec_mode) {
      case EchoCancellationMode::kBrowserDecides:
        constraint_factory.basic().echo_cancellation.SetExactBoolean(true);
        break;
      case EchoCancellationMode::kDisabled:
        constraint_factory.basic().echo_cancellation.SetExactBoolean(false);
        break;
      case EchoCancellationMode::kRemoteOnly:
        constraint_factory.basic().echo_cancellation.SetExactString(
            kEchoCancellationModeRemoteOnly);
        break;
      case EchoCancellationMode::kAll:
        constraint_factory.basic().echo_cancellation.SetExactString(
            kEchoCancellationModeAll);
        break;
    }
    UserMediaRequest* user_media_request = UserMediaRequest::CreateForTesting(
        constraint_factory.CreateMediaConstraints(), MediaConstraints());
    user_media_client_impl_->RequestUserMediaForTest(user_media_request);
    if (request_state() != kRequestSucceeded) {
      return nullptr;
    }
    MediaStreamDescriptor* desc =
        user_media_processor_->last_generated_descriptor();
    return MakeGarbageCollected<MediaStreamTrackImpl>(
        /*execution_context=*/nullptr, desc->AudioComponents()[0]);
  }

  // `force_audio_input_1` adds deviceId {exact: audio_input_1}. Pass false
  // when a rejection must be attributed to voiceIsolation: with several
  // unsatisfied constraints, the reported one is whichever the last candidate
  // device failed on, which for the other fake device is deviceId.
  MediaStreamTrack* RequestLocalAudioTrackWithVoiceIsolationExact(
      std::optional<bool> voice_isolation_exact,
      bool force_audio_input_1 = true) {
    return RequestLocalAudioTrackWithVoiceIsolation(
        voice_isolation_exact, std::nullopt, force_audio_input_1);
  }

  MediaStreamTrack* RequestLocalAudioTrackWithVoiceIsolationIdeal(
      bool voice_isolation_ideal) {
    return RequestLocalAudioTrackWithVoiceIsolation(std::nullopt,
                                                    voice_isolation_ideal);
  }

  MediaStreamTrack* RequestLocalAudioTrackWithVoiceIsolation(
      std::optional<bool> voice_isolation_exact,
      std::optional<bool> voice_isolation_ideal,
      bool force_audio_input_1 = true) {
    blink::MockConstraintFactory constraint_factory;
    if (force_audio_input_1) {
      constraint_factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    }
    if (voice_isolation_exact.has_value()) {
      constraint_factory.basic().voice_isolation.SetExact(
          *voice_isolation_exact);
    } else if (voice_isolation_ideal.has_value()) {
      constraint_factory.basic().voice_isolation.SetIdeal(
          *voice_isolation_ideal);
    }
    UserMediaRequest* user_media_request = UserMediaRequest::CreateForTesting(
        constraint_factory.CreateMediaConstraints(), MediaConstraints());
    user_media_client_impl_->RequestUserMediaForTest(user_media_request);
    if (request_state() != kRequestSucceeded) {
      return nullptr;
    }
    MediaStreamDescriptor* desc =
        user_media_processor_->last_generated_descriptor();
    return MakeGarbageCollected<MediaStreamTrackImpl>(
        /*execution_context=*/nullptr, desc->AudioComponents()[0]);
  }

  void SimulateAudioCaptureError(MediaStreamTrack* track,
                                 media::AudioCapturerSource::ErrorCode code) {
    auto* capture_callback =
        static_cast<media::AudioCapturerSource::CaptureCallback*>(
            ProcessedLocalAudioSource::From(
                MediaStreamAudioSource::From(track->Component()->Source())));
    ASSERT_TRUE(capture_callback);
    capture_callback->OnCaptureError(code, "");
  }

  // Makes the audio input device report (or stop reporting) voice isolation
  // support, both to the media devices dispatcher (used during capability
  // selection) and to the mock dispatcher host (used when opening the device).
  // Note: This ORs `VOICE_ISOLATION_SUPPORTED` into the fixture's existing
  // effects, which include `ECHO_CANCELLER` (platform AEC) by default from
  // `MockMediaDevicesDispatcherHost`.
  void SetVoiceIsolationSupport(bool supported) {
    int effects = media_devices_dispatcher_.AudioParameters().effects();
    if (supported) {
      effects |= media::AudioParameters::VOICE_ISOLATION_SUPPORTED;
    } else {
      effects &= ~media::AudioParameters::VOICE_ISOLATION_SUPPORTED;
    }
    media_devices_dispatcher_.AudioParameters().set_effects(effects);
    mock_dispatcher_host_.SetAudioDeviceEffects(effects);
  }

  MediaStreamTrack* RequestAudioTrackWithRestrictOwnAudio() {
    blink::MockConstraintFactory constraint_factory;
    constraint_factory.basic().restrict_own_audio.SetIdeal(true);
    MediaConstraints audio_constraints =
        constraint_factory.CreateMediaConstraints();
    UserMediaRequest* user_media_request = UserMediaRequest::CreateForTesting(
        // CreateDefaultConstraints()
        audio_constraints, MediaConstraints(),
        /*is_user_media=*/false);
    user_media_client_impl_->RequestUserMediaForTest(user_media_request);
    EXPECT_EQ(kRequestSucceeded, request_state());

    MediaStreamDescriptor* desc =
        display_user_media_processor_->last_generated_descriptor();
    MediaStreamTrackImpl* track = MakeGarbageCollected<MediaStreamTrackImpl>(
        /*execution_context=*/nullptr, desc->AudioComponents()[0]);
    track->SetConstraints(audio_constraints);
    return track;
  }

  void StartMockedVideoSource(
      UserMediaProcessorUnderTest* user_media_processor) {
    MockMediaStreamVideoCapturerSource* video_source =
        user_media_processor->last_created_video_source();
    if (video_source->SourceHasAttemptedToStart())
      video_source->StartMockedSource();
  }

  void FailToStartMockedVideoSource() {
    MockMediaStreamVideoCapturerSource* video_source =
        user_media_processor_->last_created_video_source();
    if (video_source->SourceHasAttemptedToStart())
      video_source->FailToStartMockedSource();
    blink::WebHeap::CollectGarbageForTesting();
  }

  void TestValidRequestWithConstraints(
      const MediaConstraints& audio_constraints,
      const MediaConstraints& video_constraints,
      const String& expected_audio_device_id,
      const String& expected_video_device_id) {
    DCHECK(!audio_constraints.IsNull());
    DCHECK(!video_constraints.IsNull());
    UserMediaRequest* request = UserMediaRequest::CreateForTesting(
        audio_constraints, video_constraints);
    user_media_client_impl_->RequestUserMediaForTest(request);
    StartMockedVideoSource(user_media_processor_);

    EXPECT_EQ(kRequestSucceeded, request_state());
    EXPECT_NE(std::nullopt, mock_dispatcher_host_.devices().audio_device);
    EXPECT_NE(std::nullopt, mock_dispatcher_host_.devices().video_device);
    EXPECT_EQ(expected_audio_device_id.Ascii(),
              mock_dispatcher_host_.devices().audio_device.value().id);
    EXPECT_EQ(expected_video_device_id.Ascii(),
              mock_dispatcher_host_.devices().video_device.value().id);
  }

  void ApplyConstraintsVideoMode(
      MediaStreamTrack* track,
      int width,
      int height,
      const std::optional<double>& frame_rate = std::optional<double>()) {
    blink::MockConstraintFactory factory;
    factory.basic().width.SetExact(width);
    factory.basic().height.SetExact(height);
    if (frame_rate)
      factory.basic().frame_rate.SetExact(*frame_rate);

    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    base::RunLoop().RunUntilIdle();
  }

  RequestState request_state() const { return state_; }

  UserMediaProcessorUnderTest* UserMediaProcessorForDisplayCapture() {
    return display_user_media_processor_;
  }

  UserMediaProcessorUnderTest* UserMediaProcessorForDeviceCapture() {
    return user_media_processor_;
  }

  const MockMojoMediaStreamDispatcherHost&
  MediaStreamDispatcherHostForDisplayCapture() {
    return display_mock_dispatcher_host_;
  }

 protected:
  // `testing_platform_` owns the IO thread used by VideoTrackAdapter, so it
  // must be destroyed (joining the IO thread) before `task_environment_` tears
  // down the main-thread task queue.
  test::TaskEnvironment task_environment_;
  ScopedTestingPlatformSupport<UserMediaTestingPlatformSupport>
      testing_platform_;
  MockMojoMediaStreamDispatcherHost mock_dispatcher_host_;
  MockMojoMediaStreamDispatcherHost display_mock_dispatcher_host_;
  MockMediaDevicesDispatcherHost media_devices_dispatcher_;
  mojo::Receiver<blink::mojom::blink::MediaDevicesDispatcherHost>
      user_media_processor_receiver_;
  mojo::Receiver<blink::mojom::blink::MediaDevicesDispatcherHost>
      display_user_media_processor_receiver_;
  mojo::Receiver<blink::mojom::blink::MediaDevicesDispatcherHost>
      user_media_client_receiver_;

  std::unique_ptr<DummyPageHolder> dummy_page_holder_;
  WeakPersistent<UserMediaProcessorUnderTest> user_media_processor_;
  WeakPersistent<UserMediaProcessorUnderTest> display_user_media_processor_;
  Persistent<UserMediaClientUnderTest> user_media_client_impl_;
  RequestState state_ = kRequestNotStarted;
  raw_ptr<FakeDeviceIds> fake_ids_ = FakeDeviceIds::GetInstance();
};

TEST_F(UserMediaClientTest, GenerateMediaStream) {
  // Generate a stream with both audio and video.
  MediaStreamDescriptor* mixed_desc = RequestLocalMediaStream();
  EXPECT_TRUE(mixed_desc);
}

// Test that the same source object is used if two MediaStreams are generated
// using the same source.
TEST_F(UserMediaClientTest, GenerateTwoMediaStreamsWithSameSource) {
  mock_dispatcher_host_.SetAppendSessionIdToDeviceIds(true);
  MediaStreamDescriptor* desc1 = RequestLocalMediaStream();
  MediaStreamDescriptor* desc2 = RequestLocalMediaStream();

  auto desc1_video_components = desc1->VideoComponents();
  auto desc2_video_components = desc2->VideoComponents();
  EXPECT_EQ(desc1_video_components[0]->Source()->GetName(),
            desc2_video_components[0]->Source()->GetName());

  EXPECT_EQ(desc1_video_components[0]->Source()->GetPlatformSource(),
            desc2_video_components[0]->Source()->GetPlatformSource());

  auto desc1_audio_components = desc1->AudioComponents();
  auto desc2_audio_components = desc2->AudioComponents();
  EXPECT_EQ(desc1_audio_components[0]->Source()->GetName(),
            desc2_audio_components[0]->Source()->GetName());

  EXPECT_EQ(MediaStreamAudioSource::From(desc1_audio_components[0]->Source()),
            MediaStreamAudioSource::From(desc2_audio_components[0]->Source()));
}

// Test that the same source object is not used if two MediaStreams are
// generated using different sources.
TEST_F(UserMediaClientTest, GenerateTwoMediaStreamsWithDifferentSources) {
  mock_dispatcher_host_.SetAppendSessionIdToDeviceIds(true);
  MediaStreamDescriptor* desc1 = RequestLocalMediaStream();
  // Make sure another device is selected (another |session_id|) in  the next
  // gUM request.
  mock_dispatcher_host_.ResetSessionId();
  MediaStreamDescriptor* desc2 = RequestLocalMediaStream();

  auto desc1_video_components = desc1->VideoComponents();
  auto desc2_video_components = desc2->VideoComponents();
  EXPECT_NE(desc1_video_components[0]->Source()->GetName(),
            desc2_video_components[0]->Source()->GetName());

  EXPECT_NE(desc1_video_components[0]->Source()->GetPlatformSource(),
            desc2_video_components[0]->Source()->GetPlatformSource());

  auto desc1_audio_components = desc1->AudioComponents();
  auto desc2_audio_components = desc2->AudioComponents();
  EXPECT_NE(desc1_audio_components[0]->Source()->GetName(),
            desc2_audio_components[0]->Source()->GetName());

  EXPECT_NE(MediaStreamAudioSource::From(desc1_audio_components[0]->Source()),
            MediaStreamAudioSource::From(desc2_audio_components[0]->Source()));
}

TEST_F(UserMediaClientTest, StopLocalTracks) {
  // Generate a stream with both audio and video.
  MediaStreamDescriptor* mixed_desc = RequestLocalMediaStream();

  auto audio_components = mixed_desc->AudioComponents();
  MediaStreamTrackPlatform* audio_track = MediaStreamTrackPlatform::GetTrack(
      WebMediaStreamTrack(audio_components[0]));
  audio_track->Stop();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, mock_dispatcher_host_.stop_audio_device_counter());

  auto video_components = mixed_desc->VideoComponents();
  MediaStreamTrackPlatform* video_track = MediaStreamTrackPlatform::GetTrack(
      WebMediaStreamTrack(video_components[0]));
  video_track->Stop();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, mock_dispatcher_host_.stop_video_device_counter());
}

// This test that a source is not stopped even if the tracks in a
// MediaStream is stopped if there are two MediaStreams with tracks using the
// same device. The source is stopped
// if there are no more MediaStream tracks using the device.
TEST_F(UserMediaClientTest, StopLocalTracksWhenTwoStreamUseSameDevices) {
  // Generate a stream with both audio and video.
  MediaStreamDescriptor* desc1 = RequestLocalMediaStream();
  MediaStreamDescriptor* desc2 = RequestLocalMediaStream();

  auto audio_components1 = desc1->AudioComponents();
  MediaStreamTrackPlatform* audio_track1 = MediaStreamTrackPlatform::GetTrack(
      WebMediaStreamTrack(audio_components1[0]));
  audio_track1->Stop();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0, mock_dispatcher_host_.stop_audio_device_counter());

  auto audio_components2 = desc2->AudioComponents();
  MediaStreamTrackPlatform* audio_track2 = MediaStreamTrackPlatform::GetTrack(
      WebMediaStreamTrack(audio_components2[0]));
  audio_track2->Stop();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, mock_dispatcher_host_.stop_audio_device_counter());

  auto video_components1 = desc1->VideoComponents();
  MediaStreamTrackPlatform* video_track1 = MediaStreamTrackPlatform::GetTrack(
      WebMediaStreamTrack(video_components1[0]));
  video_track1->Stop();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0, mock_dispatcher_host_.stop_video_device_counter());

  auto video_components2 = desc2->VideoComponents();
  MediaStreamTrackPlatform* video_track2 = MediaStreamTrackPlatform::GetTrack(
      WebMediaStreamTrack(video_components2[0]));
  video_track2->Stop();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, mock_dispatcher_host_.stop_video_device_counter());
}

TEST_F(UserMediaClientTest, StopSourceWhenMediaStreamGoesOutOfScope) {
  // Generate a stream with both audio and video.
  RequestLocalMediaStream();
  // Makes sure the test itself don't hold a reference to the created
  // MediaStream.
  user_media_processor_->ClearLastGeneratedStream();
  test::RunPendingTasks();
  blink::WebHeap::CollectAllGarbageForTesting();
  test::RunPendingTasks();

  // Expect the sources to be stopped when the MediaStream goes out of scope.
  EXPECT_EQ(1, mock_dispatcher_host_.stop_audio_device_counter());
  EXPECT_EQ(1, mock_dispatcher_host_.stop_video_device_counter());
}

// Test that the MediaStreams are deleted if a new document is loaded in the
// frame.
TEST_F(UserMediaClientTest, LoadNewDocumentInFrame) {
  // Test a stream with both audio and video.
  MediaStreamDescriptor* mixed_desc = RequestLocalMediaStream();
  EXPECT_TRUE(mixed_desc);
  MediaStreamDescriptor* desc2 = RequestLocalMediaStream();
  EXPECT_TRUE(desc2);
  LoadNewDocumentInFrame();
  WebHeap::CollectAllGarbageForTesting();
  EXPECT_EQ(1, mock_dispatcher_host_.stop_audio_device_counter());
  EXPECT_EQ(1, mock_dispatcher_host_.stop_video_device_counter());
}

// This test what happens if a video source to a MediaSteam fails to start.
TEST_F(UserMediaClientTest, MediaVideoSourceFailToStart) {
  user_media_client_impl_->RequestUserMediaForTest();
  FailToStartMockedVideoSource();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(kRequestFailed, request_state());
  EXPECT_EQ(
      blink::mojom::blink::MediaStreamRequestResult::TRACK_START_FAILURE_VIDEO,
      user_media_processor_->error_reason());
  blink::WebHeap::CollectAllGarbageForTesting();
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
  EXPECT_EQ(1, mock_dispatcher_host_.stop_audio_device_counter());
  EXPECT_EQ(1, mock_dispatcher_host_.stop_video_device_counter());
}

// This test what happens if an audio source fail to initialize.
TEST_F(UserMediaClientTest, MediaAudioSourceFailToInitialize) {
  user_media_processor_->SetAudioSourceCreationStatus(
      SourceCreationStatus::kFailed);
  user_media_client_impl_->RequestUserMediaForTest();
  StartMockedVideoSource(user_media_processor_);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(kRequestFailed, request_state());
  EXPECT_EQ(
      blink::mojom::blink::MediaStreamRequestResult::TRACK_START_FAILURE_AUDIO,
      user_media_processor_->error_reason());
  blink::WebHeap::CollectAllGarbageForTesting();
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
  EXPECT_EQ(1, mock_dispatcher_host_.stop_audio_device_counter());
  EXPECT_EQ(1, mock_dispatcher_host_.stop_video_device_counter());
}

// This test what happens if UserMediaClient is deleted before a source has
// started.
TEST_F(UserMediaClientTest, MediaStreamImplShutDown) {
  user_media_client_impl_->RequestUserMediaForTest();
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
  EXPECT_EQ(kRequestNotComplete, request_state());
  // TearDown() nulls out |user_media_client_impl_| and forces GC to garbage
  // collect it.
}

// This test what happens if a new document is loaded in the frame while the
// MediaStream is being generated by the blink::WebMediaStreamDeviceObserver.
TEST_F(UserMediaClientTest, ReloadFrameWhileGeneratingStream) {
  mock_dispatcher_host_.DoNotRunCallback();

  user_media_client_impl_->RequestUserMediaForTest();
  LoadNewDocumentInFrame();
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
  EXPECT_EQ(0, mock_dispatcher_host_.stop_audio_device_counter());
  EXPECT_EQ(0, mock_dispatcher_host_.stop_video_device_counter());
  EXPECT_EQ(kRequestNotComplete, request_state());
}

// This test what happens if a newdocument is loaded in the frame while the
// sources are being started.
TEST_F(UserMediaClientTest, ReloadFrameWhileGeneratingSources) {
  user_media_client_impl_->RequestUserMediaForTest();
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
  LoadNewDocumentInFrame();
  EXPECT_EQ(1, mock_dispatcher_host_.stop_audio_device_counter());
  EXPECT_EQ(1, mock_dispatcher_host_.stop_video_device_counter());
  EXPECT_EQ(kRequestNotComplete, request_state());
}

// A source that is still starting when a new document is loaded in the frame
// must be stopped like the sources that have started. Otherwise it becomes a
// live source when it reports that it has started.
// See crbug.com/598051360.
TEST_F(UserMediaClientTest, ReloadFrameWhileAudioSourceIsStarting) {
  user_media_processor_->HoldAudioSourceReady();
  user_media_client_impl_->RequestUserMediaForTest();
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
  LoadNewDocumentInFrame();
  EXPECT_EQ(1, mock_dispatcher_host_.stop_audio_device_counter());
  EXPECT_EQ(1, mock_dispatcher_host_.stop_video_device_counter());

  // The audio source reports that it has started only now. The report is
  // handled by a task, so wait for a task that is posted after it.
  user_media_processor_->SignalHeldAudioSourceReady();
  base::RunLoop run_loop;
  blink::scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(user_media_processor_->HasActiveSources());
}

// The browser closes the connection to its MediaStreamDispatcherHost when the
// document that it was bound for goes away. A request that is waiting for a
// reply must fail, so that the requests queued behind it can proceed.
TEST_F(UserMediaClientTest, DispatcherHostDisconnectFailsRequestInFlight) {
  mock_dispatcher_host_.DoNotRunCallback();
  user_media_client_impl_->RequestUserMediaForTest();
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
  EXPECT_EQ(kRequestNotComplete, request_state());

  mock_dispatcher_host_.ResetReceiver();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return request_state() == kRequestFailed; }));
  EXPECT_EQ(blink::mojom::blink::MediaStreamRequestResult::
                FAILED_DUE_TO_SHUTDOWN_OTHER,
            user_media_processor_->error_reason());

  // The next request is served over a new connection.
  MockMojoMediaStreamDispatcherHost new_dispatcher_host;
  user_media_processor_->set_media_stream_dispatcher_host_for_testing(
      new_dispatcher_host.CreatePendingRemoteAndBind());
  EXPECT_TRUE(RequestLocalMediaStream());
  EXPECT_EQ(1, new_dispatcher_host.request_stream_counter());
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
}

// If the connection closes after streams have been generated while the video
// source is still starting, stopping the source prevents OnStartDone() from
// running track callbacks. The request must still fail so queued requests can
// proceed.
TEST_F(UserMediaClientTest,
       DispatcherHostDisconnectFailsGeneratedRequestWhileStartingSources) {
  user_media_client_impl_->RequestUserMediaForTest();
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
  EXPECT_EQ(kRequestNotComplete, request_state());

  mock_dispatcher_host_.ResetReceiver();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return request_state() == kRequestFailed; }));
  EXPECT_EQ(blink::mojom::blink::MediaStreamRequestResult::
                FAILED_DUE_TO_SHUTDOWN_OTHER,
            user_media_processor_->error_reason());

  // Calling StartMockedSource() on the already-ended source must not crash or
  // interfere with subsequent requests.
  StartMockedVideoSource(user_media_processor_);

  MockMojoMediaStreamDispatcherHost new_dispatcher_host;
  user_media_processor_->set_media_stream_dispatcher_host_for_testing(
      new_dispatcher_host.CreatePendingRemoteAndBind());
  EXPECT_TRUE(RequestLocalMediaStream());
  EXPECT_EQ(1, new_dispatcher_host.request_stream_counter());
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
}

// A source that is still starting when the connection closes must be stopped
// as well. Otherwise it becomes a live source when it reports that it has
// started, although the request that created it has failed.
TEST_F(UserMediaClientTest, DispatcherHostDisconnectStopsPendingLocalSources) {
  user_media_processor_->HoldAudioSourceReady();
  user_media_client_impl_->RequestUserMediaForTest();
  EXPECT_EQ(kRequestNotComplete, request_state());

  mock_dispatcher_host_.ResetReceiver();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return request_state() == kRequestFailed; }));

  // The audio source reports that it has started only now. The report is
  // handled by a task, so wait for a task that is posted after it.
  user_media_processor_->SignalHeldAudioSourceReady();
  base::RunLoop run_loop;
  blink::scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(user_media_processor_->HasActiveSources());
}

// The browser closes the devices that were opened over a connection when it
// closes the connection, so the tracks that used those devices must end.
TEST_F(UserMediaClientTest, DispatcherHostDisconnectStopsLocalSources) {
  MediaStreamDescriptor* desc = RequestLocalMediaStream();
  ASSERT_TRUE(desc);
  MediaStreamComponent* audio_component = desc->AudioComponents()[0];
  MediaStreamComponent* video_component = desc->VideoComponents()[0];
  EXPECT_EQ(audio_component->GetReadyState(),
            MediaStreamSource::kReadyStateLive);
  EXPECT_EQ(video_component->GetReadyState(),
            MediaStreamSource::kReadyStateLive);

  mock_dispatcher_host_.ResetReceiver();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return audio_component->GetReadyState() ==
               MediaStreamSource::kReadyStateEnded &&
           video_component->GetReadyState() ==
               MediaStreamSource::kReadyStateEnded;
  }));
}

// The browser also closes the connection when it tears down a document that
// has already been unloaded, for example when its page is closed. Failing a
// request that is waiting for a reply, or ending the tracks of the live
// sources, would run script in the unloaded document, so neither happens.
// See crbug.com/598051360.
TEST_F(UserMediaClientTest,
       DispatcherHostDisconnectAfterUnloadDoesNotFailRequestOrEndTracks) {
  MediaStreamDescriptor* desc = RequestLocalMediaStream();
  ASSERT_TRUE(desc);
  MediaStreamComponent* audio_component = desc->AudioComponents()[0];
  MediaStreamComponent* video_component = desc->VideoComponents()[0];

  mock_dispatcher_host_.DoNotRunCallback();
  user_media_client_impl_->RequestUserMediaForTest();
  EXPECT_EQ(2, mock_dispatcher_host_.request_stream_counter());
  EXPECT_EQ(kRequestNotComplete, request_state());

  ASSERT_NO_FATAL_FAILURE(UnloadDocumentAndCloseDispatcherHost());
  EXPECT_EQ(kRequestNotComplete, request_state());
  EXPECT_EQ(audio_component->GetReadyState(),
            MediaStreamSource::kReadyStateLive);
  EXPECT_EQ(video_component->GetReadyState(),
            MediaStreamSource::kReadyStateLive);

  // The request is finished when the context is destroyed.
  base::HistogramTester histogram_tester;
  LoadNewDocumentInFrame();
  histogram_tester.ExpectUniqueSample(
      "WebRTC.UserMediaRequest.GetUserMedia.DeviceCapture.Result4",
      blink::mojom::blink::MediaStreamRequestResult::
          FAILED_DUE_TO_SHUTDOWN_USER_MEDIA_PROCESSOR_STOP_ALL_PROCESSING,
      1);
}

// With the kill switch turned off, a disconnect after unload is handled like
// any other disconnect: the request fails and the tracks of the live sources
// end.
// See crbug.com/598051360.
TEST_F(UserMediaClientTest,
       DispatcherHostDisconnectAfterUnloadFailsRequestIfKillSwitchIsOff) {
  // The feature is only defined in user_media_processor.cc, so it is turned
  // off by name.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitFromCommandLine(
      /*enable_features=*/"",
      /*disable_features=*/"UserMediaAbandonRequestOnDisconnectAfterUnload");

  MediaStreamDescriptor* desc = RequestLocalMediaStream();
  ASSERT_TRUE(desc);
  MediaStreamComponent* audio_component = desc->AudioComponents()[0];
  MediaStreamComponent* video_component = desc->VideoComponents()[0];

  mock_dispatcher_host_.DoNotRunCallback();
  user_media_client_impl_->RequestUserMediaForTest();
  EXPECT_EQ(kRequestNotComplete, request_state());

  ASSERT_NO_FATAL_FAILURE(UnloadDocumentAndCloseDispatcherHost());
  EXPECT_EQ(kRequestFailed, request_state());
  EXPECT_EQ(blink::mojom::blink::MediaStreamRequestResult::
                FAILED_DUE_TO_SHUTDOWN_OTHER,
            user_media_processor_->error_reason());
  EXPECT_EQ(audio_component->GetReadyState(),
            MediaStreamSource::kReadyStateEnded);
  EXPECT_EQ(video_component->GetReadyState(),
            MediaStreamSource::kReadyStateEnded);
}

// A request that is queued behind the abandoned request must not be started,
// as it would otherwise be processed in the unloaded document.
// See crbug.com/598051360.
TEST_F(UserMediaClientTest,
       DispatcherHostDisconnectAfterUnloadDoesNotStartQueuedRequest) {
  mock_dispatcher_host_.DoNotRunCallback();
  user_media_client_impl_->RequestUserMediaForTest();
  user_media_client_impl_->RequestUserMediaForTest();
  // Only the first request has been started. The second one is queued.
  EXPECT_EQ(1, media_devices_dispatcher_.AudioInputCapabilitiesCounter());
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());

  // The call below returns when the thread is idle, so a queued request that
  // had been started would have queried the capabilities by then.
  ASSERT_NO_FATAL_FAILURE(UnloadDocumentAndCloseDispatcherHost());
  EXPECT_EQ(1, media_devices_dispatcher_.AudioInputCapabilitiesCounter());
}

// A request that fails before it is sent to the browser is rejected by a task
// that is posted when it fails. If the request is abandoned before that task
// runs, the task must leave it alone. Rejecting it would run script in the
// unloaded document, and the request would be failed a second time when the
// context is destroyed.
// See crbug.com/598051360.
TEST_F(UserMediaClientTest,
       DispatcherHostDisconnectAfterUnloadIgnoresRequestThatFailedEarlier) {
  static constexpr char kResultHistogram[] =
      "WebRTC.UserMediaRequest.GetUserMedia.DeviceCapture.Result4";

  ASSERT_NO_FATAL_FAILURE(UnloadDocument());

  // Close the connection, but do not let the processor notice yet. The request
  // below fails while `RequestUserMedia()` is on the stack, so the task that
  // rejects it is posted after the task that reports the disconnect.
  mock_dispatcher_host_.ResetReceiver();
  ASSERT_TRUE(user_media_processor_->IsDispatcherHostBoundForTesting());

  // Audio cannot be captured from a source of this kind, which the processor
  // finds out without asking the browser.
  blink::MockConstraintFactory factory;
  factory.basic().media_stream_source.SetExact(kMediaStreamSourceScreen);
  UserMediaRequest* request = UserMediaRequest::CreateForTesting(
      factory.CreateMediaConstraints(), MediaConstraints());
  base::HistogramTester histogram_tester;
  user_media_client_impl_->RequestUserMediaForTest(request);
  EXPECT_EQ(kRequestFailed, request_state());
  EXPECT_EQ(
      blink::mojom::blink::MediaStreamRequestResult::CONSTRAINT_NOT_SATISFIED,
      user_media_processor_->error_reason());
  EXPECT_FALSE(user_media_processor_->IsDispatcherHostBoundForTesting());
  histogram_tester.ExpectTotalCount(kResultHistogram, 0);

  // The request is finished once, when the context is destroyed.
  LoadNewDocumentInFrame();
  histogram_tester.ExpectUniqueSample(
      kResultHistogram,
      blink::mojom::blink::MediaStreamRequestResult::
          FAILED_DUE_TO_SHUTDOWN_USER_MEDIA_PROCESSOR_STOP_ALL_PROCESSING,
      1);
}

// A request that waits for its sources to start must not complete either once
// the connection of an unloaded document has been closed. This is the case of
// an audio source, which is a pending local source while it is starting.
// See crbug.com/598051360.
TEST_F(UserMediaClientTest,
       DispatcherHostDisconnectAfterUnloadIgnoresAudioSourceThatStartsLater) {
  user_media_processor_->HoldAudioSourceReady();
  user_media_client_impl_->RequestUserMediaForTest();
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
  EXPECT_EQ(kRequestNotComplete, request_state());

  ASSERT_NO_FATAL_FAILURE(UnloadDocumentAndCloseDispatcherHost());

  // The report of the audio source is handled by a task, so wait for a task
  // that is posted after it.
  StartMockedVideoSource(user_media_processor_);
  user_media_processor_->SignalHeldAudioSourceReady();
  base::RunLoop run_loop;
  blink::scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_EQ(kRequestNotComplete, request_state());
}

// Same as above, for a video source, which is a local source from the time it
// is created. The audio source of the request has started by the time the
// connection is closed, so the video source is the last one to report.
// See crbug.com/598051360.
TEST_F(UserMediaClientTest,
       DispatcherHostDisconnectAfterUnloadIgnoresVideoSourceThatStartsLater) {
  user_media_client_impl_->RequestUserMediaForTest();
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
  EXPECT_EQ(kRequestNotComplete, request_state());

  ASSERT_NO_FATAL_FAILURE(UnloadDocumentAndCloseDispatcherHost());

  StartMockedVideoSource(user_media_processor_);
  EXPECT_EQ(kRequestNotComplete, request_state());
}

// A window can be reused for the document that replaces its initial empty
// document. If the browser then closes the connection of the initial empty
// document, a request that is still waiting for a reply over it must fail,
// even though that document has been unloaded: the window is still in use, and
// the requests of the new document are queued behind the failed one.
// See crbug.com/598051360.
TEST_F(UserMediaClientTest,
       DispatcherHostDisconnectAfterDocumentIsReplacedFailsRequestInFlight) {
  mock_dispatcher_host_.DoNotRunCallback();
  user_media_client_impl_->RequestUserMediaForTest();
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
  EXPECT_EQ(kRequestNotComplete, request_state());

  LocalFrame& frame = dummy_page_holder_->GetFrame();
  LocalDOMWindow* const window = frame.DomWindow();
  Document* const initial_document = frame.GetDocument();
  initial_document->DispatchUnloadEvents(
      /*unload_timing_info=*/nullptr,
      /*will_commit_new_document_in_this_frame=*/true);
  ASSERT_TRUE(initial_document->UnloadStarted());
  frame.ForceSynchronousDocumentInstall(AtomicString("text/html"),
                                        *SharedBuffer::Create());
  ASSERT_EQ(frame.DomWindow(), window);
  ASSERT_NE(frame.GetDocument(), initial_document);

  mock_dispatcher_host_.ResetReceiver();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return request_state() == kRequestFailed; }));
  EXPECT_EQ(blink::mojom::blink::MediaStreamRequestResult::
                FAILED_DUE_TO_SHUTDOWN_OTHER,
            user_media_processor_->error_reason());
}

// A window can be reused for the document that replaces its initial empty
// document. A request made by the new document must not be sent over the
// connection that was bound for the initial empty document, even if the browser
// has not closed that connection yet.
TEST_F(UserMediaClientTest, RequestAfterDocumentIsReplacedUsesNewConnection) {
  MediaStreamDescriptor* desc = RequestLocalMediaStream();
  ASSERT_TRUE(desc);
  MediaStreamComponent* audio_component = desc->AudioComponents()[0];
  MediaStreamComponent* video_component = desc->VideoComponents()[0];
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());

  LocalFrame& frame = dummy_page_holder_->GetFrame();
  LocalDOMWindow* const window = frame.DomWindow();
  Document* const initial_document = frame.GetDocument();
  frame.ForceSynchronousDocumentInstall(AtomicString("text/html"),
                                        *SharedBuffer::Create());
  ASSERT_EQ(frame.DomWindow(), window);
  ASSERT_NE(frame.GetDocument(), initial_document);

  user_media_client_impl_->RequestUserMediaForTest();
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
  EXPECT_EQ(audio_component->GetReadyState(),
            MediaStreamSource::kReadyStateEnded);
  EXPECT_EQ(video_component->GetReadyState(),
            MediaStreamSource::kReadyStateEnded);
}

// This test what happens if stop is called on a track after the frame has
// been reloaded.
TEST_F(UserMediaClientTest, StopTrackAfterReload) {
  MediaStreamDescriptor* mixed_desc = RequestLocalMediaStream();
  EXPECT_EQ(1, mock_dispatcher_host_.request_stream_counter());
  LoadNewDocumentInFrame();
  WebHeap::CollectAllGarbageForTesting();
  EXPECT_EQ(1, mock_dispatcher_host_.stop_audio_device_counter());
  EXPECT_EQ(1, mock_dispatcher_host_.stop_video_device_counter());

  auto audio_components = mixed_desc->AudioComponents();
  MediaStreamTrackPlatform* audio_track = MediaStreamTrackPlatform::GetTrack(
      WebMediaStreamTrack(audio_components[0]));
  audio_track->Stop();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, mock_dispatcher_host_.stop_audio_device_counter());

  auto video_components = mixed_desc->VideoComponents();
  MediaStreamTrackPlatform* video_track = MediaStreamTrackPlatform::GetTrack(
      WebMediaStreamTrack(video_components[0]));
  video_track->Stop();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, mock_dispatcher_host_.stop_video_device_counter());
}

TEST_F(UserMediaClientTest, DefaultConstraintsPropagate) {
  UserMediaRequest* request = UserMediaRequest::CreateForTesting(
      CreateDefaultConstraints(), CreateDefaultConstraints());
  user_media_client_impl_->RequestUserMediaForTest(request);
  blink::AudioCaptureSettings audio_capture_settings =
      user_media_processor_->AudioSettings();
  blink::VideoCaptureSettings video_capture_settings =
      user_media_processor_->VideoSettings();
  user_media_client_impl_->CancelUserMediaRequest(request);

  // Check default values selected by the constraints algorithm.
  EXPECT_TRUE(audio_capture_settings.HasValue());
  EXPECT_EQ(media::AudioDeviceDescription::kDefaultDeviceId,
            audio_capture_settings.device_id());
  EXPECT_TRUE(audio_capture_settings.disable_local_echo());
  EXPECT_FALSE(audio_capture_settings.render_to_associated_sink());

  const blink::AudioProcessingProperties& properties =
      audio_capture_settings.audio_processing_properties();
  EXPECT_TRUE(EchoCanceller::From(properties, /*available_platform_effects=*/0)
                  .IsChromeProvided());
  EXPECT_TRUE(properties.auto_gain_control);
  EXPECT_TRUE(properties.noise_suppression);

  EXPECT_TRUE(video_capture_settings.HasValue());
  EXPECT_EQ(video_capture_settings.Width(),
            blink::MediaStreamVideoSource::kDefaultWidth);
  EXPECT_EQ(video_capture_settings.Height(),
            blink::MediaStreamVideoSource::kDefaultHeight);
  EXPECT_EQ(
      video_capture_settings.FrameRate(),
      static_cast<float>(blink::MediaStreamVideoSource::kDefaultFrameRate));
  EXPECT_EQ(video_capture_settings.ResolutionChangePolicy(),
            media::ResolutionChangePolicy::FIXED_RESOLUTION);
  EXPECT_FALSE(video_capture_settings.noise_reduction());
  EXPECT_FALSE(video_capture_settings.min_frame_rate().has_value());

  const blink::VideoTrackAdapterSettings& track_settings =
      video_capture_settings.track_adapter_settings();
  EXPECT_FALSE(track_settings.target_size().has_value());
  EXPECT_EQ(
      track_settings.min_aspect_ratio(),
      1.0 / static_cast<double>(blink::MediaStreamVideoSource::kDefaultHeight));
  EXPECT_EQ(track_settings.max_aspect_ratio(),
            static_cast<double>(blink::MediaStreamVideoSource::kDefaultWidth));
  EXPECT_EQ(track_settings.max_frame_rate(), std::nullopt);
}

TEST_F(UserMediaClientTest, DefaultTabCapturePropagate) {
  blink::MockConstraintFactory factory;
  factory.basic().media_stream_source.SetExact(kMediaStreamSourceTab);
  MediaConstraints audio_constraints = factory.CreateMediaConstraints();
  MediaConstraints video_constraints = factory.CreateMediaConstraints();
  UserMediaRequest* request =
      UserMediaRequest::CreateForTesting(audio_constraints, video_constraints);
  user_media_client_impl_->RequestUserMediaForTest(request);
  blink::AudioCaptureSettings audio_capture_settings =
      UserMediaProcessorForDisplayCapture()->AudioSettings();
  blink::VideoCaptureSettings video_capture_settings =
      UserMediaProcessorForDisplayCapture()->VideoSettings();
  user_media_client_impl_->CancelUserMediaRequest(request);

  // Check default values selected by the constraints algorithm.
  EXPECT_TRUE(audio_capture_settings.HasValue());
  EXPECT_EQ(std::string(), audio_capture_settings.device_id());
  EXPECT_TRUE(audio_capture_settings.disable_local_echo());
  EXPECT_FALSE(audio_capture_settings.render_to_associated_sink());

  const blink::AudioProcessingProperties& properties =
      audio_capture_settings.audio_processing_properties();
  EXPECT_FALSE(EchoCanceller::From(properties, /*available_platform_effects=*/0)
                   .IsEnabled());
  EXPECT_FALSE(properties.auto_gain_control);
  EXPECT_FALSE(properties.noise_suppression);

  EXPECT_TRUE(video_capture_settings.HasValue());
  EXPECT_EQ(video_capture_settings.Width(), blink::kDefaultScreenCastWidth);
  EXPECT_EQ(video_capture_settings.Height(), blink::kDefaultScreenCastHeight);
  EXPECT_EQ(video_capture_settings.FrameRate(),
            blink::kDefaultScreenCastFrameRate);
  EXPECT_EQ(video_capture_settings.ResolutionChangePolicy(),
            media::ResolutionChangePolicy::FIXED_RESOLUTION);
  EXPECT_FALSE(video_capture_settings.noise_reduction());
  EXPECT_FALSE(video_capture_settings.min_frame_rate().has_value());
  EXPECT_FALSE(video_capture_settings.max_frame_rate().has_value());

  const blink::VideoTrackAdapterSettings& track_settings =
      video_capture_settings.track_adapter_settings();
  EXPECT_EQ(track_settings.target_width(), blink::kDefaultScreenCastWidth);
  EXPECT_EQ(track_settings.target_height(), blink::kDefaultScreenCastHeight);
  EXPECT_EQ(track_settings.min_aspect_ratio(),
            1.0 / blink::kMaxScreenCastDimension);
  EXPECT_EQ(track_settings.max_aspect_ratio(), blink::kMaxScreenCastDimension);
  EXPECT_EQ(track_settings.max_frame_rate(), std::nullopt);
}

TEST_F(UserMediaClientTest, DefaultDesktopCapturePropagate) {
  blink::MockConstraintFactory factory;
  factory.basic().media_stream_source.SetExact(kMediaStreamSourceDesktop);
  MediaConstraints audio_constraints = factory.CreateMediaConstraints();
  MediaConstraints video_constraints = factory.CreateMediaConstraints();
  UserMediaRequest* request =
      UserMediaRequest::CreateForTesting(audio_constraints, video_constraints);
  user_media_client_impl_->RequestUserMediaForTest(request);
  blink::AudioCaptureSettings audio_capture_settings =
      UserMediaProcessorForDisplayCapture()->AudioSettings();
  blink::VideoCaptureSettings video_capture_settings =
      UserMediaProcessorForDisplayCapture()->VideoSettings();
  user_media_client_impl_->CancelUserMediaRequest(request);
  base::RunLoop().RunUntilIdle();

  // Check default values selected by the constraints algorithm.
  EXPECT_TRUE(audio_capture_settings.HasValue());
  EXPECT_EQ(std::string(), audio_capture_settings.device_id());
  EXPECT_FALSE(audio_capture_settings.disable_local_echo());
  EXPECT_FALSE(audio_capture_settings.render_to_associated_sink());

  const blink::AudioProcessingProperties& properties =
      audio_capture_settings.audio_processing_properties();
  EXPECT_FALSE(EchoCanceller::From(properties, /*available_platform_effects=*/0)
                   .IsEnabled());
  EXPECT_FALSE(properties.auto_gain_control);
  EXPECT_FALSE(properties.noise_suppression);

  EXPECT_TRUE(video_capture_settings.HasValue());
  EXPECT_EQ(video_capture_settings.Width(), blink::kDefaultScreenCastWidth);
  EXPECT_EQ(video_capture_settings.Height(), blink::kDefaultScreenCastHeight);
  EXPECT_EQ(video_capture_settings.FrameRate(),
            blink::kDefaultScreenCastFrameRate);
  EXPECT_EQ(video_capture_settings.ResolutionChangePolicy(),
            media::ResolutionChangePolicy::ANY_WITHIN_LIMIT);
  EXPECT_FALSE(video_capture_settings.noise_reduction());
  EXPECT_FALSE(video_capture_settings.min_frame_rate().has_value());
  EXPECT_FALSE(video_capture_settings.max_frame_rate().has_value());

  const blink::VideoTrackAdapterSettings& track_settings =
      video_capture_settings.track_adapter_settings();
  EXPECT_EQ(track_settings.target_width(), blink::kDefaultScreenCastWidth);
  EXPECT_EQ(track_settings.target_height(), blink::kDefaultScreenCastHeight);
  EXPECT_EQ(track_settings.min_aspect_ratio(),
            1.0 / blink::kMaxScreenCastDimension);
  EXPECT_EQ(track_settings.max_aspect_ratio(), blink::kMaxScreenCastDimension);
  EXPECT_EQ(track_settings.max_frame_rate(), std::nullopt);
}

TEST_F(UserMediaClientTest, NonDefaultAudioConstraintsPropagate) {
  mock_dispatcher_host_.DoNotRunCallback();

  blink::MockConstraintFactory factory;
  factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
  factory.basic().disable_local_echo.SetExact(true);
  factory.basic().render_to_associated_sink.SetExact(true);
  factory.basic().echo_cancellation.SetExactBoolean(false);
  MediaConstraints audio_constraints = factory.CreateMediaConstraints();
  // Request contains only audio
  UserMediaRequest* request =
      UserMediaRequest::CreateForTesting(audio_constraints, MediaConstraints());
  user_media_client_impl_->RequestUserMediaForTest(request);
  blink::AudioCaptureSettings audio_capture_settings =
      user_media_processor_->AudioSettings();
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_FUCHSIA)
  audio_capture_settings = user_media_processor_->EligibleAudioSettings()[0];
#endif

  blink::VideoCaptureSettings video_capture_settings =
      user_media_processor_->VideoSettings();
  user_media_client_impl_->CancelUserMediaRequest(request);

  EXPECT_FALSE(video_capture_settings.HasValue());

  EXPECT_TRUE(audio_capture_settings.HasValue());
  EXPECT_EQ(fake_ids_->audio_input_1.Ascii(),
            audio_capture_settings.device_id());
  EXPECT_TRUE(audio_capture_settings.disable_local_echo());
  EXPECT_TRUE(audio_capture_settings.render_to_associated_sink());

  const blink::AudioProcessingProperties& properties =
      audio_capture_settings.audio_processing_properties();
  EXPECT_FALSE(EchoCanceller::From(properties, /*available_platform_effects=*/0)
                   .IsEnabled());
  EXPECT_FALSE(properties.auto_gain_control);
  EXPECT_FALSE(properties.noise_suppression);
}

TEST_F(UserMediaClientTest, CreateWithMandatoryInvalidAudioDeviceId) {
  MediaConstraints audio_constraints =
      CreateDeviceConstraints(fake_ids_->invalid_device);
  UserMediaRequest* request =
      UserMediaRequest::CreateForTesting(audio_constraints, MediaConstraints());
  user_media_client_impl_->RequestUserMediaForTest(request);
  EXPECT_EQ(kRequestFailed, request_state());
}

TEST_F(UserMediaClientTest, CreateWithMandatoryInvalidVideoDeviceId) {
  MediaConstraints video_constraints =
      CreateDeviceConstraints(fake_ids_->invalid_device);
  UserMediaRequest* request =
      UserMediaRequest::CreateForTesting(MediaConstraints(), video_constraints);
  user_media_client_impl_->RequestUserMediaForTest(request);
  EXPECT_EQ(kRequestFailed, request_state());
}

TEST_F(UserMediaClientTest, CreateWithMandatoryValidDeviceIds) {
  MediaConstraints audio_constraints =
      CreateDeviceConstraints(fake_ids_->audio_input_1);
  MediaConstraints video_constraints =
      CreateDeviceConstraints(fake_ids_->video_input_1);
  TestValidRequestWithConstraints(audio_constraints, video_constraints,
                                  fake_ids_->audio_input_1,
                                  fake_ids_->video_input_1);
}

TEST_F(UserMediaClientTest, CreateWithBasicIdealValidDeviceId) {
  MediaConstraints audio_constraints =
      CreateDeviceConstraints(g_empty_string, fake_ids_->audio_input_1);
  MediaConstraints video_constraints =
      CreateDeviceConstraints(g_empty_string, fake_ids_->video_input_1);

  String expected_audio_device_id =
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_FUCHSIA)
      String(media::AudioDeviceDescription::kDefaultDeviceId);
#else
      fake_ids_->audio_input_1;
#endif

  TestValidRequestWithConstraints(audio_constraints, video_constraints,
                                  expected_audio_device_id,
                                  fake_ids_->video_input_1);
}

TEST_F(UserMediaClientTest, CreateWithAdvancedExactValidDeviceId) {
  MediaConstraints audio_constraints = CreateDeviceConstraints(
      g_empty_string, g_empty_string, fake_ids_->audio_input_1);
  MediaConstraints video_constraints = CreateDeviceConstraints(
      g_empty_string, g_empty_string, fake_ids_->video_input_1);

  String expected_audio_device_id =
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_FUCHSIA)
      String(media::AudioDeviceDescription::kDefaultDeviceId);
#else
      fake_ids_->audio_input_1;
#endif

  TestValidRequestWithConstraints(audio_constraints, video_constraints,
                                  expected_audio_device_id,
                                  fake_ids_->video_input_1);
}

TEST_F(UserMediaClientTest, CreateWithAllOptionalInvalidDeviceId) {
  MediaConstraints audio_constraints = CreateDeviceConstraints(
      g_empty_string, fake_ids_->invalid_device, fake_ids_->invalid_device);
  MediaConstraints video_constraints = CreateDeviceConstraints(
      g_empty_string, fake_ids_->invalid_device, fake_ids_->invalid_device);
  // MockMojoMediaStreamDispatcherHost uses empty string as default audio device
  // ID. MockMediaDevicesDispatcher uses the first device in the enumeration as
  // default audio or video device ID.
  String expected_audio_device_id =
      String(media::AudioDeviceDescription::kDefaultDeviceId);
  TestValidRequestWithConstraints(audio_constraints, video_constraints,
                                  expected_audio_device_id,
                                  fake_ids_->video_input_1);
}

TEST_F(UserMediaClientTest, CreateWithFacingModeUser) {
  MediaConstraints audio_constraints =
      CreateDeviceConstraints(fake_ids_->audio_input_1);
  MediaConstraints video_constraints = CreateFacingModeConstraints("user");
  // fake_ids_->video_input_1 has user facing mode.
  TestValidRequestWithConstraints(audio_constraints, video_constraints,
                                  fake_ids_->audio_input_1,
                                  fake_ids_->video_input_1);
}

TEST_F(UserMediaClientTest, CreateWithFacingModeEnvironment) {
  MediaConstraints audio_constraints =
      CreateDeviceConstraints(fake_ids_->audio_input_1);
  MediaConstraints video_constraints =
      CreateFacingModeConstraints("environment");
  // fake_ids_->video_input_2 has kEnvironment facing mode.
  TestValidRequestWithConstraints(audio_constraints, video_constraints,
                                  fake_ids_->audio_input_1,
                                  fake_ids_->video_input_2);
}

TEST_F(UserMediaClientTest, ApplyConstraintsVideoDeviceSingleTrack) {
  MediaStreamTrack* track = RequestLocalVideoTrack();
  MediaStreamComponent* component = track->Component();
  MediaStreamVideoTrack* platform_track =
      MediaStreamVideoTrack::From(component);
  blink::MediaStreamVideoSource* source = platform_track->source();
  CheckVideoSource(source, 0, 0, 0.0);

  media_devices_dispatcher_.SetVideoSource(source);

  // The following applyConstraint() request should force a source restart and
  // produce a video mode with 1024x768.
  ApplyConstraintsVideoMode(track, 1024, 768);
  CheckVideoSourceAndTrack(source, 1024, 768, 20.0, component, 1024, 768, 20.0);

  // The following applyConstraints() requests should not result in a source
  // restart since the only format supported by the mock MDDH that supports
  // 801x600 is the existing 1024x768 mode with downscaling.
  ApplyConstraintsVideoMode(track, 801, 600);
  CheckVideoSourceAndTrack(source, 1024, 768, 20.0, component, 801, 600, 20.0);

  // The following applyConstraints() requests should result in a source restart
  // since there is a native mode of 800x600 supported by the mock MDDH.
  ApplyConstraintsVideoMode(track, 800, 600);
  CheckVideoSourceAndTrack(source, 800, 600, 30.0, component, 800, 600, 30.0);

  // The following applyConstraints() requests should fail since the mock MDDH
  // does not have any mode that can produce 2000x2000.
  ApplyConstraintsVideoMode(track, 2000, 2000);
  CheckVideoSourceAndTrack(source, 800, 600, 30.0, component, 800, 600, 30.0);
}

TEST_F(UserMediaClientTest, CameraCaptureCapabilityHistograms) {
  // With two HD/FullHD capable devices.
  {
    base::HistogramTester histogram_tester;

    Vector<blink::mojom::blink::VideoInputDeviceCapabilitiesPtr> capabilities;
    // The first device supports 360p and 720p.
    blink::mojom::blink::VideoInputDeviceCapabilitiesPtr device1 =
        blink::mojom::blink::VideoInputDeviceCapabilities::New();
    device1->device_id = FakeDeviceIds::GetInstance()->video_input_1;
    device1->group_id = String("dummy1");
    device1->facing_mode = mojom::blink::FacingMode::kUser;
    device1->formats.push_back(media::VideoCaptureFormat(
        gfx::Size(640, 360), 30.0f, media::PIXEL_FORMAT_NV12));
    device1->formats.push_back(media::VideoCaptureFormat(
        gfx::Size(1280, 720), 30.0f, media::PIXEL_FORMAT_NV12));
    capabilities.push_back(std::move(device1));
    // The second device supports 480p and 1080p.
    blink::mojom::blink::VideoInputDeviceCapabilitiesPtr device2 =
        blink::mojom::blink::VideoInputDeviceCapabilities::New();
    device2->device_id = FakeDeviceIds::GetInstance()->video_input_2;
    device2->group_id = String("dummy2");
    device2->facing_mode = mojom::blink::FacingMode::kUser;
    device2->formats.push_back(media::VideoCaptureFormat(
        gfx::Size(640, 480), 30.0f, media::PIXEL_FORMAT_NV12));
    device2->formats.push_back(media::VideoCaptureFormat(
        gfx::Size(1920, 1080), 30.0f, media::PIXEL_FORMAT_NV12));
    capabilities.push_back(std::move(device2));
    media_devices_dispatcher_.SetVideoInputCapabilities(
        std::move(capabilities));

    // Perform getUserMedia() and verify one camera capability value per device.
    RequestLocalVideoTrack();
    histogram_tester.ExpectBucketCount(
        "Media.MediaDevices.GetUserMedia.CameraCaptureCapability",
        CameraCaptureCapability::kHdOrFullHd, 0);
    histogram_tester.ExpectBucketCount(
        "Media.MediaDevices.GetUserMedia.CameraCaptureCapability",
        CameraCaptureCapability::kHdOrFullHd_360p, 1);
    histogram_tester.ExpectBucketCount(
        "Media.MediaDevices.GetUserMedia.CameraCaptureCapability",
        CameraCaptureCapability::kHdOrFullHd_480p, 1);
    histogram_tester.ExpectBucketCount(
        "Media.MediaDevices.GetUserMedia.CameraCaptureCapability",
        CameraCaptureCapability::kHdOrFullHd_360p_480p, 0);
    histogram_tester.ExpectBucketCount(
        "Media.MediaDevices.GetUserMedia.CameraCaptureCapability",
        CameraCaptureCapability::kHdAndFullHdMissing, 0);
  }

  // With three devices: No HD, HD with both 360p and 480p, and HD with neither.
  {
    base::HistogramTester histogram_tester;

    Vector<blink::mojom::blink::VideoInputDeviceCapabilitiesPtr> capabilities;
    // The first device supports 360p and 480p.
    blink::mojom::blink::VideoInputDeviceCapabilitiesPtr device1 =
        blink::mojom::blink::VideoInputDeviceCapabilities::New();
    device1->device_id = FakeDeviceIds::GetInstance()->video_input_1;
    device1->group_id = String("dummy1");
    device1->facing_mode = mojom::blink::FacingMode::kUser;
    device1->formats.push_back(media::VideoCaptureFormat(
        gfx::Size(640, 360), 30.0f, media::PIXEL_FORMAT_NV12));
    device1->formats.push_back(media::VideoCaptureFormat(
        gfx::Size(640, 480), 30.0f, media::PIXEL_FORMAT_NV12));
    capabilities.push_back(std::move(device1));
    // The second device supports 360p, 480p and 720p.
    blink::mojom::blink::VideoInputDeviceCapabilitiesPtr device2 =
        blink::mojom::blink::VideoInputDeviceCapabilities::New();
    device2->device_id = FakeDeviceIds::GetInstance()->video_input_2;
    device2->group_id = String("dummy2");
    device2->facing_mode = mojom::blink::FacingMode::kUser;
    device2->formats.push_back(media::VideoCaptureFormat(
        gfx::Size(640, 360), 30.0f, media::PIXEL_FORMAT_NV12));
    device2->formats.push_back(media::VideoCaptureFormat(
        gfx::Size(640, 480), 30.0f, media::PIXEL_FORMAT_NV12));
    device2->formats.push_back(media::VideoCaptureFormat(
        gfx::Size(1280, 720), 30.0f, media::PIXEL_FORMAT_NV12));
    capabilities.push_back(std::move(device2));
    // The third device supports 720p and 1080p.
    blink::mojom::blink::VideoInputDeviceCapabilitiesPtr device3 =
        blink::mojom::blink::VideoInputDeviceCapabilities::New();
    device3->device_id = FakeDeviceIds::GetInstance()->video_input_3;
    device3->group_id = String("dummy3");
    device3->facing_mode = mojom::blink::FacingMode::kUser;
    device3->formats.push_back(media::VideoCaptureFormat(
        gfx::Size(1280, 720), 30.0f, media::PIXEL_FORMAT_NV12));
    device3->formats.push_back(media::VideoCaptureFormat(
        gfx::Size(1920, 1080), 30.0f, media::PIXEL_FORMAT_NV12));
    capabilities.push_back(std::move(device3));
    media_devices_dispatcher_.SetVideoInputCapabilities(
        std::move(capabilities));

    // Perform getUserMedia() and verify one camera capability value per device.
    RequestLocalVideoTrack();
    histogram_tester.ExpectBucketCount(
        "Media.MediaDevices.GetUserMedia.CameraCaptureCapability",
        CameraCaptureCapability::kHdOrFullHd, 1);
    histogram_tester.ExpectBucketCount(
        "Media.MediaDevices.GetUserMedia.CameraCaptureCapability",
        CameraCaptureCapability::kHdOrFullHd_360p, 0);
    histogram_tester.ExpectBucketCount(
        "Media.MediaDevices.GetUserMedia.CameraCaptureCapability",
        CameraCaptureCapability::kHdOrFullHd_480p, 0);
    histogram_tester.ExpectBucketCount(
        "Media.MediaDevices.GetUserMedia.CameraCaptureCapability",
        CameraCaptureCapability::kHdOrFullHd_360p_480p, 1);
    histogram_tester.ExpectBucketCount(
        "Media.MediaDevices.GetUserMedia.CameraCaptureCapability",
        CameraCaptureCapability::kHdAndFullHdMissing, 1);
  }
}

TEST_F(UserMediaClientTest, ApplyConstraintsVideoDeviceTwoTracks) {
  MediaStreamTrack* track = RequestLocalVideoTrack();
  MediaStreamComponent* component = track->Component();
  MockMediaStreamVideoCapturerSource* source =
      user_media_processor_->last_created_video_source();
  CheckVideoSource(source, 0, 0, 0.0);
  media_devices_dispatcher_.SetVideoSource(source);

  // Switch the source and track to 1024x768@20Hz.
  ApplyConstraintsVideoMode(track, 1024, 768);
  CheckVideoSourceAndTrack(source, 1024, 768, 20.0, component, 1024, 768, 20.0);

  // Create a new track and verify that it uses the same source and that the
  // source's format did not change. The new track uses the same format as the
  // source by default.
  MediaStreamTrack* track2 = RequestLocalVideoTrack();
  MediaStreamComponent* component2 = track2->Component();
  CheckVideoSourceAndTrack(source, 1024, 768, 20.0, component2, 1024, 768,
                           20.0);

  // Use applyConstraints() to change the first track to 800x600 and verify
  // that the source is not reconfigured. Downscaling is used instead because
  // there is more than one track using the source. The second track is left
  // unmodified.
  ApplyConstraintsVideoMode(track, 800, 600);
  CheckVideoSourceAndTrack(source, 1024, 768, 20.0, component, 800, 600, 20.0);
  CheckVideoSourceAndTrack(source, 1024, 768, 20.0, component2, 1024, 768,
                           20.0);

  // Try to use applyConstraints() to change the first track to 800x600@30Hz.
  // It fails, because the source is open in native 20Hz mode and it does not
  // support reconfiguration when more than one track is connected.
  // TODO(guidou): Allow reconfiguring sources with more than one track.
  // https://crbug.com/768205.
  ApplyConstraintsVideoMode(track, 800, 600, 30.0);
  CheckVideoSourceAndTrack(source, 1024, 768, 20.0, component, 800, 600, 20.0);
  CheckVideoSourceAndTrack(source, 1024, 768, 20.0, component2, 1024, 768,
                           20.0);

  // Try to use applyConstraints() to change the first track to 800x600@30Hz.
  // after stopping the second track. In this case, the source is left with a
  // single track and it supports reconfiguration to the requested mode.
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  ApplyConstraintsVideoMode(track, 800, 600, 30.0);
  CheckVideoSourceAndTrack(source, 800, 600, 30.0, component, 800, 600, 30.0);
}

TEST_F(UserMediaClientTest, ApplyConstraintsVideoDeviceFailsToStopForRestart) {
  MediaStreamTrack* track = RequestLocalVideoTrack();
  MediaStreamComponent* component = track->Component();
  MockMediaStreamVideoCapturerSource* source =
      user_media_processor_->last_created_video_source();
  CheckVideoSource(source, 0, 0, 0.0);
  media_devices_dispatcher_.SetVideoSource(source);

  // Switch the source and track to 1024x768@20Hz.
  ApplyConstraintsVideoMode(track, 1024, 768);
  CheckVideoSourceAndTrack(source, 1024, 768, 20.0, component, 1024, 768, 20.0);

  // Try to switch the source and track to 640x480. Since the source cannot
  // stop for restart, downscaling is used for the track.
  source->DisableStopForRestart();
  ApplyConstraintsVideoMode(track, 640, 480);
  CheckVideoSourceAndTrack(source, 1024, 768, 20.0, component, 640, 480, 20.0);
}

TEST_F(UserMediaClientTest,
       ApplyConstraintsVideoDeviceFailsToRestartAfterStop) {
  MediaStreamTrack* track = RequestLocalVideoTrack();
  MediaStreamComponent* component = track->Component();
  MockMediaStreamVideoCapturerSource* source =
      user_media_processor_->last_created_video_source();
  CheckVideoSource(source, 0, 0, 0.0);
  media_devices_dispatcher_.SetVideoSource(source);

  // Switch the source and track to 1024x768.
  ApplyConstraintsVideoMode(track, 1024, 768);
  CheckVideoSourceAndTrack(source, 1024, 768, 20.0, component, 1024, 768, 20.0);

  // Try to switch the source and track to 640x480. Since the source cannot
  // restart, source and track are stopped.
  source->DisableRestart();
  ApplyConstraintsVideoMode(track, 640, 480);

  EXPECT_EQ(component->GetReadyState(), MediaStreamSource::kReadyStateEnded);
  EXPECT_FALSE(source->IsRunning());
}

TEST_F(UserMediaClientTest, ApplyConstraintsVideoDeviceStopped) {
  MediaStreamTrack* track = RequestLocalVideoTrack();
  MediaStreamComponent* component = track->Component();
  MockMediaStreamVideoCapturerSource* source =
      user_media_processor_->last_created_video_source();
  CheckVideoSource(source, 0, 0, 0.0);
  media_devices_dispatcher_.SetVideoSource(source);

  // Switch the source and track to 1024x768.
  ApplyConstraintsVideoMode(track, 1024, 768);
  CheckVideoSourceAndTrack(source, 1024, 768, 20.0, component, 1024, 768, 20.0);

  // Try to switch the source and track to 640x480 after stopping the track.
  MediaStreamTrackPlatform* platform_track =
      MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component));
  platform_track->Stop();
  EXPECT_EQ(component->GetReadyState(), MediaStreamSource::kReadyStateEnded);
  EXPECT_FALSE(source->IsRunning());
  {
    MediaStreamTrackPlatform::Settings settings;
    platform_track->GetSettings(settings);
    EXPECT_EQ(settings.width, -1);
    EXPECT_EQ(settings.height, -1);
    EXPECT_EQ(settings.frame_rate, -1.0);
  }

  ApplyConstraintsVideoMode(track, 640, 480);
  EXPECT_EQ(component->GetReadyState(), MediaStreamSource::kReadyStateEnded);
  EXPECT_FALSE(source->IsRunning());
  {
    MediaStreamTrackPlatform::Settings settings;
    platform_track->GetSettings(settings);
    EXPECT_EQ(settings.width, -1);
    EXPECT_EQ(settings.height, -1);
    EXPECT_EQ(settings.frame_rate, -1.0);
  }
}

// These tests check that the associated output device id is
// set according to the renderToAssociatedSink constrainable property.
TEST_F(UserMediaClientTest,
       RenderToAssociatedSinkTrueAssociatedOutputDeviceId) {
  MediaStreamComponent* component =
      RequestLocalAudioTrackWithAssociatedSink(true);
  MediaStreamAudioSource* source =
      MediaStreamAudioSource::From(component->Source());
  EXPECT_TRUE(source->device().matched_output_device_id);
}

TEST_F(UserMediaClientTest,
       RenderToAssociatedSinkFalseAssociatedOutputDeviceId) {
  MediaStreamComponent* component =
      RequestLocalAudioTrackWithAssociatedSink(false);
  MediaStreamAudioSource* source =
      MediaStreamAudioSource::From(component->Source());
  EXPECT_FALSE(source->device().matched_output_device_id);
}

TEST_F(UserMediaClientTest, IsCapturing) {
  EXPECT_FALSE(user_media_client_impl_->IsCapturing());
  MediaStreamDescriptor* descriptor = RequestLocalMediaStream();
  EXPECT_TRUE(user_media_client_impl_->IsCapturing());

  user_media_client_impl_->StopTrack(descriptor->AudioComponents()[0]);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(user_media_client_impl_->IsCapturing());

  user_media_client_impl_->StopTrack(descriptor->VideoComponents()[0]);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(user_media_client_impl_->IsCapturing());
}

TEST_F(UserMediaClientTest, DesktopCaptureChangeSource) {
  blink::MockConstraintFactory factory;
  factory.basic().media_stream_source.SetExact(
      blink::WebString::FromAscii(blink::kMediaStreamSourceDesktop));
  MediaConstraints audio_constraints = factory.CreateMediaConstraints();
  MediaConstraints video_constraints = factory.CreateMediaConstraints();
  UserMediaRequest* request =
      UserMediaRequest::CreateForTesting(audio_constraints, video_constraints);
  user_media_client_impl_->RequestUserMediaForTest(request);

  // Test changing video source.
  MockMediaStreamVideoCapturerSource* video_source =
      UserMediaProcessorForDisplayCapture()->last_created_video_source();
  blink::MediaStreamDevice fake_video_device(
      blink::mojom::blink::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE,
      fake_ids_->video_input_1.Ascii(), "Fake Video Device");
  EXPECT_CALL(*video_source, EnsureSourceIsStopped());
  UserMediaProcessorForDisplayCapture()->OnDeviceChanged(video_source->device(),
                                                         fake_video_device);

  // Test changing audio source.
  MockLocalMediaStreamAudioSource* audio_source =
      UserMediaProcessorForDisplayCapture()->last_created_local_audio_source();
  EXPECT_NE(audio_source, nullptr);
  blink::MediaStreamDevice fake_audio_device(
      blink::mojom::blink::MediaStreamType::GUM_DESKTOP_AUDIO_CAPTURE,
      fake_ids_->video_input_1.Ascii(), "Fake Audio Device");
  EXPECT_CALL(*audio_source, EnsureSourceIsStopped()).Times(2);
  UserMediaProcessorForDisplayCapture()->OnDeviceChanged(audio_source->device(),
                                                         fake_audio_device);

  user_media_client_impl_->CancelUserMediaRequest(request);
  base::RunLoop().RunUntilIdle();
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
TEST_F(UserMediaClientTest, DesktopCaptureChangeSourceTriggersZoomChange) {
  MediaStreamTrackImpl* track = RequestLocalVideoTrack();
  // Initial zoom level is not set.
  EXPECT_EQ(track->GetZoomLevelForTesting(), std::nullopt);

  blink::MediaStreamDevice fake_video_device(
      blink::mojom::blink::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE,
      fake_ids_->video_input_1.Ascii(), "Fake Video Device");
  fake_video_device.display_media_info =
      media::mojom::DisplayMediaInformation::New();
  fake_video_device.display_media_info->initial_zoom_level = 125;

  MockMediaStreamVideoCapturerSource* video_source =
      UserMediaProcessorForDeviceCapture()->last_created_video_source();
  EXPECT_CALL(*video_source, EnsureSourceIsStopped());
  UserMediaProcessorForDeviceCapture()->OnDeviceChanged(*track->device(),
                                                        fake_video_device);
  EXPECT_EQ(track->GetZoomLevelForTesting(), 125);
}
#endif

TEST_F(UserMediaClientTest, DesktopCaptureChangeSourceWithoutAudio) {
  blink::MockConstraintFactory factory;
  factory.basic().media_stream_source.SetExact(kMediaStreamSourceDesktop);
  MediaConstraints audio_constraints = factory.CreateMediaConstraints();
  MediaConstraints video_constraints = factory.CreateMediaConstraints();
  UserMediaRequest* request =
      UserMediaRequest::CreateForTesting(audio_constraints, video_constraints);
  user_media_client_impl_->RequestUserMediaForTest(request);
  EXPECT_NE(
      std::nullopt,
      MediaStreamDispatcherHostForDisplayCapture().devices().audio_device);
  EXPECT_NE(
      std::nullopt,
      MediaStreamDispatcherHostForDisplayCapture().devices().video_device);

  // If the new desktop capture source doesn't have audio, the previous audio
  // device should be stopped. Here |EnsureSourceIsStopped()| should be called
  // only once by |OnDeviceChanged()|.
  MockLocalMediaStreamAudioSource* audio_source =
      UserMediaProcessorForDisplayCapture()->last_created_local_audio_source();
  EXPECT_NE(audio_source, nullptr);
  EXPECT_CALL(*audio_source, EnsureSourceIsStopped()).Times(1);
  blink::MediaStreamDevice fake_audio_device(
      blink::mojom::blink::MediaStreamType::NO_SERVICE, "", "");
  UserMediaProcessorForDisplayCapture()->OnDeviceChanged(audio_source->device(),
                                                         fake_audio_device);
  base::RunLoop().RunUntilIdle();

  Mock::VerifyAndClearExpectations(audio_source);
  EXPECT_CALL(*audio_source, EnsureSourceIsStopped()).Times(0);
  user_media_client_impl_->CancelUserMediaRequest(request);
  base::RunLoop().RunUntilIdle();
}

// This test what happens if a display audio source fail to initialize due to no
// system permissions. The default behavior is that this should be ignored and
// result in an audio track with readyState:ended.
TEST_F(UserMediaClientTest, DesktopCaptureIgnoreAudioSystemPermission) {
  display_user_media_processor_->SetAudioSourceCreationStatus(
      SourceCreationStatus::kFailedSystemPermissionError);

  user_media_client_impl_->RequestUserMediaForTest(/*is_user_media=*/false);
  StartMockedVideoSource(display_user_media_processor_);
  EXPECT_EQ(kRequestSucceeded, request_state());

  MediaStreamDescriptor* desc =
      display_user_media_processor_->last_generated_descriptor();
  auto audio_components = desc->AudioComponents();
  auto video_components = desc->VideoComponents();

  EXPECT_EQ(1u, audio_components.size());
  EXPECT_EQ(1u, video_components.size());
  EXPECT_EQ(audio_components[0]->GetReadyState(),
            MediaStreamSource::kReadyStateEnded);
  EXPECT_EQ(video_components[0]->GetReadyState(),
            MediaStreamSource::kReadyStateLive);
  blink::WebHeap::CollectAllGarbageForTesting();
}

TEST_F(UserMediaClientTest, PanConstraintRequestPanTiltZoomPermission) {
  EXPECT_FALSE(UserMediaProcessor::IsPanTiltZoomPermissionRequested(
      CreateDefaultConstraints()));

  blink::MockConstraintFactory basic_factory;
  basic_factory.basic().pan.SetIsPresent(true);
  EXPECT_TRUE(UserMediaProcessor::IsPanTiltZoomPermissionRequested(
      basic_factory.CreateMediaConstraints()));

  blink::MockConstraintFactory advanced_factory;
  auto& exact_advanced = advanced_factory.AddAdvanced();
  exact_advanced.pan.SetIsPresent(true);
  EXPECT_TRUE(UserMediaProcessor::IsPanTiltZoomPermissionRequested(
      advanced_factory.CreateMediaConstraints()));
}

TEST_F(UserMediaClientTest, TiltConstraintRequestPanTiltZoomPermission) {
  EXPECT_FALSE(UserMediaProcessor::IsPanTiltZoomPermissionRequested(
      CreateDefaultConstraints()));

  blink::MockConstraintFactory basic_factory;
  basic_factory.basic().tilt.SetIsPresent(true);
  EXPECT_TRUE(UserMediaProcessor::IsPanTiltZoomPermissionRequested(
      basic_factory.CreateMediaConstraints()));

  blink::MockConstraintFactory advanced_factory;
  auto& exact_advanced = advanced_factory.AddAdvanced();
  exact_advanced.tilt.SetIsPresent(true);
  EXPECT_TRUE(UserMediaProcessor::IsPanTiltZoomPermissionRequested(
      advanced_factory.CreateMediaConstraints()));
}

TEST_F(UserMediaClientTest, ZoomConstraintRequestPanTiltZoomPermission) {
  EXPECT_FALSE(UserMediaProcessor::IsPanTiltZoomPermissionRequested(
      CreateDefaultConstraints()));

  blink::MockConstraintFactory basic_factory;
  basic_factory.basic().zoom.SetIsPresent(true);
  EXPECT_TRUE(UserMediaProcessor::IsPanTiltZoomPermissionRequested(
      basic_factory.CreateMediaConstraints()));

  blink::MockConstraintFactory advanced_factory;
  auto& exact_advanced = advanced_factory.AddAdvanced();
  exact_advanced.zoom.SetIsPresent(true);
  EXPECT_TRUE(UserMediaProcessor::IsPanTiltZoomPermissionRequested(
      advanced_factory.CreateMediaConstraints()));
}

TEST_F(UserMediaClientTest, MultiDeviceOnStreamsGenerated) {
  const size_t devices_count = 5u;
  const int32_t request_id = 0;
  std::unique_ptr<blink::MediaDevicesDispatcherHostMock>
      media_devices_dispatcher_host_mock =
          std::make_unique<blink::MediaDevicesDispatcherHostMock>();
  blink::Member<blink::UserMediaRequest> user_media_request =
      blink::UserMediaRequest::CreateForTesting(CreateDefaultConstraints(),
                                                CreateDefaultConstraints());
  user_media_request->set_request_id(request_id);
  user_media_processor_->ProcessRequest(user_media_request, base::DoNothing());
  user_media_processor_->media_devices_dispatcher_cb_ =
      base::BindLambdaForTesting(
          [&media_devices_dispatcher_host_mock]()
              -> blink::mojom::blink::MediaDevicesDispatcherHost* {
            return media_devices_dispatcher_host_mock.get();
          });

  blink::mojom::blink::StreamDevicesSetPtr stream_devices_set =
      blink::mojom::blink::StreamDevicesSet::New();
  for (size_t stream_index = 0; stream_index < devices_count; ++stream_index) {
    stream_devices_set->stream_devices.emplace_back(
        blink::mojom::blink::StreamDevices::New(std::nullopt,
                                                blink::MediaStreamDevice()));
  }
  user_media_processor_->OnStreamsGenerated(
      request_id, blink::mojom::MediaStreamRequestResult::OK, "",
      std::move(stream_devices_set), /*pan_tilt_zoom_allowed=*/false);
  base::RunLoop run_loop;
  DCHECK_EQ(devices_count, media_devices_dispatcher_host_mock->devices_count());
}

TEST_F(UserMediaClientTest, CreateWithEchoCancellationModeBrowserDecides) {
  MediaStreamTrack* track = RequestLocalAudioTrackWithEchoCancellationMode(
      EchoCancellationMode::kBrowserDecides);
  V8UnionBooleanOrString* echo_cancellation =
      track->getSettings()->echoCancellation();
  ASSERT_TRUE(echo_cancellation);
  ASSERT_TRUE(echo_cancellation->IsBoolean());
  EXPECT_TRUE(echo_cancellation->GetAsBoolean());
}

TEST_F(UserMediaClientTest, CreateWithEchoCancellationModeDisabled) {
  MediaStreamTrack* track = RequestLocalAudioTrackWithEchoCancellationMode(
      EchoCancellationMode::kDisabled);
  V8UnionBooleanOrString* echo_cancellation =
      track->getSettings()->echoCancellation();
  ASSERT_TRUE(echo_cancellation);
  ASSERT_TRUE(echo_cancellation->IsBoolean());
  EXPECT_FALSE(echo_cancellation->GetAsBoolean());
}

TEST_F(UserMediaClientTest, CreateWithEchoCancellationModeAll) {
  MediaStreamTrack* track = RequestLocalAudioTrackWithEchoCancellationMode(
      EchoCancellationMode::kAll);
  V8UnionBooleanOrString* echo_cancellation =
      track->getSettings()->echoCancellation();
  ASSERT_TRUE(echo_cancellation);
  ASSERT_TRUE(echo_cancellation->IsString());
  EXPECT_EQ(echo_cancellation->GetAsString(), "all");
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
TEST_F(UserMediaClientTest, CreateWithEchoCancellationModeRemoteOnly) {
  MediaStreamTrack* track = RequestLocalAudioTrackWithEchoCancellationMode(
      EchoCancellationMode::kRemoteOnly);
  V8UnionBooleanOrString* echo_cancellation =
      track->getSettings()->echoCancellation();
  ASSERT_TRUE(echo_cancellation);
  ASSERT_TRUE(echo_cancellation->IsString());
  EXPECT_EQ(echo_cancellation->GetAsString(), "remote-only");
}
#endif

TEST_F(UserMediaClientTest,
       EchoCancellationModeTrackCapabilitiesWithSystemWideSupport) {
  mock_dispatcher_host_.SetAudioDeviceEffects(
      media::AudioParameters::PlatformEffectsMask::ECHO_CANCELLER);
  MediaStreamTrack* track = RequestLocalAudioTrackWithEchoCancellationMode(
      EchoCancellationMode::kBrowserDecides);
  ASSERT_TRUE(track->getCapabilities()->hasEchoCancellation());
  const auto& echo_cancellation_capabilities =
      track->getCapabilities()->echoCancellation();
  Vector<EchoCancellationMode> echo_cancellation_modes;
  for (auto& mode : echo_cancellation_capabilities) {
    std::optional<EchoCancellationMode> ec_mode = ToEchoCancellationMode(mode);
    ASSERT_TRUE(ec_mode.has_value());
    echo_cancellation_modes.push_back(*ec_mode);
  }
  EXPECT_THAT(
      echo_cancellation_modes,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
      testing::UnorderedElementsAre(EchoCancellationMode::kDisabled,
                                    EchoCancellationMode::kBrowserDecides,
                                    EchoCancellationMode::kAll)
#else
      testing::UnorderedElementsAre(EchoCancellationMode::kDisabled,
                                    EchoCancellationMode::kBrowserDecides,
                                    EchoCancellationMode::kRemoteOnly,
                                    EchoCancellationMode::kAll)
#endif
  );
}

TEST_F(UserMediaClientTest,
       EchoCancellationModeTrackCapabilitiesWithoutSystemWideSupport) {
  mock_dispatcher_host_.SetAudioDeviceEffects(
      media::AudioParameters::PlatformEffectsMask::NO_EFFECTS);
  MediaStreamTrack* track = RequestLocalAudioTrackWithEchoCancellationMode(
      EchoCancellationMode::kBrowserDecides);
  ASSERT_TRUE(track->getCapabilities()->hasEchoCancellation());
  const auto& echo_cancellation_capabilities =
      track->getCapabilities()->echoCancellation();
  Vector<EchoCancellationMode> echo_cancellation_modes;
  for (auto& mode : echo_cancellation_capabilities) {
    std::optional<EchoCancellationMode> ec_mode = ToEchoCancellationMode(mode);
    ASSERT_TRUE(ec_mode.has_value());
    echo_cancellation_modes.push_back(*ec_mode);
  }

  Vector<EchoCancellationMode> expected_echo_cancellation_modes = {
      EchoCancellationMode::kDisabled, EchoCancellationMode::kBrowserDecides};
#if !(BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS))
  expected_echo_cancellation_modes.push_back(EchoCancellationMode::kRemoteOnly);
#endif
  if (media::IsSystemLoopbackAsAecReferenceEnabled()) {
    // If loopback AEC is available it can be used to provide
    // EchoCancellationMode::kAll despite lack of platform AEC support.
    expected_echo_cancellation_modes.push_back(EchoCancellationMode::kAll);
  }
  EXPECT_THAT(echo_cancellation_modes, testing::UnorderedElementsAreArray(
                                           expected_echo_cancellation_modes));
}

TEST_F(UserMediaClientTest, RestrictOwnAudioTrackCapabilities) {
  ScopedRestrictOwnAudioForTest enable_restrict_own_audio(true);
  MediaStreamTrack* track = RequestAudioTrackWithRestrictOwnAudio();
  ASSERT_TRUE(track);
  ASSERT_TRUE(track->getCapabilities()->hasRestrictOwnAudio());
  Vector<bool> restrict_own_audio_capabilities =
      track->getCapabilities()->restrictOwnAudio();
  EXPECT_TRUE(std::ranges::contains(restrict_own_audio_capabilities, false));
  EXPECT_EQ(std::ranges::contains(restrict_own_audio_capabilities, true),
            media::IsRestrictOwnAudioSupported());
}

TEST_F(UserMediaClientTest,
       VoiceIsolationCapabilitiesContainsOnlyFalseWhenNotSupported) {
#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
#endif

  blink::MockConstraintFactory constraint_factory;
  constraint_factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
  UserMediaRequest* user_media_request = UserMediaRequest::CreateForTesting(
      constraint_factory.CreateMediaConstraints(), MediaConstraints());
  user_media_client_impl_->RequestUserMediaForTest(user_media_request);
  ASSERT_EQ(kRequestSucceeded, request_state());
  MediaStreamDescriptor* desc =
      user_media_processor_->last_generated_descriptor();
  MediaStreamTrack* track = MakeGarbageCollected<MediaStreamTrackImpl>(
      /*execution_context=*/nullptr, desc->AudioComponents()[0]);

  EXPECT_TRUE(track->getCapabilities()->hasVoiceIsolation());
  Vector<bool> voice_isolation_capabilities =
      track->getCapabilities()->voiceIsolation();
  EXPECT_TRUE(std::ranges::contains(voice_isolation_capabilities, false));
  EXPECT_FALSE(std::ranges::contains(voice_isolation_capabilities, true));

  blink::MediaStreamTrackPlatform::GetTrack(
      WebMediaStreamTrack(desc->AudioComponents()[0]))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
TEST_F(UserMediaClientTest,
       VoiceIsolationCapabilitiesContainsTrueAndFalseWhenSupportedAndEnabled) {
#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
#endif
  SetVoiceIsolationSupport(true);

  MediaStreamTrack* track = RequestLocalAudioTrackWithVoiceIsolationExact(true);
  ASSERT_TRUE(track);

  EXPECT_TRUE(track->getCapabilities()->hasVoiceIsolation());
  Vector<bool> voice_isolation_capabilities =
      track->getCapabilities()->voiceIsolation();
  EXPECT_TRUE(std::ranges::contains(voice_isolation_capabilities, false));
  EXPECT_TRUE(std::ranges::contains(voice_isolation_capabilities, true));

  blink::MediaStreamTrackPlatform::GetTrack(
      WebMediaStreamTrack(track->Component()))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
TEST_F(UserMediaClientTest,
       VoiceIsolationCapabilitiesOnlyFalseWhenStartedWithoutVoiceIsolation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  SetVoiceIsolationSupport(true);

  for (std::optional<bool> voice_isolation_exact :
       {std::optional<bool>(std::nullopt), std::optional<bool>(false)}) {
    MediaStreamTrack* track =
        RequestLocalAudioTrackWithVoiceIsolationExact(voice_isolation_exact);
    ASSERT_TRUE(track);

    EXPECT_TRUE(track->getCapabilities()->hasVoiceIsolation());
    Vector<bool> voice_isolation_capabilities =
        track->getCapabilities()->voiceIsolation();
    EXPECT_TRUE(std::ranges::contains(voice_isolation_capabilities, false));
    EXPECT_FALSE(std::ranges::contains(voice_isolation_capabilities, true));

    blink::MediaStreamTrackPlatform::GetTrack(
        WebMediaStreamTrack(track->Component()))
        ->Stop();
    blink::WebHeap::CollectGarbageForTesting();
  }
}
#endif  // BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)

TEST_F(UserMediaClientTest,
       ApplyConstraintsAudioDeviceClonedTrackVoiceIsolation) {
#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
#endif
  SetVoiceIsolationSupport(true);

  // 1. Request Track 1 with voiceIsolation = true exact.
  MediaStreamTrack* track1 =
      RequestLocalAudioTrackWithVoiceIsolationExact(true);
  ASSERT_TRUE(track1);
  MediaStreamComponent* component1 = track1->Component();
  MediaStreamAudioTrack* platform_track1 =
      MediaStreamAudioTrack::From(component1);
  EXPECT_EQ(platform_track1->VoiceIsolationExactConstraint(), true);
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), true);

  // 2. Clone Track 1.
  MediaStreamTrack* track2 = track1->clone(nullptr);
  ASSERT_TRUE(track2);
  MediaStreamComponent* component2 = track2->Component();
  MediaStreamAudioTrack* platform_track2 =
      MediaStreamAudioTrack::From(component2);
  EXPECT_FALSE(platform_track2->VoiceIsolationExactConstraint().has_value());
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), true);
  ASSERT_TRUE(track2->getSettings()->hasVoiceIsolation());
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), true);

  // Verify they share the same source.
  MediaStreamAudioSource* source =
      MediaStreamAudioSource::From(component1->Source());
  EXPECT_EQ(source, MediaStreamAudioSource::From(component2->Source()));

  EXPECT_TRUE(track1->getCapabilities()->hasVoiceIsolation());
  Vector<bool> voice_isolation_capabilities1 =
      track1->getCapabilities()->voiceIsolation();
  EXPECT_TRUE(std::ranges::contains(voice_isolation_capabilities1, false));
  EXPECT_TRUE(std::ranges::contains(voice_isolation_capabilities1, true));
  EXPECT_TRUE(track2->getCapabilities()->hasVoiceIsolation());
  Vector<bool> voice_isolation_capabilities2 =
      track2->getCapabilities()->voiceIsolation();
  EXPECT_TRUE(std::ranges::contains(voice_isolation_capabilities2, false));
  EXPECT_TRUE(std::ranges::contains(voice_isolation_capabilities2, true));

  // 3. Apply "false" exact to cloned track.
  // This should FAIL because it conflicts with Track 1's "true" exact.
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetExact(false);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track2, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  // Verify that it failed.
  EXPECT_FALSE(platform_track2->VoiceIsolationExactConstraint().has_value());
  EXPECT_TRUE(track2->getSettings()->hasVoiceIsolation());
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), true);

  // 4. Apply "true" exact to cloned track.
  // This should SUCCEED because it is compatible with Track 1's "true" exact.
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetExact(true);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track2, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  // Verify that it succeeded.
  EXPECT_EQ(platform_track2->VoiceIsolationExactConstraint(), true);
  EXPECT_TRUE(track2->getSettings()->hasVoiceIsolation());
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), true);

  // Stop tracks and GC to ensure a clean slate.
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(UserMediaClientTest,
       ApplyConstraintsAudioDeviceClonedTrackVoiceIsolationIdeal) {
#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
#endif
  SetVoiceIsolationSupport(true);
  // 1. Request Track 1 with voiceIsolation = true ideal.
  MediaStreamTrack* track1 =
      RequestLocalAudioTrackWithVoiceIsolationIdeal(true);
  ASSERT_TRUE(track1);
  MediaStreamComponent* component1 = track1->Component();
  MediaStreamAudioTrack* platform_track1 =
      MediaStreamAudioTrack::From(component1);
  // Verify that there is no exact constraint stored.
  EXPECT_FALSE(platform_track1->VoiceIsolationExactConstraint().has_value());
  EXPECT_TRUE(track1->getSettings()->hasVoiceIsolation());
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), true);

  // 2. Clone Track 1 to create cloned track. Applying voiceIsolation = false
  // exact should SUCCEED because Track 1's constraint was only ideal.
  MediaStreamTrack* track2 = track1->clone(nullptr);
  ASSERT_TRUE(track2);
  MediaStreamComponent* component2 = track2->Component();
  MediaStreamAudioTrack* platform_track2 =
      MediaStreamAudioTrack::From(component2);
  EXPECT_TRUE(track2->getSettings()->hasVoiceIsolation());
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), true);
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetExact(false);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track2, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  EXPECT_EQ(platform_track2->VoiceIsolationExactConstraint(), false);

#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
  EXPECT_TRUE(track1->getSettings()->hasVoiceIsolation());
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), false);
  EXPECT_TRUE(track2->getSettings()->hasVoiceIsolation());
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), false);
#endif
  EXPECT_TRUE(track1->getCapabilities()->hasVoiceIsolation());
  Vector<bool> voice_isolation_capabilities1 =
      track1->getCapabilities()->voiceIsolation();
  EXPECT_TRUE(std::ranges::contains(voice_isolation_capabilities1, false));
  EXPECT_TRUE(std::ranges::contains(voice_isolation_capabilities1, true));
  EXPECT_TRUE(track2->getCapabilities()->hasVoiceIsolation());
  Vector<bool> voice_isolation_capabilities2 =
      track2->getCapabilities()->voiceIsolation();
  EXPECT_TRUE(std::ranges::contains(voice_isolation_capabilities2, false));
  EXPECT_TRUE(std::ranges::contains(voice_isolation_capabilities2, true));

  // 3. Apply "true" exact to cloned track.
  // This should SUCCEED and re-enable voice isolation for both tracks.
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetExact(true);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track2, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  EXPECT_EQ(platform_track2->VoiceIsolationExactConstraint(), true);
#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
  EXPECT_TRUE(track1->getSettings()->hasVoiceIsolation());
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), true);
  EXPECT_TRUE(track2->getSettings()->hasVoiceIsolation());
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), true);
#endif

  // Stop tracks and GC to ensure a clean slate.
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(UserMediaClientTest,
       ApplyConstraintsAudioDeviceSingleTrackChangeVoiceIsolationExact) {
#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
#endif
  SetVoiceIsolationSupport(true);

  // 1. Request Track with voiceIsolation = true exact.
  MediaStreamTrack* track = RequestLocalAudioTrackWithVoiceIsolationExact(true);
  ASSERT_TRUE(track);
  MediaStreamComponent* component = track->Component();
  MediaStreamAudioTrack* platform_track =
      MediaStreamAudioTrack::From(component);
  EXPECT_EQ(platform_track->VoiceIsolationExactConstraint(), true);
  EXPECT_TRUE(track->getSettings()->hasVoiceIsolation());
  EXPECT_EQ(track->getSettings()->voiceIsolation(), true);

  // 2. Change constraint to false exact. This should SUCCEED.
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetExact(false);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  EXPECT_EQ(platform_track->VoiceIsolationExactConstraint(), false);
#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
  EXPECT_EQ(track->getSettings()->voiceIsolation(), false);
#endif

  // 3. Change constraint back to true exact. This should SUCCEED.
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetExact(true);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  EXPECT_EQ(platform_track->VoiceIsolationExactConstraint(), true);
#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
  EXPECT_EQ(track->getSettings()->voiceIsolation(), true);
#endif

  // Stop tracks and GC to ensure a clean slate.
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
TEST_F(
    UserMediaClientTest,
    ApplyConstraintsAudioDeviceTrackStartedWithoutVoiceIsolationFailsExactTrue) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  SetVoiceIsolationSupport(true);

  // 1. Request Track with voiceIsolation = false (disabled at stream startup).
  MediaStreamTrack* track =
      RequestLocalAudioTrackWithVoiceIsolationExact(false);
  ASSERT_TRUE(track);
  MediaStreamComponent* component = track->Component();
  MediaStreamAudioTrack* platform_track =
      MediaStreamAudioTrack::From(component);
  EXPECT_EQ(platform_track->VoiceIsolationExactConstraint(), false);
  EXPECT_EQ(track->getSettings()->voiceIsolation(), false);

  // 2. Try to change constraint to voiceIsolation = true exact via
  // applyConstraints. This must FAIL because the source was initialized without
  // voice isolation.
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetExact(true);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  // Verify that the constraint was rejected and settings remain unchanged.
  EXPECT_EQ(platform_track->VoiceIsolationExactConstraint(), false);
  EXPECT_EQ(track->getSettings()->voiceIsolation(), false);

  // Stop tracks and GC to ensure a clean slate.
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

// After the voice isolation stream died and the device stopped advertising
// voice isolation support (the Audio Service invalidates a model that failed),
// the original track ends and a new request with voiceIsolation {exact: true}
// is rejected on that constraint.
TEST_F(UserMediaClientTest,
       VoiceIsolationExactRequestRejectedAfterSourceDiedAndSupportRevoked) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  SetVoiceIsolationSupport(true);

  MediaStreamTrack* track = RequestLocalAudioTrackWithVoiceIsolationExact(
      true, /*force_audio_input_1=*/false);
  ASSERT_TRUE(track);
  ASSERT_EQ(track->readyState(), V8MediaStreamTrackState::Enum::kLive);

  SimulateAudioCaptureError(track,
                            media::AudioCapturerSource::ErrorCode::kUnknown);
  test::RunPendingTasks();
  ASSERT_EQ(track->readyState(), V8MediaStreamTrackState::Enum::kEnded);

  SetVoiceIsolationSupport(false);

  EXPECT_FALSE(RequestLocalAudioTrackWithVoiceIsolationExact(
      true, /*force_audio_input_1=*/false));
  EXPECT_EQ(request_state(), kRequestFailed);
  EXPECT_EQ(
      user_media_processor_->error_reason(),
      blink::mojom::blink::MediaStreamRequestResult::CONSTRAINT_NOT_SATISFIED);
  EXPECT_EQ(user_media_processor_->constraint_name(), "voiceIsolation");

  blink::WebHeap::CollectGarbageForTesting();
}

// Negative control for the test above: the same sequence with support still
// advertised is served again with a new source for the same device. This
// verifies both that the dead source was removed from `local_sources_`
// (otherwise `FindLocalSource` would reuse the stopped source and the request
// would fail with `TRACK_START_FAILURE_AUDIO`) and that the rejection above is
// caused by the capability change rather than the earlier stream error.
TEST_F(UserMediaClientTest,
       VoiceIsolationExactRequestServedAfterSourceDiedWhileSupportRemains) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  SetVoiceIsolationSupport(true);

  MediaStreamTrack* track = RequestLocalAudioTrackWithVoiceIsolationExact(
      true, /*force_audio_input_1=*/false);
  ASSERT_TRUE(track);

  SimulateAudioCaptureError(track,
                            media::AudioCapturerSource::ErrorCode::kUnknown);
  test::RunPendingTasks();
  ASSERT_EQ(track->readyState(), V8MediaStreamTrackState::Enum::kEnded);

  MediaStreamTrack* new_track = RequestLocalAudioTrackWithVoiceIsolationExact(
      true, /*force_audio_input_1=*/false);
  ASSERT_TRUE(new_track);
  EXPECT_EQ(new_track->readyState(), V8MediaStreamTrackState::Enum::kLive);
  EXPECT_EQ(new_track->getSettings()->voiceIsolation(), true);

  blink::MediaStreamTrackPlatform::GetTrack(
      WebMediaStreamTrack(new_track->Component()))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

// When voice isolation support is revoked after a stream failure, a request
// with voiceIsolation {ideal: true} succeeds by falling back to a track
// without voice isolation.
TEST_F(
    UserMediaClientTest,
    VoiceIsolationIdealRequestServedWithoutVoiceIsolationAfterSupportRevoked) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  SetVoiceIsolationSupport(true);

  MediaStreamTrack* track = RequestLocalAudioTrackWithVoiceIsolationIdeal(true);
  ASSERT_TRUE(track);
  EXPECT_EQ(track->getSettings()->voiceIsolation(), true);

  SimulateAudioCaptureError(track,
                            media::AudioCapturerSource::ErrorCode::kUnknown);
  test::RunPendingTasks();
  ASSERT_EQ(track->readyState(), V8MediaStreamTrackState::Enum::kEnded);

  SetVoiceIsolationSupport(false);

  MediaStreamTrack* fallback_track =
      RequestLocalAudioTrackWithVoiceIsolationIdeal(true);
  ASSERT_TRUE(fallback_track);
  EXPECT_EQ(fallback_track->readyState(), V8MediaStreamTrackState::Enum::kLive);
  EXPECT_EQ(fallback_track->getSettings()->voiceIsolation(), false);

  blink::MediaStreamTrackPlatform::GetTrack(
      WebMediaStreamTrack(fallback_track->Component()))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(UserMediaClientTest,
       GetUserMediaVoiceIsolationDisabledThenEnabledSplitsSession) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  SetVoiceIsolationSupport(true);

  // 1. Start Track 1 with voiceIsolation = false.
  MediaStreamTrack* track1 =
      RequestLocalAudioTrackWithVoiceIsolationExact(false);
  ASSERT_TRUE(track1);
  MediaStreamComponent* component1 = track1->Component();
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), false);
  EXPECT_THAT(track1->getCapabilities()->voiceIsolation(),
              testing::UnorderedElementsAre(false));

  // 2. Request Track 2 on the same device with voiceIsolation = true while
  // Track 1 is active. This must succeed and split into a separate source
  // without altering Track 1's voiceIsolation setting.
  MediaStreamTrack* track2 =
      RequestLocalAudioTrackWithVoiceIsolationExact(true);
  ASSERT_TRUE(track2);
  MediaStreamComponent* component2 = track2->Component();
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), false);
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), true);
  EXPECT_THAT(track2->getCapabilities()->voiceIsolation(),
              testing::UnorderedElementsAre(false, true));

  EXPECT_NE(MediaStreamAudioSource::From(component1->Source()),
            MediaStreamAudioSource::From(component2->Source()));

  EXPECT_EQ(mock_dispatcher_host_.stop_audio_device_counter(), 0);
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  test::RunPendingTasks();
  EXPECT_EQ(mock_dispatcher_host_.stop_audio_device_counter(), 1);
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  test::RunPendingTasks();
  EXPECT_EQ(mock_dispatcher_host_.stop_audio_device_counter(), 2);
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(UserMediaClientTest,
       GetUserMediaVoiceIsolationEnabledThenDisabledSplitsSession) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  SetVoiceIsolationSupport(true);

  // 1. Start Track 1 with voiceIsolation = true exact.
  MediaStreamTrack* track1 =
      RequestLocalAudioTrackWithVoiceIsolationExact(true);
  ASSERT_TRUE(track1);
  MediaStreamComponent* component1 = track1->Component();
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), true);
  EXPECT_THAT(track1->getCapabilities()->voiceIsolation(),
              testing::UnorderedElementsAre(false, true));

  // 2. Request Track 2 on the same device with voiceIsolation = false while
  // Track 1 is active. Even though Track 1 has an exact true constraint,
  // Track 2 must succeed and split into a separate source without altering
  // Track 1's voiceIsolation setting.
  MediaStreamTrack* track2 =
      RequestLocalAudioTrackWithVoiceIsolationExact(false);
  ASSERT_TRUE(track2);
  MediaStreamComponent* component2 = track2->Component();
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), true);
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), false);
  EXPECT_THAT(track2->getCapabilities()->voiceIsolation(),
              testing::UnorderedElementsAre(false));

  EXPECT_NE(MediaStreamAudioSource::From(component1->Source()),
            MediaStreamAudioSource::From(component2->Source()));

  // 3. Requesting a 3rd track with voiceIsolation = false while both split
  // sources are active must reuse Track 2's disabled source.
  MediaStreamTrack* track3 =
      RequestLocalAudioTrackWithVoiceIsolationExact(false);
  ASSERT_TRUE(track3);
  MediaStreamComponent* component3 = track3->Component();
  EXPECT_EQ(MediaStreamAudioSource::From(component2->Source()),
            MediaStreamAudioSource::From(component3->Source()));
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), true);
  EXPECT_EQ(track3->getSettings()->voiceIsolation(), false);

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component3))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(UserMediaClientTest,
       GetUserMediaVoiceIsolationEnabledToggledOffThenDisabledSplitsSession) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  SetVoiceIsolationSupport(true);

  // 1. Start Track 1 with voiceIsolation = true.
  MediaStreamTrack* track1 =
      RequestLocalAudioTrackWithVoiceIsolationIdeal(true);
  ASSERT_TRUE(track1);
  MediaStreamComponent* component1 = track1->Component();
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), true);

  // 2. Toggle Track 1 to voiceIsolation = false via applyConstraints.
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetIdeal(false);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track1, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), false);

  // 3. Request Track 2 with voiceIsolation = false. Because Track 1's source
  // was initially started with voiceIsolation = true, Track 2 must split into a
  // separate source with voiceIsolation disabled.
  MediaStreamTrack* track2 =
      RequestLocalAudioTrackWithVoiceIsolationIdeal(false);
  ASSERT_TRUE(track2);
  MediaStreamComponent* component2 = track2->Component();
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), false);
  EXPECT_THAT(track2->getCapabilities()->voiceIsolation(),
              testing::UnorderedElementsAre(false));
  EXPECT_NE(MediaStreamAudioSource::From(component1->Source()),
            MediaStreamAudioSource::From(component2->Source()));

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(UserMediaClientTest,
       GetUserMediaVoiceIsolationEnabledToggledOffExactBlocksTrue) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  const int effects = media::AudioParameters::ECHO_CANCELLER |
                      media::AudioParameters::VOICE_ISOLATION_SUPPORTED;
  media_devices_dispatcher_.AudioParameters().set_effects(effects);
  mock_dispatcher_host_.SetAudioDeviceEffects(effects);

  // 1. Start Track 1 with voiceIsolation = true, then toggle to false via
  // exact:false.
  MediaStreamTrack* track1 =
      RequestLocalAudioTrackWithVoiceIsolationIdeal(true);
  ASSERT_TRUE(track1);
  MediaStreamComponent* component1 = track1->Component();
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), true);

  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetExact(false);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track1, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), false);

  // 2. With platform AEC (`ECHO_CANCELLER`), `echoCancellation` is locked to
  // Source 1's `kBrowserDecides`, which is disallowed with
  // `voiceIsolation = true` due to Track 1's `exact: false`. Track 2
  // requesting `exact: true` must fail with `CONSTRAINT_NOT_SATISFIED`, while
  // `ideal: true` resolves to `false` and splits onto a new source.
  MediaStreamTrack* track2_exact =
      RequestLocalAudioTrackWithVoiceIsolationExact(true);
  EXPECT_FALSE(track2_exact);
  EXPECT_EQ(request_state(), kRequestFailed);
  EXPECT_EQ(user_media_processor_->error_reason(),
            mojom::blink::MediaStreamRequestResult::CONSTRAINT_NOT_SATISFIED);

  MediaStreamTrack* track2_ideal =
      RequestLocalAudioTrackWithVoiceIsolationIdeal(true);
  ASSERT_TRUE(track2_ideal);
  MediaStreamComponent* component2 = track2_ideal->Component();
  EXPECT_NE(MediaStreamAudioSource::From(component1->Source()),
            MediaStreamAudioSource::From(component2->Source()));
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), false);
  EXPECT_EQ(track2_ideal->getSettings()->voiceIsolation(), false);
  EXPECT_THAT(track2_ideal->getCapabilities()->voiceIsolation(),
              testing::UnorderedElementsAre(false));

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(UserMediaClientTest,
       GetUserMediaVoiceIsolationMatchingInitialStateReusesSession) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  SetVoiceIsolationSupport(true);

  MediaStreamTrack* track1 =
      RequestLocalAudioTrackWithVoiceIsolationExact(true);
  ASSERT_TRUE(track1);
  MediaStreamComponent* component1 = track1->Component();

  MediaStreamTrack* track2 =
      RequestLocalAudioTrackWithVoiceIsolationExact(true);
  ASSERT_TRUE(track2);
  MediaStreamComponent* component2 = track2->Component();

  EXPECT_EQ(MediaStreamAudioSource::From(component1->Source()),
            MediaStreamAudioSource::From(component2->Source()));

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(
    UserMediaClientTest,
    GetUserMediaVoiceIsolationEnabledToggledOffExactAllowsBasicEcIdealFalseAndAdvancedExactTrue) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  media_devices_dispatcher_.AudioParameters().set_effects(
      media::AudioParameters::VOICE_ISOLATION_SUPPORTED);
  mock_dispatcher_host_.SetAudioDeviceEffects(
      media::AudioParameters::VOICE_ISOLATION_SUPPORTED);

  // 1. Start Track 1 on Source 1 with echoCancellation = true and
  // voiceIsolation = true, then reconfigure Track 1 to voiceIsolation:
  // {exact: false} via applyConstraints.
  MediaStreamTrack* track1 =
      RequestLocalAudioTrackWithVoiceIsolationIdeal(true);
  ASSERT_TRUE(track1);
  MediaStreamComponent* component1 = track1->Component();
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetExact(false);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track1, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), false);

  // 2. Request Track 2 with basic {echoCancellation: {ideal: false},
  // autoGainControl: {ideal: true}} and advanced [{voiceIsolation: {exact:
  // true}}]. ApplyConstraintSet() excludes kBrowserDecides to satisfy the
  // Advanced set's mandatory voiceIsolation = true constraint, so Track 2 opens
  // a separate Source 2 with echoCancellation = false and voiceIsolation =
  // true.
  MediaStreamTrack* track2 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetIdealBoolean(false);
    factory.basic().auto_gain_control.SetIdeal(true);
    factory.AddAdvanced().voice_isolation.SetExact(true);
    track2 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track2);
  }
  MediaStreamComponent* component2 = track2->Component();
  EXPECT_NE(MediaStreamAudioSource::From(component1->Source()),
            MediaStreamAudioSource::From(component2->Source()));
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), false);
  EXPECT_FALSE(track2->getSettings()->echoCancellation()->GetAsBoolean());
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), true);

  // 3. Request Track 3 with {echoCancellation: {ideal: false},
  // autoGainControl: {ideal: true}, voiceIsolation: {exact: true}} all in the
  // Basic set. Track 3 reuses Track 2's Source 2 (echoCancellation = false,
  // voiceIsolation = true).
  MediaStreamTrack* track3 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetIdealBoolean(false);
    factory.basic().auto_gain_control.SetIdeal(true);
    factory.basic().voice_isolation.SetExact(true);
    track3 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track3);
  }
  MediaStreamComponent* component3 = track3->Component();
  EXPECT_NE(MediaStreamAudioSource::From(component1->Source()),
            MediaStreamAudioSource::From(component3->Source()));
  EXPECT_EQ(MediaStreamAudioSource::From(component2->Source()),
            MediaStreamAudioSource::From(component3->Source()));
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), false);
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), true);
  EXPECT_EQ(track3->getSettings()->voiceIsolation(), true);

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component3))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}
TEST_F(
    UserMediaClientTest,
    GetUserMediaVoiceIsolationEnabledToggledOffIdealThenEnabledReusesAndReenables) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  SetVoiceIsolationSupport(true);

  // 1. Start Track 1 with voiceIsolation = true, then toggle to false via
  // ideal:false.
  MediaStreamTrack* track1 =
      RequestLocalAudioTrackWithVoiceIsolationIdeal(true);
  ASSERT_TRUE(track1);
  MediaStreamComponent* component1 = track1->Component();
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), true);

  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetIdeal(false);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track1, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), false);

  // 2. Request Track 2 with voiceIsolation = true. Track 2 must reuse Track 1's
  // source and override its dynamic voiceIsolation setting back to true.
  MediaStreamTrack* track2 =
      RequestLocalAudioTrackWithVoiceIsolationIdeal(true);
  ASSERT_TRUE(track2);
  MediaStreamComponent* component2 = track2->Component();
  EXPECT_EQ(MediaStreamAudioSource::From(component1->Source()),
            MediaStreamAudioSource::From(component2->Source()));
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), true);
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), true);

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(UserMediaClientTest,
       GetUserMediaVoiceIsolationDisabledAndEnabledToggledOffExactBlocksTrue) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  const int effects = media::AudioParameters::ECHO_CANCELLER |
                      media::AudioParameters::VOICE_ISOLATION_SUPPORTED;
  media_devices_dispatcher_.AudioParameters().set_effects(effects);
  mock_dispatcher_host_.SetAudioDeviceEffects(effects);

  // 1. Start Track 1 with voiceIsolation = false so a disabled source is first
  // in `local_sources_`.
  MediaStreamTrack* track1 =
      RequestLocalAudioTrackWithVoiceIsolationExact(false);
  ASSERT_TRUE(track1);
  MediaStreamComponent* component1 = track1->Component();

  // 2. Start Track 2 with voiceIsolation = true on a second source, then
  // reconfigure it to exact:false via applyConstraints.
  MediaStreamTrack* track2 =
      RequestLocalAudioTrackWithVoiceIsolationExact(true);
  ASSERT_TRUE(track2);
  MediaStreamComponent* component2 = track2->Component();
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetExact(false);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track2, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), false);

  // 3. With platform AEC (`ECHO_CANCELLER`), `echoCancellation` is locked to
  // Track 2's `kBrowserDecides`. A 3rd getUserMedia request with exact:true
  // must still see Track 2's voice-isolation-enabled source (even though Track
  // 1's disabled source is first in `local_sources_`) and fail with
  // CONSTRAINT_NOT_SATISFIED.
  MediaStreamTrack* track3 =
      RequestLocalAudioTrackWithVoiceIsolationExact(true);
  EXPECT_FALSE(track3);
  EXPECT_EQ(request_state(), kRequestFailed);
  EXPECT_EQ(user_media_processor_->error_reason(),
            mojom::blink::MediaStreamRequestResult::CONSTRAINT_NOT_SATISFIED);

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(
    UserMediaClientTest,
    GetUserMediaVoiceIsolationDisabledWithEcTrueThenEnabledWithEcFalseDoesNotLockEcToDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  // Use software/APM echo cancellation (no platform ECHO_CANCELLER effect) so
  // EchoCancellationContainer allows opening a second source with a different
  // echoCancellation mode on non-ChromeOS.
  media_devices_dispatcher_.AudioParameters().set_effects(
      media::AudioParameters::VOICE_ISOLATION_SUPPORTED);
  mock_dispatcher_host_.SetAudioDeviceEffects(
      media::AudioParameters::VOICE_ISOLATION_SUPPORTED);

  // 1. Start Track 1 with echoCancellation = true and voiceIsolation = false.
  MediaStreamTrack* track1 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(true);
    factory.basic().voice_isolation.SetExact(false);
    track1 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track1);
  }
  MediaStreamComponent* component1 = track1->Component();
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), false);

  // 2. Start Track 2 on the same device with echoCancellation = false,
  // autoGainControl = true, and voiceIsolation = true, then reconfigure it to
  // voiceIsolation = {exact: false}.
  MediaStreamTrack* track2 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().auto_gain_control.SetExact(true);
    factory.basic().voice_isolation.SetExact(true);
    track2 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track2);
  }
  MediaStreamComponent* component2 = track2->Component();
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), true);
  EXPECT_NE(MediaStreamAudioSource::From(component1->Source()),
            MediaStreamAudioSource::From(component2->Source()));

  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetExact(false);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track2, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), false);

  // 3. Request Track 3 with echoCancellation = true exact and
  // voiceIsolation = false. SelectAudioDeviceSettings() must not lock
  // EchoCancellationContainer to kDisabled, so Track 3 succeeds and reuses
  // Track 1's source.
  MediaStreamTrack* track3 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(true);
    factory.basic().voice_isolation.SetExact(false);
    track3 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track3);
  }
  MediaStreamComponent* component3 = track3->Component();
  EXPECT_EQ(MediaStreamAudioSource::From(component1->Source()),
            MediaStreamAudioSource::From(component3->Source()));

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component3))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(
    UserMediaClientTest,
    GetUserMediaVoiceIsolationEnabledWithEcFalseFirstDoesNotLockEcToDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  // Use software/APM echo cancellation (no platform ECHO_CANCELLER effect).
  media_devices_dispatcher_.AudioParameters().set_effects(
      media::AudioParameters::VOICE_ISOLATION_SUPPORTED);
  mock_dispatcher_host_.SetAudioDeviceEffects(
      media::AudioParameters::VOICE_ISOLATION_SUPPORTED);

  // 1. Start Track 1 with echoCancellation = false, autoGainControl = true, and
  // voiceIsolation = true.
  MediaStreamTrack* track1 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().auto_gain_control.SetExact(true);
    factory.basic().voice_isolation.SetExact(true);
    track1 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track1);
  }
  MediaStreamComponent* component1 = track1->Component();

  // 2. Request Track 2 on the same device with echoCancellation = true exact
  // and voiceIsolation = false. Because software/APM echo cancellation is used
  // rather than platform AEC, EchoCancellationContainer allows opening a
  // separate source with echoCancellation = true.
  MediaStreamTrack* track2 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(true);
    factory.basic().voice_isolation.SetExact(false);
    track2 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track2);
  }
  MediaStreamComponent* component2 = track2->Component();
  EXPECT_NE(MediaStreamAudioSource::From(component1->Source()),
            MediaStreamAudioSource::From(component2->Source()));

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(
    UserMediaClientTest,
    GetUserMediaVoiceIsolationEnabledToggledOffExactOnMultipleEcModesBlocksBoth) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kWebRtcVoiceIsolationDenoiser);
  media_devices_dispatcher_.AudioParameters().set_effects(
      media::AudioParameters::VOICE_ISOLATION_SUPPORTED);
  mock_dispatcher_host_.SetAudioDeviceEffects(
      media::AudioParameters::VOICE_ISOLATION_SUPPORTED);

  // 1. Start Source 1 (EC = kBrowserDecides, AGC = true, initial VI = true),
  // then reconfigure it to voiceIsolation: {exact: false}.
  MediaStreamTrack* track1 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(true);
    factory.basic().auto_gain_control.SetExact(true);
    factory.basic().voice_isolation.SetExact(true);
    track1 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track1);
  }
  MediaStreamComponent* component1 = track1->Component();
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetExact(false);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track1, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  EXPECT_EQ(track1->getSettings()->voiceIsolation(), false);

  // 2. Start Source 2 (EC = kDisabled, AGC = true, initial VI = true), then
  // reconfigure it to voiceIsolation: {exact: false}.
  MediaStreamTrack* track2 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().auto_gain_control.SetExact(true);
    factory.basic().voice_isolation.SetExact(true);
    track2 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track2);
  }
  MediaStreamComponent* component2 = track2->Component();
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().voice_isolation.SetExact(false);
    auto* apply_constraints_request =
        MakeGarbageCollected<ApplyConstraintsRequest>(
            track2, factory.CreateMediaConstraints(), nullptr);
    user_media_client_impl_->ApplyConstraints(apply_constraints_request);
    test::RunPendingTasks();
  }
  EXPECT_EQ(track2->getSettings()->voiceIsolation(), false);

  // 3. Requesting exact voiceIsolation = true with either echoCancellation =
  // true (`kBrowserDecides`) or echoCancellation = false (`kDisabled`) must
  // fail with CONSTRAINT_NOT_SATISFIED (rather than reusing Source 2 and
  // conflicting with Track 2's exact:false constraint). Note that an
  // unconstrained echoCancellation request would also fail here because only
  // `kBrowserDecides` and `kDisabled` are available in this test (no loopback
  // AEC / `kAll`).
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(true);
    factory.basic().voice_isolation.SetExact(true);
    MediaStreamTrack* track3_ec_true =
        RequestLocalAudioTrack(factory.CreateMediaConstraints());
    EXPECT_FALSE(track3_ec_true);
    EXPECT_EQ(request_state(), kRequestFailed);
    EXPECT_EQ(user_media_processor_->error_reason(),
              mojom::blink::MediaStreamRequestResult::CONSTRAINT_NOT_SATISFIED);
  }
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().auto_gain_control.SetExact(true);
    factory.basic().voice_isolation.SetExact(true);
    MediaStreamTrack* track3_ec_false =
        RequestLocalAudioTrack(factory.CreateMediaConstraints());
    EXPECT_FALSE(track3_ec_false);
    EXPECT_EQ(request_state(), kRequestFailed);
    EXPECT_EQ(user_media_processor_->error_reason(),
              mojom::blink::MediaStreamRequestResult::CONSTRAINT_NOT_SATISFIED);
  }

  // 4. Requesting ideal voiceIsolation = true with echoCancellation = false
  // downgrades voiceIsolation to false and opens a separate source.
  MediaStreamTrack* track3_ideal = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().auto_gain_control.SetExact(true);
    factory.basic().voice_isolation.SetIdeal(true);
    track3_ideal = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track3_ideal);
  }
  MediaStreamComponent* component3 = track3_ideal->Component();
  EXPECT_EQ(track3_ideal->getSettings()->voiceIsolation(), false);
  EXPECT_NE(MediaStreamAudioSource::From(component1->Source()),
            MediaStreamAudioSource::From(component3->Source()));
  EXPECT_NE(MediaStreamAudioSource::From(component2->Source()),
            MediaStreamAudioSource::From(component3->Source()));

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component3))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

#endif  // BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
#endif

TEST_F(UserMediaClientTest,
       IdenticalUnprocessedRequestsShareOneCaptureSession) {
  MediaStreamTrack* track1 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().auto_gain_control.SetExact(false);
    factory.basic().noise_suppression.SetExact(false);
    track1 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track1);
  }
  MediaStreamComponent* component1 = track1->Component();
  MediaStreamAudioSource* source1 =
      MediaStreamAudioSource::From(component1->Source());
  ASSERT_TRUE(source1);
  EXPECT_FALSE(source1->IsProcessedSource());

  MediaStreamTrack* track2 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().auto_gain_control.SetExact(false);
    factory.basic().noise_suppression.SetExact(false);
    track2 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track2);
  }
  MediaStreamComponent* component2 = track2->Component();
  MediaStreamAudioSource* source2 =
      MediaStreamAudioSource::From(component2->Source());
  ASSERT_TRUE(source2);
  EXPECT_FALSE(source2->IsProcessedSource());
  EXPECT_EQ(source1, source2);
  EXPECT_EQ(source1->device().session_id(), source2->device().session_id());

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(UserMediaClientTest,
       UnprocessedRequestsWithDifferentLatencyUseSeparateSessions) {
  constexpr int kSampleRateHz = 44100;
  constexpr int kDefaultFramesPerBuffer = 441;
  constexpr int kMinFramesPerBuffer = 441;
  constexpr int kMaxFramesPerBuffer = 1764;
  constexpr double kCustomLatencySeconds = 0.02;
  constexpr int kCustomFramesPerBuffer = 882;

  media_devices_dispatcher_.AudioParameters() =
      media::AudioParameters(media::AudioParameters::AUDIO_PCM_LOW_LATENCY,
                             media::ChannelLayoutConfig::Stereo(),
                             kSampleRateHz, kDefaultFramesPerBuffer,
                             media::AudioParameters::HardwareCapabilities(
                                 kMinFramesPerBuffer, kMaxFramesPerBuffer));

  // Request 1: default latency (`kDefaultFramesPerBuffer`).
  MediaStreamTrack* track1 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    track1 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track1);
  }
  MediaStreamComponent* component1 = track1->Component();
  MediaStreamAudioSource* source1 =
      MediaStreamAudioSource::From(component1->Source());
  ASSERT_TRUE(source1);
  EXPECT_FALSE(source1->IsProcessedSource());
  EXPECT_EQ(source1->GetAudioParameters().frames_per_buffer(),
            kDefaultFramesPerBuffer);

  // Request 2: `kCustomLatencySeconds` (`kCustomFramesPerBuffer`) must open a
  // separate unprocessed source rather than reusing `source1`.
  MediaStreamTrack* track2 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().latency.SetExact(kCustomLatencySeconds);
    track2 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track2);
  }
  MediaStreamComponent* component2 = track2->Component();
  MediaStreamAudioSource* source2 =
      MediaStreamAudioSource::From(component2->Source());
  ASSERT_TRUE(source2);
  EXPECT_FALSE(source2->IsProcessedSource());
  EXPECT_NE(source1, source2);
  EXPECT_NE(source1->device().session_id(), source2->device().session_id());
  EXPECT_EQ(source2->GetAudioParameters().frames_per_buffer(),
            kCustomFramesPerBuffer);

  // Request 3: another request with `kCustomLatencySeconds` reuses `source2`.
  MediaStreamTrack* track3 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().latency.SetExact(kCustomLatencySeconds);
    track3 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track3);
  }
  MediaStreamComponent* component3 = track3->Component();
  MediaStreamAudioSource* source3 =
      MediaStreamAudioSource::From(component3->Source());
  ASSERT_TRUE(source3);
  EXPECT_EQ(source2, source3);
  EXPECT_EQ(source2->device().session_id(), source3->device().session_id());

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component3))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(UserMediaClientTest,
       ExactNoiseSuppressionOffIsNeverServedNoiseSuppressedAudio) {
  // 1. Open a ProcessedLocalAudioSource with echoCancellation = false and
  // noiseSuppression = true.
  MediaStreamTrack* track1 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().noise_suppression.SetExact(true);
    track1 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track1);
  }
  MediaStreamComponent* component1 = track1->Component();
  MediaStreamAudioSource* source1 =
      MediaStreamAudioSource::From(component1->Source());
  ASSERT_TRUE(source1);
  EXPECT_TRUE(source1->IsProcessedSource());
  EXPECT_EQ(track1->getSettings()->noiseSuppression(), true);

  // 2. A second request with echoCancellation = false and
  // noiseSuppression: {exact: false} selects the unprocessed candidate and must
  // open a new LocalMediaStreamAudioSource rather than reusing `source1`.
  MediaStreamTrack* track2 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().noise_suppression.SetExact(false);
    track2 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track2);
  }
  MediaStreamComponent* component2 = track2->Component();
  MediaStreamAudioSource* source2 =
      MediaStreamAudioSource::From(component2->Source());
  ASSERT_TRUE(source2);
  EXPECT_FALSE(source2->IsProcessedSource());
  EXPECT_NE(source1, source2);
  EXPECT_NE(source1->device().session_id(), source2->device().session_id());
  EXPECT_EQ(track2->getSettings()->noiseSuppression(), false);

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(UserMediaClientTest,
       NoiseSuppressionRequestIsNeverServedUnprocessedAudio) {
  // 1. Open an unprocessed LocalMediaStreamAudioSource with
  // echoCancellation = false and noiseSuppression = false.
  MediaStreamTrack* track1 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().noise_suppression.SetExact(false);
    track1 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track1);
  }
  MediaStreamComponent* component1 = track1->Component();
  MediaStreamAudioSource* source1 =
      MediaStreamAudioSource::From(component1->Source());
  ASSERT_TRUE(source1);
  EXPECT_FALSE(source1->IsProcessedSource());
  EXPECT_EQ(track1->getSettings()->noiseSuppression(), false);

  // 2. A second request with echoCancellation = false and
  // noiseSuppression: {exact: true} requires WebRTC audio processing and must
  // open a new ProcessedLocalAudioSource rather than reusing `source1`.
  MediaStreamTrack* track2 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().noise_suppression.SetExact(true);
    track2 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track2);
  }
  MediaStreamComponent* component2 = track2->Component();
  MediaStreamAudioSource* source2 =
      MediaStreamAudioSource::From(component2->Source());
  ASSERT_TRUE(source2);
  EXPECT_TRUE(source2->IsProcessedSource());
  EXPECT_NE(source1, source2);
  EXPECT_NE(source1->device().session_id(), source2->device().session_id());
  EXPECT_EQ(track2->getSettings()->noiseSuppression(), true);

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(UserMediaClientTest,
       UnprocessedRequestsWithDifferentDisableLocalEchoUseSeparateSessions) {
  MediaStreamTrack* track1 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().disable_local_echo.SetExact(false);
    track1 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track1);
  }
  MediaStreamComponent* component1 = track1->Component();
  MediaStreamAudioSource* source1 =
      MediaStreamAudioSource::From(component1->Source());
  ASSERT_TRUE(source1);
  EXPECT_FALSE(source1->IsProcessedSource());
  EXPECT_FALSE(source1->disable_local_echo());

  MediaStreamTrack* track2 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().disable_local_echo.SetExact(true);
    track2 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track2);
  }
  MediaStreamComponent* component2 = track2->Component();
  MediaStreamAudioSource* source2 =
      MediaStreamAudioSource::From(component2->Source());
  ASSERT_TRUE(source2);
  EXPECT_FALSE(source2->IsProcessedSource());
  EXPECT_NE(source1, source2);
  EXPECT_NE(source1->device().session_id(), source2->device().session_id());
  EXPECT_TRUE(source2->disable_local_echo());

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(
    UserMediaClientTest,
    UnprocessedRequestsWithDifferentRenderToAssociatedSinkUseSeparateSessions) {
  MediaStreamTrack* track1 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().render_to_associated_sink.SetExact(false);
    track1 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track1);
  }
  MediaStreamComponent* component1 = track1->Component();
  MediaStreamAudioSource* source1 =
      MediaStreamAudioSource::From(component1->Source());
  ASSERT_TRUE(source1);
  EXPECT_FALSE(source1->IsProcessedSource());
  EXPECT_FALSE(source1->RenderToAssociatedSinkEnabled());

  MediaStreamTrack* track2 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().render_to_associated_sink.SetExact(true);
    track2 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track2);
  }
  MediaStreamComponent* component2 = track2->Component();
  MediaStreamAudioSource* source2 =
      MediaStreamAudioSource::From(component2->Source());
  ASSERT_TRUE(source2);
  EXPECT_FALSE(source2->IsProcessedSource());
  EXPECT_NE(source1, source2);
  EXPECT_NE(source1->device().session_id(), source2->device().session_id());
  EXPECT_TRUE(source2->RenderToAssociatedSinkEnabled());

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(UserMediaClientTest,
       NativeSampleRateFallbackWithEchoCancellationOffOpensUnprocessedSource) {
  constexpr int kNativeSampleRateHz = 44100;
  constexpr int kProcessedSampleRateHz = 48000;
  constexpr int kDefaultFramesPerBuffer = 441;

  media_devices_dispatcher_.AudioParameters() =
      media::AudioParameters(media::AudioParameters::AUDIO_PCM_LOW_LATENCY,
                             media::ChannelLayoutConfig::Stereo(),
                             kNativeSampleRateHz, kDefaultFramesPerBuffer);

  // 1. Open a ProcessedLocalAudioSource (48 kHz) with echoCancellation = false
  // and autoGainControl = true.
  MediaStreamTrack* track1 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().auto_gain_control.SetExact(true);
    track1 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track1);
  }
  MediaStreamComponent* component1 = track1->Component();
  MediaStreamAudioSource* source1 =
      MediaStreamAudioSource::From(component1->Source());
  ASSERT_TRUE(source1);
  EXPECT_TRUE(source1->IsProcessedSource());
  EXPECT_EQ(track1->getSettings()->sampleRate(), kProcessedSampleRateHz);
  EXPECT_EQ(track1->getSettings()->autoGainControl(), true);

  // 2. A second request with echoCancellation = false and
  // sampleRate: {exact: kNativeSampleRateHz} falls back to the unprocessed
  // candidate in SelectSettings and must open a new LocalMediaStreamAudioSource
  // rather than reusing `source1`.
  MediaStreamTrack* track2 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(false);
    factory.basic().sample_rate.SetExact(kNativeSampleRateHz);
    track2 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track2);
  }
  MediaStreamComponent* component2 = track2->Component();
  MediaStreamAudioSource* source2 =
      MediaStreamAudioSource::From(component2->Source());
  ASSERT_TRUE(source2);
  EXPECT_FALSE(source2->IsProcessedSource());
  EXPECT_NE(source1, source2);
  EXPECT_NE(source1->device().session_id(), source2->device().session_id());
  EXPECT_EQ(track2->getSettings()->sampleRate(), kNativeSampleRateHz);
  EXPECT_EQ(track2->getSettings()->autoGainControl(), false);

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

TEST_F(UserMediaClientTest,
       PlatformAecWithoutApmSharesUnprocessedSourceAndSplitsFromApmRequest) {
  // Advertise hardware ECHO_CANCELLER on the device so `echoCancellation: true`
  // resolves to platform echo cancellation rather than WebRTC APM.
  media_devices_dispatcher_.AudioParameters().set_effects(
      media::AudioParameters::ECHO_CANCELLER);
  mock_dispatcher_host_.SetAudioDeviceEffects(
      media::AudioParameters::ECHO_CANCELLER);

  // 1. Request `echoCancellation: true` with AGC and NS disabled. Because the
  // device provides hardware AEC and no WebRTC APM effects are enabled, this
  // creates an unprocessed LocalMediaStreamAudioSource with the platform
  // ECHO_CANCELLER effect enabled.
  MediaStreamTrack* track1 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(true);
    factory.basic().auto_gain_control.SetExact(false);
    factory.basic().noise_suppression.SetExact(false);
    track1 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track1);
  }
  MediaStreamComponent* component1 = track1->Component();
  MediaStreamAudioSource* source1 =
      MediaStreamAudioSource::From(component1->Source());
  ASSERT_TRUE(source1);
  EXPECT_FALSE(source1->IsProcessedSource());
  EXPECT_TRUE(source1->GetAudioParameters().effects() &
              media::AudioParameters::ECHO_CANCELLER);

  // 2. An identical platform-AEC-only request reuses `source1`.
  MediaStreamTrack* track2 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(true);
    factory.basic().auto_gain_control.SetExact(false);
    factory.basic().noise_suppression.SetExact(false);
    track2 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track2);
  }
  MediaStreamComponent* component2 = track2->Component();
  MediaStreamAudioSource* source2 =
      MediaStreamAudioSource::From(component2->Source());
  ASSERT_TRUE(source2);
  EXPECT_FALSE(source2->IsProcessedSource());
  EXPECT_EQ(source1, source2);
  EXPECT_EQ(source1->device().session_id(), source2->device().session_id());

  // 3. A request that also enables WebRTC autoGainControl requires a
  // ProcessedLocalAudioSource and opens a separate capture session.
  MediaStreamTrack* track3 = nullptr;
  {
    blink::MockConstraintFactory factory;
    factory.basic().device_id.SetExact(fake_ids_->audio_input_1);
    factory.basic().echo_cancellation.SetExactBoolean(true);
    factory.basic().auto_gain_control.SetExact(true);
    factory.basic().noise_suppression.SetExact(false);
    track3 = RequestLocalAudioTrack(factory.CreateMediaConstraints());
    ASSERT_TRUE(track3);
  }
  MediaStreamComponent* component3 = track3->Component();
  MediaStreamAudioSource* source3 =
      MediaStreamAudioSource::From(component3->Source());
  ASSERT_TRUE(source3);
  EXPECT_TRUE(source3->IsProcessedSource());
  EXPECT_NE(source1, source3);
  EXPECT_NE(source1->device().session_id(), source3->device().session_id());

  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component1))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component2))
      ->Stop();
  blink::MediaStreamTrackPlatform::GetTrack(WebMediaStreamTrack(component3))
      ->Stop();
  blink::WebHeap::CollectGarbageForTesting();
}

}  // namespace blink

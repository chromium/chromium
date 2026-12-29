// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/browser_interface_binders.h"

#include <concepts>

#include "base/check_op.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/no_destructor.h"
#include "base/supports_user_data.h"
#include "base/task/thread_pool.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "cc/base/switches.h"
#include "components/language_detection/content/common/language_detection.mojom.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "components/viz/host/gpu_client.h"
#include "components/vrp_flags/buildflags.h"
#include "content/browser/background_fetch/background_fetch_service_impl.h"
#include "content/browser/background_sync/one_shot_background_sync_service_impl.h"
#include "content/browser/background_sync/periodic_background_sync_service_impl.h"
#include "content/browser/bad_message.h"
#include "content/browser/bluetooth/web_bluetooth_service_impl.h"
#include "content/browser/browser_context_impl.h"
#include "content/browser/browser_main_loop.h"
#include "content/browser/connection_allowlist_utils.h"
#include "content/browser/contacts/contacts_manager_impl.h"
#include "content/browser/content_index/content_index_service_impl.h"
#include "content/browser/cookie_store/cookie_store_manager.h"
#include "content/browser/cross_origin_storage/cross_origin_storage_manager_impl.h"
#include "content/browser/declarative_performance_observer/declarative_performance_observer.h"
#include "content/browser/device_posture/device_posture_provider_impl.h"
#include "content/browser/eye_dropper_chooser_impl.h"
#include "content/browser/gpu/gpu_api_access_controller_impl.h"
#include "content/browser/handwriting/handwriting_recognition_service_factory.h"
#include "content/browser/haptics/haptics_service_impl.h"
#include "content/browser/image_capture/image_capture_impl.h"
#include "content/browser/indexed_db/indexed_db_internals.mojom.h"
#include "content/browser/indexed_db/indexed_db_internals_ui.h"
#include "content/browser/keyboard_lock/keyboard_lock_service_impl.h"
#include "content/browser/loader/content_security_notifier.h"
#include "content/browser/media/media_web_contents_observer.h"
#include "content/browser/media/midi_host.h"
#include "content/browser/media/session/media_session_service_impl.h"
#include "content/browser/network/reporting_service_proxy.h"
#include "content/browser/picture_in_picture/picture_in_picture_service_impl.h"
#include "content/browser/preloading/anchor_element_interaction_host_impl.h"
#include "content/browser/preloading/speculation_rules/speculation_host_impl.h"
#include "content/browser/process_internals/process_internals.mojom.h"
#include "content/browser/process_internals/process_internals_ui.h"
#include "content/browser/quota/quota_context.h"
#include "content/browser/quota/quota_internals_ui.h"
#include "content/browser/renderer_host/clipboard_host_impl.h"
#include "content/browser/renderer_host/file_utilities_host_impl.h"
#include "content/browser/renderer_host/media/document_media_stream_host_tracker.h"
#include "content/browser/renderer_host/media/media_devices_dispatcher_host.h"
#include "content/browser/renderer_host/media/media_stream_manager.h"
#include "content/browser/renderer_host/media/rtc_logging_dispatcher.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_process_host_impl.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_host.h"
#include "content/browser/service_worker/service_worker_version.h"
#include "content/browser/speech/speech_recognition_dispatcher_host.h"
#include "content/browser/storage_access/storage_access_handle.h"
#include "content/browser/tracing/traces_internals/traces_internals.mojom.h"
#include "content/browser/tracing/traces_internals/traces_internals_ui.h"
#include "content/browser/wake_lock/wake_lock_service_impl.h"
#include "content/browser/web_contents/file_chooser_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/browser/webid/flags.h"
#include "content/browser/worker_host/dedicated_worker_host.h"
#include "content/browser/worker_host/shared_worker_connector_impl.h"
#include "content/browser/worker_host/shared_worker_host.h"
#include "content/browser/xr/service/vr_service_impl.h"
#include "content/common/features.h"
#include "content/common/input/input_injector.mojom.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/device_service.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_descriptor_util.h"
#include "content/public/browser/service_worker_context.h"
#include "content/public/browser/service_worker_version_base_info.h"
#include "content/public/browser/shape_detection_service.h"
#include "content/public/browser/shared_worker_instance.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui_controller_interface_binder.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/url_constants.h"
#include "device/gamepad/gamepad_haptics_manager.h"
#include "device/gamepad/gamepad_monitor.h"
#include "device/gamepad/public/mojom/gamepad.mojom.h"
#include "device/vr/buildflags/buildflags.h"
#include "device/vr/public/mojom/vr_service.mojom.h"
#include "media/capture/mojom/image_capture.mojom.h"
#include "media/capture/mojom/video_capture.mojom.h"
#include "media/midi/midi_service.h"
#include "media/mojo/mojom/interface_factory.mojom.h"
#include "media/mojo/mojom/key_system_support.mojom.h"
#include "media/mojo/mojom/media_metrics_provider.mojom.h"
#include "media/mojo/mojom/media_player.mojom.h"
#include "media/mojo/mojom/speech_recognizer.mojom.h"
#include "media/mojo/mojom/video_decode_perf_history.mojom.h"
#include "media/mojo/mojom/video_encoder_metrics_provider.mojom.h"
#include "media/mojo/mojom/webrtc_video_perf.mojom.h"
#include "media/mojo/services/mojo_video_encoder_metrics_provider_service.h"
#include "media/mojo/services/webrtc_video_perf_recorder.h"
#include "mojo/public/cpp/bindings/binder_map.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "net/base/features.h"
#include "services/device/public/cpp/compute_pressure/buildflags.h"
#include "services/device/public/cpp/device_features.h"
#include "services/device/public/mojom/battery_monitor.mojom.h"
#include "services/device/public/mojom/haptics.mojom.h"
#include "services/device/public/mojom/vibration_manager.mojom.h"
#include "services/metrics/public/mojom/ukm_interface.mojom.h"
#include "services/metrics/ukm_recorder_factory_impl.h"
#include "services/network/public/cpp/connection_allowlist.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "services/network/public/cpp/network_service_buildflags.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "services/network/public/mojom/restricted_cookie_manager.mojom.h"
#include "services/network/public/mojom/restricted_device_bound_sessions.mojom.h"
#include "services/screen_ai/buildflags/buildflags.h"
#include "services/shape_detection/public/mojom/barcodedetection_provider.mojom.h"
#include "services/shape_detection/public/mojom/facedetection_provider.mojom.h"
#include "services/shape_detection/public/mojom/shape_detection_service.mojom.h"
#include "services/shape_detection/public/mojom/textdetection.mojom.h"
#include "services/webnn/host/weights_file_creator_impl.h"
#include "services/webnn/public/mojom/features.mojom-features.h"
#include "services/webnn/public/mojom/webnn_context_provider.mojom.h"
#include "storage/browser/quota/quota_internals.mojom.h"
#include "storage/browser/quota/quota_manager.h"
#include "storage/browser/quota/quota_manager_proxy.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom.h"
#include "third_party/blink/public/mojom/background_fetch/background_fetch.mojom.h"
#include "third_party/blink/public/mojom/background_sync/background_sync.mojom.h"
#include "third_party/blink/public/mojom/blob/blob_url_store.mojom.h"
#include "third_party/blink/public/mojom/blob/file_backed_blob_factory.mojom.h"
#include "third_party/blink/public/mojom/bluetooth/web_bluetooth.mojom.h"
#include "third_party/blink/public/mojom/buckets/bucket_manager_host.mojom.h"
#include "third_party/blink/public/mojom/cache_storage/cache_storage.mojom.h"
#include "third_party/blink/public/mojom/choosers/color_chooser.mojom.h"
#include "third_party/blink/public/mojom/contacts/contacts_manager.mojom.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom.h"
#include "third_party/blink/public/mojom/content_index/content_index.mojom.h"
#include "third_party/blink/public/mojom/cookie_store/cookie_store.mojom.h"
#include "third_party/blink/public/mojom/credentialmanagement/credential_manager.mojom.h"
#include "third_party/blink/public/mojom/device/device.mojom.h"
#include "third_party/blink/public/mojom/feature_observer/feature_observer.mojom.h"
#include "third_party/blink/public/mojom/file/file_utilities.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_manager.mojom.h"
#include "third_party/blink/public/mojom/filesystem/file_system.mojom.h"
#include "third_party/blink/public/mojom/font_access/font_access.mojom.h"
#include "third_party/blink/public/mojom/frame/frame.mojom.h"
#include "third_party/blink/public/mojom/geolocation/geolocation_service.mojom.h"
#include "third_party/blink/public/mojom/idle/idle_manager.mojom.h"
#include "third_party/blink/public/mojom/indexeddb/indexeddb.mojom.h"
#include "third_party/blink/public/mojom/input/input_host.mojom.h"
#include "third_party/blink/public/mojom/keyboard_lock/keyboard_lock.mojom.h"
#include "third_party/blink/public/mojom/lcp_critical_path_predictor/lcp_critical_path_predictor.mojom.h"
#include "third_party/blink/public/mojom/loader/code_cache.mojom.h"
#include "third_party/blink/public/mojom/loader/content_security_notifier.mojom.h"
#include "third_party/blink/public/mojom/loader/navigation_predictor.mojom.h"
#include "third_party/blink/public/mojom/locks/lock_manager.mojom.h"
#include "third_party/blink/public/mojom/media/renderer_audio_input_stream_factory.mojom.h"
#include "third_party/blink/public/mojom/media/renderer_audio_output_stream_factory.mojom.h"
#include "third_party/blink/public/mojom/mediasession/media_session.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_devices.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/notifications/notification_service.mojom.h"
#include "third_party/blink/public/mojom/on_device_translation/translation_manager.mojom.h"
#include "third_party/blink/public/mojom/origin_trials/origin_trial_state_host.mojom.h"
#include "third_party/blink/public/mojom/payments/payment_app.mojom.h"
#include "third_party/blink/public/mojom/payments/payment_request.mojom.h"
#include "third_party/blink/public/mojom/payments/secure_payment_confirmation_service.mojom.h"
#include "third_party/blink/public/mojom/peerconnection/peer_connection_tracker.mojom.h"
#include "third_party/blink/public/mojom/permissions/permission.mojom.h"
#include "third_party/blink/public/mojom/picture_in_picture/picture_in_picture.mojom.h"
#include "third_party/blink/public/mojom/preloading/anchor_element_interaction_host.mojom.h"
#include "third_party/blink/public/mojom/prerender/prerender.mojom.h"
#include "third_party/blink/public/mojom/presentation/presentation.mojom.h"
#include "third_party/blink/public/mojom/push_messaging/push_messaging.mojom.h"
#include "third_party/blink/public/mojom/quota/quota_manager_host.mojom.h"
#include "third_party/blink/public/mojom/sensor/web_sensor_provider.mojom.h"
#include "third_party/blink/public/mojom/serial/serial.mojom.h"
#include "third_party/blink/public/mojom/sms/webotp_service.mojom.h"
#include "third_party/blink/public/mojom/speculation_rules/speculation_rules.mojom.h"
#include "third_party/blink/public/mojom/speech/speech_synthesis.mojom.h"
#include "third_party/blink/public/mojom/storage_access/storage_access_handle.mojom.h"
#include "third_party/blink/public/mojom/timing/declarative_performance_observer.mojom.h"
#include "third_party/blink/public/mojom/usb/web_usb_service.mojom.h"
#include "third_party/blink/public/mojom/wake_lock/wake_lock.mojom.h"
#include "third_party/blink/public/mojom/web_install/web_install.mojom.h"
#include "third_party/blink/public/mojom/webaudio/audio_context_manager.mojom.h"
#include "third_party/blink/public/mojom/webauthn/authenticator.mojom.h"
#include "third_party/blink/public/mojom/webid/digital_identity_request.mojom.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom.h"
#include "third_party/blink/public/mojom/webrtc/rtc_logging.mojom.h"
#include "third_party/blink/public/mojom/websockets/websocket_connector.mojom.h"
#include "third_party/blink/public/mojom/webtransport/web_transport_connector.mojom.h"
#include "third_party/blink/public/mojom/worker/dedicated_worker_host_factory.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_connector.mojom.h"
#include "third_party/blink/public/public_buildflags.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "content/browser/android/text_suggestion_host_android.h"
#include "content/browser/renderer_host/render_widget_host_view_android.h"
#include "content/common/gin_java_bridge.mojom.h"
#include "services/device/public/mojom/nfc.mojom.h"
#include "third_party/blink/public/mojom/hid/hid.mojom.h"
#include "third_party/blink/public/mojom/unhandled_tap_notifier/unhandled_tap_notifier.mojom.h"
#else  // BUILDFLAG(IS_ANDROID)
#include "content/browser/direct_sockets/direct_sockets_service_impl.h"
#include "media/mojo/mojom/renderer_extensions.mojom.h"
#include "media/mojo/mojom/speech_recognition.mojom.h"  // nogncheck
#include "third_party/blink/public/mojom/hid/hid.mojom.h"
#include "third_party/blink/public/mojom/installedapp/installed_app_provider.mojom.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_P2P_ENABLED)
#include "content/browser/renderer_host/p2p/no_op_p2p_socket_manager.h"
#include "services/network/public/mojom/p2p.mojom.h"
#endif  // BUILDFLAG(IS_P2P_ENABLED)

#if BUILDFLAG(ENABLE_COMPUTE_PRESSURE)
#include "content/browser/compute_pressure/pressure_service_for_frame.h"
#include "third_party/blink/public/mojom/compute_pressure/web_pressure_manager.mojom.h"
#endif  // BUILDFLAG(ENABLE_COMPUTE_PRESSURE)

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
#include "content/browser/date_time_chooser/date_time_chooser.h"
#endif

#if BUILDFLAG(ENABLE_MEDIA_REMOTING)
#include "media/mojo/mojom/remoting.mojom.h"
#endif  // BUILDFLAG(ENABLE_MEDIA_REMOTING)

#if BUILDFLAG(ENABLE_VR)
#include "content/browser/xr/webxr_internals/mojom/webxr_internals.mojom.h"
#include "content/browser/xr/webxr_internals/webxr_internals_ui.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "base/apple/foundation_util.h"
#include "base/files/file_path.h"
#include "content/browser/renderer_host/text_input_host_impl.h"
#include "content/public/browser/child_process_host.h"
#include "services/webnn/public/cpp/coreml_initializer.h"
#include "third_party/blink/public/mojom/input/text_input_host.mojom.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "content/browser/lock_screen/lock_screen_service_impl.h"
#include "third_party/blink/public/mojom/lock_screen/lock_screen.mojom.h"
#endif

#if BUILDFLAG(ENABLE_SMART_CARD)
#include "third_party/blink/public/mojom/smart_card/smart_card.mojom.h"
#endif

#if BUILDFLAG(IS_FUCHSIA)
#include "content/browser/renderer_host/media/fuchsia_media_cdm_provider_impl.h"
#include "media/mojo/mojom/fuchsia_media.mojom.h"
#endif

#if BUILDFLAG(ENABLE_VRP_FLAGS)
#include "components/vrp_flags/vrp_flags.h"
#include "components/vrp_flags/vrp_flags_impl.h"
#include "content/browser/vrp_flags/vrp_flags_factory_impl.h"
#endif

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
#include "services/screen_ai/public/mojom/screen_ai_service.mojom.h"
#endif

namespace blink {
class StorageKey;
}  // namespace blink

namespace content {
namespace internal {

namespace {

void BindBarcodeDetectionProvider(
    mojo::PendingReceiver<shape_detection::mojom::BarcodeDetectionProvider>
        receiver) {
  GetShapeDetectionService()->BindBarcodeDetectionProvider(std::move(receiver));
}

void BindFaceDetectionProvider(
    mojo::PendingReceiver<shape_detection::mojom::FaceDetectionProvider>
        receiver) {
  GetShapeDetectionService()->BindFaceDetectionProvider(std::move(receiver));
}

// `TextDetector` is an experimental web platform feature. Drop the receiver
// when it is disabled instead of trusting the renderer-side check.
bool IsTextDetectionEnabled() {
  return base::FeatureList::IsEnabled(blink::features::kTextDetector) ||
         base::CommandLine::ForCurrentProcess()->HasSwitch(
             switches::kEnableExperimentalWebPlatformFeatures);
}

void BindTextDetectionForFrame(
    RenderFrameHost* host,
    mojo::PendingReceiver<shape_detection::mojom::TextDetection> receiver) {
  if (!IsTextDetectionEnabled()) {
    return;
  }
  GetContentClient()->browser()->BindTextDetection(
      host->GetBrowserContext(),
      RenderFrameHostImpl::From(host)->document_associated_data(),
      std::move(receiver));
}

template <typename WorkerHost>
void BindTextDetectionForWorker(
    WorkerHost* host,
    mojo::PendingReceiver<shape_detection::mojom::TextDetection> receiver) {
  if (!IsTextDetectionEnabled()) {
    return;
  }
  GetContentClient()->browser()->BindTextDetection(
      host->GetProcessHost()->GetBrowserContext(), *host, std::move(receiver));
}

void BindTextDetectionForServiceWorker(
    ServiceWorkerHost* host,
    mojo::PendingReceiver<shape_detection::mojom::TextDetection> receiver) {
  if (!IsTextDetectionEnabled()) {
    return;
  }
  if (auto* process_host =
          RenderProcessHost::FromID(host->worker_process_id())) {
    GetContentClient()->browser()->BindTextDetection(
        process_host->GetBrowserContext(), *host, std::move(receiver));
  }
}

#if BUILDFLAG(IS_MAC)
void InitializeWebNNCacheDirAndRun(base::OnceClosure callback) {
  // SwiftShader is disabled by default, so the GPU process runs in this helper.
  // When enabled, it runs in the (GPU) helper, which has the same bundle ID.
  static const base::NoDestructor<base::FilePath> gpu_helper_app_path(
      base::apple::GetInnermostAppBundlePath(
          ChildProcessHost::GetChildPath(ChildProcessHost::CHILD_NORMAL)));
  webnn::InitializeCacheDirAndRun(*gpu_helper_app_path, std::move(callback));
}
#endif

void BindWebNNContextProvider(
    RenderProcessHost* process_host,
    WebContents* web_contents,
    mojo::PendingReceiver<webnn::mojom::WebNNContextProvider> receiver) {
  auto* process_host_impl = static_cast<RenderProcessHostImpl*>(process_host);
  BrowserContext* browser_context = process_host_impl->GetBrowserContext();
  const bool is_incognito = browser_context->IsOffTheRecord();
  const bool are_third_party_cookies_blocked =
      !GetContentClient()->browser()->AreThirdPartyCookiesGenerallyAllowed(
          browser_context, web_contents);
#if BUILDFLAG(IS_MAC)
  // Only Core ML uses this cache directory, and Core ML is skipped in both
  // modes.
  if (!is_incognito && !are_third_party_cookies_blocked) {
    InitializeWebNNCacheDirAndRun(base::BindOnce(
        &viz::GpuClient::BindWebNNContextProvider,
        process_host_impl->GetGpuClient()->GetWeakPtr(), std::move(receiver),
        is_incognito, are_third_party_cookies_blocked));
    return;
  }
#endif
  process_host_impl->GetGpuClient()->BindWebNNContextProvider(
      std::move(receiver), is_incognito, are_third_party_cookies_blocked);
}

void BindWebNNContextProviderForRenderFrame(
    RenderFrameHost* host,
    mojo::PendingReceiver<webnn::mojom::WebNNContextProvider> receiver) {
  if (!host->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kWebNN)) {
    bad_message::ReceivedBadMessage(
        host->GetProcess(),
        bad_message::BadMessageReason::
            BIBI_BIND_WEBNN_CONTEXT_PROVIDER_BLOCKED_BY_PERMISSIONS_POLICY);
    return;
  }

  BindWebNNContextProvider(host->GetProcess(),
                           WebContents::FromRenderFrameHost(host),
                           std::move(receiver));
}

template <typename WorkerHost>
bool IsWebNNPermissionsPolicyBlocked(WorkerHost* host) {
  if constexpr (std::is_same_v<WorkerHost, DedicatedWorkerHost>) {
    auto* ancestor_render_frame_host = host->GetAncestorRenderFrameHost();
    return !ancestor_render_frame_host ||
           !ancestor_render_frame_host->IsFeatureEnabled(
               network::mojom::PermissionsPolicyFeature::kWebNN);
  } else {
    // Shared workers and service workers don't have a single parent document
    // to inherit permissions policy from. Disable WebNN until the
    // permissions policy specification defines behavior for these contexts.
    // See https://github.com/w3c/webappsec-permissions-policy/issues/207.
    return true;
  }
}

template <typename WorkerHost>
void BindWebNNContextProviderForWorker(
    WorkerHost* host,
    mojo::PendingReceiver<webnn::mojom::WebNNContextProvider> receiver) {
  if (IsWebNNPermissionsPolicyBlocked(host)) {
    bad_message::ReceivedBadMessage(
        host->GetProcessHost(),
        bad_message::BadMessageReason::
            BIBI_BIND_WEBNN_CONTEXT_PROVIDER_BLOCKED_BY_PERMISSIONS_POLICY);
    return;
  }

  WebContents* web_contents = nullptr;
  if constexpr (std::is_same_v<WorkerHost, DedicatedWorkerHost>) {
    web_contents =
        WebContents::FromRenderFrameHost(host->GetAncestorRenderFrameHost());
  }
  BindWebNNContextProvider(host->GetProcessHost(), web_contents,
                           std::move(receiver));
}

void BindWebNNWeightsFileCreatorForRenderFrame(
    RenderFrameHost* host,
    mojo::PendingReceiver<webnn::mojom::WebNNWeightsFileCreator> receiver) {
  if (!host->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kWebNN)) {
    bad_message::ReceivedBadMessage(
        host->GetProcess(),
        bad_message::BadMessageReason::
            BIBI_BIND_WEBNN_WEIGHTS_FILE_CREATOR_BLOCKED_BY_PERMISSIONS_POLICY);
    return;
  }

  const bool is_incognito = host->GetBrowserContext()->IsOffTheRecord();
  webnn::WeightsFileCreatorImpl::Create(
      std::move(receiver), host->GetLastCommittedOrigin(), is_incognito);
}

template <typename WorkerHost>
url::Origin GetWebNNWorkerOrigin(WorkerHost* host);

template <>
url::Origin GetWebNNWorkerOrigin<DedicatedWorkerHost>(
    DedicatedWorkerHost* host) {
  return host->GetWorkerStorageKey().origin();
}

template <>
url::Origin GetWebNNWorkerOrigin<SharedWorkerHost>(SharedWorkerHost* host) {
  return host->GetWorkerStorageKey().origin();
}

template <>
url::Origin GetWebNNWorkerOrigin<ServiceWorkerHost>(ServiceWorkerHost* host) {
  return host->GetBucketStorageKey().origin();
}

template <typename WorkerHost>
void BindGpuApiAccessControllerForWorker(
    WorkerHost* host,
    const url::Origin& origin,
    mojo::PendingReceiver<blink::mojom::GpuApiAccessController> receiver) {
  if (RenderProcessHost* rph = host->GetProcessHost()) {
    GpuApiAccessControllerImpl::CreateForWorker(rph->GetID(), origin,
                                                std::move(receiver));
  }
}

void BindGpuApiAccessControllerForServiceWorker(
    const ServiceWorkerVersionBaseInfo& info,
    mojo::PendingReceiver<blink::mojom::GpuApiAccessController> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  GpuApiAccessControllerImpl::CreateForWorker(
      info.process_id, info.storage_key.origin(), std::move(receiver));
}

template <typename WorkerHost>
void BindWebNNWeightsFileCreatorForWorker(
    WorkerHost* host,
    mojo::PendingReceiver<webnn::mojom::WebNNWeightsFileCreator> receiver) {
  if (IsWebNNPermissionsPolicyBlocked(host)) {
    bad_message::ReceivedBadMessage(
        host->GetProcessHost(),
        bad_message::BadMessageReason::
            BIBI_BIND_WEBNN_WEIGHTS_FILE_CREATOR_BLOCKED_BY_PERMISSIONS_POLICY);
    return;
  }

  const bool is_incognito =
      host->GetProcessHost()->GetBrowserContext()->IsOffTheRecord();
  webnn::WeightsFileCreatorImpl::Create(
      std::move(receiver), GetWebNNWorkerOrigin(host), is_incognito);
}

void BindTranslationManagerForFrame(
    RenderFrameHost* host,
    mojo::PendingReceiver<blink::mojom::TranslationManager> receiver) {
  GetContentClient()->browser()->BindTranslationManager(
      host->GetProcess(), host->GetBrowserContext(),
      &RenderFrameHostImpl::From(host)->document_associated_data(),
      host->GetLastCommittedOrigin(), std::move(receiver));
}

template <typename WorkerHost>
void BindTranslationManagerForWorker(
    WorkerHost* host,
    mojo::PendingReceiver<blink::mojom::TranslationManager> receiver) {
  auto* process_host = host->GetProcessHost();
  GetContentClient()->browser()->BindTranslationManager(
      process_host, process_host->GetBrowserContext(), host,
      host->GetWorkerStorageKey().origin(), std::move(receiver));
}

void BindTranslationManagerForServiceWorker(
    ServiceWorkerHost* host,
    mojo::PendingReceiver<blink::mojom::TranslationManager> receiver) {
  if (auto* process_host =
          RenderProcessHost::FromID(host->worker_process_id())) {
    GetContentClient()->browser()->BindTranslationManager(
        process_host, process_host->GetBrowserContext(), host,
        host->GetBucketStorageKey().origin(), std::move(receiver));
  }
}

void BindLanguageDetectionDriverForFrame(
    RenderFrameHost* host,
    mojo::PendingReceiver<
        language_detection::mojom::ContentLanguageDetectionDriver> receiver) {
  GetContentClient()->browser()->BindLanguageDetectionDriver(
      host->GetBrowserContext(),
      &RenderFrameHostImpl::From(host)->document_associated_data(),
      std::move(receiver));
}

template <typename WorkerHost>
void BindLanguageDetectionDriverForWorker(
    WorkerHost* host,
    mojo::PendingReceiver<
        language_detection::mojom::ContentLanguageDetectionDriver> receiver) {
  GetContentClient()->browser()->BindLanguageDetectionDriver(
      host->GetProcessHost()->GetBrowserContext(), host, std::move(receiver));
}

void BindLanguageDetectionDriverForServiceWorker(
    ServiceWorkerHost* host,
    mojo::PendingReceiver<
        language_detection::mojom::ContentLanguageDetectionDriver> receiver) {
  if (auto* process_host =
          RenderProcessHost::FromID(host->worker_process_id())) {
    GetContentClient()->browser()->BindLanguageDetectionDriver(
        process_host->GetBrowserContext(), host, std::move(receiver));
  }
}

#if BUILDFLAG(IS_MAC)
void BindTextInputHost(
    mojo::PendingReceiver<blink::mojom::TextInputHost> receiver) {
  GetIOThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(&TextInputHostImpl::Create, std::move(receiver)));
}
#endif

void BindUkmRecorderFactory(
    mojo::PendingReceiver<ukm::mojom::UkmRecorderFactory> receiver) {
  metrics::UkmRecorderFactoryImpl::Create(ukm::UkmRecorder::Get(),
                                          std::move(receiver));
}

void AddUkmRecorderFactoryBinder(BrowserContext* browser_context,
                                 mojo::BinderMap* map) {
  // Do not bind `UkmRecorderFactory` for off-the-record contexts. Keep a
  // no-op binder registered so `BrowserInterfaceBrokerImpl` drops the
  // receiver cleanly instead of reporting a bad message.
  if (!browser_context || browser_context->IsOffTheRecord()) {
    map->Add<ukm::mojom::UkmRecorderFactory>(base::DoNothing());
    return;
  }
  map->Add<ukm::mojom::UkmRecorderFactory>(&BindUkmRecorderFactory);
}

void BindColorChooserFactoryForFrame(
    RenderFrameHost* host,
    mojo::PendingReceiver<blink::mojom::ColorChooserFactory> receiver) {
  auto* web_contents =
      static_cast<WebContentsImpl*>(WebContents::FromRenderFrameHost(host));
  web_contents->OnColorChooserFactoryReceiver(std::move(receiver));
}

void BindQuotaManagerHost(
    RenderFrameHost* host,
    mojo::PendingReceiver<blink::mojom::QuotaManagerHost> receiver) {
  RenderFrameHostImpl::From(host)
      ->GetStoragePartition()
      ->GetQuotaContext()
      ->BindQuotaManagerHost(host->GetStorageKey(), std::move(receiver));
}

void BindSharedWorkerConnector(
    RenderFrameHost* host,
    mojo::PendingReceiver<blink::mojom::SharedWorkerConnector> receiver) {
  SharedWorkerConnectorImpl::Create(*host, std::move(receiver));
}

#if BUILDFLAG(IS_ANDROID) || (BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_IOS_TVOS))
void BindDateTimeChooserForFrame(
    RenderFrameHost* host,
    mojo::PendingReceiver<blink::mojom::DateTimeChooser> receiver) {
  auto* date_time_chooser = DateTimeChooser::GetDateTimeChooser(
      WebContents::FromRenderFrameHost(host));
  date_time_chooser->OnDateTimeChooserReceiver(std::move(receiver));
}
#endif

#if BUILDFLAG(IS_ANDROID)
void BindTextSuggestionHostForFrame(
    RenderFrameHost* host,
    mojo::PendingReceiver<blink::mojom::TextSuggestionHost> receiver) {
  TextSuggestionHostAndroid::GetOrCreateForCurrentDocument(host)
      ->BindTextSuggestionHost(std::move(receiver));
}
#endif

// Get the service worker's worker process ID and post a task to bind the
// receiver on a USER_VISIBLE task runner.
// This is necessary because:
// - Binding the host itself and checking the ID on the task's thread may cause
//   a UAF if the host has been deleted in the meantime.
// - The process ID is not yet populated at the time `PopulateInterfaceBinders`
//   is called.
void BindFileUtilitiesHost(
    ServiceWorkerHost* host,
    mojo::PendingReceiver<blink::mojom::FileUtilitiesHost> receiver) {
  auto task_runner = base::ThreadPool::CreateSequencedTaskRunner(
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE});
  task_runner->PostTask(
      FROM_HERE,
      base::BindOnce(&FileUtilitiesHostImpl::Create, host->worker_process_id(),
                     std::move(receiver)));
}

// The following two functions bind the RenderFrameHost ID, the storage key, and
// the notification service creator type to the notification service creation
// function. The RenderFrameHost ID is used instead of the pointer because the
// WorkerHost may outlive the RenderFrameHost and thus causing UAF issue when
// the callback runs.
template <typename WorkerHost>
base::RepeatingCallback<
    void(mojo::PendingReceiver<blink::mojom::NotificationService>)>
BindNotificationService(
    GlobalRenderFrameHostId rfh_id,
    RenderProcessHost::NotificationServiceCreatorType creator_type,
    WorkerHost* host) {
  CHECK_NE(creator_type,
           RenderProcessHost::NotificationServiceCreatorType::kServiceWorker,
           base::NotFatalUntil::M159);
  return base::BindRepeating(
      [](WorkerHost* host, GlobalRenderFrameHostId rfh_id,
         RenderProcessHost::NotificationServiceCreatorType creator_type,
         mojo::PendingReceiver<blink::mojom::NotificationService> receiver) {
        auto* process_host =
            static_cast<RenderProcessHostImpl*>(host->GetProcessHost());
        CHECK(process_host);
        process_host->CreateNotificationService(rfh_id, creator_type,
                                                host->GetWorkerStorageKey(),
                                                std::move(receiver));
      },
      base::Unretained(host), rfh_id, creator_type);
}

base::RepeatingCallback<
    void(const ServiceWorkerVersionBaseInfo&,
         mojo::PendingReceiver<blink::mojom::NotificationService>)>
BindNotificationService(ServiceWorkerHost* host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  return base::BindRepeating(
      [](ServiceWorkerHost* host, const ServiceWorkerVersionBaseInfo& info,
         mojo::PendingReceiver<blink::mojom::NotificationService> receiver) {
        CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
        auto* process_host = static_cast<RenderProcessHostImpl*>(
            RenderProcessHost::FromID(host->worker_process_id()));

        // It's possible that the callback is run between the destruction of the
        // RenderProcessHost and the disconnection of the ServiceWorkerHost, so
        // we should add the check here to avoid unexpected behaviour if the
        // `process_host` is cast from a nullptr.
        // See `ServiceWorkerHost::GetStoragePartition()`.
        if (process_host) {
          process_host->CreateNotificationService(
              GlobalRenderFrameHostId(),
              RenderProcessHost::NotificationServiceCreatorType::kServiceWorker,
              info.storage_key, std::move(receiver));
        }
      },
      base::Unretained(host));
}

template <typename WorkerHost, typename Interface>
base::RepeatingCallback<void(mojo::PendingReceiver<Interface>)>
BindWorkerReceiver(
    void (RenderProcessHostImpl::*method)(mojo::PendingReceiver<Interface>),
    WorkerHost* host) {
  return base::BindRepeating(
      [](WorkerHost* host,
         void (RenderProcessHostImpl::*method)(
             mojo::PendingReceiver<Interface>),
         mojo::PendingReceiver<Interface> receiver) {
        auto* process_host =
            static_cast<RenderProcessHostImpl*>(host->GetProcessHost());
        if (process_host)
          (process_host->*method)(std::move(receiver));
      },
      base::Unretained(host), method);
}

template <typename WorkerHost, typename Interface>
base::RepeatingCallback<void(const url::Origin&,
                             mojo::PendingReceiver<Interface>)>
BindWorkerReceiverForOrigin(
    void (RenderProcessHostImpl::*method)(const url::Origin&,
                                          mojo::PendingReceiver<Interface>),
    WorkerHost* host) {
  return base::BindRepeating(
      [](WorkerHost* host,
         void (RenderProcessHostImpl::*method)(
             const url::Origin&, mojo::PendingReceiver<Interface>),
         const url::Origin& origin, mojo::PendingReceiver<Interface> receiver) {
        auto* process_host =
            static_cast<RenderProcessHostImpl*>(host->GetProcessHost());
        if (process_host)
          (process_host->*method)(origin, std::move(receiver));
      },
      base::Unretained(host), method);
}

template <typename WorkerHost, typename Interface>
base::RepeatingCallback<void(mojo::PendingReceiver<Interface>)>
BindWorkerReceiverForStorageKey(
    void (RenderProcessHostImpl::*method)(const blink::StorageKey&,
                                          mojo::PendingReceiver<Interface>),
    WorkerHost* host) {
  return base::BindRepeating(
      [](WorkerHost* host,
         void (RenderProcessHostImpl::*method)(
             const blink::StorageKey&, mojo::PendingReceiver<Interface>),
         mojo::PendingReceiver<Interface> receiver) {
        auto* process_host =
            static_cast<RenderProcessHostImpl*>(host->GetProcessHost());
        if (process_host)
          (process_host->*method)(host->GetWorkerStorageKey(),
                                  std::move(receiver));
      },
      base::Unretained(host), method);
}

template <typename Interface>
using StorageKeyAndBucketContextMethod =
    void (RenderProcessHostImpl::*)(const blink::StorageKey&,
                                    BucketContext&,
                                    mojo::PendingReceiver<Interface>);

template <typename WorkerHost, typename Interface>
base::RepeatingCallback<void(mojo::PendingReceiver<Interface>)>
BindWorkerReceiverForStorageKeyAndBucketContext(
    StorageKeyAndBucketContextMethod<Interface> method,
    WorkerHost* host) {
  return base::BindRepeating(
      [](WorkerHost* host, StorageKeyAndBucketContextMethod<Interface> method,
         mojo::PendingReceiver<Interface> receiver) {
        auto* process_host =
            static_cast<RenderProcessHostImpl*>(host->GetProcessHost());
        if (process_host)
          (process_host->*method)(host->GetWorkerStorageKey(), *host,
                                  std::move(receiver));
      },
      base::Unretained(host), method);
}

template <typename Interface>
base::RepeatingCallback<void(mojo::PendingReceiver<Interface>)>
BindServiceWorkerReceiver(
    void (RenderProcessHostImpl::*method)(mojo::PendingReceiver<Interface>),
    ServiceWorkerHost* host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  return base::BindRepeating(
      [](ServiceWorkerHost* host,
         void (RenderProcessHostImpl::*method)(
             mojo::PendingReceiver<Interface>),
         mojo::PendingReceiver<Interface> receiver) {
        CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
        auto* process_host = static_cast<RenderProcessHostImpl*>(
            RenderProcessHost::FromID(host->worker_process_id()));
        if (!process_host)
          return;
        (process_host->*method)(std::move(receiver));
      },
      base::Unretained(host), method);
}

template <typename Interface>
base::RepeatingCallback<void(const ServiceWorkerVersionBaseInfo&,
                             mojo::PendingReceiver<Interface>)>
BindServiceWorkerReceiverForOrigin(
    void (RenderProcessHostImpl::*method)(const url::Origin&,
                                          mojo::PendingReceiver<Interface>),
    ServiceWorkerHost* host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  return base::BindRepeating(
      [](ServiceWorkerHost* host,
         void (RenderProcessHostImpl::*method)(
             const url::Origin&, mojo::PendingReceiver<Interface>),
         const ServiceWorkerVersionBaseInfo& info,
         mojo::PendingReceiver<Interface> receiver) {
        CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
        auto origin = info.storage_key.origin();
        auto* process_host = static_cast<RenderProcessHostImpl*>(
            RenderProcessHost::FromID(host->worker_process_id()));
        if (!process_host)
          return;
        (process_host->*method)(origin, std::move(receiver));
      },
      base::Unretained(host), method);
}

template <typename Interface>
base::RepeatingCallback<void(const ServiceWorkerVersionBaseInfo&,
                             mojo::PendingReceiver<Interface>)>
BindServiceWorkerReceiverForStorageKey(
    void (RenderProcessHostImpl::*method)(const blink::StorageKey&,
                                          mojo::PendingReceiver<Interface>),
    ServiceWorkerHost* host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  return base::BindRepeating(
      [](ServiceWorkerHost* host,
         void (RenderProcessHostImpl::*method)(
             const blink::StorageKey&, mojo::PendingReceiver<Interface>),
         const ServiceWorkerVersionBaseInfo& info,
         mojo::PendingReceiver<Interface> receiver) {
        CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
        auto* process_host = static_cast<RenderProcessHostImpl*>(
            RenderProcessHost::FromID(host->worker_process_id()));
        if (!process_host)
          return;
        (process_host->*method)(info.storage_key, std::move(receiver));
      },
      base::Unretained(host), method);
}

template <typename Interface>
base::RepeatingCallback<void(const ServiceWorkerVersionBaseInfo&,
                             mojo::PendingReceiver<Interface>)>
BindServiceWorkerReceiverForStorageKeyAndBucketContext(
    StorageKeyAndBucketContextMethod<Interface> method,
    ServiceWorkerHost* host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  return base::BindRepeating(
      [](ServiceWorkerHost* host,
         StorageKeyAndBucketContextMethod<Interface> method,
         const ServiceWorkerVersionBaseInfo& info,
         mojo::PendingReceiver<Interface> receiver) {
        CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
        auto* process_host = static_cast<RenderProcessHostImpl*>(
            RenderProcessHost::FromID(host->worker_process_id()));
        if (!process_host) {
          return;
        }
        (process_host->*method)(info.storage_key, *host, std::move(receiver));
      },
      base::Unretained(host), method);
}

template <typename Interface>
void EmptyBinderForFrame(RenderFrameHost* host,
                         mojo::PendingReceiver<Interface> receiver) {
  DVLOG(1) << "Empty binder for interface " << Interface::Name_
           << " for the frame/document scope";
}

void BindBatteryMonitor(
    RenderFrameHost* host,
    mojo::PendingReceiver<device::mojom::BatteryMonitor> receiver) {
  // TODO(crbug.com/1007264, crbug.com/1290231): remove fenced frame specific
  // code when permission policy implements the battery status API support.
  if (host->IsNestedWithinFencedFrame()) {
    bad_message::ReceivedBadMessage(
        host->GetProcess(), bad_message::BadMessageReason::
                                BIBI_BIND_BATTERY_MONITOR_FOR_FENCED_FRAME);
    return;
  }
  GetDeviceService().BindBatteryMonitor(std::move(receiver));
}

void BindVibrationManager(
    RenderFrameHost* host,
    mojo::PendingReceiver<device::mojom::VibrationManager> receiver) {
  if (host->IsNestedWithinFencedFrame()) {
    bad_message::ReceivedBadMessage(
        host->GetProcess(), bad_message::BadMessageReason::
                                BIBI_BIND_VIBRATION_MANAGER_FOR_FENCED_FRAME);
    return;
  }
  GetDeviceService().BindVibrationManager(
      std::move(receiver), static_cast<RenderFrameHostImpl*>(host)
                               ->CreateVibrationManagerListener());
}

#if BUILDFLAG(ENABLE_COMPUTE_PRESSURE)
void BindPressureManager(
    RenderFrameHost* host,
    mojo::PendingReceiver<blink::mojom::WebPressureManager> receiver) {
  if (!network::IsOriginPotentiallyTrustworthy(
          host->GetLastCommittedOrigin())) {
    bad_message::ReceivedBadMessage(
        host->GetProcess(), bad_message::BadMessageReason::
                                BIBI_BIND_PRESSURE_MANAGER_FOR_INSECURE_ORIGIN);
    return;
  }

  if (host->IsNestedWithinFencedFrame()) {
    // The renderer is supposed to disallow the use of compute pressure API
    // when inside a fenced frame. Anything getting past the renderer checks
    // must be marked as a bad request.
    bad_message::ReceivedBadMessage(
        host->GetProcess(), bad_message::BadMessageReason::
                                BIBI_BIND_PRESSURE_MANAGER_FOR_FENCED_FRAME);
    return;
  }

  if (!host->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kComputePressure)) {
    bad_message::ReceivedBadMessage(
        host->GetProcess(),
        bad_message::BadMessageReason::
            BIBI_BIND_PRESSURE_MANAGER_BLOCKED_BY_PERMISSIONS_POLICY);
    return;
  }

  PressureServiceForFrame::GetOrCreateForCurrentDocument(host)->BindReceiver(
      std::move(receiver));
}
#endif  // BUILDFLAG(ENABLE_COMPUTE_PRESSURE)

void BindMediaPlayerObserverClientHandler(
    RenderFrameHost* frame_host,
    mojo::PendingReceiver<media::mojom::MediaPlayerObserverClient> receiver) {
  WebContentsImpl* web_contents = static_cast<WebContentsImpl*>(
      WebContents::FromRenderFrameHost(frame_host));
  web_contents->media_web_contents_observer()->BindMediaPlayerObserverClient(
      std::move(receiver));
}

#if BUILDFLAG(IS_P2P_ENABLED)
void BindSocketManager(
    RenderFrameHost* frame,
    mojo::PendingReceiver<network::mojom::P2PSocketManager> receiver) {
  // If WebRTC is blocked by the document's Connection Allowlist, bind a no-op
  // P2PSocketManager so that no sockets are ever created, while still letting
  // the renderer fail gracefully (see NoOpP2PSocketManager). It is possible
  // that a renderer which does not allow WebRTC could still reach this
  // interface. TODO(crbug.com/571239543): Disable all WebRTC connections on the
  // renderer side.
  if (!IsWebRTCAllowedByConnectionAllowlist(frame)) {
    NoOpP2PSocketManager::Create(std::move(receiver));
    return;
  }

  static_cast<RenderProcessHostImpl*>(frame->GetProcess())
      ->BindP2PSocketManager(
          frame->GetIsolationInfoForSubresources().network_anonymization_key(),
          std::move(receiver), frame->GetGlobalId());
}
#endif  // BUILDFLAG(IS_P2P_ENABLED)

void BindImageCaptureImpl(
    RenderFrameHost* frame_host,
    mojo::PendingReceiver<media::mojom::ImageCapture> receiver) {
  ImageCaptureImpl::Create(frame_host, std::move(receiver));
}

void BindCrossOriginStorageManager(
    RenderFrameHost* frame_host,
    mojo::PendingReceiver<blink::mojom::CrossOriginStorageManager> receiver) {
  if (!frame_host->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kCrossOriginStorage)) {
    // Drop cleanly rather than reporting a bad message: pre-commit frames and
    // reused `RenderFrameHost`s transitioning off an initial empty document can
    // race unassociated `BrowserInterfaceBroker` requests with
    // `NavigationClient` commits.
    return;
  }
  CrossOriginStorageManagerImpl::BindForFrame(frame_host, std::move(receiver));
}

void BindCrossOriginStorageManagerForDedicatedWorker(
    DedicatedWorkerHost* host,
    mojo::PendingReceiver<blink::mojom::CrossOriginStorageManager> receiver) {
  if (base::FeatureList::IsEnabled(
          blink::features::kPermissionsPolicyForDedicatedWorkers)) {
    if (!host->IsFeatureEnabled(
            network::mojom::PermissionsPolicyFeature::kCrossOriginStorage)) {
      // Drop cleanly rather than reporting a bad message:
      // `creator_permissions_policy_` is snapshotted at worker creation over an
      // unassociated pipe, so an initial-empty-document or synchronous
      // `about:blank` commit can legitimately leave it stricter than Blink's
      // policy.
      return;
    }
  } else {
    // TODO(crbug.com/547302825): Remove this fallback once
    // `PermissionsPolicyForDedicatedWorkers` is enabled by default.
    RenderFrameHostImpl* ancestor_render_frame_host =
        host->GetAncestorRenderFrameHost();
    if (!ancestor_render_frame_host ||
        !ancestor_render_frame_host->IsFeatureEnabled(
            network::mojom::PermissionsPolicyFeature::kCrossOriginStorage)) {
      // Drop cleanly rather than reporting a bad message: the ancestor frame
      // may be detached, or a synchronous `about:blank` commit may have
      // downgraded its Permissions Policy without terminating this live
      // `DedicatedWorker`.
      return;
    }
  }
  CrossOriginStorageManagerImpl::BindForWorker(
      host, host->GetProcessHost(), host->GetWorkerStorageKey(),
      host->creator_cos_scope_ceiling(), host->creator_document(),
      std::move(receiver));
}

void BindCrossOriginStorageManagerForSharedWorker(
    SharedWorkerHost* host,
    mojo::PendingReceiver<blink::mojom::CrossOriginStorageManager> receiver) {
  // Without `PermissionsPolicyForSharedWorkers`, shared workers have no
  // initialized Permissions Policy to inherit from or restrict via headers.
  // Disallow Cross-Origin Storage in shared workers until that feature is
  // enabled, preventing Permissions Policy bypasses.
  if (!base::FeatureList::IsEnabled(
          blink::features::kPermissionsPolicyForSharedWorkers) ||
      !host->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kCrossOriginStorage)) {
    bad_message::ReceivedBadMessage(
        host->GetProcessHost(),
        bad_message::BadMessageReason::
            BIBI_BIND_CROSS_ORIGIN_STORAGE_MANAGER_BLOCKED_BY_PERMISSIONS_POLICY);
    return;
  }

  CrossOriginStorageManagerImpl::BindForWorker(
      host, host->GetProcessHost(), host->GetWorkerStorageKey(),
      host->creator_cos_scope_ceiling(), host->creator_document(),
      std::move(receiver));
}

void BindDevicePostureProvider(
    RenderFrameHost* frame_host,
    mojo::PendingReceiver<blink::mojom::DevicePostureProvider> receiver) {
  DevicePostureProviderImpl::GetOrCreate(
      WebContents::FromRenderFrameHost(frame_host))
      ->Bind(std::move(receiver));
}

void BindPictureInPictureService(
    RenderFrameHost* host,
    mojo::PendingReceiver<blink::mojom::PictureInPictureService> receiver) {
  // Fenced frames are not allowed to use Picture-in-Picture.
  if (host->IsNestedWithinFencedFrame()) {
    bad_message::ReceivedBadMessage(
        host->GetProcess(),
        bad_message::BadMessageReason::
            BIBI_BIND_PICTURE_IN_PICTURE_SERVICE_FOR_FENCED_FRAME);
    return;
  }

  // Enforce Permissions Policy browser-side.
  if (!host->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kPictureInPicture)) {
    bad_message::ReceivedBadMessage(
        host->GetProcess(),
        bad_message::BadMessageReason::
            BIBI_BIND_PICTURE_IN_PICTURE_SERVICE_BLOCKED_BY_PERMISSIONS_POLICY);
    return;
  }

  PictureInPictureServiceImpl::Create(host, std::move(receiver));
}

void BindWebOTPService(
    RenderFrameHost* host,
    mojo::PendingReceiver<blink::mojom::WebOTPService> receiver) {
  // Blink checks the "otp-credentials" Permissions Policy before requesting
  // WebOTPService, but a compromised renderer can skip that check.
  if (!host->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kOTPCredentials)) {
    bad_message::ReceivedBadMessage(
        host->GetProcess(),
        bad_message::BadMessageReason::
            BIBI_BIND_WEBOTP_SERVICE_BLOCKED_BY_PERMISSIONS_POLICY);
    return;
  }

  RenderFrameHostImpl::From(host)->BindWebOTPServiceReceiver(
      std::move(receiver));
}

template <auto Method, typename Interface>
void BindRenderFrameHostImpl(RenderFrameHost* host,
                             mojo::PendingReceiver<Interface> receiver)
  requires std::invocable<decltype(Method),
                          RenderFrameHostImpl*,
                          mojo::PendingReceiver<Interface>>
{
  (RenderFrameHostImpl::From(host)->*Method)(std::move(receiver));
}

void BindMidiSessionProvider(
    RenderFrameHost* host,
    mojo::PendingReceiver<midi::mojom::MidiSessionProvider> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  if (!host->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kMidiFeature)) {
    if (base::FeatureList::IsEnabled(
            features::kMidiPermissionsPolicyBadMessage)) {
      bad_message::ReceivedBadMessage(
          host->GetProcess(),
          bad_message::BadMessageReason::
              BIBI_BIND_MIDI_SESSION_PROVIDER_BLOCKED_BY_PERMISSIONS_POLICY);
    }
    return;
  }

  BrowserContext* browser_context = host->GetBrowserContext();
  PermissionController* permission_controller =
      browser_context->GetPermissionController();

  auto midi_descriptor =
      PermissionDescriptorUtil::CreatePermissionDescriptorForPermissionType(
          blink::PermissionType::MIDI);
  const blink::mojom::PermissionStatus midi_status =
      permission_controller->GetPermissionStatusForCurrentDocument(
          midi_descriptor, host);
  if (midi_status == blink::mojom::PermissionStatus::GRANTED) {
    ChildProcessSecurityPolicyImpl::GetInstance()->GrantSendMidiMessage(
        host->GetProcess()->GetID().GetUnsafeValue());
  }

  auto midi_sysex_descriptor =
      PermissionDescriptorUtil::CreatePermissionDescriptorForPermissionType(
          blink::PermissionType::MIDI_SYSEX);
  const blink::mojom::PermissionStatus midi_sysex_status =
      permission_controller->GetPermissionStatusForCurrentDocument(
          midi_sysex_descriptor, host);
  if (midi_sysex_status == blink::mojom::PermissionStatus::GRANTED) {
    ChildProcessSecurityPolicyImpl::GetInstance()->GrantSendMidiSysExMessage(
        host->GetProcess()->GetID().GetUnsafeValue());
  }

  if (BrowserMainLoop::GetInstance()) {
    GetIOThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(&MidiHost::BindReceiver, host->GetProcess()->GetID(),
                       host->GetWeakDocumentPtr(), midi_status,
                       midi_sysex_status,
                       BrowserMainLoop::GetInstance()->midi_service(),
                       std::move(receiver)));
  }
}

}  // namespace

// Documents/frames
void PopulateBinderMapWithContext(
    RenderFrameHostImpl* host,
    mojo::BinderMapWithContext<RenderFrameHost*>* map) {
  // Register empty binders for interfaces not bound by content but requested
  // by blink.
  // This avoids renderer kills when no binder is found in the absence of the
  // production embedder (such as in tests).
  map->Add<blink::mojom::NoStatePrefetchProcessor>(
      &EmptyBinderForFrame<blink::mojom::NoStatePrefetchProcessor>);
  map->Add<payments::mojom::PaymentRequest>(
      &EmptyBinderForFrame<payments::mojom::PaymentRequest>);
  map->Add<blink::mojom::AnchorElementMetricsHost>(
      &EmptyBinderForFrame<blink::mojom::AnchorElementMetricsHost>);
  map->Add<blink::mojom::CredentialManager>(
      &EmptyBinderForFrame<blink::mojom::CredentialManager>);
  map->Add<blink::mojom::LCPCriticalPathPredictorHost>(
      &EmptyBinderForFrame<blink::mojom::LCPCriticalPathPredictorHost>);
  map->Add<blink::mojom::ScriptToolHost>(
      &EmptyBinderForFrame<blink::mojom::ScriptToolHost>);
  map->Add<blink::mojom::WebInstallService>(
      &EmptyBinderForFrame<blink::mojom::WebInstallService>);

  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kExposeInternalsForTesting)) {
    map->Add<blink::mojom::FrameWidgetHost>(base::BindRepeating(
        [](RenderFrameHost* host,
           mojo::PendingReceiver<blink::mojom::FrameWidgetHost> receiver) {
          static_cast<RenderFrameHostImpl*>(host)
              ->GetRenderWidgetHost()
              ->BindFrameWidgetHostReceiver(std::move(receiver));
        }));
  }

  map->Add<blink::mojom::DeclarativePerformanceObserverHost>(
      base::BindRepeating(&DeclarativePerformanceObserver::Bind));
#if !BUILDFLAG(IS_ANDROID)
  map->Add<blink::mojom::DirectSocketsService>(
      &DirectSocketsServiceImpl::CreateForFrame);
  map->Add<media::mojom::SpeechRecognitionContext>(
      &EmptyBinderForFrame<media::mojom::SpeechRecognitionContext>);
  map->Add<media::mojom::SpeechRecognitionClientBrowserInterface>(
      &EmptyBinderForFrame<
          media::mojom::SpeechRecognitionClientBrowserInterface>);
  map->Add<media::mojom::ExternalAudioRendererNotifier>(
      &EmptyBinderForFrame<media::mojom::ExternalAudioRendererNotifier>);
  map->Add<media::mojom::MediaPlayerObserverClient>(
      &EmptyBinderForFrame<media::mojom::MediaPlayerObserverClient>);
#endif
#if BUILDFLAG(ENABLE_UNHANDLED_TAP)
  map->Add<blink::mojom::UnhandledTapNotifier>(
      &EmptyBinderForFrame<blink::mojom::UnhandledTapNotifier>);
#endif
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  map->Add<screen_ai::mojom::ScreenAIAnnotator>(
      &EmptyBinderForFrame<screen_ai::mojom::ScreenAIAnnotator>);
#endif

  map->Add<blink::mojom::AudioContextManager>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::GetAudioContextManager>);

  map->Add<blink::mojom::CacheStorage>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::BindCacheStorage>);

  map->Add<blink::mojom::CodeCacheHost>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::CreateCodeCacheHost>);

  map->Add<blink::mojom::BlobURLStore>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::BindBlobUrlStoreReceiver>);

#if BUILDFLAG(ENABLE_COMPUTE_PRESSURE)
  if (base::FeatureList::IsEnabled(blink::features::kComputePressure)) {
    map->Add<blink::mojom::WebPressureManager>(&BindPressureManager);
  }
#endif  // BUILDFLAG(ENABLE_COMPUTE_PRESSURE)

  map->Add<blink::mojom::ContactsManager>(&ContactsManagerImpl::Create);

  map->Add<blink::mojom::ContentSecurityNotifier>(base::BindRepeating(
      [](RenderFrameHost* host,
         mojo::PendingReceiver<blink::mojom::ContentSecurityNotifier>
             receiver) {
        mojo::MakeSelfOwnedReceiver(std::make_unique<ContentSecurityNotifier>(
                                        host->GetWeakDocumentPtr()),
                                    std::move(receiver));
      }));

  if (base::FeatureList::IsEnabled(blink::features::kCrossOriginStorage)) {
    map->Add<blink::mojom::CrossOriginStorageManager>(
        base::BindRepeating(&BindCrossOriginStorageManager));
  }

  map->Add<blink::mojom::DedicatedWorkerHostFactory>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::CreateDedicatedWorkerHostFactory>);

  map->Add<blink::mojom::DevicePostureProvider>(&BindDevicePostureProvider);

  map->Add<blink::mojom::FeatureObserver>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::GetFeatureObserver>);

  map->Add<blink::mojom::FileSystemAccessManager>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::GetFileSystemAccessManager>);

  map->Add<blink::mojom::FileSystemManager>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::GetFileSystemManager>);

  if (base::FeatureList::IsEnabled(blink::features::kFontAccess)) {
    map->Add<blink::mojom::FontAccessManager>(
        &BindRenderFrameHostImpl<&RenderFrameHostImpl::GetFontAccessManager>);
  }

  map->Add<device::mojom::GamepadHapticsManager>(base::BindRepeating(
      [](RenderFrameHost* host,
         mojo::PendingReceiver<device::mojom::GamepadHapticsManager> receiver) {
        if (!host->IsFeatureEnabled(
                network::mojom::PermissionsPolicyFeature::kGamepad)) {
          if (base::FeatureList::IsEnabled(
                  features::kEnforceGamepadPermissionsPolicy)) {
            bad_message::ReceivedBadMessage(
                host->GetProcess(),
                bad_message::BadMessageReason::
                    BIBI_BIND_GAMEPAD_HAPTICS_MANAGER_BLOCKED_BY_PERMISSIONS_POLICY);
            return;
          }
        }
        device::GamepadHapticsManager::Create(host, std::move(receiver));
      }));

  map->Add<blink::mojom::GeolocationService>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::GetGeolocationService>);

  map->Add<blink::mojom::IdleManager>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::BindIdleManager>);

#if BUILDFLAG(ENABLE_MDNS)
  map->Add<network::mojom::MdnsResponder>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::CreateMdnsResponder>);
#endif  // BUILDFLAG(ENABLE_MDNS)

  // BrowserMainLoop::GetInstance() may be null on unit tests.
  if (BrowserMainLoop::GetInstance()) {
    map->Add<midi::mojom::MidiSessionProvider>(
        base::BindRepeating(&BindMidiSessionProvider));
  }

  map->Add<media::mojom::MediaPlayerObserverClient>(
      &BindMediaPlayerObserverClientHandler);

  map->Add<blink::mojom::NotificationService>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::CreateNotificationService>);

#if BUILDFLAG(IS_P2P_ENABLED)
  map->Add<network::mojom::P2PSocketManager>(&BindSocketManager);
#endif  // BUILDFLAG(IS_P2P_ENABLED)

  map->Add<blink::mojom::PeerConnectionTrackerHost>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::BindPeerConnectionTrackerHost>);

  map->Add<blink::mojom::PermissionService>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::CreatePermissionService>);

  map->Add<blink::mojom::PresentationReceiverService>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::GetPresentationReceiverService>);

  map->Add<blink::mojom::PresentationService>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::GetPresentationService>);

  map->Add<blink::mojom::QuotaManagerHost>(&BindQuotaManagerHost);

  map->Add<blink::mojom::ReportingServiceProxy>(
      &CreateReportingServiceProxyForFrame);

  map->Add<blink::mojom::SharedWorkerConnector>(&BindSharedWorkerConnector);

  map->Add<media::mojom::SpeechRecognizer>(
      base::BindRepeating(&SpeechRecognitionDispatcherHost::Create,
                          host->GetGlobalId()),
      GetIOThreadTaskRunner({}));

  map->Add<blink::mojom::SpeechSynthesis>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::GetSpeechSynthesis>);

#if !BUILDFLAG(IS_ANDROID)
  map->Add<blink::mojom::DeviceAPIService>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::GetDeviceInfoService>);
  map->Add<blink::mojom::ManagedConfigurationService>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::GetManagedConfigurationService>);
#endif  // !BUILDFLAG(IS_ANDROID)

  map->Add<blink::mojom::WebUsbService>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::CreateWebUsbService>);

  map->Add<blink::mojom::WebSocketConnector>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::CreateWebSocketConnector>);

  map->Add<blink::mojom::LockManager>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::CreateLockManager>);

  map->Add<blink::mojom::IDBFactory>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::CreateIDBFactory>);

  map->Add<blink::mojom::BucketManagerHost>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::CreateBucketManagerHost>);

  map->Add<blink::mojom::FileChooser>(&FileChooserImpl::Create);

  map->Add<blink::mojom::FileUtilitiesHost>(
      base::BindRepeating(&FileUtilitiesHostImpl::Create,
                          host->GetProcess()->GetID()),
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE}));

  map->Add<device::mojom::GamepadMonitor>(base::BindRepeating(
      [](RenderFrameHost* host,
         mojo::PendingReceiver<device::mojom::GamepadMonitor> receiver) {
        if (!host->IsFeatureEnabled(
                network::mojom::PermissionsPolicyFeature::kGamepad)) {
          if (base::FeatureList::IsEnabled(
                  features::kEnforceGamepadPermissionsPolicy)) {
            bad_message::ReceivedBadMessage(
                host->GetProcess(),
                bad_message::BadMessageReason::
                    BIBI_BIND_GAMEPAD_MONITOR_BLOCKED_BY_PERMISSIONS_POLICY);
            return;
          }
        }
        device::GamepadMonitor::Create(host, std::move(receiver));
      }));

  map->Add<blink::mojom::WebSensorProvider>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::GetSensorProvider>);

  map->Add<payments::mojom::PaymentManager>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::CreatePaymentManager>);

  map->Add<handwriting::mojom::HandwritingRecognitionService>(
      &CreateHandwritingRecognitionService);

  map->Add<blink::mojom::GpuApiAccessController>(
      &GpuApiAccessControllerImpl::CreateForRenderFrame);

  if (base::FeatureList::IsEnabled(
          webnn::mojom::features::kWebMachineLearningNeuralNetwork)) {
    map->Add<webnn::mojom::WebNNContextProvider>(
        &BindWebNNContextProviderForRenderFrame);
    map->Add<webnn::mojom::WebNNWeightsFileCreator>(
        &BindWebNNWeightsFileCreatorForRenderFrame);
  }

  map->Add<blink::mojom::WebBluetoothService>(
      &WebBluetoothServiceImpl::BindIfAllowed);

  map->Add<blink::mojom::PushMessaging>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::GetPushMessaging>);

  map->Add<blink::mojom::WebTransportConnector>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::CreateWebTransportConnector>);

  // BrowserMainLoop::GetInstance() may be null on unit tests.
  if (BrowserMainLoop::GetInstance()) {
    // BrowserMainLoop, which owns MediaStreamManager, is alive for the lifetime
    // of Mojo communication (see BrowserMainLoop::ShutdownThreadsAndCleanUp(),
    // which shuts down Mojo). Hence, passing that MediaStreamManager instance
    // as a raw pointer here is safe.
    MediaStreamManager* media_stream_manager =
        BrowserMainLoop::GetInstance()->media_stream_manager();

    map->Add<blink::mojom::MediaDevicesDispatcherHost>(
        base::BindRepeating(
            &MediaDevicesDispatcherHost::Create,
            host->GetMainFrame()->GetGlobalFrameToken(), host->GetGlobalId(),
            base::Unretained(media_stream_manager),
            /*is_outermost_main_frame=*/host->GetParentOrOuterDocument() ==
                nullptr),
        GetIOThreadTaskRunner({}));

    map->Add<blink::mojom::MediaStreamDispatcherHost>(base::BindRepeating(
        &DocumentMediaStreamHostTracker::BindMediaStreamDispatcherHost));

    map->Add<media::mojom::VideoCaptureHost>(base::BindRepeating(
        &DocumentMediaStreamHostTracker::BindVideoCaptureHost));
  }

  map->Add<blink::mojom::RTCLoggingDispatcher>(
      base::BindRepeating(&RTCLoggingDispatcherImpl::Create));

  map->Add<blink::mojom::RendererAudioInputStreamFactory>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::CreateAudioInputStreamFactory>);

  map->Add<blink::mojom::RendererAudioOutputStreamFactory>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::CreateAudioOutputStreamFactory>);

  map->Add<media::mojom::ImageCapture>(&BindImageCaptureImpl);

  map->Add<media::mojom::InterfaceFactory>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::BindMediaInterfaceFactoryReceiver>);

#if BUILDFLAG(ENABLE_LIBRARY_CDMS) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
  map->Add<media::mojom::KeySystemSupport>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::BindKeySystemSupportReceiver>);
#endif

  map->Add<media::mojom::MediaMetricsProvider>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::BindMediaMetricsProviderReceiver>);

  map->Add<media::mojom::VideoEncoderMetricsProvider>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::BindVideoEncoderMetricsProviderReceiver>);

  map->Add<media::mojom::WebrtcVideoPerfRecorder>(base::BindRepeating(
      [](RenderFrameHost* host,
         mojo::PendingReceiver<media::mojom::WebrtcVideoPerfRecorder>
             receiver) {
        CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
        media::WebrtcVideoPerfRecorder::Create(
            BrowserContextImpl::From(host->GetBrowserContext())
                ->GetWebrtcVideoPerfHistory(),
            std::move(receiver));
      }));

  map->Add<media::mojom::WebrtcVideoPerfHistory>(base::BindRepeating(
      [](RenderFrameHost* host,
         mojo::PendingReceiver<media::mojom::WebrtcVideoPerfHistory> receiver) {
        CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
        BrowserContextImpl::From(host->GetBrowserContext())
            ->GetWebrtcVideoPerfHistory()
            ->BindReceiver(std::move(receiver));
      }));

#if BUILDFLAG(ENABLE_MEDIA_REMOTING)
  map->Add<media::mojom::RemoterFactory>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::BindMediaRemoterFactoryReceiver>);
#endif

  map->Add<blink::mojom::OneShotBackgroundSyncService>(
      &OneShotBackgroundSyncServiceImpl::CreateForFrame);

  map->Add<blink::mojom::PeriodicBackgroundSyncService>(
      &PeriodicBackgroundSyncServiceImpl::CreateForFrame);

  map->Add<media::mojom::VideoDecodePerfHistory>(base::BindRepeating(
      [](RenderFrameHost* host,
         mojo::PendingReceiver<media::mojom::VideoDecodePerfHistory> receiver) {
        host->GetProcess()->BindVideoDecodePerfHistory(std::move(receiver));
      }));

  if (base::FeatureList::IsEnabled(features::kDeviceBoundSessionJsApi)) {
    map->Add<network::mojom::RestrictedDeviceBoundSessionManager>(
        &BindRenderFrameHostImpl<
            &RenderFrameHostImpl::BindRestrictedDeviceBoundSessionManager>);
  }

  map->Add<network::mojom::RestrictedCookieManager>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::BindRestrictedCookieManager>);

  map->Add<network::mojom::TrustTokenQueryAnswerer>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::BindTrustTokenQueryAnswerer>);

  map->Add<shape_detection::mojom::BarcodeDetectionProvider>(
      base::BindRepeating(
          [](RenderFrameHost* host,
             mojo::PendingReceiver<
                 shape_detection::mojom::BarcodeDetectionProvider> receiver) {
            BindBarcodeDetectionProvider(std::move(receiver));
          }));

  map->Add<shape_detection::mojom::FaceDetectionProvider>(base::BindRepeating(
      [](RenderFrameHost* host,
         mojo::PendingReceiver<shape_detection::mojom::FaceDetectionProvider>
             receiver) { BindFaceDetectionProvider(std::move(receiver)); }));

  map->Add<shape_detection::mojom::TextDetection>(&BindTextDetectionForFrame);

  auto* command_line = base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(switches::kEnableGpuBenchmarking)) {
    map->Add<mojom::InputInjector>(
        &BindRenderFrameHostImpl<
            &RenderFrameHostImpl::BindInputInjectorReceiver>);
  }

#if BUILDFLAG(IS_ANDROID) || (BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_IOS_TVOS))
  map->Add<device::mojom::NFC>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::BindNFCReceiver>);
#else
  map->Add<blink::mojom::InstalledAppProvider>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::CreateInstalledAppProvider>);
#endif  // BUILDFLAG(IS_ANDROID) || (BUILDFLAG(IS_IOS) &&
        // !BUILDFLAG(IS_IOS_TVOS))

#if !BUILDFLAG(IS_IOS)
  map->Add<blink::mojom::HidService>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::GetHidService>);
#endif  // !BUILDFLAG(IS_IOS)

  map->Add<blink::mojom::SerialService>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::BindSerialService>);

#if BUILDFLAG(ENABLE_SMART_CARD)
  map->Add<blink::mojom::SmartCardService>(
      &BindRenderFrameHostImpl<&RenderFrameHostImpl::GetSmartCardService>);
#endif

#if BUILDFLAG(IS_MAC)
  map->Add<blink::mojom::TextInputHost>(base::BindRepeating(
      [](RenderFrameHost* host,
         mojo::PendingReceiver<blink::mojom::TextInputHost> receiver) {
        BindTextInputHost(std::move(receiver));
      }));
#endif

  map->Add<blink::mojom::RenderAccessibilityHost>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::BindRenderAccessibilityHost>);

  map->Add<blink::mojom::NonAssociatedLocalFrameHost>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::BindNonAssociatedLocalFrameHost>);

  map->Add<blink::mojom::AIManager>(base::BindRepeating(
      [](ContentBrowserClient* browser_client, RenderFrameHost* host,
         mojo::PendingReceiver<blink::mojom::AIManager> receiver) {
        browser_client->BindAIManager(
            host->GetBrowserContext(),
            &RenderFrameHostImpl::From(host)->document_associated_data(), host,
            std::move(receiver));
      },
      base::Unretained(GetContentClient()->browser())));

#if BUILDFLAG(IS_FUCHSIA)
  map->Add<media::mojom::FuchsiaMediaCodecProvider>(base::BindRepeating(
      [](RenderFrameHost* host,
         mojo::PendingReceiver<media::mojom::FuchsiaMediaCodecProvider>
             receiver) {
        host->GetProcess()->BindMediaCodecProvider(std::move(receiver));
      }));
#endif

  map->Add<blink::mojom::TranslationManager>(&BindTranslationManagerForFrame);
  map->Add<language_detection::mojom::ContentLanguageDetectionDriver>(
      &BindLanguageDetectionDriverForFrame);

  map->Add<blink::mojom::BackgroundFetchService>(
      &BackgroundFetchServiceImpl::CreateForFrame);
  map->Add<device::mojom::BatteryMonitor>(&BindBatteryMonitor);
  map->Add<blink::mojom::ColorChooserFactory>(&BindColorChooserFactoryForFrame);
  map->Add<blink::mojom::EyeDropperChooser>(&EyeDropperChooserImpl::Create);
  map->Add<device::mojom::HapticsService>(&HapticsServiceImpl::Create);
  map->Add<blink::mojom::CookieStore>(
      &CookieStoreManager::BindReceiverForFrame);
  map->Add<blink::mojom::ContentIndexService>(
      &ContentIndexServiceImpl::CreateForFrame);
  map->Add<blink::mojom::KeyboardLockService>(
      &KeyboardLockServiceImpl::CreateMojoService);
  map->Add<blink::mojom::MediaSessionService>(&MediaSessionServiceImpl::Create);
  map->Add<blink::mojom::PictureInPictureService>(&BindPictureInPictureService);
  map->Add<blink::mojom::WakeLockService>(&WakeLockServiceImpl::Create);
#if BUILDFLAG(ENABLE_VR)
  map->Add<device::mojom::VRService>(&VRServiceImpl::Create);
#else
  map->Add<device::mojom::VRService>(
      &EmptyBinderForFrame<device::mojom::VRService>);
#endif
  RegisterWebUIControllerInterfaceBinder<storage::mojom::IdbInternalsHandler,
                                         indexed_db::IndexedDBInternalsUI>(map);
  RegisterWebUIControllerInterfaceBinder<::mojom::ProcessInternalsHandler,
                                         ProcessInternalsUI>(map);
  RegisterWebUIControllerInterfaceBinder<storage::mojom::QuotaInternalsHandler,
                                         QuotaInternalsUI>(map);
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_FUCHSIA)
  RegisterWebUIControllerInterfaceBinder<
      traces_internals::mojom::TracesInternalsHandlerFactory,
      TracesInternalsUI>(map);
#endif
#if BUILDFLAG(ENABLE_VR)
  RegisterWebUIControllerInterfaceBinder<webxr::mojom::WebXrInternalsHandler,
                                         WebXrInternalsUI>(map);
#endif
#if BUILDFLAG(IS_ANDROID) || (BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_IOS_TVOS))
  map->Add<blink::mojom::DateTimeChooser>(&BindDateTimeChooserForFrame);
#endif
#if BUILDFLAG(IS_ANDROID)
  map->Add<blink::mojom::TextSuggestionHost>(&BindTextSuggestionHostForFrame);
#else
  map->Add<blink::mojom::TextSuggestionHost>(
      &EmptyBinderForFrame<blink::mojom::TextSuggestionHost>);
#endif  // BUILDFLAG(IS_ANDROID)

  map->Add<blink::mojom::Authenticator>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::GetWebAuthenticationService>);
  if (base::FeatureList::IsEnabled(features::kWebOTP)) {
    map->Add<blink::mojom::WebOTPService>(&BindWebOTPService);
  }
  map->Add<blink::mojom::DigitalIdentityRequest>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::BindDigitalIdentityRequestReceiver>);
  map->Add<blink::mojom::FederatedRequestService>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::BindFederatedRequestServiceReceiver>);
  map->Add<payments::mojom::SecurePaymentConfirmationService>(
      &BindRenderFrameHostImpl<
          &RenderFrameHostImpl::CreateSecurePaymentConfirmationService>);

  map->Add<blink::mojom::ClipboardHost>(&ClipboardHostImpl::Create);
  map->Add<blink::mojom::SpeculationHost>(&SpeculationHostImpl::Bind);
  map->Add<blink::mojom::AnchorElementInteractionHost>(
      &AnchorElementInteractionHostImpl::Create);

  map->Add<device::mojom::VibrationManager>(&BindVibrationManager);

#if BUILDFLAG(IS_CHROMEOS)
  if (base::FeatureList::IsEnabled(features::kWebLockScreenApi)) {
    map->Add<blink::mojom::LockScreenService>(&LockScreenServiceImpl::Create);
  }
#endif

#if BUILDFLAG(IS_FUCHSIA)
  map->Add<media::mojom::FuchsiaMediaCdmProvider>(
      &FuchsiaMediaCdmProviderImpl::Bind);
#endif

#if BUILDFLAG(ENABLE_VRP_FLAGS)
  if (vrp_flags::IsEnabled()) {
    map->Add<vrp_flags::mojom::VrpFlagsFactory>(base::BindRepeating(
        [](content::RenderFrameHost* frame_host,
           mojo::PendingReceiver<vrp_flags::mojom::VrpFlagsFactory> receiver) {
          VrpFlagsFactoryImpl::Bind(frame_host, std::move(receiver));
        }));
  }
#endif

  map->Add<blink::mojom::OriginTrialStateHost>(
      &OriginTrialStateHostImpl::Create);
  map->Add<blink::mojom::StorageAccessHandle>(&StorageAccessHandle::Create);

  map->Add<optimization_guide::mojom::ModelBroker>(
      &EmptyBinderForFrame<optimization_guide::mojom::ModelBroker>);

  // This should be last to allow overrides of any interface.
  GetContentClient()->browser()->RegisterBrowserInterfaceBindersForFrame(host,
                                                                         map);
}

void PopulateBinderMap(RenderFrameHostImpl* host, mojo::BinderMap* map) {
  // This function is here for compatibility, it is deprecated to allow
  // RegisterBrowserInterfaceBindersForFrame to override base implementations.
  // Please do not add any interfaces here.
}

RenderFrameHost* GetContextForHost(RenderFrameHostImpl* host) {
  return host;
}

// Dedicated workers
const url::Origin& GetContextForHost(DedicatedWorkerHost* host) {
  return host->GetWorkerStorageKey().origin();
}

void PopulateDedicatedWorkerBinders(DedicatedWorkerHost* host,
                                    mojo::BinderMap* map) {
  // Do nothing for interfaces that the renderer might request, but doesn't
  // always expect to be bound.
  map->Add<blink::mojom::FeatureObserver>(base::DoNothing());

  // static binders
  map->Add<shape_detection::mojom::BarcodeDetectionProvider>(
      &BindBarcodeDetectionProvider);
  map->Add<shape_detection::mojom::FaceDetectionProvider>(
      &BindFaceDetectionProvider);
  AddUkmRecorderFactoryBinder(host->GetProcessHost()->GetBrowserContext(), map);

  // worker host binders
  // base::Unretained(host) is safe because the map is owned by
  // |DedicatedWorkerHost::broker_|.
  map->Add<shape_detection::mojom::TextDetection>(
      base::BindRepeating(&BindTextDetectionForWorker<DedicatedWorkerHost>,
                          base::Unretained(host)));
  map->Add<blink::mojom::IdleManager>(base::BindRepeating(
      &DedicatedWorkerHost::CreateIdleManager, base::Unretained(host)));
  if (base::FeatureList::IsEnabled(blink::features::kCrossOriginStorage)) {
    map->Add<blink::mojom::CrossOriginStorageManager>(
        base::BindRepeating(&BindCrossOriginStorageManagerForDedicatedWorker,
                            base::Unretained(host)));
  }
  map->Add<blink::mojom::DedicatedWorkerHostFactory>(
      base::BindRepeating(&DedicatedWorkerHost::CreateNestedDedicatedWorker,
                          base::Unretained(host)));
  map->Add<blink::mojom::LockManager>(base::BindRepeating(
      &DedicatedWorkerHost::CreateLockManager, base::Unretained(host)));

  map->Add<blink::mojom::FileUtilitiesHost>(
      base::BindRepeating(FileUtilitiesHostImpl::Create,
                          host->GetProcessHost()->GetID()),
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE}));

  if (base::FeatureList::IsEnabled(
          webnn::mojom::features::kWebMachineLearningNeuralNetwork)) {
    // base::Unretained(host->GetProcessHost()) is safe because the map is owned
    // by |DedicatedWorkerHost::broker_|.
    map->Add<webnn::mojom::WebNNContextProvider>(base::BindRepeating(
        &BindWebNNContextProviderForWorker<DedicatedWorkerHost>,
        base::Unretained(host)));
    map->Add<webnn::mojom::WebNNWeightsFileCreator>(base::BindRepeating(
        &BindWebNNWeightsFileCreatorForWorker<DedicatedWorkerHost>,
        base::Unretained(host)));
  }

#if !BUILDFLAG(IS_ANDROID)
  map->Add<blink::mojom::DirectSocketsService>(
      base::BindRepeating(&DedicatedWorkerHost::CreateDirectSocketsService,
                          base::Unretained(host)));
#endif
  map->Add<blink::mojom::WebUsbService>(base::BindRepeating(
      &DedicatedWorkerHost::CreateWebUsbService, base::Unretained(host)));
  map->Add<blink::mojom::WebSocketConnector>(base::BindRepeating(
      &DedicatedWorkerHost::CreateWebSocketConnector, base::Unretained(host)));
  map->Add<blink::mojom::WebTransportConnector>(
      base::BindRepeating(&DedicatedWorkerHost::CreateWebTransportConnector,
                          base::Unretained(host)));
  map->Add<blink::mojom::WakeLockService>(base::BindRepeating(
      &DedicatedWorkerHost::CreateWakeLockService, base::Unretained(host)));
  map->Add<blink::mojom::ContentSecurityNotifier>(
      base::BindRepeating(&DedicatedWorkerHost::CreateContentSecurityNotifier,
                          base::Unretained(host)));
  map->Add<blink::mojom::CacheStorage>(base::BindRepeating(
      &DedicatedWorkerHost::BindCacheStorage, base::Unretained(host)));
  map->Add<blink::mojom::CodeCacheHost>(base::BindRepeating(
      &DedicatedWorkerHost::CreateCodeCacheHost, base::Unretained(host)));
  map->Add<blink::mojom::BroadcastChannelProvider>(
      base::BindRepeating(&DedicatedWorkerHost::CreateBroadcastChannelProvider,
                          base::Unretained(host)));
  map->Add<blink::mojom::BlobURLStore>(
      base::BindRepeating(&DedicatedWorkerHost::CreateBlobUrlStoreProvider,
                          base::Unretained(host)));
  map->Add<blink::mojom::ReportingServiceProxy>(base::BindRepeating(
      &CreateReportingServiceProxyForDedicatedWorker, base::Unretained(host)));
  map->Add<blink::mojom::SerialService>(base::BindRepeating(
      &DedicatedWorkerHost::BindSerialService, base::Unretained(host)));
  map->Add<blink::mojom::HidService>(base::BindRepeating(
      &DedicatedWorkerHost::BindHidService, base::Unretained(host)));
  map->Add<blink::mojom::BucketManagerHost>(base::BindRepeating(
      &DedicatedWorkerHost::CreateBucketManagerHost, base::Unretained(host)));
  map->Add<blink::mojom::FileSystemAccessManager>(
      base::BindRepeating(&DedicatedWorkerHost::GetFileSystemAccessManager,
                          base::Unretained(host)));
#if BUILDFLAG(ENABLE_COMPUTE_PRESSURE)
  if (base::FeatureList::IsEnabled(blink::features::kComputePressure)) {
    map->Add<blink::mojom::WebPressureManager>(base::BindRepeating(
        &DedicatedWorkerHost::BindPressureService, base::Unretained(host)));
  }
#endif  // BUILDFLAG(ENABLE_COMPUTE_PRESSURE)

  // RenderProcessHost binders
  map->Add<media::mojom::VideoDecodePerfHistory>(BindWorkerReceiver(
      &RenderProcessHostImpl::BindVideoDecodePerfHistory, host));
  map->Add<media::mojom::WebrtcVideoPerfHistory>(BindWorkerReceiver(
      &RenderProcessHostImpl::BindWebrtcVideoPerfHistory, host));
#if BUILDFLAG(IS_FUCHSIA)
  map->Add<media::mojom::FuchsiaMediaCodecProvider>(
      BindWorkerReceiver(&RenderProcessHostImpl::BindMediaCodecProvider, host));
#endif

  // RenderProcessHost binders taking a StorageKey
  map->Add<blink::mojom::FileSystemManager>(BindWorkerReceiverForStorageKey(
      &RenderProcessHostImpl::BindFileSystemManager, host));
  map->Add<blink::mojom::IDBFactory>(
      BindWorkerReceiverForStorageKeyAndBucketContext(
          &RenderProcessHostImpl::BindIndexedDB, host));
  map->Add<blink::mojom::QuotaManagerHost>(BindWorkerReceiverForStorageKey(
      &RenderProcessHostImpl::BindQuotaManagerHost, host));
  if (base::FeatureList::IsEnabled(
          blink::features::kServiceWorkerInDedicatedWorker) &&
      base::FeatureList::IsEnabled(
          blink::features::kServiceWorkerBackgroundSyncInDedicatedWorker)) {
    map->Add<blink::mojom::OneShotBackgroundSyncService>(
        base::BindRepeating(&DedicatedWorkerHost::CreateOneShotSyncService,
                            base::Unretained(host)));
    map->Add<blink::mojom::PeriodicBackgroundSyncService>(
        base::BindRepeating(&DedicatedWorkerHost::CreatePeriodicSyncService,
                            base::Unretained(host)));
  }
  map->Add<blink::mojom::NotificationService>(BindNotificationService(
      host->GetAncestorRenderFrameHostId(),
      RenderProcessHost::NotificationServiceCreatorType::kDedicatedWorker,
      host));
  map->Add<blink::mojom::AIManager>(
      base::BindRepeating(&ContentBrowserClient::BindAIManager,
                          base::Unretained(GetContentClient()->browser()),
                          host->GetProcessHost()->GetBrowserContext(),
                          base::Unretained(host), /*rfh=*/nullptr));
  map->Add<blink::mojom::TranslationManager>(
      base::BindRepeating(&BindTranslationManagerForWorker<DedicatedWorkerHost>,
                          base::Unretained(host)));
  map->Add<language_detection::mojom::ContentLanguageDetectionDriver>(
      base::BindRepeating(
          &BindLanguageDetectionDriverForWorker<DedicatedWorkerHost>,
          base::Unretained(host)));
}

void PopulateBinderMapWithContext(
    DedicatedWorkerHost* host,
    mojo::BinderMapWithContext<const url::Origin&>* map) {
  // RenderProcessHost binders taking an origin
  map->Add<payments::mojom::PaymentManager>(BindWorkerReceiverForOrigin(
      &RenderProcessHostImpl::CreatePaymentManagerForOrigin, host));
  map->Add<blink::mojom::PermissionService>(BindWorkerReceiverForOrigin(
      &RenderProcessHostImpl::CreatePermissionService, host));
  map->Add<blink::mojom::FileBackedBlobFactory>(BindWorkerReceiverForOrigin(
      &RenderProcessHostImpl::BindFileBackedBlobFactory, host));

  map->Add<blink::mojom::GpuApiAccessController>(base::BindRepeating(
      &BindGpuApiAccessControllerForWorker<DedicatedWorkerHost>,
      base::Unretained(host)));
}

void PopulateBinderMap(DedicatedWorkerHost* host, mojo::BinderMap* map) {
  PopulateDedicatedWorkerBinders(host, map);
}

// Shared workers
const url::Origin& GetContextForHost(SharedWorkerHost* host) {
  // Use `GetWorkerRendererOrigin()` rather than
  // `GetWorkerStorageKey().origin()` because when `kDataUrlWorkerOpaqueOrigin`
  // is disabled, a data: URL shared worker's `worker_storage_key_.origin()`
  // remains non-opaque while its renderer-side origin is opaque.
  return host->GetWorkerRendererOrigin();
}

void PopulateSharedWorkerBinders(SharedWorkerHost* host, mojo::BinderMap* map) {
  // Do nothing for interfaces that the renderer might request, but doesn't
  // always expect to be bound.
  map->Add<blink::mojom::FeatureObserver>(base::DoNothing());
  // Ignore the pending receiver because it's not clear how to handle
  // notifications about content security (e.g., mixed contents and certificate
  // errors) on shared workers. Generally these notifications are routed to the
  // ancestor frame's WebContents like dedicated workers, but shared workers
  // don't have the ancestor frame.
  map->Add<blink::mojom::ContentSecurityNotifier>(base::DoNothing());

  // static binders
  map->Add<shape_detection::mojom::BarcodeDetectionProvider>(
      &BindBarcodeDetectionProvider);
  map->Add<shape_detection::mojom::FaceDetectionProvider>(
      &BindFaceDetectionProvider);
  AddUkmRecorderFactoryBinder(host->GetProcessHost()->GetBrowserContext(), map);

  // worker host binders
  // base::Unretained(host) is safe because the map is owned by
  // |SharedWorkerHost::broker_|.
  map->Add<shape_detection::mojom::TextDetection>(base::BindRepeating(
      &BindTextDetectionForWorker<SharedWorkerHost>, base::Unretained(host)));
  map->Add<blink::mojom::FileUtilitiesHost>(
      base::BindRepeating(FileUtilitiesHostImpl::Create,
                          host->GetProcessHost()->GetID()),
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE}));

  map->Add<blink::mojom::WebTransportConnector>(base::BindRepeating(
      &SharedWorkerHost::CreateWebTransportConnector, base::Unretained(host)));
  map->Add<blink::mojom::WebSocketConnector>(base::BindRepeating(
      &SharedWorkerHost::CreateWebSocketConnector, base::Unretained(host)));
  map->Add<blink::mojom::CacheStorage>(base::BindRepeating(
      &SharedWorkerHost::BindCacheStorage, base::Unretained(host)));
  map->Add<blink::mojom::CodeCacheHost>(base::BindRepeating(
      &SharedWorkerHost::CreateCodeCacheHost, base::Unretained(host)));
  map->Add<blink::mojom::BroadcastChannelProvider>(
      base::BindRepeating(&SharedWorkerHost::CreateBroadcastChannelProvider,
                          base::Unretained(host)));
  map->Add<blink::mojom::BlobURLStore>(base::BindRepeating(
      &SharedWorkerHost::CreateBlobUrlStoreProvider, base::Unretained(host)));
  map->Add<blink::mojom::ReportingServiceProxy>(base::BindRepeating(
      &CreateReportingServiceProxyForSharedWorker, base::Unretained(host)));
  map->Add<blink::mojom::BucketManagerHost>(base::BindRepeating(
      &SharedWorkerHost::CreateBucketManagerHost, base::Unretained(host)));
  map->Add<blink::mojom::FileSystemAccessManager>(
      base::BindRepeating(&SharedWorkerHost::CreateFileSystemAccessManager,
                          base::Unretained(host)));
  map->Add<blink::mojom::AIManager>(
      base::BindRepeating(&ContentBrowserClient::BindAIManager,
                          base::Unretained(GetContentClient()->browser()),
                          host->GetProcessHost()->GetBrowserContext(),
                          base::Unretained(host), /*rfh=*/nullptr));
  map->Add<blink::mojom::LockManager>(base::BindRepeating(
      &SharedWorkerHost::CreateLockManager, base::Unretained(host)));
  if (base::FeatureList::IsEnabled(blink::features::kCrossOriginStorage)) {
    map->Add<blink::mojom::CrossOriginStorageManager>(base::BindRepeating(
        &BindCrossOriginStorageManagerForSharedWorker, base::Unretained(host)));
  }

#if BUILDFLAG(ENABLE_COMPUTE_PRESSURE)
  if (base::FeatureList::IsEnabled(blink::features::kComputePressure)) {
    map->Add<blink::mojom::WebPressureManager>(base::BindRepeating(
        &SharedWorkerHost::BindPressureService, base::Unretained(host)));
  }
#endif  // BUILDFLAG(ENABLE_COMPUTE_PRESSURE)
  if (base::FeatureList::IsEnabled(
          webnn::mojom::features::kWebMachineLearningNeuralNetwork)) {
    map->Add<webnn::mojom::WebNNContextProvider>(base::BindRepeating(
        &BindWebNNContextProviderForWorker<SharedWorkerHost>,
        base::Unretained(host)));
    map->Add<webnn::mojom::WebNNWeightsFileCreator>(base::BindRepeating(
        &BindWebNNWeightsFileCreatorForWorker<SharedWorkerHost>,
        base::Unretained(host)));
  }
  map->Add<blink::mojom::TranslationManager>(
      base::BindRepeating(&BindTranslationManagerForWorker<SharedWorkerHost>,
                          base::Unretained(host)));
  map->Add<language_detection::mojom::ContentLanguageDetectionDriver>(
      base::BindRepeating(
          &BindLanguageDetectionDriverForWorker<SharedWorkerHost>,
          base::Unretained(host)));

#if !BUILDFLAG(IS_ANDROID)
  map->Add<blink::mojom::DirectSocketsService>(base::BindRepeating(
      [](SharedWorkerHost* host,
         mojo::PendingReceiver<blink::mojom::DirectSocketsService> receiver) {
        DirectSocketsServiceImpl::CreateForSharedWorker(*host,
                                                        std::move(receiver));
      },
      base::Unretained(host)));
#endif

  // RenderProcessHost binders
  map->Add<media::mojom::VideoDecodePerfHistory>(BindWorkerReceiver(
      &RenderProcessHostImpl::BindVideoDecodePerfHistory, host));
  map->Add<media::mojom::WebrtcVideoPerfHistory>(BindWorkerReceiver(
      &RenderProcessHostImpl::BindWebrtcVideoPerfHistory, host));

  // RenderProcessHost binders taking a StorageKey
  map->Add<blink::mojom::FileSystemManager>(BindWorkerReceiverForStorageKey(
      &RenderProcessHostImpl::BindFileSystemManager, host));
  map->Add<blink::mojom::IDBFactory>(
      BindWorkerReceiverForStorageKeyAndBucketContext(
          &RenderProcessHostImpl::BindIndexedDB, host));
  map->Add<blink::mojom::QuotaManagerHost>(BindWorkerReceiverForStorageKey(
      &RenderProcessHostImpl::BindQuotaManagerHost, host));
  map->Add<blink::mojom::NotificationService>(BindNotificationService(
      GlobalRenderFrameHostId(),
      RenderProcessHost::NotificationServiceCreatorType::kSharedWorker, host));
}

void PopulateBinderMapWithContext(
    SharedWorkerHost* host,
    mojo::BinderMapWithContext<const url::Origin&>* map) {
  // RenderProcessHost binders taking an origin
  map->Add<payments::mojom::PaymentManager>(BindWorkerReceiverForOrigin(
      &RenderProcessHostImpl::CreatePaymentManagerForOrigin, host));
  map->Add<blink::mojom::PermissionService>(BindWorkerReceiverForOrigin(
      &RenderProcessHostImpl::CreatePermissionService, host));
  map->Add<blink::mojom::FileBackedBlobFactory>(BindWorkerReceiverForOrigin(
      &RenderProcessHostImpl::BindFileBackedBlobFactory, host));

  map->Add<blink::mojom::GpuApiAccessController>(base::BindRepeating(
      &BindGpuApiAccessControllerForWorker<SharedWorkerHost>,
      base::Unretained(host)));
}

void PopulateBinderMap(SharedWorkerHost* host, mojo::BinderMap* map) {
  PopulateSharedWorkerBinders(host, map);
}


// Service workers
ServiceWorkerVersionInfo GetContextForHost(ServiceWorkerHost* host) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  return host->version()->GetInfo();
}

void PopulateServiceWorkerBinders(ServiceWorkerHost* host,
                                  mojo::BinderMap* map) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  // Do nothing for interfaces that the renderer might request, but doesn't
  // always expect to be bound.
  map->Add<blink::mojom::FeatureObserver>(base::DoNothing());
  // Ignore the pending receiver because it's not clear how to handle
  // notifications about content security (e.g., mixed contents and certificate
  // errors) on service workers. Generally these notifications are routed to the
  // ancestor frame's WebContents like dedicated workers, but service workers
  // don't have the ancestor frame.
  map->Add<blink::mojom::ContentSecurityNotifier>(base::DoNothing());

  // static binders
  map->Add<blink::mojom::FileUtilitiesHost>(
      base::BindRepeating(&BindFileUtilitiesHost, host));
  map->Add<shape_detection::mojom::BarcodeDetectionProvider>(
      &BindBarcodeDetectionProvider);
  map->Add<shape_detection::mojom::FaceDetectionProvider>(
      &BindFaceDetectionProvider);
  AddUkmRecorderFactoryBinder(
      host->version()->context()->wrapper()->browser_context(), map);

  // worker host binders
  map->Add<shape_detection::mojom::TextDetection>(base::BindRepeating(
      &BindTextDetectionForServiceWorker, base::Unretained(host)));
  map->Add<blink::mojom::WebSocketConnector>(base::BindRepeating(
      &ServiceWorkerHost::CreateWebSocketConnector, base::Unretained(host)));
  map->Add<blink::mojom::WebTransportConnector>(base::BindRepeating(
      &ServiceWorkerHost::CreateWebTransportConnector, base::Unretained(host)));
  map->Add<blink::mojom::CacheStorage>(base::BindRepeating(
      &ServiceWorkerHost::BindCacheStorage, base::Unretained(host)));
  map->Add<blink::mojom::CodeCacheHost>(base::BindRepeating(
      &ServiceWorkerHost::CreateCodeCacheHost, base::Unretained(host)));
  map->Add<blink::mojom::BroadcastChannelProvider>(
      base::BindRepeating(&ServiceWorkerHost::CreateBroadcastChannelProvider,
                          base::Unretained(host)));
  map->Add<blink::mojom::BlobURLStore>(base::BindRepeating(
      &ServiceWorkerHost::CreateBlobUrlStoreProvider, base::Unretained(host)));
  map->Add<blink::mojom::ReportingServiceProxy>(base::BindRepeating(
      &CreateReportingServiceProxyForServiceWorker, base::Unretained(host)));
#if !BUILDFLAG(IS_ANDROID)
  map->Add<blink::mojom::DirectSocketsService>(base::BindRepeating(
      [](ServiceWorkerHost* host,
         mojo::PendingReceiver<blink::mojom::DirectSocketsService> receiver) {
        DirectSocketsServiceImpl::CreateForServiceWorker(*host->version(),
                                                         std::move(receiver));
      },
      base::Unretained(host)));
#endif
#if BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(blink::features::kWebHID) &&
      base::FeatureList::IsEnabled(
          features::kWebHidOnDesktopAndroidServiceWorkers))
#endif  // BUILDFLAG(IS_ANDROID)
  {
    map->Add<blink::mojom::HidService>(base::BindRepeating(
        &ServiceWorkerHost::BindHidService, base::Unretained(host)));
  }
  map->Add<blink::mojom::BucketManagerHost>(base::BindRepeating(
      &ServiceWorkerHost::CreateBucketManagerHost, base::Unretained(host)));
  map->Add<blink::mojom::WebUsbService>(base::BindRepeating(
      &ServiceWorkerHost::BindUsbService, base::Unretained(host)));
  map->Add<blink::mojom::AIManager>(base::BindRepeating(
      &ServiceWorkerHost::BindAIManager, base::Unretained(host)));

  if (base::FeatureList::IsEnabled(
          webnn::mojom::features::kWebMachineLearningNeuralNetwork)) {
    map->Add<webnn::mojom::WebNNContextProvider>(base::BindRepeating(
        &BindWebNNContextProviderForWorker<ServiceWorkerHost>,
        base::Unretained(host)));
    map->Add<webnn::mojom::WebNNWeightsFileCreator>(base::BindRepeating(
        &BindWebNNWeightsFileCreatorForWorker<ServiceWorkerHost>,
        base::Unretained(host)));
  }
  map->Add<blink::mojom::TranslationManager>(base::BindRepeating(
      &BindTranslationManagerForServiceWorker, base::Unretained(host)));
  map->Add<language_detection::mojom::ContentLanguageDetectionDriver>(
      base::BindRepeating(&BindLanguageDetectionDriverForServiceWorker,
                          base::Unretained(host)));
  map->Add<blink::mojom::ClipboardHost>(base::BindRepeating(
      &ServiceWorkerHost::BindClipboardHost, base::Unretained(host)));
  map->Add<network::mojom::RestrictedCookieManager>(base::BindRepeating(
      &ServiceWorkerHost::BindRestrictedCookieManager, base::Unretained(host)));
  map->Add<blink::mojom::OneShotBackgroundSyncService>(
      base::BindRepeating(&ServiceWorkerHost::BindOneShotBackgroundSyncService,
                          base::Unretained(host)));
  map->Add<blink::mojom::PeriodicBackgroundSyncService>(
      base::BindRepeating(&ServiceWorkerHost::BindPeriodicBackgroundSyncService,
                          base::Unretained(host)));

  // RenderProcessHost binders
  map->Add<media::mojom::VideoDecodePerfHistory>(BindServiceWorkerReceiver(
      &RenderProcessHostImpl::BindVideoDecodePerfHistory, host));
  map->Add<media::mojom::WebrtcVideoPerfHistory>(BindServiceWorkerReceiver(
      &RenderProcessHostImpl::BindWebrtcVideoPerfHistory, host));
}

void PopulateBinderMapWithContext(
    ServiceWorkerHost* host,
    mojo::BinderMapWithContext<const ServiceWorkerVersionBaseInfo&>* map) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  // static binders
  // Use a task runner if ServiceWorkerHost lives on the IO thread, as
  // CreateForWorker() needs to be called on the UI thread.
  map->Add<blink::mojom::BackgroundFetchService>(
      base::BindRepeating(&BackgroundFetchServiceImpl::CreateForWorker,
                          host->GetNetworkIsolationKey()));
  map->Add<blink::mojom::ContentIndexService>(
      &ContentIndexServiceImpl::CreateForWorker);
  map->Add<blink::mojom::CookieStore>(
      &CookieStoreManager::BindReceiverForWorker);
  map->Add<blink::mojom::GpuApiAccessController>(
      &BindGpuApiAccessControllerForServiceWorker);

  // RenderProcessHost binders taking an origin
  map->Add<payments::mojom::PaymentManager>(BindServiceWorkerReceiverForOrigin(
      &RenderProcessHostImpl::CreatePaymentManagerForOrigin, host));
  map->Add<blink::mojom::PermissionService>(BindServiceWorkerReceiverForOrigin(
      &RenderProcessHostImpl::CreatePermissionService, host));

  // RenderProcessHost binders taking a storage key
  map->Add<blink::mojom::PushMessaging>(BindServiceWorkerReceiverForStorageKey(
      &RenderProcessHostImpl::BindPushMessaging, host));
  map->Add<blink::mojom::IDBFactory>(
      BindServiceWorkerReceiverForStorageKeyAndBucketContext(
          &RenderProcessHostImpl::BindIndexedDB, host));
  map->Add<blink::mojom::FileSystemAccessManager>(
      BindServiceWorkerReceiverForStorageKey(
          &RenderProcessHostImpl::BindFileSystemAccessManager, host));
  map->Add<blink::mojom::LockManager>(BindServiceWorkerReceiverForStorageKey(
      &RenderProcessHostImpl::CreateLockManager, host));
  map->Add<blink::mojom::QuotaManagerHost>(
      BindServiceWorkerReceiverForStorageKey(
          &RenderProcessHostImpl::BindQuotaManagerHost, host));
  map->Add<blink::mojom::NotificationService>(BindNotificationService(host));
  map->Add<blink::mojom::FileBackedBlobFactory>(
      BindServiceWorkerReceiverForOrigin(
          &RenderProcessHostImpl::BindFileBackedBlobFactory, host));

  // This is called when `host` is constructed. ServiceWorkerVersion, which
  // constructs `host`, checks that context() is not null and also uses
  // BrowserContext right after constructing `host`, so this is safe.
  BrowserContext* browser_context =
      host->version()->context()->wrapper()->browser_context();

  const auto service_worker_version_info = host->version()->GetInfo();

  // Give the embedder a chance to register binders.
  GetContentClient()
      ->browser()
      ->RegisterBrowserInterfaceBindersForServiceWorker(
          browser_context, service_worker_version_info, map);
}

void PopulateBinderMap(ServiceWorkerHost* host, mojo::BinderMap* map) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  PopulateServiceWorkerBinders(host, map);
}

}  // namespace internal
}  // namespace content

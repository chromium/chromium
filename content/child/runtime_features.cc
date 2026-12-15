// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/child/runtime_features.h"

#include <string>
#include <vector>

#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/logging.h"
#include "base/memory/stack_allocated.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "build/build_config.h"
#include "cc/base/features.h"
#include "components/attribution_reporting/features.h"
#include "components/content_settings/core/common/features.h"
#include "content/common/content_navigation_policy.h"
#include "content/common/content_switches_internal.h"
#include "content/common/features.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "device/base/features.h"
#include "device/fido/public/features.h"
#include "device/gamepad/public/cpp/gamepad_features.h"
#include "device/vr/buildflags/buildflags.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_switches.h"
#include "media/audio/audio_features.h"
#include "media/base/media_switches.h"
#include "net/base/features.h"
#include "services/device/public/cpp/device_features.h"
#include "services/network/public/cpp/features.h"
#include "services/webnn/public/mojom/features.mojom-features.h"
#include "third_party/blink/public/common/buildflags.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/loader/referrer_utils.h"
#include "third_party/blink/public/common/switches.h"
#include "third_party/blink/public/platform/web_runtime_features.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/blink/blink_features.h"
#include "ui/gfx/switches.h"
#include "ui/native_theme/features/native_theme_features.h"
#include "ui/native_theme/native_theme.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/android_info.h"
#include "base/android/device_info.h"
#endif

#if BUILDFLAG(ENABLE_VR)
#include "device/vr/public/cpp/features.h"
#endif

using blink::WebRuntimeFeatures;

namespace {

enum RuntimeFeatureEnableOptions {
  // - If the base::Feature default is overridden by field trial or command
  //   line, set Blink feature to the state of the base::Feature;
  // - Otherwise if the base::Feature is enabled, enable the Blink feature.
  // - Otherwise no change.
  kDefault,
  // Enables the Blink feature when the base::Feature is overridden by field
  // trial or command line. Otherwise no change. Its difference from kDefault is
  // that the Blink feature isn't affected by the default state of the
  // base::Feature. This is useful for Blink origin trial features especially
  // those implemented in both Chromium and Blink. As origin trial only controls
  // the Blink features, for now we require the base::Feature to be enabled by
  // default, but we don't want the default enabled status affect the Blink
  // feature. See also https://crbug.com/1048656#c10.
  // This can also be used for features that are enabled by default in Chromium
  // but not in Blink on all platforms and we want to use the Blink status.
  // However, we would prefer consistent Chromium and Blink status to this.
  kSetOnlyIfOverridden,
};

template <typename T>
// Helper class that describes the desired actions for the runtime feature
// depending on a check for chromium base::Feature.
struct RuntimeFeatureToChromiumFeatureMap {
  STACK_ALLOCATED();

 public:
  // This can be either an enabler function defined in web_runtime_features.cc
  // or the string name of the feature in runtime_enabled_features.json5.
  T feature_enabler;
  // The chromium base::Feature to check.
  const base::Feature& chromium_feature;
  const RuntimeFeatureEnableOptions option = kDefault;
};

template <typename Enabler>
void SetRuntimeFeatureFromChromiumFeature(const base::Feature& chromium_feature,
                                          RuntimeFeatureEnableOptions option,
                                          const Enabler& enabler) {
  using FeatureList = base::FeatureList;
  const bool feature_enabled = FeatureList::IsEnabled(chromium_feature);
  const bool is_overridden =
      FeatureList::GetStateIfOverridden(chromium_feature).has_value();
  switch (option) {
    case kSetOnlyIfOverridden:
      if (is_overridden) {
        enabler(feature_enabled);
      }
      break;
    case kDefault:
      if (feature_enabled || is_overridden) {
        enabler(feature_enabled);
      }
      break;
    default:
      NOTREACHED();
  }
}

// Sets blink runtime features that are either directly
// controlled by Chromium base::Feature or are overridden
// by base::Feature states.
void SetRuntimeFeaturesFromChromiumFeatures() {
  using wf = WebRuntimeFeatures;
  // To add a runtime feature control, add a new
  // RuntimeFeatureToChromiumFeatureMap entry here if there is a custom
  // enabler function defined. Otherwise add the entry with string name
  // in the next list.
  const RuntimeFeatureToChromiumFeatureMap<void (*)(bool)>
      blink_feature_to_base_feature_mapping[] = {
          {wf::EnableBackgroundFetch, features::kBackgroundFetch},
          {wf::EnableBoundaryEventDispatchTracksNodeRemoval,
           blink::features::kBoundaryEventDispatchTracksNodeRemoval},
          {wf::EnableDigitalGoods, features::kDigitalGoodsApi,
           kSetOnlyIfOverridden},
          {wf::EnableDocumentPolicyNegotiation,
           features::kDocumentPolicyNegotiation},
          {wf::EnableEmailVerificationProtocol,
           features::kEmailVerificationProtocol, kSetOnlyIfOverridden},
          {wf::EnableEyeDropperAPI, features::kEyeDropper,
           kSetOnlyIfOverridden},
          {wf::EnableFedCm, features::kFedCm, kSetOnlyIfOverridden},
          {wf::EnableFedCmActiveModeMultipleIdentityProviders,
           features::kFedCmActiveModeMultipleIdentityProviders, kDefault},
          {wf::EnableFedCmAutofill, features::kFedCmAutofill, kDefault},
          {wf::EnableFedCmDelegation, features::kFedCmDelegation, kDefault},
          {wf::EnableFedCmIdentityHandler, features::kFedCmIdentityHandler,
           kDefault},
          {wf::EnableFedCmIdPRegistration, features::kFedCmIdPRegistration,
           kDefault},
          {wf::EnableFedCmLightweightMode, features::kFedCmLightweightMode,
           kDefault},
          // We want to enable interception when either of these two flags is
          // enabled because interception can happen with either flag.
          {wf::EnableFedCmNavigationInterception,
           features::kFedCmNavigationInterception, kDefault},
          {wf::EnableFedCmNavigationInterception,
           features::kFedCmEmbedderInitiatedLogin, kDefault},
          {wf::EnableGamepadMultitouch, features::kEnableGamepadMultitouch},
          {wf::EnableGamepadRawInputChangeEvent,
           features::kGamepadRawInputChangeEvent, kSetOnlyIfOverridden},
          {wf::EnableFencedFrames, features::kPrivacySandboxAdsAPIsOverride,
           kSetOnlyIfOverridden},
          {wf::EnableFencedFrames, features::kPrivacySandboxAdsAPIsM1Override},
          {wf::EnableForcedColors, features::kForcedColors},
          {wf::EnableSensorExtraClasses, features::kGenericSensorExtraClasses},
#if BUILDFLAG(IS_ANDROID)
          {wf::EnableGetDisplayMedia, features::kUserMediaScreenCapturing},
          {wf::EnableRegionCapture, features::kUserMediaScreenCapturing},
          {wf::EnableElementCapture, features::kUserMediaScreenCapturing},

#endif
          {wf::EnableInstalledApp, features::kInstalledApp},
          {wf::EnableIntegrityPolicyScript,
           network::features::kIntegrityPolicyScript},
#if BUILDFLAG(IS_CHROMEOS)
          {wf::EnableLockedMode, blink::features::kLockedMode},
#endif
          {wf::EnableMediaEngagementBypassAutoplayPolicies,
           media::kMediaEngagementBypassAutoplayPolicies},
          {wf::EnablePaymentApp, features::kServiceWorkerPaymentApps},
          {wf::EnablePeriodicBackgroundSync, features::kPeriodicBackgroundSync},
          {wf::EnableSecurePaymentConfirmation,
           features::kSecurePaymentConfirmation},
          {wf::EnableSecurePaymentConfirmationDebug,
           features::kSecurePaymentConfirmationDebug},
          {wf::EnableSharedArrayBuffer, features::kSharedArrayBuffer},
#if BUILDFLAG(IS_ANDROID)
          {wf::EnableSmartZoom, features::kSmartZoom},
#endif
          {wf::EnableTouchDragAndDrop, features::kTouchDragAndDrop},
          {wf::EnableTouchDragAndContextMenu,
           features::kTouchDragAndContextMenu},
          // LINT.IfChange(WebAuthenticationAmbient)
          {wf::EnableWebAuthenticationAmbient, device::kWebAuthnAmbientSignin,
           kSetOnlyIfOverridden},
          // LINT.ThenChange(//third_party/blink/renderer/platform/runtime_enabled_features.json5:WebAuthenticationAmbient)
          {wf::EnableWebAuthenticationCrossDeviceFallbackUrl,
           device::kWebAuthnCrossDeviceFallbackUrl},
          {wf::EnableWebAuthenticationRemoteClientDataJson,
           device::kWebAuthnRemoteClientDataJson},
          {wf::EnableWebBluetooth, features::kWebBluetooth,
           kSetOnlyIfOverridden},
          {wf::EnableWebBluetoothGetDevices,
           features::kWebBluetoothNewPermissionsBackend, kSetOnlyIfOverridden},
          {wf::EnableWebBluetoothWatchAdvertisements,
           features::kWebBluetoothNewPermissionsBackend, kSetOnlyIfOverridden},
          {wf::EnableWebIdentityDigitalCredentials,
           features::kWebIdentityDigitalCredentials, kDefault},
          {wf::EnableWebIdentityDigitalCredentialsCreation,
           features::kWebIdentityDigitalCredentialsCreation, kDefault},
          {wf::EnableWebOTP, features::kWebOTP, kSetOnlyIfOverridden},
          {wf::EnableWebUSB, features::kWebUsb},
          {wf::EnableWebXR, features::kWebXr},
#if BUILDFLAG(ENABLE_VR)
          {wf::EnableWebXRFrontFacing, device::features::kWebXRIncubations},
          {wf::EnableWebXRFrameRate, device::features::kWebXRIncubations},
          {wf::EnableWebXRGPUBinding, device::features::kWebXRWebGPUBinding},
          {wf::EnableWebXRImageTracking, device::features::kWebXRIncubations},
          {wf::EnableWebXRLayers, device::features::kWebXRLayers},
          {wf::EnableWebXRPlaneDetection,
           device::features::kWebXRPlaneDetection},
          {wf::EnableWebXRPoseMotionData, device::features::kWebXRIncubations},
          {wf::EnableWebXRSpecParity, device::features::kWebXRIncubations},
#endif
          {wf::EnableXSLT, blink::features::kXSLT},
      };
  for (const auto& mapping : blink_feature_to_base_feature_mapping) {
    SetRuntimeFeatureFromChromiumFeature(
        mapping.chromium_feature, mapping.option, mapping.feature_enabler);
  }

  if (features::IsPushSubscriptionChangeEventEnabled()) {
    wf::EnablePushMessagingSubscriptionChange(true);
  }

  // TODO(crbug.com/40571563): Cleanup the inconsistency between custom WRF
  // enabler function and using feature string name with
  // EnableFeatureFromString.
  const RuntimeFeatureToChromiumFeatureMap<const char*>
      runtime_feature_name_to_chromium_feature_mapping[] = {
          {"AllowURNsInIframes", blink::features::kAllowURNsInIframes},
          {"AllowURNsInIframes", features::kPrivacySandboxAdsAPIsOverride,
           kSetOnlyIfOverridden},
          {"AllowURNsInIframes", features::kPrivacySandboxAdsAPIsM1Override},
          {"AttributionReporting",
           attribution_reporting::features::kConversionMeasurement},
          {"ApproximateGeolocationPermission",
           content_settings::features::kApproximateGeolocationPermission},
          {"AndroidDownloadableFontsMatching",
           features::kAndroidDownloadableFontsMatching},
#if BUILDFLAG(IS_ANDROID)
          {"CCTNewRFMPushBehavior", blink::features::kCCTNewRFMPushBehavior},
#endif
          {"CompressionDictionaryTransport",
           network::features::kCompressionDictionaryTransport},
          {"CookieStoreAPIMaxAge", blink::features::kCookieStoreAPIMaxAge},
          // Overriding kWebMCP (e.g. --enable-features=WebMCP) controls both
          // imperative and declarative WebMCP. An explicit kDeclarativeWebMCP
          // override still takes precedence, since it is applied afterwards by
          // UpdateStatusFromBaseFeatures().
          {"DeclarativeWebMCP", blink::features::kWebMCP, kSetOnlyIfOverridden},
          {"DeviceBoundSessionJsApi", features::kDeviceBoundSessionJsApi},
          {"DocumentPolicyIncludeJSCallStacksInCrashReports",
           blink::features::kDocumentPolicyIncludeJSCallStacksInCrashReports,
           kSetOnlyIfOverridden},
          {"FencedFramesLocalUnpartitionedDataAccess",
           blink::features::kFencedFramesLocalUnpartitionedDataAccess},

#if BUILDFLAG(IS_WIN)
          {"FontDataServiceForCSSLocalFonts",
           features::kFontDataServiceForCSSLocalFonts},
#endif
          {"HstsTopLevelNavigationsOnly",
           net::features::kHstsTopLevelNavigationsOnly},
          {"KeyboardAccessibleTooltip", features::kKeyboardAccessibleTooltip},
          {"MachineLearningNeuralNetwork",
           webnn::mojom::features::kWebMachineLearningNeuralNetwork,
           kSetOnlyIfOverridden},
          {"OriginIsolationHeader", features::kOriginIsolationHeader},
          {"RelatedWebsitePartitionAPI",
           net::features::kRelatedWebsitePartitionAPI},
          {"SerialPortConnected", features::kSerialPortConnected},
          {"WebSerialWorldIsolatedCache",
           features::kWebSerialWorldIsolatedCache},
          {"TopicsAPI", network::features::kBrowsingTopics},
          {"TouchTextEditingRedesign", features::kTouchTextEditingRedesign},
          {"TrustedTypesFromLiteral", features::kTrustedTypesFromLiteral},
          {"MediaStreamTrackTransfer", features::kMediaStreamTrackTransfer},
          {"ExperimentalMachineLearningNeuralNetwork",
           webnn::mojom::features::kExperimentalWebMachineLearningNeuralNetwork,
           kSetOnlyIfOverridden},
          {"LocalNetworkAccessPermissionPolicy",
           network::features::kLocalNetworkAccessChecks},
          {"AllowUserAgentHeaderFromScript",
           net::features::kAllowUserAgentHeaderFromScript}};
  for (const auto& mapping : runtime_feature_name_to_chromium_feature_mapping) {
    SetRuntimeFeatureFromChromiumFeature(
        mapping.chromium_feature, mapping.option, [&mapping](bool enabled) {
          wf::EnableFeatureFromString(mapping.feature_enabler, enabled);
        });
  }

  WebRuntimeFeatures::UpdateStatusFromBaseFeatures();
}

// Helper class that describes the desired enable/disable action
// for a runtime feature when a command line switch exists.
struct SwitchToFeatureMap {
  // The enabler function defined in web_runtime_features.cc.
  void (*feature_enabler)(bool);
  // The switch to check for on command line.
  const char* switch_name;
  // This is the desired state for the runtime feature if the
  // switch exists on command line.
  bool target_enabled_state;
};

// Sets blink runtime features controlled by command line switches.
void SetRuntimeFeaturesFromCommandLine(const base::CommandLine& command_line) {
  // To add a new switch-controlled runtime feature, add a new
  // SwitchToFeatureMap entry to the initializer list below.
  // Note: command line switches are now discouraged, please consider
  // using base::Feature instead.
  // https://chromium.googlesource.com/chromium/src/+/refs/heads/main/docs/configuration.md#switches
  using wrf = WebRuntimeFeatures;
  const SwitchToFeatureMap switch_to_feature_mapping[] = {
      // Stable Features
      {wrf::EnablePresentation, switches::kDisablePresentationAPI, false},
      {wrf::EnableRemotePlayback, switches::kDisableRemotePlaybackAPI, false},
      {wrf::EnableTimerThrottlingForBackgroundTabs,
       switches::kDisableBackgroundTimerThrottling, false},
      // End of Stable Features
      {wrf::EnableAutomationControlled, switches::kEnableAutomation, true},
      {wrf::EnableAutomationControlled, switches::kHeadless, true},
      {wrf::EnableAutomationControlled, switches::kRemoteDebuggingPipe, true},
      {wrf::EnableFileSystem, switches::kDisableFileSystem, false},
      {wrf::EnableNetInfoDownlinkMax,
       switches::kEnableNetworkInformationDownlinkMax, true},
      {wrf::EnableNotifications, switches::kDisableNotifications, false},
      {wrf::EnablePreciseMemoryInfo, switches::kEnablePreciseMemoryInfo, true},
      // Chrome's Push Messaging implementation relies on Web Notifications.
      {wrf::EnablePushMessaging, switches::kDisableNotifications, false},
      {wrf::EnableScriptedSpeechRecognition, switches::kDisableSpeechAPI,
       false},
      {wrf::EnableScriptedSpeechSynthesis, switches::kDisableSpeechAPI, false},
      {wrf::EnableScriptedSpeechSynthesis, switches::kDisableSpeechSynthesisAPI,
       false},
      {wrf::EnableSharedWorker, switches::kDisableSharedWorkers, false},
      {wrf::EnableTextFragmentIdentifiers,
       switches::kDisableScrollToTextFragment, false},
      {wrf::EnableWebAuthenticationRemoteDesktopSupport,
       switches::kWebAuthRemoteDesktopSupport, true},
      {wrf::EnableWebGLDeveloperExtensions,
       switches::kEnableWebGLDeveloperExtensions, true},
      {wrf::EnableWebGLDraftExtensions, switches::kEnableWebGLDraftExtensions,
       true},
      {wrf::EnableWebGPUDeveloperFeatures,
       switches::kEnableWebGPUDeveloperFeatures, true},
      {wrf::EnableWebGPUExperimentalFeatures, switches::kEnableUnsafeWebGPU,
       true},
#if BUILDFLAG(IS_ANDROID)
      {wrf::EnableMediaSession, switches::kDisableMediaSessionAPI, false},
#endif
  };

  for (const auto& mapping : switch_to_feature_mapping) {
    if (command_line.HasSwitch(mapping.switch_name)) {
      mapping.feature_enabler(mapping.target_enabled_state);
    }
  }

  // Set EnableAutomationControlled if the caller passes
  // --remote-debugging-port=0 on the command line. This means
  // the caller has requested an ephemeral port which is how ChromeDriver
  // launches the browser by default.
  // If the caller provides a specific port number, this is
  // more likely for attaching a debugger, so we should leave
  // EnableAutomationControlled unset to ensure the browser behaves as it does
  // when not under automation control.
  if (command_line.HasSwitch(switches::kRemoteDebuggingPort)) {
    std::string port_str =
        command_line.GetSwitchValueASCII(::switches::kRemoteDebuggingPort);
    int port;
    if (base::StringToInt(port_str, &port) && port == 0) {
      WebRuntimeFeatures::EnableAutomationControlled(true);
    }
  }
}

// Sets blink runtime features that depend on a combination
// of args rather than a single check of base::Feature or switch.
// This can be a combination of both or custom checking logic
// not covered by other functions. In short, this should be used
// as a last resort.
void SetCustomizedRuntimeFeaturesFromCombinedArgs(
    const base::CommandLine& command_line) {
  // CAUTION: Only add custom enabling logic here if it cannot
  // be covered by the other functions.

#if BUILDFLAG(IS_ANDROID)
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_P) {
    WebRuntimeFeatures::EnableDisplayCutoutAPI(false);
  }
  // Unbounded elements rely on
  // AttachedSurfaceControl.buildReparentTransaction(), which requires Android U
  // (API level 34) or higher. Disable the feature entirely below that instead
  // of exposing an API that can only ever reject, so that
  // 'showUnboundedElement' in HTMLElement.prototype remains a valid feature
  // detect. This also drops the @supports blink-feature(UnboundedElement) block
  // from the UA stylesheet, so a stray 'unbounded' attribute cannot hide
  // content. See HTMLElement::showUnboundedElement().
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    // UnboundedElement is implied_by UnsafeUnboundedElementOnTheOpenWeb,
    // which is implied_by UnsafeEscapingUnboundedElementOnTheOpenWeb, so they
    // all have to be disabled for UnboundedElementEnabled() to return false.
    WebRuntimeFeatures::EnableUnsafeEscapingUnboundedElementOnTheOpenWeb(false);
    WebRuntimeFeatures::EnableUnsafeUnboundedElementOnTheOpenWeb(false);
    WebRuntimeFeatures::EnableUnboundedElement(false);
  }
  // The EyeDropper API on Android relies on Intent.ACTION_OPEN_EYE_DROPPER,
  // which was introduced in Android CinnamonBun (API level 37). Disable the
  // feature on older Android versions so that the eyedropper IDL is not
  // registered for feature detection without actually trying to open the
  // eyedropper.
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_CINNAMON_BUN) {
    WebRuntimeFeatures::EnableEyeDropperAPI(false);
  }
#endif

  // These checks are custom wrappers around base::FeatureList::IsEnabled
  // They're moved here to distinguish them from actual base checks
  WebRuntimeFeatures::EnableOverlayScrollbars(
      ui::NativeTheme::GetInstanceForWeb()->use_overlay_scrollbar());
  WebRuntimeFeatures::EnableFluentScrollbars(ui::IsFluentScrollbarEnabled());
#if BUILDFLAG(IS_ANDROID)
  WebRuntimeFeatures::EnableAudioOutputDevices(
      base::FeatureList::IsEnabled(features::kAAudioPerStreamDeviceSelection) &&
      base::android::device_info::is_desktop());
  WebRuntimeFeatures::EnableDesktopAndroidScrollbars(
      command_line.HasSwitch(
          blink::switches::kEnableDesktopAndroidScrollbars) &&
      // This feature is not ready for non-desktop devices. See
      // crbug.com/522529331.
      base::android::device_info::is_desktop());
  if (base::android::device_info::is_desktop() &&
      !base::FeatureList::GetStateIfOverridden(
           blink::features::kWebAudioBypassOutputBuffering)
           .has_value()) {
    // TODO(crbug.com/436988695): Remove when the long term solution is
    // implemented.
    WebRuntimeFeatures::EnableFeatureFromString("WebAudioBypassOutputBuffering",
                                                true);
  }
#endif

  // TODO(rodneyding): This is a rare case for a stable feature
  // Need to investigate more to determine whether to refactor it.
  if (command_line.HasSwitch(switches::kDisableV8IdleTasks)) {
    WebRuntimeFeatures::EnableV8IdleTasks(false);
  } else {
    WebRuntimeFeatures::EnableV8IdleTasks(true);
  }

  WebRuntimeFeatures::EnableBackForwardCache(
      content::IsBackForwardCacheEnabled());

  WebRuntimeFeatures::EnableLocalNetworkAccessWebRTC(
      base::FeatureList::IsEnabled(
          network::features::kLocalNetworkAccessChecks) &&
      base::FeatureList::IsEnabled(
          network::features::kLocalNetworkAccessChecksWebRTC));
}

// Ensures that the various ways of enabling/disabling features do not produce
// an invalid configuration.
void ResolveInvalidConfigurations() {
  // Fenced frames cannot be enabled without the support of the browser
  // process, which is gated on blink::features::kFencedFrames. The Blink
  // runtime feature is stable (and also enabled via the Privacy Sandbox Ads
  // APIs overrides), so force it off whenever the base::Feature is disabled,
  // e.g. by the FencedFramesDeprecation field trial.
  if (!base::FeatureList::IsEnabled(blink::features::kFencedFrames)) {
    WebRuntimeFeatures::EnableFencedFrames(false);
  }

  if (!base::FeatureList::IsEnabled(blink::features::kFencedFrames) &&
      base::FeatureList::IsEnabled(
          blink::features::kFencedFramesLocalUnpartitionedDataAccess)) {
    LOG_IF(
        WARNING,
        WebRuntimeFeatures::IsFencedFramesLocalUnpartitionedDataAccessEnabled())
        << "Fenced frames must be enabled in order to enable local "
           "unpartitioned "
        << "data access. Use --" << switches::kEnableFeatures << "="
        << blink::features::kFencedFrames.name << " in addition.";
    WebRuntimeFeatures::EnableFeatureFromString(
        "FencedFramesLocalUnpartitionedDataAccess", false);
  }

  // UserMediaElement cannot be enabled without the support of the
  // browser process.
  if (!base::FeatureList::IsEnabled(blink::features::kUserMediaElement)) {
    LOG_IF(WARNING, WebRuntimeFeatures::IsUserMediaElementEnabled())
        << "UserMediaElement cannot be enabled in this configuration. Use --"
        << switches::kEnableFeatures << "="
        << blink::features::kUserMediaElement.name << " instead.";
    WebRuntimeFeatures::EnableUserMediaElement(false);
  }

  // InstallElement cannot be enabled without the support of the browser
  // process.
  if (!base::FeatureList::IsEnabled(blink::features::kInstallElement)) {
    LOG_IF(WARNING, WebRuntimeFeatures::IsInstallElementEnabled())
        << "InstallElement cannot be enabled in this configuration. Use --"
        << switches::kEnableFeatures << "="
        << blink::features::kInstallElement.name << " instead.";
    WebRuntimeFeatures::EnableInstallElement(false);
  }

  // WebAppInstallation cannot be enabled without the support of the browser
  // process.
  if (!base::FeatureList::IsEnabled(blink::features::kWebAppInstallation)) {
    LOG_IF(WARNING, WebRuntimeFeatures::IsWebAppInstallationEnabled())
        << "WebAppInstallation cannot be enabled in this configuration. Use "
           "--"
        << switches::kEnableFeatures << "="
        << blink::features::kWebAppInstallation.name << " instead.";
    WebRuntimeFeatures::EnableWebAppInstallation(false);
  }

  // CSP Hashes in V1 cannot be enabled without the support of the network
  // service.
  if (!base::FeatureList::IsEnabled(
          network::features::kCSPScriptSrcHashesInV1)) {
    WebRuntimeFeatures::EnableCSPHashesV1(false);
  }

  // AllowUserAgentHeaderFromScript cannot be enabled without the support of
  // the network service, which rejects `content_user_agent` unless its own
  // feature is enabled. --enable-blink-features is applied after the Chromium
  // features are mapped, so it can enable only the Blink feature.
  if (!base::FeatureList::IsEnabled(
          net::features::kAllowUserAgentHeaderFromScript)) {
    LOG_IF(WARNING,
           WebRuntimeFeatures::IsAllowUserAgentHeaderFromScriptEnabled())
        << "AllowUserAgentHeaderFromScript cannot be enabled in this "
           "configuration. Use --"
        << switches::kEnableFeatures << "="
        << net::features::kAllowUserAgentHeaderFromScript.name << " instead.";
    WebRuntimeFeatures::EnableAllowUserAgentHeaderFromScript(false);
  }

  if (!base::FeatureList::IsEnabled(
          blink::features::kPermissionsPolicyForDedicatedWorkers)) {
    LOG_IF(WARNING,
           WebRuntimeFeatures::IsPermissionsPolicyForDedicatedWorkersEnabled())
        << "PermissionsPolicyForDedicatedWorkers cannot be enabled in this "
           "configuration. Use --"
        << switches::kEnableFeatures << "="
        << blink::features::kPermissionsPolicyForDedicatedWorkers.name
        << " instead.";
    WebRuntimeFeatures::EnablePermissionsPolicyForDedicatedWorkers(false);
  }

  if (!base::FeatureList::IsEnabled(
          blink::features::kPermissionsPolicyForSharedWorkers)) {
    LOG_IF(WARNING,
           WebRuntimeFeatures::IsPermissionsPolicyForSharedWorkersEnabled())
        << "PermissionsPolicyForSharedWorkers cannot be enabled in this "
           "configuration. Use --"
        << switches::kEnableFeatures << "="
        << blink::features::kPermissionsPolicyForSharedWorkers.name
        << " instead.";
    WebRuntimeFeatures::EnablePermissionsPolicyForSharedWorkers(false);
  }

  // WindowOpenAlwaysOnTop cannot be enabled without browser-process support
  // (VerifyCreateNewWindowParams rejects always_on_top when the base::Feature
  // is disabled).
  if (!base::FeatureList::IsEnabled(blink::features::kWindowOpenAlwaysOnTop)) {
    WebRuntimeFeatures::EnableFeatureFromString("WindowOpenAlwaysOnTop", false);
  }

  // LegacyAbstractRange (containers on AbstractRange.prototype) is the
  // strict inverse of the global OpaqueRange runtime flag. Resolve this after
  // command-line overrides so the two prototype shapes never coexist. Remove
  // once OpaqueRange ships to stable.
  // crbug.com/421421332
  WebRuntimeFeatures::EnableFeatureFromString(
      "LegacyAbstractRange", !WebRuntimeFeatures::IsOpaqueRangeEnabled());
}

}  // namespace

namespace content {

void SetRuntimeFeaturesDefaultsAndUpdateFromArgs(
    const base::CommandLine& command_line) {
  // Sets experimental features.
  bool enable_experimental_web_platform_features =
      command_line.HasSwitch(switches::kEnableExperimentalWebPlatformFeatures);
  bool enable_blink_test_features =
      command_line.HasSwitch(switches::kEnableBlinkTestFeatures);

  if (enable_blink_test_features) {
    enable_experimental_web_platform_features = true;
    WebRuntimeFeatures::EnableTestOnlyFeatures(true);
  }

  if (enable_experimental_web_platform_features) {
    WebRuntimeFeatures::EnableExperimentalFeatures(true);
  }

  // Sets origin trial features.
  if (command_line.HasSwitch(
          switches::kDisableOriginTrialControlledBlinkFeatures)) {
    WebRuntimeFeatures::EnableOriginTrialControlledFeatures(false);
  }

  // TODO(rodneyding): add doc explaining ways to add new runtime features
  // controls in the following functions.

  SetRuntimeFeaturesFromChromiumFeatures();

  SetRuntimeFeaturesFromCommandLine(command_line);

  SetCustomizedRuntimeFeaturesFromCombinedArgs(command_line);

  // Enable explicitly enabled features, and then disable explicitly disabled
  // ones.
  for (const std::string& feature :
       FeaturesFromSwitch(command_line, switches::kEnableBlinkFeatures)) {
    WebRuntimeFeatures::EnableFeatureFromString(feature, true);
  }
  for (const std::string& feature :
       FeaturesFromSwitch(command_line, switches::kDisableBlinkFeatures)) {
    WebRuntimeFeatures::EnableFeatureFromString(feature, false);
  }

  WebRuntimeFeatures::ApplyEnterprisePolicySwitchesFromCommandLine(
      command_line);

  ResolveInvalidConfigurations();
}

}  // namespace content

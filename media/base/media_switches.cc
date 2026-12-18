// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// 2023-10-22: Newly added flags and features should document an owner and
// expiry condition. The expiry condition is freeform and could be a date,
// experiment, bug, the deletion of a file, etc.

#include "media/base/media_switches.h"

#include <stddef.h>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/logging.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/string_number_conversions.h"
#include "build/build_config.h"
#include "build/chromecast_buildflags.h"
#include "gpu/config/gpu_driver_bug_workarounds.h"
#include "gpu/config/gpu_finch_features.h"
#include "media/base/audio_parameters.h"
#include "media/media_buildflags.h"
#include "ui/gl/gl_features.h"
#include "ui/gl/gl_utils.h"

#if BUILDFLAG(IS_LINUX)
#include "base/cpu.h"
#include "components/system_media_controls/linux/buildflags/buildflags.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "base/win/windows_version.h"
#endif

namespace switches {

namespace autoplay {

// Autoplay policy that requires a document user activation.
const char kDocumentUserActivationRequiredPolicy[] =
    "document-user-activation-required";

// Autoplay policy that does not require any user gesture.
const char kNoUserGestureRequiredPolicy[] = "no-user-gesture-required";

// Autoplay policy to require a user gesture in order to play.
const char kUserGestureRequiredPolicy[] = "user-gesture-required";

}  // namespace autoplay

// Allow users to specify a custom buffer size for debugging purpose.
const char kAudioBufferSize[] = "audio-buffer-size";

// Skip the permission prompt for Captured Surface Control.
const char kAutoGrantCapturedSurfaceControlPrompt[] =
    "auto-grant-captured-surface-control-prompt";

// Command line flag name to set the autoplay policy.
const char kAutoplayPolicy[] = "autoplay-policy";

// NOTE: callers should always use the free functions in
// /media/cast/encoding/encoding_support.h instead of accessing these features
// directly.
//
// TODO(crbug.com/286443864): Guard Cast Sender flags with !IS_ANDROID.
// If enabled, completely disables use of AV1 hardware encoding for Cast
// Streaming sessions.
const char kCastStreamingForceDisableHardwareAv1[] =
    "cast-streaming-force-disable-hardware-av1";

// If enabled, completely disables use of H264 hardware encoding for Cast
// Streaming sessions. Takes precedence over
// kCastStreamingForceEnableHardwareH264.
const char kCastStreamingForceDisableHardwareH264[] =
    "cast-streaming-force-disable-hardware-h264";

// If enabled, completely disables use of HEVC hardware encoding for Cast
// Streaming sessions. Takes precedence over
// kCastStreamingForceEnableHardwareHevc.
const char kCastStreamingForceDisableHardwareHevc[] =
    "cast-streaming-force-disable-hardware-hevc";

// If enabled, completely disables use of VP8 hardware encoding for Cast
// Streaming sessions. Takes precedence over
// kCastStreamingForceEnableHardwareVp8.
const char kCastStreamingForceDisableHardwareVp8[] =
    "cast-streaming-force-disable-hardware-vp8";

// If enabled, completely disables use of VP9 hardware encoding for Cast
// Streaming sessions. Takes precedence over
// kCastStreamingForceEnableHardwareVp9.
const char kCastStreamingForceDisableHardwareVp9[] =
    "cast-streaming-force-disable-hardware-vp9";

// If enabled, allows use of AV1 hardware encoding for Cast Streaming sessions,
// even on platforms where it is disabled due to performance and reliability
// issues. kCastStreamingForceDisableHardwareAv1 must be disabled for this flag
// to take effect.
const char kCastStreamingForceEnableHardwareAv1[] =
    "cast-streaming-force-enable-hardware-av1";

// If enabled, allows use of H264 hardware encoding for Cast Streaming sessions,
// even on platforms where it is disabled due to performance and reliability
// issues. kCastStreamingForceDisableHardwareH264 must be disabled for this flag
// to take effect.
const char kCastStreamingForceEnableHardwareH264[] =
    "cast-streaming-force-enable-hardware-h264";

// If enabled, allows use of HEVC hardware encoding for Cast Streaming sessions,
// even on platforms where it is disabled due to performance and reliability
// issues. kCastStreamingForceDisableHardwareHevc must be disabled for this flag
// to take effect.
const char kCastStreamingForceEnableHardwareHevc[] =
    "cast-streaming-force-enable-hardware-hevc";

// If enabled, allows use of VP8 hardware encoding for Cast Streaming sessions,
// even on platforms where it is disabled due to performance and reliability
// issues. kCastStreamingForceDisableHardwareVp8 must be disabled for this flag
// to take effect.
const char kCastStreamingForceEnableHardwareVp8[] =
    "cast-streaming-force-enable-hardware-vp8";

// If enabled, allows use of VP9 hardware encoding for Cast Streaming sessions,
// even on platforms where it is disabled due to performance and reliability
// issues. kCastStreamingForceDisableHardwareVp9 must be disabled for this flag
// to take effect.
const char kCastStreamingForceEnableHardwareVp9[] =
    "cast-streaming-force-enable-hardware-vp9";

// Specifies the path to the Clear Key CDM for testing, which is necessary to
// support External Clear Key key system when library CDM is enabled. Note that
// External Clear Key key system support is also controlled by feature
// kExternalClearKeyForTesting.
const char kClearKeyCdmPathForTesting[] = "clear-key-cdm-path-for-testing";

// Disable hardware acceleration of mjpeg decode for captured frame, where
// available.
const char kDisableAcceleratedMjpegDecode[] =
    "disable-accelerated-mjpeg-decode";

// Forces input and output stream creation to use fake audio streams.
const char kDisableAudioInput[] = "disable-audio-input";

const char kDisableAudioOutput[] = "disable-audio-output";

// Do not immediately suspend media in background tabs.
const char kDisableBackgroundMediaSuspend[] =
    "disable-background-media-suspend";

// Disables the new rendering algorithm for webrtc, which is designed to improve
// the rendering smoothness.
const char kDisableRTCSmoothnessAlgorithm[] =
    "disable-rtc-smoothness-algorithm";

// Sets the default value for the kLiveCaptionEnabled preference to true.
const char kEnableLiveCaptionPrefForTesting[] =
    "enable-live-caption-pref-for-testing";

// Causes the AudioManager to fail creating audio streams. Used when testing
// various failure cases.
const char kFailAudioStreamCreation[] = "fail-audio-stream-creation";

// Inserts fake background blur state into `VideoFrameMetadata`. The value
// represents the period in milliseconds. eg. Setting it to 1000ms, will cause
// the blur state to cycle between reporting ENABLED for 500ms and DISABLED for
// 500ms.
const char kFakeBackgroundBlurTogglePeriod[] =
    "fake-background-blur-toggle-period";

// Force media player using SurfaceView instead of SurfaceTexture on Android.
// Note: This is used by the Cast playback pipeline and must be kept.
const char kForceVideoOverlays[] = "force-video-overlays";

// Allows explicitly specifying MSE audio/video buffer sizes as megabytes.
// Default values are 150M for video and 12M for audio.
const char kMSEAudioBufferSizeLimitMb[] = "mse-audio-buffer-size-limit-mb";
const char kMSEVideoBufferSizeLimitMb[] = "mse-video-buffer-size-limit-mb";

// Mutes audio sent to the audio device so it is not audible during
// automated testing.
const char kMuteAudio[] = "mute-audio";

// Overrides the default enabled library CDM interface version(s) with the one
// specified with this switch, which will be the only version enabled. For
// example, on a build where CDM 8, CDM 9 and CDM 10 are all supported
// (implemented), but only CDM 8 and CDM 9 are enabled by default:
//  --override-enabled-cdm-interface-version=8 : Only CDM 8 is enabled
//  --override-enabled-cdm-interface-version=9 : Only CDM 9 is enabled
//  --override-enabled-cdm-interface-version=10 : Only CDM 10 is enabled
//  --override-enabled-cdm-interface-version=11 : No CDM interface is enabled
// This can be used for local testing and debugging. It can also be used to
// enable an experimental CDM interface (which is always disabled by default)
// for testing while it's still in development.
const char kOverrideEnabledCdmInterfaceVersion[] =
    "override-enabled-cdm-interface-version";

// Overrides hardware secure codecs support for testing. If specified, real
// platform hardware secure codecs check will be skipped. Valid codecs are:
// - video: "vp8", "vp9", "avc1", "hevc", "dolbyvision", "av01"
// - video that does not support clear lead: `<video>-no-clearlead`, where
//   <video> is from the list above.
// - audio: "mp4a", "vorbis"
// Codecs are separated by comma. For example:
//  --override-hardware-secure-codecs-for-testing=vp8,vp9-no-clearlead,vorbis
//  --override-hardware-secure-codecs-for-testing=avc1,mp4a
// CENC encryption scheme is assumed to be supported for the specified codecs.
// If no valid codecs specified, no hardware secure codecs are supported. This
// can be used to disable hardware secure codecs support:
//  --override-hardware-secure-codecs-for-testing
const char kOverrideHardwareSecureCodecsForTesting[] =
    "override-hardware-secure-codecs-for-testing";

// Force to report VP9 as an unsupported MIME type.
const char kReportVp9AsAnUnsupportedMimeType[] =
    "report-vp9-as-an-unsupported-mime-type";

// For automated testing of protected content, this switch allows specific
// domains (e.g. example.com) to always allow the permission to share the
// protected media identifier. In this context, domain does not include the
// port number. User's content settings will not be affected by enabling this
// switch.
// Reference: https://crbug.com/41317087
// Example:
// --unsafely-allow-protected-media-identifier-for-domain=a.com,b.ca
const char kUnsafelyAllowProtectedMediaIdentifierForDomain[] =
    "unsafely-allow-protected-media-identifier-for-domain";

// Use fake device for Media Stream to replace actual camera and microphone.
// For the list of allowed parameters, see
// FakeVideoCaptureDeviceFactory::ParseFakeDevicesConfigFromOptionsString().
const char kUseFakeDeviceForMediaStream[] = "use-fake-device-for-media-stream";

// Use a fake device for accelerated decoding of MJPEG. This allows, for
// example, testing of the communication to the GPU service without requiring
// actual accelerator hardware to be present.
const char kUseFakeMjpegDecodeAccelerator[] =
    "use-fake-mjpeg-decode-accelerator";

// Play a .wav file as the microphone. Note that for WebRTC calls we'll treat
// the bits as if they came from the microphone, which means you should disable
// audio processing (lest your audio file will play back distorted). The input
// file is converted to suit Chrome's audio buses if necessary, so most sane
// .wav files should work. You can pass either <path> to play the file looping
// or <path>%noloop to stop after playing the file to completion.
//
// Must also be used with kDisableAudioInput or kUseFakeDeviceForMediaStream.
const char kUseFileForFakeAudioCapture[] = "use-file-for-fake-audio-capture";

// Use an .y4m file to play as the webcam. See the comments in
// media/capture/video/file_video_capture_device.h for more details.
const char kUseFileForFakeVideoCapture[] = "use-file-for-fake-video-capture";

// Set number of threads to use for video decoding.
const char kVideoThreads[] = "video-threads";

#if BUILDFLAG(ENABLE_PASSTHROUGH_AUDIO_CODECS)
// Audio codecs supported by the HDMI sink is retrieved from the audio
// service process. EDID contains the Short Audio Descriptors, which list
// the audio decoders supported, and the information is presented as a
// bitmask of supported audio codecs.
const char kAudioCodecsFromEDID[] = "audio-codecs-from-edid";
#endif  // BUILDFLAG(ENABLE_PASSTHROUGH_AUDIO_CODECS)

#if BUILDFLAG(IS_CHROMEOS)
// Allows remote attestation (RA) in dev mode for testing purpose. Usually RA
// is disabled in dev mode because it will always fail. However, there are cases
// in testing where we do want to go through the permission flow even in dev
// mode. This can be enabled by this flag.
const char kAllowRAInDevMode[] = "allow-ra-in-dev-mode";
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_FUCHSIA)
// Forces AudioManagerFuchsia to assume that the AudioCapturer implements echo
// cancellation.
// TODO(crbug.com/42050621): Remove this once AudioManagerFuchsia is updated to
// get this information from AudioCapturerFactory.
const char kAudioCapturerWithEchoCancellation[] =
    "audio-capturer-with-echo-cancellation";
// Enables protected buffers for encrypted video streams.
const char kEnableProtectedVideoBuffers[] = "enable-protected-video-buffers";
// Forces protected memory for all output video buffers generated by
// FuchsiaVideoDecoder, including unencrypted streams. Ignored unless
// --enable-protected-video-buffers is also specified.
const char kForceProtectedVideoOutputBuffers[] =
    "force-protected-video-output-buffers";
// Minimum size for buffer size used for output video frames in
// FuchsiaVideoDecoder. May be set to avoid re-allocating video buffers when an
// application upgrades video resolution mid-stream.
const char kMinVideoDecoderOutputBufferSize[] =
    "min-video-decoder-output-buffer-size";
#endif  // BUILDFLAG(IS_FUCHSIA)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_FREEBSD) || \
    BUILDFLAG(IS_SOLARIS)
// The Alsa device to use when opening an audio input stream.
const char kAlsaInputDevice[] = "alsa-input-device";
// The Alsa device to use when opening an audio stream.
const char kAlsaOutputDevice[] = "alsa-output-device";
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) ||
        // BUILDFLAG(IS_FREEBSD) || BUILDFLAG(IS_SOLARIS)

#if BUILDFLAG(IS_MAC)
// Test-only. Replaces the native screen capture picker (SCContentSharingPicker)
// with a fake picker that selects a source automatically, without showing any
// UI. The fake picker can only capture the browser's own windows, which
// doesn't require screen recording permission.
// The optional value filters the browser windows by title (substring match).
// The largest matching window is used for both window and screen selection:
// window capture captures that window, and screen capture captures the display
// that overlaps it the most. Without a value, the largest browser window is
// used. Only has an effect if the UseSCContentSharingPicker feature is enabled.
// Example: --use-fake-native-screen-capture-picker="Page title"
const char kUseFakeNativeScreenCapturePicker[] =
    "use-fake-native-screen-capture-picker";
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN)
// Use exclusive mode audio streaming for Windows Vista and higher.
// Leads to lower latencies for audio streams which uses the
// AudioParameters::AUDIO_PCM_LOW_LATENCY audio path.
// See http://msdn.microsoft.com/en-us/library/windows/desktop/dd370844.aspx
// for details.
const char kEnableExclusiveAudio[] = "enable-exclusive-audio";
// Use Windows WaveOut/In audio API even if Core Audio is supported.
const char kForceWaveAudio[] = "force-wave-audio";
// Instead of always using the hardware channel layout, check if a driver
// supports the source channel layout.  Avoids outputting empty channels and
// permits drivers to enable stereo to multichannel expansion.  Kept behind a
// flag since some drivers lie about supported layouts and hang when used.  See
// http://crbug.com/259165 for more details.
const char kTrySupportedChannelLayouts[] = "try-supported-channel-layouts";
// Number of buffers to use for WaveOut.
const char kWaveOutBuffers[] = "waveout-buffers";
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(USE_CRAS)
// Use CRAS, the ChromeOS audio server.
const char kUseCras[] = "use-cras";
#endif  // BUILDFLAG(USE_CRAS)

#if BUILDFLAG(USE_V4L2_CODEC)
// Some (Qualcomm only at the moment) V4L2 video decoders require setting the
// framerate so that the hardware decoder can scale the clocks efficiently.
// This provides a mechanism during testing to lock the decoder framerate
// to a specific value.
const char kHardwareVideoDecodeFrameRate[] = "hardware-video-decode-framerate";
#endif  // BUILDFLAG(USE_V4L2_CODEC)

#if BUILDFLAG(USE_V4L2_CODEC) || BUILDFLAG(USE_VAAPI)
// This is needed for V4L2/VAAPI testing using VISL or libfake (virtual drivers)
// on cros VMs. Minigbm buffer allocation is done using the dumb driver with
// vkms.
const char kEnablePrimaryNodeAccessForVkmsTesting[] =
    "enable-primary-node-access-for-vkms-testing";
#endif  // BUILDFLAG(USE_V4L2_CODEC) || BUILDFLAG(USE_VAAPI)

#if BUILDFLAG(USE_VAAPI)
// Allows explicitly picking a device path to find the device for VA-API video
// decoding and encoding.
const char kHardwareVideoDevicePath[] = "hardware-video-device-path";
#endif  // BUILDFLAG(USE_VAAPI)

}  // namespace switches

namespace media {

// Whether we should allow color space changes to flush AcceleratedVideoDecoder.
BASE_FEATURE(kAVDColorSpaceChanges, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables flash to be ducked by audio focus. This is enabled on Chrome OS which
// has audio focus enabled.
BASE_FEATURE(kAudioFocusDuckFlash,
#if BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Pauses AudioRendererMixer's underlying output sink shortly after all inputs
// are removed on explicit player pauses instead of waiting for the 10-second
// mixer pause delay.
BASE_FEATURE(kAudioRendererMixerImmediatePause,
             base::FEATURE_DISABLED_BY_DEFAULT);

// How long to wait before that pause. Resuming within it keeps the stream
// running. Zero pauses synchronously.
const base::FeatureParam<base::TimeDelta>
    kAudioRendererMixerImmediatePauseDelay{&kAudioRendererMixerImmediatePause,
                                           "delay", base::TimeDelta()};

// Allows the AutoPictureInPictureTabHelper to automatically enter
// picture-in-picture when a webpage is occluded by another window.
BASE_FEATURE(kAutoPictureInPictureOnWindowOccluded,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Enables showing auto picture-in-picture permission details in page info.
BASE_FEATURE(kAutoPictureInPicturePageInfoDetails,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables Happiness Tracking Surveys for Auto Picture-in-Picture.
BASE_FEATURE(kAutoPictureInPictureSurveys, base::FEATURE_DISABLED_BY_DEFAULT);

// Whether we should show a setting to disable autoplay policy.
BASE_FEATURE(kAutoplayDisableSettings, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables the Enterprise Autoplay policies (AutoplayAllowed and
// AutoplayAllowlist) on Android.
BASE_FEATURE(kAutoplayPoliciesAndroid, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables Browser Initiated Automatic Picture-in-Picture (ChAP) in dry run
// mode.
//
// When enabled in dry run mode, all ChAP code paths are executed with the
// exception of actually opening the video PiP window, or any other paths that
// may be visible to the user experience. This flag will be used to enable
// analyzing the feature impact and catch early any potential regressions.
BASE_FEATURE(kBrowserInitiatedAutomaticPictureInPictureDryRun,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Controls whether mirroring negotiations will include the AV1 codec for video
// encoding.
//
// NOTE: currently only software AV1 encoding is supported.
// TODO(crbug.com/40246079): hardware AV1 encoding should be added.
BASE_FEATURE(kCastStreamingAv1, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kCastStreamingHardwareHevc, base::FEATURE_DISABLED_BY_DEFAULT);

// Controls the maximum video bitrate for Cast Streaming mirroring sessions.
// Configurable via chrome://flags/#cast-streaming-max-video-bitrate.
BASE_FEATURE(kCastStreamingMaxVideoBitrate, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<int> kCastStreamingMaxVideoBitrateMbps{
    &kCastStreamingMaxVideoBitrate, "max_bitrate_mbps", 5};

BASE_FEATURE(kCastStreamingPerformanceOverlay,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Controls whether mirroring negotiations will include the VP8 codec for video
// encoding.
//
// NOTE: this is the default codec for Cast Streaming. Be careful when
// disabling.
BASE_FEATURE(kCastStreamingVp8, base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether mirroring negotiations will include the VP9 codec for video
// encoding.
BASE_FEATURE(kCastStreamingVp9, base::FEATURE_ENABLED_BY_DEFAULT);

// A video encoder is allowed to drop a frame in cast mirroring.
BASE_FEATURE(kCastVideoEncoderFrameDrop, base::FEATURE_DISABLED_BY_DEFAULT);

// CDM host verification is enabled by default. Can be disabled for testing.
// Has no effect if ENABLE_CDM_HOST_VERIFICATION buildflag is false.
BASE_FEATURE(kCdmHostVerification, base::FEATURE_ENABLED_BY_DEFAULT);

// Elevates the CDM service process' priority to improve media playback
// performance.
BASE_FEATURE(kCdmProcessPriorityElevation, base::FEATURE_ENABLED_BY_DEFAULT);

// Elevates the CDM service process' main thread priority to improve media
// playback performance.
BASE_FEATURE(kCdmThreadPriorityElevation, base::FEATURE_ENABLED_BY_DEFAULT);

// Controls VP8 support for protected media in software-secure CDMs.
// Owner: vpasupathy@chromium.org.
// TODO(crbug.com/580550100): Keep until it can be safely removed; see bug for
// details.
BASE_FEATURE(kCdmVp8Support,
#if BUILDFLAG(ENABLE_LIBRARY_CDMS)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_LIBRARY_CDMS)

// Safety switch to allow us to revert to the previous behavior of using the
// cached bounds when the permission prompt is visible. If this feature is
// enabled (the default), we will clear the cached bounds, whenever the
// permission prompt is visible.
BASE_FEATURE(kClearPipCachedBoundsWhenPermissionPromptVisible,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Killswitch for coarsening CurrentMediaTime() to prevent high-resolution
// timing attacks (crbug.com/562970433). Remove after M157 reaches stable.
BASE_FEATURE(kCoarseWallClockTimeSource, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables the "Copy Video Frame" context menu item.
BASE_FEATURE(kContextMenuCopyVideoFrame, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables the "Save Video Frame As" context menu item.
// On Android, this is "Download Video Frame" context menu item.
BASE_FEATURE(kContextMenuSaveVideoFrameAs, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables the "Search Video Frame with <Search Provider>" context menu item.
BASE_FEATURE(kContextMenuSearchForVideoFrame, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kD3D11VideoDecoderUseSharedHandle,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Runs the media service in the GPU process on a dedicated thread.
BASE_FEATURE(kDedicatedMediaServiceThread,
#if BUILDFLAG(IS_WIN)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

// Defer requesting persistent audio focus until the WebContents is audible.
// The goal is to prevent silent playback from taking audio focus from
// background apps on android, where focus is typically exclusive.
BASE_FEATURE(kDeferAudioFocusUntilAudible,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Killswitch for disallowing mixing opaque and non-opaque responses and
// skipping Service Workers after network redirects in
// ResourceMultiBufferDataProvider (crbug.com/572363265).
// TODO(crbug.com/572363265): Remove killswitch (keeping mixed-opacity responses
// disallowed and post-redirect Service Worker skipping enabled) after M159
// reaches stable.
BASE_FEATURE(kDisallowMixedOpaqueMediaResponses,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Adds an animation to document picture-in-picture resizes.
BASE_FEATURE(kDocumentPictureInPictureAnimateResize,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Allows document picture-in-picture pages to request capture.
BASE_FEATURE(kDocumentPictureInPictureCapture,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Allow document picture-in-picture to navigate.  This should be disabled
// except for testing.
BASE_FEATURE(kDocumentPictureInPictureNavigation,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDocumentPictureInPictureReparenting,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Controls whether the Mirroring Service will fetch, analyze, and store
// information on the quality of the session using RTCP logs.
BASE_FEATURE(kEnableRtcpReporting, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables user control over muting tab audio from the tab strip.
BASE_FEATURE(kEnableTabMuting, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables tracking the occlusion of HW secure encrypted video elements.
// The HW secure check is OS agnostic, but this switch is currently only
// enabled by default on Windows, and not used for other platforms.
BASE_FEATURE(kEncryptedMediaOcclusionTracking,
#if BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN)

// Applies W3C EME section 7.6 media element restrictions to audio accessible
// to script (WebAudio and element capture).
BASE_FEATURE(kEncryptedMediaWebAudioRestriction,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables extended audio bitstream validation (e.g. USAC / xHE-AAC).
BASE_FEATURE(kExtendedAudioBitstreamValidation,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables extended video bitstream validation for H.264 and H.265.
BASE_FEATURE(kExtendedVideoBitstreamValidation,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables support for External Clear Key (ECK) key system for testing on
// supported platforms. On platforms that do not support ECK, this feature has
// no effect.
BASE_FEATURE(kExternalClearKeyForTesting, base::FEATURE_DISABLED_BY_DEFAULT);
// Specifies the path to the MediaFoundation Clear Key CDM for testing.
const base::FeatureParam<std::string> kMediaFoundationClearKeyCdmPathForTesting{
    &kExternalClearKeyForTesting, "media_foundation_cdm_path", ""};

// When enabled, URLProvisionFetcher is hardened against SSRF and OOM by
// restricting requests and redirects to HTTPS POST, and enforcing a maximum
// response size.
BASE_FEATURE(kHardenUrlProvisionFetcher, base::FEATURE_ENABLED_BY_DEFAULT);

// Prevents UrlProvisionFetcher from making a provisioning request. If
// specified, any provisioning request made will not be sent to the provisioning
// server, and the response will indicate a failure to communicate with the
// provisioning server.
BASE_FEATURE(kFailUrlProvisionFetcherForTesting,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Falls back to other decoders after audio/video decode error happens. The
// implementation may choose different strategies on when to fallback. See
// DecoderStream for details. When disabled, playback will fail immediately
// after a decode error happens. This can be useful in debugging and testing
// because the behavior is simpler and more predictable.
BASE_FEATURE(kFallbackAfterDecodeError, base::FEATURE_ENABLED_BY_DEFAULT);

// FeatureManagement gate for Live Translate on ChromeOS devices. No impact
// outside of CrOS.
BASE_FEATURE(kFeatureManagementLiveTranslateCrOS,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Controls whether FFmpegDemuxer attaches the HDR metadata carried by ITU-T
// T.35 timed metadata tracks to the video tracks that reference them.
BASE_FEATURE(kFFmpegDemuxerIT35MetadataTrack, base::FEATURE_ENABLED_BY_DEFAULT);

// Forces software video encoders to be used for low resolutions.
// Enabled-by-default, except for Android where SW encoder for H26x and AV1 are
// (sometimes) not available.
// TODO: crbug.com/40068556 - Enable for Android and remove this flag.
BASE_FEATURE(kForceSoftwareForRtcLowResolutions,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// When getDisplayMedia() is invoked, the user sees and interacts with
// a Chromium prompt through which they choose which tab/window/screen
// to share. If this flag is enabled, then when the user chooses to
// share, transient activation is conferred on the capturing Web application.
//
// TODO(crbug.com/420406085): Remove after January 2028.
// Keep this flag around at least until that date.
BASE_FEATURE(kGetDisplayMediaConfersActivation,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Auto-dismiss global media controls.
BASE_FEATURE(kGlobalMediaControlsAutoDismiss, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables the "Save Video Frame" button in Global Media Controls.
BASE_FEATURE(kGlobalMediaControlsSaveVideoFrame,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enable selection of audio output device in Global Media Controls.
BASE_FEATURE(kGlobalMediaControlsSeamlessTransfer,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enable global VA-API lock. Disable this to use lock-free VA-API function
// calls for thread safe backends.
BASE_FEATURE(kGlobalVaapiLock, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, H.264 keyframe detection becomes stricter for samples whose avc
// config does not provide SPS/PPS. In that case, an IDR alone is not
// sufficient, SPS+PPS must appear in-band to mark it as a keyframe.
BASE_FEATURE(kH264IDRKeyframeRequiresParameterSets,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Skips H.264 NAL units with the unspecified nal_unit_type 31 during Annex B
// conversion, to work around platform decoders that fail on them.
// TODO(b/567236166): Remove once the cros-codecs fix has rolled out.
BASE_FEATURE(kH264SkipUnspecifiedNalus,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Enables handling of hardware media keys for controlling media.
BASE_FEATURE(kHardwareMediaKeyHandling,
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
             base::FEATURE_ENABLED_BY_DEFAULT
#elif BUILDFLAG(IS_LINUX)
#if BUILDFLAG(USE_MPRIS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif  // BUILDFLAG(USE_MPRIS)
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif  // BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) ||
        // BUILDFLAG(IS_LINUX)
);

// Enables hardware secure decryption if supported by hardware and CDM.
// NOTE: For Windows platform, hardware secure decryption is available via
// PlayReady SL3000.
// TODO(xhwang): Currently this is only used for development of new features.
// Apply this to Android and ChromeOS as well where hardware secure decryption
// is already available.
BASE_FEATURE(kHardwareSecureDecryption, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables hardware secure AV1 decoding if supported by the hardware
// and the OS Content Decryption Module (CDM).
BASE_FEATURE(kHardwareSecureDecryptionAv1, base::FEATURE_ENABLED_BY_DEFAULT);

// Allows automatically disabling hardware secure Content Decryption Module
// (CDM) after failures or crashes to fallback to software secure CDMs. If this
// feature is disabled, the fallback will never happen and users could be stuck
// in playback failures.
BASE_FEATURE(kHardwareSecureDecryptionFallback,
             base::FEATURE_ENABLED_BY_DEFAULT);
// Whether disabling hardware secure Content Decryption Module
// (CDM) after failures or crashes to fallback to software secure CDMs should
// use per site logic.
const base::FeatureParam<bool> kHardwareSecureDecryptionFallbackPerSite{
    &kHardwareSecureDecryptionFallback, "per_site", true};
// The minimum and maximum number of days to disable hardware secure Content
// Decryption Module (CDM) as part of the fallback logic.
const base::FeatureParam<int> kHardwareSecureDecryptionFallbackMinDisablingDays{
    &kHardwareSecureDecryptionFallback, "min_disabling_days", 30};
const base::FeatureParam<int> kHardwareSecureDecryptionFallbackMaxDisablingDays{
    &kHardwareSecureDecryptionFallback, "max_disabling_days", 180};
// Whether selected HardwareContextReset events should be considered as failures
// in the hardware secure decryption fallback logic.
const base::FeatureParam<bool>
    kHardwareSecureDecryptionFallbackOnHardwareContextReset{
        &kHardwareSecureDecryptionFallback, "on_hardware_context_reset", true};

// Enables hardware secure VP9 decoding if supported by the hardware
// and the OS Content Decryption Module (CDM).
BASE_FEATURE(kHardwareSecureDecryptionVp9, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, Glic will start captioning as soon as a profile is loaded.
BASE_FEATURE(kHeadlessCaptionEarlyStart, base::FEATURE_DISABLED_BY_DEFAULT);

// Controls headless Live Caption experiment, which is likely unstable.
BASE_FEATURE(kHeadlessLiveCaption, base::FEATURE_DISABLED_BY_DEFAULT);

// Killswitch for enforcing HLS manifest MIME type and X-Content-Type-Options:
// nosniff checks (crbug.com/590071819).
BASE_FEATURE(kHlsEnforceManifestMimeAndNosniff,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Killswitch for rejecting tainted cross-origin HLS manifests and defaulting
// unspecified HLS fetches to CORS anonymous (crbug.com/590071819).
BASE_FEATURE(kHlsRestrictCrossOriginManifests,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Killswitch for rendering IAMF to the stream's channel layout when the sink
// prefers the stream layout (e.g. WebAudio MediaElementAudioSourceNode).
// Owner: lowkey@chromium.org. Expiry: M164.
BASE_FEATURE(kIamfWebAudioStreamLayout, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables the internal Media Session logic without enabling the Media Session
// service.
BASE_FEATURE(kInternalMediaSession,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Enables the Live Caption feature on supported devices.
BASE_FEATURE(kLiveCaption, base::FEATURE_ENABLED_BY_DEFAULT);

// Enable automatic downloading of speech recognition language packs.
BASE_FEATURE(kLiveCaptionAutomaticLanguageDownload,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enable experimental Live Caption languages.
BASE_FEATURE(kLiveCaptionExperimentalLanguages,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Log the amount of flickering between partial results. This measures how often
// the system revises earlier outputs, to quantify the system's output
// instability or flicker. Intuitively, it measures how many tokens must be
// truncated from the previous text before appending any new text. The erasure
// of the current timestep can be calculated from its longest common prefix with
// the previous timestep.
BASE_FEATURE(kLiveCaptionLogFlickerRate, base::FEATURE_DISABLED_BY_DEFAULT);

// Enable or disable Live Caption from the right click menu.
BASE_FEATURE(kLiveCaptionRightClick, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables scrollability in Live Caption. Owner: evliu@google.com,
// see crbug.com/413733359.
BASE_FEATURE(kLiveCaptionScrollable, base::FEATURE_DISABLED_BY_DEFAULT);

// Maximum number of lines retained in the Live Caption bubble when
// scrollability is enabled.
BASE_FEATURE_PARAM(size_t,
                   kLiveCaptionScrollableMaxLines,
                   &kLiveCaptionScrollable,
                   "live_caption_scrollable_max_lines",
                   250);

// Enable speech recognition model LLM integration for Live Caption.
BASE_FEATURE(kLiveCaptionSpeechRecognitionSmallExpertModel,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Use a greedy text stabilizer to reduce flickering when translating partial
// speech recognition results.
BASE_FEATURE(kLiveCaptionUseGreedyTextStabilizer,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Use a wait-k approach to reduce flickering when translating partial speech
// recognition results.
BASE_FEATURE(kLiveCaptionUseWaitK, base::FEATURE_DISABLED_BY_DEFAULT);

// Enable or disable Live Caption support for WebAudio.
BASE_FEATURE(kLiveCaptionWebAudio, base::FEATURE_ENABLED_BY_DEFAULT);

// Logs a DumpWithoutCrashing() call each time the Speech On-Device API (SODA)
// fails to load. Used to diagnose issues when rolling out new versions of the
// SODA library.
BASE_FEATURE(kLogSodaLoadFailures,
             "kLogSodaLoadFailures",
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kMP4TimedMetadataTrack, base::FEATURE_ENABLED_BY_DEFAULT);

// Allows Chrome to reconfigure the sink to match the channel count of the
// source audio data. This ensures opening of an audio output stream to match
// the source audio data channels, to signal to the downstream audio
// subsystem that the audio must be processed according to the source audio
// channel count.
// TODO(crbug.com/445215599): This should be replaced with a MediaClient
// mechanism if it works as intended.
BASE_FEATURE(kMatchSourceAudioChannelLayout, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, MediaCapabilities will check with GPU Video Accelerator
// Factories to determine isPowerEfficient = true/false.
BASE_FEATURE(kMediaCapabilitiesQueryGpuFactories,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, MediaCapabilities enforces strict W3C specification checks
// for single-codec and application/* MIME types in IsValidMimeType().
BASE_FEATURE(kMediaCapabilitiesStrictMimeTypeValidation,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enable Media Capabilities with finch-parameters.
BASE_FEATURE(kMediaCapabilitiesWithParameters,
             base::FEATURE_ENABLED_BY_DEFAULT);

// The following Media Engagement flags are not enabled on mobile platforms:
// - MediaEngagementBypassAutoplayPolicies: enables the Media Engagement Index
//   data to be esude to override autoplay policies. An origin with a high MEI
//   will be allowed to autoplay.
// - PreloadMediaEngagementData: enables a list of origins to be considered as
//   having a high MEI until there is enough local data to determine the user's
//   preferred behaviour.
BASE_FEATURE(kMediaEngagementBypassAutoplayPolicies,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kMediaEngagementHTTPSOnly, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables sending MediaLog to the log stream, which is useful for easier
// development by ensuring logs can be seen without a remote desktop session.
// Only affects builds when DCHECK is on for non-ERROR logs (ERROR logs are
// always sent to the log stream). Enabled by default on Android and ChromeOS.
BASE_FEATURE(kMediaLogToConsole,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Enable the prototype global optimization of tuneables via finch.  See
// media/base/tuneable.h for how to create tuneable parameters.
BASE_FEATURE(kMediaOptimizer,
             "JointMediaOptimizer",
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enable aggregate power measurement for media playback.
BASE_FEATURE(kMediaPowerExperiment, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kMediaSourceSeiRecoveryPointKeyframe,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, chrome would inform Glic once it starts transcribing, if Glic
// requested to be informed.
BASE_FEATURE(kMediaTrasncriptsFlagInPageMetadata,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Allows video playback in Ogg containers (.ogv).
BASE_FEATURE(kOggVideo, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables the On-Device Web Speech feature on supported devices.
BASE_FEATURE(kOnDeviceWebSpeech,
#if BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif  // BUILDFLAG(IS_CHROMEOS)
);

// Enables on-device speech recognition using on-device Gemini Nano.
BASE_FEATURE(kOnDeviceWebSpeechGeminiNano, base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch for requiring sticky activation in SpeechRecognition.install()
// for relaxed model downloads. See https://crbug.com/559063678.
BASE_FEATURE(kOnDeviceWebSpeechRequiresStickyActivation,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables on-device speech recognition using on-device TinyGemma.
BASE_FEATURE(kOnDeviceWebSpeechSmallExpertModel,
             base::FEATURE_DISABLED_BY_DEFAULT);
// Enables multi-language support for on-device speech recognition using
// on-device TinyGemma.
BASE_FEATURE(kOnDeviceWebSpeechSmallExpertModelMultiLanguage,
             base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<std::string>
    kOnDeviceWebSpeechSmallExpertModelLanguages{
        &kOnDeviceWebSpeechSmallExpertModelMultiLanguage, "languages",
        "en-US,fr-FR,it-IT,de-DE,es-ES,ja-JP,hi-IN,pt-BR,ko-KR,pl-PL,th-TH,"
        "tr-TR,id-ID,cmn-Hans-CN,cmn-Hant-TW,vi-VN,ru-RU"};

// Only used for disabling overlay fullscreen (aka SurfaceView) in Clank.
BASE_FEATURE(kOverlayFullscreenVideo,
             "overlay-fullscreen-video",
             base::FEATURE_ENABLED_BY_DEFAULT);

// Causes the AVC parser to additionally parse and indicate when an SEI
// recovery point with `recovery_frame_cnt=0` has been found.
BASE_FEATURE(kParseSEIRecoveryPoints, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPauseMutedBackgroundAudio,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Adds a mute/unmute button to the Video Picture-in-Picture overlay window.
BASE_FEATURE(kPictureInPictureMuteControl, base::FEATURE_ENABLED_BY_DEFAULT);

// Allows usage of OS-level (platform) audio encoders.
BASE_FEATURE(kPlatformAudioEncoder,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Enables the preemptive downloading of the SODA binary and language
// packs.
BASE_FEATURE(kPreemptiveSodaDownload, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kPreloadMediaEngagementData,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

// Enables Media Engagement Index recording. This data will be used to determine
// when to bypass autoplay policies. This is recorded on all platforms.
BASE_FEATURE(kRecordMediaEngagementScores, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables Media Engagement Index recording for Web Audio playbacks.
BASE_FEATURE(kRecordWebAudioEngagement, base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether muted media stream audio should continue to render.
BASE_FEATURE(kRenderMutedAudio, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables a platform-specific resolution cutoff for prioritizing platform
// decoders over software decoders or vice-versa.
//
// Note: This feature is used by ChromeOS tests and shouldn't be removed even
// though it has long been enabled by default.
BASE_FEATURE(kResolutionBasedDecoderPriority, base::FEATURE_ENABLED_BY_DEFAULT);

// Let videos be resumed via remote controls (for example, the notification)
// when in background.
BASE_FEATURE(kResumeBackgroundVideo,
             "resume-background-video",
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Approach original pre-REC MSE object URL autorevoking behavior, though await
// actual attempt to use the object URL for attachment to perform revocation.
// This will hopefully reduce runtime memory bloat for pages that do not
// explicitly detach their HTMLME+MSE object collections nor explicitly revoke
// the object URLs used to attach HTMLME+MSE. When disabled, revocation only
// occurs when application explicitly revokes the object URL, or upon the
// execution context teardown for the MediaSource object. When enabled,
// revocation occurs upon successful start of attachment of HTMLME to the object
// URL. Note, rather than immediately scheduling a task to revoke upon the URL's
// creation, as at least one other browser does and the original File API
// pattern used to follow, this delay until attachment start enables new
// scenarios that could use the object URL for attaching HTMLME+MSE cross-thread
// (MSE-in-workers), where there could be significant delay between the worker
// thread creation of the object URL and the main thread usage of the object URL
// for starting attachment to HTMLME.
BASE_FEATURE(kRevokeMediaSourceObjectURLOnAttach,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Hosts SpeechRecognitionServiceImpl recognizers and SODA lifecycle operations
// on a dedicated background sequence instead of the speech recognition utility
// process main thread. Disabled by default on Windows until a SODA.dll release
// with thread-agnostic callstack verification is rolled out
// (crbug.com/595532815).
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
BASE_FEATURE(kSodaOffMainThread, base::FEATURE_ENABLED_BY_DEFAULT);
#else
BASE_FEATURE(kSodaOffMainThread, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// Asks the Speech On-Device API (SODA) to run its TFLite models through the
// XNNPACK delegate. Older SODA binaries ignore the request.
BASE_FEATURE(kSodaXnnpackDelegate, base::FEATURE_DISABLED_BY_DEFAULT);

// Enable the Speaker Change Detection feature, which inserts a line break when
// the Speech On-Device API (SODA) detects a speaker change.
BASE_FEATURE(kSpeakerChangeDetection, base::FEATURE_DISABLED_BY_DEFAULT);

// CanPlayThrough issued according to standard.
BASE_FEATURE(kSpecCompliantCanPlayThrough, base::FEATURE_ENABLED_BY_DEFAULT);

// Switches to the CDM's required renderer via a pipeline restart when SetCdm()
// is called after a different renderer is already active (e.g. clear playback
// transitioning to encrypted playback). Owner: xhwang@chromium.org.
// TODO(b/591221182): Remove in M166 once stable.
BASE_FEATURE(kSwitchRendererOnLateSetCdm, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables the Unified Autoplay policy by overriding the platform's default
// autoplay policy.
BASE_FEATURE(kUnifiedAutoplay, base::FEATURE_ENABLED_BY_DEFAULT);

// Use AndroidOverlay only if required for secure video playback. This requires
// that |kOverlayFullscreenVideo| is true, else it is ignored.
BASE_FEATURE(kUseAndroidOverlayForSecureOnly,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kUseFakeDeviceForMediaStream,
             "use-fake-device-for-media-stream",
             base::FEATURE_DISABLED_BY_DEFAULT);

// Use SequencedTaskRunner for MediaService.
BASE_FEATURE(kUseSequencedTaskRunnerForMediaService,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Use SequencedTaskRunner for MojoVideoEncodeAcceleratorProvider.
#if !BUILDFLAG(IS_WIN)
BASE_FEATURE(kUseSequencedTaskRunnerForMojoVEAProvider,
#if BUILDFLAG(IS_APPLE)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);
#endif  // !BUILDFLAG(IS_WIN)

// Feature flag to run the MojoAudioDecoderService in a sequence different than
// the other mojo media services. On some Android devices, MediaCodec may block
// the thread which leads to frequent audio decoder underrun in renderer.
// Running the audio decoder in a separate sequence can improve the performance.
// Note: running audio decoder in a separate thread/sequence will cause
// multithread access to mojo media services. For Android audio decoder, the
// thread safety is easier to guarantee because:
//   1. The audio decoder and most of the other mojo media services don't cross
//   reference each other.
//   2. The only exception is CDM so we use a lock inside MojoCdmServiceContext
//   for thread safety.
BASE_FEATURE(kUseTaskRunnerForMojoAudioDecoderService,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Safety switch to allow us to revert to the previous behavior of using the
// restored bounds for PiP windows, rather than the window bounds.  If this
// feature is enabled (the default), then we'll use the window bounds.
BASE_FEATURE(kUseWindowBoundsForPip, base::FEATURE_ENABLED_BY_DEFAULT);

// Ensures that the VAAPI context has been created before performing encrypted
// slice header parsing on ChromeOS VAAPI systems.
// TODO(b/520117896): remove the feature when a workaround can be found in the
// H264VaapiDecoderDelegate.
BASE_FEATURE(kVaapiEarlyPPSParsingForCENCv1,
#if BUILDFLAG(IS_CHROMEOS) && BUILDFLAG(USE_VAAPI)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Enable VA-API hardware low power encoder for all codecs on intel Gen9x gpu.
BASE_FEATURE(kVaapiLowPowerEncoderGen9x, base::FEATURE_ENABLED_BY_DEFAULT);

// NVIDIA VA-API drivers do not support Chromium and can sometimes cause
// crashes, disable VA-API on NVIDIA GPUs by default. See crbug.com/1492880.
// NVIDIA has been considering possibly supporting for an improved driver for
// hardware acceleration for ARM64 linux devices, so we have separated out the
// feature flag on that architecture.
BASE_FEATURE(kVaapiOnNvidiaGPUs,
#if defined(ARCH_CPU_ARM64) && BUILDFLAG(IS_LINUX)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Ensure the advertised minimum supported resolution is larger than or equal to
// a given one (likely QVGA + 1) for certain codecs/modes and platforms, for
// performance reasons. This does not affect JPEG decoding.
//
// NOTE: This feature is default-enabled, but selectively disabled by tests
// so they can test resolutions below the threshold.  See crbug.com/40650027
BASE_FEATURE(kVaapiVideoMinResolutionForPerformance,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Validates that the EncryptionPattern parameters are within the bounds
// specified by ISO/IEC 23001-7:2016.
BASE_FEATURE(kValidateEncryptionPatternSize, base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether to pre-dispatch more decode tasks when pending decodes is
// smaller than maximum supported decodes as advertiszed by decoder.
// Note: This is controlled on a per-board basis by ChromeOS and must be kept.
BASE_FEATURE(kVideoDecodeBatching, base::FEATURE_ENABLED_BY_DEFAULT);

// A video encoder is allowed to drop a frame in WebCodecs.
BASE_FEATURE(kWebCodecsVideoEncoderFrameDrop,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Inform webrtc with correct video color space information whenever
// possible.
BASE_FEATURE(kWebRTCColorAccuracy, base::FEATURE_ENABLED_BY_DEFAULT);

// A hardware video encoder is allowed to drop a frame in WebRTC.
BASE_FEATURE(kWebRTCHardwareVideoEncoderFrameDrop,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kWebRtcAudioNeuralResidualEchoEstimation,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Used to set a few tunable parameters for the WebRTC Media Capabilities
// implementation.
BASE_FEATURE(kWebrtcMediaCapabilitiesParameters,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Controls the persistent license support for protected media that uses
// widevine.
BASE_FEATURE(kWidevinePersistentLicenseSupport,
#if BUILDFLAG(ENABLE_LIBRARY_CDMS)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_LIBRARY_CDMS)

// Use AndroidOverlay only if required for secure video playback. This requires
// that |kOverlayFullscreenVideo| is true, else it is ignored.

// Gated behind feature flag to allow safe rollback of zero-copy capture.
BASE_FEATURE(kZeroCopyDesktopCapture, base::FEATURE_DISABLED_BY_DEFAULT);

#if !BUILDFLAG(IS_ANDROID)
// Blocks picture-in-picture windows while file dialogs are open.
BASE_FEATURE(kFileDialogsBlockPictureInPicture,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Tucks picture-in-picture windows while file dialogs are open.
BASE_FEATURE(kFileDialogsTuckPictureInPicture,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

// If enabled, users can request Media Remoting without fullscreen-in-tab.
BASE_FEATURE(kMediaRemotingWithoutFullscreen,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Enables tracking the position of picture-in-picture windows to know when they
// occlude certain widgets.
BASE_FEATURE(kPictureInPictureOcclusionTracking,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables rendering WebVTT captions into a dedicated video
// Picture-in-Picture surface.
BASE_FEATURE(kPictureInPictureWebVttCaptionSurface,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables video Picture-in-Picture display smoothness optimization.
//
// Ensures that the video PiP window title view is properly sized to only fit
// the favicon and origin.
BASE_FEATURE(kVideoPipDisplaySmoothnessOptimization,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Forces video Picture-in-Picture windows to be treated as trusted for media
// playback. Used for debugging.
BASE_FEATURE(kVideoPipForceTrustedForMediaPlaybackForTesting,
             base::FEATURE_DISABLED_BY_DEFAULT);

#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
// If echo cancellation for a mic signal is requested, mix and cancel all audio
// playback going to a specific output device in the audio service.
BASE_FEATURE(kChromeWideEchoCancellation, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, input audio processing in the audio process may use an ML-based
// voice isolation denoiser.
BASE_FEATURE(kWebRtcVoiceIsolationDenoiser, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, VoiceIsolationHandler uses a dedicated ProcessingAudioFifo to
// run voice isolation on its own real-time processing thread.
BASE_FEATURE(kWebRtcVoiceIsolationProcessingFifo,
             base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<int> kWebRtcVoiceIsolationProcessingFifoSize{
    &kWebRtcVoiceIsolationProcessingFifo, "fifo_size", 10};

#endif  // BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)

#if BUILDFLAG(ENABLE_DAV2D_DECODER)
// Controls whether the Dav2dVideoDecoder is used for AV2 video decoding.
// Owner: tmathmeyer@chromium.org
// Expiry: When enabled by default (crbug.com/576731818).
BASE_FEATURE(kDav2dVideoDecoder, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_DAV2D_DECODER)

#if BUILDFLAG(ENABLE_HEVC_PARSER_AND_HW_DECODER)
// Enables HEVC MediaRecorder muxer support.
BASE_FEATURE(kMediaRecorderHEVCSupport, base::FEATURE_ENABLED_BY_DEFAULT);

#endif  // BUILDFLAG(ENABLE_HEVC_PARSER_AND_HW_DECODER)

#if BUILDFLAG(ENABLE_IAMF_TOOLS)
BASE_FEATURE(kIamfAudioDecoding, base::FEATURE_ENABLED_BY_DEFAULT);

#endif  // BUILDFLAG(ENABLE_IAMF_TOOLS)

#if BUILDFLAG(ENABLE_OPENH264)
// Run-time feature for OpenH264 software encoder.
BASE_FEATURE(kOpenH264SoftwareEncoder, base::FEATURE_ENABLED_BY_DEFAULT);

#endif  // BUILDFLAG(ENABLE_OPENH264)

#if BUILDFLAG(ENABLE_PLATFORM_ENCRYPTED_DOLBY_VISION)
// When ENABLE_PLATFORM_ENCRYPTED_DOLBY_VISION is enabled at build time and
// `kPlatformEncryptedDolbyVision` is enabled at run time, encrypted Dolby
// Vision is allowed in Media Source while clear Dolby Vision is not allowed.
// In this case, this feature allows the support of clear Dolby Vision in Media
// Source, which is useful to work around some JavaScript player limitations.
// Otherwise, this feature has no effect and neither encrypted nor clear Dolby
// Vision is allowed.
BASE_FEATURE(kAllowClearDolbyVisionInMseWhenPlatformEncryptedDvEnabled,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When ENABLE_PLATFORM_ENCRYPTED_DOLBY_VISION is enabled at build time, allow
// the support of encrypted Dolby Vision. Have no effect when
// ENABLE_PLATFORM_ENCRYPTED_DOLBY_VISION is disabled.
BASE_FEATURE(kPlatformEncryptedDolbyVision,
#if BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

#endif  // BUILDFLAG(ENABLE_PLATFORM_ENCRYPTED_DOLBY_VISION)

#if BUILDFLAG(ENABLE_PLATFORM_HEVC)
// Enables HEVC hardware accelerated decoding.
BASE_FEATURE(kPlatformHEVCDecoderSupport, base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_ANDROID)
// Enables HEVC hardware accelerated encoding for Windows, Apple, and Android.
BASE_FEATURE(kPlatformHEVCEncoderSupport, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_APPLE)
// Enables HEVC high-bit-depth hardware accelerated encoding. Covers Main10
// (10-bit 4:2:0) and RExt 8/10-bit 4:2:2 and 4:4:4 on macOS, and the 10-bit
// HEVC range extension profiles on Windows via the D3D12 encoder.
BASE_FEATURE(kPlatformHEVCHbdEncoderSupport, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_APPLE)

#endif  // BUILDFLAG(ENABLE_PLATFORM_HEVC)

#if BUILDFLAG(ENABLE_RUST_OPENH264)
// Enables the Rust port of OpenH264 instead of Cisco's C++ OpenH264 encoder.
BASE_FEATURE(kRustOpenH264Encoding, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_RUST_OPENH264)

#if BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER)
// Enables the use of Symphonia for container demuxing.
// Owner: jophba@chromium.org
// TODO(crbug.com/550619039, jophba): Consider for removal in M177.
BASE_FEATURE(kSymphoniaDemuxing, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSymphoniaAacDemuxing, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSymphoniaFlacDemuxing, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSymphoniaIsomDemuxing, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSymphoniaMkvDemuxing, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSymphoniaMp3Demuxing, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSymphoniaOggDemuxing, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSymphoniaRiffDemuxing, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_SYMPHONIA_DEMUXER)

#if BUILDFLAG(IS_ANDROID)
// Allows audio playback capture on Android.
BASE_FEATURE(kAllowAudioPlaybackCapture, base::FEATURE_ENABLED_BY_DEFAULT);

// Allows the enhanced picture-in-picture transition animation that depend on
// the sourceRectHint PictureInPictureParam.
BASE_FEATURE(kAllowEnhancedPipTransition, base::FEATURE_ENABLED_BY_DEFAULT);

// Allow the media pipeline to prioritize the software decoder provided by
// MediaCodec, instead of the built-in software decoders. This is only enabled
// for platforms which shows worse performance when using the built-in software
// decoders, e.g. Cast on ATV.
BASE_FEATURE(kAllowMediaCodecSoftwareDecoder,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables media capturing to continue in the background.
BASE_FEATURE(kAndroidEnableBackgroundMediaCapturing,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables WebRTC to suspend when the screen is turned off on Android.
// Owner: seannli@google.com
// Expiry: When Android provides a dedicated API for system suspend.
BASE_FEATURE(kAndroidSuspendWebRtcOnScreenOff,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables zero-copy video capture on Android.
BASE_FEATURE(kAndroidZeroCopyVideoCapture, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables automatic Picture-in-Picture on Android for supported websites.
// This triggers for active video playback or camera/microphone usage on sites
// that have registered an auto picture-in-picture action.
BASE_FEATURE(kAutoPictureInPictureAndroid, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables Picture-in-Picture menu item on the video context menu on Android.
BASE_FEATURE(kContextMenuPictureInPictureAndroid,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, an Android audio focus gain only resumes media that an audio
// focus loss paused.
BASE_FEATURE(kFocusGainResumesOnlyFocusLossPauses,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables fullscreen video Picture-in-Picture on Android.
BASE_FEATURE(kFullscreenVideoPictureInPicture,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables block model on supported devices.
// Block model is only supported on Android 17 26Q4+ where the feature is
// properly supported by the framework. Decoders that use a MediaCrypto also
// need kMediaCodecBlockModelEncrypted.
BASE_FEATURE(kMediaCodecBlockModel, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables block model for decoders that use a MediaCrypto (encrypted
// playback). Has no effect unless kMediaCodecBlockModel is enabled.
BASE_FEATURE(kMediaCodecBlockModelEncrypted, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables output-side block model (OutputFrame) on supported devices.
BASE_FEATURE(kMediaCodecBlockModelOutput, base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch for removing idiosyncratic use of MediaCodec color APIs.
BASE_FEATURE(kMediaCodecColorSpaceCleanup, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables MediaDrmBridge to call into MediaDrm API to query HDCP Status to
// support the CDM API GetStatusForPolicy.
BASE_FEATURE(kMediaDrmGetStatusForPolicy, base::FEATURE_ENABLED_BY_DEFAULT);

// An experimental feature to enable persistent-license type support in MediaDrm
// when using Encrypted Media Extensions (EME) API.
// TODO(xhwang): Remove this after feature launch. See http://crbug.com/493521
BASE_FEATURE(kMediaDrmPersistentLicense, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables MediaDrmOriginIdManager to provide preprovisioned origin IDs for
// MediaDrmBridge. If disabled, MediaDrmBridge will get unprovisioned origin IDs
// which will trigger provisioning process after MediaDrmBridge is created.
BASE_FEATURE(kMediaDrmPreprovisioning, base::FEATURE_ENABLED_BY_DEFAULT);

// Determines if MediaDrmOriginIdManager should attempt to pre-provision origin
// IDs at startup (whenever a profile is loaded). Also used by tests that
// disable it so that the tests can setup before pre-provisioning is done.
// Note: Has no effect if kMediaDrmPreprovisioning feature is disabled.
BASE_FEATURE(kMediaDrmPreprovisioningAtStartup,
             base::FEATURE_ENABLED_BY_DEFAULT);

// This feature allows for some MediaDrm functions to be executed in a separate
// process so that crashes do not bring down the browser. Flag is available so
// that it can be disabled for WebView as separate processes are not allowed.
BASE_FEATURE(kMediaDrmQueryInSeparateProcess, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables passing raw CENC initData (concatenated 'pssh' boxes) directly to
// MediaDrm in session creation and updates (e.g. for embedded keys in the PSSH
// to support key rotation) when supported by the platform CDM.
BASE_FEATURE(kMediaDrmRawCencInitData, base::FEATURE_DISABLED_BY_DEFAULT);

// Allows setting SVC bitrate layers for NdkVideoEncodeAccelerator.
BASE_FEATURE(kNdkVideoEncodeAcceleratorBitrateLayering,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Allows native temporal layer ID retrieval for NdkVideoEncodeAccelerator.
BASE_FEATURE(kNdkVideoEncodeAcceleratorNativeSvc,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Deduplicate media notification updates and skip redundant delayed hide tasks.
BASE_FEATURE(kOptimizeMediaNotificationUpdatesAndroid,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Pause media when headphones are unplugged or an external audio device
// disconnects.
BASE_FEATURE(kPauseMediaOnHeadphoneUnplug, base::FEATURE_ENABLED_BY_DEFAULT);

// Pause media when a system sleep/suspension is detected.
BASE_FEATURE(kPauseMediaOnSystemSleepAndroid,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, Playing media sessions will request audio focus from the
// Android system.
BASE_FEATURE(kRequestSystemAudioFocus, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables skipping MediaCodec reallocation if input buffer requirements
// are already met.
BASE_FEATURE(kSkipMediaCodecReallocation, base::FEATURE_ENABLED_BY_DEFAULT);

// Restricts MediaCodecAudioDecoder from handling unencrypted Vorbis, FLAC,
// Opus, and non-xHE-AAC audio, preventing unintended fallback when built-in
// software decoders fail to initialize. Remove and replace with constructor
// arguments for tests after M154.
BASE_FEATURE(kStrictMediaCodecAudioDecoderSupport,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Allows CodecWrapper input queueing and output dequeueing to run without
// holding CodecWrapper's lock on Android S+ (API 31+).
BASE_FEATURE(kUnlockCodecWrapperAroundMediaCodecCalls,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Allow the video decoder (MediaCodecVideoDecoder) to query the MediaCrypto
// object with a mime type to see if a secure decoder component is required.
// If disabled, we use the fallback Widevine L1/L3 security level check.
BASE_FEATURE(kUseMediaCryptoRequiresSecureDecoderComponent,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Use the (hacky) AudioManager.getOutputLatency() call to get the estimated
// hardware latency for a stream for OpenSLES playback.  This is normally not
// needed, except for some Android TV devices.
BASE_FEATURE(kUseAudioLatencyFromHAL, base::FEATURE_DISABLED_BY_DEFAULT);

// Allows Chrome to query Android for supported layouts, and forces the use
// of the layout with the maximum number of channels. This avoids
// downmixing (and losing channel information) if a media file starts with
// a low channel count but switches to a higher channel later in the file.
// For example, when this feature is disabled and playing a media file
// which starts with 5.1 and switches to 7.1, we would be forced to downmix
// from 7.1 to 5.1, since we don't update ChannelLayouts mid-playback.
// Used on Android automotive only.
BASE_FEATURE(kUseAudioManagerMaxChannelLayout,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kUseMediaFormatCodedSize, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_APPLE)
// Enables VideoToolbox zero-copy encode of opaque SharedImage-backed
// VideoFrames.
BASE_FEATURE(kVTVideoEncodeAcceleratorOpaqueSharedImageEncode,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Match the VideoToolbox output pixel format range to the frame color space so
// VideoToolbox does not rescale code values.
BASE_FEATURE(kVideoToolboxFullRangeOutput, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables VideoToolbox zero-copy encode of opaque RGB SharedImage-backed
// VideoFrames (e.g. ARGB, XRGB).
BASE_FEATURE(kVTVideoEncodeAcceleratorOpaqueRgbSharedImageEncode,
             base::FEATURE_DISABLED_BY_DEFAULT);

#endif  // BUILDFLAG(IS_APPLE)

#if BUILDFLAG(IS_CHROMEOS)
BASE_FEATURE(kAudioFlexibleLoopbackForSystemLoopback,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables the new media player features.
BASE_FEATURE(kBackgroundListening, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kCrOSDspBasedAecDeactivatedGroups,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCrOSDspBasedAgcDeactivatedGroups,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCrOSDspBasedNsDeactivatedGroups,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCrOSSystemAECDeactivatedGroups, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCrOSSystemVoiceIsolationOption,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kIgnoreUiGains, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kShowForceRespectUiGainsToggle, base::FEATURE_ENABLED_BY_DEFAULT);

#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX)
// Reduces the number of buffers needed in the output video frame pool to
// populate the Renderer pipeline for hardware accelerated VideoDecoder in
// non-low latency scenarios.
BASE_FEATURE(kReduceHardwareVideoDecoderBuffers,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Spawn utility processes to perform hardware encode acceleration instead of
// using the GPU process.
BASE_FEATURE(kUseOutOfProcessVideoEncoding, base::FEATURE_DISABLED_BY_DEFAULT);

// Enable H264 temporal layer encoding with V4L2 HW encoder on ChromeOS.
BASE_FEATURE(kV4L2H264TemporalLayerHWEncoding,
             base::FEATURE_DISABLED_BY_DEFAULT);

#endif  // BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_FUCHSIA)
// Enables use of Fuchsia's Mediacodec service for encoding.
BASE_FEATURE(kFuchsiaMediacodecVideoEncoder, base::FEATURE_DISABLED_BY_DEFAULT);

#endif  // BUILDFLAG(IS_FUCHSIA)

#if BUILDFLAG(IS_LINUX)
// Enable vaapi/v4l2 video decoding on linux. This is already enabled by default
// on chromeos, but needs an experiment on linux.
BASE_FEATURE(kAcceleratedVideoDecodeLinux,
             "AcceleratedVideoDecoder",
#if BUILDFLAG(USE_VAAPI)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kAcceleratedVideoDecodeLinuxGL, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAcceleratedVideoEncodeLinux,
             "AcceleratedVideoEncoder",
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kPreferV4L2VideoAcceleration, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables system audio mirroring using pulseaudio.
BASE_FEATURE(kPulseaudioLoopbackForCast, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables system audio sharing using pulseaudio.
BASE_FEATURE(kPulseaudioLoopbackForScreenShare,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Ignore the non-intel driver blacklist for VaapiVideoDecoder implementations.
// Intended for manual usage only in order to gauge the status of newer driver
// implementations.
BASE_FEATURE(kVaapiIgnoreDriverChecks, base::FEATURE_DISABLED_BY_DEFAULT);

// Block VA-API decoding on Mesa Gallium driver versions that are deemed likely
// to not contain important security fixes.
BASE_FEATURE(kVaapiBlockDecodeVulnerableMesaGalliumDrivers,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_MAC)
// Enables application audio capture for getDisplayMedia (gDM) window capture in
// macOS.
BASE_FEATURE(kApplicationAudioCaptureMac, base::FEATURE_ENABLED_BY_DEFAULT);

// Forces H264 baseline profile for Cast Streaming on macOS to avoid frame
// reordering issues with Apple Silicon hardware encoders.
BASE_FEATURE(kCastMacForceBaselineProfile, base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether hardware H264 is default enabled on macOS.
BASE_FEATURE(kCastStreamingMacHardwareH264, base::FEATURE_ENABLED_BY_DEFAULT);

// Use AVFoundation instead of AUHAL for PCM playback output on macOS 27+.
// AudioManagerMac selects this backend only when the feature is enabled, the
// format is linear or low-latency PCM, and the latency tag is playback. Stereo
// and multichannel layouts both qualify. macOS can then spatialize playback for
// compatible AirPods (Off, Fixed, Head Tracking).
BASE_FEATURE(kMacAVFoundationPlayback, base::FEATURE_DISABLED_BY_DEFAULT);

// Gates caching macOS native screen-capture picker sessions across repeated
// captures via `content::desktop_capture::RetainNativeScreenCaptureSession()`.
// Tracked under crbug.com/575410002; remove once caching has launched.
BASE_FEATURE(kMacNativeScreenCapturePickerSessionCache,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Upper bound on the idle timeout that `NativeScreenCapturePickerMac` grants
// to a retained capture session. Longer requests are clamped to this value;
// non-positive or infinite values fall back to the default.
const base::FeatureParam<base::TimeDelta>
    kMacNativeScreenCapturePickerSessionCacheMaxIdleTimeout{
        &kMacNativeScreenCapturePickerSessionCache, "max_idle_timeout",
        base::Hours(8)};

// Use the built-in MacOS screen-sharing picker (SCContentSharingPicker). This
// flag will only use the built-in picker on macOS 26.4 and later due to OS
// issues in earlier versions.
BASE_FEATURE(kUseSCContentSharingPicker, base::FEATURE_ENABLED_BY_DEFAULT);

// Lets VideoToolbox decode AV1 streams with multiple spatial layers (WebRTC
// SVC, e.g. L2T2 or L3T3) instead of falling back to software decoding.
BASE_FEATURE(kVideoToolboxAV1SpatialLayerDecoding,
             base::FEATURE_DISABLED_BY_DEFAULT);

#endif  // BUILDFLAG(IS_MAC)

#if (BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN))
// Enforces the use of system echo cancellation.
BASE_FEATURE(kEnforceSystemEchoCancellation, base::FEATURE_DISABLED_BY_DEFAULT);
// If `EnforceSystemEchoCancellation` is enabled and echo cancellation (AEC) is
// requested, two additional parameters can be added: one for the AGC effect and
// one for the NS effect. Note that, system AGC/NS are never enabled
// independently of the system AEC.
//
// If true, system AGC/NS and the WebRTC AGC/NS will run in tandem
// (sequentially) if system echo cancellation is performed and a corresponding
// AGC/NS getUserMedia constraint is specified.
// Example on Windows: constraints ask for [AEC=true, NS=false, AGC=true]. If
// system AEC is supported, it will also lead to system NS and AGC independently
// of the supplied constraints since system effects can't be modified one by one
// on Windows. If `allow_agc_in_tandem` now is set to true, two AGC effects will
// therefore be enabled (system AGC and WebRTC AGC). Also, in this example,
// `allow_ns_in_tandem` will have no effect since setting it to true will not
// override the false constraint setting. Hence, WebRTC NS will be off (but
// system NS will still be on due to system echo cancellation running).
const base::FeatureParam<bool> kEnforceSystemEchoCancellationAllowAgcInTandem{
    &kEnforceSystemEchoCancellation, "allow_agc_in_tandem", false};
const base::FeatureParam<bool> kEnforceSystemEchoCancellationAllowNsInTandem{
    &kEnforceSystemEchoCancellation, "allow_ns_in_tandem", false};

#endif  // (BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN))

#if BUILDFLAG(IS_WIN)
// Enables application audio capture for getDisplayMedia (gDM) window capture in
// Windows.
BASE_FEATURE(kApplicationAudioCaptureWin, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables ducking of other Windows applications.
BASE_FEATURE(kAudioDuckingWin, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables audio offload when supported by endpoints.
BASE_FEATURE(kAudioOffload, base::FEATURE_DISABLED_BY_DEFAULT);
// The buffer time in milliseconds for audio offload.
const base::FeatureParam<double> kAudioOffloadBufferTimeMs{
    &kAudioOffload, "buffer_time_ms", 50};

// Controls whether hardware H264 is default enabled on Windows.
BASE_FEATURE(kCastStreamingWinHardwareH264, base::FEATURE_ENABLED_BY_DEFAULT);

// Enable VP9 kSVC decoding with HW decoder for webrtc use case on Windows.
BASE_FEATURE(kD3D11Vp9kSVCHWDecoding, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kD3D12SharedImageEncode, base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether to use D3D12 video decoder instead of D3D11 when supported.
BASE_FEATURE(kD3D12VideoDecoder, base::FEATURE_DISABLED_BY_DEFAULT);

// Controls whether to enable D3D12 video encode accelerator.
// Owner: zhibo1.wang@intel.com
// Expiry: When enabled by default.
BASE_FEATURE(kD3D12VideoEncodeAccelerator, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kD3D12VideoEncodeAcceleratorL1T3,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Controls whether to cache shared handles for D3D12 video encode accelerator.
BASE_FEATURE(kD3D12VideoEncodeAcceleratorSharedHandleCaching,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables DirectShow GetPhotoState implementation
// Created to act as a kill switch by disabling it, in the case of the
// resurgence of https://crbug.com/722038
BASE_FEATURE(kDirectShowGetPhotoState, base::FEATURE_ENABLED_BY_DEFAULT);

// Requires that setServerCertificate() be called before generateRequest().
// This feature only affects MediaFoundation OS CDMs.
BASE_FEATURE(kHardwareSecureDecryptionRequireServerCert,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Includes Infrared cameras in the list returned for EnumerateDevices() on
// Windows.
BASE_FEATURE(kIncludeIRCamerasInDeviceEnumeration,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kMediaFoundationBatchRead, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<int> kBatchReadCount{&kMediaFoundationBatchRead,
                                              "batch_read_count", 1};

// Enables setting MF_MEDIA_ENGINE_COMPATIBILITY_MODE_CHROMIUM to the Chromium
// compatibility mode attribute on the Media Engine, and the associated
// OnMFSeekRequested handling. TODO(crbug.com/573570907): Remove when the
// Chromium compatibility mode rollout is complete.
BASE_FEATURE(kMediaFoundationChromiumCompatibilityMode,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables the use of MediaFoundationRenderer for clear content on supported
// systems. This is for testing purposes, and is not intended to be enabled
// more broadly.
BASE_FEATURE(kMediaFoundationClearPlayback, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables MediaFoundation based video capture with D3D11
// For feature check of kMediaFoundationD3D11VideoCapture at runtime,
// please use IsMediaFoundationD3D11VideoCaptureEnabled() instead.
BASE_FEATURE(kMediaFoundationD3D11VideoCapture,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enable zero-copy based on MediaFoundation video capture with D3D11.
BASE_FEATURE(kMediaFoundationD3D11VideoCaptureZeroCopy,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, the MediaFoundation D3D11 video capture path backs its capture
// buffer pool with shared image instead of GMB.
BASE_FEATURE(kMediaFoundationD3D11VideoCaptureUseSharedImage,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kMediaFoundationD3DVideoProcessing,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables positioning the virtual video window and triggering Media
// Foundation's GPU adapter selection based on the frame's screen rect.
// This helps ensure the correct GPU adapter is used for HWDRM playback
// on multi-GPU/multi-display systems.
BASE_FEATURE(kMediaFoundationMultiGpuAdapterSelection,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kMediaFoundationSharedImageEncode,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables software rate controller encoding acceleration for Windows.
BASE_FEATURE(kMediaFoundationUseSoftwareRateCtrl,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables MediaFoundation based video capture
BASE_FEATURE(kMediaFoundationVideoCapture, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kMediaFoundationVideoEncodeAccelerator,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables showing permission indicator in the omnibox when a site is allowed or
// denied to to use protected content IDs to play protected content.
BASE_FEATURE(kProtectedMediaIdentifierIndicator,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kWasapiImproveGlitchDetection, base::FEATURE_ENABLED_BY_DEFAULT);

#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(SYSTEM_LOOPBACK_AS_AEC_REFERENCE)
// If echo cancellation for a mic signal is requested, use system loopback
// audio as reference signal to be able to cancel echo from all audio processes
// and not only audio from Chrome.
BASE_FEATURE(kSystemLoopbackAsAecReference, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<bool> kSystemLoopbackAsAecReferenceForcedOn{
    &kSystemLoopbackAsAecReference, "forced_on", false};
// If we are using system loopback as AEC reference, we delay the capture
// signal with `added_delay_ms` so that the reference signal arrives before
// the capture signal.
const base::FeatureParam<int> kAddedProcessingDelayMs{
    &kSystemLoopbackAsAecReference, "added_delay_ms", 170};
// Modifies the number of matched filters used in the AEC delay estimation when
// loopback system AEC is enabled.
const base::FeatureParam<int> kAecDelayNumFilters{
    &kSystemLoopbackAsAecReference, "num_filters", 6};

#endif  // BUILDFLAG(SYSTEM_LOOPBACK_AS_AEC_REFERENCE)

#if BUILDFLAG(USE_LINUX_VIDEO_ACCELERATION)
// Enable Variable Bitrate encoding with hardware accelerated encoders on
// ChromeOS.
BASE_FEATURE(kChromeOSHWVBREncoding,
#if defined(ARCH_CPU_X86_FAMILY)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Limit the number of concurrent hardware decoder instances on ChromeOS.
BASE_FEATURE(kLimitConcurrentDecoderInstances,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Use SequencedTaskRunner for VideoEncodeAccelerator
BASE_FEATURE(kUseSequencedTaskRunnerForVEA, base::FEATURE_DISABLED_BY_DEFAULT);

#if defined(ARCH_CPU_ARM_FAMILY)
// Enable AR30 overlays for 10-bit ARM HWDRM content. If disabled, we will use
// ARGB8888 instead.
// Owner: greenjustin@google.com
// Expiry: When AR30 overlays are stable on devices that support them.
BASE_FEATURE(kEnableArmHwdrm10bitOverlays, base::FEATURE_ENABLED_BY_DEFAULT);

// Enable populating the |needs_detiling| field in |VideoFrameMetadata|. This in
// turn triggers Skia to use the |VulkanImageProcessor| for detiling protected
// content.
// Owner: greenjustin@google.com
// Expiry: When Vulkan detiling is thoroughly tested and verified to work.
BASE_FEATURE(kEnableProtectedVulkanDetiling, base::FEATURE_ENABLED_BY_DEFAULT);

// Experimental support for GL based image processing. On some architectures,
// the hardware accelerated video decoder outputs frames in a format not
// understood by the display controller. We usually use LibYUV to convert these
// frames. This flag enables an experimental GL-based conversion method.
BASE_FEATURE(kPreferGLImageProcessor, base::FEATURE_DISABLED_BY_DEFAULT);

// Experimental support for software based MT21 conversion. On some (older)
// architectures, the hardware video decoder outputs frames in a pixel format
// known as MT21. Normally a hardware block performs to the conversion between
// this pixel format and NV12, but this flag will use a software equivalent
// instead.
BASE_FEATURE(kPreferSoftwareMT21, base::FEATURE_DISABLED_BY_DEFAULT);

// Experimental support for GL based scaling for NV12 on Trogdor.
// Normally LibYUV is used to scale these frames. This flag enables
// an experimental GL-based scaling method.
// Owner: bchoobineh@chromium.org
// Expiry: When GLImageProcessor is deleted
BASE_FEATURE(kUseGLForScaling, base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(USE_CHROMEOS_PROTECTED_MEDIA)
// Enable use of HW based L1 Widevine DRM via the cdm-oemcrypto daemon on
// ChromeOS. This flag is temporary while we finish development.
// Expiry: M133
// TODO(b/364969273): Remove this flag later.
BASE_FEATURE(kEnableArmHwdrm, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(USE_CHROMEOS_PROTECTED_MEDIA)
#endif  // defined(ARCH_CPU_ARM_FAMILY)
#endif  // BUILDFLAG(USE_LINUX_VIDEO_ACCELERATION)

#if defined(ARCH_CPU_X86_FAMILY) && BUILDFLAG(IS_CHROMEOS)
// Enables VSync aligned MJPEG decoding.
BASE_FEATURE(kVSyncMjpegDecoding, base::FEATURE_DISABLED_BY_DEFAULT);

// Enable AV1 temporal layer encoding with HW encoder on ChromeOS.
BASE_FEATURE(kVaapiAV1TemporalLayerHWEncoding,
             "VaapiAv1TemporalLayerEncoding",
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enable software bitrate controller for H264 temporal layer encoding with HW
// encoder on ChromeOS.
BASE_FEATURE(kVaapiH264SWBitrateController, base::FEATURE_DISABLED_BY_DEFAULT);

// Enable VP9 S-mode encoding with HW encoder for webrtc use case on ChromeOS.
BASE_FEATURE(kVaapiVp9SModeHWEncoding, base::FEATURE_ENABLED_BY_DEFAULT);

#endif  // defined(ARCH_CPU_X86_FAMILY) && BUILDFLAG(IS_CHROMEOS)

std::string GetEffectiveAutoplayPolicy(const base::CommandLine& command_line) {
  // Return the autoplay policy set in the command line, if any.
  if (command_line.HasSwitch(switches::kAutoplayPolicy)) {
    return command_line.GetSwitchValueASCII(switches::kAutoplayPolicy);
  }

  if (base::FeatureList::IsEnabled(media::kUnifiedAutoplay)) {
    return switches::autoplay::kDocumentUserActivationRequiredPolicy;
  }

// The default value is platform dependent.
#if BUILDFLAG(IS_ANDROID)
  return switches::autoplay::kUserGestureRequiredPolicy;
#else
  return switches::autoplay::kNoUserGestureRequiredPolicy;
#endif
}

// Return bitmask of audio formats supported by EDID.
uint32_t GetPassthroughAudioFormats() {
#if BUILDFLAG(ENABLE_PASSTHROUGH_AUDIO_CODECS)
  // Return existing value if codec_bitmask has previously been retrieved,
  static const uint32_t codec_bitmask = []() {
    auto* command_line = base::CommandLine::ForCurrentProcess();
    uint32_t value = 0;
    if (command_line->HasSwitch(switches::kAudioCodecsFromEDID)) {
      const std::string switch_value =
          command_line->GetSwitchValueASCII(switches::kAudioCodecsFromEDID);
      if (!base::StringToUint(switch_value, &value)) {
        LOG(WARNING) << "Invalid value for --audio-codecs-from-edid: "
                     << switch_value << ". Falling back to 0.";
        return 0u;
      }
    }
    return value;
  }();
  return codec_bitmask;
#else
  return 0;
#endif  // BUILDFLAG(ENABLE_PASSTHROUGH_AUDIO_CODECS)
}

bool IsApplicationLoopbackCaptureSupported() {
#if BUILDFLAG(IS_WIN)
  return base::FeatureList::IsEnabled(kApplicationAudioCaptureWin) &&
         IsWindowsProcessLoopbackCaptureSupported();
#elif BUILDFLAG(IS_MAC)
  return base::FeatureList::IsEnabled(kApplicationAudioCaptureMac) &&
         media::IsMacCatapSystemLoopbackCaptureSupported();
#else
  return false;
#endif
}

bool IsAudioProcessMlModelUsageEnabled() {
  if (!media::IsChromeWideEchoCancellationEnabled()) {
    // The feature relies on Chrome-wide echo cancellation being enabled,
    // because that is when the audio service has processing that may use a
    // model.
    return false;
  }
#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
  if (base::FeatureList::IsEnabled(kWebRtcVoiceIsolationDenoiser)) {
    return true;
  }
#endif
  return base::FeatureList::IsEnabled(kWebRtcAudioNeuralResidualEchoEstimation);
}

bool IsChromeWideEchoCancellationEnabled() {
#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
  return base::FeatureList::IsEnabled(kChromeWideEchoCancellation) &&
         !IsSystemEchoCancellationEnforced();
#else
  return false;
#endif
}

bool IsDedicatedMediaServiceThreadEnabled(gl::ANGLEImplementation impl) {
#if BUILDFLAG(IS_WIN)
  // Only D3D11 device supports multi-threaded use.
  if (impl != gl::ANGLEImplementation::kD3D11) {
    return false;
  }
#endif

  return base::FeatureList::IsEnabled(kDedicatedMediaServiceThread);
}

bool IsHardwareSecureDecryptionEnabled() {
  return base::FeatureList::IsEnabled(kHardwareSecureDecryption);
}

bool IsIamfAudioDecodingSupported() {
#if BUILDFLAG(ENABLE_PLATFORM_IAMF_AUDIO)
  return true;
#elif BUILDFLAG(ENABLE_IAMF_TOOLS)
  return base::FeatureList::IsEnabled(kIamfAudioDecoding);
#else
  return false;
#endif
}

bool IsLiveTranslateEnabled() {
#if BUILDFLAG(IS_CHROMEOS)
  return base::FeatureList::IsEnabled(kFeatureManagementLiveTranslateCrOS);
#else
  return true;
#endif
}

bool IsRestrictOwnAudioSupported() {
#if BUILDFLAG(IS_MAC)
  return IsMacCatapSystemLoopbackCaptureSupported();
#elif BUILDFLAG(IS_WIN)
  return IsWindowsProcessLoopbackCaptureSupported();
#else
  return false;
#endif
}

bool IsSystemEchoCancellationEnforced() {
#if (BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN))
  return base::FeatureList::IsEnabled(kEnforceSystemEchoCancellation);
#else
  return false;
#endif
}

bool IsSystemEchoCancellationEnforcedAndAllowAgcInTandem() {
#if (BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN))
  return base::FeatureList::IsEnabled(media::kEnforceSystemEchoCancellation) &&
         media::kEnforceSystemEchoCancellationAllowAgcInTandem.Get();
#else
  return false;
#endif
}

bool IsSystemEchoCancellationEnforcedAndAllowNsInTandem() {
#if (BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN))
  return base::FeatureList::IsEnabled(media::kEnforceSystemEchoCancellation) &&
         media::kEnforceSystemEchoCancellationAllowNsInTandem.Get();
#else
  return false;
#endif
}

bool IsSystemLoopbackAsAecReferenceEnabled() {
#if BUILDFLAG(SYSTEM_LOOPBACK_AS_AEC_REFERENCE)

#if BUILDFLAG(IS_MAC)
  if (!IsMacCatapSystemLoopbackCaptureSupported()) {
    return false;
  }
#elif BUILDFLAG(IS_WIN)
  if (!IsWindowsProcessLoopbackCaptureSupported()) {
    return false;
  }
#endif
  return base::FeatureList::IsEnabled(kSystemLoopbackAsAecReference);

#else  // BUILDFLAG(SYSTEM_LOOPBACK_AS_AEC_REFERENCE)
  return false;
#endif
}

bool IsSystemLoopbackAsAecReferenceForcedOn() {
#if BUILDFLAG(SYSTEM_LOOPBACK_AS_AEC_REFERENCE)
  return IsSystemLoopbackAsAecReferenceEnabled() &&
         kSystemLoopbackAsAecReferenceForcedOn.Get();
#else
  return false;
#endif
}

bool IsSystemLoopbackCaptureSupported() {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(USE_CRAS)
  return true;
#elif BUILDFLAG(IS_MAC)
  return (IsMacSckSystemLoopbackCaptureSupported() ||
          IsMacCatapSystemLoopbackCaptureSupported());
#elif BUILDFLAG(IS_LINUX) && defined(USE_PULSEAUDIO)
  return true;
#else
  return false;
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(USE_CRAS)
}

bool IsVideoCaptureAcceleratedJpegDecodingEnabled() {
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableAcceleratedMjpegDecode)) {
    return false;
  }
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kUseFakeMjpegDecodeAccelerator)) {
    return true;
  }
#if BUILDFLAG(IS_CHROMEOS)
  return true;
#else
  return false;
#endif
}

#if BUILDFLAG(IS_ANDROID)
bool IsAndroidZeroCopyVideoCaptureEnabled(
    const gpu::GpuDriverBugWorkarounds& gpu_workarounds) {
  return !gpu_workarounds.disable_android_zero_copy_video_capture &&
         base::FeatureList::IsEnabled(media::kAndroidZeroCopyVideoCapture);
}

#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_MAC)
namespace {
// Enables system audio loopback capture using the macOS Screen Capture Kit
// framework, regardless of the system version.
BASE_FEATURE(kMacSckSystemAudioLoopbackOverride,
             base::FEATURE_DISABLED_BY_DEFAULT);
}  // namespace

bool IsMacCatapSystemLoopbackCaptureSupported() {
  return (base::mac::MacOSVersion() >= 14'02'00);
}

bool IsMacSckSystemLoopbackCaptureSupported() {
  // Disabled on macOS 15.0 due to problems with permission prompt.
  // The override feature is useful for testing on unsupported versions.
  return (base::mac::MacOSVersion() < 15'00'00) ||
         base::FeatureList::IsEnabled(kMacSckSystemAudioLoopbackOverride);
}

#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN)
bool IsMediaFoundationD3D11VideoCaptureEnabled() {
  return base::FeatureList::IsEnabled(kMediaFoundationD3D11VideoCapture);
}

bool IsWindowsProcessLoopbackCaptureSupported() {
  return (base::win::GetVersion() >= base::win::Version::WIN11);
}

#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(SYSTEM_LOOPBACK_AS_AEC_REFERENCE)
base::TimeDelta GetAecAddedDelay() {
  CHECK(IsSystemLoopbackAsAecReferenceEnabled());
  return base::Milliseconds(kAddedProcessingDelayMs.Get());
}

int GetAecDelayNumFilters() {
  CHECK(IsSystemLoopbackAsAecReferenceEnabled());
  return kAecDelayNumFilters.Get();
}

#endif  // BUILDFLAG(SYSTEM_LOOPBACK_AS_AEC_REFERENCE)

bool IsMacAVFoundationPlaybackSupported(const AudioParameters& params) {
#if BUILDFLAG(IS_MAC)
  if (__builtin_available(macOS 27, *)) {
    const bool pcm =
        params.IsValid() &&
        (params.format() == AudioParameters::AUDIO_PCM_LOW_LATENCY ||
         params.format() == AudioParameters::AUDIO_PCM_LINEAR);
    return pcm && base::FeatureList::IsEnabled(kMacAVFoundationPlayback) &&
           params.latency_tag() == AudioLatency::Type::kPlayback;
  }
#endif
  return false;
}

}  // namespace media

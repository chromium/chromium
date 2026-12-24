// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/common/features.h"

#include <algorithm>
#include <string>
#include <vector>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/logging.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/string_split.h"
#include "base/system/sys_info.h"
#include "build/build_config.h"
#include "components/viz/common/switches.h"
#include "components/viz/common/viz_utils.h"
#include "gpu/config/gpu_driver_bug_workaround_type.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_switches.h"
#include "media/media_buildflags.h"
#include "ui/gl/gl_switches.h"


#if BUILDFLAG(IS_WIN)
#include "base/win/windows_version.h"
#endif  // BUILDFLAG(IS_WIN)

namespace features {

#if BUILDFLAG(IS_ANDROID)
// If this flag is enabled, a DumpWithoutCrashing() is captured when a bad
// state is detected when moving the composited UI. For example, this could
// mean scrolling without a resource, or OffsetTagValues trying to position
// the UI outside of their valid constraints.
BASE_FEATURE(kAndroidDumpForBadCompositedUiState,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Controls early Android GPU/Viz initialization and asynchronous
// CompositorGpuThread SharedContextState prewarming during startup so first
// paint does not serialize GPU/Viz setup behind SurfaceView creation.
BASE_FEATURE(kAndroidEarlyGpuChannelAndCompositorPrewarm,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables the use of SurfaceControl underlays/overlays for HDR content on
// Android. When disabled (default), HDR video is composited directly by
// SkiaRenderer to prevent tone-mapping mismatches between
// SurfaceFlinger/RenderEngine and Skia when UI controls are shown/hidden.
BASE_FEATURE(kAndroidSurfaceControlHdrOverlays,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When a window is occluded, whether it should become invisible, and the
// visibility update should be propagated to viz. This is required to reclaim
// buffers service-side.
BASE_FEATURE(kPropagateOcclusionToVizAndroid,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

// If enabled, each render pass eligible for scanout gets its own BufferQueue.
// This allows for BufferQueue to be used in scenarios like partial delegated
// compositing, where no root render pass is present.
BASE_FEATURE(kBufferQueuePerRenderPass, base::FEATURE_DISABLED_BY_DEFAULT);

// When the viz::Display visibility changes, whether to destroy all the buffers
// in the various BufferQueues associated with it. This saves memory, at the
// cost of recreating the buffers when becoming visible again.
BASE_FEATURE(kVizBufferQueueDiscardOnVisibilityChange,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kUseDrmBlackFullscreenOptimization,
#if BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kUseFrameIntervalDeciderAdaptiveFrameRate,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, FrameIntervalDecider uses ContinuousRangeSettings bounded by the
// display's max supported refresh rate, instead of passing matched frame
// intervals through unbounded.
BASE_FEATURE(kAndroidFrameIntervalContinuousRange,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, `ExternalBeginFrameSourceAndroid::AChoreographerImpl` derives a
// VSync interval from the frame timelines that the OS provided via the callback
// registered through `AChoreographer_postVsyncCallback` (as long as the OS
// provided at least two timelines) and populates
// `BeginFrameArgs::deadline_derived_interval`. `AChoreographerImpl` might snap
// this timeline-derived interval to the closest display-supported interval (in
// `Display.getSupportedRefreshRates()`) or, if
// `kCalculateDeadlineDerivedIntervalSnapToOsProvidedParam` is true, the
// OS-provided VSync interval (from
// `AChoreographer_registerRefreshRateCallback`), depending on
// `kCalculateDeadlineDerivedIntervalSnapToleranceParam`.
BASE_FEATURE(kCalculateDeadlineDerivedInterval,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Specifies how far `ExternalBeginFrameSourceAndroid::AChoreographerImpl` can
// snap from the timeline-derived VSync interval to a candidate VSync interval
// (a display-supported VSync interval or, if
// `kCalculateDeadlineDerivedIntervalSnapToOsProvidedParam` is true, the
// OS-provided VSync interval), as a fraction of the timeline-derived VSync
// interval (e.g. 0.1 means 10%). Given a timeline-derived interval TDI,
// candidate interval CI and snap tolerance ST, `AChoreographerImpl` will snap
// TDI to CI if:
//
// `|TDI - CI| <= ST * TDI`
//
// (choosing the candidate closest to TDI if multiple satisfy the inequality).
// If this parameter is zero (`ST = 0`), `AChoreographerImpl` won't snap at all.
const base::FeatureParam<double>
    kCalculateDeadlineDerivedIntervalSnapToleranceParam = {
        &kCalculateDeadlineDerivedInterval,
        "snap_tolerance",
        0.0,
};

// If true, `ExternalBeginFrameSourceAndroid::AChoreographerImpl` also considers
// the OS-provided VSync interval (from
// `AChoreographer_registerRefreshRateCallback`), in addition to
// display-supported VSync intervals, when snapping the timeline-derived VSync
// interval within `kCalculateDeadlineDerivedIntervalSnapToleranceParam`.
const base::FeatureParam<bool>
    kCalculateDeadlineDerivedIntervalSnapToOsProvidedParam = {
        &kCalculateDeadlineDerivedInterval,
        "snap_to_os_provided",
        false,
};

// If enabled, `ExternalBeginFrameSourceAndroid::AChoreographerImpl` subsamples
// pacesetter VSync callbacks when the display's refresh rate is an integer
// divisor of the pacesetter refresh rate (e.g. a 60Hz external display
// connected to a device with a 120Hz internal pacesetter display).
BASE_FEATURE(kAndroidSubsampleVsyncForDisplayRefreshRate,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kUseMultipleOverlays,
#if BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);
const char kMaxOverlaysParam[] = "max_overlays";

BASE_FEATURE(kDelegatedCompositing, base::FEATURE_DISABLED_BY_DEFAULT);

const char kDrawQuadSplit[] = "num_of_splits";

// If enabled, overrides the maximum number (exclusive) of quads one draw quad
// can be split into during occlusion culling.
BASE_FEATURE(kDrawQuadSplitLimit, base::FEATURE_DISABLED_BY_DEFAULT);

constexpr base::FeatureParam<DelegatedCompositingMode>::Option
    kDelegatedCompositingModeOption[] = {
        {DelegatedCompositingMode::kFull, "full"},
#if BUILDFLAG(IS_WIN)
        {DelegatedCompositingMode::kLimitToUi, "limit_to_ui"},
#endif
};
const base::FeatureParam<DelegatedCompositingMode>
    kDelegatedCompositingModeParam = {
        &kDelegatedCompositing,
        "mode",
#if BUILDFLAG(IS_WIN)
        // TODO(crbug.com/324460866): Windows does not fully support full
        // delegated compositing.
        DelegatedCompositingMode::kLimitToUi,
#else
        DelegatedCompositingMode::kFull,
#endif
        &kDelegatedCompositingModeOption,
};

#if BUILDFLAG(IS_WIN)
// If enabled, the overlay processor will force the use of dcomp surfaces as the
// render pass backing while delegated ink is being employed. This will avoid
// the need for finding what surface to synchronize ink updates with by making
// all surfaces synchronize with dcomp commit
BASE_FEATURE(kDCompSurfacesForDelegatedInk, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, Chromium will utilize DXGI SwapChains and DComp visuals as the
// software output device rather than GDI bit block transfer to the redirection
// bitmap. Additionally, the redirection bitmap will be removed and replaced
// with the native acrylic background effect on Win11. Since the browser window
// appears before the GPU process is able to draw content into it, the acrylic
// effect gives the user feedback that a window is present and content is
// coming. Without the acrylic effect a transparent window will appear with a 1
// pixel border that eats all mouse clicks; not a good user experience. Further,
// the acylic effect will appear in uncovered regions of the window when the
// user resizes the window.
BASE_FEATURE(kRemoveRedirectionBitmap, base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// Submit CompositorFrame from SynchronousLayerTreeFrameSink directly to viz in
// WebView.
BASE_FEATURE(kVizFrameSubmissionForWebView, base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_FUCHSIA)
// Enables SkiaOutputDeviceBufferQueue instead of Vulkan swapchain on Fuchsia.
BASE_FEATURE(kUseSkiaOutputDeviceBufferQueue, base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// Whether we should log extra debug information to webrtc native log.
BASE_FEATURE(kWebRtcLogCapturePipeline, base::FEATURE_DISABLED_BY_DEFAULT);

// Used to debug Android WebView Vulkan composite. Composite to an intermediate
// buffer and draw the intermediate buffer to the secondary command buffer.
BASE_FEATURE(kWebViewVulkanIntermediateBuffer,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// If enabled and the device's SOC manufacturer is in the allowlist, WebView
// reports the set of threads involved in frame production to HWUI, and they're
// included in the HWUI ADPF session.
// If disabled, WebView never uses ADPF.
BASE_FEATURE(kWebViewEnableADPF, base::FEATURE_ENABLED_BY_DEFAULT);

// The allowlist format is a "|" separated string, e.g. "A|B|XY" for allowing
// SoC manufacturers A, B, and XY.
const base::FeatureParam<std::string> kWebViewADPFSocManufacturerAllowlist{
    &kWebViewEnableADPF, "webview_soc_manufacturer_allowlist", "Google"};
#endif

#if BUILDFLAG(IS_APPLE)
// Increase the max CALayer number allowed for CoreAnimation.
// * If this feature is disabled, then the default limit is 128 quads,
//   unless there are 5 or more video elements present, in which case
//   the limit is 300.
// * If this feature is enabled, then these limits are 512, and can be
// overridden by the "default" and "many-videos"
//   feature parameters.
BASE_FEATURE(kCALayerNewLimit, base::FEATURE_DISABLED_BY_DEFAULT);
// Set FeatureParam default to -1. CALayerOverlayProcessor choose the default in
// ca_layer_overlay.cc When it's < 0.
const base::FeatureParam<int> kCALayerNewLimitDefault{&kCALayerNewLimit,
                                                      "default", -1};
const base::FeatureParam<int> kCALayerNewLimitManyVideos{&kCALayerNewLimit,
                                                         "many-videos", -1};
#endif

#if BUILDFLAG(IS_MAC)
// Whether the presentation should be delayed until the next DisplayLink
// callback. Currently only for frames that handle interaction.
BASE_FEATURE(kVSyncAlignedPresentationForScrolling,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kUseDisplayRefreshRateForTimer, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kForceMacVSyncTimerForDebugging,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kAllowUndamagedNonrootRenderPassToSkip,
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// if enabled, Any CompositorFrameSink of type video that defines a preferred
// framerate that is below the display framerate will throttle OnBeginFrame
// callbacks to match the preferred framerate.
BASE_FEATURE(kOnBeginFrameThrottleVideo, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, Chrome uses ADPF(Android Dynamic Performance Framework) if the
// device's SOC manufacturer is in the allowlist.
// If disabled, Chrome never uses ADPF.
BASE_FEATURE(kAdpf, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<std::string> kADPFSocManufacturerAllowlist{
    &kAdpf, "soc_manufacturer_allowlist", "Google"};

// If enabled, Chrome includes the Renderer Main thread(s) into the
// ADPF(Android Dynamic Performance Framework) hint session.
BASE_FEATURE(kEnableADPFRendererMain, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, Chrome uses notifyWorkloadReset method on viz wakeup instead of
// sending a timing report with a fake actual duration > target duration.
// Supported only on Android >= 16.
BASE_FEATURE(kEnableADPFWorkloadReset, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, Chrome excludes Renderer Main threads from the
// ADPF(Android Dynamic Performance Framework) hint session during scrolls.
BASE_FEATURE(kEnableADPFScrollNoRendererMain,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If true, a Renderer's main thread is kept in the ADPF session during a
// scroll that requires main thread repaints, because the main thread is on
// the critical path of each frame in that case.
BASE_FEATURE_PARAM(bool,
                   kADPFScrollNoRendererMainUnlessScrollsOnMain,
                   &kEnableADPFScrollNoRendererMain,
                   false);

// If true, Renderer main threads excluded during a scroll are restored to the
// ADPF session on `WakeUp()` (touch start) before issuing the wake-up boost, so
// post-scroll interactions (e.g. taps) don't run unboosted. Only takes effect
// on Android U+ where `APerformanceHint_setThreads` is supported.
BASE_FEATURE_PARAM(bool,
                   kADPFScrollNoRendererMainRestoreOnWakeUp,
                   &kEnableADPFScrollNoRendererMain,
                   false);

// If enabled, Chrome calls the SetThreads
// ADPF(Android Dynamic Performance Framework) method on a worker thread
// instead of Viz. The goal is to prevent Viz from blocking on a binder call.
BASE_FEATURE(kEnableADPFAsyncSetThreads, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, Chrome includes the main thread of a main frame Renderer into
// the ADPF(Android Dynamic Performance Framework) hint session as soon as the
// Renderer has registered its threads, instead of only after it contributed
// to a drawn frame. This only affects Renderers whose frame sink has not
// activated a surface yet, i.e. the Renderer committing a page load until it
// produces its first frame.
BASE_FEATURE(kEnableADPFPendingRendererMain, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, Viz relaxes the ADPF target work duration to match low-cadence
// (< 50 fps) passive video playback when the page is in fullscreen mode
// (including HTML5 fullscreen as well as inline video when browser controls
// are hidden).
BASE_FEATURE(kAdpfRelaxFrameDeadlineOnFullscreenVideo,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, we immediately send acks to clients when a viz surface
// activates. This effectively removes back-pressure. This can result in wasted
// work and contention, but should regularize the timing of client rendering.
BASE_FEATURE(kAckOnSurfaceActivationWhenInteractive,
             base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<int>
    kNumCooldownFramesForAckOnSurfaceActivationDuringInteraction{
        &kAckOnSurfaceActivationWhenInteractive, "frames", 3};

// If enabled, DisplayScheduler will attempt to select a future deadline if the
// preferred deadline is not achievable.
BASE_FEATURE(kSelectFutureFrameDeadline, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAllowMultipleSwapsPerVsync, base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// If enabled, DisplayScheduler will use a custom FrameDeadlineDecider to
// dynamically select VSync deadlines based on input timestamps.
BASE_FEATURE(kUseAndroidCustomFrameDeadlines,
             base::FEATURE_DISABLED_BY_DEFAULT);

constexpr base::FeatureParam<FrameDeadlineDeciderSequenceStrategy>::Option
    kFrameDeadlineDeciderSequenceStrategyOptions[] = {
        {FrameDeadlineDeciderSequenceStrategy::kPresentationDeltaLocking,
         "presentation_delta_locking"},
        {FrameDeadlineDeciderSequenceStrategy::kOsPreferredDeltaLocking,
         "os_preferred_delta_locking"},
};
const base::FeatureParam<FrameDeadlineDeciderSequenceStrategy>
    kAndroidCustomFrameDeadlineSequenceStrategy{
        &kUseAndroidCustomFrameDeadlines, "sequence_strategy",
        FrameDeadlineDeciderSequenceStrategy::kOsPreferredDeltaLocking,
        &kFrameDeadlineDeciderSequenceStrategyOptions};

const base::FeatureParam<int> kAndroidCustomFrameDeadlinePresentationOffset{
    &kUseAndroidCustomFrameDeadlines, "presentation_offset", 0};
const base::FeatureParam<base::TimeDelta>
    kAndroidCustomFrameDeadlineMaxNonInteractiveIdleDuration{
        &kUseAndroidCustomFrameDeadlines, "max_non_interactive_idle_duration",
        base::Milliseconds(50)};
const base::FeatureParam<base::TimeDelta>
    kAndroidCustomFrameDeadlineMaxInteractionIdleDuration{
        &kUseAndroidCustomFrameDeadlines, "max_interaction_idle_duration",
        base::Seconds(3)};
const base::FeatureParam<bool>
    kAndroidCustomFrameDeadlineEnableNavigationLowLatency{
        &kUseAndroidCustomFrameDeadlines, "enable_navigation_low_latency",
        false};
const base::FeatureParam<base::TimeDelta>
    kAndroidCustomFrameDeadlineNavigationPostLoadSettleDelay{
        &kUseAndroidCustomFrameDeadlines, "navigation_post_load_settle_delay",
        base::Seconds(1)};
#endif

// When enabled, SDR maximum luminance nits of then current display will be used
// as the HDR metadata NDWL nits for PQ content (if none was specified). This
// has the effect that its "opts-out" PQ content from being affected by the OS'
// SDR white level (effectively the OS' brightness setting). This behavior is
// preferred on Windows, to avoid flicker when entering/leaving overlays
// (https://crbug.com/40285630) but otherwise is undesirable behavior
// (https://crbug.com/40266959 and https://crbug.com/486121442).
#if BUILDFLAG(IS_WIN)
BASE_FEATURE(kUseDisplaySDRMaxLuminanceNits, base::FEATURE_ENABLED_BY_DEFAULT);
#else
BASE_FEATURE(kUseDisplaySDRMaxLuminanceNits, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(IS_OZONE)
// When a single full screen HDR10 video is the only HDR content on screen,
// skip tone mapping it in viz and instead pass its HDR metadata to the system
// compositor with the primary plane, so the system compositor can tone map it
// using the video's real metadata. Only used if the platform reports that the
// system compositor tone maps using client HDR metadata. Kill switch.
BASE_FEATURE(kHdrVideoMetadataPassthrough, base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// On mac, when the RenderWidgetHostViewMac is hidden, also hide the
// DelegatedFrameHost. Among other things, it unlocks the compositor frames,
// which can saves hundreds of MiB of memory with bfcache entries.
BASE_FEATURE(kHideDelegatedFrameHostMac, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, DelegatedFrameHost clears the hidden SurfaceLayer's primary
// SurfaceId on entering BFCache (without evicting the surface in Viz), so the
// parent ui::Compositor drops its SurfaceReference while the cached surface
// remains alive in Viz for instant restore or immediate GC upon eviction.
BASE_FEATURE(kClearSurfaceOnEnterBackForwardCache,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, ClientResourceProvider will attempt to unlock and delete
// TransferableResources that have been returned as a part of eviction.
//
// Enabled by default 03/2014, kept to run a holdback experiment.
BASE_FEATURE(kEvictionUnlocksResources, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, FrameRateDecider will toggle to half framerate if there's only
// one video on screen whose framerate is lower than the display vsync and in
// perfect cadence.
BASE_FEATURE(kSingleVideoFrameRateThrottling,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, FrameIntervalDecider will attempt to match mixed fixed-rate
// content intervals (e.g. video coexisting with stepped compositor animations)
// using a common integer multiple (LCM).
BASE_FEATURE(kMixedFixedIntervalMatcher, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the FrameEvictionManager scales its limit of max number of saved
// frames dynamically based on memory pressure.
BASE_FEATURE(kScalableFrameEviction, base::FEATURE_ENABLED_BY_DEFAULT);

// Remove gpu process reference if gpu context is loss, and gpu channel cannot
// be established due to said gpu process exiting.
BASE_FEATURE(kShutdownForFailedChannelCreation,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables IPCs to directly target Viz's compositor thread for non-root
// CompositorFrameSink messages without hopping through the IO thread first.
BASE_FEATURE(kVizDirectCompositorThreadIpcNonRoot,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables IPCs to directly target Viz's compositor thread for FrameSinkManager
// messages and, in turn, all interfaces associated with it e.g. root compositor
// frame sink, display private - skipping the IO thread hop.
BASE_FEATURE(kVizDirectCompositorThreadIpcFrameSinkManager,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Switches the message pump to base::MessagePumpType::IO on the Viz thread.
BASE_FEATURE(kVizWithIoMessagePump, base::FEATURE_DISABLED_BY_DEFAULT);

// Null Hypothesis test for viz. This will be used in an meta experiment to
// judge finch variation.
BASE_FEATURE(kVizNullHypothesis, base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_CHROMEOS)
// Allows the display to seamlessly adjust the refresh rate in order to match
// content preferences. ChromeOS only.
BASE_FEATURE(kCrosContentAdjustedRefreshRate,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_CHROMEOS)

// Do not create GLContext on DrDC thread (and Android WebView render thread) if
// GL is not used by viz (eg when vulkan is used).
BASE_FEATURE(kSkipDisabledGLContextOnDrDC, base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch. Do not create an unused GLContext on DrDC thread (and Android
// WebView render thread) when ANGLE uses Vulkan, even if
// kSkipDisabledGLContextOnDrDC is disabled. Remove once
// kSkipDisabledGLContextOnDrDC has shipped to stable.
// https://crbug.com/577276072
BASE_FEATURE(kSkipDisabledGLContextForANGLEVulkan,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kNoUndrawnFrameThrottleWhileEmbedderWaits,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for constraining render pass texture sampling to logical content
// bounds. Remove after the behavior is stable.
BASE_FEATURE(kRenderPassBackingLogicalBounds, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, bypasses deadlocks caused by outdated activation dependency
// tokens when parent frame submission lags behind child surface execution.
BASE_FEATURE(kBypassOutdatedSurfaceActivation,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, a non-mergeable surface's root render pass backing is resized
// to match the scale at which the frame's content was rasterized. This avoids
// downsampling and then upsampling the content, keeping text sharp
// (crbug.com/513611535).
BASE_FEATURE(kRenderNonMergedSurfaceAtBackingScale,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for https://crbug.com/569098933. When enabled, SoftwareRenderer
// reads an unscaled copy into a client provided SharedImage directly, instead
// of into an intermediate bitmap that is then drawn into the SharedImage.
BASE_FEATURE(kSoftwareReadbackIntoBlitDestination,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, OverlayProcessorUsingStrategy marks the primary plane as
// kSoftwareProtected whenever a visible software-protected video quad (such as
// Widevine L3) falls back to GPU compositing. Disabled by default so fallback
// does not black out the entire webpage viewport during screen capture.
BASE_FEATURE(kSoftwareProtectedPrimaryPlaneFallback,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch for https://crbug.com/569098933. When enabled, SoftwareRenderer
// draws the first quad in a freshly cleared transparent render pass with
// kSrcOver whenever the quad's blend mode evaluates to the source color onto a
// transparent destination, allowing Skia to use its fast legacy blitters.
BASE_FEATURE(kUseSrcOverForFirstQuadInTransparentPass,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for https://crbug.com/467315115. When enabled, FrameSinkThrottler
// snaps explicit throttle intervals to the nearest whole multiple of the VSync
// interval so reported intervals match actual delivery.
BASE_FEATURE(kSnapThrottledBeginFrameInterval,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for https://crbug.com/477624461. When enabled, an explicit
// throttle interval overrides simple video cadence when it is longer and a
// whole multiple of the cadence interval.
BASE_FEATURE(kExplicitThrottleOverridesSimpleCadence,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_WIN)
// Use BufferQueue for the primary plane instead of a DXGI swap chain or DComp
// surface.
BASE_FEATURE(kBufferQueue, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

int DrawQuadSplitLimit() {
  constexpr int kDefaultDrawQuadSplitLimit = 5;
  constexpr int kMinDrawQuadSplitLimit = 1;
  constexpr int kMaxDrawQuadSplitLimit = 15;

  const int split_limit = base::GetFieldTrialParamByFeatureAsInt(
      kDrawQuadSplitLimit, kDrawQuadSplit, kDefaultDrawQuadSplitLimit);
  return std::clamp(split_limit, kMinDrawQuadSplitLimit,
                    kMaxDrawQuadSplitLimit);
}

bool IsDelegatedCompositingEnabled() {
  return base::FeatureList::IsEnabled(kDelegatedCompositing);
}

bool ShouldEnableGpuMemoryBufferCompositorResources(bool is_for_ui) {
  const base::CommandLine& command_line =
      *base::CommandLine::ForCurrentProcess();
  if (command_line.HasSwitch(
          switches::kEnableGpuMemoryBufferCompositorResources)) {
    return true;
  }
  if (command_line.HasSwitch(
          switches::kDisableGpuMemoryBufferCompositorResources)) {
    return false;
  }

#if BUILDFLAG(IS_APPLE)
  return true;
#elif BUILDFLAG(IS_WIN)
  return IsDelegatedCompositingEnabled() &&
         (is_for_ui || kDelegatedCompositingModeParam.Get() ==
                           DelegatedCompositingMode::kFull);
#else
  return false;
#endif
}

bool IsVizDirectCompositorThreadIpcNonRootEnabled() {
  return base::FeatureList::IsEnabled(kVizDirectCompositorThreadIpcNonRoot);
}

bool IsVizDirectCompositorThreadIpcFrameSinkManagerEnabled() {
  return base::FeatureList::IsEnabled(
      kVizDirectCompositorThreadIpcFrameSinkManager);
}

bool IsVizWithIoMessagePumpEnabled() {
  return base::FeatureList::IsEnabled(kVizWithIoMessagePump);
}

bool IsUsingVizFrameSubmissionForWebView() {
  return base::FeatureList::IsEnabled(kVizFrameSubmissionForWebView);
}

bool IsMixedFixedIntervalMatcherEnabled() {
  return base::FeatureList::IsEnabled(kMixedFixedIntervalMatcher);
}

bool ShouldWebRtcLogCapturePipeline() {
  return base::FeatureList::IsEnabled(kWebRtcLogCapturePipeline);
}

int MaxOverlaysConsidered() {
  if (!base::FeatureList::IsEnabled(kUseMultipleOverlays)) {
    return 1;
  }

  return base::GetFieldTrialParamByFeatureAsInt(kUseMultipleOverlays,
                                                kMaxOverlaysParam, 8);
}

bool ShouldOnBeginFrameThrottleVideo() {
  return base::FeatureList::IsEnabled(features::kOnBeginFrameThrottleVideo);
}

bool ShouldAckOnSurfaceActivationWhenInteractive() {
  return base::FeatureList::IsEnabled(
      features::kAckOnSurfaceActivationWhenInteractive);
}

std::optional<uint64_t>
NumCooldownFramesForAckOnSurfaceActivationDuringInteraction() {
  if (!ShouldAckOnSurfaceActivationWhenInteractive()) {
    return std::nullopt;
  }
  CHECK_GE(kNumCooldownFramesForAckOnSurfaceActivationDuringInteraction.Get(),
           0)
      << "The number of cooldown frames must be non-negative";
  return static_cast<uint64_t>(
      kNumCooldownFramesForAckOnSurfaceActivationDuringInteraction.Get());
}

#if BUILDFLAG(IS_CHROMEOS)
bool IsCrosContentAdjustedRefreshRateEnabled() {
  return base::FeatureList::IsEnabled(kCrosContentAdjustedRefreshRate);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN)
bool ShouldRemoveRedirectionBitmap() {
  // Limit to Win11 because there are a high number of D3D9 users on Win10;
  // which requires the redirection bitmap. 22H2 is specified because it is the
  // lowest version supporting DWM system backdrop.
  if (base::win::GetVersion() < base::win::Version::WIN11_22H2) {
    return false;
  }

  const auto* command_line = base::CommandLine::ForCurrentProcess();

  // If direct composition is disabled say for testing, we will use an ANGLE
  // EGLSurface which uses a BitBlt swap chain that needs a redirection surface.
  if (command_line->HasSwitch(switches::kDisableDirectComposition)) {
    return false;
  }

  // When using swiftshader for testing, we will also use an ANGLE EGLSurface.
  if (command_line->HasSwitch(switches::kOverrideUseSoftwareGLForTests)) {
    return false;
  }

  // Some users set ANGLE backend to OpenGL via chrome://flags and in
  // that case too we would also use an ANGLE EGLSurface.
  const std::string angle_backend =
      command_line->GetSwitchValueASCII(switches::kUseANGLE);
  if (angle_backend == gl::kANGLEImplementationOpenGLName) {
    return false;
  }

  return base::FeatureList::IsEnabled(kRemoveRedirectionBitmap);
}
#endif

#if BUILDFLAG(IS_ANDROID)
bool ShouldUseAdpfForSoc(std::string_view soc_allowlist,
                         std::string_view soc) {
  std::vector<std::string_view> allowlist = base::SplitStringPiece(
      soc_allowlist, "|", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  return std::ranges::contains(allowlist, soc);
}
#endif  // BUILDFLAG(IS_ANDROID)

bool ShouldDiscardVizBufferQueueOnVisibilityChange() {
  return kAllowVizBufferQueueDiscardOnVisibilityChange &&
         base::FeatureList::IsEnabled(kVizBufferQueueDiscardOnVisibilityChange);
}

// When enabled, deadlines are tracked per activation dependency of a
// CompositorFrame independently. Each dependent surface uses its own specified
// deadline policy (e.g., from cc::DeadlinePolicy), allowing the frame to
// activate once all its dependencies have individually resolved or expired,
// without being bounded by the frame's overall global deadline.
BASE_FEATURE(kPerDependencyDeadlines, base::FEATURE_DISABLED_BY_DEFAULT);

bool UsePerDependencyDeadlines() {
  return base::FeatureList::IsEnabled(kPerDependencyDeadlines);
}

}  // namespace features

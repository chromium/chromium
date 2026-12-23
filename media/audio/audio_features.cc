// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/audio/audio_features.h"

#include "base/feature_list.h"
#include "build/build_config.h"
#include "media/base/media_switches.h"
#include "media/media_buildflags.h"

namespace features {

#if BUILDFLAG(IS_ANDROID)
// Enables loading and using AAudio instead of OpenSLES on compatible devices,
// for audio output streams. This feature is disabled on ATV HDMI dongle devices
// as OpenSLES provides more accurate output latency on those devices.
//
// TODO(crbug.com/401365323): Remove this feature in the future.
BASE_FEATURE(kUseAAudioDriver, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables loading and using AAudio instead of OpenSLES on compatible devices,
// for audio input streams. Kept for now because this feature is still used
// downstream in Cobalt (https://github.com/youtube/cobalt/pull/9866), though
// OpenSLES is deprecated and this should eventually be removed.
BASE_FEATURE(kUseAAudioInput, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables selection of audio devices for each individual AAudio stream instead
// of using communication streams and managing the system-wide communication
// route. This is not fully reliable on all Android devices.
//
// Requires `UseAAudioDriver` and `UseAAudioInput`, otherwise it will have no
// effect.
BASE_FEATURE(kAAudioPerStreamDeviceSelection, base::FEATURE_ENABLED_BY_DEFAULT);

// On desktop Android, retries a failed AAudio input start once with a fresh
// stream for the same device.
BASE_FEATURE(kAAudioInputRetryOnStartFailure, base::FEATURE_ENABLED_BY_DEFAULT);

// Use buffer size from AudioManager.PROPERTY_OUTPUT_FRAMES_PER_BUFFER for
// optimal output frame size.
BASE_FEATURE(kAlwaysUseAudioManagerOutputFramesPerBuffer,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Use stereo channel layout for input stream parameters.
// TODO(crbug.com/440210010): Remove when the experiment is done.
BASE_FEATURE(kAudioStereoInputStreamParameters,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables support for variable sized callbacks in AAudio.
BASE_FEATURE(kAAudioVariableSizedCallbacks, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// Kill switch for the crbug.com/572682743 fix. When enabled (default),
// AudioThreadHangMonitor keeps checking after a check that runs late, e.g.
// after a system suspend, and keeps at most one ping in flight. When disabled,
// it behaves as before: every check that isn't late pings the audio thread, and
// a late check doesn't update the last check time, so hang detection stops.
// TODO(crbug.com/572682743): Remove when the fix has rolled out and we have
// verified that it works as expected.
BASE_FEATURE(kAudioThreadHangMonitorRearmAfterLateCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

// This feature flag controls whether the WebAudio destination resampler is
// bypassed. When enabled, if the WebAudio context's sample rate differs from
// the hardware's sample rate, the resampling step that normally occurs within
// the WebAudio destination node is skipped. This allows the AudioService to
// handle any necessary resampling, potentially reducing latency and overhead.
BASE_FEATURE(kWebAudioRemoveAudioDestinationResampler,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_MAC)
// If this feature is enabled, the audio process is restarted if the
// AudioDeviceCreateIOProcID call times out. This is used to recover from
// permission dialogs that are not responded to.
BASE_FEATURE(kMacCatapRestartAudioProcessOnTimeout,
             base::FEATURE_DISABLED_BY_DEFAULT);

#endif

#if BUILDFLAG(IS_WIN)
// Kill switch for https://crbug.com/598678876. When enabled (default), Windows
// endpoint loopback opens in the render endpoint's shared-mode mix format and
// converts via AudioConverter when needed, instead of relying on
// IAudioClient::IsFormatSupported() (which evaluates playback rather than
// loopback capture).
// TODO(https://crbug.com/598678876): Remove once the fix has rolled out.
BASE_FEATURE(kWasapiEndpointLoopbackUseMixFormat,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

}  // namespace features

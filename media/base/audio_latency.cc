// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/audio_latency.h"

#include <stdint.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <numeric>

#include "base/check_op.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "media/media_buildflags.h"

#if BUILDFLAG(IS_FUCHSIA)
#include "base/fuchsia/scheduler.h"
#endif

namespace media {

bool AudioLatency::IsResamplingPassthroughSupported(Type type) {
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_FUCHSIA)
  return true;
#elif BUILDFLAG(IS_ANDROID)
  // Per the Android audio team, we shouldn't waste cycles on resampling when
  // using the power-saving playback mode. Other latency modes require matching
  // the native output sample rate so AudioFlinger can use the low-latency fast
  // path.
  return type == Type::kPlayback;
#else
  return false;
#endif
}

int AudioLatency::GetHighLatencyBufferSize(int sample_rate,
                                           int preferred_buffer_size) {
#if BUILDFLAG(USE_CRAS)
  // Use 80ms rounded to a power of 2.
  const double eighty_ms_size = 8.0 * sample_rate / 100;
  const int high_latency_buffer_size =
      std::bit_ceil(static_cast<uint32_t>(std::round(eighty_ms_size)));
#elif BUILDFLAG(IS_FUCHSIA)
  // Use 80ms buffers. Doesn't need to be aligned to power of 2, but it should
  // be a multiple of the scheduling period used for audio threads.
  constexpr base::TimeDelta period = base::Milliseconds(80);
  static_assert(static_cast<int>(period / base::kAudioSchedulingPeriod) ==
                period / base::kAudioSchedulingPeriod);
  const int high_latency_buffer_size = period.InMilliseconds() * sample_rate /
                                       base::Time::kMillisecondsPerSecond;
#elif BUILDFLAG(IS_WIN)
  const double twenty_ms_size = 2.0 * sample_rate / 100;
  preferred_buffer_size = std::max(preferred_buffer_size, 1);

  // Windows doesn't use power of two buffer sizes, so we should always round up
  // to the nearest multiple of the output buffer size.
  const int high_latency_buffer_size =
      std::ceil(twenty_ms_size / preferred_buffer_size) * preferred_buffer_size;
#else
  // On other platforms use the nearest higher power of two buffer size.  For a
  // given sample rate, this works out to:
  //
  //     <= 3200   : 64
  //     <= 6400   : 128
  //     <= 12800  : 256
  //     <= 25600  : 512
  //     <= 51200  : 1024
  //     <= 102400 : 2048
  //     <= 204800 : 4096
  //
  // On Linux, the minimum hardware buffer size is 512, so the lower calculated
  // values are unused.  OSX may have a value as low as 128.
  const double twenty_ms_size = 2.0 * sample_rate / 100;
  const int high_latency_buffer_size =
      std::bit_ceil(static_cast<uint32_t>(std::round(twenty_ms_size)));
#endif

  return std::max(preferred_buffer_size, high_latency_buffer_size);
}

int AudioLatency::GetRtcBufferSize(int sample_rate, int hardware_buffer_size) {
  // WebRTC processes audio in 10 ms frames of `floor(sample_rate / 100)`
  // samples (see `webrtc::AudioProcessing::GetFrameSize()`), and consumers such
  // as `WebRtcAudioRenderer` compute their source buffer size the same way. Use
  // integer division rather than `AudioTimestampHelper::TimeToFrames()` so the
  // result matches that convention for sample rates not divisible by 100
  // (e.g. 22050 Hz -> 220, not 221); a mismatch would require an extra FIFO.
  const int default_buffer_size = sample_rate / 100;

#if BUILDFLAG(IS_ANDROID)
  if (hardware_buffer_size <= 0) {
    return default_buffer_size;
  }
  // TODO(crbug.com/449042042): These settings are very old, need to be
  // revisited.
  return std::max(hardware_buffer_size, 2 * default_buffer_size);
#elif BUILDFLAG(IS_WIN)
  // On Windows, strive to open using the native hardware buffer size to achieve
  // best performance and to ensure that no FIFO is needed on the browser side
  // to match the client request. Fall back to 10ms if no hardware buffer size
  // is specified.
  if (hardware_buffer_size <= 0) {
    return default_buffer_size;
  }
  return hardware_buffer_size;
#else
  // On other platforms, the low-level IO implementations on the browser side
  // support any buffer size requested by clients. Use the native peer
  // connection buffer size (10ms) to achieve best performance.
  return default_buffer_size;
#endif
}

int AudioLatency::GetInteractiveBufferSize(int hardware_buffer_size) {
  CHECK_GT(hardware_buffer_size, 0);

#if BUILDFLAG(IS_ANDROID)
  // WebAudio renderer's quantum size (frames per callback) that is used for
  // calculating the "interactive" buffer size.
  // TODO(crbug.com/40637820): This number needs to be passed down from Blink
  // when user-selectable render quantum size is implemented.
  static constexpr int kWebAudioRenderQuantumSize = 128;

  if (hardware_buffer_size >= kWebAudioRenderQuantumSize) {
    return hardware_buffer_size;
  }

  // HW buffer size is smaller than the Web Audio's render quantum size, so
  // compute LCM to avoid glitches and regulate the workload per callback.
  // (e.g. 96 vs 128 -> 384) Also cap the buffer size to 4 render quanta
  // (512 frames ~= 10ms at 48K) if LCM goes beyond interactive latency range.
  return std::min(std::lcm(hardware_buffer_size, kWebAudioRenderQuantumSize),
                  kWebAudioRenderQuantumSize * 4);
#else
  return hardware_buffer_size;
#endif  // BUILDFLAG(IS_ANDROID)
}

int AudioLatency::GetExactBufferSize(base::TimeDelta duration,
                                     int sample_rate,
                                     int hardware_buffer_size,
                                     int min_hardware_buffer_size,
                                     int max_hardware_buffer_size,
                                     int max_allowed_buffer_size) {
  DCHECK_NE(0, hardware_buffer_size);
  DCHECK_NE(0, max_allowed_buffer_size);
  DCHECK_GE(hardware_buffer_size, min_hardware_buffer_size);
  DCHECK_GE(max_hardware_buffer_size, min_hardware_buffer_size);
  DCHECK(max_hardware_buffer_size == 0 ||
         hardware_buffer_size <= max_hardware_buffer_size);
  DCHECK_LE(hardware_buffer_size, max_allowed_buffer_size);

  int requested_buffer_size = std::round(duration.InSecondsF() * sample_rate);

  if (min_hardware_buffer_size &&
      requested_buffer_size <= min_hardware_buffer_size) {
    return min_hardware_buffer_size;
  }

  if (requested_buffer_size <= hardware_buffer_size)
    return hardware_buffer_size;

#if BUILDFLAG(IS_WIN)
  // On Windows we allow either exactly the minimum buffer size (using
  // IAudioClient3) or multiples of the default buffer size using the previous
  // IAudioClient API.
  const int multiplier = hardware_buffer_size;
#else
  const int multiplier = min_hardware_buffer_size > 0 ? min_hardware_buffer_size
                                                      : hardware_buffer_size;
#endif

  int buffer_size =
      std::ceil(requested_buffer_size / static_cast<double>(multiplier)) *
      multiplier;

  // If the user is requesting a buffer size >= max_hardware_buffer_size then we
  // want the hardware to run at this max and then only return sizes that are
  // multiples of this here so that we don't end up with Web Audio running with
  // a period that's misaligned with the hardware one.
  if (max_hardware_buffer_size && buffer_size >= max_hardware_buffer_size) {
    buffer_size = std::ceil(requested_buffer_size /
                            static_cast<double>(max_hardware_buffer_size)) *
                  max_hardware_buffer_size;
  }

  const int platform_max_buffer_size =
      (max_hardware_buffer_size &&
       max_hardware_buffer_size <= max_allowed_buffer_size)
          ? (max_allowed_buffer_size / max_hardware_buffer_size) *
                max_hardware_buffer_size
          : (max_allowed_buffer_size / multiplier) * multiplier;

  return std::min(buffer_size, platform_max_buffer_size);
}

// Used for UMA histogram names, do not change the lookup.
const char* AudioLatency::ToString(Type type) {
  switch (type) {
    case Type::kExactMS:
      return "LatencyExactMs";
    case Type::kInteractive:
      return "LatencyInteractive";
    case Type::kRtc:
      return "LatencyRtc";
    case Type::kPlayback:
      return "LatencyPlayback";
    case Type::kUnknown:
      return "LatencyUnknown";
  }
  NOTREACHED();
}

}  // namespace media

// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/webaudio/audio_buffer_source_handler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "media/base/limits.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_audio_buffer_source_options.h"
#include "third_party/blink/renderer/modules/webaudio/audio_graph_tracer.h"
#include "third_party/blink/renderer/modules/webaudio/audio_node_output.h"
#include "third_party/blink/renderer/modules/webaudio/base_audio_context.h"
#include "third_party/blink/renderer/platform/audio/audio_utilities.h"
#include "third_party/blink/renderer/platform/bindings/exception_messages.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/trace_event.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/wtf/math_extras.h"
#include "third_party/fdlibm/ieee754.h"

namespace blink {

namespace {

constexpr double kDefaultGrainDuration = 0.020;  // 20ms

// Arbitrary upper limit on playback rate.
// Higher than expected rates can be useful when playing back oversampled
// buffers to minimize linear interpolation aliasing.
constexpr double kMaxRate = 1024.0;

// Default to mono. A call to setBuffer() will set the number of output
// channels to that of the buffer.
constexpr unsigned kDefaultNumberOfOutputChannels = 1;

// Use std::fill_n on the raw pointer rather than std::ranges::fill on
// base::span because libc++'s std::ranges::fill does not unwrap
// CheckedContiguousIterator to a raw pointer for memset lowering.
void ZeroSpan(base::span<float> span) {
  std::fill_n(span.data(), span.size(), 0.0f);
}

// Convert the time to a floating-point sample frame at the given sample rate,
// snapping to the nearest integer frame if within machine tolerance to
// eliminate IEEE-754 roundoff from integer divisions (e.g. Fs * (k / Fs) != k).
double TimeToFloatingSampleFrame(double time, double sample_rate) {
  DCHECK_GE(time, 0.0);
  DCHECK_GT(sample_rate, 0.0);

  const double frame = time * sample_rate;
  const double round_frame = std::round(frame);
  // Floating-point time values in JavaScript are commonly derived through
  // chained arithmetic operations such as dividing integer frame counts by
  // the audio sample rate and adding segment offsets (for example, computing
  // a loop boundary or grain offset as time = frame_offset / sample_rate +
  // slice_duration).
  //
  // In IEEE 754 double-precision floating-point arithmetic (used by JavaScript
  // Numbers and Web Audio time parameters), each fundamental arithmetic
  // operation (+, -, *, /) can introduce a rounding error of up to 0.5 unit
  // in the last place (ULP) relative to the exact mathematical result.
  //
  // For a typical sequence of four chained operations:
  //   1. Division of start frame index by sample rate: start_time = N1 / Fs
  //   2. Division of duration frame count by sample rate: duration = N2 / Fs
  //   3. Addition of time values: end_time = start_time + duration
  //   4. Multiplication by sample rate in Blink: frame = end_time * Fs
  //
  // Each operation incurs a relative error bounded by the machine unit
  // roundoff u = 0.5 * std::numeric_limits<double>::epsilon(). Propagating
  // these errors across all four stages yields a total roundoff error bounded
  // by:
  //   |frame - round_frame| <= 4 * ULP(round_frame)
  //
  // Here, one Unit in the Last Place (ULP) for a floating-point value N is the
  // distance between N and the next representable floating-point number, which
  // is given by:
  //   ULP(N) = std::numeric_limits<double>::epsilon() * std::max(N, 1.0)
  //
  // Therefore, a tolerance of 4 ULPs is mathematically sufficient to eliminate
  // all accumulated roundoff error from standard four-operation chained
  // calculations.
  //
  // We choose a threshold of 10 ULPs (10.0 * epsilon * round_frame) to provide
  // safe headroom for deeper or more complex JavaScript arithmetic expressions
  // (such as tempo synchronization or multi-segment timeline splices), while
  // still remaining orders of magnitude below any intentional sub-sample
  // fractional offset. For example, for a 1-hour audio buffer at 48 kHz
  // (where round_frame ~ 1.7e8), 10 ULPs is approximately 3.8e-10 frames,
  // whereas intentional sub-sample musical loop points or interpolation
  // boundaries are on the order of 1e-4 frames or larger.
  const double tolerance = std::max(round_frame, 1.0) *
                           (10.0 * std::numeric_limits<double>::epsilon());
  if (std::abs(frame - round_frame) <= tolerance) {
    return round_frame;
  }
  return frame;
}

}  // namespace

AudioBufferSourceHandler::AudioBufferSourceHandler(
    AudioNode& node,
    float sample_rate,
    AudioParamHandler& playback_rate,
    AudioParamHandler& detune)
    : AudioScheduledSourceHandler(NodeType::kNodeTypeAudioBufferSource,
                                  node,
                                  sample_rate),
      playback_rate_(&playback_rate),
      detune_(&detune),
      grain_duration_(kDefaultGrainDuration) {
  AddOutput(kDefaultNumberOfOutputChannels);

  Initialize();
}

scoped_refptr<AudioBufferSourceHandler> AudioBufferSourceHandler::Create(
    AudioNode& node,
    float sample_rate,
    AudioParamHandler& playback_rate,
    AudioParamHandler& detune) {
  return base::AdoptRef(
      new AudioBufferSourceHandler(node, sample_rate, playback_rate, detune));
}

AudioBufferSourceHandler::~AudioBufferSourceHandler() {
  Uninitialize();
}

void AudioBufferSourceHandler::Process(uint32_t frames_to_process) {
  TRACE_EVENT0(TRACE_DISABLED_BY_DEFAULT("webaudio.audionode"),
               "AudioBufferSourceHandler::Process");

  AudioBus* output_bus = Output(0).Bus();
  CHECK(output_bus);

  if (!IsInitialized()) {
    output_bus->Zero();
    return;
  }

  // The audio thread can't block on this lock, so we call TryLock() instead.
  base::AutoTryLock try_locker(process_lock_);
  if (try_locker.is_acquired()) {
    if (!Buffer()) {
      output_bus->Zero();
      if (GetPlaybackState() != UNSCHEDULED_STATE) {
        Finish();
      }
      return;
    }

    // After calling setBuffer() with a buffer having a different number of
    // channels, there can in rare cases be a slight delay before the output bus
    // is updated to the new number of channels because of use of TryLocks() in
    // the context's updating system.  In this case, if the the buffer has just
    // been changed and we're not quite ready yet, then just output silence.
    if (NumberOfChannels() != shared_buffer_->numberOfChannels()) {
      output_bus->Zero();
      return;
    }

    uint32_t quantum_frame_offset = 0;
    uint32_t buffer_frames_to_process = 0;
    double start_time_offset = 0.0;

    std::tie(quantum_frame_offset, buffer_frames_to_process,
             start_time_offset) =
        UpdateSchedulingInfo(frames_to_process, output_bus);

    if (!buffer_frames_to_process) {
      output_bus->Zero();
      return;
    }

    // Render by reading directly from the buffer.
    if (!RenderFromBuffer(*output_bus, quantum_frame_offset,
                          buffer_frames_to_process, start_time_offset)) {
      output_bus->Zero();
      return;
    }

    output_bus->ClearSilentFlag();
  } else {
    // Too bad - the TryLock() failed.  We must be in the middle of changing
    // buffers and were already outputting silence anyway.
    output_bus->Zero();
  }
}

void AudioBufferSourceHandler::RenderSilenceAndFinish(
    AudioBus& bus,
    size_t index,
    size_t frames_to_process) {
  if (frames_to_process > 0) {
    for (unsigned i = 0; i < bus.NumberOfChannels(); ++i) {
      ZeroSpan(bus.Channel(i)->MutableSpan().subspan(index, frames_to_process));
    }
  }
  Finish();
}

AudioBufferSourceHandler::ProcessResult
AudioBufferSourceHandler::ProcessFastPath(AudioBus& bus,
                                          double virtual_delta_frames,
                                          double virtual_end_frame,
                                          uint32_t buffer_length,
                                          size_t frames_to_process,
                                          unsigned write_index,
                                          double virtual_read_index) {
  unsigned read_index = static_cast<unsigned>(virtual_read_index);
  const unsigned delta_frames = static_cast<unsigned>(virtual_delta_frames);
  const unsigned end_frame = static_cast<unsigned>(virtual_end_frame);

  while (frames_to_process > 0) {
    const size_t frames_to_end =
        read_index < end_frame ? end_frame - read_index : 0;
    const size_t frames_this_time = std::min(frames_to_end, frames_to_process);

    DCHECK_LE(write_index + frames_this_time, bus.length());
    DCHECK_LE(read_index + frames_this_time, buffer_length);

    for (unsigned i = 0; i < bus.NumberOfChannels(); ++i) {
      base::span<float> dest =
          bus.Channel(i)->MutableSpan().subspan(write_index, frames_this_time);

      // Not `auto`: it would deduce and copy a `base::raw_span`, which is
      // not free under BackupRefPtr.
      const base::span<const float> source = source_channels_[i];
      if (!source.empty()) {
        dest.copy_from(source.subspan(read_index, frames_this_time));
      } else {
        ZeroSpan(dest);
      }
    }

    write_index += frames_this_time;
    read_index += frames_this_time;
    frames_to_process -= frames_this_time;

    // It can happen that `frames_this_time` is 0. DCHECK that we will
    // actually exit the loop in this case.  `frames_this_time` is 0 only if
    // `read_index` >= `end_frame`.
    DCHECK(frames_this_time ? true : read_index >= end_frame);

    // Wrap-around.
    double temp_read_index = read_index;

    if (delta_frames <= 0) {
      RenderSilenceAndFinish(bus, write_index, frames_to_process);
      break;
    }

    if (temp_read_index >= end_frame) {
      if (!is_looping_) {
        // We're not looping and we've reached the end of the sample data.
        // Generate silence for any remaining samples and stop playing.
        RenderSilenceAndFinish(bus, write_index, frames_to_process);
        read_index = std::min(read_index, buffer_length);
        break;
      }

      // Used to retain the sub-sample fractional frame position across loop
      // bounds.
      const double overflow = temp_read_index - end_frame;
      temp_read_index =
          end_frame - delta_frames + std::fmod(overflow, delta_frames);
    }

    read_index = static_cast<unsigned>(temp_read_index);
  }
  virtual_read_index = read_index;

  return ProcessResult{write_index, virtual_read_index};
}

AudioBufferSourceHandler::ProcessResult
AudioBufferSourceHandler::ProcessInterpolatedPath(AudioBus& bus,
                                                  double virtual_start_frame,
                                                  double virtual_delta_frames,
                                                  double virtual_end_frame,
                                                  uint32_t buffer_length,
                                                  double computed_playback_rate,
                                                  size_t frames_to_process,
                                                  unsigned write_index,
                                                  double virtual_read_index) {
  DCHECK_GT(buffer_length, 0u);

  if (frames_to_process == 0) {
    return ProcessResult{write_index, virtual_read_index};
  }

  // Hoist destination and source channel spans out of the per-frame loop
  // below: they are loop-invariant, and caching `number_of_channels` and
  // destination spans avoids per-sample bounds checks, `silent_` clears, and
  // `bus.channels_` reloads across float stores under `-fno-strict-aliasing`.
  const unsigned number_of_channels = bus.NumberOfChannels();
  std::array<base::span<float>, media::limits::kMaxChannels> destinations;
  CHECK_LE(number_of_channels, destinations.size());
  for (unsigned channel = 0; channel < number_of_channels; ++channel) {
    destinations[channel] = bus.Channel(channel)->MutableSpan();
  }

  const base::span<const base::raw_span<const float>> sources =
      source_channels_.as_span();
  CHECK_LE(number_of_channels, sources.size());

  for (size_t i = 0; i < frames_to_process; ++i) {
    const size_t frames_remaining = frames_to_process - i - 1;
    const unsigned read_index = static_cast<unsigned>(virtual_read_index);
    const double interpolation_factor = virtual_read_index - read_index;

    // For linear interpolation we need the next sample-frame too.
    unsigned read_index2 = read_index + 1;

    // If we are crossing the loop end boundary, the next sample for
    // interpolation wraps around to the start of the loop. Note: We strictly
    // require `read_index < virtual_end_frame` because negative playback rates
    // can start in the tail past the loop end.
    if (is_looping_ && read_index < virtual_end_frame &&
        read_index2 >= virtual_end_frame) {
      // If we hit the end of the loop, the next sample for interpolation is
      // the start of the loop. We calculate this instead of directly setting to
      // virtual_start_frame to preserve fractional loop bounds, and defensively
      // clamp to protect against floating point rounding issues.
      double wrapped_index = 0.0;
      if (virtual_delta_frames >= 1.0) {
        wrapped_index = virtual_read_index + 1.0 - virtual_delta_frames;
      } else if (virtual_delta_frames > 0) {
        wrapped_index =
            virtual_start_frame +
            std::fmod(virtual_read_index + 1.0 - virtual_start_frame,
                      virtual_delta_frames);
      } else {
        wrapped_index = virtual_start_frame;
      }
      read_index2 =
          wrapped_index >= 0 ? static_cast<unsigned>(wrapped_index) : 0;
    } else if (read_index2 >= buffer_length) {
      read_index2 = read_index;
    }

    // Linear interpolation.
    for (unsigned channel = 0; channel < number_of_channels; ++channel) {
      base::span<float> destination = destinations[channel];
      // Not `auto`: it would deduce and copy a `base::raw_span`, which is
      // not free under BackupRefPtr.
      const base::span<const float> source = sources[channel];

      // The source channel may have been transferred already, so don't try
      // to read from it if it was. Just set the destination to 0.
      if (!source.empty()) {
        // Clamping against `source.size() - 1` allows the compiler to prove
        // all `source[...]` accesses below are in bounds and elide per-sample
        // bounds checks.
        const size_t max_index = source.size() - 1;
        const size_t index1 = std::min<size_t>(read_index, max_index);
        const size_t index2 = std::min<size_t>(read_index2, max_index);

        double sample = 0.0;
        if (index1 == index2 && index1 >= 1) {
          // We're at the end of the buffer, so just linearly extrapolate
          // from the last two samples.
          const double sample1 = source[index1 - 1];
          const double sample2 = source[index1];
          sample = sample2 + (sample2 - sample1) * interpolation_factor;
        } else {
          const double sample1 = source[index1];
          const double sample2 = source[index2];
          sample = (1.0 - interpolation_factor) * sample1 +
                   interpolation_factor * sample2;
        }
        destination[write_index] = ClampTo<float>(sample);
      } else {
        destination[write_index] = 0;
      }
    }
    ++write_index;

    virtual_read_index += computed_playback_rate;

    // Wrap-around, retaining sub-sample position since virtualReadIndex is
    // floating-point.
    if (virtual_delta_frames <= 0) {
      RenderSilenceAndFinish(bus, write_index, frames_remaining);
      break;
    }

    if (computed_playback_rate >= 0 &&
        virtual_read_index >= virtual_end_frame) {
      if (!is_looping_) {
        // We're not looping and we've reached the end of the sample data.
        // Generate silence for any remaining samples and stop playing.
        RenderSilenceAndFinish(bus, write_index, frames_remaining);
        virtual_read_index =
            std::min(virtual_read_index, static_cast<double>(buffer_length));
        break;
      }

      // Used to retain the sub-sample fractional frame position across loop
      // bounds.
      const double overflow = virtual_read_index - virtual_end_frame;
      virtual_read_index = virtual_end_frame - virtual_delta_frames +
                           std::fmod(overflow, virtual_delta_frames);
    } else if (computed_playback_rate < 0 &&
               virtual_read_index < virtual_start_frame) {
      if (!is_looping_) {
        // We're not looping and we've reached the end of the sample data.
        // Generate silence for any remaining samples and stop playing.
        RenderSilenceAndFinish(bus, write_index, frames_remaining);
        virtual_read_index = std::max(0.0, virtual_read_index);
        break;
      }

      // Used to retain the sub-sample fractional frame position across loop
      // bounds.
      const double overflow = virtual_start_frame - virtual_read_index;
      virtual_read_index = virtual_start_frame + virtual_delta_frames -
                           std::fmod(overflow, virtual_delta_frames);
    }
  }

  return ProcessResult{write_index, virtual_read_index};
}

bool AudioBufferSourceHandler::RenderFromBuffer(
    AudioBus& bus,
    unsigned destination_frame_offset,
    uint32_t number_of_frames,
    double start_time_offset) {
  DCHECK(Context()->IsAudioThread());

  // Basic sanity checking
  DCHECK(Buffer());

  DCHECK_GT(bus.NumberOfChannels(), 0u);
  DCHECK_EQ(NumberOfChannels(), bus.NumberOfChannels());

  // Sanity check destinationFrameOffset, numberOfFrames.
  size_t destination_length = bus.length();

  DCHECK_LE(destination_length, GetDeferredTaskHandler().RenderQuantumFrames());
  DCHECK_LE(number_of_frames, GetDeferredTaskHandler().RenderQuantumFrames());

  DCHECK_LE(destination_frame_offset, destination_length);
  DCHECK_LE(destination_frame_offset + number_of_frames, destination_length);

  // Potentially zero out initial frames leading up to the offset.
  if (destination_frame_offset) {
    for (unsigned i = 0; i < bus.NumberOfChannels(); ++i) {
      ZeroSpan(bus.Channel(i)->MutableSpan().first(destination_frame_offset));
    }
  }

  // Offset the pointers to the correct offset frame.
  unsigned write_index = destination_frame_offset;

  uint32_t buffer_length = shared_buffer_->length();

  const double virtual_start_frame = virtual_loop_start_frame_;
  const double virtual_end_frame = virtual_loop_end_frame_;
  const double virtual_delta_frames = virtual_end_frame - virtual_start_frame;

  // An empty buffer or playback range has nothing to render.
  if (!buffer_length || virtual_delta_frames <= 0) {
    Finish();
    return false;
  }

  double computed_playback_rate = ComputePlaybackRate();
  if (std::abs(computed_playback_rate) > virtual_delta_frames) {
    return false;
  }

  // Get local copy.
  double virtual_read_index = virtual_read_index_;
  size_t frames_to_process = number_of_frames;

  // Directional playhead setup
  if (computed_playback_rate >= 0) {
    // 1. Forward Loop Clamping
    if (is_looping_ && virtual_read_index >= virtual_end_frame) {
      virtual_read_index = virtual_start_frame;
      virtual_read_index =
          std::min(virtual_read_index, static_cast<double>(buffer_length - 1));
      virtual_read_index_ = virtual_read_index;
    }
    // 2. Forward Start Time Adjustment
    if (start_time_offset < 0 && computed_playback_rate != 0) {
      double skipped_frames =
          std::abs(start_time_offset * computed_playback_rate);
      virtual_read_index += skipped_frames;
      buffer_played_frames_ += skipped_frames;
    }
  } else {
    // 1. Reverse Loop Clamping
    if (is_looping_ && virtual_read_index < virtual_start_frame) {
      virtual_read_index = virtual_start_frame;
      virtual_read_index_ = virtual_read_index;
    }
    // 2. Reverse Start Time Adjustment
    if (start_time_offset < 0) {
      double skipped_frames =
          std::abs(start_time_offset * computed_playback_rate);
      virtual_read_index -= skipped_frames;
      buffer_played_frames_ += skipped_frames;
    }
    // 3. Reverse Out-Of-Bounds Playhead Catch-up
    // Pre-process silence if starting out-of-bounds backwards so we bypass the
    // legacy check.
    while (frames_to_process > 0 && virtual_read_index >= buffer_length) {
      for (unsigned channel = 0; channel < bus.NumberOfChannels(); ++channel) {
        bus.Channel(channel)->MutableSpan()[write_index] = 0.0f;
      }
      ++write_index;
      virtual_read_index += computed_playback_rate;
      frames_to_process--;
    }
  }

  bool is_stopping_this_quantum = false;

  if (is_duration_given_) {
    double buffer_sample_rate = shared_buffer_->sampleRate();
    double max_source_frames = grain_duration_ * buffer_sample_rate;
    double source_frames_left = max_source_frames - buffer_played_frames_;
    if (source_frames_left <= 0.0) {
      frames_to_process = 0;
      is_stopping_this_quantum = true;
    } else if (computed_playback_rate != 0.0) {
      double frames_until_limit =
          std::ceil(source_frames_left / std::abs(computed_playback_rate));
      if (frames_until_limit < frames_to_process) {
        frames_to_process = static_cast<size_t>(frames_until_limit);
        is_stopping_this_quantum = true;
      }
    }
  }

  if (!is_looping_ &&
      ((computed_playback_rate >= 0 && virtual_read_index >= buffer_length) ||
       (computed_playback_rate < 0 && virtual_read_index < 0))) {
    virtual_read_index =
        std::clamp(virtual_read_index, 0.0, static_cast<double>(buffer_length));
    frames_to_process = 0;
    is_stopping_this_quantum = true;
  }

  DCHECK_GE(virtual_read_index, 0);
  DCHECK_GE(virtual_delta_frames, 0);
  DCHECK_GE(virtual_end_frame, 0);

  // Optimize for the very common case of playing back with
  // computedPlaybackRate == 1.  We can avoid the linear interpolation.
  ProcessResult process_result;
  if (computed_playback_rate == 1 &&
      virtual_read_index == floor(virtual_read_index) &&
      virtual_delta_frames == floor(virtual_delta_frames) &&
      virtual_end_frame == floor(virtual_end_frame)) {
    is_using_fast_path_for_testing_ = true;
    process_result = ProcessFastPath(
        bus, virtual_delta_frames, virtual_end_frame, buffer_length,
        frames_to_process, write_index, virtual_read_index);
  } else {
    is_using_fast_path_for_testing_ = false;
    process_result = ProcessInterpolatedPath(
        bus, virtual_start_frame, virtual_delta_frames, virtual_end_frame,
        buffer_length, computed_playback_rate, frames_to_process, write_index,
        virtual_read_index);
  }
  write_index = process_result.write_index;
  virtual_read_index = process_result.virtual_read_index;

  // Update tracking exactly once per loop block to save per-sample arithmetic.
  if (computed_playback_rate != 0) {
    uint32_t frames_processed = write_index - destination_frame_offset;
    buffer_played_frames_ +=
        frames_processed * std::abs(computed_playback_rate);
  }

  if (is_stopping_this_quantum) {
    const size_t total_frames = destination_frame_offset + number_of_frames;
    const size_t remaining_frames =
        write_index < total_frames ? total_frames - write_index : 0;
    RenderSilenceAndFinish(bus, write_index, remaining_frames);
  }

  virtual_read_index_ = virtual_read_index;

  return true;
}

void AudioBufferSourceHandler::SetBuffer(AudioBuffer* buffer,
                                         ExceptionState& exception_state) {
  DCHECK(IsMainThread());

  if (buffer && buffer_has_been_set_) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "Cannot set buffer to non-null after it "
                                      "has been already been set to a non-null "
                                      "buffer");
    return;
  }

  // The context must be locked since changing the buffer can re-configure the
  // number of channels that are output.
  DeferredTaskHandler::GraphAutoLocker context_locker(
      Context()->GetDeferredTaskHandler());

  // This synchronizes with process().
  base::AutoLock process_locker(process_lock_);

  if (!buffer) {
    // Clear out the shared buffer.
    shared_buffer_.reset();
  } else {
    buffer_has_been_set_ = true;

    // Do any necesssary re-configuration to the buffer's number of channels.
    unsigned number_of_channels = buffer->numberOfChannels();

    // This should not be possible since AudioBuffers can't be created with too
    // many channels either.
    if (number_of_channels > BaseAudioContext::MaxNumberOfChannels()) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kNotSupportedError,
          ExceptionMessages::IndexOutsideRange(
              "number of input channels", number_of_channels, 1u,
              ExceptionMessages::kInclusiveBound,
              BaseAudioContext::MaxNumberOfChannels(),
              ExceptionMessages::kInclusiveBound));
      return;
    }

    shared_buffer_ = buffer->CreateSharedAudioBuffer();

    Output(0).SetNumberOfChannels(number_of_channels);

    source_channels_ = base::HeapArray<base::raw_span<const float>>::WithSize(
        number_of_channels);

    for (unsigned i = 0; i < number_of_channels; ++i) {
      const base::span<const float> channel = shared_buffer_->ChannelSpan(i);
      if (channel.empty()) {
        source_channels_[i] = {};
        continue;
      }

      DCHECK_EQ(channel.size(), shared_buffer_->length());
      source_channels_[i] = channel;
    }

    // If this is a grain (as set by a previous call to start()), validate the
    // grain parameters now since it wasn't validated when start was called
    // (because there was no buffer then).
    if (is_grain_) {
      ClampGrainParameters(shared_buffer_.get());
    }
  }

  UpdateEffectiveLoopPoints();

  virtual_read_index_ = 0;
  buffer_played_frames_ = 0;
}

unsigned AudioBufferSourceHandler::NumberOfChannels() const {
  return Output(0).NumberOfChannels();
}

void AudioBufferSourceHandler::ClampGrainParameters(
    const SharedAudioBuffer* buffer) {
  DCHECK(buffer);

  // We have a buffer so we can clip the offset and duration to lie within the
  // buffer.
  double buffer_duration = shared_buffer_->duration();

  grain_offset_ = ClampTo(grain_offset_, 0.0, buffer_duration);

  // If the duration was not explicitly given, use the buffer duration to set
  // the grain duration. Otherwise, we want to use the user-specified value, of
  // course.
  if (!is_duration_given_) {
    grain_duration_ = std::numeric_limits<double>::infinity();
  } else {
    // We want to use the user-specified value. The node will stop after
    // playing for grain_duration_ seconds.
    grain_duration_ =
        ClampTo(grain_duration_, 0.0, std::numeric_limits<double>::infinity());
  }

  // We call timeToSampleFrame here since at playbackRate == 1 we don't want to
  // go through linear interpolation at a sub-sample position since it will
  // degrade the quality. When aligned to the sample-frame the playback will be
  // identical to the PCM data stored in the buffer. Since playbackRate == 1 is
  // very common, it's worth considering quality.
  if (playback_rate_->Value() == 1.0 && detune_->Value() == 0.0) {
    virtual_read_index_ = audio_utilities::TimeToSampleFrame(
        grain_offset_, shared_buffer_->sampleRate());
  } else {
    // TimeToSampleFrame rounds to integers; raw multiplication preserves
    // sub-sample accuracy for fractional rates.
    virtual_read_index_ = grain_offset_ * shared_buffer_->sampleRate();
  }
}

void AudioBufferSourceHandler::UpdateEffectiveLoopPoints() {
  if (!Buffer()) {
    virtual_loop_start_frame_ = 0.0;
    virtual_loop_end_frame_ = 0.0;
    return;
  }

  const double buffer_duration = shared_buffer_->duration();
  const double buffer_sample_rate = shared_buffer_->sampleRate();
  const double buffer_length = static_cast<double>(shared_buffer_->length());

  // Default to whole buffer.
  virtual_loop_start_frame_ = 0.0;
  virtual_loop_end_frame_ = buffer_length;

  if (!is_looping_) {
    return;
  }

  // Clamp loopStart to [0, buffer_duration]
  const double start = std::clamp(loop_start_, 0.0, buffer_duration);

  // Resolve loopEnd: 0 means buffer duration, otherwise clamp to [0,
  // buffer_duration]
  const double end = (loop_end_ == 0.0)
                         ? buffer_duration
                         : std::clamp(loop_end_, 0.0, buffer_duration);

  if (start < end) {
    if (start > 0.0) {
      virtual_loop_start_frame_ =
          TimeToFloatingSampleFrame(start, buffer_sample_rate);
    }
    if (end < buffer_duration) {
      virtual_loop_end_frame_ =
          TimeToFloatingSampleFrame(end, buffer_sample_rate);
    }
  }

  // If snapped loop points collapse or invert, fall back to the whole buffer.
  if (virtual_loop_start_frame_ >= virtual_loop_end_frame_) {
    virtual_loop_start_frame_ = 0.0;
    virtual_loop_end_frame_ = buffer_length;
  }
}

base::WeakPtr<AudioScheduledSourceHandler>
AudioBufferSourceHandler::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void AudioBufferSourceHandler::Start(double when,
                                     ExceptionState& exception_state) {
  AudioScheduledSourceHandler::Start(when, exception_state);
}

void AudioBufferSourceHandler::Start(double when,
                                     double grain_offset,
                                     ExceptionState& exception_state) {
  StartSource(when, grain_offset, Buffer() ? shared_buffer_->duration() : 0,
              false, exception_state);
}

void AudioBufferSourceHandler::Start(double when,
                                     double grain_offset,
                                     double grain_duration,
                                     ExceptionState& exception_state) {
  StartSource(when, grain_offset, grain_duration, true, exception_state);
}

void AudioBufferSourceHandler::StartSource(double when,
                                           double grain_offset,
                                           double grain_duration,
                                           bool is_duration_given,
                                           ExceptionState& exception_state) {
  DCHECK(IsMainThread());

  Context()->NotifySourceNodeStart();

  if (GetPlaybackState() != UNSCHEDULED_STATE) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "cannot call start more than once.");
    return;
  }

  if (when < 0) {
    exception_state.ThrowRangeError(
        ExceptionMessages::IndexExceedsMinimumBound("start time", when, 0.0));
    return;
  }

  if (grain_offset < 0) {
    exception_state.ThrowRangeError(ExceptionMessages::IndexExceedsMinimumBound(
        "offset", grain_offset, 0.0));
    return;
  }

  if (grain_duration < 0) {
    exception_state.ThrowRangeError(ExceptionMessages::IndexExceedsMinimumBound(
        "duration", grain_duration, 0.0));
    return;
  }

  // The node is started. Add a reference to keep us alive so that audio
  // will eventually get played even if Javascript should drop all references
  // to this node. The reference will get dropped when the source has finished
  // playing.
  Context()->NotifySourceNodeStartedProcessing(GetNode());

  // This synchronizes with process(). updateSchedulingInfo will read some of
  // the variables being set here.
  base::AutoLock process_locker(process_lock_);

  is_duration_given_ = is_duration_given;
  is_grain_ = true;
  grain_offset_ = grain_offset;
  grain_duration_ = grain_duration;

  // If `when` < `currentTime()`, the source must start now according to the
  // spec.  So just set `start_time_` to `currentTime()` in this case to start
  // the source now.
  start_time_ = std::max(when, Context()->currentTime());

  if (Buffer()) {
    ClampGrainParameters(Buffer());
  }

  SetPlaybackState(SCHEDULED_STATE);
}

void AudioBufferSourceHandler::SetLoop(bool looping) {
  DCHECK(IsMainThread());

  // This synchronizes with `Process()`.
  base::AutoLock process_locker(process_lock_);

  is_looping_ = looping;
  SetDidSetLooping(looping);
  UpdateEffectiveLoopPoints();
}

void AudioBufferSourceHandler::SetLoopStart(double loop_start) {
  DCHECK(IsMainThread());

  // This synchronizes with `Process()`.
  base::AutoLock process_locker(process_lock_);

  loop_start_ = loop_start;
  UpdateEffectiveLoopPoints();
}

void AudioBufferSourceHandler::SetLoopEnd(double loop_end) {
  DCHECK(IsMainThread());

  // This synchronizes with `Process()`.
  base::AutoLock process_locker(process_lock_);

  loop_end_ = loop_end;
  UpdateEffectiveLoopPoints();
}

double AudioBufferSourceHandler::ComputePlaybackRate() {
  // Incorporate buffer's sample-rate versus BaseAudioContext's sample-rate.
  // Normally it's not an issue because buffers are loaded at the
  // BaseAudioContext's sample-rate, but we can handle it in any case.
  double sample_rate_factor = 1.0;
  if (Buffer()) {
    // Use doubles to compute this to full accuracy.
    sample_rate_factor = shared_buffer_->sampleRate() /
                         static_cast<double>(Context()->sampleRate());
  }

  // Use finalValue() to incorporate changes of AudioParamTimeline and
  // AudioSummingJunction from m_playbackRate AudioParam.
  double base_playback_rate = playback_rate_->FinalValue();

  double final_playback_rate = sample_rate_factor * base_playback_rate;

  // Take the detune value into account for the final playback rate.
  final_playback_rate *= fdlibm::pow(2, detune_->FinalValue() / 1200);

  // Sanity check the total rate.  It's very important that the resampler not
  // get any bad rate values.
  final_playback_rate = ClampTo(final_playback_rate, -kMaxRate, kMaxRate);

  DCHECK(!std::isnan(final_playback_rate));
  DCHECK(!std::isinf(final_playback_rate));

  // Record the minimum playback rate for use by HandleStoppableSourceNode.
  if (final_playback_rate < min_playback_rate_) {
    min_playback_rate_ = final_playback_rate;
  }

  return final_playback_rate;
}

double AudioBufferSourceHandler::GetMinPlaybackRate() const {
  DCHECK(Context()->IsAudioThread());
  return min_playback_rate_;
}

bool AudioBufferSourceHandler::PropagatesSilence() const {
  DCHECK(Context()->IsAudioThread());

  // A null buffer source still needs to process to fire the ended event at the
  // correct time. Don't propagate silence until the state is FINISHED.
  return !IsPlayingOrScheduled();
}

void AudioBufferSourceHandler::HandleStoppableSourceNode() {
  DCHECK(Context()->IsAudioThread());

  base::AutoTryLock try_locker(process_lock_);
  if (!try_locker.is_acquired()) {
    // Can't get the lock, so just return.  It's ok to handle these at a later
    // time; this was just a hint anyway so stopping them a bit later is ok.
    return;
  }

  // If the source node has been scheduled to stop, we can stop the node once
  // the current time reaches that value.  Usually,
  // AudioScheduledSourceHandler::UpdateSchedulingInfo handles stopped nodes,
  // but we can get here if the node is stopped and then disconnected.  Then
  // UpdateSchedulingInfo never gets a chance to finish the node.

  if (end_time_ != AudioScheduledSourceHandler::kUnknownTime &&
      Context()->currentTime() >= end_time_) {
    Finish();
    return;
  }

  // If the source node is not looping, and we have a buffer, we can determine
  // when the source would stop playing.  This is intended to handle the
  // (uncommon) scenario where start() has been called but is never connected to
  // the destination (directly or indirectly).  By stopping the node, the node
  // can be collected.  Otherwise, the node will never get collected, leaking
  // memory.
  //
  // If looping was ever done (m_didSetLooping = true), give up.  We can't
  // easily determine how long we looped so we don't know the actual duration
  // thus far, so don't try to do anything fancy.
  double min_playback_rate = GetMinPlaybackRate();
  bool is_finite = !DidSetLooping() || is_duration_given_;
  if (is_finite && Buffer() && IsPlayingOrScheduled() &&
      min_playback_rate > 0) {
    // Adjust the duration to include the playback rate. Only need to account
    // for rate < 1 which makes the sound last longer.  For rate >= 1, the
    // source stops sooner, but that's ok.
    double source_duration =
        is_duration_given_ ? grain_duration_ : Buffer()->duration();
    double actual_duration = source_duration / min_playback_rate;

    double stop_time = start_time_ + actual_duration;

    // See crbug.com/478301. If a source node is started via start(), the source
    // may not start at that time but later.  But we compute the stop time based
    // on the start time and the duration, so we end up stopping early.  Thus,
    // add a little extra time; we just need to stop the source sometime after
    // it should have stopped if it hadn't already.  We don't need to be super
    // precise on when to stop.
    // Keep a 256-frame floor because one hardware callback can render multiple
    // small quanta back-to-back, while scaling to two quanta for larger sizes.
    static constexpr double kMinExtraStopFrames = 256.0;
    const double extra_stop_time =
        std::max(kMinExtraStopFrames,
                 2.0 * GetDeferredTaskHandler().RenderQuantumFrames()) /
        Context()->sampleRate();
    stop_time += extra_stop_time;
    if (Context()->currentTime() > stop_time) {
      // The context time has passed the time when the source nodes should have
      // stopped playing. Stop the node now and deref it.  Deliver the onended
      // event too, to match what Firefox does.
      Finish();
    }
  }
}

}  // namespace blink

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Drives a real FrameProcessor, with one audio and one video
// ChunkDemuxerStream as its track buffers, through a fuzzed list of Media
// Source Extensions (MSE) operations. The main target is SourceBufferStream,
// which each ChunkDemuxerStream owns. The only detectors are ASan and the
// CHECKs in the code under test.
//
// In production, appended media flows through these layers:
//
//   page -> Blink SourceBuffer/MediaSource -> ChunkDemuxer
//       -> SourceBufferState -> stream parser -> FrameProcessor
//       -> ChunkDemuxerStream -> SourceBufferStream -> SourceBufferRange
//
// and decoders pull frames back out with DemuxerStream::Read().
//
// FrameProcessor and everything below it are real. The test plays the rest:
// - FrameProcessorHarness::Run() replaces Blink, ChunkDemuxer and
//   SourceBufferState. It keeps the little state of theirs that decides which
//   calls are legal (duration, ended, parse error, append window, timestamp
//   offset, pending changeType()) and makes only the calls they would make.
// - MakeQueue() replaces the stream parser. It turns fuzzed frame metadata
//   into StreamParserBuffers, as a WebM or MP4 parser would.
// - ReadOp and OnReadDone() replace the decoders that read from the streams.
// - ReadState() replaces Blink asking for SourceBuffer.buffered and the
//   duration after each operation.
//
// Many fuzzing builds have DCHECKs off, so a call that the production callers
// could not make would not crash; it would silently create a state that a web
// page cannot reach. Each place where the harness skips or repairs an
// operation for that reason is marked "Caller rule" and names the code that it
// mirrors.
//
// Remove, EvictCodedFrames and Seek are applied to one stream at a time,
// although ChunkDemuxer applies them to every stream of a SourceBuffer.
// FrameProcessor never reads anything back from a stream and these calls touch
// nothing that the two streams share, so each stream still sees calls that it
// could see in production. Operations on state that ChunkDemuxer shares between
// streams (the duration and end of stream) are applied to both streams.
//
// Shortcuts, and what they cost:
// - No container bytes are parsed, so every input reaches FrameProcessor
//   instead of failing in a parser. Parser bugs, and fields only parsers set
//   (side data, discard padding), are left to the MSE and parser fuzzers.
// - One SourceBuffer with exactly one audio and one video track. Audio-only
//   or video-only buffers, several SourceBuffers sharing the duration and end
//   of stream, and adding or removing tracks are not covered.
// - A few codecs: the two audio codecs that FrameProcessor and
//   SourceBufferStream treat specially (Opus seek preroll, xHE-AAC
//   non-keyframes), Vorbis as a plain one, and AV1 and VP9. These classes
//   have no codec-specific video paths, so more codecs would add no coverage.
// - Times are 10 ms steps on a 5 s timeline, so very large timestamps,
//   overflow, and kNoTimestamp are not reached.
// - One thread, so races between ChunkDemuxer's lock and the media thread
//   are not covered.
// - Results are not checked against a model (for example, that the buffered
//   ranges match what was appended), so only crashes are found.
// - No encryption.

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <initializer_list>
#include <optional>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "media/base/audio_codecs.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/channel_layout.h"
#include "media/base/demuxer_stream.h"
#include "media/base/encryption_scheme.h"
#include "media/base/limits.h"
#include "media/base/media_track.h"
#include "media/base/media_util.h"
#include "media/base/sample_format.h"
#include "media/base/stream_parser.h"
#include "media/base/stream_parser_buffer.h"
#include "media/base/test_helpers.h"
#include "media/base/timestamp_constants.h"
#include "media/base/video_codecs.h"
#include "media/base/video_decoder_config.h"
#include "media/filters/chunk_demuxer.h"
#include "media/filters/frame_processor.h"
#include "third_party/fuzztest/src/fuzztest/fuzztest.h"

namespace media {
namespace {

using fuzztest::Arbitrary;
using fuzztest::ElementOf;
using fuzztest::InRange;
using fuzztest::Map;
using fuzztest::OneOf;
using fuzztest::StructOf;
using fuzztest::VariantOf;
using fuzztest::VectorOf;

// Every time in the input is a number of 10 ms steps on a 5 second timeline, so
// that appends, removals, seeks and evictions often overlap, touch, or land on
// the same boundary.
constexpr base::TimeDelta kTimeStep = base::Milliseconds(10);
constexpr int kTimelineSteps = 500;

// Frames are a few bytes and memory limits are a few frames, so that garbage
// collection has work to do after a handful of appends. A stream charges each
// frame sizeof(StreamParserBuffer) plus its payload, so limits and sizes of new
// data are counted in that unit; a limit of N units holds about N frames.
constexpr size_t kMaxFrameSize = 8;
constexpr size_t kMemoryUnit = sizeof(StreamParserBuffer) + 1;

constexpr size_t kMaxOps = 100;

constexpr StreamParser::TrackId kAudioTrackId = 1;
constexpr StreamParser::TrackId kVideoTrackId = 2;

// The audio codecs a SourceBuffer can hold. Opus has a seek preroll, which
// SourceBufferStream::Seek() handles specially. Vorbis has no special
// handling. xHE-AAC is the audio that FrameProcessor lets have non-keyframes.
//
// Saved inputs pick these, the video kinds, and the Op alternatives below by
// index, so new entries go at the end once this test has landed.
enum class AudioKind { kOpus, kVorbis, kXheAac };

enum class VideoKind { kAV1, kVP9 };

// A coded frame as a stream parser would emit it. Payloads are zero bytes:
// the code under test reads only the timestamps, duration, keyframe flag and
// size.
struct FuzzFrame {
  int dts_step;    // DTS distance from the previous frame of the same track.
  int pts_offset;  // PTS minus DTS. Only used by byte streams with their own
                   // decode timestamps.
  int duration;
  bool is_key_frame;
  size_t size;  // Payload bytes. FrameProcessor drops empty frames.
  // Microseconds added to `duration`, so frames can end off the grid and
  // overlap by less than a millisecond, as real media with microsecond
  // timestamps can.
  int duration_adjust_us;
};

// The frames of one track in one ProcessFrames() call, in DTS order.
struct FuzzTrackFrames {
  int start;  // DTS that the first frame's `dts_step` is added to.
  std::vector<FuzzFrame> frames;
  // Only used by byte streams without their own decode timestamps.
  bool last_frame_duration_estimated;
};

// Grouped by caller: SourceBuffer calls, which apply to all of its tracks,
// then MediaSource calls, then calls that the harness makes on one stream at
// a time (see the file comment), ending with the test-only memory limit.
struct ProcessFramesOp {
  FuzzTrackFrames audio;
  FuzzTrackFrames video;
  bool ends_media_segment;
};
struct ResetOp {};
struct SetSequenceModeOp {
  bool sequence_mode;
};
struct SetTimestampOffsetOp {
  int offset;
};
struct SetAppendWindowOp {
  int start;
  int length;  // 0 puts the end at +infinity.
};
struct UpdateConfigsOp {
  bool alternate_audio;
  bool alternate_video;
};
// SourceBuffer.changeType() to a byte stream with these codecs.
struct ChangeTypeOp {
  AudioKind audio;
  VideoKind video;
  bool separate_dts;
};
struct SetDurationOp {
  int duration;  // 0 is +infinity.
};
struct MarkEndOfStreamOp {};
struct RemoveOp {
  bool video;
  int start;
  int length;  // 0 puts the end at +infinity.
};
struct EvictCodedFramesOp {
  bool video;
  int media_time;
  size_t new_data_frames;  // In kMemoryUnit.
};
struct SeekOp {
  bool video;
  int time;
};
struct ReadOp {
  bool video;
  uint32_t count;
};
struct SetStreamMemoryLimitOp {
  bool video;
  size_t memory_frames;  // In kMemoryUnit.
};

using Op = std::variant<ProcessFramesOp,
                        ResetOp,
                        SetSequenceModeOp,
                        SetTimestampOffsetOp,
                        SetAppendWindowOp,
                        UpdateConfigsOp,
                        ChangeTypeOp,
                        SetDurationOp,
                        MarkEndOfStreamOp,
                        RemoveOp,
                        EvictCodedFramesOp,
                        SeekOp,
                        ReadOp,
                        SetStreamMemoryLimitOp>;

base::TimeDelta ToTime(int steps) {
  return steps * kTimeStep;
}

base::TimeDelta ToEndTime(int start, int length) {
  return length ? ToTime(start + length) : kInfiniteDuration;
}

// The alternate configs differ only in sample rate (audio) or size (video),
// which a new initialization segment can change without
// SourceBuffer.changeType().
AudioDecoderConfig MakeAudioConfig(AudioKind kind, bool alternate) {
  // The alternate config uses this rate; the default uses
  // limits::kMinSampleRate, the lowest valid one.
  static constexpr int kAlternateSampleRate = 44100;
  // The seek preroll that Opus streams declare (RFC 7845, section 4.6).
  static constexpr base::TimeDelta kOpusSeekPreroll = base::Milliseconds(80);
  const AudioCodec codec = kind == AudioKind::kOpus     ? AudioCodec::kOpus
                           : kind == AudioKind::kXheAac ? AudioCodec::kAAC
                                                        : AudioCodec::kVorbis;
  AudioDecoderConfig config;
  config.Initialize(
      codec, kSampleFormatPlanarF32, ChannelLayoutConfig::Stereo(),
      alternate ? kAlternateSampleRate : limits::kMinSampleRate,
      EmptyExtraData(), EncryptionScheme::kUnencrypted,
      /*seek_preroll=*/kind == AudioKind::kOpus ? kOpusSeekPreroll
                                                : base::TimeDelta(),
      /*codec_delay=*/0);
  if (kind == AudioKind::kXheAac) {
    config.set_profile(AudioCodecProfile::kXHE_AAC);
  }
  return config;
}

VideoDecoderConfig MakeVideoConfig(VideoKind kind, bool alternate) {
  const VideoCodec codec =
      kind == VideoKind::kVP9 ? VideoCodec::kVP9 : VideoCodec::kAV1;
  return alternate ? TestVideoConfig::Large(codec)
                   : TestVideoConfig::Normal(codec);
}

// Caller rule (stream parsers): WebM-like byte streams have no decode
// timestamps of their own, so DTS equals PTS, and only they estimate frame
// durations, for the last frame of a cluster only
// (WebMClusterParser::Track::ApplyDurationEstimateIfNeeded()). ISO BMFF and
// MPEG-2 TS carry separate decode timestamps and exact durations.
StreamParser::BufferQueue MakeQueue(const FuzzTrackFrames& track_frames,
                                    DemuxerStream::Type type,
                                    StreamParser::TrackId track_id,
                                    bool separate_dts) {
  static constexpr std::array<uint8_t, kMaxFrameSize> kPayload = {};
  StreamParser::BufferQueue queue;
  int dts = track_frames.start;
  for (const FuzzFrame& frame : track_frames.frames) {
    dts += frame.dts_step;
    scoped_refptr<StreamParserBuffer> buffer =
        StreamParserBuffer::CopyFrom(base::span(kPayload).first(frame.size),
                                     frame.is_key_frame, type, track_id);
    buffer->set_timestamp(ToTime(separate_dts ? dts + frame.pts_offset : dts));
    buffer->SetDecodeTimestamp(
        DecodeTimestamp::FromPresentationTime(ToTime(dts)));
    buffer->set_duration(std::max(
        base::TimeDelta(),
        ToTime(frame.duration) + base::Microseconds(frame.duration_adjust_us)));
    buffer->set_is_duration_estimated(
        !separate_dts && track_frames.last_frame_duration_estimated &&
        &frame == &track_frames.frames.back());
    queue.push_back(std::move(buffer));
  }
  return queue;
}

// The state of one fuzz iteration: the objects under test, plus the little
// SourceBufferState and ChunkDemuxer state that decides which calls are legal.
class FrameProcessorHarness {
 public:
  FrameProcessorHarness(AudioKind audio_kind,
                        VideoKind video_kind,
                        bool separate_dts,
                        size_t audio_memory_frames,
                        size_t video_memory_frames)
      : audio_kind_(audio_kind),
        video_kind_(video_kind),
        separate_dts_(separate_dts),
        frame_processor_(
            base::BindRepeating(
                &FrameProcessorHarness::IncreaseDurationIfNecessary,
                base::Unretained(this)),
            &media_log_) {
    frame_processor_.SetParseWarningCallback(base::DoNothing());

    // What SourceBufferState::OnNewConfigs() and
    // ChunkDemuxer::OnSourceInitDone() do for the first initialization segment.
    const AudioDecoderConfig audio_config =
        MakeAudioConfig(audio_kind_, /*alternate=*/false);
    frame_processor_.AddTrack(kAudioTrackId, &audio_);
    frame_processor_.OnPossibleAudioConfigUpdate(audio_config);
    audio_.UpdateAudioConfig(audio_config, /*allow_codec_change=*/false,
                             &media_log_);
    frame_processor_.AddTrack(kVideoTrackId, &video_);
    video_.UpdateVideoConfig(MakeVideoConfig(video_kind_, /*alternate=*/false),
                             /*allow_codec_change=*/false, &media_log_);
    audio_.SetStreamMemoryLimit(audio_memory_frames * kMemoryUnit);
    video_.SetStreamMemoryLimit(video_memory_frames * kMemoryUnit);
    for (ChunkDemuxerStream* stream : {&audio_, &video_}) {
      stream->Seek(base::TimeDelta());
      stream->StartReturningData();
    }
  }

  void Apply(const Op& op) {
    std::visit([this](const auto& typed_op) { Run(typed_op); }, op);
    ReadState();
  }

  bool HasPendingRead() const { return read_pending_[0] || read_pending_[1]; }

 private:
  void Run(const ProcessFramesOp& op) {
    // Caller rule (ChunkDemuxer::RunSegmentParserLoop()): nothing is parsed
    // after a parse error.
    if (parse_error_) {
      return;
    }
    // Caller rule (Blink SourceBuffer::PrepareAppend()): every append reopens
    // an ended MediaSource, even one whose bytes hold no complete frame.
    OpenIfEnded();
    // Caller rule (SourceBufferState::OnNewBuffers(), MergeBufferQueues()):
    // parsers report only the tracks that have frames, and at least one track.
    StreamParser::BufferQueueMap queues;
    if (!op.audio.frames.empty()) {
      queues.emplace(kAudioTrackId, MakeQueue(op.audio, DemuxerStream::AUDIO,
                                              kAudioTrackId, separate_dts_));
    }
    if (!op.video.frames.empty()) {
      queues.emplace(kVideoTrackId, MakeQueue(op.video, DemuxerStream::VIDEO,
                                              kVideoTrackId, separate_dts_));
    }
    if (queues.empty()) {
      return;
    }
    // Caller rule (SourceBufferState::ChangeType()): the parser that
    // changeType() installs needs an initialization segment before any media
    // segment, and fails the append otherwise.
    if (change_type_pending_) {
      OnParseError();
      return;
    }
    if (!frame_processor_.ProcessFrames(queues, append_window_start_,
                                        append_window_end_,
                                        &timestamp_offset_)) {
      OnParseError();
      return;
    }
    parsing_media_segment_ = !op.ends_media_segment;
  }

  // SourceBuffer.abort(): SourceBufferState::ResetParserState().
  void Run(const ResetOp&) {
    // Caller rule (Blink SourceBuffer::abort()): throws unless "open", and
    // resets the append window to [0, +infinity).
    // Caller rule (ChunkDemuxer::ResetParserState()): does nothing after a
    // parse error.
    if (ended_ || parse_error_) {
      return;
    }
    frame_processor_.Reset();
    parsing_media_segment_ = false;
    append_window_start_ = base::TimeDelta();
    append_window_end_ = kInfiniteDuration;
  }

  void Run(const SetSequenceModeOp& op) {
    OpenIfEnded();
    // Caller rule (SourceBufferState::SetSequenceMode(),
    // WebSourceBufferImpl::SetMode()): rejected inside a media segment.
    if (parsing_media_segment_) {
      return;
    }
    frame_processor_.SetSequenceMode(op.sequence_mode);
  }

  void Run(const SetTimestampOffsetOp& op) {
    OpenIfEnded();
    // Caller rule (SourceBufferState::SetGroupStartTimestampIfInSequenceMode(),
    // WebSourceBufferImpl::SetTimestampOffset()): rejected inside a media
    // segment.
    if (parsing_media_segment_) {
      return;
    }
    timestamp_offset_ = ToTime(op.offset);
    frame_processor_.SetGroupStartTimestampIfInSequenceMode(timestamp_offset_);
  }

  // The window is only stored, as in SourceBufferState::SetAppendWindow(). The
  // domain keeps 0 <= start < end, which is what Blink enforces.
  void Run(const SetAppendWindowOp& op) {
    append_window_start_ = ToTime(op.start);
    append_window_end_ = ToEndTime(op.start, op.length);
  }

  // A new initialization segment: SourceBufferState::OnNewConfigs().
  void Run(const UpdateConfigsOp& op) {
    // Caller rule (ChunkDemuxer::RunSegmentParserLoop()): nothing is parsed
    // after a parse error.
    if (parse_error_) {
      return;
    }
    OpenIfEnded();
    // Caller rule (SourceBufferState::OnNewConfigs()): the codecs may change
    // only in the first initialization segment after changeType().
    const bool allow_codec_change = change_type_pending_;
    if (change_type_pending_) {
      audio_kind_ = pending_audio_kind_;
      video_kind_ = pending_video_kind_;
      change_type_pending_ = false;
    }
    const AudioDecoderConfig audio_config =
        MakeAudioConfig(audio_kind_, op.alternate_audio);
    frame_processor_.OnPossibleAudioConfigUpdate(audio_config);
    bool success =
        audio_.UpdateAudioConfig(audio_config, allow_codec_change, &media_log_);
    success &= video_.UpdateVideoConfig(
        MakeVideoConfig(video_kind_, op.alternate_video), allow_codec_change,
        &media_log_);
    frame_processor_.SetAllTrackBuffersNeedRandomAccessPoint();
    // Caller rule (MP4 and WebM parsers): an initialization segment arrives
    // between media segments, or ends the one being parsed.
    parsing_media_segment_ = false;
    // The streams fail only a codec change without changeType(), which the
    // configs above never make.
    CHECK(success);
  }

  // SourceBuffer.changeType(): Blink reopens an ended MediaSource and runs the
  // reset parser state algorithm, then ChunkDemuxer::ChangeType() installs a
  // parser for the new type. Types that generate timestamps (audio/aac,
  // audio/mpeg), which also force sequence mode, are not modelled.
  void Run(const ChangeTypeOp& op) {
    // Caller rule (ChunkDemuxer::ChangeType()): only in the INITIALIZING or
    // INITIALIZED state, so never after a parse error.
    if (parse_error_) {
      return;
    }
    OpenIfEnded();
    frame_processor_.Reset();
    parsing_media_segment_ = false;
    change_type_pending_ = true;
    pending_audio_kind_ = op.audio;
    pending_video_kind_ = op.video;
    separate_dts_ = op.separate_dts;
  }

  // MediaSource.duration: ChunkDemuxer::SetDuration(), which tells every
  // stream.
  void Run(const SetDurationOp& op) {
    const base::TimeDelta duration =
        op.duration ? ToTime(op.duration) : kInfiniteDuration;
    // Caller rule (Blink MediaSource::DurationChangeAlgorithm(),
    // ChunkDemuxer::SetDuration()): throws unless "open", throws below the
    // highest buffered presentation timestamp, and ignores an unchanged value.
    if (ended_ || duration == duration_ ||
        duration < std::max(audio_.GetHighestPresentationTimestamp(),
                            video_.GetHighestPresentationTimestamp())) {
      return;
    }
    duration_ = duration;
    audio_.OnSetDuration(duration);
    video_.OnSetDuration(duration);
  }

  // MediaSource.endOfStream(): ChunkDemuxer::MarkEndOfStream(), which marks
  // every stream.
  void Run(const MarkEndOfStreamOp&) {
    // Caller rule (ChunkDemuxer::MarkEndOfStream()): never when already ended,
    // and ignored after a parse error.
    if (ended_ || parse_error_) {
      return;
    }
    ended_ = true;
    audio_.MarkEndOfStream();
    video_.MarkEndOfStream();
    audio_.CompletePendingReadIfPossible();
    video_.CompletePendingReadIfPossible();
    // Caller rule (ChunkDemuxer::DecreaseDurationIfNecessary()): ending the
    // stream shrinks the duration to the end of the buffered media.
    const base::TimeDelta buffered_duration =
        std::max(audio_.GetBufferedDuration(), video_.GetBufferedDuration());
    if (!buffered_duration.is_zero() && buffered_duration < duration_) {
      duration_ = buffered_duration;
    }
  }

  void Run(const RemoveOp& op) {
    const base::TimeDelta start = ToTime(op.start);
    // Caller rule (ChunkDemuxer::Remove()): `start` is below the duration.
    if (start >= duration_) {
      return;
    }
    OpenIfEnded();
    Stream(op.video).Remove(start, ToEndTime(op.start, op.length), duration_);
  }

  void Run(const EvictCodedFramesOp& op) {
    OpenIfEnded();
    ChunkDemuxerStream& stream = Stream(op.video);
    // Caller rule (SourceBufferState::EvictCodedFrames()): streams with nothing
    // buffered are not asked to evict.
    if (stream.GetMemoryUsage() == 0) {
      return;
    }
    stream.EvictCodedFrames(ToTime(op.media_time),
                            op.new_data_frames * kMemoryUnit);
  }

  void Run(const SeekOp& op) {
    // Caller rule (ChunkDemuxer::Seek(), ChunkDemuxer::StartWaitingForSeek()):
    // streams are not seeked after a parse error.
    if (parse_error_) {
      return;
    }
    // Caller rule (ChunkDemuxerStream::Seek()): reads are aborted first.
    ChunkDemuxerStream& stream = Stream(op.video);
    stream.AbortReads();
    stream.Seek(ToTime(op.time));
    stream.StartReturningData();
  }

  void Run(const ReadOp& op) {
    // Caller rule (DemuxerStream::Read()): one read at a time per stream. The
    // stream posts read results, so deliver those first to learn whether the
    // previous read is still waiting for data.
    if (read_pending_[op.video]) {
      base::RunLoop().RunUntilIdle();
      if (read_pending_[op.video]) {
        return;
      }
    }
    read_pending_[op.video] = true;
    Stream(op.video).Read(op.count,
                          base::BindOnce(&FrameProcessorHarness::OnReadDone,
                                         weak_factory_.GetWeakPtr(), op.video));
  }

  // Test-only access: production sets limits of megabytes, and only when the
  // first initialization segment arrives. Limits of a few frames stand in for
  // that at a scale where garbage collection runs on small inputs.
  void Run(const SetStreamMemoryLimitOp& op) {
    Stream(op.video).SetStreamMemoryLimit(op.memory_frames * kMemoryUnit);
  }

  // What ChunkDemuxer and Blink ask the streams at any time, for example for
  // SourceBuffer.buffered and for the duration. The results are not checked.
  // Each getter walks the stream's list of SourceBufferRanges and the buffers
  // in them, so ASan catches a range or buffer that the last operation freed
  // but left in the list, before a later operation happens to reach it.
  void ReadState() {
    for (ChunkDemuxerStream* stream : {&audio_, &video_}) {
      stream->GetBufferedRanges(duration_);
      stream->GetLowestPresentationTimestamp();
      stream->GetHighestPresentationTimestamp();
      stream->GetBufferedDuration();
      stream->GetMemoryUsage();
      stream->IsSeekWaitingForData();
    }
  }

  void OnReadDone(bool video,
                  DemuxerStream::Status status,
                  DemuxerStream::DecoderBufferVector buffers) {
    read_pending_[video] = false;
    // Caller rule (DemuxerStream::Read()): after kConfigChanged the reader
    // fetches the new config before it reads again.
    if (status == DemuxerStream::kConfigChanged) {
      if (video) {
        video_.video_decoder_config();
      } else {
        audio_.audio_decoder_config();
      }
    }
  }

  // Caller rule (Blink MediaSource::OpenIfInEndedState()): appending, removing,
  // and setting the mode or the timestamp offset reopen an ended MediaSource
  // first, which unmarks every stream.
  void OpenIfEnded() {
    if (!ended_) {
      return;
    }
    ended_ = false;
    audio_.UnmarkEndOfStream();
    video_.UnmarkEndOfStream();
  }

  // Caller rule (ChunkDemuxer::ReportError_Locked()): a failed append shuts
  // down every stream, and nothing is appended afterwards.
  void OnParseError() {
    parse_error_ = true;
    audio_.Shutdown();
    video_.Shutdown();
  }

  // Caller rule (ChunkDemuxer::IncreaseDurationIfNecessary()): appending past
  // the duration grows it, and the duration never shrinks here.
  void IncreaseDurationIfNecessary(base::TimeDelta new_duration) {
    duration_ = std::max(duration_, new_duration);
  }

  ChunkDemuxerStream& Stream(bool video) { return video ? video_ : audio_; }

  // The codecs of the current byte stream, and whether it carries its own
  // decode timestamps.
  AudioKind audio_kind_;
  VideoKind video_kind_;
  bool separate_dts_;

  // SourceBufferState's PENDING_PARSER_RECONFIG state: changeType() has run
  // and its first initialization segment, with these codecs, has not arrived.
  bool change_type_pending_ = false;
  AudioKind pending_audio_kind_ = AudioKind::kOpus;
  VideoKind pending_video_kind_ = VideoKind::kAV1;

  NullMediaLog media_log_;
  ChunkDemuxerStream audio_{
      DemuxerStream::AUDIO,
      MediaTrack::Id(base::NumberToString(kAudioTrackId))};
  ChunkDemuxerStream video_{
      DemuxerStream::VIDEO,
      MediaTrack::Id(base::NumberToString(kVideoTrackId))};
  FrameProcessor frame_processor_;

  // State that WebSourceBufferImpl holds and passes in with every append.
  base::TimeDelta append_window_start_;
  base::TimeDelta append_window_end_ = kInfiniteDuration;
  base::TimeDelta timestamp_offset_;

  // SourceBufferState::parsing_media_segment_.
  bool parsing_media_segment_ = false;

  // ChunkDemuxer::duration_, and its ENDED and PARSE_ERROR states.
  base::TimeDelta duration_ = kInfiniteDuration;
  bool ended_ = false;
  bool parse_error_ = false;

  // Whether each stream holds a read callback that has not been delivered.
  // Indexed by "is video".
  std::array<bool, 2> read_pending_ = {};

  base::WeakPtrFactory<FrameProcessorHarness> weak_factory_{this};
};

auto AnyTime() {
  return InRange(0, kTimelineSteps);
}

// Zero steps gives frames with the same DTS, or with no duration.
auto AnyStepCount(int max) {
  return InRange(0, max);
}

auto AnyFrame() {
  // In kTimeStep units unless named otherwise. Steps between frames and
  // durations can span a large part of the timeline.
  static constexpr int kMaxDtsStep = 100;
  static constexpr int kMaxDuration = 200;
  // PTS minus DTS, for byte streams with their own decode timestamps: a frame
  // can be shown a little before or after it is decoded, as with B-frames.
  static constexpr int kMinPtsOffset = -2;
  static constexpr int kMaxPtsOffset = 4;
  // Less than one step either way.
  static constexpr int kMaxDurationAdjustUs =
      static_cast<int>(kTimeStep.InMicroseconds()) - 1;
  return StructOf<FuzzFrame>(
      /*dts_step=*/AnyStepCount(kMaxDtsStep),
      /*pts_offset=*/InRange(kMinPtsOffset, kMaxPtsOffset),
      /*duration=*/AnyStepCount(kMaxDuration),
      /*is_key_frame=*/Arbitrary<bool>(),
      /*size=*/InRange<size_t>(0, kMaxFrameSize),
      /*duration_adjust_us=*/
      InRange(-kMaxDurationAdjustUs, kMaxDurationAdjustUs));
}

auto AnyAudioKind() {
  return ElementOf<AudioKind>(
      {AudioKind::kOpus, AudioKind::kVorbis, AudioKind::kXheAac});
}

auto AnyVideoKind() {
  return ElementOf<VideoKind>({VideoKind::kAV1, VideoKind::kVP9});
}

auto AnyMemoryInFrames(size_t min) {
  static constexpr size_t kMaxMemoryInFrames = 16;
  return InRange<size_t>(min, kMaxMemoryInFrames);
}

auto AnyTrackFrames() {
  static constexpr size_t kMaxFramesPerTrack = 16;
  return StructOf<FuzzTrackFrames>(
      AnyTime(), VectorOf(AnyFrame()).WithMaxSize(kMaxFramesPerTrack),
      Arbitrary<bool>());
}

auto AnyProcessFramesOp() {
  return StructOf<ProcessFramesOp>(AnyTrackFrames(), AnyTrackFrames(),
                                   Arbitrary<bool>());
}

fuzztest::Domain<Op> AnyOp() {
  // A negative timestamp offset moves appended frames earlier, so that some of
  // them land before time 0.
  static constexpr int kMinTimestampOffset = -100;
  // DemuxerStream::Read() asks for up to this many buffers at a time.
  static constexpr uint32_t kMaxReadCount = 8;
  return OneOf(
      // Appends are what build up state, so they get as much weight as all of
      // the other operations together.
      Map([](ProcessFramesOp op) { return Op(std::move(op)); },
          AnyProcessFramesOp()),
      VariantOf<Op>(
          AnyProcessFramesOp(), StructOf<ResetOp>(),
          StructOf<SetSequenceModeOp>(Arbitrary<bool>()),
          StructOf<SetTimestampOffsetOp>(
              InRange(kMinTimestampOffset, kTimelineSteps)),
          StructOf<SetAppendWindowOp>(AnyTime(), InRange(0, kTimelineSteps)),
          StructOf<UpdateConfigsOp>(Arbitrary<bool>(), Arbitrary<bool>()),
          StructOf<ChangeTypeOp>(AnyAudioKind(), AnyVideoKind(),
                                 Arbitrary<bool>()),
          StructOf<SetDurationOp>(InRange(0, kTimelineSteps)),
          StructOf<MarkEndOfStreamOp>(),
          StructOf<RemoveOp>(Arbitrary<bool>(), AnyTime(),
                             InRange(0, kTimelineSteps)),
          StructOf<EvictCodedFramesOp>(Arbitrary<bool>(), AnyTime(),
                                       AnyMemoryInFrames(0)),
          StructOf<SeekOp>(Arbitrary<bool>(), AnyTime()),
          StructOf<ReadOp>(Arbitrary<bool>(),
                           InRange<uint32_t>(1, kMaxReadCount)),
          StructOf<SetStreamMemoryLimitOp>(Arbitrary<bool>(),
                                           AnyMemoryInFrames(1))));
}

// Short inputs that reach garbage collection, reads, changeType() and the
// append window, so that fuzzing does not start from nothing.
std::vector<
    std::tuple<AudioKind, VideoKind, bool, size_t, size_t, std::vector<Op>>>
Seeds() {
  // Keyframe every 3rd frame, one step apart.
  auto track = [](int start, int count) {
    FuzzTrackFrames t{start, {}, false};
    for (int i = 0; i < count; ++i) {
      t.frames.push_back(FuzzFrame{1, 0, 1, i % 3 == 0, 1, 0});
    }
    return t;
  };
  auto append = [&](int start, int count) {
    return Op(ProcessFramesOp{track(start, count), track(start, count), true});
  };
  return {
      {AudioKind::kOpus,
       VideoKind::kVP9,
       false,
       4,
       4,
       {append(0, 8), SeekOp{true, 3}, ReadOp{true, 4}, ReadOp{false, 4},
        EvictCodedFramesOp{true, 5, 2}, EvictCodedFramesOp{false, 5, 2},
        RemoveOp{false, 2, 3}, append(20, 6)}},
      {AudioKind::kVorbis,
       VideoKind::kAV1,
       true,
       8,
       8,
       // The second append starts where the first ends, so the reads return
       // the Vorbis frames, then kConfigChanged, then the xHE-AAC frames.
       {append(0, 6), ChangeTypeOp{AudioKind::kXheAac, VideoKind::kVP9, false},
        UpdateConfigsOp{true, false}, append(6, 6), ReadOp{false, 8},
        ReadOp{false, 8}, ReadOp{false, 8}}},
      {AudioKind::kXheAac,
       VideoKind::kAV1,
       false,
       6,
       6,
       // The window [30 ms, 1020 ms) drops the first 3 frames of the first
       // append and the last 2 frames of the last append.
       {SetSequenceModeOp{true}, SetAppendWindowOp{3, 99}, append(0, 9),
        SetTimestampOffsetOp{40}, append(0, 6), SetSequenceModeOp{false},
        append(60, 4)}},
  };
}

// FuzzTest builds this fixture once per fuzz test and reuses it for every
// iteration, so the task environment is not rebuilt for each input. Everything
// that an iteration mutates lives in a FrameProcessorHarness instead.
class FrameProcessorOpsFuzzTest {
 public:
  FrameProcessorOpsFuzzTest() {
    // SourceBufferStream's constructor reads the process command line, through
    // base::SysInfo::IsLowEndDevice(), and the task environment reads
    // TestTimeouts. A standalone FuzzTest main sets up neither; base::TestSuite
    // does. TestTimeouts may only be initialized once per process.
    [[maybe_unused]] static const bool kProcessInitialized = [] {
      if (!base::CommandLine::InitializedForCurrentProcess()) {
        base::CommandLine::Init(0, nullptr);
      }
      TestTimeouts::Initialize();
      return true;
    }();
    task_environment_.emplace();
  }

  void OperationsDoNotCrash(AudioKind audio_kind,
                            VideoKind video_kind,
                            bool separate_dts,
                            size_t audio_memory_frames,
                            size_t video_memory_frames,
                            const std::vector<Op>& ops) {
    bool read_pending;
    {
      FrameProcessorHarness harness(audio_kind, video_kind, separate_dts,
                                    audio_memory_frames, video_memory_frames);
      for (const Op& op : ops) {
        harness.Apply(op);
      }
      read_pending = harness.HasPendingRead();
    }
    // Drop the read results that are still posted, so that no task outlives
    // the iteration that posted it.
    if (read_pending) {
      base::RunLoop().RunUntilIdle();
    }
  }

 private:
  // ChunkDemuxerStream::Read() posts its callback to the current task runner.
  // Created in the constructor, once TestTimeouts is initialized.
  std::optional<base::test::SingleThreadTaskEnvironment> task_environment_;
};

FUZZ_TEST_F(FrameProcessorOpsFuzzTest, OperationsDoNotCrash)
    .WithDomains(/*audio_kind=*/AnyAudioKind(),
                 /*video_kind=*/AnyVideoKind(),
                 /*separate_dts=*/Arbitrary<bool>(),
                 /*audio_memory_frames=*/AnyMemoryInFrames(1),
                 /*video_memory_frames=*/AnyMemoryInFrames(1),
                 VectorOf(AnyOp()).WithMaxSize(kMaxOps))
    .WithSeeds(Seeds());

}  // namespace
}  // namespace media

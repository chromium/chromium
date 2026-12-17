// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Looks for output frames whose memory is freed, or was never initialized,
// while something still holds them. The targets are the software video
// decoders whose frames can point into FrameBufferPool memory:
// VpxVideoDecoder for VP9 and Dav1dVideoDecoder for AV1. VP8 runs through
// VpxVideoDecoder too, so it's included, though its frames are copies.
//
// In production, frames flow through these layers:
//
//   Demuxer/WebCodecs -> DecoderStream/DecoderTemplate
//       -> media::VideoDecoder -> renderer/page
//
// The test drives media::VideoDecoder, so it plays the other three roles:
// - FrameLibrary replaces the demuxer or WebCodecs. It hands out real,
//   unmutated frames from media/test/data, so decoding gets past parsing.
//   Mutated bitstreams are left to the libvpx and dav1d fuzzers.
// - DecoderDriver replaces DecoderStream or DecoderTemplate. It makes only
//   the calls media/base/video_decoder.h allows and cites the rule each time
//   (e.g. "Initialize() note 2"), so a crash is a decoder bug, not API misuse.
// - DecoderDriver::held_frames_ replaces the renderer or page. It holds
//   output frames across later operations and reads them in full, so ASan
//   and MSan catch frame memory that was freed or never initialized.
// Each input is a list of the operations defined under "Operations" below.
//
// Shortcuts, and what they cost:
// - One decode thread (--video-threads=1), so frames come out at the same
//   point on every run. Races with a decode in progress aren't covered.
// - Mock time, so an input can pass FrameBufferPool's 10 s idle timeout
//   (kStaleFrameLimitSecs) at once.
// - Re-show frame headers are built by hand (MakeShowExistingFrame()), so any
//   input can re-show any reference slot, not only where a test file does.

#include <stddef.h>
#include <stdint.h>

#include <map>
#include <memory>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/debug/alias.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/hash/hash.h"
#include "base/logging.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_util.h"
#include "base/test/bind.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_logging_settings.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "media/base/decoder_buffer.h"
#include "media/base/decoder_status.h"
#include "media/base/demuxer_stream.h"
#include "media/base/media_switches.h"
#include "media/base/media_tracks.h"
#include "media/base/media_util.h"
#include "media/base/stream_parser.h"
#include "media/base/stream_parser_buffer.h"
#include "media/base/test_data_util.h"
#include "media/base/test_helpers.h"
#include "media/base/video_codecs.h"
#include "media/base/video_color_space.h"
#include "media/base/video_decoder.h"
#include "media/base/video_decoder_config.h"
#include "media/base/video_frame.h"
#include "media/filters/dav1d_video_decoder.h"
#include "media/filters/vpx_video_decoder.h"
#include "media/formats/webm/webm_stream_parser.h"
#include "media/parsers/ivf_parser.h"
#include "third_party/fuzztest/src/fuzztest/fuzztest.h"

namespace media {
namespace {

// Caps that bound the cost of one input.
constexpr size_t kMaxOps = 24;
constexpr size_t kMaxFramesPerStream = 8;
constexpr size_t kMaxHeldFrames = 16;

// Decode timestamps step by about one frame at 30 fps.
constexpr base::TimeDelta kFrameInterval = base::Milliseconds(33);

// Frame library -------------------------------------------------------------

struct StreamFile {
  std::string_view name;
  VideoCodec codec;
};

// Sorted by codec, then by name. Once this test has landed, only append to
// this list: saved inputs pick streams by index, so inserting an entry would
// change what they test. All are 640x480 or smaller.
constexpr StreamFile kStreamFiles[] = {
    {"bear-vp8a-odd-dimensions.webm", VideoCodec::kVP8},
    {"bear-vp8a.webm", VideoCodec::kVP8},
    {"test-25fps.vp8", VideoCodec::kVP8},
    {"bear-320x180-hi12p-vp9.webm", VideoCodec::kVP9},
    {"bear-vp9-bt709.webm", VideoCodec::kVP9},
    {"bear-vp9.webm", VideoCodec::kVP9},
    {"bear-vp9a-420-10bit.webm", VideoCodec::kVP9},
    {"bear-vp9a-422-10bit.webm", VideoCodec::kVP9},
    {"bear-vp9a-422.webm", VideoCodec::kVP9},
    {"bear-vp9a-444-10bit.webm", VideoCodec::kVP9},
    {"bear-vp9a-444.webm", VideoCodec::kVP9},
    {"bear-vp9a-odd-dimensions.webm", VideoCodec::kVP9},
    {"bear-vp9a.webm", VideoCodec::kVP9},
    {"vp90_2_10_show_existing_frame2.vp9.ivf", VideoCodec::kVP9},
    {"av1-film_grain.ivf", VideoCodec::kAV1},
    {"av1-show_existing_frame.ivf", VideoCodec::kAV1},
    {"av1-svc-L1T2.ivf", VideoCodec::kAV1},
    {"bear-av1-320x180-10bit.webm", VideoCodec::kAV1},
    {"bear-av1-480x360.webm", VideoCodec::kAV1},
    {"bear-av1.webm", VideoCodec::kAV1},
    {"blackwhite_yuv444p_av1.webm", VideoCodec::kAV1},
    {"test-25fps.av1.ivf", VideoCodec::kAV1},
};

struct Frame {
  std::vector<uint8_t> data;
  // The alpha frame stored with `data` in a VP8 or VP9 WebM file, if any.
  std::vector<uint8_t> alpha;
};

struct Stream {
  VideoDecoderConfig config;
  std::vector<Frame> frames;
};

struct FrameRef {
  size_t stream = 0;
  size_t frame = 0;
};

struct FrameLibrary {
  std::vector<Stream> streams;  // In kStreamFiles order.
  std::map<VideoCodec, std::vector<FrameRef>> frames;
  // Alpha side data a decode may attach, per codec. In WebM the alpha is a
  // second VP8 or VP9 bitstream stored next to the picture, and nothing makes
  // the two match, so a page can pair any picture with any alpha.
  // VpxVideoDecoder::DecodeAlphaPlane() decodes the alpha first and only then
  // compares its size and bit depth with the picture's, so a mismatched alpha
  // still goes through libvpx and, for VP9, FrameBufferPool.
  // crbug.com/500066234 was in that path. The choices are no alpha, every
  // demuxed alpha frame, and the first frame of every stream: a keyframe, so
  // it decodes as a valid alpha plane, often of another size, bit depth or
  // subsampling. They are real frames rather than random bytes so that libvpx
  // gets past parsing them.
  std::map<VideoCodec, std::vector<std::vector<uint8_t>>> alpha_choices;
};

// Demuxes `file` with WebMStreamParser, as MSE does. The parser attaches a
// block's alpha frame (BlockAdditional ID 1) as `alpha_data` side data.
Stream LoadWebm(std::string_view file) {
  Stream stream;
  scoped_refptr<DecoderBuffer> file_data = ReadTestDataFile(file);
  NullMediaLog media_log;
  WebMStreamParser parser;
  parser.Init(
      base::DoNothing(),
      base::BindLambdaForTesting([&](std::unique_ptr<MediaTracks> tracks) {
        CHECK_EQ(tracks->GetVideoConfigs().size(), 1u) << file;
        stream.config = tracks->GetVideoConfigs().begin()->second;
        return true;
      }),
      base::BindLambdaForTesting(
          [&](const StreamParser::BufferQueueMap& buffers) {
            for (const auto& [track_id, queue] : buffers) {
              for (const auto& buffer : queue) {
                if (buffer->type() != DemuxerStream::VIDEO ||
                    stream.frames.size() == kMaxFramesPerStream) {
                  continue;
                }
                Frame& frame = stream.frames.emplace_back();
                frame.data = base::ToVector(*buffer);
                if (buffer->side_data()) {
                  frame.alpha = base::ToVector(buffer->side_data()->alpha_data);
                }
              }
            }
            return true;
          }),
      base::DoNothing(), base::DoNothing(), base::DoNothing(), &media_log);
  CHECK(parser.AppendToParseBuffer(*file_data)) << file;
  CHECK_NE(parser.Parse(file_data->size()), StreamParser::ParseStatus::kFailed)
      << file;
  return stream;
}

Stream LoadIvf(const StreamFile& file) {
  // A default config is enough: the decoders take the picture size and format
  // from the bitstream.
  Stream stream;
  stream.config = TestVideoConfig::Normal(file.codec);
  scoped_refptr<DecoderBuffer> file_data = ReadTestDataFile(file.name);
  IvfParser parser;
  IvfFileHeader file_header;
  CHECK(parser.Initialize(*file_data, &file_header)) << file.name;
  while (stream.frames.size() < kMaxFramesPerStream) {
    IvfFrameHeader frame_header;
    base::span<const uint8_t> payload = parser.ParseNextFrame(&frame_header);
    if (payload.empty()) {
      break;
    }
    stream.frames.push_back({base::ToVector(payload), {}});
  }
  return stream;
}

FrameLibrary LoadFrameLibrary() {
  FrameLibrary library;
  for (const StreamFile& file : kStreamFiles) {
    const Stream& stream = library.streams.emplace_back(
        base::EndsWith(file.name, ".webm") ? LoadWebm(file.name)
                                           : LoadIvf(file));
    // An empty stream would crash DecodeNext and shift the frame positions
    // that DecodeAny inputs refer to.
    CHECK(!stream.frames.empty()) << file.name;
    CHECK(stream.config.codec() == file.codec) << file.name;
    auto& alpha_choices = library.alpha_choices[file.codec];
    if (alpha_choices.empty()) {
      // Choice 0: no alpha.
      alpha_choices.emplace_back();
    }
    alpha_choices.push_back(stream.frames[0].data);
    for (size_t f = 0; f < stream.frames.size(); ++f) {
      library.frames[file.codec].push_back({library.streams.size() - 1, f});
      if (!stream.frames[f].alpha.empty()) {
        alpha_choices.push_back(stream.frames[f].alpha);
      }
    }
  }
  return library;
}

const FrameLibrary& GetFrameLibrary() {
  static const base::NoDestructor<FrameLibrary> library(LoadFrameLibrary());
  return *library;
}

// Returns a frame header that makes the decoder output the picture in
// reference slot `slot` again, or an empty vector for VP8, which has no such
// header. libvpx and dav1d output the same FrameBufferPool buffer again, so
// two VideoFrames share one buffer.
std::vector<uint8_t> MakeShowExistingFrame(VideoCodec codec, uint8_t slot) {
  switch (codec) {
    case VideoCodec::kVP9:
      // VP9 spec 6.2: frame_marker (0b10), profile 0 (the re-shown picture
      // keeps the format it was decoded with), show_existing_frame (1),
      // frame_to_show_map_idx (3 bits).
      return {static_cast<uint8_t>(0b1000'1000 | slot)};
    case VideoCodec::kAV1:
      // AV1 spec 5.3 and 5.9: a temporal delimiter OBU (header 0x12, size 0),
      // then a frame header OBU (header 0x1a, size 1): show_existing_frame (1),
      // frame_to_show_map_idx (3 bits), trailing bits (a one, then zeros).
      // In streams whose sequence header asks for more fields here, such as
      // a frame ID, this header fails to decode.
      return {0x12, 0x00, 0x1a, 0x01,
              static_cast<uint8_t>(0b1000'1000 | (slot << 4))};
    default:
      return {};
  }
}

// Oracle --------------------------------------------------------------------

// Reads every byte of every plane, as a consumer copying the frame does. MSan
// reports uninitialized bytes only when they decide a branch or reach a system
// call, not when they're copied or hashed, so they're checked directly with
// MSAN_CHECK_MEM_IS_INITIALIZED.
void ReadFrame(const VideoFrame& frame) {
  for (size_t plane = 0; plane < VideoFrame::NumPlanes(frame.format());
       ++plane) {
    base::span<const uint8_t> data = frame.data_span(plane);
    MSAN_CHECK_MEM_IS_INITIALIZED(data.data(), data.size());
    size_t hash = base::FastHash(data);
    // Read the plane again the way libyuv does: from visible_data(), one
    // visible row at a time, stepping by stride(). If the frame's stride or
    // visible rectangle is wrong, these reads go outside the plane even
    // though data_span() above stayed inside it.
    const uint8_t* row = frame.visible_data(plane);
    const size_t row_bytes =
        base::checked_cast<size_t>(frame.GetVisibleRowBytes(plane));
    for (int y = 0; y < frame.GetVisibleRows(plane); ++y) {
      // SAFETY: none; whether these reads are in bounds is what is tested.
      auto row_data = UNSAFE_BUFFERS(base::span(row, row_bytes));
      hash ^= base::FastHash(row_data);
      row = UNSAFE_BUFFERS(row + frame.stride(plane));
    }
    base::debug::Alias(&hash);
  }
}

// Reads the first and last byte of every plane: enough for ASan to report a
// freed plane, and cheap enough to do for every held frame after every
// operation.
void TouchFrame(const VideoFrame& frame) {
  uint8_t sum = 0;
  for (size_t plane = 0; plane < VideoFrame::NumPlanes(frame.format());
       ++plane) {
    base::span<const uint8_t> data = frame.data_span(plane);
    if (!data.empty()) {
      sum ^= data.front() ^ data.back();
    }
  }
  base::debug::Alias(&sum);
}

// Operations ----------------------------------------------------------------
//
// An `alpha` field picks a decode's alpha side data. Even values attach what a
// well-formed file would: the frame's own demuxed alpha, if any, or for
// ShowExisting a copy of the same re-show header, so the alpha decoder re-shows
// its own reference picture. Odd values pick from FrameLibrary::alpha_choices,
// so that the alpha can differ from the picture in size, bit depth and
// subsampling. Dav1dVideoDecoder ignores alpha, so these fields do nothing for
// AV1.

// Decodes the next frame of the current stream, so the decoder's reference
// pictures build up as in normal playback.
struct DecodeNext {
  uint8_t alpha;
};

// Decodes any frame of the current codec, from any stream and in any order, as
// a page can through MSE or WebCodecs.
struct DecodeAny {
  uint8_t frame;
  uint8_t alpha;
};

// Outputs a reference picture again (VP9, AV1), so that two output frames
// share a pool buffer: the core of crbug.com/500066234.
struct ShowExisting {
  uint8_t slot;
  uint8_t alpha;
};

// Decodes an end-of-stream buffer, which flushes the decoder. DecoderStream
// sends one at a stream's end, WebCodecs on flush().
struct EndOfStream {};

// Calls Reset(). DecoderStream resets on a seek, WebCodecs on reset().
struct Reset {};

// Drops a held frame, as the renderer or page does when it is done with it.
// `index` picks the frame, modulo the number held.
struct ReleaseFrame {
  uint8_t index;
};

// Advances mock time. Whenever a frame using a FrameBufferPool buffer is
// destroyed, the pool frees buffers that have been unused for over 10 s.
struct AdvanceClock {
  uint8_t seconds;
};

// Switches to another stream's config while old frames are still held, by
// calling Initialize() again on the current decoder or, with `new_decoder`, on
// a new one. Production does this on a config change, on decoder fallback, and
// when a page starts a new pipeline or creates a new WebCodecs decoder.
// `declare_alpha` picks the config's alpha mode (kHasAlpha or kIsOpaque),
// whether or not the frames carry alpha side data. `bitstream_color_space`
// leaves the config's color space empty so the decoder takes it from the
// bitstream, as WebCodecs does when neither the page nor the codec string gives
// one.
struct SwitchStream {
  uint8_t stream;
  bool new_decoder;
  bool declare_alpha;
  bool bitstream_color_space;
};

// Makes FrameBufferPool allocations fail, through
// VpxVideoDecoder::force_allocation_error_for_testing(), until the next
// SwitchStream. VP9 only: VP8 doesn't use the pool, and Dav1dVideoDecoder has
// no such hook.
struct FailAllocations {};

using Op = std::variant<DecodeNext,
                        DecodeAny,
                        ShowExisting,
                        EndOfStream,
                        Reset,
                        ReleaseFrame,
                        AdvanceClock,
                        SwitchStream,
                        FailAllocations>;

auto AnyOp() {
  return fuzztest::VariantOf(
      fuzztest::Arbitrary<DecodeNext>(), fuzztest::Arbitrary<DecodeAny>(),
      fuzztest::StructOf<ShowExisting>(fuzztest::InRange<uint8_t>(0, 7),
                                       fuzztest::Arbitrary<uint8_t>()),
      fuzztest::Arbitrary<EndOfStream>(), fuzztest::Arbitrary<Reset>(),
      fuzztest::Arbitrary<ReleaseFrame>(),
      fuzztest::StructOf<AdvanceClock>(fuzztest::InRange<uint8_t>(1, 15)),
      fuzztest::Arbitrary<SwitchStream>(),
      fuzztest::Arbitrary<FailAllocations>());
}

// Driver --------------------------------------------------------------------

// Owns one decoder at a time and holds the frames that it and earlier decoders
// output. With --video-threads=1, both decoders decode on the calling thread
// and only post their callbacks, so RunUntilIdle() after each call finishes it
// before the next operation. That keeps one decode in flight at a time, within
// GetMaxDecodeRequests().
class DecoderDriver {
 public:
  // `task_environment` must be non-null and outlive the driver.
  explicit DecoderDriver(base::test::TaskEnvironment* task_environment)
      : task_environment_(*task_environment) {}

  DecoderDriver(const DecoderDriver&) = delete;
  DecoderDriver& operator=(const DecoderDriver&) = delete;

  ~DecoderDriver() {
    // Owners may destroy a decoder at any time (pipeline teardown, WebCodecs
    // close()). That shuts down its FrameBufferPool, and frames still held
    // must stay readable afterwards.
    decoder_.reset();
    for (const auto& frame : held_frames_) {
      ReadFrame(*frame);
    }
  }

  void Run(const std::vector<Op>& ops) {
    for (const Op& op : ops) {
      // With no decoder (none created yet, or the last one failed), skip the
      // operations that would call one.
      if (decoder_ || std::holds_alternative<SwitchStream>(op) ||
          std::holds_alternative<ReleaseFrame>(op) ||
          std::holds_alternative<AdvanceClock>(op)) {
        std::visit([this](const auto& alternative) { Apply(alternative); }, op);
      }
      // A renderer holds only a few frames, so drop the oldest beyond
      // kMaxHeldFrames. Doing it here rather than in OnFrameOutput() keeps
      // releases out of Decode(), which can run `output_cb` before returning.
      while (held_frames_.size() > kMaxHeldFrames) {
        Apply(ReleaseFrame{0});
      }
      for (const auto& frame : held_frames_) {
        TouchFrame(*frame);
      }
    }
  }

 private:
  void Apply(const DecodeNext& op) {
    const Stream& stream = library_->streams[next_.stream];
    const Frame& frame = stream.frames[next_.frame];
    // After the last frame, start again from the first, which is a keyframe.
    next_.frame = (next_.frame + 1) % stream.frames.size();
    DecodeData(frame.data, op.alpha, frame.alpha);
  }

  void Apply(const DecodeAny& op) {
    const std::vector<FrameRef>& frames = library_->frames.at(codec_);
    next_ = frames[op.frame % frames.size()];
    Apply(DecodeNext{op.alpha});
  }

  void Apply(const ShowExisting& op) {
    const std::vector<uint8_t> data = MakeShowExistingFrame(codec_, op.slot);
    if (!data.empty()) {
      DecodeData(data, op.alpha, /*own_alpha=*/data);
    }
  }

  void Apply(const EndOfStream&) { Decode(DecoderBuffer::CreateEOSBuffer()); }

  void Apply(const Reset&) { ResetDecoder(); }

  void Apply(const ReleaseFrame& op) {
    if (held_frames_.empty()) {
      return;
    }
    const auto frame = held_frames_.begin() + op.index % held_frames_.size();
    // A frame must stay valid until its last reference is dropped, so read it
    // in full just before dropping it.
    ReadFrame(**frame);
    held_frames_.erase(frame);
  }

  void Apply(const AdvanceClock& op) {
    task_environment_->AdvanceClock(base::Seconds(op.seconds));
  }

  void Apply(const SwitchStream& op) {
    const size_t index = op.stream % library_->streams.size();
    // Change only the alpha mode and color space of a copy of the demuxed
    // config. Initialize() leaves HDR metadata and level alone, so they stay.
    VideoDecoderConfig config = library_->streams[index].config;
    config.Initialize(config.codec(), config.profile(),
                      op.declare_alpha
                          ? VideoDecoderConfig::AlphaMode::kHasAlpha
                          : VideoDecoderConfig::AlphaMode::kIsOpaque,
                      op.bitstream_color_space ? VideoColorSpace()
                                               : config.color_space_info(),
                      config.video_transformation(), config.coded_size(),
                      config.visible_rect(), config.natural_size(),
                      config.extra_data(), config.encryption_scheme());
    // Try the current decoder first, as DecoderStream does with a new config
    // and WebCodecs does after every flush. Initialize() note 2: not while a
    // decode or reset is pending, which holds because each operation runs to
    // completion.
    if (!decoder_ || op.new_decoder || !Initialize(config)) {
      // DecoderSelector destroys a decoder that rejects a config.
      decoder_.reset();
      if (config.codec() == VideoCodec::kAV1) {
        decoder_ = std::make_unique<Dav1dVideoDecoder>(
            std::make_unique<NullMediaLog>());
      } else {
        decoder_ = std::make_unique<VpxVideoDecoder>();
      }
      if (!Initialize(config)) {
        decoder_.reset();
        return;
      }
    }
    codec_ = config.codec();
    next_ = {index, 0};
    // Initialize() note 1: reinitializing drops all buffered frames, so the
    // decoder is no longer flushed.
    flushed_ = false;
  }

  void Apply(const FailAllocations&) {
    if (codec_ == VideoCodec::kVP9) {
      static_cast<VpxVideoDecoder*>(decoder_.get())
          ->force_allocation_error_for_testing();
    }
  }

  void DecodeData(base::span<const uint8_t> data,
                  uint8_t alpha,
                  base::span<const uint8_t> own_alpha) {
    const auto& choices = library_->alpha_choices.at(codec_);
    const base::span<const uint8_t> alpha_data =
        alpha % 2 ? choices[(alpha / 2) % choices.size()] : own_alpha;
    auto buffer = DecoderBuffer::CopyFrom(data);
    buffer->set_timestamp(kFrameInterval * decode_count_++);
    if (!alpha_data.empty()) {
      buffer->WritableSideData().alpha_data =
          base::HeapArray<uint8_t>::CopiedFrom(alpha_data);
    }
    Decode(std::move(buffer));
  }

  void Decode(scoped_refptr<DecoderBuffer> buffer) {
    const bool end_of_stream = buffer->end_of_stream();
    // After a flush, DecoderStream calls Reset() (for a seek) before it sends
    // more data, though it may flush again first. WebCodecs reinitializes
    // instead, which SwitchStream covers.
    if (flushed_ && !end_of_stream) {
      ResetDecoder();
    }
    base::test::TestFuture<DecoderStatus> status;
    decoder_->Decode(std::move(buffer), status.GetCallback());
    // Decode(): `decode_cb` runs even if Decode() is never called again, so
    // running the posted tasks is enough to get it.
    task_environment_->RunUntilIdle();
    CHECK(status.IsReady());
    // DecodeCB: kAborted is not an error. After any other error,
    // video_decoder.h only asks for a reset, but callers give up on the
    // decoder: DecoderStream falls back to a new one or enters kStateError,
    // and WebCodecs' DecoderTemplate::OnDecodeDone() calls Shutdown(). Held
    // frames are kept and must stay valid.
    if (!status.Get().is_ok() &&
        status.Get().code() != DecoderStatus::Codes::kAborted) {
      decoder_.reset();
    }
    flushed_ |= end_of_stream;
  }

  bool Initialize(const VideoDecoderConfig& config) {
    base::test::TestFuture<DecoderStatus> status;
    decoder_->Initialize(config, /*low_delay=*/false, /*cdm_context=*/nullptr,
                         status.GetCallback(),
                         base::BindRepeating(&DecoderDriver::OnFrameOutput,
                                             base::Unretained(this)),
                         /*waiting_cb=*/base::DoNothing());
    // Initialize() note 3: no calls before `init_cb` has run.
    task_environment_->RunUntilIdle();
    CHECK(status.IsReady());
    return status.Get().is_ok();
  }

  void ResetDecoder() {
    base::test::TestFuture<void> done;
    decoder_->Reset(done.GetCallback());
    // Reset(): no calls before the closure has run.
    task_environment_->RunUntilIdle();
    CHECK(done.IsReady());
    flushed_ = false;
  }

  void OnFrameOutput(scoped_refptr<VideoFrame> frame) {
    ReadFrame(*frame);
    held_frames_.push_back(std::move(frame));
  }

  const raw_ref<base::test::TaskEnvironment> task_environment_;
  const raw_ref<const FrameLibrary> library_{GetFrameLibrary()};

  // Null until a SwitchStream succeeds, and again after a failed SwitchStream
  // or decode.
  std::unique_ptr<VideoDecoder> decoder_;
  VideoCodec codec_ = VideoCodec::kUnknown;
  FrameRef next_;         // The frame DecodeNext decodes.
  bool flushed_ = false;  // EOS decoded since the last Reset or Initialize.
  int decode_count_ = 0;

  std::vector<scoped_refptr<VideoFrame>> held_frames_;
};

// The fuzz test --------------------------------------------------------------

// FuzzTest creates one fixture for the whole fuzz test, so task_environment_
// and its thread pool are shared by all inputs. Each input gets a new driver.
class SoftwareVideoDecoderFuzzTest {
 public:
  void OperationsDoNotCrash(const std::vector<Op>& ops) {
    DecoderDriver(&task_environment_).Run(ops);
  }

 private:
  // Process-wide settings, set before task_environment_ starts its thread
  // pool and restored after it's destroyed. The log level must be set first:
  // a pool thread can log as it starts (SetThreadNiceFromType() logs when
  // setpriority() fails), so setting it later is a data race that TSan
  // reports. The --video-threads switch is read only on this thread, by
  // VideoDecoder::GetRecommendedThreadCount(); it's here so that both
  // settings are undone in one place.
  class ScopedProcessSettings {
   public:
    ScopedProcessSettings() {
      // One thread, unlike production: frame-threaded dav1d would hold
      // pictures across Decode() calls and output them at nondeterministic
      // times.
      command_line_.GetProcessCommandLine()->AppendSwitchASCII(
          switches::kVideoThreads, "1");
      // Mismatched alpha and re-shown frames make the decoders log errors.
      logging::SetMinLogLevel(logging::LOGGING_FATAL);
    }

   private:
    base::test::ScopedCommandLine command_line_;
    logging::ScopedLoggingSettings logging_settings_;
  };

  // Declared before task_environment_, so these settings are in place before
  // its thread pool starts and are restored only after the pool is gone.
  ScopedProcessSettings process_settings_;
  // Mock time, so that inputs can cross the pool's idle timeout.
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

// One generic seed per codec: decode a few frames, release one, reset.
std::vector<std::tuple<std::vector<Op>>> Seeds() {
  static_assert(kStreamFiles[1].name == "bear-vp8a.webm");
  static_assert(kStreamFiles[12].name == "bear-vp9a.webm");
  static_assert(kStreamFiles[19].name == "bear-av1.webm");
  auto seed = [](uint8_t stream, bool has_alpha) {
    return std::tuple(
        std::vector<Op>{SwitchStream{stream, /*new_decoder=*/true, has_alpha,
                                     /*bitstream_color_space=*/false},
                        DecodeNext{}, DecodeNext{}, DecodeNext{}, DecodeNext{},
                        ReleaseFrame{0}, Reset{}});
  };
  return {seed(1, true), seed(12, true), seed(19, false)};
}

FUZZ_TEST_F(SoftwareVideoDecoderFuzzTest, OperationsDoNotCrash)
    .WithDomains(fuzztest::VectorOf(AnyOp()).WithMaxSize(kMaxOps))
    .WithSeeds(Seeds);

}  // namespace
}  // namespace media

// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/formats/mp2t/mp2t_stream_parser.h"

#include <openssl/aes.h>
#include <openssl/evp.h>
#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/containers/span_reader.h"
#include "base/containers/span_writer.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/ref_counted.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_view_util.h"
#include "base/time/time.h"
#include "crypto/openssl_util.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/decoder_buffer.h"
#include "media/base/encryption_pattern.h"
#include "media/base/media_track.h"
#include "media/base/media_tracks.h"
#include "media/base/media_util.h"
#include "media/base/stream_parser.h"
#include "media/base/stream_parser_buffer.h"
#include "media/base/test_data_util.h"
#include "media/base/video_decoder_config.h"
#include "media/formats/mp2t/ts_packet.h"
#include "media/media_buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {
namespace mp2t {

namespace {

bool IsMonotonic(const StreamParser::BufferQueue& buffers) {
  if (buffers.empty())
    return true;

  StreamParser::BufferQueue::const_iterator it1 = buffers.begin();
  StreamParser::BufferQueue::const_iterator it2 = ++it1;
  for ( ; it2 != buffers.end(); ++it1, ++it2) {
    if ((*it2)->GetDecodeTimestamp() < (*it1)->GetDecodeTimestamp())
      return false;
  }
  return true;
}

bool IsAlmostEqual(DecodeTimestamp t0, DecodeTimestamp t1) {
  base::TimeDelta kMaxDeviation = base::Milliseconds(5);
  base::TimeDelta diff = t1 - t0;
  return (diff >= -kMaxDeviation && diff <= kMaxDeviation);
}

class ScopedCipherCTX {
 public:
  explicit ScopedCipherCTX() { EVP_CIPHER_CTX_init(&ctx_); }
  ~ScopedCipherCTX() {
    EVP_CIPHER_CTX_cleanup(&ctx_);
    crypto::ClearOpenSSLERRStack(FROM_HERE);
  }
  EVP_CIPHER_CTX* get() { return &ctx_; }

 private:
  EVP_CIPHER_CTX ctx_;
};

std::string DecryptSampleAES(const std::string& key,
                             const std::string& iv,
                             base::span<const uint8_t> input,
                             bool has_pattern) {
  EXPECT_EQ(input.size() % 16, 0u);
  std::string result;
  const EVP_CIPHER* cipher = EVP_aes_128_cbc();
  ScopedCipherCTX ctx;
  EXPECT_EQ(EVP_CipherInit_ex(ctx.get(), cipher, nullptr,
                              reinterpret_cast<const uint8_t*>(key.data()),
                              reinterpret_cast<const uint8_t*>(iv.data()), 0),
            1);
  EVP_CIPHER_CTX_set_padding(ctx.get(), 0);
  auto output = base::HeapArray<char>::Uninit(input.size());

  base::SpanReader input_reader(input);
  base::SpanWriter output_writer(base::as_writable_byte_span(output));
  while (input_reader.remaining()) {
    int unused;
    size_t amount_to_decrypt = has_pattern ? 16UL : output_writer.remaining();
    EXPECT_EQ(amount_to_decrypt % 16UL, 0UL);
    EXPECT_EQ(EVP_CipherUpdate(ctx.get(), output_writer.remaining_span().data(),
                               &unused, input_reader.remaining_span().data(),
                               amount_to_decrypt),
              1);
    input_reader.Skip(amount_to_decrypt);
    if (input_reader.remaining()) {
      output_writer.Skip(amount_to_decrypt);
      size_t amount_to_skip = 144UL;  // Skip 9 blocks.
      if (amount_to_skip > input_reader.remaining()) {
        amount_to_skip = input_reader.remaining();
      }
      output_writer.Write(input_reader.Read(amount_to_skip).value());
    }
  }

  result.assign(output.begin(), output.end());
  return result;
}

// We only support AES-CBC at this time.
// For the purpose of these tests, the key id is also used as the actual key.
std::string DecryptBuffer(const StreamParserBuffer& buffer,
                          EncryptionScheme scheme) {
  EXPECT_EQ(scheme, EncryptionScheme::kCbcs);

  // Audio streams use whole block full sample encryption (so pattern = {0,0}),
  // so only the video stream uses pattern decryption. |has_pattern| is only
  // used by DecryptSampleAES(), which assumes a {1,9} pattern if
  // |has_pattern| = true.
  bool has_pattern = buffer.decrypt_config()->encryption_pattern() ==
                     EncryptionPattern::Create(1, 9);

  std::string key;
  EXPECT_TRUE(
      LookupTestKeyString(buffer.decrypt_config()->key_id(), false, &key));
  std::string iv = buffer.decrypt_config()->iv();
  EXPECT_EQ(key.size(), 16UL);
  EXPECT_EQ(iv.size(), 16UL);
  std::string result;
  const DecryptConfig* decrypt_config = buffer.decrypt_config();
  base::SpanReader input_reader(base::as_byte_span(buffer));
  for (const auto& subsample : decrypt_config->subsamples()) {
    result +=
        base::as_string_view(input_reader.Read(subsample.clear_bytes).value());
    result += DecryptSampleAES(
        key, iv, input_reader.Read(subsample.cypher_bytes).value(),
        has_pattern);
  }
  return result;
}

std::array<uint8_t, TsPacket::kPacketSize> MakeTsPacket(
    uint16_t pid,
    bool payload_unit_start_indicator,
    uint8_t continuity_counter,
    base::span<const uint8_t> payload) {
  CHECK_LE(payload.size(), TsPacket::kPacketSize - 4);
  std::array<uint8_t, TsPacket::kPacketSize> packet;
  packet.fill(0xff);
  packet[0] = 0x47;
  packet[1] = (payload_unit_start_indicator ? 0x40 : 0x00) |
              static_cast<uint8_t>((pid >> 8) & 0x1f);
  packet[2] = static_cast<uint8_t>(pid & 0xff);

  if (payload.empty()) {
    packet[3] = 0x20 | (continuity_counter & 0x0f);
    packet[4] = 183;
    packet[5] = 0x00;
    return packet;
  }

  if (payload.size() == TsPacket::kPacketSize - 4) {
    packet[3] = 0x10 | (continuity_counter & 0x0f);
    base::span(packet).subspan<4>().copy_from(payload);
    return packet;
  }

  packet[3] = 0x30 | (continuity_counter & 0x0f);
  const size_t adaptation_field_length =
      TsPacket::kPacketSize - 5 - payload.size();
  packet[4] = static_cast<uint8_t>(adaptation_field_length);
  if (adaptation_field_length > 0) {
    packet[5] = 0x00;
  }
  base::span(packet).last(payload.size()).copy_from(payload);
  return packet;
}

}  // namespace

class Mp2tStreamParserTest : public testing::Test {
 public:
  Mp2tStreamParserTest()
      : segment_count_(0),
        config_count_(0),
        audio_frame_count_(0),
        video_frame_count_(0),
        has_audio_(true),
        has_video_(true),
        audio_min_dts_(kNoDecodeTimestamp),
        audio_max_dts_(kNoDecodeTimestamp),
        video_min_dts_(kNoDecodeTimestamp),
        video_max_dts_(kNoDecodeTimestamp),
        audio_track_id_(0),
        video_track_id_(0),
        current_audio_config_(),
        current_video_config_(),
        capture_buffers(false) {
    CreateStrictParser();
  }

 protected:
  NullMediaLog media_log_;
  std::unique_ptr<Mp2tStreamParser> parser_;
  int segment_count_;
  int config_count_;
  int audio_frame_count_;
  int video_frame_count_;
  bool has_audio_;
  bool has_video_;
  DecodeTimestamp audio_min_dts_;
  DecodeTimestamp audio_max_dts_;
  DecodeTimestamp video_min_dts_;
  DecodeTimestamp video_max_dts_;
  StreamParser::TrackId audio_track_id_;
  StreamParser::TrackId video_track_id_;

  AudioDecoderConfig current_audio_config_;
  VideoDecoderConfig current_video_config_;
  std::vector<scoped_refptr<StreamParserBuffer>> audio_buffer_capture_;
  std::vector<scoped_refptr<StreamParserBuffer>> video_buffer_capture_;
  bool capture_buffers;
  bool fail_new_buffers_ = false;
  int failed_new_buffers_calls_ = 0;

  void CreateNonStrictParser() {
    bool has_sbr = false;
    parser_ = std::make_unique<Mp2tStreamParser>(std::nullopt, has_sbr);
  }

  void CreateStrictParser() {
    bool has_sbr = false;
    const std::string codecs[] = {"avc1.64001e", "mp3", "aac"};
    parser_ = std::make_unique<Mp2tStreamParser>(codecs, has_sbr);
  }

  void ResetStats() {
    segment_count_ = 0;
    config_count_ = 0;
    audio_frame_count_ = 0;
    video_frame_count_ = 0;
    audio_min_dts_ = kNoDecodeTimestamp;
    audio_max_dts_ = kNoDecodeTimestamp;
    video_min_dts_ = kNoDecodeTimestamp;
    video_max_dts_ = kNoDecodeTimestamp;
  }

  // Note this is similar to a StreamParserTestBase method, so may benefit from
  // utility method or inheritance if they don't diverge.
  bool AppendAllDataThenParseInPieces(base::span<const uint8_t> data,
                                      size_t piece_size) {
    if (!parser_->AppendToParseBuffer(data)) {
      return false;
    }

    // Also verify that the expected number of pieces is needed to fully parse
    // `data`.
    size_t expected_remaining_data = data.size();
    bool has_more_data = true;

    // A zero-length append still needs a single iteration of parse.
    while (has_more_data) {
      StreamParser::ParseStatus parse_result = parser_->Parse(piece_size);
      if (parse_result == StreamParser::ParseStatus::kFailed) {
        return false;
      }

      has_more_data =
          parse_result == StreamParser::ParseStatus::kSuccessHasMoreData;

      EXPECT_EQ(piece_size < expected_remaining_data, has_more_data);

      if (has_more_data) {
        expected_remaining_data -= piece_size;
      } else {
        EXPECT_EQ(parse_result, StreamParser::ParseStatus::kSuccess);
      }
    }

    return true;
  }

  void OnInit(const StreamParser::InitParameters& params) {
    DVLOG(1) << "OnInit: dur=" << params.duration.InMilliseconds();
  }

  bool OnNewConfig(std::unique_ptr<MediaTracks> tracks) {
    DVLOG(1) << "OnNewConfig: got " << tracks->tracks().size() << " tracks";
    size_t audio_track_count = 0;
    size_t video_track_count = 0;
    for (const auto& track : tracks->tracks()) {
      const auto& track_id = track->stream_id();
      if (track->type() == MediaTrack::Type::kAudio) {
        audio_track_id_ = track_id;
        audio_track_count++;
        EXPECT_TRUE(tracks->getAudioConfig(track_id).IsValidConfig());
        current_audio_config_ = tracks->getAudioConfig(track_id);
      } else if (track->type() == MediaTrack::Type::kVideo) {
        video_track_id_ = track_id;
        video_track_count++;
        EXPECT_TRUE(tracks->getVideoConfig(track_id).IsValidConfig());
        current_video_config_ = tracks->getVideoConfig(track_id);
      } else {
        // Unexpected track type.
        LOG(ERROR) << "Unexpected track type "
                   << std::to_underlying(track->type());
        EXPECT_TRUE(false);
      }
    }
    EXPECT_EQ(has_audio_, audio_track_count > 0);
    EXPECT_EQ(has_video_, video_track_count > 0);
    EXPECT_EQ(tracks->GetAudioConfigs().size(), audio_track_count);
    EXPECT_EQ(tracks->GetVideoConfigs().size(), video_track_count);
    config_count_++;
    return true;
  }

  void CaptureVideoBuffers(const StreamParser::BufferQueue& video_buffers) {
    for (const auto& buffer : video_buffers) {
      video_buffer_capture_.push_back(buffer);
    }
  }

  void CaptureAudioBuffers(const StreamParser::BufferQueue& audio_buffers) {
    for (const auto& buffer : audio_buffers) {
      audio_buffer_capture_.push_back(buffer);
    }
  }

  bool OnNewBuffers(const StreamParser::BufferQueueMap& buffer_queue_map) {
    if (fail_new_buffers_) {
      ++failed_new_buffers_calls_;
      return false;
    }
    EXPECT_GT(config_count_, 0);
    // Ensure that track ids are properly assigned on all emitted buffers.
    for (const auto& [track_id, buffer] : buffer_queue_map) {
      DVLOG(3) << "Buffers for track_id=" << track_id;
      for (const auto& buf : buffer) {
        DVLOG(3) << "  track_id=" << buf->track_id() << ", size=" << buf->size()
                 << ", pts=" << buf->timestamp().InSecondsF()
                 << ", dts=" << buf->GetDecodeTimestamp().InSecondsF()
                 << ", dur=" << buf->duration().InSecondsF();
        EXPECT_EQ(track_id, buf->track_id());
      }
    }

    const StreamParser::BufferQueue empty_buffers;
    const auto& itr_audio = buffer_queue_map.find(audio_track_id_);
    const StreamParser::BufferQueue& audio_buffers =
        (itr_audio == buffer_queue_map.end()) ? empty_buffers
                                              : itr_audio->second;

    const auto& itr_video = buffer_queue_map.find(video_track_id_);
    const StreamParser::BufferQueue& video_buffers =
        (itr_video == buffer_queue_map.end()) ? empty_buffers
                                              : itr_video->second;

    if (capture_buffers) {
      CaptureVideoBuffers(video_buffers);
      CaptureAudioBuffers(audio_buffers);
    }

    // Verify monotonicity.
    if (!IsMonotonic(video_buffers))
      return false;
    if (!IsMonotonic(audio_buffers))
      return false;

    if (!video_buffers.empty()) {
      DecodeTimestamp first_dts = video_buffers.front()->GetDecodeTimestamp();
      DecodeTimestamp last_dts = video_buffers.back()->GetDecodeTimestamp();
      if (video_max_dts_ != kNoDecodeTimestamp && first_dts < video_max_dts_)
        return false;
      if (video_min_dts_ == kNoDecodeTimestamp)
        video_min_dts_ = first_dts;
      video_max_dts_ = last_dts;
    }
    if (!audio_buffers.empty()) {
      DecodeTimestamp first_dts = audio_buffers.front()->GetDecodeTimestamp();
      DecodeTimestamp last_dts = audio_buffers.back()->GetDecodeTimestamp();
      if (audio_max_dts_ != kNoDecodeTimestamp && first_dts < audio_max_dts_)
        return false;
      if (audio_min_dts_ == kNoDecodeTimestamp)
        audio_min_dts_ = first_dts;
      audio_max_dts_ = last_dts;
    }

    audio_frame_count_ += audio_buffers.size();
    video_frame_count_ += video_buffers.size();
    return true;
  }

  void OnKeyNeeded(EmeInitDataType type,
                   const std::vector<uint8_t>& init_data) {}

  void OnNewSegment() {
    DVLOG(1) << "OnNewSegment";
    segment_count_++;
  }

  void OnEndOfSegment() {
    LOG(ERROR) << "OnEndOfSegment not expected in the Mpeg2 TS parser";
    EXPECT_TRUE(false);
  }

  void InitializeParser() {
    parser_->Init(
        base::BindOnce(&Mp2tStreamParserTest::OnInit, base::Unretained(this)),
        base::BindRepeating(&Mp2tStreamParserTest::OnNewConfig,
                            base::Unretained(this)),
        base::BindRepeating(&Mp2tStreamParserTest::OnNewBuffers,
                            base::Unretained(this)),
        base::BindRepeating(&Mp2tStreamParserTest::OnKeyNeeded,
                            base::Unretained(this)),
        base::BindRepeating(&Mp2tStreamParserTest::OnNewSegment,
                            base::Unretained(this)),
        base::BindRepeating(&Mp2tStreamParserTest::OnEndOfSegment,
                            base::Unretained(this)),
        &media_log_);
  }

  // Note this is also similar to a StreamParserTestBase method.
  bool ParseMpeg2TsFile(const std::string& filename, int append_bytes) {
    CHECK_GE(append_bytes, 0);
    scoped_refptr<DecoderBuffer> buffer = ReadTestDataFile(filename);

    size_t start = 0;
    size_t end = buffer->size();
    do {
      size_t chunk_size = std::min(static_cast<size_t>(append_bytes),
                                   static_cast<size_t>(end - start));
      // Attempt to incrementally parse each appended chunk to test out the
      // parser's internal management of input queue and pending data bytes.
      EXPECT_TRUE(AppendAllDataThenParseInPieces(
          (*buffer).subspan(start, chunk_size),
          (chunk_size > 7) ? (chunk_size - 7) : chunk_size));
      start += chunk_size;
    } while (start < end);

    return true;
  }
};

TEST_F(Mp2tStreamParserTest, NonStrictCodecChecking) {
  CreateNonStrictParser();
  InitializeParser();
  ParseMpeg2TsFile("bear-1280x720.ts", 17);
  parser_->Flush();
  EXPECT_EQ(audio_frame_count_, 119);
  EXPECT_EQ(video_frame_count_, 82);

  // This stream has no mid-stream configuration change.
  EXPECT_EQ(config_count_, 1);
  EXPECT_EQ(segment_count_, 1);
  CreateStrictParser();
}

TEST_F(Mp2tStreamParserTest, UnalignedAppend17) {
  // Test small, non-segment-aligned appends.
  InitializeParser();
  ParseMpeg2TsFile("bear-1280x720.ts", 17);
  parser_->Flush();
  EXPECT_EQ(audio_frame_count_, 119);
  EXPECT_EQ(video_frame_count_, 82);

  // This stream has no mid-stream configuration change.
  EXPECT_EQ(config_count_, 1);
  EXPECT_EQ(segment_count_, 1);
}

TEST_F(Mp2tStreamParserTest, UnalignedAppend512) {
  // Test small, non-segment-aligned appends.
  InitializeParser();
  ParseMpeg2TsFile("bear-1280x720.ts", 512);
  parser_->Flush();
  EXPECT_EQ(audio_frame_count_, 119);
  EXPECT_EQ(video_frame_count_, 82);

  // This stream has no mid-stream configuration change.
  EXPECT_EQ(config_count_, 1);
  EXPECT_EQ(segment_count_, 1);
}

TEST_F(Mp2tStreamParserTest, AppendAfterFlush512) {
  InitializeParser();
  ParseMpeg2TsFile("bear-1280x720.ts", 512);
  parser_->Flush();
  EXPECT_EQ(audio_frame_count_, 119);
  EXPECT_EQ(video_frame_count_, 82);
  EXPECT_EQ(config_count_, 1);
  EXPECT_EQ(segment_count_, 1);

  ResetStats();
  ParseMpeg2TsFile("bear-1280x720.ts", 512);
  parser_->Flush();
  EXPECT_EQ(audio_frame_count_, 119);
  EXPECT_EQ(video_frame_count_, 82);
  EXPECT_EQ(config_count_, 1);
  EXPECT_EQ(segment_count_, 1);
}

TEST_F(Mp2tStreamParserTest, TimestampWrapAround) {
  // "bear-1280x720_ptswraparound.ts" has been transcoded
  // from bear-1280x720.mp4 by applying a time offset of 95442s
  // (close to 2^33 / 90000) which results in timestamps wrap around
  // in the Mpeg2 TS stream.
  InitializeParser();
  ParseMpeg2TsFile("bear-1280x720_ptswraparound.ts", 512);
  parser_->Flush();
  EXPECT_EQ(video_frame_count_, 82);

  EXPECT_TRUE(IsAlmostEqual(video_min_dts_,
                            DecodeTimestamp::FromSecondsD(95443.376)));
  EXPECT_TRUE(IsAlmostEqual(video_max_dts_,
                            DecodeTimestamp::FromSecondsD(95446.079)));

  // Note: for audio, AdtsStreamParser considers only the PTS (which is then
  // used as the DTS).
  // TODO(damienv): most of the time, audio streams just have PTS. Here, only
  // the first PES packet has a DTS, all the other PES packets have PTS only.
  // Reconsider the expected value for |audio_min_dts_| if DTS are used as part
  // of the ADTS stream parser.
  //
  // Note: the last pts for audio is 95445.931 but this PES packet includes
  // 9 ADTS frames with 1 AAC frame in each ADTS frame.
  // So the PTS of the last AAC frame is:
  // 95445.931 + 8 * (1024 / 44100) = 95446.117
  EXPECT_TRUE(IsAlmostEqual(audio_min_dts_,
                            DecodeTimestamp::FromSecondsD(95443.400)));
  EXPECT_TRUE(IsAlmostEqual(audio_max_dts_,
                            DecodeTimestamp::FromSecondsD(95446.117)));
}

TEST_F(Mp2tStreamParserTest, AudioInPrivateStream1) {
  // Test small, non-segment-aligned appends.
  InitializeParser();
  has_video_ = false;
  ParseMpeg2TsFile("bear_adts_in_private_stream_1.ts", 512);
  parser_->Flush();
  EXPECT_EQ(audio_frame_count_, 40);
  EXPECT_EQ(video_frame_count_, 0);
  // This stream has no mid-stream configuration change.
  EXPECT_EQ(config_count_, 1);
  EXPECT_EQ(segment_count_, 1);
}

// Checks the allowed_codecs argument filters streams using disallowed codecs.
TEST_F(Mp2tStreamParserTest, DisableAudioStream) {
  // Reset the parser with no audio codec allowed.
  const std::string codecs[] = {"avc1.64001e"};
  parser_ = std::make_unique<Mp2tStreamParser>(codecs, true);
  has_audio_ = false;

  InitializeParser();
  ParseMpeg2TsFile("bear-1280x720.ts", 512);
  parser_->Flush();
  EXPECT_EQ(audio_frame_count_, 0);
  EXPECT_EQ(video_frame_count_, 82);

  // There should be a single configuration, with no audio.
  EXPECT_EQ(config_count_, 1);
}

TEST_F(Mp2tStreamParserTest, HLSSampleAES) {
  std::vector<std::string> decrypted_video_buffers;
  std::vector<std::string> decrypted_audio_buffers;
  InitializeParser();
  capture_buffers = true;
  ParseMpeg2TsFile("bear-1280x720-hls-sample-aes.ts", 2048);
  parser_->Flush();
  EncryptionScheme video_encryption_scheme =
      current_video_config_.encryption_scheme();
  EXPECT_NE(video_encryption_scheme, EncryptionScheme::kUnencrypted);
  for (const auto& buffer : video_buffer_capture_) {
    std::string decrypted_video_buffer =
        DecryptBuffer(*buffer.get(), video_encryption_scheme);
    decrypted_video_buffers.push_back(decrypted_video_buffer);
  }
  EncryptionScheme audio_encryption_scheme =
      current_audio_config_.encryption_scheme();
  EXPECT_NE(audio_encryption_scheme, EncryptionScheme::kUnencrypted);
  for (const auto& buffer : audio_buffer_capture_) {
    std::string decrypted_audio_buffer =
        DecryptBuffer(*buffer.get(), audio_encryption_scheme);
    decrypted_audio_buffers.push_back(decrypted_audio_buffer);
  }

  const std::string codecs[] = {"avc1.64001e", "mp3", "aac"};
  parser_ = std::make_unique<Mp2tStreamParser>(codecs, false);
  ResetStats();
  InitializeParser();
  video_buffer_capture_.clear();
  audio_buffer_capture_.clear();
  ParseMpeg2TsFile("bear-1280x720-hls.ts", 2048);
  parser_->Flush();
  video_encryption_scheme = current_video_config_.encryption_scheme();
  EXPECT_EQ(video_encryption_scheme, EncryptionScheme::kUnencrypted);
  // Skip the last buffer, which may be truncated.
  for (size_t i = 0; i + 1 < video_buffer_capture_.size(); i++) {
    const auto& buffer = video_buffer_capture_[i];
    std::string unencrypted_video_buffer((*buffer).begin(), (*buffer).end());
    EXPECT_EQ(decrypted_video_buffers[i], unencrypted_video_buffer);
  }
  audio_encryption_scheme = current_audio_config_.encryption_scheme();
  EXPECT_EQ(audio_encryption_scheme, EncryptionScheme::kUnencrypted);
  for (size_t i = 0; i + 1 < audio_buffer_capture_.size(); i++) {
    const auto& buffer = audio_buffer_capture_[i];
    std::string unencrypted_audio_buffer((*buffer).begin(), (*buffer).end());
    EXPECT_EQ(decrypted_audio_buffers[i], unencrypted_audio_buffer);
  }
}

TEST_F(Mp2tStreamParserTest, PrepareForHLSSampleAES) {
  InitializeParser();
  ParseMpeg2TsFile("bear-1280x720-hls-with-CAT.bin", 2048);
  parser_->Flush();
  EncryptionScheme video_encryption_scheme =
      current_video_config_.encryption_scheme();
  EXPECT_NE(video_encryption_scheme, EncryptionScheme::kUnencrypted);
  EncryptionScheme audio_encryption_scheme =
      current_audio_config_.encryption_scheme();
  EXPECT_NE(audio_encryption_scheme, EncryptionScheme::kUnencrypted);
}

TEST_F(Mp2tStreamParserTest, MultipleSPSPPSBeforeSlice) {
  InitializeParser();
  ParseMpeg2TsFile("extra-nalu.ts", 2048);
  parser_->Flush();
}

TEST_F(Mp2tStreamParserTest, HasUnparsedData) {
  InitializeParser();
  scoped_refptr<DecoderBuffer> buffer = ReadTestDataFile("bear-1280x720.ts");
  base::span<const uint8_t> ts_bytes(*buffer);

  // Complete stream with explicit PES packet lengths.
  EXPECT_TRUE(AppendAllDataThenParseInPieces(ts_bytes, 2048));
  EXPECT_FALSE(parser_->HasUnparsedData());

  // Complete HLS stream ending with an unbounded (`pes_packet_length == 0`)
  // video PES packet.
  parser_->Flush();
  scoped_refptr<DecoderBuffer> hls_buffer =
      ReadTestDataFile("bear-1280x720-hls.ts");
  base::span<const uint8_t> hls_bytes(*hls_buffer);
  EXPECT_TRUE(AppendAllDataThenParseInPieces(hls_bytes, 2048));
  EXPECT_FALSE(parser_->HasUnparsedData());

  // Sub-packet (< 188 bytes) append leaves partial TS packet bytes queued.
  parser_->Flush();
  EXPECT_TRUE(AppendAllDataThenParseInPieces(ts_bytes.first(100u), 2048));
  EXPECT_TRUE(parser_->HasUnparsedData());
  parser_->Flush();
  EXPECT_FALSE(parser_->HasUnparsedData());

  // 188-byte-aligned PAT packet declaring a section_length (255) that spans
  // into a continuation packet.
  const uint8_t kSplitPatHeader[] = {0x00, 0x00, 0xb0, 0xff, 0x00, 0x01};
  auto split_pat_pkt =
      MakeTsPacket(/*pid=*/0x0000, /*pusi=*/true, /*cc=*/0, kSplitPatHeader);
  EXPECT_TRUE(AppendAllDataThenParseInPieces(split_pat_pkt, 2048));
  EXPECT_TRUE(parser_->HasUnparsedData());
  parser_->Flush();
  EXPECT_FALSE(parser_->HasUnparsedData());

  // 188-byte-aligned PAT packet carrying only a 1-byte pointer_field (`0x00`)
  // after adaptation stuffing, leaving `psi_byte_queue_` empty while waiting
  // for the section header in the next packet.
  const uint8_t kPointerOnlyPayload[] = {0x00};
  auto pointer_only_pat_pkt = MakeTsPacket(/*pid=*/0x0000, /*pusi=*/true,
                                           /*cc=*/0, kPointerOnlyPayload);
  EXPECT_TRUE(AppendAllDataThenParseInPieces(pointer_only_pat_pkt, 2048));
  EXPECT_TRUE(parser_->HasUnparsedData());
  parser_->Flush();
  EXPECT_FALSE(parser_->HasUnparsedData());

  // In `bear-1280x720-hls.ts`, the first two TS packets are a complete PAT and
  // PMT registering video PID 0x0101.
  constexpr uint16_t kHlsVideoPid = 0x0101;
  const base::span<const uint8_t> pat_and_pmt =
      hls_bytes.first(2 * TsPacket::kPacketSize);
  EXPECT_TRUE(AppendAllDataThenParseInPieces(pat_and_pmt, 2048));
  EXPECT_FALSE(parser_->HasUnparsedData());

  // 188-byte-aligned PUSI=1 packet on video PID with an empty payload
  // (adaptation-only) leaves the PES parser awaiting its header.
  auto empty_pusi_pes_pkt = MakeTsPacket(kHlsVideoPid, /*pusi=*/true, /*cc=*/0,
                                         base::span<const uint8_t>());
  EXPECT_TRUE(AppendAllDataThenParseInPieces(empty_pusi_pes_pkt, 2048));
  EXPECT_TRUE(parser_->HasUnparsedData());
  parser_->Flush();

  // 188-byte-aligned truncated PES header (< 9 bytes) on video PID.
  EXPECT_TRUE(AppendAllDataThenParseInPieces(pat_and_pmt, 2048));
  const uint8_t kTruncatedPesHeader[] = {0x00, 0x00, 0x01, 0xe0,
                                         0x00, 0x00, 0x80, 0x80};
  auto truncated_pes_pkt =
      MakeTsPacket(kHlsVideoPid, /*pusi=*/true, /*cc=*/0, kTruncatedPesHeader);
  EXPECT_TRUE(AppendAllDataThenParseInPieces(truncated_pes_pkt, 2048));
  EXPECT_TRUE(parser_->HasUnparsedData());
  parser_->Flush();

  // 188-byte-aligned unbounded PES header with `pes_header_data_length` (5)
  // truncated mid-PTS.
  EXPECT_TRUE(AppendAllDataThenParseInPieces(pat_and_pmt, 2048));
  const uint8_t kTruncatedPtsPesHeader[] = {0x00, 0x00, 0x01, 0xe0, 0x00,
                                            0x00, 0x80, 0x80, 0x05, 0x21};
  auto truncated_pts_pkt = MakeTsPacket(kHlsVideoPid, /*pusi=*/true, /*cc=*/0,
                                        kTruncatedPtsPesHeader);
  EXPECT_TRUE(AppendAllDataThenParseInPieces(truncated_pts_pkt, 2048));
  EXPECT_TRUE(parser_->HasUnparsedData());
  parser_->Flush();

  // 188-byte-aligned unbounded video PES header with 0 ES payload bytes.
  EXPECT_TRUE(AppendAllDataThenParseInPieces(pat_and_pmt, 2048));
  const uint8_t kHeaderOnlyVideoPes[] = {0x00, 0x00, 0x01, 0xe0, 0x00,
                                         0x00, 0x80, 0x00, 0x00};
  auto header_only_pes_pkt =
      MakeTsPacket(kHlsVideoPid, /*pusi=*/true, /*cc=*/0, kHeaderOnlyVideoPes);
  EXPECT_TRUE(AppendAllDataThenParseInPieces(header_only_pes_pkt, 2048));
  EXPECT_TRUE(parser_->HasUnparsedData());
  parser_->Flush();

  // 188-byte-aligned unbounded PES packet with a non-video stream_id (0xbe).
  EXPECT_TRUE(AppendAllDataThenParseInPieces(pat_and_pmt, 2048));
  const uint8_t kNonVideoUnboundedPes[] = {0x00, 0x00, 0x01, 0xbe, 0x00,
                                           0x00, 0x80, 0x00, 0x00, 0xff};
  auto non_video_pes_pkt = MakeTsPacket(kHlsVideoPid, /*pusi=*/true, /*cc=*/0,
                                        kNonVideoUnboundedPes);
  EXPECT_TRUE(AppendAllDataThenParseInPieces(non_video_pes_pkt, 2048));
  EXPECT_TRUE(parser_->HasUnparsedData());
  parser_->Flush();

  // 188-byte-aligned bounded PES packet truncated before `pes_packet_length`
  // bytes arrive (first 4 TS packets of `bear-1280x720.ts`).
  EXPECT_TRUE(AppendAllDataThenParseInPieces(
      ts_bytes.first(4 * TsPacket::kPacketSize), 2048));
  EXPECT_TRUE(parser_->HasUnparsedData());
  parser_->Flush();
  EXPECT_FALSE(parser_->HasUnparsedData());
}

TEST_F(Mp2tStreamParserTest, MarkEndOfStreamFailureDropsRemainingBuffers) {
  CreateNonStrictParser();
  InitializeParser();

  scoped_refptr<DecoderBuffer> data =
      ReadTestDataFile("hls/hls_last_segment.ts");
  ASSERT_TRUE(AppendAllDataThenParseInPieces(base::span(*data), 2048));

  // Force NewBuffersCB to fail when MarkEndOfStream() flushes trapped frames.
  fail_new_buffers_ = true;
  EXPECT_FALSE(parser_->MarkEndOfStream());
  EXPECT_EQ(failed_new_buffers_calls_, 1);

  // Subsequent MarkEndOfStream() or Flush() calls must not re-emit the buffers
  // that were already passed to NewBuffersCB.
  int post_failure_frames = video_frame_count_ + audio_frame_count_;
  fail_new_buffers_ = false;
  EXPECT_TRUE(parser_->MarkEndOfStream());
  parser_->Flush();
  EXPECT_EQ(video_frame_count_ + audio_frame_count_, post_failure_frames);
}

TEST_F(Mp2tStreamParserTest, EmitFailurePreservesUnsentMidStreamConfig) {
  CreateNonStrictParser();
  InitializeParser();

  scoped_refptr<DecoderBuffer> first = ReadTestDataFile("bear-1280x720.ts");
  scoped_refptr<DecoderBuffer> second = ReadTestDataFile("hls/bear0.ts");

  // Parse the beginning of bear-1280x720.ts (1280x720 H264 + AAC on PIDs
  // 0x100/0x101) so the parser is initialized with its first config sent.
  const size_t split =
      (first->size() / 2 / TsPacket::kPacketSize) * TsPacket::kPacketSize;
  ASSERT_TRUE(
      AppendAllDataThenParseInPieces(base::span(*first).first(split), 2048));
  ASSERT_EQ(config_count_, 1);

  // Concatenate the remainder of bear-1280x720.ts and hls/bear0.ts (320x180
  // H264 + AAC on the same PIDs 0x100/0x101) into one Parse() call so
  // buffer_queue_chain_ holds both buffers for the already-sent config and a
  // trailing unsent mid-stream config change.
  std::vector<uint8_t> combined;
  auto first_tail = base::span(*first).subspan(split);
  auto second_span = base::span(*second);
  combined.reserve(first_tail.size() + second_span.size());
  combined.insert(combined.end(), first_tail.begin(), first_tail.end());
  combined.insert(combined.end(), second_span.begin(), second_span.end());

  fail_new_buffers_ = true;
  ASSERT_TRUE(parser_->AppendToParseBuffer(combined));
  EXPECT_EQ(parser_->Parse(static_cast<int>(combined.size())),
            StreamParser::ParseStatus::kFailed);
  EXPECT_EQ(failed_new_buffers_calls_, 1);
  EXPECT_EQ(config_count_, 1);

  // Flush() flushes trapped frames for the newer (unsent) config into the
  // trailing entry of buffer_queue_chain_ and must drop them rather than
  // emitting them without having sent their config.
  int post_failure_frames = video_frame_count_ + audio_frame_count_;
  fail_new_buffers_ = false;
  parser_->Flush();
  EXPECT_EQ(config_count_, 1);
  EXPECT_EQ(video_frame_count_ + audio_frame_count_, post_failure_frames);
}

}  // namespace mp2t
}  // namespace media

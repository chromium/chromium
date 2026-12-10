// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/formats/webm/webm_cluster_parser.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_span.h"
#include "base/numerics/byte_conversions.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/decrypt_config.h"
#include "media/base/mock_media_log.h"
#include "media/base/test_helpers.h"
#include "media/base/timestamp_constants.h"
#include "media/formats/webm/cluster_builder.h"
#include "media/formats/webm/opus_packet_builder.h"
#include "media/formats/webm/webm_constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::HasSubstr;
using ::testing::InSequence;
using ::testing::Return;
using ::testing::StrictMock;
using ::testing::Mock;
using ::testing::_;

namespace media {

// Matchers for verifying common media log entry strings.
MATCHER_P(OpusPacketDurationTooHigh, actual_duration_ms, "") {
  return arg.contains(
      "Warning, demuxed Opus packet with encoded duration: " +
      base::NumberToString(static_cast<int64_t>(actual_duration_ms)) +
      "ms. Should be no greater than 120ms.");
}

MATCHER_P2(WebMBlockDurationMismatchesOpusDuration,
           block_duration_ms,
           opus_duration_ms,
           "") {
  return arg.contains(
      "BlockDuration (" +
      base::NumberToString(static_cast<int64_t>(block_duration_ms)) +
      "ms) differs significantly from encoded duration (" +
      base::NumberToString(static_cast<int64_t>(opus_duration_ms)) + "ms).");
}

namespace {

// Timecode scale for millisecond timestamps.
const int kTimecodeScale = 1000000;

const int kAudioTrackNum = 1;
const int kVideoTrackNum = 2;
const int kTextTrackNum = 3;
constexpr double kTestAudioFrameDefaultDurationInMs = 13;
constexpr double kTestVideoFrameDefaultDurationInMs = 17;

// Test duration defaults must differ from parser estimation defaults to know
// which durations parser used when emitting buffers.
static_assert(
    static_cast<int>(kTestAudioFrameDefaultDurationInMs) !=
        static_cast<int>(WebMClusterParser::kDefaultAudioBufferDurationInMs),
    "test default is the same as estimation fallback audio duration");
static_assert(
    static_cast<int>(kTestVideoFrameDefaultDurationInMs) !=
        static_cast<int>(WebMClusterParser::kDefaultVideoBufferDurationInMs),
    "test default is the same as estimation fallback video duration");

struct BlockInfo {
  int track_num;
  int timestamp;

  // Negative value is allowed only for block groups (not simple blocks) and
  // directs CreateCluster() to exclude BlockDuration entry from the cluster for
  // this BlockGroup. The absolute value is used for parser verification.
  // For simple blocks, this value must be non-negative, and is used only for
  // parser verification.
  double duration;

  bool use_simple_block;

  bool is_key_frame;

  // Default data will be used if empty.
  base::raw_span<const uint8_t> data;
};

const BlockInfo kDefaultBlockInfo[] = {
    {kAudioTrackNum, 0, 23, true, true},
    {kAudioTrackNum, 23, 23, true, true},
    // Assumes not using DefaultDuration
    {kVideoTrackNum, 33, 34, true, true},
    {kAudioTrackNum, 46, 23, true, false},
    {kVideoTrackNum, 67, 33, false, true},
    {kAudioTrackNum, 69, 23, false, false},
    {kVideoTrackNum, 100, 33, false, false},
};

const uint8_t kEncryptedFrame[] = {
    // Block is encrypted
    0x01,

    // IV
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};

std::unique_ptr<Cluster> CreateCluster(int timecode,
                                       base::span<const BlockInfo> block_info) {
  ClusterBuilder cb;
  cb.SetClusterTimecode(0);

  static constexpr uint8_t kDefaultBlockData[] = {0x00};

  for (const auto& block : block_info) {
    base::span<const uint8_t> data = kDefaultBlockData;
    if (!block.data.empty()) {
      data = block.data;
    }
    if (block.use_simple_block) {
      CHECK_GE(block.duration, 0);
      cb.AddSimpleBlock(block.track_num, block.timestamp,
                        block.is_key_frame ? 0x80 : 0x00, data);
      continue;
    }

    if (block.duration < 0) {
      cb.AddBlockGroupWithoutBlockDuration(block.track_num, block.timestamp, 0,
                                           block.is_key_frame, data);
      continue;
    }

    cb.AddBlockGroup(block.track_num, block.timestamp, block.duration, 0,
                     block.is_key_frame, data);
  }

  return cb.Finish();
}

// Creates a Cluster with one encrypted Block. |bytes_to_write| is number of
// bytes of the encrypted frame to write.
std::unique_ptr<Cluster> CreateEncryptedCluster(int bytes_to_write) {
  CHECK_GT(bytes_to_write, 0);
  CHECK_LE(bytes_to_write, static_cast<int>(sizeof(kEncryptedFrame)));

  ClusterBuilder cb;
  cb.SetClusterTimecode(0);
  cb.AddSimpleBlock(kVideoTrackNum, 0, 0,
                    base::span(kEncryptedFrame)
                        .first(base::checked_cast<size_t>(bytes_to_write)));
  return cb.Finish();
}

// Creates a single-block Cluster with raw `discard_padding` payload bytes.
std::unique_ptr<Cluster> CreateClusterWithDiscardPadding(
    base::span<const uint8_t> discard_padding) {
  static constexpr uint8_t kDefaultBlockData[] = {0x00};
  ClusterBuilder cb;
  cb.SetClusterTimecode(0);
  cb.AddBlockGroup(kAudioTrackNum, /*timecode=*/0,
                   WebMClusterParser::kDefaultAudioBufferDurationInMs,
                   /*flags=*/0, /*is_key_frame=*/true, kDefaultBlockData,
                   discard_padding);
  return cb.Finish();
}

// Creates a single-block Cluster with `discard_padding_ns` encoded as a
// `byte_width`-byte signed big-endian integer.
std::unique_ptr<Cluster> CreateClusterWithDiscardPadding(
    int64_t discard_padding_ns,
    size_t byte_width) {
  const auto big_endian = base::I64ToBigEndian(discard_padding_ns);
  return CreateClusterWithDiscardPadding(
      base::span(big_endian).last(byte_width));
}

bool VerifyBuffers(const StreamParser::BufferQueueMap& buffer_queue_map,
                   base::span<const BlockInfo> block_info) {
  int buffer_count = 0;
  for (const auto& [track_id, buffer_queue] : buffer_queue_map)
    buffer_count += buffer_queue.size();
  if (block_info.size() != static_cast<size_t>(buffer_count)) {
    DVLOG(1) << __func__ << " : block_count (" << block_info.size()
             << ") mismatches buffer_count (" << buffer_count << ")";
    return false;
  }

  size_t audio_offset = 0;
  size_t video_offset = 0;
  for (const auto& block : block_info) {
    const StreamParser::BufferQueue* buffers = nullptr;
    size_t* offset;
    StreamParserBuffer::Type expected_type = DemuxerStream::UNKNOWN;

    const auto& it = buffer_queue_map.find(block.track_num);
    EXPECT_NE(buffer_queue_map.end(), it);
    buffers = &it->second;
    if (block.track_num == kAudioTrackNum) {
      offset = &audio_offset;
      expected_type = DemuxerStream::AUDIO;
    } else if (block.track_num == kVideoTrackNum) {
      offset = &video_offset;
      expected_type = DemuxerStream::VIDEO;
    } else {
      LOG(ERROR) << "Unexpected track number " << block.track_num;
      return false;
    }

    if (*offset >= buffers->size()) {
      DVLOG(1) << __func__ << " : Too few buffers (" << buffers->size()
               << ") for track_num (" << block.track_num
               << "), expected at least " << *offset + 1 << " buffers";
      return false;
    }

    scoped_refptr<StreamParserBuffer> buffer = (*buffers)[(*offset)++];

    EXPECT_EQ(block.timestamp, buffer->timestamp().InMilliseconds());
    EXPECT_EQ(std::abs(block.duration), buffer->duration().InMillisecondsF());
    EXPECT_EQ(expected_type, buffer->type());
    EXPECT_EQ(block.track_num, buffer->track_id());
    EXPECT_EQ(block.is_key_frame, buffer->is_key_frame());
  }

  return true;
}

bool VerifyBuffers(const std::unique_ptr<WebMClusterParser>& parser,
                   base::span<const BlockInfo> block_info) {
  StreamParser::BufferQueueMap buffers;
  parser->GetBuffers(&buffers);
  return VerifyBuffers(buffers, block_info);
}

void VerifyEncryptedBuffer(scoped_refptr<StreamParserBuffer> buffer) {
  EXPECT_TRUE(buffer->decrypt_config());
  EXPECT_EQ(static_cast<unsigned long>(DecryptConfig::kDecryptionKeySize),
            buffer->decrypt_config()->iv().length());
}

void AppendToEnd(const StreamParser::BufferQueue& src,
                 StreamParser::BufferQueue* dest) {
  for (StreamParser::BufferQueue::const_iterator itr = src.begin();
       itr != src.end(); ++itr) {
    dest->push_back(*itr);
  }
}

}  // namespace

class WebMClusterParserTest : public testing::Test {
 public:
  WebMClusterParserTest() : parser_(CreateDefaultParser()) {}

  WebMClusterParserTest(const WebMClusterParserTest&) = delete;
  WebMClusterParserTest& operator=(const WebMClusterParserTest&) = delete;

 protected:
  void ResetParserToHaveDefaultDurations() {
    base::TimeDelta default_audio_duration =
        base::Milliseconds(kTestAudioFrameDefaultDurationInMs);
    base::TimeDelta default_video_duration =
        base::Milliseconds(kTestVideoFrameDefaultDurationInMs);
    ASSERT_GE(default_audio_duration, base::TimeDelta());
    ASSERT_GE(default_video_duration, base::TimeDelta());
    ASSERT_NE(kNoTimestamp, default_audio_duration);
    ASSERT_NE(kNoTimestamp, default_video_duration);

    parser_.reset(CreateParserWithDefaultDurations(default_audio_duration,
                                                   default_video_duration));
  }

  // Helper that hard-codes some non-varying constructor parameters.
  WebMClusterParser* CreateParserHelper(
      base::TimeDelta audio_default_duration,
      base::TimeDelta video_default_duration,
      const std::set<int64_t>& ignored_tracks,
      const std::string& audio_encryption_key_id,
      const std::string& video_encryption_key_id,
      const AudioCodec audio_codec) {
    return new WebMClusterParser(
        kTimecodeScale, kAudioTrackNum, audio_default_duration, kVideoTrackNum,
        video_default_duration, ignored_tracks, audio_encryption_key_id,
        video_encryption_key_id, audio_codec, &media_log_);
  }

  // Create a default version of the parser for test.
  WebMClusterParser* CreateDefaultParser() {
    return CreateParserHelper(kNoTimestamp, kNoTimestamp, std::set<int64_t>(),
                              std::string(), std::string(),
                              AudioCodec::kUnknown);
  }

  // Create a parser for test with custom audio and video default durations.
  WebMClusterParser* CreateParserWithDefaultDurations(
      base::TimeDelta audio_default_duration,
      base::TimeDelta video_default_duration) {
    return CreateParserHelper(audio_default_duration, video_default_duration,
                              std::set<int64_t>(), std::string(), std::string(),
                              AudioCodec::kUnknown);
  }

  // Create a parser for test with custom ignored tracks.
  WebMClusterParser* CreateParserWithIgnoredTracks(
      std::set<int64_t>& ignored_tracks) {
    return CreateParserHelper(kNoTimestamp, kNoTimestamp, ignored_tracks,
                              std::string(), std::string(),
                              AudioCodec::kUnknown);
  }

  // Create a parser for test with custom encryption key ids and audio codec.
  WebMClusterParser* CreateParserWithKeyIdsAndAudioCodec(
      const std::string& audio_encryption_key_id,
      const std::string& video_encryption_key_id,
      const AudioCodec audio_codec) {
    return CreateParserHelper(kNoTimestamp, kNoTimestamp, std::set<int64_t>(),
                              audio_encryption_key_id, video_encryption_key_id,
                              audio_codec);
  }

  StrictMock<MockMediaLog> media_log_;
  std::unique_ptr<WebMClusterParser> parser_;
};

TEST_F(WebMClusterParserTest, HeldBackBufferHoldsBackAllTracks) {
  // If a buffer is missing duration and is being held back, then all other
  // tracks' buffers that have same or higher (decode) timestamp should be held
  // back too to keep the timestamps emitted for a cluster monotonically
  // non-decreasing and in same order as parsed.
  InSequence s;

  base::TimeDelta default_audio_duration =
      base::Milliseconds(kTestAudioFrameDefaultDurationInMs);
  ASSERT_GE(default_audio_duration, base::TimeDelta());
  ASSERT_NE(kNoTimestamp, default_audio_duration);
  parser_.reset(
      CreateParserWithDefaultDurations(default_audio_duration, kNoTimestamp));

  constexpr double kExpectedVideoEstimationInMs = 33;

  const BlockInfo kBlockInfo[] = {
      {kVideoTrackNum, 0, 33, true, false},
      {kAudioTrackNum, 0, 23, false, false},
      {kAudioTrackNum, 23, kTestAudioFrameDefaultDurationInMs, true, false},
      {kVideoTrackNum, 33, 33, true, false},
      {kAudioTrackNum, 36, kTestAudioFrameDefaultDurationInMs, true, false},
      {kVideoTrackNum, 66, kExpectedVideoEstimationInMs, true, false},
      {kAudioTrackNum, 70, kTestAudioFrameDefaultDurationInMs, true, false},
      {kAudioTrackNum, 83, kTestAudioFrameDefaultDurationInMs, true, false},
  };

  const auto kExpectedBuffersOnPartialCluster = std::to_array<size_t>({
      0u,  // Video simple block without DefaultDuration should be held back
      0u,  // Audio buffer ready, but not emitted because its TS >= held back
           // video
      0u,  // 2nd audio buffer ready, also not emitted for same reason as first
      3u,  // All previous buffers emitted, 2nd video held back with no duration
      3u,  // 2nd video still has no duration, 3rd audio ready but not emitted
      5u,  // All previous buffers emitted, 3rd video held back with no duration
      5u,  // 3rd video still has no duration, 4th audio ready but not emitted
      8u,  // Cluster end emits all buffers and 3rd video's duration is
           // estimated
  });

  ASSERT_EQ(std::size(kBlockInfo), std::size(kExpectedBuffersOnPartialCluster));
  size_t block_count = std::size(kBlockInfo);

  // Iteratively create a cluster containing the first N+1 blocks and parse all
  // but the last byte of the cluster (except when N==|block_count|, just parse
  // the whole cluster). Verify that the corresponding entry in
  // |kExpectedBuffersOnPartialCluster| identifies the exact subset of
  // |kBlockInfo| returned by the parser.
  for (size_t i = 0; i < block_count; ++i) {
    if (i > 0)
      parser_->Reset();
    // Since we don't know exactly the offsets of each block in the full
    // cluster, build a cluster with exactly one additional block so that
    // parse of all but one byte should deterministically parse all but the
    // last full block. Don't |exceed block_count| blocks though.
    size_t blocks_in_cluster = std::min(i + 2u, block_count);
    std::unique_ptr<Cluster> cluster(
        CreateCluster(0, base::span(kBlockInfo).first(blocks_in_cluster)));
    // Parse all but the last byte unless we need to parse the full cluster.
    bool parse_full_cluster = i == (block_count - 1);

    if (parse_full_cluster) {
      EXPECT_MEDIA_LOG(
          WebMSimpleBlockDurationEstimated(kExpectedVideoEstimationInMs));
    }

    int result =
        parser_->Parse(cluster->AsSpan().first(base::checked_cast<size_t>(
            parse_full_cluster ? cluster->bytes_used()
                               : cluster->bytes_used() - 1)));
    if (parse_full_cluster) {
      DVLOG(1) << "Verifying parse result of full cluster of "
               << blocks_in_cluster << " blocks";
      EXPECT_EQ(cluster->bytes_used(), result);
    } else {
      DVLOG(1) << "Verifying parse result of cluster of "
               << blocks_in_cluster << " blocks with last block incomplete";
      EXPECT_GT(cluster->bytes_used(), result);
      EXPECT_LT(0, result);
    }

    EXPECT_TRUE(VerifyBuffers(
        parser_,
        base::span(kBlockInfo).first(kExpectedBuffersOnPartialCluster[i])))
        << i;
  }
}

TEST_F(WebMClusterParserTest, Reset) {
  InSequence s;

  size_t block_count = std::size(kDefaultBlockInfo);
  std::unique_ptr<Cluster> cluster(CreateCluster(0, kDefaultBlockInfo));

  // Send slightly less than the full cluster so all but the last block is
  // parsed.
  int result = parser_->Parse(cluster->AsSpan().first(
      base::checked_cast<size_t>(cluster->bytes_used() - 1)));
  EXPECT_GT(result, 0);
  EXPECT_LT(result, cluster->bytes_used());

  ASSERT_TRUE(
      VerifyBuffers(parser_, base::span(kDefaultBlockInfo)
                                 .first(static_cast<size_t>(block_count - 1))));
  parser_->Reset();

  // Now parse a whole cluster to verify that all the blocks will get parsed.
  result = parser_->Parse(cluster->AsSpan());
  EXPECT_EQ(cluster->bytes_used(), result);
  ASSERT_TRUE(VerifyBuffers(parser_, kDefaultBlockInfo));
}

TEST_F(WebMClusterParserTest, ParseClusterWithSingleCall) {
  std::unique_ptr<Cluster> cluster(CreateCluster(0, kDefaultBlockInfo));

  int result = parser_->Parse(cluster->AsSpan());
  EXPECT_EQ(cluster->bytes_used(), result);
  ASSERT_TRUE(VerifyBuffers(parser_, kDefaultBlockInfo));
}

TEST_F(WebMClusterParserTest, ParseClusterWithMultipleCalls) {
  std::unique_ptr<Cluster> cluster(CreateCluster(0, kDefaultBlockInfo));

  base::span<const uint8_t> data = cluster->AsSpan();
  int default_parse_size = 3;
  int parse_size = default_parse_size;

  StreamParser::BufferQueueMap buffers;
  while (!data.empty()) {
    size_t chunk =
        std::min(base::checked_cast<size_t>(parse_size), data.size());
    int result = parser_->Parse(data.first(chunk));
    ASSERT_GE(result, 0);
    ASSERT_LE(result, base::checked_cast<int>(chunk));

    if (result == 0) {
      // The parser needs more data so increase the parse_size a little.
      parse_size += default_parse_size;
      continue;
    }

    StreamParser::BufferQueueMap bqm;
    parser_->GetBuffers(&bqm);
    for (const auto& it : bqm) {
      AppendToEnd(it.second, &buffers[it.first]);
    }

    parse_size = default_parse_size;

    data = data.subspan(base::checked_cast<size_t>(result));
  }
  ASSERT_TRUE(VerifyBuffers(buffers, kDefaultBlockInfo));
}

// Verify that both BlockGroups with the BlockDuration before the Block
// and BlockGroups with the BlockDuration after the Block are supported
// correctly.
// Note: Raw bytes are use here because ClusterBuilder only generates
// one of these scenarios.
TEST_F(WebMClusterParserTest, ParseBlockGroup) {
  const BlockInfo kBlockInfo[] = {
      {kAudioTrackNum, 0, 23, false, true},
      {kVideoTrackNum, 33, 34, false, true},
  };

  const uint8_t kClusterData[] = {
    0x1F, 0x43, 0xB6, 0x75, 0x9B,  // Cluster(size=27)
    0xE7, 0x81, 0x00,  // Timecode(size=1, value=0)
    // BlockGroup with BlockDuration before Block.
    0xA0, 0x8A,  // BlockGroup(size=10)
    0x9B, 0x81, 0x17,  // BlockDuration(size=1, value=23)
    0xA1, 0x85, 0x81, 0x00, 0x00, 0x00, 0xaa,  // Block(size=5, track=1, ts=0)
    // BlockGroup with BlockDuration after Block.
    0xA0, 0x8A,  // BlockGroup(size=10)
    0xA1, 0x85, 0x82, 0x00, 0x21, 0x00, 0x55,  // Block(size=5, track=2, ts=33)
    0x9B, 0x81, 0x22,  // BlockDuration(size=1, value=34)
  };
  const int kClusterSize = sizeof(kClusterData);

  int result = parser_->Parse(kClusterData);
  EXPECT_EQ(kClusterSize, result);
  ASSERT_TRUE(VerifyBuffers(parser_, kBlockInfo));
}

TEST_F(WebMClusterParserTest, ParseSimpleBlockAndBlockGroupMixture) {
  const BlockInfo kBlockInfo[] = {
      {kAudioTrackNum, 0, 23, true, false},
      {kAudioTrackNum, 23, 23, false, false},
      {kVideoTrackNum, 33, 34, true, false},
      {kAudioTrackNum, 46, 23, false, false},
      {kVideoTrackNum, 67, 33, false, false},
  };

  std::unique_ptr<Cluster> cluster(CreateCluster(0, kBlockInfo));

  int result = parser_->Parse(cluster->AsSpan());
  EXPECT_EQ(cluster->bytes_used(), result);
  ASSERT_TRUE(VerifyBuffers(parser_, kBlockInfo));
}

TEST_F(WebMClusterParserTest, IgnoredTracks) {
  std::set<int64_t> ignored_tracks;
  ignored_tracks.insert(kTextTrackNum);

  parser_.reset(CreateParserWithIgnoredTracks(ignored_tracks));

  const BlockInfo kInputBlockInfo[] = {
      {kAudioTrackNum, 0, 23, true, false},
      {kAudioTrackNum, 23, 23, true, false},
      {kVideoTrackNum, 33, 34, true, false},
      {kTextTrackNum, 33, 99, true, false},
      {kAudioTrackNum, 46, 23, true, false},
      {kVideoTrackNum, 67, 34, true, false},
  };

  const BlockInfo kOutputBlockInfo[] = {
      {kAudioTrackNum, 0, 23, true, false},
      {kAudioTrackNum, 23, 23, true, false},
      {kVideoTrackNum, 33, 34, true, false},
      {kAudioTrackNum, 46, 23, true, false},
      {kVideoTrackNum, 67, 34, true, false},
  };

  std::unique_ptr<Cluster> cluster(CreateCluster(0, kInputBlockInfo));

  EXPECT_MEDIA_LOG(WebMSimpleBlockDurationEstimated(23));
  EXPECT_MEDIA_LOG(WebMSimpleBlockDurationEstimated(34));
  int result = parser_->Parse(cluster->AsSpan());
  EXPECT_EQ(cluster->bytes_used(), result);
  ASSERT_TRUE(VerifyBuffers(parser_, kOutputBlockInfo));
}

TEST_F(WebMClusterParserTest, ParseEncryptedBlock) {
  std::unique_ptr<Cluster> cluster(
      CreateEncryptedCluster(sizeof(kEncryptedFrame)));

  parser_.reset(CreateParserWithKeyIdsAndAudioCodec(
      std::string(), "video_key_id", AudioCodec::kUnknown));

  // The encrypted cluster contains just one block, video.
  EXPECT_MEDIA_LOG(WebMSimpleBlockDurationEstimated(
      WebMClusterParser::kDefaultVideoBufferDurationInMs));

  int result = parser_->Parse(cluster->AsSpan());
  EXPECT_EQ(cluster->bytes_used(), result);
  StreamParser::BufferQueueMap buffers;
  parser_->GetBuffers(&buffers);
  EXPECT_EQ(1UL, buffers[kVideoTrackNum].size());
  scoped_refptr<StreamParserBuffer> buffer = buffers[kVideoTrackNum][0];
  VerifyEncryptedBuffer(buffer);
}

TEST_F(WebMClusterParserTest, ParseBadEncryptedBlock) {
  std::unique_ptr<Cluster> cluster(
      CreateEncryptedCluster(sizeof(kEncryptedFrame) - 1));

  parser_.reset(CreateParserWithKeyIdsAndAudioCodec(
      std::string(), "video_key_id", AudioCodec::kUnknown));

  EXPECT_MEDIA_LOG(HasSubstr("Failed to extract decrypt config"));
  int result = parser_->Parse(cluster->AsSpan());
  EXPECT_EQ(-1, result);
}

TEST_F(WebMClusterParserTest, ParseInvalidZeroSizedCluster) {
  const uint8_t kBuffer[] = {
    0x1F, 0x43, 0xB6, 0x75, 0x80,  // CLUSTER (size = 0)
  };

  EXPECT_EQ(-1, parser_->Parse(kBuffer));
}

TEST_F(WebMClusterParserTest, ParseInvalidUnknownButActuallyZeroSizedCluster) {
  const uint8_t kBuffer[] = {
    0x1F, 0x43, 0xB6, 0x75, 0xFF,  // CLUSTER (size = "unknown")
    0x1F, 0x43, 0xB6, 0x75, 0x85,  // CLUSTER (size = 5)
  };

  EXPECT_EQ(-1, parser_->Parse(kBuffer));
}

TEST_F(WebMClusterParserTest, ParseClusterTimecodeOverflow) {
  constexpr uint8_t kClusterData[] = {
      0x1F, 0x43, 0xB6, 0x75, 0xFF,                    // Cluster (unknown size)
      0xE7, 0x88,                                      // Timecode (size=8)
      0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  // Value = kint64max
      0xA3, 0x85,                                      // SimpleBlock (size=5)
      0x81,        // Track 1 (kAudioTrackNum is 1)
      0x01, 0x8B,  // Timecode = 395
      0x00,        // Flags
      0x00         // Data (1 byte)
  };

  EXPECT_MEDIA_LOG(HasSubstr("Invalid cluster timecode."));
  EXPECT_EQ(-1, parser_->Parse(kClusterData));
}

TEST_F(WebMClusterParserTest, ParseWithDefaultDurationsSimpleBlocks) {
  InSequence s;
  ResetParserToHaveDefaultDurations();

  EXPECT_LT(kTestAudioFrameDefaultDurationInMs, 23);
  EXPECT_LT(kTestVideoFrameDefaultDurationInMs, 33);

  const BlockInfo kBlockInfo[] = {
      {kAudioTrackNum, 0, kTestAudioFrameDefaultDurationInMs, true, false},
      {kAudioTrackNum, 23, kTestAudioFrameDefaultDurationInMs, true, false},
      {kVideoTrackNum, 33, kTestVideoFrameDefaultDurationInMs, true, false},
      {kAudioTrackNum, 46, kTestAudioFrameDefaultDurationInMs, true, false},
      {kVideoTrackNum, 67, kTestVideoFrameDefaultDurationInMs, true, false},
      {kAudioTrackNum, 69, kTestAudioFrameDefaultDurationInMs, true, false},
      {kVideoTrackNum, 100, kTestVideoFrameDefaultDurationInMs, true, false},
  };

  size_t block_count = std::size(kBlockInfo);
  std::unique_ptr<Cluster> cluster(CreateCluster(0, kBlockInfo));

  // Send slightly less than the full cluster so all but the last block is
  // parsed. Though all the blocks are simple blocks, none should be held aside
  // for duration estimation prior to end of cluster detection because all the
  // tracks have DefaultDurations.
  int result = parser_->Parse(cluster->AsSpan().first(
      base::checked_cast<size_t>(cluster->bytes_used() - 1)));
  EXPECT_GT(result, 0);
  EXPECT_LT(result, cluster->bytes_used());
  ASSERT_TRUE(
      VerifyBuffers(parser_, base::span(kBlockInfo).first(block_count - 1)));

  parser_->Reset();

  // Now parse a whole cluster to verify that all the blocks will get parsed.
  result = parser_->Parse(cluster->AsSpan());
  EXPECT_EQ(cluster->bytes_used(), result);
  ASSERT_TRUE(VerifyBuffers(parser_, kBlockInfo));
}

TEST_F(WebMClusterParserTest, ParseWithoutAnyDurationsSimpleBlocks) {
  InSequence s;

  // Absent DefaultDuration information, SimpleBlock durations are derived from
  // inter-buffer track timestamp delta if within the cluster. Duration for the
  // last block in a cluster is estimated independently for each track in the
  // cluster using the maximum seen so far.

  constexpr double kExpectedAudioEstimationInMs = 23;
  constexpr double kExpectedVideoEstimationInMs = 34;
  const BlockInfo kBlockInfo1[] = {
      {kAudioTrackNum, 0, 23, true, false},
      {kAudioTrackNum, 23, 22, true, false},
      {kVideoTrackNum, 33, 33, true, false},
      {kAudioTrackNum, 45, 23, true, false},
      {kVideoTrackNum, 66, 34, true, false},
      {kAudioTrackNum, 68, kExpectedAudioEstimationInMs, true, false},
      {kVideoTrackNum, 100, kExpectedVideoEstimationInMs, true, false},
  };

  size_t block_count1 = std::size(kBlockInfo1);
  std::unique_ptr<Cluster> cluster1(CreateCluster(0, kBlockInfo1));

  // Send slightly less than the first full cluster so all but the last video
  // block is parsed. Verify the last fully parsed audio and video buffer are
  // both missing from the result (parser should hold them aside for duration
  // estimation prior to end of cluster detection in the absence of
  // DefaultDurations.)
  int result = parser_->Parse(cluster1->AsSpan().first(
      base::checked_cast<size_t>(cluster1->bytes_used() - 1)));
  EXPECT_GT(result, 0);
  EXPECT_LT(result, cluster1->bytes_used());
  ASSERT_TRUE(
      VerifyBuffers(parser_, base::span(kBlockInfo1).first(block_count1 - 3u)));
  StreamParser::BufferQueueMap buffers;
  parser_->GetBuffers(&buffers);
  EXPECT_EQ(3UL, buffers[kAudioTrackNum].size());
  EXPECT_EQ(1UL, buffers[kVideoTrackNum].size());

  parser_->Reset();

  // Now parse the full first cluster and verify all the blocks are parsed.
  EXPECT_MEDIA_LOG(
      WebMSimpleBlockDurationEstimated(kExpectedAudioEstimationInMs));
  EXPECT_MEDIA_LOG(
      WebMSimpleBlockDurationEstimated(kExpectedVideoEstimationInMs));
  result = parser_->Parse(cluster1->AsSpan());
  EXPECT_EQ(cluster1->bytes_used(), result);
  ASSERT_TRUE(VerifyBuffers(parser_, kBlockInfo1));

  // Verify that the estimated frame duration is tracked across clusters for
  // each track.
  const BlockInfo kBlockInfo2[] = {
      // Estimate carries over across clusters
      {kAudioTrackNum, 200, kExpectedAudioEstimationInMs, true, false},
      // Estimate carries over across clusters
      {kVideoTrackNum, 201, kExpectedVideoEstimationInMs, true, false},
  };

  std::unique_ptr<Cluster> cluster2(CreateCluster(0, kBlockInfo2));
  EXPECT_MEDIA_LOG(
      WebMSimpleBlockDurationEstimated(kExpectedAudioEstimationInMs));
  EXPECT_MEDIA_LOG(
      WebMSimpleBlockDurationEstimated(kExpectedVideoEstimationInMs));
  result = parser_->Parse(cluster2->AsSpan());
  EXPECT_EQ(cluster2->bytes_used(), result);
  ASSERT_TRUE(VerifyBuffers(parser_, kBlockInfo2));
}

TEST_F(WebMClusterParserTest, ParseWithoutAnyDurationsBlockGroups) {
  InSequence s;

  // Absent DefaultDuration and BlockDuration information, BlockGroup block
  // durations are derived from inter-buffer track timestamp delta if within the
  // cluster. Duration for the last block in a cluster is estimated
  // independently for each track in the cluster using the maximum seen so far.

  constexpr double kExpectedAudioEstimationInMs = 23;
  constexpr double kExpectedVideoEstimationInMs = 34;
  const BlockInfo kBlockInfo1[] = {
      {kAudioTrackNum, 0, -23, false, false},
      {kAudioTrackNum, 23, -22, false, false},
      {kVideoTrackNum, 33, -33, false, false},
      {kAudioTrackNum, 45, -23, false, false},
      {kVideoTrackNum, 66, -34, false, false},
      {kAudioTrackNum, 68, -kExpectedAudioEstimationInMs, false, false},
      {kVideoTrackNum, 100, -kExpectedVideoEstimationInMs, false, false},
  };

  int block_count1 = std::size(kBlockInfo1);
  std::unique_ptr<Cluster> cluster1(CreateCluster(0, kBlockInfo1));

  // Send slightly less than the first full cluster so all but the last video
  // block is parsed. Verify the last fully parsed audio and video buffer are
  // both missing from the result (parser should hold them aside for duration
  // estimation prior to end of cluster detection in the absence of
  // DefaultDurations.)
  int result = parser_->Parse(cluster1->AsSpan().first(
      base::checked_cast<size_t>(cluster1->bytes_used() - 1)));
  EXPECT_GT(result, 0);
  EXPECT_LT(result, cluster1->bytes_used());
  ASSERT_TRUE(VerifyBuffers(
      parser_,
      base::span(kBlockInfo1).first(static_cast<size_t>(block_count1 - 3))));
  StreamParser::BufferQueueMap buffers;
  parser_->GetBuffers(&buffers);
  EXPECT_EQ(3UL, buffers[kAudioTrackNum].size());
  EXPECT_EQ(1UL, buffers[kVideoTrackNum].size());

  parser_->Reset();

  // Now parse the full first cluster and verify all the blocks are parsed.
  EXPECT_MEDIA_LOG(
      WebMSimpleBlockDurationEstimated(kExpectedAudioEstimationInMs));
  EXPECT_MEDIA_LOG(
      WebMSimpleBlockDurationEstimated(kExpectedVideoEstimationInMs));
  result = parser_->Parse(cluster1->AsSpan());
  EXPECT_EQ(cluster1->bytes_used(), result);
  ASSERT_TRUE(VerifyBuffers(parser_, kBlockInfo1));

  // Verify that the estimated frame duration is tracked across clusters for
  // each track.
  const BlockInfo kBlockInfo2[] = {
      {kAudioTrackNum, 200, -kExpectedAudioEstimationInMs, false, false},
      {kVideoTrackNum, 201, -kExpectedVideoEstimationInMs, false, false},
  };

  std::unique_ptr<Cluster> cluster2(CreateCluster(0, kBlockInfo2));
  EXPECT_MEDIA_LOG(
      WebMSimpleBlockDurationEstimated(kExpectedAudioEstimationInMs));
  EXPECT_MEDIA_LOG(
      WebMSimpleBlockDurationEstimated(kExpectedVideoEstimationInMs));
  result = parser_->Parse(cluster2->AsSpan());
  EXPECT_EQ(cluster2->bytes_used(), result);
  ASSERT_TRUE(VerifyBuffers(parser_, kBlockInfo2));
}

// TODO(wolenetz): Is parser behavior correct? See http://crbug.com/363433.
TEST_F(WebMClusterParserTest,
       ParseWithDefaultDurationsBlockGroupsWithoutDurations) {
  InSequence s;
  ResetParserToHaveDefaultDurations();

  EXPECT_LT(kTestAudioFrameDefaultDurationInMs, 23);
  EXPECT_LT(kTestVideoFrameDefaultDurationInMs, 33);

  const BlockInfo kBlockInfo[] = {
      {kAudioTrackNum, 0, -kTestAudioFrameDefaultDurationInMs, false, false},
      {kAudioTrackNum, 23, -kTestAudioFrameDefaultDurationInMs, false, false},
      {kVideoTrackNum, 33, -kTestVideoFrameDefaultDurationInMs, false, false},
      {kAudioTrackNum, 46, -kTestAudioFrameDefaultDurationInMs, false, false},
      {kVideoTrackNum, 67, -kTestVideoFrameDefaultDurationInMs, false, false},
      {kAudioTrackNum, 69, -kTestAudioFrameDefaultDurationInMs, false, false},
      {kVideoTrackNum, 100, -kTestVideoFrameDefaultDurationInMs, false, false},
  };

  size_t block_count = std::size(kBlockInfo);
  std::unique_ptr<Cluster> cluster(CreateCluster(0, kBlockInfo));

  // Send slightly less than the full cluster so all but the last block is
  // parsed. None should be held aside for duration estimation prior to end of
  // cluster detection because all the tracks have DefaultDurations.
  int result = parser_->Parse(cluster->AsSpan().first(
      base::checked_cast<size_t>(cluster->bytes_used() - 1)));
  EXPECT_GT(result, 0);
  EXPECT_LT(result, cluster->bytes_used());
  ASSERT_TRUE(VerifyBuffers(
      parser_,
      base::span(kBlockInfo).first(static_cast<size_t>(block_count - 1))));

  parser_->Reset();

  // Now parse a whole cluster to verify that all the blocks will get parsed.
  result = parser_->Parse(cluster->AsSpan());
  EXPECT_EQ(cluster->bytes_used(), result);
  ASSERT_TRUE(VerifyBuffers(parser_, kBlockInfo));
}

// Verify the parser can handle block timestamps that are negative
// relative-to-cluster and to absolute time. With BlockDurations provided, there
// is no buffer duration estimation, and the ready-buffer extraction bounds are
// always maximal, for both a partial cluster and a full cluster parse.
TEST_F(WebMClusterParserTest,
       ParseClusterWithNegativeBlockTimestampsAndWithBlockDurations) {
  InSequence s;

  EXPECT_LT(kTestAudioFrameDefaultDurationInMs, 23);
  EXPECT_LT(kTestVideoFrameDefaultDurationInMs, 33);

  const BlockInfo kBlockInfo[] = {
      {kVideoTrackNum, -33, 10, false, false},
      {kAudioTrackNum, -23, 5, false, false},
  };

  size_t block_count = std::size(kBlockInfo);
  // Using 0 for cluster timecode will make each of the blocks, above, use a
  // negative relative timecode to achieve the desired negative block
  // timestamps.
  std::unique_ptr<Cluster> cluster(CreateCluster(0, kBlockInfo));

  // Send slightly less than the full cluster so all but the last block is
  // parsed. None should be held aside for duration estimation prior to end of
  // cluster detection because all blocks have BlockDurations.
  int result = parser_->Parse(cluster->AsSpan().first(
      base::checked_cast<size_t>(cluster->bytes_used() - 1)));
  EXPECT_GT(result, 0);
  EXPECT_LT(result, cluster->bytes_used());
  ASSERT_TRUE(VerifyBuffers(
      parser_,
      base::span(kBlockInfo).first(static_cast<size_t>(block_count - 1))));

  parser_->Reset();

  // Now parse a whole cluster to verify that all the blocks will get parsed.
  result = parser_->Parse(cluster->AsSpan());
  EXPECT_EQ(cluster->bytes_used(), result);
  ASSERT_TRUE(VerifyBuffers(parser_, kBlockInfo));
}

// Verify the parser can handle block timestamps that are negative
// relative-to-cluster and to absolute time. With neither BlockDurations nor
// DefaultDuration provided, all blocks' durations are derived from interblock
// timestamps in the track or estimated for the last block in the each track in
// the cluster, requiring holding back the last block in each track (unless the
// cluster is fully parsed to completion) so it can get estimated duration based
// on the next block in that track in the cluster. The ready-buffer extraction
// methods are driven by the test block to have negative upper-bounds in the
// partial-block parse in this case.
TEST_F(WebMClusterParserTest,
       ParseClusterWithNegativeBlockTimestampsAndWithoutDurations) {
  InSequence s;

  // Simple blocks, used here, include no block duration information.
  const BlockInfo kBlockInfo[] = {
      {kVideoTrackNum, -68, 33, true, false},
      {kAudioTrackNum, -48, 23, true, false},
      {kVideoTrackNum, -35, 33, true, false},
      {kAudioTrackNum, -25, 23, true, false},
  };

  size_t block_count = std::size(kBlockInfo);
  // Using 0 for cluster timecode will make each of the blocks, above, use a
  // negative relative timecode to achieve the desired negative block
  // timestamps.
  std::unique_ptr<Cluster> cluster(CreateCluster(0, kBlockInfo));

  // Send slightly less than the full cluster so all but the last block is
  // parsed. Only the first video block should be readable from the parser since
  // the second video is held back still (not yet at end of cluster) and the
  // first audio is held back still (no second block parsed fully yet and not
  // yet at end of cluster).
  int result = parser_->Parse(cluster->AsSpan().first(
      base::checked_cast<size_t>(cluster->bytes_used() - 1)));
  EXPECT_GT(result, 0);
  EXPECT_LT(result, cluster->bytes_used());
  ASSERT_TRUE(VerifyBuffers(
      parser_,
      base::span(kBlockInfo).first(static_cast<size_t>(block_count - 3))));

  parser_->Reset();

  // Now parse a whole cluster to verify that all the blocks will get parsed and
  // have estimated durations applied correctly. Implementation applies audio
  // block estimations before video block estimations upon reaching the end of
  // the cluster, hence the expected order of MEDIA_LOGs here.
  EXPECT_MEDIA_LOG(WebMSimpleBlockDurationEstimated(23));
  EXPECT_MEDIA_LOG(WebMSimpleBlockDurationEstimated(33));
  result = parser_->Parse(cluster->AsSpan());
  EXPECT_EQ(cluster->bytes_used(), result);
  ASSERT_TRUE(VerifyBuffers(parser_, kBlockInfo));
}

TEST_F(WebMClusterParserTest,
       ParseDegenerateClusterYieldsHardcodedEstimatedDurations) {
  const BlockInfo kBlockInfo[] = {
    {
      kAudioTrackNum,
      0,
      WebMClusterParser::kDefaultAudioBufferDurationInMs,
      true
    }, {
      kVideoTrackNum,
      0,
      WebMClusterParser::kDefaultVideoBufferDurationInMs,
      true
    },
  };

  std::unique_ptr<Cluster> cluster(CreateCluster(0, kBlockInfo));
  EXPECT_MEDIA_LOG(WebMSimpleBlockDurationEstimated(
      WebMClusterParser::kDefaultAudioBufferDurationInMs));
  EXPECT_MEDIA_LOG(WebMSimpleBlockDurationEstimated(
      WebMClusterParser::kDefaultVideoBufferDurationInMs));
  int result = parser_->Parse(cluster->AsSpan());
  EXPECT_EQ(cluster->bytes_used(), result);
  ASSERT_TRUE(VerifyBuffers(parser_, kBlockInfo));
}

TEST_F(WebMClusterParserTest,
       ParseDegenerateClusterWithDefaultDurationsYieldsDefaultDurations) {
  ResetParserToHaveDefaultDurations();

  const BlockInfo kBlockInfo[] = {
    { kAudioTrackNum, 0, kTestAudioFrameDefaultDurationInMs, true },
    { kVideoTrackNum, 0, kTestVideoFrameDefaultDurationInMs, true },
  };

  std::unique_ptr<Cluster> cluster(CreateCluster(0, kBlockInfo));
  int result = parser_->Parse(cluster->AsSpan());
  EXPECT_EQ(cluster->bytes_used(), result);
  ASSERT_TRUE(VerifyBuffers(parser_, kBlockInfo));
}

TEST_F(WebMClusterParserTest, ReadOpusDurationsSimpleBlockAtEndOfCluster) {
  int loop_count = 0;
  for (const auto& packet_ptr : BuildAllOpusPackets()) {
    InSequence s;

    // Get a new parser each iteration to prevent exceeding the media log cap.
    parser_.reset(CreateParserWithKeyIdsAndAudioCodec(
        std::string(), std::string(), AudioCodec::kOpus));

    const BlockInfo kBlockInfo[] = {{kAudioTrackNum, 0,
                                     packet_ptr->duration_ms(),
                                     true,  // Make it a SimpleBlock.
                                     false, packet_ptr->data()}};

    std::unique_ptr<Cluster> cluster(CreateCluster(0, kBlockInfo));
    int duration_ms = packet_ptr->duration_ms();  // Casts from double.
    if (duration_ms > 120) {
      EXPECT_MEDIA_LOG(OpusPacketDurationTooHigh(duration_ms));
    }

    int result = parser_->Parse(cluster->AsSpan());
    EXPECT_EQ(cluster->bytes_used(), result);
    ASSERT_TRUE(VerifyBuffers(parser_, kBlockInfo));

    // Fail early if any iteration fails to meet the logging expectations.
    ASSERT_TRUE(Mock::VerifyAndClearExpectations(&media_log_));

    loop_count++;
  }

  // Test should minimally cover all the combinations of config and frame count.
  ASSERT_GE(loop_count, kNumPossibleOpusConfigs * kMaxOpusPacketFrameCount);
}

TEST_F(WebMClusterParserTest, PreferOpusDurationsOverBlockDurations) {
  int loop_count = 0;
  for (const auto& packet_ptr : BuildAllOpusPackets()) {
    InSequence s;

    // Get a new parser each iteration to prevent exceeding the media log cap.
    parser_.reset(CreateParserWithKeyIdsAndAudioCodec(
        std::string(), std::string(), AudioCodec::kOpus));

    // Setting BlockDuration != Opus duration to see which one the parser uses.
    double block_duration_ms = packet_ptr->duration_ms() + 10;
    if (packet_ptr->duration_ms() > 120) {
      EXPECT_MEDIA_LOG(OpusPacketDurationTooHigh(packet_ptr->duration_ms()));
    }

    EXPECT_MEDIA_LOG(WebMBlockDurationMismatchesOpusDuration(
        block_duration_ms, packet_ptr->duration_ms()));

    BlockInfo block_infos[] = {{kAudioTrackNum, 0, block_duration_ms,
                                false,  // Not a SimpleBlock.
                                false, packet_ptr->data()}};

    std::unique_ptr<Cluster> cluster(CreateCluster(0, block_infos));
    int result = parser_->Parse(cluster->AsSpan());
    EXPECT_EQ(cluster->bytes_used(), result);

    // BlockInfo duration will be used to verify buffer duration, so changing
    // duration to be that of the Opus packet to verify it was preferred.
    block_infos[0].duration = packet_ptr->duration_ms();

    ASSERT_TRUE(VerifyBuffers(parser_, block_infos));

    // Fail early if any iteration fails to meet the logging expectations.
    ASSERT_TRUE(Mock::VerifyAndClearExpectations(&media_log_));

    loop_count++;
  }

  // Test should minimally cover all the combinations of config and frame count.
  ASSERT_GE(loop_count, kNumPossibleOpusConfigs * kMaxOpusPacketFrameCount);
}

// Tests that BlockDuration is used to set duration on buffer rather than
// encoded duration in Opus packet (or hard coded duration estimates). Encoded
// Opus duration is usually preferred but cannot be known when encrypted.
TEST_F(WebMClusterParserTest, DontReadEncodedDurationWhenEncrypted) {
  // Non-empty dummy value signals encryption is active for audio.
  std::string audio_encryption_id("audio_key_id");

  // Reset parser to expect Opus codec audio and use audio encryption key id.
  parser_.reset(CreateParserWithKeyIdsAndAudioCodec(
      audio_encryption_id, std::string(), AudioCodec::kOpus));

  // Single Block with BlockDuration and encrypted data.
  const BlockInfo kBlockInfo[] = {{
      kAudioTrackNum, 0, kTestAudioFrameDefaultDurationInMs,
      false,                  // Not a SimpleBlock
      false, kEncryptedFrame  // Encrypted frame data
  }};

  std::unique_ptr<Cluster> cluster(CreateCluster(0, kBlockInfo));
  int result = parser_->Parse(cluster->AsSpan());
  EXPECT_EQ(cluster->bytes_used(), result);

  // Will verify that duration of buffer matches that of BlockDuration.
  ASSERT_TRUE(VerifyBuffers(parser_, kBlockInfo));
}

// Makes sure positive DiscardPadding values across 1-8 byte encodings are
// forwarded as end discards, and sub-microsecond values truncate to none.
TEST_F(WebMClusterParserTest, ParsePositiveDiscardPadding) {
  struct TestCase {
    int64_t value_ns;
    size_t byte_width;
    std::optional<base::TimeDelta> expected_end_discard;
  };
  constexpr TestCase kCases[] = {
      {0, 1, std::nullopt},
      {127, 1, std::nullopt},  // Sub-microsecond value truncates to 0us.
      {32'767, 2, base::Microseconds(32)},
      {10'666'667, 4, base::Microseconds(10'666)},
      {20'000'000, 8, base::Milliseconds(20)},
  };

  for (const auto& [value_ns, byte_width, expected_end_discard] : kCases) {
    SCOPED_TRACE(testing::Message()
                 << "value_ns=" << value_ns << " width=" << byte_width);
    parser_.reset(CreateDefaultParser());
    const auto cluster = CreateClusterWithDiscardPadding(value_ns, byte_width);
    EXPECT_EQ(cluster->bytes_used(), parser_->Parse(cluster->AsSpan()));

    StreamParser::BufferQueueMap buffers;
    parser_->GetBuffers(&buffers);
    ASSERT_EQ(1u, buffers[kAudioTrackNum].size());

    std::optional<DecoderBuffer::DiscardPadding> expected_padding;
    if (expected_end_discard.has_value()) {
      expected_padding =
          std::make_pair(base::TimeDelta(), *expected_end_discard);
    }
    EXPECT_EQ(expected_padding, buffers[kAudioTrackNum][0]->discard_padding());
  }
}

// Makes sure negative DiscardPadding values across 1-8 byte encodings are
// sign-extended, ignored, and logged.
TEST_F(WebMClusterParserTest, IgnoreNegativeDiscardPadding) {
  struct TestCase {
    int64_t value_ns;
    size_t byte_width;
  };
  constexpr TestCase kCases[] = {
      {-1, 1},          {-128, 1},
      {-20'833, 2},     {-21'354'167, 4},
      {-21'354'167, 8}, {std::numeric_limits<int64_t>::min(), 8},
  };

  for (const auto& [value_ns, byte_width] : kCases) {
    SCOPED_TRACE(testing::Message()
                 << "value_ns=" << value_ns << " width=" << byte_width);
    parser_.reset(CreateDefaultParser());
    EXPECT_MEDIA_LOG(HasSubstr(
        "Ignoring negative DiscardPadding (" + base::NumberToString(value_ns) +
        "ns) on track " + base::NumberToString(kAudioTrackNum)));

    const auto cluster = CreateClusterWithDiscardPadding(value_ns, byte_width);
    EXPECT_EQ(cluster->bytes_used(), parser_->Parse(cluster->AsSpan()));

    StreamParser::BufferQueueMap buffers;
    parser_->GetBuffers(&buffers);
    ASSERT_EQ(1u, buffers[kAudioTrackNum].size());
    EXPECT_EQ(std::nullopt, buffers[kAudioTrackNum][0]->discard_padding());
    ASSERT_TRUE(Mock::VerifyAndClearExpectations(&media_log_));
  }
}

// Makes sure empty and >8-byte DiscardPadding payloads fail to parse.
TEST_F(WebMClusterParserTest, RejectInvalidDiscardPaddingSize) {
  for (const size_t invalid_size : {0u, 9u}) {
    SCOPED_TRACE(testing::Message() << "invalid_size=" << invalid_size);
    parser_.reset(CreateDefaultParser());
    const auto cluster =
        CreateClusterWithDiscardPadding(std::vector<uint8_t>(invalid_size));
    EXPECT_LT(parser_->Parse(cluster->AsSpan()), 0);
  }
}

}  // namespace media

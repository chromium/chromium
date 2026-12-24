// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Feeds arbitrary bytes to SymphoniaDemuxer the way the media pipeline does:
// initialize, read every stream to the end, seek, read again, and stop. The
// demuxer runs with `allow_fallback` off, so it demuxes anything Symphonia can
// parse regardless of the per-container feature flags.
//
// Besides crashes and sanitizer reports, this checks that every
// Initialize(), Seek(), and stream Read() call completes once all posted work
// has run, unless the demuxer reported an error to its host. A call that
// never completes would stall playback forever.

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/debug/alias.h"
#include "base/functional/callback_helpers.h"
#include "base/hash/hash.h"
#include "base/logging.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/bind.h"
#include "base/test/scoped_logging_settings.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "media/base/decoder_buffer.h"
#include "media/base/demuxer_stream.h"
#include "media/base/media_tracks.h"
#include "media/base/media_util.h"
#include "media/base/mock_demuxer_host.h"
#include "media/base/pipeline_status.h"
#include "media/base/test_data_util.h"
#include "media/filters/memory_data_source.h"
#include "media/filters/symphonia_demuxer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/fuzztest/src/fuzztest/fuzztest.h"

namespace media {
namespace {

using ::testing::_;
using ::testing::NiceMock;

// Caps that bound the cost of one input.
constexpr size_t kMaxInputSize = 64 * 1024;
constexpr size_t kMaxSeeks = 2;
// Total stream reads per pass, across all streams.
constexpr int kMaxReadsPerPass = 1024;
// Buffers requested per stream read.
constexpr uint32_t kBuffersPerRead = 8;

// Runs one input through a fresh demuxer. Everything it creates is torn down
// in the destructor, so nothing carries over to the next input.
//
// Uses RunUntilIdle() rather than waiting on callbacks: a call that is still
// pending once all work has run would hang playback, and this way it fails
// fast instead of timing out.
class DemuxerDriver {
 public:
  // `task_environment` must be non-null and outlive the driver.
  DemuxerDriver(base::test::TaskEnvironment* task_environment,
                base::span<const uint8_t> data)
      : task_environment_(*task_environment), data_source_(data) {
    ON_CALL(host_, OnDemuxerError(_)).WillByDefault([this](PipelineStatus) {
      has_error_ = true;
    });
    demuxer_ = std::make_unique<SymphoniaDemuxer>(
        task_environment_->GetMainThreadTaskRunner(), &data_source_,
        base::DoNothing(), base::DoNothing(), std::make_unique<NullMediaLog>(),
        /*allow_fallback=*/false);
  }

  DemuxerDriver(const DemuxerDriver&) = delete;
  DemuxerDriver& operator=(const DemuxerDriver&) = delete;

  ~DemuxerDriver() {
    demuxer_->Stop();
    task_environment_->RunUntilIdle();
    demuxer_.reset();
    // Let the blocking sequence destroy the Rust bridges.
    task_environment_->RunUntilIdle();
  }

  // Returns the number of media buffers read, across all passes.
  size_t Run(const std::vector<uint32_t>& seek_times_ms) {
    if (!Initialize()) {
      return 0;
    }
    ReadAllStreams();
    for (uint32_t seek_time_ms : seek_times_ms) {
      if (has_error_ || !Seek(base::Milliseconds(seek_time_ms))) {
        break;
      }
      ReadAllStreams();
    }
    return buffers_read_;
  }

 private:
  bool Initialize() {
    bool done = false;
    PipelineStatus status;
    demuxer_->Initialize(&host_,
                         base::BindLambdaForTesting([&](PipelineStatus result) {
                           done = true;
                           status = result;
                         }));
    task_environment_->RunUntilIdle();
    CHECK(done) << "Initialize() never completed";
    return status == PIPELINE_OK;
  }

  // Does what the pipeline does on a seek: abort pending reads, then seek.
  bool Seek(base::TimeDelta time) {
    demuxer_->AbortPendingReads();
    bool done = false;
    PipelineStatus status;
    demuxer_->Seek(time, base::BindLambdaForTesting([&](PipelineStatus result) {
                     done = true;
                     status = result;
                   }));
    task_environment_->RunUntilIdle();
    CHECK(done) << "Seek() never completed";
    return status == PIPELINE_OK;
  }

  // Reads all streams round-robin, as audio and video renderers pull in
  // parallel, until each ends, the demuxer fails, or the read cap is hit.
  void ReadAllStreams() {
    std::vector<DemuxerStream*> streams;
    for (DemuxerStream* stream : demuxer_->GetAllStreams()) {
      streams.push_back(stream);
    }
    int reads = 0;
    while (!streams.empty() && reads < kMaxReadsPerPass && !has_error_) {
      for (auto it = streams.begin(); it != streams.end();) {
        ++reads;
        it = ReadOnce(**it) ? it + 1 : streams.erase(it);
        if (has_error_) {
          return;
        }
      }
    }
  }

  // Issues one read on `stream`. Returns false once the stream has nothing
  // more to give: end of stream, an abort, or an error.
  bool ReadOnce(DemuxerStream& stream) {
    bool done = false;
    bool more = false;
    stream.Read(kBuffersPerRead,
                base::BindLambdaForTesting(
                    [&](DemuxerStream::Status status,
                        DemuxerStream::DecoderBufferVector buffers) {
                      done = true;
                      more = HandleRead(status, buffers);
                    }));
    task_environment_->RunUntilIdle();
    if (!done) {
      // The pipeline stops the demuxer after an error, so a read left
      // pending then is fine. Otherwise playback would stall here.
      CHECK(has_error_) << "DemuxerStream::Read() never completed";
      return false;
    }
    return more;
  }

  bool HandleRead(DemuxerStream::Status status,
                  const DemuxerStream::DecoderBufferVector& buffers) {
    switch (status) {
      case DemuxerStream::kOk:
        break;
      case DemuxerStream::kConfigChanged:
        return true;
      case DemuxerStream::kAborted:
      case DemuxerStream::kError:
        return false;
    }
    // DecoderStream drops an empty kOk read without asking again, which
    // would stall playback.
    CHECK(!buffers.empty()) << "kOk read with no buffers";
    CHECK_LE(buffers.size(), kBuffersPerRead);
    for (const auto& buffer : buffers) {
      if (buffer->end_of_stream()) {
        return false;
      }
      // Read every byte, as a decoder would, so sanitizers catch buffers
      // that point at freed or uninitialized memory.
      size_t hash = base::FastHash(*buffer);
      base::debug::Alias(&hash);
      ++buffers_read_;
    }
    return true;
  }

  const raw_ref<base::test::TaskEnvironment> task_environment_;
  MemoryDataSource data_source_;
  NiceMock<MockDemuxerHost> host_;
  std::unique_ptr<SymphoniaDemuxer> demuxer_;
  bool has_error_ = false;
  size_t buffers_read_ = 0;
};

// FuzzTest creates one fixture for the whole fuzz test, so the task
// environment and its thread pool are shared by all inputs. Each input gets a
// new driver.
class SymphoniaDemuxerFuzzTest {
 public:
  void DemuxDoesNotCrash(const std::vector<uint8_t>& data,
                         const std::vector<uint32_t>& seek_times_ms) {
    DemuxerDriver(&task_environment_, data).Run(seek_times_ms);
  }

 private:
  // Process-wide settings, set before task_environment_ starts its thread
  // pool and restored after it's destroyed, so that no pool thread logs while
  // the level changes.
  class ScopedProcessSettings {
   public:
    ScopedProcessSettings() {
      // Malformed inputs make the demuxer log errors.
      logging::SetMinLogLevel(logging::LOGGING_FATAL);
    }

   private:
    logging::ScopedLoggingSettings logging_settings_;
  };

  ScopedProcessSettings process_settings_;
  base::test::TaskEnvironment task_environment_;
};

// Small files covering each container and codec Symphonia demuxes.
std::vector<std::vector<uint8_t>> Seeds() {
  constexpr std::string_view kFiles[] = {
      "sfx_s16le.wav",      // WAV, PCM.
      "sfx.flac",           // FLAC.
      "sfx.mp3",            // MP3.
      "sfx.ogg",            // Ogg Vorbis.
      "bear-opus.ogg",      // Ogg Opus.
      "double-sfx.ogg",     // Chained Ogg Vorbis.
      "sfx-opus-441.webm",  // WebM/Matroska, Opus.
      "sfx.m4a",            // ISOMP4, AAC.
      "sfx-opus_frag.mp4",  // Fragmented ISOMP4, Opus.
  };
  std::vector<std::vector<uint8_t>> seeds;
  for (std::string_view file : kFiles) {
    scoped_refptr<DecoderBuffer> buffer = ReadTestDataFile(file);
    CHECK_LE(buffer->size(), kMaxInputSize) << file;
    seeds.push_back(base::ToVector(*buffer));
  }
  return seeds;
}

FUZZ_TEST_F(SymphoniaDemuxerFuzzTest, DemuxDoesNotCrash)
    .WithDomains(
        fuzztest::Arbitrary<std::vector<uint8_t>>()
            .WithMaxSize(kMaxInputSize)
            .WithSeeds(Seeds),
        // Mostly seeks within a few seconds, where the seed files
        // have data, plus any time at all.
        fuzztest::VectorOf(fuzztest::OneOf(fuzztest::InRange<uint32_t>(0, 5000),
                                           fuzztest::Arbitrary<uint32_t>()))
            .WithMaxSize(kMaxSeeks));

// Checks that every seed demuxes, before and after seeks. Otherwise fuzzing
// would start from inputs that fail early and miss most of the demuxer.
TEST(SymphoniaDemuxerFuzzSeedsTest, SeedsDemux) {
  base::test::TaskEnvironment task_environment;
  for (const std::vector<uint8_t>& seed : Seeds()) {
    EXPECT_GT(DemuxerDriver(&task_environment, seed).Run({}), 0u);
    EXPECT_GT(DemuxerDriver(&task_environment, seed).Run({0, 500}), 0u);
  }
}

}  // namespace
}  // namespace media

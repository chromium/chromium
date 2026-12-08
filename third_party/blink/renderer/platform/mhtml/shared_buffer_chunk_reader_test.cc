// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/mhtml/shared_buffer_chunk_reader.h"

#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_view_util.h"
#include "base/test/gtest_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/wtf/shared_buffer.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

scoped_refptr<SharedBuffer> CreateBuffer(std::string_view data) {
  return SharedBuffer::Create(base::span<const char>(data));
}

std::string ChunkToString(const Vector<char>& chunk) {
  return std::string(base::as_string_view(chunk));
}

std::vector<std::string> ReadAllChunks(SharedBufferChunkReader& reader,
                                       bool include_separator = false) {
  std::vector<std::string> chunks;
  Vector<char> chunk;
  while (reader.NextChunk(chunk, include_separator)) {
    chunks.push_back(ChunkToString(chunk));
  }
  // Verify repeated calls after EOF continue to return false.
  EXPECT_FALSE(reader.NextChunk(chunk, include_separator));
  return chunks;
}

}  // namespace

TEST(SharedBufferChunkReaderTest, CrLfBacktracking) {
  {
    SharedBufferChunkReader reader(CreateBuffer("line1\r\r\n--BoUnDaRy\r\n"),
                                   "\r\n");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("line1\r", "--BoUnDaRy"));
  }

  {
    SharedBufferChunkReader reader(CreateBuffer("a\r\r\r\nb\r\r\nc"), "\r\n");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("a\r\r", "b\r", "c"));
  }

  {
    SharedBufferChunkReader reader(CreateBuffer("line1\r\r\nline2"), "\r\n");
    EXPECT_THAT(ReadAllChunks(reader, /*include_separator=*/true),
                ElementsAre("line1\r\r\n", "line2"));
  }
}

TEST(SharedBufferChunkReaderTest, OverlappingSeparatorBacktracking) {
  {
    // Extra leading hyphens before a MIME boundary separator.
    SharedBufferChunkReader reader(CreateBuffer("body---BoUnDaRy\r\ntail"),
                                   "--BoUnDaRy");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("body-", "\r\ntail"));
  }

  {
    // Non-trivial overlapping prefix fallback ("abababac" vs "ababac").
    SharedBufferChunkReader reader(CreateBuffer("abababacrest"), "ababac");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("ab", "rest"));
  }

  {
    // Repeated prefix character ("aaaaab" vs "aaab").
    SharedBufferChunkReader reader(CreateBuffer("aaaaabend"), "aaab");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("aa", "end"));
  }

  {
    // Fallback skipping an intermediate prefix ("aaabaaac"): after matching
    // "aaabaaa" and seeing 'a' instead of 'c', the longest matching suffix is
    // "aaa" (index 3), not "aaab" (index 4).
    SharedBufferChunkReader reader(CreateBuffer("aaabaaaabaaacrest"),
                                   "aaabaaac");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("aaaba", "rest"));
  }

  {
    // Multi-step KMP prefix-table fallback during SetSeparator(): at index 15
    // ('b') of "abacabadabacababe", matched_prefix steps 7 -> 3 -> 1 before
    // matching separator[1] ('b') to record prefix_lengths[15] = 2.
    SharedBufferChunkReader reader(
        CreateBuffer("abacabadabacababacabadabacababetail"),
        "abacabadabacababe");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("abacabadabacab", "tail"));
  }

  {
    // Partial overlapping match that falls all the way back to a full mismatch.
    SharedBufferChunkReader reader(CreateBuffer("ababazrest"), "ababac");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("ababazrest"));
  }

  {
    // Multi-byte partial match restarting at separator[0].
    SharedBufferChunkReader reader(CreateBuffer("--Bo--BoUnDaRytail"),
                                   "--BoUnDaRy");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("--Bo", "tail"));
  }

  {
    // Full mismatch fallback followed by a valid separator match in the same
    // chunk.
    SharedBufferChunkReader reader(CreateBuffer("ababazababacrest"), "ababac");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("ababaz", "rest"));
  }

  {
    // include_separator=true with multi-byte backtracking, empty chunk, and
    // partial match at EOF.
    SharedBufferChunkReader reader(CreateBuffer("abababacababacabab"),
                                   "ababac");
    EXPECT_THAT(ReadAllChunks(reader, /*include_separator=*/true),
                ElementsAre("abababac", "ababac", "abab"));
  }

  {
    // Single-character separator.
    SharedBufferChunkReader reader(CreateBuffer("a\n\nb"), "\n");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("a", "", "b"));
  }

  {
    // Long repetitive separator and input exercising linear-time KMP fallback.
    std::string separator(10000, '-');
    separator.push_back('b');
    std::string input(50000, '-');
    input.push_back('b');
    input += "tail";

    SharedBufferChunkReader reader(CreateBuffer(input), separator);
    EXPECT_THAT(ReadAllChunks(reader),
                ElementsAre(std::string(40000, '-'), "tail"));
  }
}

TEST(SharedBufferChunkReaderTest, EmptyChunksAndEmptyBuffer) {
  {
    SharedBufferChunkReader reader(CreateBuffer("\r\na\r\n"), "\r\n");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("", "a"));
  }

  {
    SharedBufferChunkReader reader(CreateBuffer("\r\n\r\n"), "\r\n");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("", ""));
  }

  {
    SharedBufferChunkReader reader(SharedBuffer::Create(), "\r\n");
    EXPECT_THAT(ReadAllChunks(reader), IsEmpty());
  }
}

TEST(SharedBufferChunkReaderTest, BacktrackingAcrossSegmentBoundaries) {
  {
    // 1-byte segments crossing overlapping CRLF sequences.
    scoped_refptr<SharedBuffer> buffer = SharedBuffer::Create();
    const std::string_view input = "a\r\r\nb\r\r\r\nc";
    for (char c : input) {
      buffer->Append(base::span_from_ref(c));
    }
    ASSERT_EQ(input.size(), buffer->GetSegmentCount());

    SharedBufferChunkReader reader(buffer, "\r\n");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("a\r", "b\r\r", "c"));
  }

  {
    // Multi-segment buffer spanning both CR-CRLF and multi-byte overlapping
    // separator seams.
    auto buffer = SharedBuffer::Create();
    std::string seg1(5000, 'x');
    seg1 += "\r";
    std::string seg2 = "\r";
    std::string seg3 = "\n--a--a";
    std::string seg4 = "--abtail";
    buffer->Append(base::as_byte_span(seg1));
    buffer->Append(base::as_byte_span(seg2));
    buffer->Append(base::as_byte_span(seg3));
    buffer->Append(base::as_byte_span(seg4));
    ASSERT_EQ(4u, buffer->GetSegmentCount());

    SharedBufferChunkReader reader(buffer, "\r\n");
    Vector<char> chunk;
    ASSERT_TRUE(reader.NextChunk(chunk));
    EXPECT_EQ(std::string(5000, 'x') + "\r", ChunkToString(chunk));

    reader.SetSeparator("--a--ab");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("--a", "tail"));
  }
}

TEST(SharedBufferChunkReaderTest, PartialMatchAtEndOfBuffer) {
  {
    SharedBufferChunkReader reader(CreateBuffer("abc\r"), "\r\n");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("abc\r"));
  }

  {
    SharedBufferChunkReader reader(CreateBuffer("\r"), "\r\n");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("\r"));
  }

  {
    SharedBufferChunkReader reader(CreateBuffer("prefix---"), "--BoUnDaRy");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("prefix---"));
  }
}

TEST(SharedBufferChunkReaderTest, SetSeparatorMidStreamPeekAndEmptySeparator) {
  {
    SharedBufferChunkReader reader(CreateBuffer("hdr\r\ndata---BoUnDaRy--\r\n"),
                                   "\r\n");
    Vector<char> chunk;
    ASSERT_TRUE(reader.NextChunk(chunk));
    EXPECT_EQ("hdr", ChunkToString(chunk));

    reader.SetSeparator("--BoUnDaRy");
    ASSERT_TRUE(reader.NextChunk(chunk));
    EXPECT_EQ("data-", ChunkToString(chunk));

    Vector<char> peeked;
    ASSERT_EQ(2u, reader.Peek(peeked, 2));
    EXPECT_EQ("--", ChunkToString(peeked));

    reader.SetSeparator("\r\n");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("--"));
  }

  {
    scoped_refptr<SharedBuffer> buffer = SharedBuffer::Create();
    buffer->Append(base::span_from_cstring("abababac|first\r\r\nrest_part1"));
    buffer->Append(base::span_from_cstring("_part2"));

    SharedBufferChunkReader reader(buffer, "ababac");
    Vector<char> chunk;
    ASSERT_TRUE(reader.NextChunk(chunk));
    EXPECT_EQ("ab", ChunkToString(chunk));

    reader.SetSeparator("\r\n");
    ASSERT_TRUE(reader.NextChunk(chunk));
    EXPECT_EQ("|first\r", ChunkToString(chunk));

    reader.SetSeparator("");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("rest_part1_part2"));
  }

  {
    // Empty separator on a freshly constructed reader before any segment is
    // loaded.
    scoped_refptr<SharedBuffer> buffer = SharedBuffer::Create();
    buffer->Append(base::span_from_cstring("seg1_"));
    buffer->Append(base::span_from_cstring("seg2"));
    ASSERT_EQ(2u, buffer->GetSegmentCount());

    SharedBufferChunkReader reader(buffer, "");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("seg1_seg2"));
  }

  {
    // Empty separator on an empty buffer returns false via the empty-separator
    // path and clears any prior contents of `chunk`.
    SharedBufferChunkReader reader(SharedBuffer::Create(), "");
    Vector<char> chunk;
    chunk.push_back('x');
    EXPECT_FALSE(reader.NextChunk(chunk));
    EXPECT_TRUE(chunk.empty());
    EXPECT_FALSE(reader.NextChunk(chunk));
  }

  {
    // Mid-stream switch to empty separator right after a trailing separator at
    // exact buffer end.
    SharedBufferChunkReader reader(CreateBuffer("a\r\n"), "\r\n");
    Vector<char> chunk;
    ASSERT_TRUE(reader.NextChunk(chunk));
    EXPECT_EQ("a", ChunkToString(chunk));
    reader.SetSeparator("");
    EXPECT_FALSE(reader.NextChunk(chunk));
    EXPECT_TRUE(chunk.empty());
  }

  {
    // Switching from empty separator to non-empty separator before reading.
    SharedBufferChunkReader reader(CreateBuffer("a\r\r\nb"), "");
    reader.SetSeparator("\r\n");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("a\r", "b"));
  }

  {
    // Shrinking to multi-byte separators (>= 3 bytes) verifies prefix table
    // entries at indices >= 1 are recomputed in both directions: non-zero -> 0
    // ("aaaaab" -> "abac") and 0 -> non-zero ("abcdefg" -> "aaab").
    SharedBufferChunkReader reader(
        CreateBuffer("p1aaaaababbac|ababacabcdefgaaaabend"), "aaaaab");
    Vector<char> chunk;
    ASSERT_TRUE(reader.NextChunk(chunk));
    EXPECT_EQ("p1", ChunkToString(chunk));

    reader.SetSeparator("abac");
    ASSERT_TRUE(reader.NextChunk(chunk));
    EXPECT_EQ("abbac|ab", ChunkToString(chunk));

    reader.SetSeparator("abcdefg");
    ASSERT_TRUE(reader.NextChunk(chunk));
    EXPECT_TRUE(chunk.empty());

    reader.SetSeparator("aaab");
    EXPECT_THAT(ReadAllChunks(reader), ElementsAre("a", "end"));
  }
}

TEST(SharedBufferChunkReaderTest, PeekBeforeReadAcrossSegmentsAndAtEof) {
  scoped_refptr<SharedBuffer> buffer = SharedBuffer::Create();
  buffer->Append(base::span_from_cstring("data---BoUnDaRy"));
  buffer->Append(base::span_from_cstring("-"));
  buffer->Append(base::span_from_cstring("-\r\nrest"));
  ASSERT_EQ(3u, buffer->GetSegmentCount());

  SharedBufferChunkReader reader(buffer, "--BoUnDaRy");

  // Peek before the first NextChunk() reads from offset 0 without advancing.
  Vector<char> peeked;
  EXPECT_EQ(5u, reader.Peek(peeked, 5));
  EXPECT_EQ("data-", ChunkToString(peeked));

  // Backtracking match ending exactly at the end of segment 0 leaves
  // segment_index_ == segment_.size(); Peek() must span segments 1 and 2.
  Vector<char> chunk;
  ASSERT_TRUE(reader.NextChunk(chunk));
  EXPECT_EQ("data-", ChunkToString(chunk));
  EXPECT_EQ(2u, reader.Peek(peeked, 2));
  EXPECT_EQ("--", ChunkToString(peeked));

  // Requesting more bytes than remain returns all remaining bytes without
  // advancing reader state.
  EXPECT_EQ(8u, reader.Peek(peeked, 100));
  EXPECT_EQ("--\r\nrest", ChunkToString(peeked));

  // Empty separator with include_separator=true consumes remaining bytes as one
  // chunk and leaves Peek() at EOF returning 0 with `peeked` cleared.
  reader.SetSeparator("");
  EXPECT_THAT(ReadAllChunks(reader, /*include_separator=*/true),
              ElementsAre("--\r\nrest"));
  EXPECT_EQ(0u, reader.Peek(peeked, 2));
  EXPECT_TRUE(peeked.empty());
}

TEST(SharedBufferChunkReaderTest, NextChunkAsUtf8StringWithLatin1Fallback) {
  {
    SharedBufferChunkReader reader(
        CreateBuffer("caf\xC3\xA9\r\r\n\r\n\xFF\r\r\n"), "\r\n");
    EXPECT_EQ(String::FromUtf8("caf\xC3\xA9\r"),
              reader.NextChunkAsUtf8StringWithLatin1Fallback());

    String empty_line = reader.NextChunkAsUtf8StringWithLatin1Fallback();
    EXPECT_FALSE(empty_line.IsNull());
    EXPECT_TRUE(empty_line.empty());

    EXPECT_EQ(String::FromUtf8("\xC3\xBF\r"),
              reader.NextChunkAsUtf8StringWithLatin1Fallback());
    EXPECT_TRUE(reader.NextChunkAsUtf8StringWithLatin1Fallback().IsNull());
  }

  {
    SharedBufferChunkReader reader(CreateBuffer("a\r\r\nb\r"), "\r\n");
    EXPECT_EQ("a\r\r\n", reader.NextChunkAsUtf8StringWithLatin1Fallback(
                             /*include_separator=*/true));
    EXPECT_EQ("b\r", reader.NextChunkAsUtf8StringWithLatin1Fallback(
                         /*include_separator=*/true));
    EXPECT_TRUE(reader
                    .NextChunkAsUtf8StringWithLatin1Fallback(
                        /*include_separator=*/true)
                    .IsNull());
  }

  {
    SharedBufferChunkReader reader(SharedBuffer::Create(), "");
    EXPECT_TRUE(reader.NextChunkAsUtf8StringWithLatin1Fallback().IsNull());
  }
}

TEST(SharedBufferChunkReaderDeathTest, NullBuffer) {
  EXPECT_CHECK_DEATH({ SharedBufferChunkReader reader(nullptr, "\r\n"); });
}

}  // namespace blink

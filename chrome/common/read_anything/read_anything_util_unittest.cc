// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/common/read_anything/read_anything_util.h"

#include <string>

#include "base/strings/string_util.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

TEST(ReadAnythingUtilTest, CanonicalizeAiPlaybackFeedbackOtherText_Valid) {
  std::string text = "Needs \xEF\xBF\xBE clearer pacing";
  EXPECT_TRUE(CanonicalizeAiPlaybackFeedbackOtherText(text));
  EXPECT_EQ(text, "Needs \xEF\xBF\xBE clearer pacing");

  std::string exact_limit(kMaxAiPlaybackFeedbackOtherTextBytes, 'a');
  EXPECT_TRUE(CanonicalizeAiPlaybackFeedbackOtherText(exact_limit));
  EXPECT_EQ(exact_limit.size(), kMaxAiPlaybackFeedbackOtherTextBytes);
}

TEST(ReadAnythingUtilTest,
     CanonicalizeAiPlaybackFeedbackOtherText_SanitizesWhitespaceAndNuls) {
  std::string text("  Needs \0 clearer\0 pacing \n\t ", 29);
  EXPECT_FALSE(CanonicalizeAiPlaybackFeedbackOtherText(text));
  EXPECT_EQ(text, "Needs  clearer pacing");
  EXPECT_TRUE(CanonicalizeAiPlaybackFeedbackOtherText(text));
}

TEST(ReadAnythingUtilTest,
     CanonicalizeAiPlaybackFeedbackOtherText_ClearsEmptyOrInvalidUtf8) {
  std::string empty;
  EXPECT_FALSE(CanonicalizeAiPlaybackFeedbackOtherText(empty));
  EXPECT_TRUE(empty.empty());

  std::string whitespace_and_nul(" \t\0\n ", 5);
  EXPECT_FALSE(CanonicalizeAiPlaybackFeedbackOtherText(whitespace_and_nul));
  EXPECT_TRUE(whitespace_and_nul.empty());

  std::string invalid_utf8 = "bad\xff\xfeutf8";
  EXPECT_FALSE(CanonicalizeAiPlaybackFeedbackOtherText(invalid_utf8));
  EXPECT_TRUE(invalid_utf8.empty());
}

TEST(ReadAnythingUtilTest,
     CanonicalizeAiPlaybackFeedbackOtherText_TruncatesAtUtf8Boundary) {
  // Place a 3-byte UTF-8 sequence (U+20AC, EURO SIGN) straddling the byte cap.
  const std::string prefix(kMaxAiPlaybackFeedbackOtherTextBytes - 1, 'a');
  std::string text = prefix + "\xE2\x82\xAC" + "tail";
  EXPECT_FALSE(CanonicalizeAiPlaybackFeedbackOtherText(text));
  EXPECT_EQ(text, prefix);
  EXPECT_TRUE(base::IsStringUTF8AllowingNoncharacters(text));
  EXPECT_TRUE(CanonicalizeAiPlaybackFeedbackOtherText(text));

  // Trailing whitespace exposed by truncation is also trimmed so the output is
  // canonical.
  std::string trailing_spaces =
      "a" + std::string(kMaxAiPlaybackFeedbackOtherTextBytes, ' ') + "b";
  EXPECT_FALSE(CanonicalizeAiPlaybackFeedbackOtherText(trailing_spaces));
  EXPECT_EQ(trailing_spaces, "a");
  EXPECT_TRUE(CanonicalizeAiPlaybackFeedbackOtherText(trailing_spaces));

  // Leading whitespace is trimmed before applying the byte cap.
  std::string leading_spaces =
      std::string(kMaxAiPlaybackFeedbackOtherTextBytes, ' ') + "kept";
  EXPECT_FALSE(CanonicalizeAiPlaybackFeedbackOtherText(leading_spaces));
  EXPECT_EQ(leading_spaces, "kept");
  EXPECT_TRUE(CanonicalizeAiPlaybackFeedbackOtherText(leading_spaces));
}

}  // namespace

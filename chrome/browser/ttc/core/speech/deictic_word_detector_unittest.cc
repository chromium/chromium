// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/speech/deictic_word_detector.h"

#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {
namespace {

using Detection = DeicticWordDetector::Detection;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

TEST(DeicticWordDetectorTest, LanguageSupport) {
  EXPECT_TRUE(DeicticWordDetector::IsLanguageSupported("en"));
  EXPECT_TRUE(DeicticWordDetector::IsLanguageSupported("en-US"));
  EXPECT_TRUE(DeicticWordDetector::IsLanguageSupported("EN_gb"));
  EXPECT_FALSE(DeicticWordDetector::IsLanguageSupported("fr-FR"));
  EXPECT_FALSE(DeicticWordDetector::IsLanguageSupported(""));
}

TEST(DeicticWordDetectorTest, UnsupportedLanguageDetectsNothing) {
  DeicticWordDetector detector("fr-FR");
  EXPECT_THAT(
      detector.ProcessHypothesis("what is this", /*is_final=*/false).detected,
      IsEmpty());
}

TEST(DeicticWordDetectorTest, DetectsAllEnglishDeicticWords) {
  DeicticWordDetector detector("en-US");
  auto update = detector.ProcessHypothesis("this that here there these those",
                                           /*is_final=*/true);
  EXPECT_THAT(update.detected,
              ElementsAre(Detection{1, "this"}, Detection{2, "that"},
                          Detection{3, "here"}, Detection{4, "there"},
                          Detection{5, "these"}, Detection{6, "those"}));
}

TEST(DeicticWordDetectorTest, CasePunctuationAndContractions) {
  DeicticWordDetector detector("en-US");
  auto update = detector.ProcessHypothesis(
      "What's THIS? That's HERE, and there's more!", /*is_final=*/true);
  EXPECT_THAT(update.detected,
              ElementsAre(Detection{1, "this"}, Detection{2, "that"},
                          Detection{3, "here"}, Detection{4, "there"}));
}

TEST(DeicticWordDetectorTest, DoesNotMatchSubstringsOfOtherWords) {
  DeicticWordDetector detector("en-US");
  EXPECT_THAT(
      detector.ProcessHypothesis("therefore whistle gather", /*is_final=*/true)
          .detected,
      IsEmpty());
}

TEST(DeicticWordDetectorTest, GrowingPartialsDoNotDuplicateDetections) {
  DeicticWordDetector detector("en-US");
  EXPECT_THAT(
      detector.ProcessHypothesis("what is", /*is_final=*/false).detected,
      IsEmpty());
  EXPECT_THAT(
      detector.ProcessHypothesis("what is this", /*is_final=*/false).detected,
      ElementsAre(Detection{1, "this"}));
  EXPECT_THAT(detector.ProcessHypothesis("what is this and", /*is_final=*/false)
                  .detected,
              IsEmpty());
  EXPECT_THAT(
      detector.ProcessHypothesis("what is this and that", /*is_final=*/false)
          .detected,
      ElementsAre(Detection{2, "that"}));
  EXPECT_THAT(
      detector.ProcessHypothesis("what is this and that", /*is_final=*/true)
          .detected,
      IsEmpty());
}

TEST(DeicticWordDetectorTest, RepeatedWordGetsSeparateSlots) {
  DeicticWordDetector detector("en-US");
  EXPECT_THAT(
      detector.ProcessHypothesis("from here", /*is_final=*/false).detected,
      ElementsAre(Detection{1, "here"}));
  EXPECT_THAT(detector.ProcessHypothesis("from here to here", /*is_final=*/true)
                  .detected,
              ElementsAre(Detection{2, "here"}));
}

TEST(DeicticWordDetectorTest, FinalSettlesSegmentForNextUtterance) {
  DeicticWordDetector detector("en-US");
  EXPECT_THAT(detector.ProcessHypothesis("this", /*is_final=*/false).detected,
              ElementsAre(Detection{1, "this"}));
  EXPECT_THAT(detector.ProcessHypothesis("this", /*is_final=*/true).detected,
              IsEmpty());

  // The same text in the next segment starts a new slot with a higher id.
  EXPECT_THAT(detector.ProcessHypothesis("this", /*is_final=*/false).detected,
              ElementsAre(Detection{2, "this"}));
}

TEST(DeicticWordDetectorTest, ResetStartsNewSegment) {
  DeicticWordDetector detector("en-US");
  EXPECT_THAT(detector.ProcessHypothesis("this", /*is_final=*/false).detected,
              ElementsAre(Detection{1, "this"}));
  detector.Reset();
  EXPECT_THAT(detector.ProcessHypothesis("this", /*is_final=*/false).detected,
              ElementsAre(Detection{2, "this"}));
}

}  // namespace
}  // namespace ttc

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
              ElementsAre(Detection{1, "this", 0}, Detection{2, "that", 1},
                          Detection{3, "here", 2}, Detection{4, "there", 3},
                          Detection{5, "these", 4}, Detection{6, "those", 5}));
}

TEST(DeicticWordDetectorTest, CasePunctuationAndContractions) {
  DeicticWordDetector detector("en-US");
  auto update = detector.ProcessHypothesis(
      "What's THIS? That's HERE, and there's more!", /*is_final=*/true);
  EXPECT_THAT(update.detected,
              ElementsAre(Detection{1, "this", 2}, Detection{2, "that", 3},
                          Detection{3, "here", 5}, Detection{4, "there", 7}));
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
      ElementsAre(Detection{1, "this", 2}));
  EXPECT_THAT(detector.ProcessHypothesis("what is this and", /*is_final=*/false)
                  .detected,
              IsEmpty());
  EXPECT_THAT(
      detector.ProcessHypothesis("what is this and that", /*is_final=*/false)
          .detected,
      ElementsAre(Detection{2, "that", 4}));
  EXPECT_THAT(
      detector.ProcessHypothesis("what is this and that", /*is_final=*/true)
          .detected,
      IsEmpty());
}

TEST(DeicticWordDetectorTest, RepeatedWordGetsSeparateSlots) {
  DeicticWordDetector detector("en-US");
  EXPECT_THAT(
      detector.ProcessHypothesis("from here", /*is_final=*/false).detected,
      ElementsAre(Detection{1, "here", 1}));
  EXPECT_THAT(detector.ProcessHypothesis("from here to here", /*is_final=*/true)
                  .detected,
              ElementsAre(Detection{2, "here", 3}));
}

TEST(DeicticWordDetectorTest, FinalSettlesSegmentForNextUtterance) {
  DeicticWordDetector detector("en-US");
  EXPECT_THAT(detector.ProcessHypothesis("this", /*is_final=*/false).detected,
              ElementsAre(Detection{1, "this", 0}));
  EXPECT_THAT(detector.ProcessHypothesis("this", /*is_final=*/true).detected,
              IsEmpty());

  // The same text in the next segment starts a new slot with a higher id.
  EXPECT_THAT(detector.ProcessHypothesis("this", /*is_final=*/false).detected,
              ElementsAre(Detection{2, "this", 0}));
}

TEST(DeicticWordDetectorTest, ResetStartsNewSegment) {
  DeicticWordDetector detector("en-US");
  EXPECT_THAT(detector.ProcessHypothesis("this", /*is_final=*/false).detected,
              ElementsAre(Detection{1, "this", 0}));
  detector.Reset();
  EXPECT_THAT(detector.ProcessHypothesis("this", /*is_final=*/false).detected,
              ElementsAre(Detection{2, "this", 0}));
}

TEST(DeicticWordDetectorTest, RetractsRevisedHypothesisSequence) {
  DeicticWordDetector detector("en-US");

  auto first = detector.ProcessHypothesis("Here", /*is_final=*/false);
  EXPECT_THAT(first.detected, ElementsAre(Detection{1, "here", 0}));
  EXPECT_THAT(first.retracted_slot_ids, IsEmpty());

  auto second = detector.ProcessHypothesis("Clear the", /*is_final=*/false);
  EXPECT_THAT(second.detected, IsEmpty());
  EXPECT_THAT(second.retracted_slot_ids, ElementsAre(1));

  auto third = detector.ProcessHypothesis("Clear the textbox over there",
                                          /*is_final=*/false);
  EXPECT_THAT(third.detected, ElementsAre(Detection{2, "there", 4}));
  EXPECT_THAT(third.retracted_slot_ids, IsEmpty());

  auto settled = detector.ProcessHypothesis("Clear the textbox over there",
                                            /*is_final=*/true);
  EXPECT_THAT(settled.detected, IsEmpty());
  EXPECT_THAT(settled.retracted_slot_ids, IsEmpty());
  EXPECT_THAT(settled.surviving, ElementsAre(Detection{2, "there", 4}));
}

TEST(DeicticWordDetectorTest, MidWordGrowthAtEndOfPartial) {
  DeicticWordDetector detector("en-US");

  // "the" growing into "these" detects "these".
  auto first = detector.ProcessHypothesis("the", /*is_final=*/false);
  EXPECT_THAT(first.detected, IsEmpty());
  EXPECT_THAT(first.retracted_slot_ids, IsEmpty());

  auto grown = detector.ProcessHypothesis("these", /*is_final=*/true);
  EXPECT_THAT(grown.detected, ElementsAre(Detection{1, "these", 0}));
  EXPECT_THAT(grown.retracted_slot_ids, IsEmpty());

  // "there" growing into "therefore" reports "there" at once, then retracts it.
  auto partial = detector.ProcessHypothesis("go there", /*is_final=*/false);
  EXPECT_THAT(partial.detected, ElementsAre(Detection{2, "there", 1}));
  EXPECT_THAT(partial.retracted_slot_ids, IsEmpty());

  auto retracted =
      detector.ProcessHypothesis("go therefore", /*is_final=*/true);
  EXPECT_THAT(retracted.detected, IsEmpty());
  EXPECT_THAT(retracted.retracted_slot_ids, ElementsAre(2));
}

TEST(DeicticWordDetectorTest, RetractsReplacedAndTruncatedWords) {
  DeicticWordDetector detector("en-US");

  // Replacing one deictic word with another retracts the old slot and opens a
  // new one.
  EXPECT_THAT(
      detector.ProcessHypothesis("look at this", /*is_final=*/false).detected,
      ElementsAre(Detection{1, "this", 2}));
  auto replaced = detector.ProcessHypothesis("look at that", /*is_final=*/true);
  EXPECT_THAT(replaced.retracted_slot_ids, ElementsAre(1));
  EXPECT_THAT(replaced.detected, ElementsAre(Detection{2, "that", 2}));

  // Truncating the tail retracts only the removed word.
  EXPECT_THAT(
      detector.ProcessHypothesis("this and that", /*is_final=*/false).detected,
      ElementsAre(Detection{3, "this", 0}, Detection{4, "that", 2}));
  auto truncated = detector.ProcessHypothesis("this", /*is_final=*/true);
  EXPECT_THAT(truncated.retracted_slot_ids, ElementsAre(4));
  EXPECT_THAT(truncated.detected, IsEmpty());
  EXPECT_THAT(truncated.surviving, ElementsAre(Detection{3, "this", 0}));
}

TEST(DeicticWordDetectorTest, EmptyFinalRetractsAllUnsettledSlots) {
  DeicticWordDetector detector("en-US");

  EXPECT_THAT(
      detector.ProcessHypothesis("look at this and that", /*is_final=*/false)
          .detected,
      ElementsAre(Detection{1, "this", 2}, Detection{2, "that", 4}));

  // A recognizer may finalize a noisy partial as empty text; all unsettled
  // slots must be retracted.
  auto empty_final = detector.ProcessHypothesis("", /*is_final=*/true);
  EXPECT_THAT(empty_final.retracted_slot_ids, ElementsAre(1, 2));
  EXPECT_THAT(empty_final.detected, IsEmpty());
}

TEST(DeicticWordDetectorTest, MatchesByPositionNotCountAndNeverRetractsFinal) {
  DeicticWordDetector detector("en-US");

  // Same word appearing later after a full rewrite retracts the first slot and
  // opens a new slot.
  EXPECT_THAT(
      detector.ProcessHypothesis("this is nice", /*is_final=*/false).detected,
      ElementsAre(Detection{1, "this", 0}));
  auto rewritten =
      detector.ProcessHypothesis("no wait this", /*is_final=*/true);
  EXPECT_THAT(rewritten.retracted_slot_ids, ElementsAre(1));
  EXPECT_THAT(rewritten.detected, ElementsAre(Detection{2, "this", 2}));

  // Once settled by a final hypothesis, the next segment cannot retract it.
  auto next_segment =
      detector.ProcessHypothesis("never mind", /*is_final=*/true);
  EXPECT_THAT(next_segment.retracted_slot_ids, IsEmpty());
  EXPECT_THAT(next_segment.detected, IsEmpty());
}

TEST(DeicticWordDetectorTest, EarlierWordRevisionKeepsMatchingSlot) {
  DeicticWordDetector detector("en-US");

  EXPECT_THAT(
      detector.ProcessHypothesis("click on this", /*is_final=*/false).detected,
      ElementsAre(Detection{1, "this", 2}));
  auto revised = detector.ProcessHypothesis("click in this", /*is_final=*/true);
  EXPECT_THAT(revised.retracted_slot_ids, IsEmpty());
  EXPECT_THAT(revised.detected, IsEmpty());
  EXPECT_THAT(revised.surviving, ElementsAre(Detection{1, "this", 2}));
}

TEST(DeicticWordDetectorTest, SameIndexWordInsideChangedRegionSurvives) {
  DeicticWordDetector detector("en-US");

  // Edits on both sides of "this" put it inside the revised middle region at
  // the same index; slot 1 survives and only "here" is added.
  EXPECT_THAT(
      detector.ProcessHypothesis("on this hear", /*is_final=*/false).detected,
      ElementsAre(Detection{1, "this", 1}));
  auto revised = detector.ProcessHypothesis("in this here", /*is_final=*/true);
  EXPECT_THAT(revised.retracted_slot_ids, IsEmpty());
  EXPECT_THAT(revised.detected, ElementsAre(Detection{2, "here", 2}));
  EXPECT_THAT(revised.surviving, ElementsAre(Detection{1, "this", 1}));
}

TEST(DeicticWordDetectorTest, InsertedOrDeletedWordBeforeSlotShiftsSlot) {
  DeicticWordDetector detector("en-US");

  EXPECT_THAT(
      detector.ProcessHypothesis("look at this", /*is_final=*/false).detected,
      ElementsAre(Detection{1, "this", 2}));

  // Inserting a word before "this" shifts its slot without retracting or
  // re-detecting it.
  auto inserted =
      detector.ProcessHypothesis("look over at this", /*is_final=*/false);
  EXPECT_THAT(inserted.retracted_slot_ids, IsEmpty());
  EXPECT_THAT(inserted.detected, IsEmpty());
  EXPECT_THAT(inserted.surviving, ElementsAre(Detection{1, "this", 3}));

  // Dropping the inserted word shifts the slot back without churning it.
  auto deleted = detector.ProcessHypothesis("look at this", /*is_final=*/false);
  EXPECT_THAT(deleted.retracted_slot_ids, IsEmpty());
  EXPECT_THAT(deleted.detected, IsEmpty());
  EXPECT_THAT(deleted.surviving, ElementsAre(Detection{1, "this", 2}));

  // A subsequent replacement still retracts the original slot id.
  auto replaced = detector.ProcessHypothesis("look at that", /*is_final=*/true);
  EXPECT_THAT(replaced.retracted_slot_ids, ElementsAre(1));
  EXPECT_THAT(replaced.detected, ElementsAre(Detection{2, "that", 2}));
  EXPECT_THAT(replaced.surviving, IsEmpty());
}

TEST(DeicticWordDetectorTest, InsertionBetweenTwoDeicticWordsPreservesBoth) {
  DeicticWordDetector detector("en-US");

  EXPECT_THAT(
      detector.ProcessHypothesis("this is here", /*is_final=*/false).detected,
      ElementsAre(Detection{1, "this", 0}, Detection{2, "here", 2}));
  auto updated = detector.ProcessHypothesis("this and that is here",
                                            /*is_final=*/true);
  EXPECT_THAT(updated.retracted_slot_ids, IsEmpty());
  EXPECT_THAT(updated.detected, ElementsAre(Detection{3, "that", 2}));
  EXPECT_THAT(updated.surviving,
              ElementsAre(Detection{1, "this", 0}, Detection{2, "here", 4}));

  // Final hypothesis settled the segment, so the next segment starts fresh.
  auto next = detector.ProcessHypothesis("this", /*is_final=*/false);
  EXPECT_THAT(next.surviving, IsEmpty());
  EXPECT_THAT(next.detected, ElementsAre(Detection{4, "this", 0}));
}

}  // namespace
}  // namespace ttc

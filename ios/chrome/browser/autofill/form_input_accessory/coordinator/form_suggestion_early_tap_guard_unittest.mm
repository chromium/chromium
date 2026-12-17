// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/form_input_accessory/coordinator/form_suggestion_early_tap_guard.h"

#import <cstdint>
#import <optional>
#import <utility>

#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_mock_clock_override.h"
#import "base/time/time.h"
#import "components/autofill/core/browser/suggestions/suggestion.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

// Returns a `TargetField` for `field_id` in the default test frame and form.
FormSuggestionEarlyTapGuard::TargetField TargetFieldForId(uint64_t field_id) {
  return {
      .frame_id = "frame-1",
      .form_renderer_id = autofill::FormRendererId(1),
      .field_renderer_id = autofill::FieldRendererId(field_id),
  };
}

// Returns an address suggestion with `value` and optional transient `params`.
FormSuggestion* CreateSuggestion(
    NSString* value,
    std::optional<autofill::FormActivityParams> params = std::nullopt) {
  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:value
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kAddressEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  suggestion.params = std::move(params);
  return suggestion;
}

class FormSuggestionEarlyTapGuardTest : public PlatformTest {
 protected:
  FormSuggestionEarlyTapGuardTest()
      : guard_(kIgnoreEarlyTapsOnSuggestionsDuration) {}

  base::ScopedMockClockOverride clock_;
  FormSuggestionEarlyTapGuard guard_;
};

// Tests that a tap immediately after suggestions are shown is ignored and logs
// a 0ms elapsed sample.
TEST_F(FormSuggestionEarlyTapGuardTest, IgnoresTapImmediatelyAfterShown) {
  base::HistogramTester histogram_tester;
  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Alice") ]);
  guard_.SetSurfaceVisible(true);

  const base::TimeTicks tap_time = base::TimeTicks::Now();
  EXPECT_TRUE(guard_.ShouldIgnoreTap(tap_time));
  guard_.RecordCompletedTap(/*ignored=*/true, tap_time);
  histogram_tester.ExpectUniqueSample(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", true, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap",
      base::Milliseconds(0), 1);
}

// Tests that a tap 1ms before the protection delay elapses is still ignored.
TEST_F(FormSuggestionEarlyTapGuardTest, IgnoresTapJustBeforeDelayElapses) {
  base::HistogramTester histogram_tester;
  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Alice") ]);
  guard_.SetSurfaceVisible(true);

  const base::TimeDelta elapsed =
      kIgnoreEarlyTapsOnSuggestionsDuration - base::Milliseconds(1);
  clock_.Advance(elapsed);

  const base::TimeTicks tap_time = base::TimeTicks::Now();
  EXPECT_TRUE(guard_.ShouldIgnoreTap(tap_time));
  guard_.RecordCompletedTap(/*ignored=*/true, tap_time);
  histogram_tester.ExpectUniqueSample(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", true, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap", elapsed,
      1);
}

// Tests that a tap right when the protection delay elapses is accepted.
TEST_F(FormSuggestionEarlyTapGuardTest, AcceptsTapOnceDelayElapses) {
  base::HistogramTester histogram_tester;
  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Alice") ]);
  guard_.SetSurfaceVisible(true);

  clock_.Advance(kIgnoreEarlyTapsOnSuggestionsDuration);

  const base::TimeTicks tap_time = base::TimeTicks::Now();
  EXPECT_FALSE(guard_.ShouldIgnoreTap(tap_time));
  guard_.RecordCompletedTap(/*ignored=*/false, tap_time);
  histogram_tester.ExpectUniqueSample(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", false, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap",
      kIgnoreEarlyTapsOnSuggestionsDuration, 1);
}

// Tests that a tap whose touch began during the lockout is still ignored even
// when evaluated after the delay has elapsed.
TEST_F(FormSuggestionEarlyTapGuardTest,
       IgnoresTapStartedDuringDelayEvenWhenEvaluatedLater) {
  base::HistogramTester histogram_tester;
  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Alice") ]);
  guard_.SetSurfaceVisible(true);
  const base::TimeTicks touch_began_time = base::TimeTicks::Now();

  clock_.Advance(kIgnoreEarlyTapsOnSuggestionsDuration);

  EXPECT_TRUE(guard_.ShouldIgnoreTap(touch_began_time));
  guard_.RecordCompletedTap(/*ignored=*/true, touch_began_time);
  histogram_tester.ExpectUniqueSample(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", true, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap",
      base::Milliseconds(0), 1);
}

// Tests that a tap whose touch began before suggestions changed is ignored
// without emitting a negative elapsed-time sample.
TEST_F(FormSuggestionEarlyTapGuardTest,
       IgnoresTapStartedBeforeRefreshWithoutLoggingElapsedTime) {
  base::HistogramTester histogram_tester;
  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Alice") ]);
  guard_.SetSurfaceVisible(true);

  clock_.Advance(kIgnoreEarlyTapsOnSuggestionsDuration);
  const base::TimeTicks touch_began_time = base::TimeTicks::Now();

  clock_.Advance(base::Milliseconds(100));
  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Bob") ]);

  clock_.Advance(base::Milliseconds(100));
  EXPECT_TRUE(guard_.ShouldIgnoreTap(touch_began_time));
  guard_.RecordCompletedTap(/*ignored=*/true, touch_began_time);
  histogram_tester.ExpectUniqueSample(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", true, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap", 0);
}

// Tests that updating suggestions while hidden does not start the protection
// timer until the surface becomes visible.
TEST_F(FormSuggestionEarlyTapGuardTest,
       DoesNotStartTimerUntilSurfaceBecomesVisible) {
  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Alice") ]);
  clock_.Advance(kIgnoreEarlyTapsOnSuggestionsDuration);
  EXPECT_TRUE(guard_.ShouldIgnoreTap(base::TimeTicks::Now()));

  guard_.SetSurfaceVisible(true);
  EXPECT_TRUE(guard_.ShouldIgnoreTap(base::TimeTicks::Now()));

  clock_.Advance(kIgnoreEarlyTapsOnSuggestionsDuration);
  EXPECT_FALSE(guard_.ShouldIgnoreTap(base::TimeTicks::Now()));
}

// Tests that taps while suggestions are hidden are ignored without emitting an
// elapsed-time sample, and showing them again restarts the lockout.
TEST_F(FormSuggestionEarlyTapGuardTest,
       IgnoresTapWhileHiddenAndRestartsWhenVisibleAgain) {
  base::HistogramTester histogram_tester;
  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Alice") ]);
  guard_.SetSurfaceVisible(true);
  clock_.Advance(kIgnoreEarlyTapsOnSuggestionsDuration);

  guard_.SetSurfaceVisible(false);
  clock_.Advance(kIgnoreEarlyTapsOnSuggestionsDuration);

  const base::TimeTicks hidden_tap_time = base::TimeTicks::Now();
  EXPECT_TRUE(guard_.ShouldIgnoreTap(hidden_tap_time));
  guard_.RecordCompletedTap(/*ignored=*/true, hidden_tap_time);
  histogram_tester.ExpectUniqueSample(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", true, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap", 0);

  guard_.SetSurfaceVisible(true);
  EXPECT_TRUE(guard_.ShouldIgnoreTap(base::TimeTicks::Now()));

  clock_.Advance(kIgnoreEarlyTapsOnSuggestionsDuration);
  EXPECT_FALSE(guard_.ShouldIgnoreTap(base::TimeTicks::Now()));
}

// Tests that re-pushing equivalent suggestions for the same field keeps the
// protection window from restarting even when transient `params` differ.
TEST_F(FormSuggestionEarlyTapGuardTest,
       KeepsWindowWhenEquivalentSuggestionsUpdatedForSameField) {
  autofill::FormActivityParams focus_params;
  focus_params.type = autofill::FormActivityParams::ActivityType::kFocus;
  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Alice", focus_params) ]);
  guard_.SetSurfaceVisible(true);
  clock_.Advance(kIgnoreEarlyTapsOnSuggestionsDuration);

  autofill::FormActivityParams input_params;
  input_params.type = autofill::FormActivityParams::ActivityType::kInput;
  input_params.value = "A";
  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Alice", input_params) ]);
  EXPECT_FALSE(guard_.ShouldIgnoreTap(base::TimeTicks::Now()));
}

// Tests that pushing equivalent suggestions for a different target field
// restarts the protection window.
TEST_F(FormSuggestionEarlyTapGuardTest,
       RestartsWindowWhenTargetFieldChangesForEquivalentSuggestions) {
  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Alice") ]);
  guard_.SetSurfaceVisible(true);
  clock_.Advance(kIgnoreEarlyTapsOnSuggestionsDuration);

  guard_.OnSuggestionsUpdated(TargetFieldForId(11),
                              @[ CreateSuggestion(@"Alice") ]);
  EXPECT_TRUE(guard_.ShouldIgnoreTap(base::TimeTicks::Now()));

  clock_.Advance(kIgnoreEarlyTapsOnSuggestionsDuration);
  EXPECT_FALSE(guard_.ShouldIgnoreTap(base::TimeTicks::Now()));
}

// Tests that clearing suggestions clears the protection window so showing the
// same suggestions again restarts the lockout.
TEST_F(FormSuggestionEarlyTapGuardTest,
       ClearsWindowWhenSuggestionsBecomeEmpty) {
  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Alice") ]);
  guard_.SetSurfaceVisible(true);
  clock_.Advance(kIgnoreEarlyTapsOnSuggestionsDuration);

  guard_.OnSuggestionsUpdated(std::nullopt, @[]);
  EXPECT_TRUE(guard_.ShouldIgnoreTap(base::TimeTicks::Now()));

  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Alice") ]);
  EXPECT_TRUE(guard_.ShouldIgnoreTap(base::TimeTicks::Now()));
}

// Tests that when two touches overlap across the lockout boundary, only the
// later touch is accepted.
TEST_F(FormSuggestionEarlyTapGuardTest, OverlappingTouchesAcceptOnlyLateTouch) {
  base::HistogramTester histogram_tester;
  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Alice") ]);
  guard_.SetSurfaceVisible(true);

  clock_.Advance(base::Milliseconds(100));
  const base::TimeTicks early_touch_began_time = base::TimeTicks::Now();

  clock_.Advance(base::Milliseconds(500));
  const base::TimeTicks late_touch_began_time = base::TimeTicks::Now();

  clock_.Advance(base::Milliseconds(50));
  EXPECT_TRUE(guard_.ShouldIgnoreTap(early_touch_began_time));
  guard_.RecordCompletedTap(/*ignored=*/true, early_touch_began_time);
  EXPECT_FALSE(guard_.ShouldIgnoreTap(late_touch_began_time));
  guard_.RecordCompletedTap(/*ignored=*/false, late_touch_began_time);

  histogram_tester.ExpectBucketCount(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", true, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", false, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap", 2);
}

// Tests that a non-positive ignore duration disables tap rejection while still
// recording completion metrics.
TEST_F(FormSuggestionEarlyTapGuardTest, AllowsTapsWhenIgnoreDurationIsZero) {
  FormSuggestionEarlyTapGuard disabled_guard{base::TimeDelta()};
  base::HistogramTester histogram_tester;

  const base::TimeTicks hidden_tap_time = base::TimeTicks::Now();
  EXPECT_FALSE(disabled_guard.ShouldIgnoreTap(hidden_tap_time));
  disabled_guard.RecordCompletedTap(/*ignored=*/false, hidden_tap_time);

  disabled_guard.OnSuggestionsUpdated(TargetFieldForId(10),
                                      @[ CreateSuggestion(@"Alice") ]);
  disabled_guard.SetSurfaceVisible(true);
  const base::TimeTicks shown_tap_time = base::TimeTicks::Now();
  EXPECT_FALSE(disabled_guard.ShouldIgnoreTap(shown_tap_time));
  disabled_guard.RecordCompletedTap(/*ignored=*/false, shown_tap_time);

  histogram_tester.ExpectUniqueSample(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", false, 2);
  histogram_tester.ExpectUniqueTimeSample(
      "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap",
      base::Milliseconds(0), 1);
}

// Tests that consecutive updates with unknown (`std::nullopt`) target fields
// fail closed and restart the protection window.
TEST_F(FormSuggestionEarlyTapGuardTest,
       RestartsWindowWhenTargetFieldIsUnknown) {
  guard_.OnSuggestionsUpdated(std::nullopt, @[ CreateSuggestion(@"Alice") ]);
  guard_.SetSurfaceVisible(true);
  clock_.Advance(kIgnoreEarlyTapsOnSuggestionsDuration);
  EXPECT_FALSE(guard_.ShouldIgnoreTap(base::TimeTicks::Now()));

  guard_.OnSuggestionsUpdated(std::nullopt, @[ CreateSuggestion(@"Alice") ]);
  EXPECT_TRUE(guard_.ShouldIgnoreTap(base::TimeTicks::Now()));
}

// Tests that an absent touch-down timestamp fails closed without emitting an
// elapsed-time sample.
TEST_F(FormSuggestionEarlyTapGuardTest, FailsClosedWhenTouchBeganTimeIsAbsent) {
  base::HistogramTester histogram_tester;
  guard_.OnSuggestionsUpdated(TargetFieldForId(10),
                              @[ CreateSuggestion(@"Alice") ]);
  guard_.SetSurfaceVisible(true);
  clock_.Advance(kIgnoreEarlyTapsOnSuggestionsDuration);

  EXPECT_TRUE(guard_.ShouldIgnoreTap(std::nullopt));
  guard_.RecordCompletedTap(/*ignored=*/true, std::nullopt);
  histogram_tester.ExpectUniqueSample(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", true, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap", 0);
}

}  // namespace

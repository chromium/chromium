// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/form_input_accessory/coordinator/form_suggestion_early_tap_guard.h"

#import <optional>
#import <utility>

#import "base/metrics/histogram_functions.h"
#import "base/time/time.h"
#import "components/autofill/ios/browser/form_suggestion.h"

namespace {

// Histogram recording whether a completed keyboard accessory suggestion tap was
// ignored by the early-tap guard.
constexpr char kEarlyTapIgnoredHistogram[] =
    "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored";

// Histogram recording elapsed time between suggestions being shown and a
// completed keyboard accessory suggestion tap beginning.
constexpr char kTimeSinceSuggestionsShownOnTapHistogram[] =
    "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap";

// Returns true if `lhs` and `rhs` present the same ordered suggestions.
bool AreSuggestionsEquivalent(NSArray<FormSuggestion*>* lhs,
                              NSArray<FormSuggestion*>* rhs) {
  if (lhs.count != rhs.count) {
    return false;
  }
  for (NSUInteger i = 0; i < lhs.count; ++i) {
    if (![lhs[i] isEquivalentToSuggestion:rhs[i]]) {
      return false;
    }
  }
  return true;
}

}  // namespace

FormSuggestionEarlyTapGuard::FormSuggestionEarlyTapGuard(
    base::TimeDelta ignore_duration)
    : ignore_duration_(ignore_duration) {}

FormSuggestionEarlyTapGuard::~FormSuggestionEarlyTapGuard() = default;

void FormSuggestionEarlyTapGuard::OnSuggestionsUpdated(
    std::optional<TargetField> target_field,
    NSArray<FormSuggestion*>* suggestions) {
  if (suggestions.count == 0) {
    target_field_.reset();
    suggestions_ = nil;
    suggestions_shown_time_.reset();
    return;
  }

  // Keep the existing protection window when a keystroke re-pushes identical
  // suggestions for the same known field so typing then tapping a chip isn't
  // silently ignored. Unknown target fields fail closed and restart the window.
  const bool unchanged = suggestions_shown_time_.has_value() &&
                         target_field.has_value() &&
                         target_field_ == target_field &&
                         AreSuggestionsEquivalent(suggestions_, suggestions);
  target_field_ = std::move(target_field);
  suggestions_ = [suggestions copy];

  if (!surface_visible_) {
    suggestions_shown_time_.reset();
    return;
  }
  if (!unchanged) {
    suggestions_shown_time_ = base::TimeTicks::Now();
  }
}

void FormSuggestionEarlyTapGuard::SetSurfaceVisible(bool visible) {
  if (surface_visible_ == visible) {
    return;
  }
  surface_visible_ = visible;
  if (surface_visible_ && suggestions_.count > 0) {
    suggestions_shown_time_ = base::TimeTicks::Now();
  } else {
    suggestions_shown_time_.reset();
  }
}

bool FormSuggestionEarlyTapGuard::ShouldIgnoreTap(
    std::optional<base::TimeTicks> touch_began_time) const {
  if (!ignore_duration_.is_positive()) {
    return false;
  }
  const std::optional<base::TimeDelta> elapsed =
      ElapsedSinceShown(touch_began_time);
  return !elapsed.has_value() || *elapsed < ignore_duration_;
}

void FormSuggestionEarlyTapGuard::RecordCompletedTap(
    bool ignored,
    std::optional<base::TimeTicks> touch_began_time) const {
  base::UmaHistogramBoolean(kEarlyTapIgnoredHistogram, ignored);
  const std::optional<base::TimeDelta> elapsed =
      ElapsedSinceShown(touch_began_time);
  // Skip negative elapsed times, which happen when a touch began before the
  // protection window was restarted, so they aren't clamped into the 0ms
  // bucket.
  if (elapsed.has_value() && !elapsed->is_negative()) {
    base::UmaHistogramTimes(kTimeSinceSuggestionsShownOnTapHistogram, *elapsed);
  }
}

std::optional<base::TimeDelta> FormSuggestionEarlyTapGuard::ElapsedSinceShown(
    std::optional<base::TimeTicks> touch_began_time) const {
  if (!suggestions_shown_time_.has_value() || !touch_began_time.has_value()) {
    return std::nullopt;
  }
  return *touch_began_time - *suggestions_shown_time_;
}

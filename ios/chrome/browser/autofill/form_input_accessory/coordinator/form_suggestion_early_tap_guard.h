// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_FORM_INPUT_ACCESSORY_COORDINATOR_FORM_SUGGESTION_EARLY_TAP_GUARD_H_
#define IOS_CHROME_BROWSER_AUTOFILL_FORM_INPUT_ACCESSORY_COORDINATOR_FORM_SUGGESTION_EARLY_TAP_GUARD_H_

#import <Foundation/Foundation.h>

#import <optional>
#import <string>

#import "base/time/time.h"
#import "components/autofill/core/common/unique_ids.h"

@class FormSuggestion;

// Default duration during which taps on keyboard accessory suggestions are
// ignored after the displayed suggestions appear or change, mirroring
// `AutofillSuggestionController::kIgnoreEarlyClicksOnSuggestionsDuration`.
inline constexpr base::TimeDelta kIgnoreEarlyTapsOnSuggestionsDuration =
    base::Milliseconds(500);

// Tracks when keyboard accessory suggestions became visible and decides whether
// taps should be ignored to mitigate tapjacking.
// TODO(crbug.com/580920448): Retire once `AutofillSuggestionControllerIOS` owns
// early-tap protection for all keyboard accessory suggestion providers.
class FormSuggestionEarlyTapGuard {
 public:
  // Identifies the web form field associated with the displayed suggestions.
  struct TargetField {
    std::string frame_id;
    autofill::FormRendererId form_renderer_id;
    autofill::FieldRendererId field_renderer_id;

    bool operator==(const TargetField&) const = default;
  };

  // Creates a guard that ignores taps beginning earlier than `ignore_duration`
  // after suggestions appear or change. A non-positive `ignore_duration`
  // disables tap rejection while still recording completion metrics.
  explicit FormSuggestionEarlyTapGuard(base::TimeDelta ignore_duration);
  FormSuggestionEarlyTapGuard(const FormSuggestionEarlyTapGuard&) = delete;
  FormSuggestionEarlyTapGuard& operator=(const FormSuggestionEarlyTapGuard&) =
      delete;
  ~FormSuggestionEarlyTapGuard();

  // Updates the displayed suggestions for `target_field`. Restarts the
  // protection window when visible and the field or suggestions changed; clears
  // it when `suggestions` is empty.
  void OnSuggestionsUpdated(std::optional<TargetField> target_field,
                            NSArray<FormSuggestion*>* suggestions);

  // Updates whether the suggestion chips are visible on screen. Starts the
  // protection window when becoming visible with non-empty suggestions, and
  // clears it when hidden.
  void SetSurfaceVisible(bool visible);

  // Returns true if a tap whose touch began at `touch_began_time` should be
  // ignored. Fails closed when `touch_began_time` is absent and
  // `ignore_duration_` is positive.
  bool ShouldIgnoreTap(std::optional<base::TimeTicks> touch_began_time) const;

  // Records early-tap histograms for a completed tap whose touch began at
  // `touch_began_time` and was ignored (`ignored == true`) or accepted.
  void RecordCompletedTap(
      bool ignored,
      std::optional<base::TimeTicks> touch_began_time) const;

 private:
  // Returns elapsed time since suggestions were last shown, or `std::nullopt`
  // when suggestions are hidden, empty, or `touch_began_time` is absent.
  std::optional<base::TimeDelta> ElapsedSinceShown(
      std::optional<base::TimeTicks> touch_began_time) const;

  base::TimeDelta ignore_duration_;
  bool surface_visible_ = false;
  std::optional<TargetField> target_field_;
  NSArray<FormSuggestion*>* suggestions_ = nil;
  std::optional<base::TimeTicks> suggestions_shown_time_;
};

#endif  // IOS_CHROME_BROWSER_AUTOFILL_FORM_INPUT_ACCESSORY_COORDINATOR_FORM_SUGGESTION_EARLY_TAP_GUARD_H_

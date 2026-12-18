// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_HOTL_HOTL_TRANSCRIPT_MATCHER_H_
#define CHROME_BROWSER_TTC_CORE_HOTL_HOTL_TRANSCRIPT_MATCHER_H_

#include <string_view>

namespace ttc {

// Result of matching a finalized SODA speech transcript against the localized
// YES and NO confirmation keywords.
enum class HotlMatchResult {
  // Transcript contains the localized YES token sequence and does not contain
  // the localized NO token sequence.
  kYes,
  // Transcript contains the localized NO token sequence and does not contain
  // the localized YES token sequence.
  kNo,
  // Transcript contains at least one word token and valid distinct YES/NO
  // labels exist, but it contains neither keyword or contains both.
  kAmbiguous,
  // Transcript has no word tokens (for example, empty or punctuation-only), or
  // the localized YES/NO labels are empty or identical so matching cannot run.
  kIgnored,
};

// Matches a finalized user speech transcript against the localized UI
// confirmation labels (`IDS_TTC_CONFIRMATION_YES` and
// `IDS_TTC_CONFIRMATION_NO`). Matching is case-insensitive and works on whole
// words, so "yesterday" does not match "yes".
HotlMatchResult MatchHotlTranscript(std::u16string_view transcript);

// Matches `transcript` against explicit localized confirmation labels.
HotlMatchResult MatchHotlTranscriptForTesting(std::u16string_view transcript,
                                              std::u16string_view localized_yes,
                                              std::u16string_view localized_no);

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_HOTL_HOTL_TRANSCRIPT_MATCHER_H_

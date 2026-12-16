// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_SPEECH_DEICTIC_WORD_DETECTOR_H_
#define CHROME_BROWSER_TTC_CORE_SPEECH_DEICTIC_WORD_DETECTOR_H_

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

#include "base/memory/raw_span.h"

namespace ttc {

// Detects deictic words ("this", "that", "here", "there", "these", "those" in
// English) in a stream of speech recognition hypotheses. Each newly detected
// word starts a slot with a unique id so callers can pair it with a pointer
// position. If a later hypothesis in the same segment removes, replaces, or
// extends a word, its slot is retracted; a slot survives when its position
// shifts due to words inserted or removed earlier in the utterance. A final
// hypothesis settles the current segment; the next hypothesis begins a new
// segment.
class DeicticWordDetector {
 public:
  struct Detection {
    // Unique within one DeicticWordDetector. Ids start at 1 and only
    // increase, so 0 is never issued.
    uint64_t slot_id = 0;
    std::string word;
    size_t token_index = 0;

    bool operator==(const Detection&) const = default;
  };

  struct Update {
    Update();
    Update(const Update&);
    Update& operator=(const Update&);
    Update(Update&&);
    Update& operator=(Update&&);
    ~Update();

    std::vector<Detection> detected;
    // Previously detected slots that survived into this hypothesis, with
    // their current token indices (reported before Reset() if `is_final`).
    std::vector<Detection> surviving;
    // Slot ids reported by earlier calls in the same segment whose words were
    // removed, replaced, or extended. Each slot id is retracted at most once.
    std::vector<uint64_t> retracted_slot_ids;
  };

  // Returns whether `locale` (a BCP-47 tag such as "en-US" or "en") has a
  // deictic word table.
  static bool IsLanguageSupported(std::string_view locale);

  // Splits `text` into lowercase ASCII tokens using the same boundaries as
  // ProcessHypothesis().
  static std::vector<std::string> Tokenize(std::string_view text);

  // Creates a detector for `locale`. For an unsupported locale,
  // ProcessHypothesis() never reports detections.
  explicit DeicticWordDetector(std::string_view locale);
  DeicticWordDetector(const DeicticWordDetector&) = delete;
  DeicticWordDetector& operator=(const DeicticWordDetector&) = delete;
  ~DeicticWordDetector();

  // Processes the latest recognition hypothesis for the current segment.
  // `text` is the full text of the segment so far, not a delta from the
  // previous hypothesis. If `is_final` is true, settles the segment so the
  // next hypothesis starts a fresh segment.
  Update ProcessHypothesis(std::string_view text, bool is_final);

  // Clears state for the current unsettled segment (for example, when the
  // recognizer restarts mid-utterance). Any unsettled slots are dropped without
  // being reported in `retracted_slot_ids`.
  void Reset();

 private:
  struct ActiveSlot {
    size_t token_index = 0;
    uint64_t slot_id = 0;
    std::string_view word;
  };

  const base::raw_span<const std::string_view> words_;
  uint64_t next_slot_id_ = 1;
  std::vector<std::string> last_tokens_;
  std::vector<ActiveSlot> active_slots_;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_SPEECH_DEICTIC_WORD_DETECTOR_H_

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_INPUT_RATE_LIMIT_FILTER_H_
#define REMOTING_HOST_INPUT_RATE_LIMIT_FILTER_H_

#include <stddef.h>
#include <stdint.h>

#include <array>

#include "base/containers/flat_set.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "remoting/protocol/input_filter.h"

namespace remoting {

namespace protocol {
class InputStub;
class KeyEvent;
class TextEvent;
}  // namespace protocol

// Bounds the size and rate of remote input events before they reach the input
// tracker and the platform input injector. This keeps the amount of work
// queued for the injector small and keeps input events from being used as a
// high-volume data channel.
//
// Key and text events are metered by a token bucket. Every forwarded event
// consumes tokens. Events are dropped when not enough tokens remain (including
// text events whose cost exceeds the tokens available above the new-key
// reserve, repeated presses of a held key once only the new-key reserve
// remains, and unmatched key releases). Releases of keys that this filter
// previously forwarded as pressed are always forwarded, so dropping an event
// never leaves a key held down.
//
// The limits below are defaults chosen from estimates of legitimate input.
// They have not been measured against every client, so each one records the
// estimate it is based on.
class InputRateLimitFilter : public protocol::InputFilter {
 public:
  // Maximum length of TextEvent::text() in UTF-16 code units. Text events
  // carry IME commits, on-screen keyboard input, gesture typing, and
  // dictation, which are estimated to arrive a word to a paragraph at a time.
  static constexpr size_t kMaxTextEventLength = 512;

  // Key and text bucket. A key press or release costs one token and a text
  // event costs one token per UTF-16 code unit. Estimates: fast typing is 10
  // to 15 keystrokes per second (20 to 30 tokens), and key auto-repeat is
  // about 30 presses per second. The burst capacity absorbs short bursts above
  // the refill rate (such as automated keystroke input or back-to-back text
  // commits). Text events are forwarded all-or-nothing and must fit within the
  // tokens available above `kNewKeyTokenReserve`.
  static constexpr int kKeyAndTextBurstCapacity = 1024;
  static constexpr int kKeyAndTextRefillPerSecond = 50;

  // Tokens reserved in the key and text bucket so that repeated presses of an
  // already-held key or large text events cannot starve new key presses (such
  // as modifiers, Enter, or Backspace).
  static constexpr int kNewKeyTokenReserve = 32;

  // Maximum number of distinct keys tracked as held. This is larger than the
  // number of keys on a physical keyboard, so a client that releases the keys
  // it presses does not reach it.
  static constexpr size_t kMaxPressedKeys = 256;

  // Minimum interval between log messages reporting dropped events.
  static constexpr base::TimeDelta kDropLogInterval = base::Seconds(10);

  // `input_stub` may be null (events are not forwarded until set_input_stub()
  // is called). When non-null, `input_stub` must outlive this filter or be
  // cleared via set_input_stub(nullptr) before destruction.
  explicit InputRateLimitFilter(protocol::InputStub* input_stub);

  InputRateLimitFilter(const InputRateLimitFilter&) = delete;
  InputRateLimitFilter& operator=(const InputRateLimitFilter&) = delete;

  ~InputRateLimitFilter() override;

  // Forgets which keys are held. Must be called whenever the downstream
  // InputEventTracker releases its tracked inputs, so that the two stay
  // consistent.
  void ResetTrackedInputs();

  // protocol::InputStub overrides.
  void InjectKeyEvent(const protocol::KeyEvent& event) override;
  void InjectTextEvent(const protocol::TextEvent& event) override;

 private:
  enum class EventKind { kKey, kText, kMaxValue = kText };
  static constexpr size_t kEventKindCount =
      static_cast<size_t>(EventKind::kMaxValue) + 1;

  // Token bucket tracking micro-tokens for sub-token refill granularity, using
  // integer arithmetic so that refills are exact.
  class TokenBucket {
   public:
    TokenBucket(int burst_capacity, int refill_per_second);

    // Consumes `tokens` and returns true if that many are available.
    // Otherwise consumes nothing and returns false.
    bool TryConsume(int tokens);

    // Consumes `tokens` and returns true if at least `tokens + reserve_tokens`
    // are available, leaving at least `reserve_tokens` in the bucket.
    // Otherwise consumes nothing and returns false.
    bool TryConsumeLeavingReserve(int tokens, int reserve_tokens);

    // Consumes up to `tokens`, leaving the bucket empty if fewer are
    // available.
    void ConsumeUpTo(int tokens);

   private:
    void Refill();

    const int64_t capacity_micro_tokens_;
    const int64_t refill_per_second_;
    int64_t micro_tokens_;
    base::TimeTicks last_refill_time_;
  };

  // Counts a dropped event and logs the totals at most once per
  // `kDropLogInterval`.
  void OnEventDropped(EventKind kind);

  SEQUENCE_CHECKER(sequence_checker_);

  TokenBucket key_and_text_bucket_{kKeyAndTextBurstCapacity,
                                   kKeyAndTextRefillPerSecond};

  // Keys that have been forwarded as pressed and not yet released.
  base::flat_set<uint32_t> pressed_keys_;

  std::array<int, kEventKindCount> dropped_event_counts_{};
  base::TimeTicks last_drop_log_time_;
};

}  // namespace remoting

#endif  // REMOTING_HOST_INPUT_RATE_LIMIT_FILTER_H_

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/input_rate_limit_filter.h"

#include <algorithm>
#include <string>

#include "base/logging.h"
#include "base/numerics/clamped_math.h"
#include "base/strings/utf_string_conversions.h"
#include "remoting/proto/event.pb.h"
#include "remoting/protocol/input_stub.h"

namespace remoting {

namespace {

constexpr int64_t kMicroTokensPerToken = 1'000'000;

// A text event of the maximum length must fit in a full bucket while leaving
// the new-key reserve available.
static_assert(
    InputRateLimitFilter::kMaxTextEventLength +
        static_cast<size_t>(InputRateLimitFilter::kNewKeyTokenReserve) <=
    static_cast<size_t>(InputRateLimitFilter::kKeyAndTextBurstCapacity));
static_assert(InputRateLimitFilter::kNewKeyTokenReserve <
              InputRateLimitFilter::kKeyAndTextBurstCapacity);

}  // namespace

InputRateLimitFilter::TokenBucket::TokenBucket(int burst_capacity,
                                               int refill_per_second)
    : capacity_micro_tokens_(burst_capacity * kMicroTokensPerToken),
      refill_per_second_(refill_per_second),
      micro_tokens_(capacity_micro_tokens_) {}

void InputRateLimitFilter::TokenBucket::Refill() {
  base::TimeTicks now = base::TimeTicks::Now();
  if (last_refill_time_.is_null()) {
    last_refill_time_ = now;
    return;
  }
  base::TimeDelta elapsed = now - last_refill_time_;
  if (!elapsed.is_positive()) {
    return;
  }
  // One token per second is one micro-token per microsecond.
  int64_t refill = base::ClampMul(elapsed.InMicroseconds(), refill_per_second_);
  micro_tokens_ = std::min<int64_t>(capacity_micro_tokens_,
                                    base::ClampAdd(micro_tokens_, refill));
  last_refill_time_ = now;
}

bool InputRateLimitFilter::TokenBucket::TryConsume(int tokens) {
  return TryConsumeLeavingReserve(tokens, /*reserve_tokens=*/0);
}

bool InputRateLimitFilter::TokenBucket::TryConsumeLeavingReserve(
    int tokens,
    int reserve_tokens) {
  Refill();
  int64_t cost = tokens * kMicroTokensPerToken;
  int64_t required = (tokens + reserve_tokens) * kMicroTokensPerToken;
  if (micro_tokens_ < required) {
    return false;
  }
  micro_tokens_ -= cost;
  return true;
}

void InputRateLimitFilter::TokenBucket::ConsumeUpTo(int tokens) {
  Refill();
  micro_tokens_ =
      std::max<int64_t>(0, micro_tokens_ - tokens * kMicroTokensPerToken);
}

InputRateLimitFilter::InputRateLimitFilter(protocol::InputStub* input_stub)
    : InputFilter(input_stub) {
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

InputRateLimitFilter::~InputRateLimitFilter() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void InputRateLimitFilter::ResetTrackedInputs() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  pressed_keys_.clear();
}

void InputRateLimitFilter::InjectKeyEvent(const protocol::KeyEvent& event) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!event.has_pressed() || !event.has_usb_keycode()) {
    OnEventDropped(EventKind::kKey);
    return;
  }

  uint32_t keycode = event.usb_keycode();
  if (!event.pressed()) {
    if (pressed_keys_.erase(keycode) > 0) {
      // Always release a key that was forwarded as pressed.
      key_and_text_bucket_.ConsumeUpTo(1);
    } else if (!key_and_text_bucket_.TryConsume(1)) {
      OnEventDropped(EventKind::kKey);
      return;
    }
    InputFilter::InjectKeyEvent(event);
    return;
  }

  // A repeated press of a key that is already held does not add to the set,
  // and stops before exhausting the reserve for new keys.
  bool is_new_key = !pressed_keys_.contains(keycode);
  bool allowed = is_new_key ? (pressed_keys_.size() < kMaxPressedKeys &&
                               key_and_text_bucket_.TryConsume(1))
                            : key_and_text_bucket_.TryConsumeLeavingReserve(
                                  1, kNewKeyTokenReserve);
  if (!allowed) {
    OnEventDropped(EventKind::kKey);
    return;
  }
  pressed_keys_.insert(keycode);
  InputFilter::InjectKeyEvent(event);
}

void InputRateLimitFilter::InjectTextEvent(const protocol::TextEvent& event) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!event.has_text()) {
    OnEventDropped(EventKind::kText);
    return;
  }

  // The Windows injector converts text to UTF-16 and injects it one code unit
  // at a time (while other platforms inject per grapheme, code point, or
  // string), so UTF-16 code units are used for the length limit and the cost.
  // Each UTF-16 code unit maps to at most three UTF-8 bytes (1-3 bytes for BMP
  // code points and invalid-UTF-8 maximal subparts; 4 bytes for a 2-unit
  // surrogate pair), so reject larger payloads before converting. An empty text
  // event still costs one token.
  if (event.text().size() > kMaxTextEventLength * 3) {
    OnEventDropped(EventKind::kText);
    return;
  }
  std::u16string text = base::UTF8ToUTF16(event.text());
  if (text.size() > kMaxTextEventLength) {
    OnEventDropped(EventKind::kText);
    return;
  }
  int cost = std::max<int>(1, static_cast<int>(text.size()));
  if (!key_and_text_bucket_.TryConsumeLeavingReserve(cost,
                                                     kNewKeyTokenReserve)) {
    OnEventDropped(EventKind::kText);
    return;
  }
  InputFilter::InjectTextEvent(event);
}

void InputRateLimitFilter::OnEventDropped(EventKind kind) {
  // TODO: crbug.com/588598319 - Tell the client, with a generic response, when
  // an input event is dropped for exceeding a size or rate limit.
  ++dropped_event_counts_[static_cast<size_t>(kind)];

  base::TimeTicks now = base::TimeTicks::Now();
  if (!last_drop_log_time_.is_null() &&
      now - last_drop_log_time_ < kDropLogInterval) {
    return;
  }
  last_drop_log_time_ = now;
  LOG(WARNING) << "Dropped remote input events that exceeded input limits or "
               << "were malformed: key="
               << dropped_event_counts_[static_cast<size_t>(EventKind::kKey)]
               << " text="
               << dropped_event_counts_[static_cast<size_t>(EventKind::kText)];
  dropped_event_counts_.fill(0);
}

}  // namespace remoting

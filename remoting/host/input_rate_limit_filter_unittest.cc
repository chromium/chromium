// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/input_rate_limit_filter.h"

#include <stdint.h>

#include "base/logging.h"
#include "base/test/mock_log.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "remoting/proto/event.pb.h"
#include "remoting/protocol/protocol_mock_objects.h"
#include "remoting/protocol/test_event_matchers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {
namespace {

using protocol::KeyEvent;
using protocol::MockInputStub;
using protocol::test::EqualsKeyEvent;
using ::testing::_;
using ::testing::AnyNumber;
using ::testing::HasSubstr;

constexpr uint32_t kKeyA = 0x070004;
constexpr uint32_t kKeyB = 0x070005;
constexpr uint32_t kDrainKey = 0x070006;
constexpr uint32_t kLeftShift = 0x0700e1;

constexpr int kKeyBurst = InputRateLimitFilter::kKeyBurstCapacity;

// Exact refill interval for one token in the key bucket.
constexpr base::TimeDelta kOneKeyTokenTime =
    base::Seconds(1) / InputRateLimitFilter::kKeyRefillPerSecond;

// Long enough to refill the bucket completely.
constexpr base::TimeDelta kFullRefillTime = kKeyBurst * kOneKeyTokenTime;

static_assert(kKeyBurst % 2 == 0);
static_assert((InputRateLimitFilter::kNewKeyTokenReserve - 2) % 2 == 0);

KeyEvent MakeKeyEvent(uint32_t usb_keycode, bool pressed) {
  KeyEvent event;
  event.set_usb_keycode(usb_keycode);
  event.set_pressed(pressed);
  return event;
}

class InputRateLimitFilterTest : public testing::Test {
 protected:
  // Consumes `tokens` (must be even) from the key bucket without disturbing
  // keys held by the caller.
  void DrainKeyBucket(int tokens = kKeyBurst) {
    ASSERT_EQ(tokens % 2, 0);
    const int pairs = tokens / 2;
    EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kDrainKey, true)))
        .Times(pairs);
    EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kDrainKey, false)))
        .Times(pairs);
    for (int i = 0; i < pairs; ++i) {
      filter_.InjectKeyEvent(MakeKeyEvent(kDrainKey, true));
      filter_.InjectKeyEvent(MakeKeyEvent(kDrainKey, false));
    }
    testing::Mock::VerifyAndClearExpectations(&mock_stub_);
  }

  void ExpectKeyPairsForwarded(int expected_pairs, int attempts) {
    EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kKeyA, true)))
        .Times(expected_pairs);
    EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kKeyA, false)))
        .Times(expected_pairs);
    for (int i = 0; i < attempts; ++i) {
      filter_.InjectKeyEvent(MakeKeyEvent(kKeyA, true));
      filter_.InjectKeyEvent(MakeKeyEvent(kKeyA, false));
    }
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  testing::StrictMock<MockInputStub> mock_stub_;
  InputRateLimitFilter filter_{&mock_stub_};
};

TEST_F(InputRateLimitFilterTest, KeyPressesAboveBurstCapacityAreDropped) {
  const int pairs = kKeyBurst / 2;
  ExpectKeyPairsForwarded(pairs, pairs + 10);
}

TEST_F(InputRateLimitFilterTest, KeyBucketRefillsOverTime) {
  DrainKeyBucket();

  task_environment_.FastForwardBy(base::Seconds(1));
  const int pairs = InputRateLimitFilter::kKeyRefillPerSecond / 2;
  ExpectKeyPairsForwarded(pairs, pairs + 10);
}

TEST_F(InputRateLimitFilterTest, KeyRepeatStopsAtReserveSoNewKeysAreForwarded) {
  // First press plus repeats consume down to the reserve; further repeats are
  // dropped.
  const int expected_presses =
      kKeyBurst - InputRateLimitFilter::kNewKeyTokenReserve;
  EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kKeyA, true)))
      .Times(expected_presses);
  for (int i = 0; i < kKeyBurst + 20; ++i) {
    filter_.InjectKeyEvent(MakeKeyEvent(kKeyA, true));
  }
  testing::Mock::VerifyAndClearExpectations(&mock_stub_);

  // New key presses can still use the reserved tokens.
  {
    testing::InSequence sequence;
    EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kLeftShift, true)));
    EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kKeyB, true)));
  }
  filter_.InjectKeyEvent(MakeKeyEvent(kLeftShift, true));
  filter_.InjectKeyEvent(MakeKeyEvent(kKeyB, true));
  testing::Mock::VerifyAndClearExpectations(&mock_stub_);

  // Releasing the repeated key is still forwarded even after the bucket is
  // drained completely.
  DrainKeyBucket(InputRateLimitFilter::kNewKeyTokenReserve - 2);

  EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kKeyA, false)));
  filter_.InjectKeyEvent(MakeKeyEvent(kKeyA, false));
}

TEST_F(InputRateLimitFilterTest, HeldKeyReleaseConsumesTokenWhenAvailable) {
  EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kKeyA, true)));
  filter_.InjectKeyEvent(MakeKeyEvent(kKeyA, true));
  testing::Mock::VerifyAndClearExpectations(&mock_stub_);

  task_environment_.FastForwardBy(kFullRefillTime);
  DrainKeyBucket();

  // Refill two tokens; releasing the held key consumes one, leaving one for
  // kKeyB while kLeftShift is dropped.
  task_environment_.FastForwardBy(2 * kOneKeyTokenTime);
  {
    testing::InSequence sequence;
    EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kKeyA, false)));
    EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kKeyB, true)));
  }
  filter_.InjectKeyEvent(MakeKeyEvent(kKeyA, false));
  filter_.InjectKeyEvent(MakeKeyEvent(kKeyB, true));
  filter_.InjectKeyEvent(MakeKeyEvent(kLeftShift, true));
}

TEST_F(InputRateLimitFilterTest, HeldKeyReleaseIsForwardedWhenBucketIsEmpty) {
  EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kLeftShift, true)));
  filter_.InjectKeyEvent(MakeKeyEvent(kLeftShift, true));
  testing::Mock::VerifyAndClearExpectations(&mock_stub_);

  task_environment_.FastForwardBy(kFullRefillTime);
  DrainKeyBucket();

  EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kLeftShift, false)));
  filter_.InjectKeyEvent(MakeKeyEvent(kLeftShift, false));
  testing::Mock::VerifyAndClearExpectations(&mock_stub_);

  // Releasing when empty clamps the bucket at zero rather than going negative,
  // so refilling one token is enough for the next key press.
  task_environment_.FastForwardBy(kOneKeyTokenTime);
  EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kKeyB, true)));
  filter_.InjectKeyEvent(MakeKeyEvent(kKeyB, true));
}

TEST_F(InputRateLimitFilterTest,
       UnmatchedKeyReleaseIsDroppedWhenBucketIsEmpty) {
  DrainKeyBucket();

  EXPECT_CALL(mock_stub_, InjectKeyEvent(_)).Times(0);
  filter_.InjectKeyEvent(MakeKeyEvent(kKeyB, false));
}

TEST_F(InputRateLimitFilterTest, UnmatchedKeyReleaseIsForwardedWithTokens) {
  DrainKeyBucket();
  task_environment_.FastForwardBy(kOneKeyTokenTime);

  // An unmatched release consumes the refilled token, so the next press is
  // dropped.
  EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kKeyB, false)));
  filter_.InjectKeyEvent(MakeKeyEvent(kKeyB, false));
  filter_.InjectKeyEvent(MakeKeyEvent(kKeyB, true));
}

TEST_F(InputRateLimitFilterTest, NumberOfHeldKeysIsCapped) {
  constexpr uint32_t kFirstKey = 0x070000;
  const int max_keys = static_cast<int>(InputRateLimitFilter::kMaxPressedKeys);
  const uint32_t extra_key = kFirstKey + max_keys;

  EXPECT_CALL(mock_stub_, InjectKeyEvent(_)).Times(max_keys);
  for (int i = 0; i < max_keys; ++i) {
    filter_.InjectKeyEvent(MakeKeyEvent(kFirstKey + i, true));
    // Keep the bucket from running out before the cap is reached.
    task_environment_.FastForwardBy(base::Seconds(1));
  }
  testing::Mock::VerifyAndClearExpectations(&mock_stub_);

  // A press of another key is dropped while the maximum number are held.
  EXPECT_CALL(mock_stub_, InjectKeyEvent(_)).Times(0);
  filter_.InjectKeyEvent(MakeKeyEvent(extra_key, true));
  testing::Mock::VerifyAndClearExpectations(&mock_stub_);

  // A repeated press of a held key is still forwarded, and releasing a key
  // makes room for another.
  {
    testing::InSequence sequence;
    EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kFirstKey, true)));
    EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(kFirstKey, false)));
    EXPECT_CALL(mock_stub_, InjectKeyEvent(EqualsKeyEvent(extra_key, true)));
  }
  filter_.InjectKeyEvent(MakeKeyEvent(kFirstKey, true));
  filter_.InjectKeyEvent(MakeKeyEvent(kFirstKey, false));
  filter_.InjectKeyEvent(MakeKeyEvent(extra_key, true));
}

TEST_F(InputRateLimitFilterTest, ResetTrackedInputsForgetsHeldInputs) {
  EXPECT_CALL(mock_stub_, InjectKeyEvent(_));
  filter_.InjectKeyEvent(MakeKeyEvent(kKeyA, true));
  testing::Mock::VerifyAndClearExpectations(&mock_stub_);

  filter_.ResetTrackedInputs();
  task_environment_.FastForwardBy(kFullRefillTime);
  DrainKeyBucket();

  // This is not treated as the release of a held key, so it is dropped while
  // the bucket is empty.
  EXPECT_CALL(mock_stub_, InjectKeyEvent(_)).Times(0);
  filter_.InjectKeyEvent(MakeKeyEvent(kKeyA, false));
}

TEST_F(InputRateLimitFilterTest, MalformedKeyEventIsDropped) {
  EXPECT_CALL(mock_stub_, InjectKeyEvent(_)).Times(0);

  KeyEvent missing_pressed;
  missing_pressed.set_usb_keycode(kKeyA);
  filter_.InjectKeyEvent(missing_pressed);

  KeyEvent missing_keycode;
  missing_keycode.set_pressed(true);
  filter_.InjectKeyEvent(missing_keycode);
}

TEST_F(InputRateLimitFilterTest, DropLogIsThrottledByInterval) {
  base::test::MockLog log;
  EXPECT_CALL(log, Log(_, _, _, _, _)).Times(AnyNumber());
  {
    testing::InSequence sequence;
    EXPECT_CALL(log,
                Log(logging::LOGGING_WARNING, _, _, _, HasSubstr("key=1")));
    EXPECT_CALL(log,
                Log(logging::LOGGING_WARNING, _, _, _, HasSubstr("key=3")));
  }
  log.StartCapturingLogs();

  KeyEvent malformed_key;

  // First drop logs immediately; subsequent drops within the interval are
  // accumulated and logged on the next drop after the interval elapses.
  filter_.InjectKeyEvent(malformed_key);
  filter_.InjectKeyEvent(malformed_key);
  task_environment_.FastForwardBy(InputRateLimitFilter::kDropLogInterval -
                                  base::Seconds(1));
  filter_.InjectKeyEvent(malformed_key);

  task_environment_.FastForwardBy(base::Seconds(1));
  filter_.InjectKeyEvent(malformed_key);
}

}  // namespace
}  // namespace remoting

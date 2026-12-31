// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/gpm_pin_state.h"

#include <string>
#include <string_view>

#include "crypto/process_bound_string.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace trusted_vault {
namespace {

using testing::ElementsAre;

HashedGpmPin MakeHashedPin() {
  return HashedGpmPin(crypto::ProcessBoundString(
                          std::string(HashedGpmPin::kScryptHashSize, 'h')),
                      /*hash_salt=*/{1, 2, 3, 4},
                      /*hash_difficulty=*/16384, GpmPinForm::kArbitrary);
}

TEST(GpmPinStateTest, AcceptsPowerOfTwoDifficultyWithinSupportedRange) {
  EXPECT_TRUE(HashedGpmPin::IsValidScryptDifficulty(
      HashedGpmPin::kMinScryptDifficulty));
  EXPECT_TRUE(HashedGpmPin::IsValidScryptDifficulty(16384));
  EXPECT_TRUE(HashedGpmPin::IsValidScryptDifficulty(
      HashedGpmPin::kMaxScryptDifficulty));
}

TEST(GpmPinStateTest, RejectsDifficultyBelowMinimum) {
  EXPECT_FALSE(HashedGpmPin::IsValidScryptDifficulty(-1));
  EXPECT_FALSE(HashedGpmPin::IsValidScryptDifficulty(0));
  EXPECT_FALSE(HashedGpmPin::IsValidScryptDifficulty(
      HashedGpmPin::kMinScryptDifficulty - 1));
}

TEST(GpmPinStateTest, RejectsNonPowerOfTwoDifficulty) {
  EXPECT_FALSE(HashedGpmPin::IsValidScryptDifficulty(3));
  EXPECT_FALSE(HashedGpmPin::IsValidScryptDifficulty(10000));
}

TEST(GpmPinStateTest, RejectsDifficultyAboveMaximum) {
  EXPECT_FALSE(HashedGpmPin::IsValidScryptDifficulty(
      HashedGpmPin::kMaxScryptDifficulty * 2));
}

TEST(GpmPinStateTest, ClonesHashedGpmPinFields) {
  HashedGpmPin original = MakeHashedPin();

  HashedGpmPin copy = original.Clone();

  EXPECT_EQ(std::string_view(copy.scrypt_hash.secure_value()),
            std::string_view(original.scrypt_hash.secure_value()));
  EXPECT_THAT(copy.hash_salt, ElementsAre(1, 2, 3, 4));
  EXPECT_EQ(copy.hash_difficulty, 16384);
  EXPECT_EQ(copy.pin_form, GpmPinForm::kArbitrary);
}

TEST(GpmPinStateTest, ClonesGpmPinStateFields) {
  GpmPinState original(MakeHashedPin(), /*failed_attempts=*/3);

  GpmPinState copy = original.Clone();

  EXPECT_EQ(std::string_view(copy.hashed_pin.scrypt_hash.secure_value()),
            std::string_view(original.hashed_pin.scrypt_hash.secure_value()));
  EXPECT_THAT(copy.hashed_pin.hash_salt, ElementsAre(1, 2, 3, 4));
  EXPECT_EQ(copy.hashed_pin.hash_difficulty, 16384);
  EXPECT_EQ(copy.hashed_pin.pin_form, GpmPinForm::kArbitrary);
  EXPECT_EQ(copy.failed_attempts, 3);
}

TEST(GpmPinStateTest, IsNotLockedBelowMaxFailedAttempts) {
  GpmPinState state(MakeHashedPin(), GpmPinState::kMaxFailedAttempts - 1);

  EXPECT_FALSE(state.IsLocked());
}

TEST(GpmPinStateTest, IsLockedAtMaxFailedAttempts) {
  GpmPinState state(MakeHashedPin(), GpmPinState::kMaxFailedAttempts);

  EXPECT_TRUE(state.IsLocked());
}

}  // namespace
}  // namespace trusted_vault

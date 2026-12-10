// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/app/user_audio_end_signaller.h"

#include "base/test/bind.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {
namespace {

TEST(UserAudioEndSignallerTest, MuteAfterAudioSentInvokesCallbackOnce) {
  int send_count = 0;
  UserAudioEndSignaller signaller(
      base::BindLambdaForTesting([&]() { ++send_count; }));

  signaller.OnAudioSent();
  signaller.DidChangeMute(/*muted=*/true);
  EXPECT_EQ(send_count, 1);

  // Duplicate mute without intervening audio does not re-invoke.
  signaller.DidChangeMute(/*muted=*/true);
  EXPECT_EQ(send_count, 1);
}

TEST(UserAudioEndSignallerTest, MuteWithoutAudioSentDoesNotInvokeCallback) {
  int send_count = 0;
  UserAudioEndSignaller signaller(
      base::BindLambdaForTesting([&]() { ++send_count; }));

  signaller.DidChangeMute(/*muted=*/true);
  EXPECT_EQ(send_count, 0);
}

TEST(UserAudioEndSignallerTest,
     UnmuteDoesNotInvokeCallbackAndAllowsSubsequentSignal) {
  int send_count = 0;
  UserAudioEndSignaller signaller(
      base::BindLambdaForTesting([&]() { ++send_count; }));

  signaller.OnAudioSent();
  signaller.DidChangeMute(/*muted=*/true);
  EXPECT_EQ(send_count, 1);

  signaller.DidChangeMute(/*muted=*/false);
  EXPECT_EQ(send_count, 1);

  signaller.OnAudioSent();
  signaller.DidChangeMute(/*muted=*/true);
  EXPECT_EQ(send_count, 2);
}

TEST(UserAudioEndSignallerTest,
     OnAudioInterruptedClearsStateUntilNextAudioSent) {
  int send_count = 0;
  UserAudioEndSignaller signaller(
      base::BindLambdaForTesting([&]() { ++send_count; }));

  signaller.OnAudioSent();
  signaller.OnAudioInterrupted();
  signaller.DidChangeMute(/*muted=*/true);
  EXPECT_EQ(send_count, 0);

  signaller.OnAudioSent();
  signaller.DidChangeMute(/*muted=*/true);
  EXPECT_EQ(send_count, 1);
}

}  // namespace
}  // namespace ttc

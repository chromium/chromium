// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/speech/chrome_speech_recognition_manager_delegate.h"

#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include <limits>
#include <utility>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "content/public/browser/speech_recognition_event_listener.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_task_environment.h"
#else
#include <string>

#include "base/containers/flat_map.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/common/webui_url_constants.h"
#include "components/omnibox/common/omnibox_features.h"
#include "content/public/browser/speech_recognition_manager_delegate.h"
#include "url/gurl.h"
#include "url/origin.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace speech {

#if !BUILDFLAG(IS_ANDROID)
namespace {

base::flat_map<std::string, std::string> GetRoutingParamsForUrl(
    const GURL& url) {
  ChromeSpeechRecognitionManagerDelegate delegate;
  // `GetRoutingParams()` is protected in
  // `ChromeSpeechRecognitionManagerDelegate` and public in the content
  // interface.
  content::SpeechRecognitionManagerDelegate& content_delegate = delegate;
  return content_delegate.GetRoutingParams(url::Origin::Create(url));
}

}  // namespace

TEST(ChromeSpeechRecognitionManagerDelegateTest, NtpRoutingParams) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kVoiceSearchCoherenceSearchbox);

  base::flat_map<std::string, std::string> expected = {
      {"client", "chrome-ntp"},
      {"condition", "search"},
  };
  EXPECT_EQ(expected,
            GetRoutingParamsForUrl(GURL(chrome::kChromeUINewTabPageURL)));
}

TEST(ChromeSpeechRecognitionManagerDelegateTest,
     NoRoutingParamsWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::kVoiceSearchCoherenceSearchbox);

  EXPECT_TRUE(
      GetRoutingParamsForUrl(GURL(chrome::kChromeUINewTabPageURL)).empty());
}

TEST(ChromeSpeechRecognitionManagerDelegateTest,
     NoRoutingParamsForOtherOrigins) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kVoiceSearchCoherenceSearchbox);

  EXPECT_TRUE(GetRoutingParamsForUrl(GURL("https://www.example.com/")).empty());
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
namespace {

class TestSpeechRecognitionManagerDelegate
    : public ChromeSpeechRecognitionManagerDelegate {
 public:
  const std::vector<std::pair<int, float>>& forwarded_updates() const {
    return forwarded_updates_;
  }

 protected:
  void ForwardAudioLevelToUI(int session_id, float level) override {
    forwarded_updates_.emplace_back(session_id, level);
  }

 private:
  std::vector<std::pair<int, float>> forwarded_updates_;
};

}  // namespace

TEST(ChromeSpeechRecognitionManagerDelegateTest,
     NormalizeSpeechAudioLevelMapsSnrAboveNoiseFloor) {
  constexpr float kAndroidNoiseVolume = 2.0f / 12.0f;

  // Ambient silence (<= 0 dB) maps to 0.0 rather than a 16.7% baseline.
  EXPECT_FLOAT_EQ(
      0.0f, ChromeSpeechRecognitionManagerDelegate::NormalizeSpeechAudioLevel(
                0.0f, kAndroidNoiseVolume));
  EXPECT_FLOAT_EQ(
      0.0f, ChromeSpeechRecognitionManagerDelegate::NormalizeSpeechAudioLevel(
                kAndroidNoiseVolume, kAndroidNoiseVolume));

  // 4 dB (volume = 6/12 = 0.5) maps to (0.5 - 2/12) / (1 - 2/12) = 0.4.
  EXPECT_NEAR(0.4f,
              ChromeSpeechRecognitionManagerDelegate::NormalizeSpeechAudioLevel(
                  0.5f, kAndroidNoiseVolume),
              1e-5f);

  // 10 dB (volume = 1.0) maps to 1.0, and out-of-range / NaN inputs clamp.
  EXPECT_FLOAT_EQ(
      1.0f, ChromeSpeechRecognitionManagerDelegate::NormalizeSpeechAudioLevel(
                1.0f, kAndroidNoiseVolume));
  EXPECT_FLOAT_EQ(
      1.0f, ChromeSpeechRecognitionManagerDelegate::NormalizeSpeechAudioLevel(
                1.5f, kAndroidNoiseVolume));
  EXPECT_FLOAT_EQ(
      0.0f, ChromeSpeechRecognitionManagerDelegate::NormalizeSpeechAudioLevel(
                0.8f, 1.0f));
  EXPECT_FLOAT_EQ(
      0.0f, ChromeSpeechRecognitionManagerDelegate::NormalizeSpeechAudioLevel(
                std::numeric_limits<float>::quiet_NaN(), kAndroidNoiseVolume));
}

TEST(ChromeSpeechRecognitionManagerDelegateTest,
     SuppressesElevatedRoomNoiseBaselineAndEmitsSpeechAboveMargin) {
  content::BrowserTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  constexpr float kNoise = 2.0f / 12.0f;

  TestSpeechRecognitionManagerDelegate delegate;
  content::SpeechRecognitionEventListener* listener = &delegate;

  // Steady room/fan hum well above `kNoise` (0.48..0.55) seeds and tracks the
  // ambient baseline without emitting fake non-zero speech levels.
  listener->OnAudioLevelsChange(/*session_id=*/1, /*volume=*/0.50f, kNoise);
  task_environment.FastForwardBy(base::Milliseconds(40));
  listener->OnAudioLevelsChange(/*session_id=*/1, /*volume=*/0.54f, kNoise);
  task_environment.FastForwardBy(base::Milliseconds(40));
  listener->OnAudioLevelsChange(/*session_id=*/1, /*volume=*/0.48f, kNoise);
  ASSERT_EQ(1u, delegate.forwarded_updates().size());
  EXPECT_EQ(std::make_pair(1, 0.0f), delegate.forwarded_updates()[0]);

  // Actual speech clearly above the room baseline + margin immediately emits a
  // strong level, and returning to room hum resets back to 0.0.
  task_environment.FastForwardBy(base::Milliseconds(40));
  listener->OnSoundStart(/*session_id=*/1);
  listener->OnAudioLevelsChange(/*session_id=*/1, /*volume=*/0.90f, kNoise);
  ASSERT_EQ(2u, delegate.forwarded_updates().size());
  EXPECT_GT(delegate.forwarded_updates()[1].second, 0.6f);

  task_environment.FastForwardBy(base::Milliseconds(40));
  listener->OnSoundEnd(/*session_id=*/1);
  listener->OnAudioLevelsChange(/*session_id=*/1, /*volume=*/0.50f, kNoise);
  ASSERT_EQ(3u, delegate.forwarded_updates().size());
  EXPECT_EQ(std::make_pair(1, 0.0f), delegate.forwarded_updates()[2]);
}

TEST(ChromeSpeechRecognitionManagerDelegateTest,
     ConcurrentSessionsThrottleAndResetIndependently) {
  content::BrowserTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  constexpr float kNoise = 2.0f / 12.0f;

  TestSpeechRecognitionManagerDelegate delegate;
  content::SpeechRecognitionEventListener* listener = &delegate;

  listener->OnSoundStart(/*session_id=*/1);
  listener->OnSoundStart(/*session_id=*/2);

  // Interleaved callbacks from sessions 1 and 2 are each throttled
  // independently rather than resetting each other's throttle window.
  listener->OnAudioLevelsChange(/*session_id=*/1, /*volume=*/0.6f, kNoise);
  listener->OnAudioLevelsChange(/*session_id=*/2, /*volume=*/1.0f, kNoise);
  listener->OnAudioLevelsChange(/*session_id=*/1, /*volume=*/0.8f, kNoise);
  listener->OnAudioLevelsChange(/*session_id=*/2, /*volume=*/0.8f, kNoise);
  ASSERT_EQ(2u, delegate.forwarded_updates().size());
  EXPECT_EQ(1, delegate.forwarded_updates()[0].first);
  EXPECT_GT(delegate.forwarded_updates()[0].second, 0.4f);
  EXPECT_EQ(2, delegate.forwarded_updates()[1].first);
  EXPECT_FLOAT_EQ(1.0f, delegate.forwarded_updates()[1].second);

  // Advancing past the 33ms throttle interval allows sustained speech updates.
  task_environment.FastForwardBy(base::Milliseconds(35));
  listener->OnAudioLevelsChange(/*session_id=*/1, /*volume=*/1.0f, kNoise);
  ASSERT_EQ(3u, delegate.forwarded_updates().size());
  EXPECT_EQ(std::make_pair(1, 1.0f), delegate.forwarded_updates()[2]);

  // Ending session 1 while session 2 was the latest session to fire still
  // emits a single 0.0 reset for session 1 without repeating on
  // OnRecognitionEnd.
  listener->OnAudioEnd(/*session_id=*/1);
  listener->OnRecognitionEnd(/*session_id=*/1);
  ASSERT_EQ(4u, delegate.forwarded_updates().size());
  EXPECT_EQ(std::make_pair(1, 0.0f), delegate.forwarded_updates()[3]);

  listener->OnRecognitionEnd(/*session_id=*/2);
  ASSERT_EQ(5u, delegate.forwarded_updates().size());
  EXPECT_EQ(std::make_pair(2, 0.0f), delegate.forwarded_updates()[4]);
}

TEST(ChromeSpeechRecognitionManagerDelegateTest,
     IgnoresAudioLevelsWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAndroidSpeechRecognitionAudioLevels);
  content::BrowserTaskEnvironment task_environment;
  constexpr float kNoise = 2.0f / 12.0f;

  TestSpeechRecognitionManagerDelegate delegate;
  content::SpeechRecognitionEventListener* listener = &delegate;

  listener->OnSoundStart(/*session_id=*/1);
  listener->OnAudioLevelsChange(/*session_id=*/1, /*volume=*/0.9f, kNoise);
  listener->OnSoundEnd(/*session_id=*/1);
  listener->OnAudioEnd(/*session_id=*/1);
  listener->OnRecognitionEnd(/*session_id=*/1);

  EXPECT_TRUE(delegate.forwarded_updates().empty());
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace speech

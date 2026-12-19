// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/services/tts_mac/tts_service_mac.h"

#include <cstdint>
#include <limits>
#include <vector>

#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "content/services/tts_mac/public/mojom/tts_mac.mojom.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content {
namespace {

class FakeObserver final : public tts_mac::mojom::TtsEventObserver {
 public:
  mojo::PendingRemote<tts_mac::mojom::TtsEventObserver> Bind() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  // tts_mac::mojom::TtsEventObserver:
  void OnStarted() override { events_.push_back("start"); }
  void OnWordBoundary(uint32_t char_index, uint32_t char_length) override {
    events_.push_back("word");
  }
  void OnFinished() override { events_.push_back("end"); }
  void OnError() override { events_.push_back("error"); }

  const std::vector<const char*>& events() const { return events_; }

 private:
  std::vector<const char*> events_;
  mojo::Receiver<tts_mac::mojom::TtsEventObserver> receiver_{this};
};

TEST(TtsServiceMacTest, ParameterClampingHandlesNonFiniteAndExtremeValues) {
  constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
  constexpr double kPosInf = std::numeric_limits<double>::infinity();
  constexpr double kNegInf = -std::numeric_limits<double>::infinity();

  EXPECT_FLOAT_EQ(0.0f, TtsServiceMac::MapWebSpeechRateToAVSpeechRate(0.0));
  EXPECT_FLOAT_EQ(0.5f, TtsServiceMac::MapWebSpeechRateToAVSpeechRate(1.0));
  EXPECT_FLOAT_EQ(1.0f, TtsServiceMac::MapWebSpeechRateToAVSpeechRate(4.0));
  EXPECT_FLOAT_EQ(1.0f, TtsServiceMac::MapWebSpeechRateToAVSpeechRate(1.0e300));
  EXPECT_FLOAT_EQ(0.5f, TtsServiceMac::MapWebSpeechRateToAVSpeechRate(kNaN));
  EXPECT_FLOAT_EQ(0.5f, TtsServiceMac::MapWebSpeechRateToAVSpeechRate(kPosInf));
  EXPECT_FLOAT_EQ(0.5f, TtsServiceMac::MapWebSpeechRateToAVSpeechRate(kNegInf));

  EXPECT_FLOAT_EQ(0.5f, TtsServiceMac::MapWebSpeechPitchToAVSpeechPitch(0.0));
  EXPECT_FLOAT_EQ(1.0f, TtsServiceMac::MapWebSpeechPitchToAVSpeechPitch(1.0));
  EXPECT_FLOAT_EQ(2.0f,
                  TtsServiceMac::MapWebSpeechPitchToAVSpeechPitch(1.0e300));
  EXPECT_FLOAT_EQ(1.0f, TtsServiceMac::MapWebSpeechPitchToAVSpeechPitch(kNaN));

  EXPECT_FLOAT_EQ(0.0f, TtsServiceMac::MapWebSpeechVolumeToAVSpeechVolume(0.0));
  EXPECT_FLOAT_EQ(0.5f, TtsServiceMac::MapWebSpeechVolumeToAVSpeechVolume(0.5));
  EXPECT_FLOAT_EQ(1.0f,
                  TtsServiceMac::MapWebSpeechVolumeToAVSpeechVolume(1.0e300));
  EXPECT_FLOAT_EQ(1.0f,
                  TtsServiceMac::MapWebSpeechVolumeToAVSpeechVolume(kNaN));
}

TEST(TtsServiceMacTest, ReportsErrorForInvalidUtf8Text) {
  base::test::SingleThreadTaskEnvironment task_environment;

  mojo::Remote<tts_mac::mojom::TtsService> remote;
  TtsServiceMac service(remote.BindNewPipeAndPassReceiver());

  FakeObserver observer;
  remote->Speak(
      tts_mac::mojom::TtsUtteranceRequest::New("\xFF", "", 1.0, 1.0, 0.0),
      observer.Bind());
  ASSERT_TRUE(
      base::test::RunUntil([&] { return observer.events().size() == 1u; }));
  EXPECT_STREQ("error", observer.events()[0]);
}

}  // namespace
}  // namespace content

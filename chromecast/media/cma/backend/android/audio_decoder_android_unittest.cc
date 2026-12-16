// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/media/cma/backend/android/audio_decoder_android.h"

#include <stdint.h>

#include <string>

#include "base/test/task_environment.h"
#include "chromecast/base/task_runner_impl.h"
#include "chromecast/media/cma/backend/android/media_pipeline_backend_android.h"
#include "chromecast/public/media/cast_key_status.h"
#include "chromecast/public/media/decoder_config.h"
#include "chromecast/public/media/media_pipeline_backend.h"
#include "chromecast/public/media/media_pipeline_device_params.h"
#include "chromecast/public/media/stream_id.h"
#include "chromecast/public/volume_control.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace chromecast {
namespace media {
namespace {

class DummyDelegate : public MediaPipelineBackend::Decoder::Delegate {
 public:
  void OnPushBufferComplete(BufferStatus status) override {}
  void OnEndOfStream() override {}
  void OnDecoderError() override {}
  void OnKeyStatusChanged(const std::string& key_id,
                          CastKeyStatus key_status,
                          uint32_t system_code) override {}
  void OnVideoResolutionChanged(const Size& size) override {}
};

AudioConfig MakeValidPcmConfig() {
  AudioConfig config;
  config.id = StreamId::kPrimary;
  config.codec = kCodecPCM;
  config.channel_layout = ChannelLayout::STEREO;
  config.sample_format = kSampleFormatPlanarF32;
  config.bytes_per_channel = 4;
  config.channel_number = 2;
  config.samples_per_second = 48000;
  return config;
}

TEST(AudioDecoderAndroidTest, PauseAndResumeBeforeStartReturnFalse) {
  base::test::SingleThreadTaskEnvironment task_environment;
  TaskRunnerImpl task_runner;
  MediaPipelineDeviceParams params(&task_runner, AudioContentType::kMedia,
                                   "default");

  DummyDelegate delegate;
  MediaPipelineBackendAndroid backend(params);
  auto* decoder =
      static_cast<AudioDecoderAndroid*>(backend.CreateAudioDecoder());
  ASSERT_NE(decoder, nullptr);

  decoder->SetDelegate(&delegate);
  ASSERT_TRUE(backend.Initialize());

  // sink_ has not been created yet; Pause() and Resume() must return false
  // rather than dereferencing null sink_.
  EXPECT_FALSE(decoder->Pause());
  EXPECT_FALSE(decoder->Resume());
}

TEST(AudioDecoderAndroidTest, PauseAndResumeAfterStopReturnFalse) {
  base::test::SingleThreadTaskEnvironment task_environment;
  TaskRunnerImpl task_runner;
  MediaPipelineDeviceParams params(&task_runner, AudioContentType::kMedia,
                                   "default");

  DummyDelegate delegate;
  MediaPipelineBackendAndroid backend(params);
  auto* decoder =
      static_cast<AudioDecoderAndroid*>(backend.CreateAudioDecoder());
  ASSERT_NE(decoder, nullptr);

  decoder->SetDelegate(&delegate);
  ASSERT_TRUE(decoder->SetConfig(MakeValidPcmConfig()));
  ASSERT_TRUE(backend.Initialize());
  ASSERT_TRUE(backend.Start(/*start_pts=*/0));
  EXPECT_TRUE(backend.Pause());
  EXPECT_TRUE(backend.Resume());

  // Stop() resets sink_ to null. Subsequent Pause()/Resume() on the decoder
  // must return false without crashing.
  backend.Stop();
  EXPECT_FALSE(decoder->Pause());
  EXPECT_FALSE(decoder->Resume());
}

}  // namespace
}  // namespace media
}  // namespace chromecast

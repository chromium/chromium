// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/mediastream/speech_recognition_media_stream_audio_sink.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_parameters.h"
#include "media/base/audio_sample_types.h"
#include "media/mojo/mojom/audio_data.mojom-blink.h"
#include "media/mojo/mojom/speech_recognition_audio_forwarder.mojom-blink.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

namespace {

using media::mojom::blink::AudioDataS16Ptr;
using media::mojom::blink::SpeechRecognitionAudioForwarder;

class FakeSpeechRecognitionAudioForwarder
    : public SpeechRecognitionAudioForwarder {
 public:
  void Bind(mojo::PendingReceiver<SpeechRecognitionAudioForwarder> receiver,
            std::optional<media::AudioParameters> audio_parameters) {
    audio_parameters_ = audio_parameters;
    receiver_.reset();
    receiver_.Bind(std::move(receiver));
  }

  // SpeechRecognitionAudioForwarder:
  void AddAudioFromRenderer(AudioDataS16Ptr buffer) override {
    received_audio_.push_back(std::move(buffer));
  }

  void FlushForTesting() {
    ASSERT_TRUE(receiver_.is_bound());
    receiver_.FlushForTesting();
  }

  base::WeakPtr<FakeSpeechRecognitionAudioForwarder> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  const Vector<AudioDataS16Ptr>& ReceivedAudio() const {
    return received_audio_;
  }
  const std::optional<media::AudioParameters>& AudioParameters() const {
    return audio_parameters_;
  }

 private:
  mojo::Receiver<SpeechRecognitionAudioForwarder> receiver_{this};
  Vector<AudioDataS16Ptr> received_audio_;
  std::optional<media::AudioParameters> audio_parameters_;
  base::WeakPtrFactory<FakeSpeechRecognitionAudioForwarder> weak_factory_{this};
};

std::unique_ptr<media::AudioBus> CreateAudioBusWithValue(
    const media::AudioParameters& params,
    float value) {
  auto bus = media::AudioBus::Create(params);
  for (auto channel : bus->AllChannels()) {
    std::ranges::fill(channel, value);
  }
  return bus;
}

void FlushMainThreadAndForwarder(
    ExecutionContext* context,
    FakeSpeechRecognitionAudioForwarder& forwarder) {
  base::test::TestFuture<void> main_thread_drained;
  context->GetTaskRunner(TaskType::kMiscPlatformAPI)
      ->PostTask(FROM_HERE, main_thread_drained.GetCallback());
  ASSERT_TRUE(main_thread_drained.Wait());
  forwarder.FlushForTesting();
}

}  // namespace

TEST(SpeechRecognitionMediaStreamAudioSinkTest,
     DropsAudioWhenPoolExhaustedAndResumesAfterDrain) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ExecutionContext* context = scope.GetExecutionContext();

  FakeSpeechRecognitionAudioForwarder forwarder;
  auto* sink = MakeGarbageCollected<SpeechRecognitionMediaStreamAudioSink>(
      context, blink::BindOnce(&FakeSpeechRecognitionAudioForwarder::Bind,
                               forwarder.GetWeakPtr()));

  // With a 500ms pool and 250ms per buffer (2000 frames at 8000Hz), the pool
  // holds 2 AudioBuses.
  const media::AudioParameters params(media::AudioParameters::AUDIO_PCM_LINEAR,
                                      media::ChannelLayoutConfig::Mono(),
                                      /*sample_rate=*/8000,
                                      /*frames_per_buffer=*/2000);
  sink->OnSetFormat(params);

  // Flush OnSetFormat() so `forwarder` is explicitly bound before delivering
  // audio; OnSetFormat() does not consume any buses from the pool.
  ASSERT_NO_FATAL_FAILURE(FlushMainThreadAndForwarder(context, forwarder));
  EXPECT_TRUE(forwarder.AudioParameters().has_value());

  // Deliver 5 buffers before the main thread drains. Only the first 2 should
  // acquire pooled buses; the remaining 3 must be dropped.
  base::TimeTicks capture_time = base::TimeTicks::Now();
  for (int i = 1; i <= 5; ++i) {
    auto bus = CreateAudioBusWithValue(params, 0.1f * i);
    sink->OnData(*bus, capture_time);
    capture_time += params.GetBufferDuration();
  }

  ASSERT_NO_FATAL_FAILURE(FlushMainThreadAndForwarder(context, forwarder));

  ASSERT_EQ(forwarder.ReceivedAudio().size(), 2u);
  ASSERT_FALSE(forwarder.ReceivedAudio()[0]->data.empty());
  ASSERT_FALSE(forwarder.ReceivedAudio()[1]->data.empty());
  EXPECT_EQ(forwarder.ReceivedAudio()[0]->data[0],
            media::SignedInt16SampleTypeTraits::FromFloat(0.1f));
  EXPECT_EQ(forwarder.ReceivedAudio()[1]->data[0],
            media::SignedInt16SampleTypeTraits::FromFloat(0.2f));

  // After the main thread has drained and returned buses to the pool,
  // subsequent OnData calls should succeed again.
  auto resumed_bus = CreateAudioBusWithValue(params, 0.5f);
  sink->OnData(*resumed_bus, capture_time);
  capture_time += params.GetBufferDuration();

  ASSERT_NO_FATAL_FAILURE(FlushMainThreadAndForwarder(context, forwarder));

  ASSERT_EQ(forwarder.ReceivedAudio().size(), 3u);
  ASSERT_FALSE(forwarder.ReceivedAudio()[2]->data.empty());
  EXPECT_EQ(forwarder.ReceivedAudio()[2]->data[0],
            media::SignedInt16SampleTypeTraits::FromFloat(0.5f));
}

TEST(SpeechRecognitionMediaStreamAudioSinkTest,
     LargeBufferDurationStillAllocatesAtLeastOneBus) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ExecutionContext* context = scope.GetExecutionContext();

  FakeSpeechRecognitionAudioForwarder forwarder;
  auto* sink = MakeGarbageCollected<SpeechRecognitionMediaStreamAudioSink>(
      context, blink::BindOnce(&FakeSpeechRecognitionAudioForwarder::Bind,
                               forwarder.GetWeakPtr()));

  // Buffer duration (1s) exceeds the 500ms pool duration, so the pool should
  // still preallocate 1 bus and accept at least 1 in-flight buffer.
  const media::AudioParameters params(media::AudioParameters::AUDIO_PCM_LINEAR,
                                      media::ChannelLayoutConfig::Mono(),
                                      /*sample_rate=*/8000,
                                      /*frames_per_buffer=*/8000);
  sink->OnSetFormat(params);
  ASSERT_NO_FATAL_FAILURE(FlushMainThreadAndForwarder(context, forwarder));
  EXPECT_TRUE(forwarder.AudioParameters().has_value());

  auto bus1 = CreateAudioBusWithValue(params, 0.25f);
  auto bus2 = CreateAudioBusWithValue(params, 0.5f);
  base::TimeTicks capture_time = base::TimeTicks::Now();
  sink->OnData(*bus1, capture_time);
  capture_time += params.GetBufferDuration();
  sink->OnData(*bus2, capture_time);

  ASSERT_NO_FATAL_FAILURE(FlushMainThreadAndForwarder(context, forwarder));

  ASSERT_EQ(forwarder.ReceivedAudio().size(), 1u);
  ASSERT_FALSE(forwarder.ReceivedAudio()[0]->data.empty());
  EXPECT_EQ(forwarder.ReceivedAudio()[0]->data[0],
            media::SignedInt16SampleTypeTraits::FromFloat(0.25f));
}

}  // namespace blink

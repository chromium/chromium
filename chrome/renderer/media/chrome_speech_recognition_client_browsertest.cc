// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/media/chrome_speech_recognition_client.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/test/base/chrome_render_view_test.h"
#include "content/public/renderer/render_frame.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_parameters.h"
#include "media/base/audio_sample_types.h"
#include "media/mojo/mojom/audio_data.mojom.h"
#include "media/mojo/mojom/speech_recognition.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"

namespace {

class FakeSpeechRecognitionRecognizer
    : public media::mojom::SpeechRecognitionRecognizer {
 public:
  FakeSpeechRecognitionRecognizer() = default;
  ~FakeSpeechRecognitionRecognizer() override = default;

  void Bind(mojo::PendingReceiver<media::mojom::SpeechRecognitionRecognizer>
                receiver) {
    receiver_.reset();
    receiver_.Bind(std::move(receiver));
  }

  // media::mojom::SpeechRecognitionRecognizer:
  void SendAudioToSpeechRecognitionService(
      media::mojom::AudioDataS16Ptr buffer,
      std::optional<base::TimeDelta> media_start_pts) override {
    received_audio_.push_back(std::move(buffer));
    received_media_start_pts_.push_back(media_start_pts);
  }
  void MarkDone() override {}
  void OnLanguageChanged(const std::string& language) override {
    last_language_ = language;
  }
  void OnMaskOffensiveWordsChanged(bool mask_offensive_words) override {}
  void UpdateRecognitionContext(
      const media::SpeechRecognitionRecognitionContext& recognition_context)
      override {}

  const std::vector<media::mojom::AudioDataS16Ptr>& received_audio() const {
    return received_audio_;
  }
  const std::vector<std::optional<base::TimeDelta>>& received_media_start_pts()
      const {
    return received_media_start_pts_;
  }
  const std::string& last_language() const { return last_language_; }

 private:
  mojo::Receiver<media::mojom::SpeechRecognitionRecognizer> receiver_{this};
  std::vector<media::mojom::AudioDataS16Ptr> received_audio_;
  std::vector<std::optional<base::TimeDelta>> received_media_start_pts_;
  std::string last_language_;
};

class FakeSpeechRecognitionContext
    : public media::mojom::SpeechRecognitionContext {
 public:
  explicit FakeSpeechRecognitionContext(
      FakeSpeechRecognitionRecognizer* recognizer)
      : recognizer_(recognizer) {}
  ~FakeSpeechRecognitionContext() override = default;

  void BindHandle(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(
        this, mojo::PendingReceiver<media::mojom::SpeechRecognitionContext>(
                  std::move(handle)));
  }

  // media::mojom::SpeechRecognitionContext:
  void BindRecognizer(
      mojo::PendingReceiver<media::mojom::SpeechRecognitionRecognizer> receiver,
      mojo::PendingRemote<media::mojom::SpeechRecognitionRecognizerClient>
          client,
      media::mojom::SpeechRecognitionOptionsPtr options,
      BindRecognizerCallback callback) override {
    clients_.push_back(std::move(client));
    recognizer_->Bind(std::move(receiver));
    std::move(callback).Run(/*is_multichannel_supported=*/true);
  }
  void BindWebSpeechRecognizer(
      mojo::PendingReceiver<media::mojom::SpeechRecognitionSession>
          session_receiver,
      mojo::PendingRemote<media::mojom::SpeechRecognitionSessionClient>
          session_client,
      mojo::PendingReceiver<media::mojom::SpeechRecognitionAudioForwarder>
          audio_forwarder,
      int channel_count,
      int sample_rate,
      media::mojom::SpeechRecognitionOptionsPtr options,
      bool continuous) override {}

 private:
  raw_ptr<FakeSpeechRecognitionRecognizer> recognizer_;
  mojo::ReceiverSet<media::mojom::SpeechRecognitionContext> receivers_;
  std::vector<
      mojo::PendingRemote<media::mojom::SpeechRecognitionRecognizerClient>>
      clients_;
};

class FakeSpeechRecognitionClientBrowserInterface
    : public media::mojom::SpeechRecognitionClientBrowserInterface {
 public:
  FakeSpeechRecognitionClientBrowserInterface() = default;
  ~FakeSpeechRecognitionClientBrowserInterface() override = default;

  void BindHandle(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(this,
                   mojo::PendingReceiver<
                       media::mojom::SpeechRecognitionClientBrowserInterface>(
                       std::move(handle)));
  }

  // media::mojom::SpeechRecognitionClientBrowserInterface:
  void BindSpeechRecognitionBrowserObserver(
      mojo::PendingRemote<media::mojom::SpeechRecognitionBrowserObserver>
          observer) override {
    observer_.reset();
    observer_.Bind(std::move(observer));
  }
  void REMOVED_1() override {}
#if BUILDFLAG(IS_CHROMEOS)
  void REMOVED_2(
      mojo::PendingRemote<media::mojom::SpeechRecognitionBrowserObserver>
          observer) override {}
#endif

  bool is_observer_bound() const { return observer_.is_bound(); }

  void NotifyAvailabilityChanged(bool available) {
    ASSERT_TRUE(observer_.is_bound());
    observer_->SpeechRecognitionAvailabilityChanged(available);
  }

 private:
  mojo::ReceiverSet<media::mojom::SpeechRecognitionClientBrowserInterface>
      receivers_;
  mojo::Remote<media::mojom::SpeechRecognitionBrowserObserver> observer_;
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

scoped_refptr<media::AudioBuffer> CreateAudioBufferWithValue(
    const media::AudioParameters& params,
    base::TimeDelta timestamp,
    float value) {
  auto bus = CreateAudioBusWithValue(params, value);
  return media::AudioBuffer::CopyFrom(
      params.channel_layout(), params.sample_rate(), timestamp, bus.get());
}

}  // namespace

class ChromeSpeechRecognitionClientTest : public ChromeRenderViewTest {
 public:
  void SetUp() override {
    ChromeRenderViewTest::SetUp();

    auto& broker = GetMainRenderFrame()->GetBrowserInterfaceBroker();
    broker.SetBinderForTesting(
        media::mojom::SpeechRecognitionClientBrowserInterface::Name_,
        base::BindRepeating(
            &FakeSpeechRecognitionClientBrowserInterface::BindHandle,
            base::Unretained(&browser_interface_)));
    broker.SetBinderForTesting(
        media::mojom::SpeechRecognitionContext::Name_,
        base::BindRepeating(&FakeSpeechRecognitionContext::BindHandle,
                            base::Unretained(&context_)));
    broker.SetBinderForTesting(
        media::mojom::SpeechRecognitionRecognizerClient::Name_,
        base::BindRepeating(
            &ChromeSpeechRecognitionClientTest::StoreRecognizerClientHandle,
            base::Unretained(this)));
  }

  void TearDown() override {
    client_.reset();

    auto& broker = GetMainRenderFrame()->GetBrowserInterfaceBroker();
    broker.SetBinderForTesting(
        media::mojom::SpeechRecognitionClientBrowserInterface::Name_, {});
    broker.SetBinderForTesting(media::mojom::SpeechRecognitionContext::Name_,
                               {});
    broker.SetBinderForTesting(
        media::mojom::SpeechRecognitionRecognizerClient::Name_, {});
    recognizer_client_handles_.clear();

    ChromeRenderViewTest::TearDown();
  }

 protected:
  void CreateAndInitializeClient() {
    client_ =
        std::make_unique<ChromeSpeechRecognitionClient>(GetMainRenderFrame());

    base::test::TestFuture<void> ready_future;
    client_->SetOnReadyCallback(ready_future.GetCallback());

    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return browser_interface_.is_observer_bound(); }));
    browser_interface_.NotifyAvailabilityChanged(true);
    ASSERT_TRUE(ready_future.Wait());
    ASSERT_TRUE(client_->IsSpeechRecognitionAvailable());
  }

  // Flushes both main-sequence task hops (AddAudioBusOnMainSequence ->
  // SendAudioToSpeechRecognitionService) and the FIFO recognizer Mojo pipe.
  void FlushPendingAudio(const std::string& marker) {
    for (int hop = 0; hop < 2; ++hop) {
      base::test::TestFuture<void> hop_done;
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, hop_done.GetCallback());
      ASSERT_TRUE(hop_done.Wait());
    }
    client_->SpeechRecognitionLanguageChanged(marker);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return recognizer_.last_language() == marker; }));
  }

  void StoreRecognizerClientHandle(mojo::ScopedMessagePipeHandle handle) {
    recognizer_client_handles_.push_back(std::move(handle));
  }

  FakeSpeechRecognitionRecognizer recognizer_;
  FakeSpeechRecognitionContext context_{&recognizer_};
  FakeSpeechRecognitionClientBrowserInterface browser_interface_;
  std::vector<mojo::ScopedMessagePipeHandle> recognizer_client_handles_;
  std::unique_ptr<ChromeSpeechRecognitionClient> client_;
};

TEST_F(ChromeSpeechRecognitionClientTest,
       DropsAudioWhenPoolExhaustedAndResumesAfterDrain) {
  ASSERT_NO_FATAL_FAILURE(CreateAndInitializeClient());

  // With a 500ms preallocated pool and 250ms per buffer (250 frames at 1000Hz),
  // the pool holds 2 AudioBuses.
  const media::AudioParameters params(media::AudioParameters::AUDIO_PCM_LINEAR,
                                      media::ChannelLayoutConfig::Stereo(),
                                      /*sample_rate=*/1000,
                                      /*frames_per_buffer=*/250);
  client_->Reconfigure(params);

  // Queue 5 buffers without letting the main sequence drain. Only the first 2
  // should acquire pooled buses; the remaining 3 must be dropped.
  for (int i = 1; i <= 5; ++i) {
    auto bus = CreateAudioBusWithValue(params, 0.1f * i);
    client_->AddAudio(*bus);
  }

  ASSERT_NO_FATAL_FAILURE(FlushPendingAudio("flush-1"));

  ASSERT_EQ(recognizer_.received_audio().size(), 2u);
  ASSERT_FALSE(recognizer_.received_audio()[0]->data.empty());
  ASSERT_FALSE(recognizer_.received_audio()[1]->data.empty());
  EXPECT_EQ(recognizer_.received_audio()[0]->data[0],
            media::SignedInt16SampleTypeTraits::FromFloat(0.1f));
  EXPECT_EQ(recognizer_.received_audio()[1]->data[0],
            media::SignedInt16SampleTypeTraits::FromFloat(0.2f));

  // After the main sequence has drained and returned the buses to the pool,
  // subsequent AddAudio calls should succeed again.
  auto next_bus = CreateAudioBusWithValue(params, 0.5f);
  client_->AddAudio(*next_bus);

  ASSERT_NO_FATAL_FAILURE(FlushPendingAudio("flush-2"));

  ASSERT_EQ(recognizer_.received_audio().size(), 3u);
  ASSERT_FALSE(recognizer_.received_audio()[2]->data.empty());
  EXPECT_EQ(recognizer_.received_audio()[2]->data[0],
            media::SignedInt16SampleTypeTraits::FromFloat(0.5f));
}

TEST_F(ChromeSpeechRecognitionClientTest,
       DropsAudioBuffersWhenPendingQueueFullAndResumesAfterDrain) {
  ASSERT_NO_FATAL_FAILURE(CreateAndInitializeClient());

  // Each buffer holds 2s of audio (16000 frames at 8000Hz). With a 5s pending
  // cap checked before enqueueing, the first 3 buffers (0s, 2s, 4s queued
  // beforehand -> 6s total) are queued and subsequent buffers are dropped until
  // the main sequence drains.
  const media::AudioParameters params(media::AudioParameters::AUDIO_PCM_LINEAR,
                                      media::ChannelLayoutConfig::Stereo(),
                                      /*sample_rate=*/8000,
                                      /*frames_per_buffer=*/16000);

  for (int i = 1; i <= 5; ++i) {
    const base::TimeDelta timestamp = base::Seconds(2 * (i - 1));
    auto buffer = CreateAudioBufferWithValue(params, timestamp, 0.1f * i);
    client_->AddAudio(std::move(buffer),
                      i == 1 ? std::optional(timestamp) : std::nullopt);
  }

  ASSERT_NO_FATAL_FAILURE(FlushPendingAudio("flush-buffers-1"));

  ASSERT_EQ(recognizer_.received_audio().size(), 3u);
  ASSERT_EQ(recognizer_.received_media_start_pts().size(), 3u);
  ASSERT_FALSE(recognizer_.received_audio()[0]->data.empty());
  ASSERT_FALSE(recognizer_.received_audio()[1]->data.empty());
  ASSERT_FALSE(recognizer_.received_audio()[2]->data.empty());
  EXPECT_EQ(recognizer_.received_audio()[0]->data[0],
            media::SignedInt16SampleTypeTraits::FromFloat(0.1f));
  EXPECT_EQ(recognizer_.received_audio()[1]->data[0],
            media::SignedInt16SampleTypeTraits::FromFloat(0.2f));
  EXPECT_EQ(recognizer_.received_audio()[2]->data[0],
            media::SignedInt16SampleTypeTraits::FromFloat(0.3f));
  EXPECT_EQ(recognizer_.received_media_start_pts()[0], base::Seconds(0));
  EXPECT_EQ(recognizer_.received_media_start_pts()[1], std::nullopt);
  EXPECT_EQ(recognizer_.received_media_start_pts()[2], std::nullopt);

  // After the main sequence drains, AddAudio resumes and resends the buffer
  // timestamp as media_start_pts to reflect the gap from dropped buffers.
  auto resumed_buffer =
      CreateAudioBufferWithValue(params, base::Seconds(10), 0.6f);
  client_->AddAudio(std::move(resumed_buffer), std::nullopt);

  ASSERT_NO_FATAL_FAILURE(FlushPendingAudio("flush-buffers-2"));

  ASSERT_EQ(recognizer_.received_audio().size(), 4u);
  ASSERT_EQ(recognizer_.received_media_start_pts().size(), 4u);
  ASSERT_FALSE(recognizer_.received_audio()[3]->data.empty());
  EXPECT_EQ(recognizer_.received_audio()[3]->data[0],
            media::SignedInt16SampleTypeTraits::FromFloat(0.6f));
  EXPECT_EQ(recognizer_.received_media_start_pts()[3], base::Seconds(10));
}

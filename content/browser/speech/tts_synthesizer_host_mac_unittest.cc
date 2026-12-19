// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/speech/tts_synthesizer_host_mac.h"

#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "content/public/browser/tts_controller.h"
#include "content/public/browser/tts_platform.h"
#include "content/public/browser/tts_utterance.h"
#include "content/public/test/browser_task_environment.h"
#include "content/services/tts_mac/public/mojom/tts_mac.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "services/data_decoder/public/cpp/test_support/in_process_data_decoder.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content {
namespace {

class FakeTtsService final : public tts_mac::mojom::TtsService {
 public:
  explicit FakeTtsService(
      mojo::PendingReceiver<tts_mac::mojom::TtsService> receiver)
      : receiver_(this, std::move(receiver)) {}
  ~FakeTtsService() override = default;

  // tts_mac::mojom::TtsService:
  void Speak(
      tts_mac::mojom::TtsUtteranceRequestPtr utterance,
      mojo::PendingRemote<tts_mac::mojom::TtsEventObserver> observer) override {
    spoken_texts_.push_back(utterance->text);
    observer_.reset();
    observer_.Bind(std::move(observer));
  }
  void Stop() override { observer_.reset(); }
  void Pause() override { ++pause_count_; }
  void Resume() override { ++resume_count_; }

  void EmitStarted() { observer_->OnStarted(); }
  void EmitWordBoundary(uint32_t char_index, uint32_t char_length) {
    observer_->OnWordBoundary(char_index, char_length);
  }
  void EmitFinished() {
    observer_->OnFinished();
    observer_.reset();
  }
  void DropObserverOnly() { observer_.reset(); }
  void FlushObserverForTesting() {
    if (observer_.is_bound()) {
      observer_.FlushForTesting();  // IN-TEST
    }
  }

  const std::vector<std::string>& spoken_texts() const { return spoken_texts_; }
  int pause_count() const { return pause_count_; }
  int resume_count() const { return resume_count_; }
  bool has_observer() const { return observer_.is_bound(); }

 private:
  std::vector<std::string> spoken_texts_;
  int pause_count_ = 0;
  int resume_count_ = 0;
  mojo::Remote<tts_mac::mojom::TtsEventObserver> observer_;
  mojo::Receiver<tts_mac::mojom::TtsService> receiver_;
};

class HostBackedTtsPlatform final : public TtsPlatform {
 public:
  // `host` must be non-null and outlive this platform instance.
  explicit HostBackedTtsPlatform(TtsSynthesizerHostMac* host)
      : host_(CHECK_DEREF(host)) {}
  ~HostBackedTtsPlatform() = default;

  // TtsPlatform:
  bool PlatformImplSupported() override { return true; }
  bool PlatformImplInitialized() override { return true; }
  void LoadBuiltInTtsEngine(BrowserContext* browser_context) override {}
  void Speak(
      int utterance_id,
      const std::string& utterance,
      const std::string& lang,
      const VoiceData& voice,
      const UtteranceContinuousParameters& params,
      base::OnceCallback<void(bool)> did_start_speaking_callback) override {
    host_->Speak(utterance_id, utterance, voice.native_voice_identifier, params,
                 std::move(did_start_speaking_callback));
  }
  bool StopSpeaking() override { return host_->StopSpeaking(); }
  bool IsSpeaking() override { return host_->IsSpeaking(); }
  void GetVoices(std::vector<VoiceData>* out_voices) override {
    VoiceData voice;
    voice.name = "Test Mac Voice";
    voice.lang = "en-US";
    voice.native = true;
    voice.native_voice_identifier = "com.apple.voice.compact.en-US.Samantha";
    voice.events = {TTS_EVENT_START, TTS_EVENT_END,    TTS_EVENT_WORD,
                    TTS_EVENT_PAUSE, TTS_EVENT_RESUME, TTS_EVENT_ERROR};
    out_voices->push_back(std::move(voice));
  }
  void Pause() override { host_->Pause(); }
  void Resume() override { host_->Resume(); }
  void WillSpeakUtteranceWithVoice(TtsUtterance* utterance,
                                   const VoiceData& voice_data) override {}
  std::string GetError() override { return error_; }
  void ClearError() override { error_.clear(); }
  void SetError(const std::string& error) override { error_ = error; }
  void Shutdown() override { host_->Shutdown(); }
  void FinalizeVoiceOrdering(std::vector<VoiceData>& voices) override {}
  void RefreshVoices() override {}

 private:
  const raw_ref<TtsSynthesizerHostMac> host_;
  std::string error_;
};

struct RecordedTtsEvent {
  TtsEventType type;
  int char_index;
  int length;
};

struct EventLog {
  std::vector<RecordedTtsEvent> events;
  size_t wait_target = 0;
  base::OnceClosure quit_closure;
};

// Owned by the utterance; appends events to a log owned by the test fixture so
// that events delivered during fixture teardown never touch freed memory.
class RecordingDelegate final : public UtteranceEventDelegate {
 public:
  // `log` must be non-null and outlive this delegate.
  explicit RecordingDelegate(EventLog* log) : log_(CHECK_DEREF(log)) {}

  // UtteranceEventDelegate:
  void OnTtsEvent(TtsUtterance* utterance,
                  TtsEventType event_type,
                  int char_index,
                  int length,
                  const std::string& error_message) override {
    log_->events.push_back({event_type, char_index, length});
    if (log_->quit_closure && log_->events.size() >= log_->wait_target) {
      std::move(log_->quit_closure).Run();
    }
  }

 private:
  const raw_ref<EventLog> log_;
};

class TtsSynthesizerHostMacTest : public testing::Test {
 protected:
  TtsSynthesizerHostMacTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  // testing::Test:
  void SetUp() override {
    TtsController::SkipAddNetworkChangeObserverForTests(true);
    host_ = std::make_unique<TtsSynthesizerHostMac>();
    platform_ = std::make_unique<HostBackedTtsPlatform>(host_.get());
    TtsController::GetInstance()->SetTtsPlatform(platform_.get());
    host_->SetServiceLauncherForTesting(base::BindRepeating(
        &TtsSynthesizerHostMacTest::LaunchFakeService, base::Unretained(this)));
  }

  void TearDown() override {
    TtsController::GetInstance()->Stop();
    host_->Shutdown();
    TtsController::GetInstance()->SetTtsPlatform(nullptr);
    on_service_launched_.Reset();
    fake_service_.reset();
    platform_.reset();
    host_.reset();
  }

  void LaunchFakeService(
      mojo::PendingReceiver<tts_mac::mojom::TtsService> receiver) {
    ++launch_count_;
    fake_service_ = std::make_unique<FakeTtsService>(std::move(receiver));
    if (on_service_launched_) {
      std::move(on_service_launched_).Run();
    }
  }

  void SimulateServiceCrash() { fake_service_.reset(); }

  // Enqueues an utterance and returns an event log whose address stays valid
  // for the fixture's lifetime (std::deque never relocates elements).
  EventLog& EnqueueUtterance(std::string_view text, bool clear_queue = true) {
    EventLog& log = event_logs_.emplace_back();
    std::unique_ptr<TtsUtterance> utterance = TtsUtterance::Create();
    utterance->SetText(std::string(text));
    utterance->SetShouldClearQueue(clear_queue);
    utterance->SetEventDelegate(std::make_unique<RecordingDelegate>(&log));
    TtsController::GetInstance()->SpeakOrEnqueue(std::move(utterance));
    return log;
  }

  void WaitForEvents(EventLog& log, size_t count) {
    if (log.events.size() >= count) {
      return;
    }
    base::RunLoop run_loop;
    log.wait_target = count;
    log.quit_closure = run_loop.QuitClosure();
    run_loop.Run();
  }

  void WaitForServiceLaunch(int target_launch_count) {
    while (launch_count_ < target_launch_count) {
      base::RunLoop run_loop;
      on_service_launched_ = run_loop.QuitClosure();
      run_loop.Run();
    }
  }

  std::deque<EventLog> event_logs_;
  BrowserTaskEnvironment task_environment_;
  data_decoder::test::InProcessDataDecoder in_process_data_decoder_;
  std::unique_ptr<TtsSynthesizerHostMac> host_;
  std::unique_ptr<HostBackedTtsPlatform> platform_;
  std::unique_ptr<FakeTtsService> fake_service_;
  base::OnceClosure on_service_launched_;
  int launch_count_ = 0;
};

TEST_F(TtsSynthesizerHostMacTest, MultiByteUtf8UsesUtf16IndicesAndIdleResets) {
  // "café 😀" has 10 UTF-8 bytes ('é'=2, '😀'=4) and 7 UTF-16 code units
  // ('c','a','f','é',' ', high-surrogate, low-surrogate).
  EventLog& log = EnqueueUtterance("caf\xC3\xA9 \xF0\x9F\x98\x80");
  host_->FlushForTesting();
  ASSERT_EQ(1, launch_count_);
  ASSERT_TRUE(fake_service_);

  // Advancing past the idle timeout while speaking must not disconnect.
  task_environment_.FastForwardBy(TtsSynthesizerHostMac::kDefaultIdleTimeout *
                                  2);
  EXPECT_TRUE(host_->IsServiceBoundForTesting());

  fake_service_->EmitStarted();
  fake_service_->EmitWordBoundary(5u, 2u);
  fake_service_->EmitFinished();
  WaitForEvents(log, 3u);

  ASSERT_EQ(3u, log.events.size());
  EXPECT_EQ(TTS_EVENT_START, log.events[0].type);
  EXPECT_EQ(TTS_EVENT_WORD, log.events[1].type);
  EXPECT_EQ(5, log.events[1].char_index);
  EXPECT_EQ(2, log.events[1].length);
  EXPECT_EQ(TTS_EVENT_END, log.events[2].type);
  EXPECT_EQ(7, log.events[2].char_index);

  // The idle service is kept around until the timeout elapses. Stopping while
  // nothing is being spoken does not start the timeout over.
  task_environment_.FastForwardBy(TtsSynthesizerHostMac::kDefaultIdleTimeout /
                                  2);
  host_->StopSpeaking();
  EXPECT_TRUE(host_->IsServiceBoundForTesting());
  task_environment_.FastForwardBy(TtsSynthesizerHostMac::kDefaultIdleTimeout /
                                  2);
  EXPECT_FALSE(host_->IsServiceBoundForTesting());
}

TEST_F(TtsSynthesizerHostMacTest, AdvancesQueuedUtteranceOnFinishAndCrash) {
  EventLog& log1 = EnqueueUtterance("first utterance", /*clear_queue=*/false);
  EventLog& log2 = EnqueueUtterance("second utterance", /*clear_queue=*/false);
  EventLog& log3 = EnqueueUtterance("third utterance", /*clear_queue=*/false);
  host_->FlushForTesting();
  ASSERT_EQ(1, launch_count_);
  ASSERT_EQ((std::vector<std::string>{"first utterance"}),
            fake_service_->spoken_texts());

  // Finishing utterance 1 synchronously dispatches utterance 2 on the same
  // service connection.
  fake_service_->EmitStarted();
  fake_service_->EmitFinished();
  WaitForEvents(log1, 2u);
  host_->FlushForTesting();
  EXPECT_EQ(TTS_EVENT_END, log1.events[1].type);
  EXPECT_EQ(1, launch_count_);
  ASSERT_EQ((std::vector<std::string>{"first utterance", "second utterance"}),
            fake_service_->spoken_texts());

  // Crashing mid-utterance fails utterance 2 and synchronously relaunches a
  // fresh service for utterance 3.
  fake_service_->EmitStarted();
  WaitForEvents(log2, 1u);
  SimulateServiceCrash();
  WaitForEvents(log2, 2u);
  host_->FlushForTesting();
  EXPECT_EQ(TTS_EVENT_ERROR, log2.events[1].type);
  EXPECT_EQ(2, launch_count_);
  ASSERT_TRUE(fake_service_);
  EXPECT_EQ((std::vector<std::string>{"third utterance"}),
            fake_service_->spoken_texts());

  fake_service_->EmitStarted();
  fake_service_->EmitFinished();
  WaitForEvents(log3, 2u);
  EXPECT_EQ(TTS_EVENT_END, log3.events[1].type);
}

TEST_F(TtsSynthesizerHostMacTest,
       ObserverDisconnectResetsServiceForQueuedUtterance) {
  EventLog& log1 = EnqueueUtterance("first", /*clear_queue=*/false);
  EventLog& log2 = EnqueueUtterance("second", /*clear_queue=*/false);
  host_->FlushForTesting();
  ASSERT_EQ(1, launch_count_);

  // Dropping only the observer pipe (as can happen ahead of service pipe
  // disconnect during a crash) must reset the service pipe too so utterance 2
  // launches a fresh service.
  fake_service_->DropObserverOnly();
  WaitForEvents(log1, 1u);
  host_->FlushForTesting();
  EXPECT_EQ(TTS_EVENT_ERROR, log1.events[0].type);
  EXPECT_EQ(2, launch_count_);
  ASSERT_TRUE(fake_service_->has_observer());

  fake_service_->EmitStarted();
  fake_service_->EmitFinished();
  WaitForEvents(log2, 2u);
  EXPECT_EQ(TTS_EVENT_END, log2.events[1].type);
}

TEST_F(TtsSynthesizerHostMacTest, RejectsInvalidObserverMessages) {
  constexpr std::pair<uint32_t, uint32_t> kInvalidRanges[] = {
      {0u, 0u},  // empty range
      {4u, 2u},  // 4 + 2 > 5
      {static_cast<uint32_t>(std::numeric_limits<int>::max()),
       1u},                                        // int overflow
      {3u, std::numeric_limits<uint32_t>::max()},  // uint32 overflow
  };
  for (const auto& [char_index, char_length] : kInvalidRanges) {
    mojo::test::BadMessageObserver bad_message_observer;
    EventLog& log = EnqueueUtterance("short");
    host_->FlushForTesting();
    fake_service_->EmitStarted();
    fake_service_->EmitWordBoundary(char_index, char_length);

    EXPECT_EQ("Out-of-range word boundary",
              bad_message_observer.WaitForBadMessage());
    WaitForEvents(log, 2u);
    ASSERT_EQ(2u, log.events.size());
    EXPECT_EQ(TTS_EVENT_ERROR, log.events[1].type);
    EXPECT_FALSE(host_->IsServiceBoundForTesting());
  }

  // Duplicate OnStarted on the same utterance is also rejected.
  mojo::test::BadMessageObserver bad_message_observer;
  EventLog& log = EnqueueUtterance("short");
  host_->FlushForTesting();
  fake_service_->EmitStarted();
  fake_service_->EmitStarted();

  EXPECT_EQ("Duplicate OnStarted", bad_message_observer.WaitForBadMessage());
  WaitForEvents(log, 2u);
  ASSERT_EQ(2u, log.events.size());
  EXPECT_EQ(TTS_EVENT_ERROR, log.events[1].type);
  EXPECT_FALSE(host_->IsServiceBoundForTesting());
}

TEST_F(TtsSynthesizerHostMacTest, StopAndPauseDuringAsyncSsml) {
  // 1. Stop while DataDecoder SSML parsing is in flight cancels launch.
  EnqueueUtterance("<?xml version=\"1.0\"?><speak>hello</speak>");
  TtsController::GetInstance()->Stop();
  task_environment_.FastForwardBy(base::Milliseconds(1));

  EXPECT_EQ(0, launch_count_);
  EXPECT_FALSE(host_->IsSpeaking());

  // 2. Pause while SSML parsing is in flight forwards Pause() once dispatched.
  EventLog& paused_log =
      EnqueueUtterance("<?xml version=\"1.0\"?><speak>paused text</speak>");
  TtsController::GetInstance()->Pause();
  WaitForServiceLaunch(1);
  host_->FlushForTesting();

  ASSERT_EQ(1, launch_count_);
  ASSERT_EQ((std::vector<std::string>{"paused text"}),
            fake_service_->spoken_texts());
  EXPECT_EQ(1, fake_service_->pause_count());

  TtsController::GetInstance()->Resume();
  host_->FlushForTesting();
  EXPECT_EQ(1, fake_service_->resume_count());

  fake_service_->EmitStarted();
  fake_service_->EmitFinished();
  WaitForEvents(paused_log, 4u);
  EXPECT_EQ(TTS_EVENT_PAUSE, paused_log.events[0].type);
  EXPECT_EQ(TTS_EVENT_RESUME, paused_log.events[1].type);
  EXPECT_EQ(TTS_EVENT_START, paused_log.events[2].type);
  EXPECT_EQ(TTS_EVENT_END, paused_log.events[3].type);
}

TEST_F(TtsSynthesizerHostMacTest,
       IdleServiceDisconnectDuringAsyncSsmlRelaunchesCleanly) {
  // First utterance launches and completes, leaving the service bound on its
  // idle timer.
  EventLog& log1 = EnqueueUtterance("first");
  host_->FlushForTesting();
  ASSERT_EQ(1, launch_count_);
  fake_service_->EmitStarted();
  fake_service_->EmitFinished();
  WaitForEvents(log1, 2u);
  ASSERT_EQ(2u, log1.events.size());
  ASSERT_TRUE(host_->IsServiceBoundForTesting());

  // Second utterance uses async SSML parsing; if the idle process exits while
  // StripSSML is still in flight, SendSpeakRequest must relaunch cleanly
  // rather than failing the new utterance.
  EventLog& log2 =
      EnqueueUtterance("<?xml version=\"1.0\"?><speak>second</speak>");
  SimulateServiceCrash();
  WaitForServiceLaunch(2);
  ASSERT_EQ(2, launch_count_);
  ASSERT_TRUE(fake_service_);
  host_->FlushForTesting();

  fake_service_->EmitStarted();
  fake_service_->EmitFinished();
  WaitForEvents(log2, 2u);
  ASSERT_EQ(2u, log2.events.size());
  EXPECT_EQ(TTS_EVENT_START, log2.events[0].type);
  EXPECT_EQ(TTS_EVENT_END, log2.events[1].type);
}

TEST_F(TtsSynthesizerHostMacTest,
       DefersStartEventWhenOnStartedArrivesWhilePaused) {
  // 1. Pause before OnStarted: TTS_EVENT_START must wait until Resume() so a
  // paused utterance is not reported as started/audible while paused.
  EventLog& log = EnqueueUtterance("hello world");
  host_->FlushForTesting();
  ASSERT_EQ(1, launch_count_);

  TtsController::GetInstance()->Pause();
  host_->FlushForTesting();
  EXPECT_EQ(1, fake_service_->pause_count());

  fake_service_->EmitStarted();
  fake_service_->FlushObserverForTesting();
  ASSERT_EQ(1u, log.events.size());
  EXPECT_EQ(TTS_EVENT_PAUSE, log.events[0].type);

  TtsController::GetInstance()->Resume();
  host_->FlushForTesting();
  EXPECT_EQ(1, fake_service_->resume_count());
  ASSERT_EQ(3u, log.events.size());
  EXPECT_EQ(TTS_EVENT_PAUSE, log.events[0].type);
  EXPECT_EQ(TTS_EVENT_RESUME, log.events[1].type);
  EXPECT_EQ(TTS_EVENT_START, log.events[2].type);

  fake_service_->EmitWordBoundary(0u, 5u);
  fake_service_->EmitFinished();
  WaitForEvents(log, 5u);
  EXPECT_EQ(TTS_EVENT_WORD, log.events[3].type);
  EXPECT_EQ(TTS_EVENT_END, log.events[4].type);

  // 2. Stopping while paused before Resume() drops the deferred start event.
  EventLog& stopped_log = EnqueueUtterance("canceled while paused");
  host_->FlushForTesting();
  TtsController::GetInstance()->Pause();
  fake_service_->EmitStarted();
  fake_service_->FlushObserverForTesting();
  ASSERT_EQ(1u, stopped_log.events.size());
  EXPECT_EQ(TTS_EVENT_PAUSE, stopped_log.events[0].type);

  TtsController::GetInstance()->Stop();
  ASSERT_EQ(2u, stopped_log.events.size());
  EXPECT_EQ(TTS_EVENT_INTERRUPTED, stopped_log.events[1].type);

  // 3. Duplicate OnStarted while paused is still rejected as a bad message.
  mojo::test::BadMessageObserver bad_message_observer;
  EventLog& dup_log = EnqueueUtterance("duplicate");
  host_->FlushForTesting();
  TtsController::GetInstance()->Pause();
  fake_service_->EmitStarted();
  fake_service_->EmitStarted();
  EXPECT_EQ("Duplicate OnStarted", bad_message_observer.WaitForBadMessage());
  WaitForEvents(dup_log, 2u);
  EXPECT_EQ(TTS_EVENT_PAUSE, dup_log.events[0].type);
  EXPECT_EQ(TTS_EVENT_ERROR, dup_log.events[1].type);
  EXPECT_FALSE(host_->IsServiceBoundForTesting());
}

}  // namespace
}  // namespace content

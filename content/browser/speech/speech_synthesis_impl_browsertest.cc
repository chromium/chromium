// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <string>
#include <vector>

#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/speech/tts_controller_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/tts_controller.h"
#include "content/public/browser/tts_platform.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/shell/browser/shell.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/speech/speech_synthesis.mojom.h"

namespace content {

// A fake TTS platform implementation to simulate starting speech events in
// tests.
class FakeTtsPlatform : public TtsPlatform {
 public:
  FakeTtsPlatform() = default;
  ~FakeTtsPlatform() {
    TtsController::GetInstance()->Stop();
    TtsController::GetInstance()->SetTtsPlatform(nullptr);
  }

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
    last_utterance_id_ = utterance_id;
    spoken_texts_.push_back(utterance);

    // Accept the speak request.
    std::move(did_start_speaking_callback).Run(true);

    // Post a task to simulate the asynchronous firing of the start event from
    // the OS engine.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&FakeTtsPlatform::FireStartEvent, utterance_id));
  }

  bool StopSpeaking() override { return true; }
  bool IsSpeaking() override { return false; }

  void GetVoices(std::vector<VoiceData>* out_voices) override {
    VoiceData voice;
    voice.name = "Fake Voice";
    voice.lang = "en-US";
    voice.native = true;
    out_voices->push_back(voice);
  }

  void Pause() override {}
  void Resume() override {}
  void WillSpeakUtteranceWithVoice(TtsUtterance* utterance,
                                   const VoiceData& voice_data) override {}
  std::string GetError() override { return ""; }
  void ClearError() override {}
  void SetError(const std::string& error) override {}
  void Shutdown() override {}
  void FinalizeVoiceOrdering(std::vector<VoiceData>& voices) override {}
  void RefreshVoices() override {}

  int last_utterance_id() const { return last_utterance_id_; }
  const std::vector<std::string>& spoken_texts() const { return spoken_texts_; }

  void FinishSpeaking(int utterance_id) {
    TtsController::GetInstance()->OnTtsEvent(utterance_id, TTS_EVENT_END,
                                             /*char_index=*/0, /*length=*/0,
                                             "");
  }

 private:
  static void FireStartEvent(int utterance_id) {
    TtsController::GetInstance()->OnTtsEvent(
        utterance_id, TTS_EVENT_START, /*char_index=*/0, /*length=*/0, "");
  }

  int last_utterance_id_ = -1;
  std::vector<std::string> spoken_texts_;
};

class SpeechSynthesisBrowserTest : public ContentBrowserTest {
 public:
  SpeechSynthesisBrowserTest() = default;
  ~SpeechSynthesisBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
  }

  void TearDownOnMainThread() override {
    TtsController::GetInstance()->SetTtsPlatform(nullptr);
    ContentBrowserTest::TearDownOnMainThread();
  }
};

class MockSpeechSynthesisClient : public blink::mojom::SpeechSynthesisClient {
 public:
  MockSpeechSynthesisClient() = default;
  ~MockSpeechSynthesisClient() override = default;

  mojo::PendingRemote<blink::mojom::SpeechSynthesisClient>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  // blink::mojom::SpeechSynthesisClient implementation:
  void OnStartedSpeaking() override {
    started_ = true;
    if (start_quit_closure_) {
      std::move(start_quit_closure_).Run();
    }
  }

  void OnFinishedSpeaking(
      blink::mojom::SpeechSynthesisErrorCode error_code) override {
    finished_error_code_ = error_code;
    if (finish_quit_closure_) {
      std::move(finish_quit_closure_).Run();
    }
  }
  void OnPausedSpeaking() override {}
  void OnResumedSpeaking() override {}
  void OnEncounteredWordBoundary(uint32_t char_index,
                                 uint32_t char_length) override {}
  void OnEncounteredSentenceBoundary(uint32_t char_index,
                                     uint32_t char_length) override {}
  void OnEncounteredSpeakingError() override {}

  void WaitForStart() {
    if (started_) {
      return;
    }
    base::RunLoop run_loop;
    start_quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  blink::mojom::SpeechSynthesisErrorCode WaitForFinish() {
    if (!finished_error_code_) {
      base::RunLoop run_loop;
      finish_quit_closure_ = run_loop.QuitClosure();
      run_loop.Run();
    }
    return *finished_error_code_;
  }

 private:
  bool started_ = false;
  std::optional<blink::mojom::SpeechSynthesisErrorCode> finished_error_code_;
  base::OnceClosure start_quit_closure_;
  base::OnceClosure finish_quit_closure_;
  mojo::Receiver<blink::mojom::SpeechSynthesisClient> receiver_{this};
};

IN_PROC_BROWSER_TEST_F(SpeechSynthesisBrowserTest,
                       SilentSpeechDoesNotTriggerAudibility) {
  // Navigate to a fake page to properly initialize the frame document and
  // PerformanceManager node.
  ASSERT_TRUE(NavigateToURL(shell(), GURL("about:blank")));

  WebContentsImpl* web_contents =
      static_cast<WebContentsImpl*>(shell()->web_contents());
  RenderFrameHostImpl* rfh =
      static_cast<RenderFrameHostImpl*>(web_contents->GetPrimaryMainFrame());

  web_contents->SetAudioMuted(false);
  web_contents->WasShown();

  // Register the fake platform TTS engine.
  FakeTtsPlatform fake_platform;
  TtsController::GetInstance()->SetTtsPlatform(&fake_platform);
  static_cast<TtsControllerImpl*>(TtsController::GetInstance())
      ->SetStopSpeakingWhenHidden(false);

  mojo::Remote<blink::mojom::SpeechSynthesis> speech_synthesis;
  rfh->GetSpeechSynthesis(speech_synthesis.BindNewPipeAndPassReceiver());

  ASSERT_TRUE(speech_synthesis.is_bound());
  ASSERT_FALSE(rfh->HasTransientUserActivation());

  // 1. Silent volume
  {
    auto utterance = blink::mojom::SpeechSynthesisUtterance::New();
    utterance->text = "Silent";
    utterance->lang = "en-US";
    utterance->volume = 0.0;

    MockSpeechSynthesisClient client;
    speech_synthesis->Speak(std::move(utterance),
                            client.BindNewPipeAndPassRemote());
    client.WaitForStart();

    // Verify that silent SpeechSynthesis (volume = 0.0) does not incorrectly
    // register the web contents as audible.
    EXPECT_FALSE(web_contents->IsCurrentlyAudible());

    TtsController::GetInstance()->Stop();
  }

  // 2. Default volume
  {
    auto utterance = blink::mojom::SpeechSynthesisUtterance::New();
    utterance->text = "Default volume";
    utterance->lang = "en-US";
    utterance->volume = blink::mojom::kSpeechSynthesisDoublePrefNotSet;

    MockSpeechSynthesisClient client;
    speech_synthesis->Speak(std::move(utterance),
                            client.BindNewPipeAndPassRemote());
    client.WaitForStart();

    // Verify that default SpeechSynthesis correctly registers the web contents
    // as audible.
    EXPECT_TRUE(web_contents->IsCurrentlyAudible());

    TtsController::GetInstance()->Stop();
  }

  // 3. Explicit non-zero volume
  {
    auto utterance = blink::mojom::SpeechSynthesisUtterance::New();
    utterance->text = "Loud volume";
    utterance->lang = "en-US";
    utterance->volume = 1.0;

    MockSpeechSynthesisClient client;
    speech_synthesis->Speak(std::move(utterance),
                            client.BindNewPipeAndPassRemote());
    client.WaitForStart();

    // Verify that non-zero volume SpeechSynthesis correctly registers the web
    // contents as audible.
    EXPECT_TRUE(web_contents->IsCurrentlyAudible());

    TtsController::GetInstance()->Stop();
  }
}

IN_PROC_BROWSER_TEST_F(SpeechSynthesisBrowserTest,
                       CancelsUtteranceWhenOriginatingDocumentNavigates) {
  ASSERT_TRUE(embedded_test_server()->Start());

  FakeTtsPlatform fake_platform;
  TtsController::GetInstance()->SetTtsPlatform(&fake_platform);
  static_cast<TtsControllerImpl*>(TtsController::GetInstance())
      ->SetStopSpeakingWhenHidden(false);

  Shell* shell1 = shell();
  Shell* shell2 = CreateBrowser();
  ASSERT_TRUE(NavigateToURL(
      shell1, embedded_test_server()->GetURL("a.com", "/title1.html")));
  ASSERT_TRUE(NavigateToURL(
      shell2, embedded_test_server()->GetURL("a.com", "/title1.html")));

  auto* web_contents1 = static_cast<WebContentsImpl*>(shell1->web_contents());
  auto* web_contents2 = static_cast<WebContentsImpl*>(shell2->web_contents());
  web_contents1->SetAudioMuted(false);
  web_contents1->WasShown();
  web_contents2->SetAudioMuted(false);
  web_contents2->WasShown();

  // Start an active utterance in `shell1`.
  ASSERT_TRUE(ExecJs(shell1, R"(
    new Promise(resolve => {
      const u = new SpeechSynthesisUtterance('First tab');
      u.onstart = () => resolve();
      speechSynthesis.speak(u);
    });
  )"));
  const int first_utterance_id = fake_platform.last_utterance_id();
  EXPECT_TRUE(web_contents1->IsCurrentlyAudible());

  // Bind a SpeechSynthesis remote to `shell2`'s initial a.com document and
  // hold the outgoing RFH in pending-deletion state across navigation so we
  // can also test a post-navigation Speak() call on the stale receiver.
  DisableBackForwardCacheForTesting(web_contents2,
                                    BackForwardCache::TEST_REQUIRES_NO_CACHING);
  RenderFrameHostWrapper orig_rfh2(web_contents2->GetPrimaryMainFrame());
  static_cast<RenderFrameHostImpl*>(orig_rfh2.get())->DoNotDeleteForTesting();
  mojo::Remote<blink::mojom::SpeechSynthesis> stale_synthesis;
  static_cast<RenderFrameHostImpl*>(orig_rfh2.get())
      ->GetSpeechSynthesis(stale_synthesis.BindNewPipeAndPassReceiver());

  // Queue an utterance from `shell2` behind `shell1`'s active utterance, then
  // navigate `shell2` cross-origin to b.com.
  MockSpeechSynthesisClient queued_client;
  auto queued_utterance = blink::mojom::SpeechSynthesisUtterance::New();
  queued_utterance->text = "Queued before navigation";
  queued_utterance->lang = "en-US";
  queued_utterance->volume = 1.0;
  stale_synthesis->Speak(std::move(queued_utterance),
                         queued_client.BindNewPipeAndPassRemote());
  ASSERT_TRUE(base::test::RunUntil(
      [] { return TtsController::GetInstance()->QueueSize() == 1; }));

  ASSERT_TRUE(NavigateToURL(
      shell2, embedded_test_server()->GetURL("b.com", "/title1.html")));
  ASSERT_FALSE(orig_rfh2.IsDestroyed());
  EXPECT_FALSE(orig_rfh2->IsActive());

  // Calling Speak() on the inactive document's receiver immediately cancels it.
  MockSpeechSynthesisClient late_client;
  auto late_utterance = blink::mojom::SpeechSynthesisUtterance::New();
  late_utterance->text = "Spoken after navigation";
  late_utterance->lang = "en-US";
  late_utterance->volume = 1.0;
  stale_synthesis->Speak(std::move(late_utterance),
                         late_client.BindNewPipeAndPassRemote());
  EXPECT_EQ(blink::mojom::SpeechSynthesisErrorCode::kCancelled,
            late_client.WaitForFinish());

  // Finishing `shell1`'s utterance cancels `shell2`'s queued utterance without
  // speaking it or marking b.com audible.
  fake_platform.FinishSpeaking(first_utterance_id);
  EXPECT_EQ(blink::mojom::SpeechSynthesisErrorCode::kCancelled,
            queued_client.WaitForFinish());
  EXPECT_THAT(fake_platform.spoken_texts(), testing::ElementsAre("First tab"));
  EXPECT_FALSE(web_contents2->IsCurrentlyAudible());

  TtsController::GetInstance()->Stop();
}

}  // namespace content

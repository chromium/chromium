// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "content/browser/speech/tts_mac.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "content/public/browser/browser_child_process_host_iterator.h"
#include "content/public/browser/child_process_data.h"
#include "content/public/browser/child_process_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/tts_controller.h"
#include "content/public/browser/tts_utterance.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/process_type.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/content_browser_test.h"
#include "content/services/tts_mac/public/mojom/tts_mac.mojom.h"
#include "sandbox/policy/mojom/sandbox.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content {
namespace {

struct TtsProcessInfo {
  raw_ptr<ChildProcessHost> host = nullptr;
  ChildProcessId id;
  std::optional<sandbox::mojom::Sandbox> sandbox_type;
  std::u16string name;
};

TtsProcessInfo FindTtsMacProcess() {
  for (BrowserChildProcessHostIterator it(PROCESS_TYPE_UTILITY); !it.Done();
       ++it) {
    if (it.GetData().metrics_name == tts_mac::mojom::TtsService::Name_) {
      return {it.GetHost(), it.GetData().GetChildProcessId(),
              it.GetData().sandbox_type, it.GetData().name};
    }
  }
  return {};
}

class SingleEventWaiter final : public UtteranceEventDelegate {
 public:
  explicit SingleEventWaiter(base::OnceCallback<void(TtsEventType)> callback)
      : callback_(std::move(callback)) {}

  // UtteranceEventDelegate:
  void OnTtsEvent(TtsUtterance* utterance,
                  TtsEventType event_type,
                  int char_index,
                  int length,
                  const std::string& error_message) override {
    if (callback_) {
      std::move(callback_).Run(event_type);
    }
  }

 private:
  base::OnceCallback<void(TtsEventType)> callback_;
};

class TtsMacOutOfProcessFeatureBrowserTest : public ContentBrowserTest {
 public:
  TtsMacOutOfProcessFeatureBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(kMacOutOfProcessTts);
  }

  // ContentBrowserTest:
  void TearDownOnMainThread() override {
    TtsController::GetInstance()->Stop();
    TtsPlatformImplMac::GetInstance()->Shutdown();
    ContentBrowserTest::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Regression test for https://crbug.com/586222678: with `kMacOutOfProcessTts`
// enabled, `TtsPlatformImplMac` lazily launches a real `Sandbox::kTts` utility
// process hosting `TtsService`, completes an IPC round-trip, and relaunches
// a fresh process after a crash. Invalid UTF-8 triggers a deterministic
// `OnError()` before `AVSpeechSynthesizer` attempts audio synthesis (bots may
// lack voices or an audio output device).
IN_PROC_BROWSER_TEST_F(TtsMacOutOfProcessFeatureBrowserTest,
                       LaunchesSandboxedUtilityProcessAndRecoversFromCrash) {
  if (RenderProcessHost::run_renderer_in_process()) {
    GTEST_SKIP() << "Utility child processes do not run in single-process mode";
  }

  TtsPlatformImplMac* tts = TtsPlatformImplMac::GetInstance();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return tts->PlatformImplInitialized(); }));
  EXPECT_FALSE(tts->IsOutOfProcessServiceBoundForTesting());
  EXPECT_FALSE(FindTtsMacProcess().host);

  auto speak_invalid_utf8_and_wait = []() {
    base::test::TestFuture<TtsEventType> future;
    std::unique_ptr<TtsUtterance> utterance = TtsUtterance::Create();
    utterance->SetText("\xFF");
    utterance->SetEventDelegate(
        std::make_unique<SingleEventWaiter>(future.GetCallback()));
    TtsController::GetInstance()->SpeakOrEnqueue(std::move(utterance));
    return future.Take();
  };

  // 1. Launch the real `Sandbox::kTts` utility process and complete an IPC
  // round-trip (`IsOutOfProcessServiceBoundForTesting()` confirms the error
  // came from `TtsServiceMac` rather than a startup crash).
  EXPECT_EQ(TTS_EVENT_ERROR, speak_invalid_utf8_and_wait());
  ASSERT_TRUE(tts->IsOutOfProcessServiceBoundForTesting());
  TtsProcessInfo first_process = FindTtsMacProcess();
  ASSERT_TRUE(first_process.host);
  EXPECT_EQ(sandbox::mojom::Sandbox::kTts, first_process.sandbox_type);
  EXPECT_FALSE(first_process.name.empty());
  const ChildProcessId first_id = first_process.id;

  // 2. Force-shutdown the utility process and wait for both the service remote
  // to disconnect and the dying child host to leave the process iterator.
  first_process.host->ForceShutdown();
  first_process.host = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !tts->IsOutOfProcessServiceBoundForTesting() &&
           !FindTtsMacProcess().host;
  }));

  // 3. Subsequent speech launches a fresh `Sandbox::kTts` utility process with
  // a new ID.
  EXPECT_EQ(TTS_EVENT_ERROR, speak_invalid_utf8_and_wait());
  ASSERT_TRUE(tts->IsOutOfProcessServiceBoundForTesting());
  TtsProcessInfo recovery_process = FindTtsMacProcess();
  ASSERT_TRUE(recovery_process.host);
  EXPECT_EQ(sandbox::mojom::Sandbox::kTts, recovery_process.sandbox_type);
  EXPECT_NE(recovery_process.id, first_id);
}

}  // namespace
}  // namespace content

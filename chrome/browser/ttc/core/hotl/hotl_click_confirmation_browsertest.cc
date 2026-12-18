// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/click_tool_request.h"
#include "chrome/browser/actor/tools/history_tool_request.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/hotl/hotl_manager.h"
#include "chrome/browser/ttc/core/hotl/hotl_sound_player.h"
#include "chrome/browser/ttc/core/hotl/hotl_speech_recognizer.h"
#include "chrome/browser/ttc/core/hotl/hotl_validator.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/ttc_core_browser_test_base.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "chrome/browser/ui/views/ttc/ttc_confirmation_view.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/tabs/public/tab_interface.h"
#include "components/ttc/app/public/tool_types.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view_utils.h"
#include "ui/views/views_switches.h"
#include "url/gurl.h"

namespace ttc {
namespace {

class FakeHotlSpeechRecognizer : public HotlSpeechRecognizer {
 public:
  explicit FakeHotlSpeechRecognizer(TranscriptCallback& out_on_transcript)
      : out_on_transcript_(out_on_transcript) {}
  ~FakeHotlSpeechRecognizer() override { out_on_transcript_->Reset(); }

  void Start(std::string_view locale,
             TranscriptCallback on_transcript,
             ErrorCallback on_error) override {
    *out_on_transcript_ = std::move(on_transcript);
  }
  void Stop() override { out_on_transcript_->Reset(); }
  void PushAudioChunk(base::span<const int16_t> pcm_data,
                      const media::AudioParameters& params) override {}

 private:
  const raw_ref<TranscriptCallback> out_on_transcript_;
};

class HotlClickConfirmationBrowserTest : public TtcCoreBrowserTestBase {
 public:
  HotlClickConfirmationBrowserTest() {
    feature_list_.InitAndEnableFeature(kTtcHotlClickConfirmation);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    TtcCoreBrowserTestBase::SetUpCommandLine(command_line);
    command_line->AppendSwitch(
        views::switches::kDisableInputEventActivationProtectionForTesting);
  }

  void SetUpOnMainThread() override {
    TtcCoreBrowserTestBase::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_https_test_server().ServeFilesFromSourceDirectory(
        "chrome/test/data");
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 protected:
  void InstallClickCounter() {
    ASSERT_TRUE(content::ExecJs(
        web_contents(),
        "window.clicks = 0;"
        "document.getElementById('search-button')"
        "    .addEventListener('click', () => ++window.clicks);"));
  }

  GURL LoadButtonPage() {
    const GURL url = embedded_https_test_server().GetURL(
        "example.com", "/ttc/icon_button_aria_label.html");
    EXPECT_TRUE(content::NavigateToURL(web_contents(), url));
    InstallClickCounter();
    return url;
  }

  int GetClickCount() {
    return content::EvalJs(web_contents(), "window.clicks").ExtractInt();
  }

  SessionControllerImpl& StartSession() {
    ttc_service().StartSession();
    return *static_cast<SessionControllerImpl*>(
        ttc_service().session_controller());
  }

  ToolRequest MakeClickRequest() {
    content::RenderFrameHost* main_frame =
        web_contents()->GetPrimaryMainFrame();
    std::optional<int> dom_node_id =
        content::GetDOMNodeId(*main_frame, "#search-button");
    CHECK(dom_node_id.has_value());
    std::string document_id = optimization_guide::DocumentIdentifierUserData::
                                  GetOrCreateForCurrentDocument(main_frame)
                                      ->serialized_token();
    ToolRequest request;
    request.name = std::string(actor::ClickToolRequest::kModelFacingName);
    request.arguments.Set(actor::ClickToolRequest::kDomNodeIdParam,
                          base::DictValue()
                              .Set("document_id", document_id)
                              .Set("dom_node_id", *dom_node_id));
    request.arguments.Set("new_tab", false);
    return request;
  }

  bool IsConfirmationVisible() {
    return !views::ElementTrackerViews::GetInstance()
                ->GetAllMatchingViewsInAnyContext(
                    TtcConfirmationView::kYesButtonElementId,
                    /*require_visible=*/true)
                .empty();
  }

  views::Button* WaitForConfirmationButton(ui::ElementIdentifier id) {
    views::Button* found = nullptr;
    EXPECT_TRUE(base::test::RunUntil([&]() {
      auto views =
          views::ElementTrackerViews::GetInstance()
              ->GetAllMatchingViewsInAnyContext(id, /*require_visible=*/true);
      found =
          views.empty() ? nullptr : views::AsViewClass<views::Button>(views[0]);
      return found != nullptr;
    }));
    return found;
  }

  void ClickConfirmationButton(ui::ElementIdentifier id) {
    views::Button* button = WaitForConfirmationButton(id);
    ASSERT_NE(button, nullptr);
    views::test::ButtonTestApi(button).NotifyDefaultMouseClick();
  }

  void ExpectToolError(
      base::test::TestFuture<ToolResponse>& future,
      actor::mojom::ActionResultCode expected_code,
      std::optional<std::string_view> expected_message = std::nullopt) {
    ToolResponse response = future.Take();
    ASSERT_FALSE(response.Ok());
    EXPECT_EQ(response.error().code, expected_code);
    if (expected_message.has_value()) {
      EXPECT_EQ(response.error().message, expected_message);
    }
  }

  HotlSpeechRecognizer::TranscriptCallback on_transcript_;
  int chime_count_ = 0;
  base::AutoReset<base::RepeatingClosure> chime_override_ =
      SetHotlAttentionChimeCallbackForTesting(
          base::BindLambdaForTesting([this]() { ++chime_count_; }));

 private:
  base::test::ScopedFeatureList feature_list_;
};

class HotlClickConfirmationDisabledBrowserTest
    : public HotlClickConfirmationBrowserTest {
 public:
  HotlClickConfirmationDisabledBrowserTest() {
    disabled_list_.InitAndDisableFeature(kTtcHotlClickConfirmation);
  }

 private:
  base::test::ScopedFeatureList disabled_list_;
};

IN_PROC_BROWSER_TEST_F(HotlClickConfirmationDisabledBrowserTest,
                       ClickExecutesImmediatelyWithoutConfirmation) {
  LoadButtonPage();
  SessionControllerImpl& controller = StartSession();
  actor::ActorJournalRecorder recorder(
      actor::ActorKeyedService::Get(profile())->GetJournal());

  base::test::TestFuture<ToolResponse> future;
  ProcessToolCall(&controller, MakeClickRequest(), future.GetCallback());
  EXPECT_TRUE(future.Take().Ok());
  EXPECT_EQ(GetClickCount(), 1);
  EXPECT_EQ(chime_count_, 0);
  EXPECT_FALSE(IsConfirmationVisible());
  EXPECT_THAT(recorder.GetEntries("TtcHotlClickIntercepted"),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_F(HotlClickConfirmationBrowserTest,
                       UiButtonsApproveAndDenyClickAndNonClickBypasses) {
  LoadButtonPage();
  SessionControllerImpl& controller = StartSession();
  actor::ActorJournalRecorder recorder(
      actor::ActorKeyedService::Get(profile())->GetJournal());

  // Non-click tools bypass HOTL confirmation.
  ToolRequest reload;
  reload.name = std::string(actor::ReloadPageToolRequest::kModelFacingName);
  base::test::TestFuture<ToolResponse> reload_future;
  ProcessToolCall(&controller, std::move(reload), reload_future.GetCallback());
  EXPECT_TRUE(reload_future.Take().Ok());
  EXPECT_EQ(chime_count_, 0);
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  InstallClickCounter();
  RefreshPageContext();

  // Clicking Yes executes the DOM click. Before approval, the page stays
  // untouched and the actor task waits on the user.
  base::test::TestFuture<ToolResponse> approved;
  ProcessToolCall(&controller, MakeClickRequest(), approved.GetCallback());
  ASSERT_NE(WaitForConfirmationButton(TtcConfirmationView::kYesButtonElementId),
            nullptr);
  actor::ActorTask* task = actor::ActorKeyedService::Get(profile())->GetTask(
      controller.GetActorTaskId());
  ASSERT_NE(task, nullptr);
  EXPECT_EQ(task->GetState(), actor::ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(GetClickCount(), 0);
  EXPECT_EQ(chime_count_, 1);
  ClickConfirmationButton(TtcConfirmationView::kYesButtonElementId);
  EXPECT_TRUE(approved.Take().Ok());
  EXPECT_EQ(task->GetState(), actor::ActorTask::State::kReflecting);
  EXPECT_EQ(GetClickCount(), 1);
  EXPECT_FALSE(IsConfirmationVisible());

  // Clicking No cancels without clicking the DOM element.
  base::test::TestFuture<ToolResponse> denied;
  ProcessToolCall(&controller, MakeClickRequest(), denied.GetCallback());
  ClickConfirmationButton(TtcConfirmationView::kNoButtonElementId);
  ExpectToolError(denied, actor::mojom::ActionResultCode::kActionsCancelled,
                  "The user denied the action.");
  EXPECT_EQ(task->GetState(), actor::ActorTask::State::kReflecting);
  EXPECT_EQ(GetClickCount(), 1);
  EXPECT_FALSE(IsConfirmationVisible());

  EXPECT_THAT(recorder.GetEntries("TtcHotlClickIntercepted"),
              testing::SizeIs(2));
  EXPECT_THAT(recorder.GetEntries("TtcHotlChimePlayed"), testing::SizeIs(2));
  auto confirmations = recorder.GetEntries("TtcHotlConfirmation");
  ASSERT_THAT(confirmations, testing::SizeIs(4));
  EXPECT_EQ(confirmations[0].type, actor::mojom::JournalEntryType::kBegin);
  EXPECT_EQ(confirmations[1].type, actor::mojom::JournalEntryType::kEnd);
  EXPECT_THAT(
      confirmations[1].details,
      testing::AllOf(testing::Contains(testing::Pair("outcome", "approved")),
                     testing::Contains(testing::Pair("source", "button"))));
  EXPECT_EQ(confirmations[2].type, actor::mojom::JournalEntryType::kBegin);
  EXPECT_EQ(confirmations[3].type, actor::mojom::JournalEntryType::kEnd);
  EXPECT_THAT(
      confirmations[3].details,
      testing::AllOf(testing::Contains(testing::Pair("outcome", "denied")),
                     testing::Contains(testing::Pair("source", "button"))));
}

IN_PROC_BROWSER_TEST_F(HotlClickConfirmationBrowserTest,
                       SpeechAnswersApproveDenyAndAbortOnAmbiguousSpeech) {
  LoadButtonPage();
  SessionControllerImpl& controller = StartSession();
  RefreshPageContext();
  controller.hotl_manager().SetValidatorFactoryForTesting(
      base::BindLambdaForTesting(
          [this](Conversation& conversation, SessionJournal& journal,
                 HotlValidator::ResultCallback callback) {
            return std::make_unique<HotlValidator>(
                journal, std::move(callback),
                HotlValidator::RecognizerOptions(
                    conversation,
                    std::make_unique<FakeHotlSpeechRecognizer>(on_transcript_),
                    "en-US"));
          }));

  // Partial transcripts do not resolve confirmation, while a final "yes"
  // approves and executes the click.
  base::test::TestFuture<ToolResponse> approved;
  ProcessToolCall(&controller, MakeClickRequest(), approved.GetCallback());
  ASSERT_NE(WaitForConfirmationButton(TtcConfirmationView::kYesButtonElementId),
            nullptr);
  ASSERT_TRUE(on_transcript_);

  on_transcript_.Run(u"yes", /*is_final=*/false);
  ASSERT_TRUE(on_transcript_);
  EXPECT_EQ(GetClickCount(), 0);

  on_transcript_.Run(u"yes", /*is_final=*/true);
  EXPECT_TRUE(approved.Take().Ok());
  EXPECT_EQ(GetClickCount(), 1);
  EXPECT_FALSE(IsConfirmationVisible());

  // Final "no" denies the click and includes the spoken transcript.
  base::test::TestFuture<ToolResponse> denied;
  ProcessToolCall(&controller, MakeClickRequest(), denied.GetCallback());
  ASSERT_NE(WaitForConfirmationButton(TtcConfirmationView::kNoButtonElementId),
            nullptr);
  ASSERT_TRUE(on_transcript_);
  on_transcript_.Run(u"no", /*is_final=*/true);
  ExpectToolError(
      denied, actor::mojom::ActionResultCode::kActionsCancelled,
      "The user denied the action. Unverified microphone transcript (may "
      "include ambient speech): 'no'");
  EXPECT_EQ(GetClickCount(), 1);
  EXPECT_FALSE(IsConfirmationVisible());

  // The preceding denied click marked the current model turn failed in
  // ToolController, so start a fresh turn before dispatching the next click.
  controller.OnModelTurnStarted();
  // Final ambiguous speech aborts after the debounce window instead of waiting
  // for the 10-second timeout and passes the transcript back in the tool error.
  base::test::TestFuture<ToolResponse> ambiguous;
  ProcessToolCall(&controller, MakeClickRequest(), ambiguous.GetCallback());
  ASSERT_NE(WaitForConfirmationButton(TtcConfirmationView::kYesButtonElementId),
            nullptr);
  ASSERT_TRUE(on_transcript_);
  on_transcript_.Run(u"let me", /*is_final=*/false);
  ASSERT_TRUE(on_transcript_);
  on_transcript_.Run(u"let me check first", /*is_final=*/true);
  EXPECT_FALSE(ambiguous.IsReady());
  ExpectToolError(
      ambiguous, actor::mojom::ActionResultCode::kActionsCancelled,
      "The user did not confirm the action. Do not retry without addressing "
      "this. Unverified microphone transcript (may include ambient speech): "
      "'let me check first'");
  EXPECT_FALSE(on_transcript_);
  EXPECT_EQ(GetClickCount(), 1);
  EXPECT_FALSE(IsConfirmationVisible());
}

IN_PROC_BROWSER_TEST_F(HotlClickConfirmationBrowserTest,
                       ScrolledTargetSucceedsAndHiddenTargetFailsClosed) {
  LoadButtonPage();
  SessionControllerImpl& controller = StartSession();
  actor::ActorJournalRecorder recorder(
      actor::ActorKeyedService::Get(profile())->GetJournal());

  // Move button below the fold at scrollY = 0, so offscreen targets fail closed
  // rather than auto-scrolling into view without confirmation.
  ASSERT_TRUE(
      content::ExecJs(web_contents(),
                      "document.body.style.height = '3000px';"
                      "const b = document.getElementById('search-button');"
                      "b.style.position = 'absolute'; b.style.top = '1800px';"
                      "window.scrollTo(0, 0);"));
  RefreshPageContext();
  base::test::TestFuture<ToolResponse> offscreen;
  ProcessToolCall(&controller, MakeClickRequest(), offscreen.GetCallback());
  ExpectToolError(offscreen, actor::mojom::ActionResultCode::kActionsCancelled);
  EXPECT_EQ(GetClickCount(), 0);
  EXPECT_EQ(chime_count_, 0);
  EXPECT_FALSE(IsConfirmationVisible());

  // Scrolling the button into view refreshes actionable APC and succeeds in a
  // new model turn.
  controller.OnModelTurnStarted();
  ASSERT_TRUE(content::ExecJs(web_contents(), "window.scrollTo(0, 1750);"));
  RefreshPageContext();
  base::test::TestFuture<ToolResponse> scrolled;
  ProcessToolCall(&controller, MakeClickRequest(), scrolled.GetCallback());
  ClickConfirmationButton(TtcConfirmationView::kYesButtonElementId);
  EXPECT_TRUE(scrolled.Take().Ok());
  EXPECT_EQ(GetClickCount(), 1);
  EXPECT_FALSE(IsConfirmationVisible());

  // Hiding the button causes actor validation to fail before HOTL runs,
  // without showing a prompt or clicking.
  const int chimes_before = chime_count_;
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "document.getElementById('search-button').style.display = 'none';"));
  RefreshPageContext();
  base::test::TestFuture<ToolResponse> hidden;
  ProcessToolCall(&controller, MakeClickRequest(), hidden.GetCallback());
  ExpectToolError(hidden, actor::mojom::ActionResultCode::kElementOffscreen);
  EXPECT_EQ(chime_count_, chimes_before);
  EXPECT_EQ(GetClickCount(), 1);
  EXPECT_FALSE(IsConfirmationVisible());
  EXPECT_THAT(recorder.GetEntries("TtcHotlMissingTargetBounds"),
              testing::SizeIs(1));
}

IN_PROC_BROWSER_TEST_F(HotlClickConfirmationBrowserTest,
                       TabSwitchAndExternalStopTaskCancelCleanly) {
  const GURL url = LoadButtonPage();
  SessionControllerImpl& controller = StartSession();
  RefreshPageContext();
  tabs::TabInterface* first_tab =
      tabs::TabInterface::GetFromContents(web_contents());
  TabListInterface* tab_list =
      TabListInterface::From(first_tab->GetBrowserWindowInterface());

  // Switching tabs cancels the pending click confirmation.
  base::test::TestFuture<ToolResponse> switched;
  ProcessToolCall(&controller, MakeClickRequest(), switched.GetCallback());
  ASSERT_NE(WaitForConfirmationButton(TtcConfirmationView::kYesButtonElementId),
            nullptr);
  tabs::TabInterface* second_tab =
      tab_list->OpenTab(url, /*index=*/-1, /*foreground=*/false);
  ASSERT_TRUE(content::WaitForLoadStop(second_tab->GetContents()));
  tab_list->ActivateTab(second_tab->GetHandle());
  ExpectToolError(switched, actor::mojom::ActionResultCode::kActionsCancelled,
                  "The user denied the action.");
  EXPECT_FALSE(IsConfirmationVisible());

  tab_list->ActivateTab(first_tab->GetHandle());
  ASSERT_TRUE(
      base::test::RunUntil([first_tab]() { return first_tab->IsActivated(); }));
  RefreshPageContext();
  EXPECT_EQ(GetClickCount(), 0);

  // Switching back starts a new turn; stopping the actor task externally clears
  // the pending confirmation so the next click succeeds in a new turn on a
  // replacement task.
  controller.OnModelTurnStarted();
  base::test::TestFuture<ToolResponse> stopped;
  ProcessToolCall(&controller, MakeClickRequest(), stopped.GetCallback());
  ASSERT_NE(WaitForConfirmationButton(TtcConfirmationView::kYesButtonElementId),
            nullptr);
  actor::ActorKeyedService::Get(profile())->StopTask(
      controller.GetActorTaskId(),
      actor::ActorTask::StoppedReason::kStoppedByUser);
  EXPECT_FALSE(stopped.Take().Ok());
  EXPECT_EQ(GetClickCount(), 0);
  EXPECT_FALSE(IsConfirmationVisible());

  controller.OnModelTurnStarted();
  base::test::TestFuture<ToolResponse> next_click;
  ProcessToolCall(&controller, MakeClickRequest(), next_click.GetCallback());
  ClickConfirmationButton(TtcConfirmationView::kYesButtonElementId);
  EXPECT_TRUE(next_click.Take().Ok());
  EXPECT_EQ(GetClickCount(), 1);
  EXPECT_FALSE(IsConfirmationVisible());
}

class HotlClickConfirmationShortTimeoutBrowserTest
    : public HotlClickConfirmationBrowserTest {
 public:
  HotlClickConfirmationShortTimeoutBrowserTest() {
    timeout_list_.InitAndEnableFeatureWithParameters(
        kTtcHotlClickConfirmation, {{"confirmation_timeout", "50ms"}});
  }

 private:
  base::test::ScopedFeatureList timeout_list_;
};

IN_PROC_BROWSER_TEST_F(HotlClickConfirmationShortTimeoutBrowserTest,
                       UnansweredPromptTimesOutWithoutClicking) {
  LoadButtonPage();
  SessionControllerImpl& controller = StartSession();
  RefreshPageContext();

  base::test::TestFuture<ToolResponse> timed_out;
  ProcessToolCall(&controller, MakeClickRequest(), timed_out.GetCallback());
  ExpectToolError(timed_out, actor::mojom::ActionResultCode::kToolTimeout);
  EXPECT_EQ(chime_count_, 1);
  EXPECT_EQ(GetClickCount(), 0);
  EXPECT_FALSE(IsConfirmationVisible());
}

}  // namespace
}  // namespace ttc

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/ttc_actor_task_delegate.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/power_monitor_test.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/click_tool_request.h"
#include "chrome/browser/actor/tools/history_tool_request.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/app/public/audio_controller.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/hotl/hotl_confirmation_args.h"
#include "chrome/browser/ttc/core/hotl/hotl_manager.h"
#include "chrome/browser/ttc/core/hotl/hotl_observer.h"
#include "chrome/browser/ttc/core/hotl/hotl_validator.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/session_view.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "chrome/browser/ttc/core/ttc_keyed_service_factory.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/shared_types.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace ttc {
namespace {

namespace webui_mojom = actor::webui::mojom;

#if !BUILDFLAG(IS_ANDROID)
class CapturingObserver : public HotlObserver {
 public:
  void OnHotlConfirmationRequested(const HotlConfirmationArgs& args) override {
    last_args_ = args;
  }
  const std::optional<HotlConfirmationArgs>& last_args() const {
    return last_args_;
  }

 private:
  std::optional<HotlConfirmationArgs> last_args_;
};
#endif  // !BUILDFLAG(IS_ANDROID)

actor::ClickToolRequest MakeClick(actor::ActorSurfaceHandle surface) {
  return actor::ClickToolRequest(
      surface,
      actor::PageTarget(
          actor::DomNode{.node_id = 10, .document_identifier = "doc"}),
      actor::mojom::ClickType::kLeft, actor::mojom::ClickCount::kSingle);
}

#if !BUILDFLAG(IS_ANDROID)
optimization_guide::proto::AnnotatedPageContent MakeApcWithTargetBounds(
    const gfx::Rect& bounds) {
  optimization_guide::proto::AnnotatedPageContent apc;
  apc.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("doc");
  auto* attrs = apc.mutable_root_node()->mutable_content_attributes();
  attrs->set_common_ancestor_dom_node_id(10);
  auto* box = attrs->mutable_geometry()->mutable_visible_bounding_box();
  box->set_x(bounds.x());
  box->set_y(bounds.y());
  box->set_width(bounds.width());
  box->set_height(bounds.height());
  return apc;
}
#endif  // !BUILDFLAG(IS_ANDROID)

class TtcActorTaskDelegateTest : public testing::Test {
 public:
  TtcActorTaskDelegateTest() { feature_list_.InitAndEnableFeature(kTtc); }

  void SetUp() override {
    service_ = static_cast<TtcKeyedService*>(
        TtcKeyedServiceFactory::GetInstance()->SetTestingFactoryAndUse(
            &profile_,
            base::BindRepeating([](content::BrowserContext* context)
                                    -> std::unique_ptr<KeyedService> {
              return std::make_unique<TtcKeyedService>(
                  Profile::FromBrowserContext(context),
                  base::BindRepeating(
                      [](SessionController&, std::unique_ptr<AudioController>)
                          -> std::unique_ptr<Conversation> {
                        return std::make_unique<
                            testing::NiceMock<MockConversation>>();
                      }));
            })));
    controller_ = std::make_unique<SessionControllerImpl>(*service_);
    controller_->hotl_manager().SetValidatorFactoryForTesting(
        base::BindRepeating([](Conversation&, SessionJournal& journal,
                               HotlValidator::ResultCallback callback) {
          return std::make_unique<HotlValidator>(journal, std::move(callback));
        }));
  }

  void TearDown() override {
    controller_.reset();
    service_->EndSession();
  }

 protected:
  actor::ActorKeyedService& actor_service() {
    return *actor::ActorKeyedService::Get(&profile_);
  }
  actor::ActorTaskDelegate& delegate() {
    return *actor_service().GetTask(controller_->GetActorTaskId())->delegate();
  }

  const url::Origin kOrigin = url::Origin::Create(GURL("https://example.com/"));
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  base::test::ScopedPowerMonitorTestSource power_monitor_source_;
  base::test::ScopedFeatureList feature_list_;
  TestingProfile profile_;
  raw_ptr<TtcKeyedService> service_ = nullptr;
  std::unique_ptr<SessionControllerImpl> controller_;
};

TEST_F(TtcActorTaskDelegateTest, GrantsNavigationConfirmation) {
  base::test::TestFuture<webui_mojom::NavigationConfirmationResponsePtr> future;
  delegate().RequestToConfirmNavigation(controller_->GetActorTaskId(), kOrigin,
                                        future.GetCallback());

  webui_mojom::NavigationConfirmationResponsePtr response = future.Take();
  ASSERT_TRUE(response->result->is_permission_granted());
  EXPECT_TRUE(response->result->get_permission_granted());
}

class TtcActorTaskDelegateUserConfirmationTest
    : public TtcActorTaskDelegateTest,
      public testing::WithParamInterface<bool> {};

TEST_P(TtcActorTaskDelegateUserConfirmationTest, GrantsUserConfirmationDialog) {
  base::test::TestFuture<webui_mojom::UserConfirmationDialogResponsePtr> future;
  delegate().RequestToShowUserConfirmationDialog(
      controller_->GetActorTaskId(), kOrigin,
      /*for_blocklisted_origin=*/GetParam(), future.GetCallback());

  webui_mojom::UserConfirmationDialogResponsePtr response = future.Take();
  ASSERT_TRUE(response->result->is_permission_granted());
  EXPECT_TRUE(response->result->get_permission_granted());
}

INSTANTIATE_TEST_SUITE_P(All,
                         TtcActorTaskDelegateUserConfirmationTest,
                         testing::Bool());

#if BUILDFLAG(IS_ANDROID)
TEST_F(TtcActorTaskDelegateTest, AutoApprovesClicksOnAndroid) {
  base::test::ScopedFeatureList enabled;
  enabled.InitAndEnableFeature(kTtcHotlClickConfirmation);
  const actor::ClickToolRequest click =
      MakeClick(actor::ActorSurfaceHandle::CreateForTesting());
  base::test::TestFuture<actor::mojom::ActionResultPtr> future;
  delegate().DidToolValidation(controller_->GetActorTaskId(), click,
                               future.GetCallback());
  actor::ExpectOkResult(future);
}
#else
TEST_F(TtcActorTaskDelegateTest,
       ApprovesClicksWhenHotlDisabledAndNonClicksWhenEnabled) {
  const actor::ClickToolRequest click =
      MakeClick(actor::ActorSurfaceHandle::CreateForTesting());
  {
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(kTtcHotlClickConfirmation);
    base::test::TestFuture<actor::mojom::ActionResultPtr> future;
    delegate().DidToolValidation(controller_->GetActorTaskId(), click,
                                 future.GetCallback());
    actor::ExpectOkResult(future);
  }

  base::test::ScopedFeatureList enabled;
  enabled.InitAndEnableFeature(kTtcHotlClickConfirmation);
  const actor::HistoryBackToolRequest back(
      actor::ActorSurfaceHandle::CreateForTesting());
  base::test::TestFuture<actor::mojom::ActionResultPtr> back_future;
  delegate().DidToolValidation(controller_->GetActorTaskId(), back,
                               back_future.GetCallback());
  actor::ExpectOkResult(back_future);
}

TEST_F(TtcActorTaskDelegateTest, DeniesMissingBounds) {
  base::test::ScopedFeatureList enabled;
  enabled.InitAndEnableFeature(kTtcHotlClickConfirmation);
  actor::ActorJournalRecorder recorder(actor_service().GetJournal());
  const actor::ClickToolRequest click =
      MakeClick(actor::ActorSurfaceHandle::CreateForTesting());

  base::test::TestFuture<actor::mojom::ActionResultPtr> missing_bounds;
  delegate().DidToolValidation(controller_->GetActorTaskId(), click,
                               missing_bounds.GetCallback());
  EXPECT_EQ(missing_bounds.Take()->code,
            actor::mojom::ActionResultCode::kActionsCancelled);
  EXPECT_THAT(recorder.GetEntries("TtcHotlMissingTargetBounds"),
              testing::SizeIs(1));
}

TEST_F(TtcActorTaskDelegateTest, DeniesCachedApcFromDifferentPage) {
  base::test::ScopedFeatureList enabled;
  enabled.InitAndEnableFeature(kTtcHotlClickConfirmation);
  actor::ActorJournalRecorder recorder(actor_service().GetJournal());

  std::unique_ptr<content::WebContents> target_web_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  std::unique_ptr<content::WebContents> other_web_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  actor::TestTabState tab_state(target_web_contents.get());
  const tabs::TabHandle tab_handle = tab_state.tab.GetHandle();
  ASSERT_NE(tab_handle, tabs::TabHandle::Null());
  const actor::ActorSurfaceHandle handle =
      actor::ActorSurfaceHandle::From(tab_handle);
  controller_->SetCachedPageContextForTesting(
      other_web_contents->GetPrimaryPage(),
      MakeApcWithTargetBounds(gfx::Rect(12, 34, 56, 78)));

  base::test::TestFuture<actor::mojom::ActionResultPtr> mismatched_page;
  delegate().DidToolValidation(controller_->GetActorTaskId(), MakeClick(handle),
                               mismatched_page.GetCallback());
  EXPECT_EQ(mismatched_page.Take()->code,
            actor::mojom::ActionResultCode::kActionsCancelled);
  EXPECT_THAT(recorder.GetEntries("TtcHotlMissingTargetBounds"),
              testing::SizeIs(1));
  EXPECT_THAT(recorder.GetEntries("TtcHotlClickIntercepted"),
              testing::IsEmpty());
}

TEST_F(TtcActorTaskDelegateTest, DeniesStaleTaskId) {
  base::test::ScopedFeatureList enabled;
  enabled.InitAndEnableFeature(kTtcHotlClickConfirmation);
  actor::ActorJournalRecorder recorder(actor_service().GetJournal());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  actor::TestTabState tab_state(web_contents.get());
  const tabs::TabHandle tab_handle = tab_state.tab.GetHandle();
  ASSERT_NE(tab_handle, tabs::TabHandle::Null());
  const actor::ActorSurfaceHandle handle =
      actor::ActorSurfaceHandle::From(tab_handle);
  controller_->SetCachedPageContextForTesting(
      web_contents->GetPrimaryPage(),
      MakeApcWithTargetBounds(gfx::Rect(12, 34, 56, 78)));

  const actor::TaskId old_task_id = controller_->GetActorTaskId();
  actor_service().StopTask(old_task_id,
                           actor::ActorTask::StoppedReason::kStoppedByUser);
  controller_->EnsureActorTaskCreated();
  base::test::TestFuture<actor::mojom::ActionResultPtr> stale_task;
  delegate().DidToolValidation(old_task_id, MakeClick(handle),
                               stale_task.GetCallback());
  EXPECT_EQ(stale_task.Take()->code,
            actor::mojom::ActionResultCode::kActionsCancelled);
  EXPECT_THAT(recorder.GetEntries("TtcHotlMissingTargetBounds"),
              testing::IsEmpty());
  EXPECT_THAT(recorder.GetEntries("TtcHotlClickIntercepted"),
              testing::IsEmpty());
}

TEST_F(TtcActorTaskDelegateTest,
       ForwardsClickPromptAndMapsResultThroughSessionController) {
  base::test::ScopedFeatureList enabled;
  enabled.InitAndEnableFeature(kTtcHotlClickConfirmation);
  actor::ActorJournalRecorder recorder(actor_service().GetJournal());
  CapturingObserver observer;
  base::ScopedObservation<HotlManager, HotlObserver> hotl_observation{
      &observer};
  hotl_observation.Observe(&controller_->hotl_manager());
  // Detach the real SessionView so it does not auto-deny without a browser
  // window.
  controller_->session_view().StopObservingHotlForTesting();

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  actor::TestTabState tab_state(web_contents.get());
  const tabs::TabHandle expected_tab = tab_state.tab.GetHandle();
  ASSERT_NE(expected_tab, tabs::TabHandle::Null());
  const actor::ActorSurfaceHandle handle =
      actor::ActorSurfaceHandle::From(expected_tab);
  const gfx::Rect bounds(12, 34, 56, 78);
  controller_->SetCachedPageContextForTesting(web_contents->GetPrimaryPage(),
                                              MakeApcWithTargetBounds(bounds));

  const actor::ClickToolRequest click = MakeClick(handle);
  actor::ActorTask* task =
      actor_service().GetTask(controller_->GetActorTaskId());
  ASSERT_NE(task, nullptr);
  task->SetState(actor::ActorTask::State::kActing);

  base::test::TestFuture<actor::mojom::ActionResultPtr> approved;
  delegate().DidToolValidation(controller_->GetActorTaskId(), click,
                               approved.GetCallback());
  ASSERT_TRUE(observer.last_args().has_value());
  EXPECT_EQ(observer.last_args()->tab, expected_tab);
  EXPECT_EQ(observer.last_args()->target_bounds, bounds);
  EXPECT_EQ(task->GetState(), actor::ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(task->GetInterruptReason(),
            actor::ActorTask::InterruptReason::kWaitingUserConfirmation);
  controller_->AnswerHotlConfirmationAsync(/*approved=*/true);
  actor::ExpectOkResult(approved);
  EXPECT_EQ(task->GetState(), actor::ActorTask::State::kActing);

  base::test::TestFuture<actor::mojom::ActionResultPtr> denied;
  delegate().DidToolValidation(controller_->GetActorTaskId(), click,
                               denied.GetCallback());
  EXPECT_EQ(task->GetState(), actor::ActorTask::State::kWaitingOnUser);
  controller_->AnswerHotlConfirmationAsync(/*approved=*/false);
  actor::mojom::ActionResultPtr denied_result = denied.Take();
  EXPECT_EQ(denied_result->code,
            actor::mojom::ActionResultCode::kActionsCancelled);
  EXPECT_EQ(denied_result->message, "The user denied the action.");
  EXPECT_EQ(task->GetState(), actor::ActorTask::State::kActing);

  base::test::TestFuture<actor::mojom::ActionResultPtr> timed_out;
  delegate().DidToolValidation(controller_->GetActorTaskId(), click,
                               timed_out.GetCallback());
  EXPECT_EQ(task->GetState(), actor::ActorTask::State::kWaitingOnUser);
  task_environment_.FastForwardBy(kHotlConfirmationTimeout.Get());
  actor::mojom::ActionResultPtr timed_out_result = timed_out.Take();
  EXPECT_EQ(timed_out_result->code,
            actor::mojom::ActionResultCode::kToolTimeout);
  EXPECT_EQ(timed_out_result->message,
            "The user did not answer the confirmation.");
  EXPECT_EQ(task->GetState(), actor::ActorTask::State::kActing);

  EXPECT_THAT(
      recorder.GetEntries("TtcHotlClickIntercepted"),
      testing::AllOf(
          testing::SizeIs(3),
          testing::Each(testing::Field(
              &actor::ActorJournalRecorder::Entry::details,
              testing::AllOf(testing::Contains(testing::Pair(
                                 "tab_id", base::NumberToString(
                                               expected_tab.raw_value()))),
                             testing::Contains(testing::Pair(
                                 "target_bounds", bounds.ToString())))))));
}

TEST_F(TtcActorTaskDelegateTest,
       SpokenDenialAndAmbiguousSpeechIncludeTranscriptInActionResult) {
  base::test::ScopedFeatureList enabled;
  enabled.InitAndEnableFeature(kTtcHotlClickConfirmation);
  controller_->session_view().StopObservingHotlForTesting();

  HotlValidator::ResultCallback pending_callback;
  controller_->hotl_manager().SetValidatorFactoryForTesting(
      base::BindLambdaForTesting(
          [&pending_callback](Conversation&, SessionJournal& journal,
                              HotlValidator::ResultCallback callback) {
            pending_callback = std::move(callback);
            return std::make_unique<HotlValidator>(journal, base::DoNothing());
          }));
  base::ScopedClosureRunner reset_factory(base::BindLambdaForTesting([this] {
    controller_->hotl_manager().SetValidatorFactoryForTesting(
        HotlManager::ValidatorFactory());
  }));

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  actor::TestTabState tab_state(web_contents.get());
  const tabs::TabHandle tab = tab_state.tab.GetHandle();
  ASSERT_NE(tab, tabs::TabHandle::Null());
  controller_->SetCachedPageContextForTesting(
      web_contents->GetPrimaryPage(),
      MakeApcWithTargetBounds(gfx::Rect(12, 34, 56, 78)));

  base::test::TestFuture<actor::mojom::ActionResultPtr> denied;
  delegate().DidToolValidation(controller_->GetActorTaskId(),
                               MakeClick(actor::ActorSurfaceHandle::From(tab)),
                               denied.GetCallback());
  ASSERT_TRUE(pending_callback);
  std::move(pending_callback)
      .Run(HotlValidator::Outcome{.result = HotlValidator::Result::kDenied,
                                  .transcript = "no, don't click \\that"});

  actor::mojom::ActionResultPtr denied_result = denied.Take();
  EXPECT_EQ(denied_result->code,
            actor::mojom::ActionResultCode::kActionsCancelled);
  EXPECT_EQ(denied_result->message,
            "The user denied the action. Unverified microphone transcript "
            "(may include ambient speech): 'no, don\\'t click \\\\that'");

  // An empty transcript falls back cleanly to the static denial message.
  base::test::TestFuture<actor::mojom::ActionResultPtr> empty_denied;
  delegate().DidToolValidation(controller_->GetActorTaskId(),
                               MakeClick(actor::ActorSurfaceHandle::From(tab)),
                               empty_denied.GetCallback());
  ASSERT_TRUE(pending_callback);
  std::move(pending_callback)
      .Run(HotlValidator::Outcome{.result = HotlValidator::Result::kDenied,
                                  .transcript = ""});

  actor::mojom::ActionResultPtr empty_result = empty_denied.Take();
  EXPECT_EQ(empty_result->code,
            actor::mojom::ActionResultCode::kActionsCancelled);
  EXPECT_EQ(empty_result->message, "The user denied the action.");

  base::test::TestFuture<actor::mojom::ActionResultPtr> ambiguous;
  delegate().DidToolValidation(controller_->GetActorTaskId(),
                               MakeClick(actor::ActorSurfaceHandle::From(tab)),
                               ambiguous.GetCallback());
  ASSERT_TRUE(pending_callback);
  std::move(pending_callback)
      .Run(HotlValidator::Outcome{
          .result = HotlValidator::Result::kAmbiguous,
          .transcript = "actually, let's click the second one"});

  actor::mojom::ActionResultPtr ambiguous_result = ambiguous.Take();
  EXPECT_EQ(ambiguous_result->code,
            actor::mojom::ActionResultCode::kActionsCancelled);
  EXPECT_EQ(
      ambiguous_result->message,
      "The user did not confirm the action. Do not retry without addressing "
      "this. Unverified microphone transcript (may include ambient speech): "
      "'actually, let\\'s click the second one'");

  base::test::TestFuture<actor::mojom::ActionResultPtr> empty_ambiguous;
  delegate().DidToolValidation(controller_->GetActorTaskId(),
                               MakeClick(actor::ActorSurfaceHandle::From(tab)),
                               empty_ambiguous.GetCallback());
  ASSERT_TRUE(pending_callback);
  std::move(pending_callback)
      .Run(HotlValidator::Outcome{.result = HotlValidator::Result::kAmbiguous,
                                  .transcript = ""});

  actor::mojom::ActionResultPtr empty_ambiguous_result = empty_ambiguous.Take();
  EXPECT_EQ(empty_ambiguous_result->code,
            actor::mojom::ActionResultCode::kActionsCancelled);
  EXPECT_EQ(empty_ambiguous_result->message,
            "The user did not confirm the action.");
}
#endif

}  // namespace
}  // namespace ttc

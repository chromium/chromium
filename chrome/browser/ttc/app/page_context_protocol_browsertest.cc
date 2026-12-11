// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/test/test_future.h"
#include "chrome/browser/optimization_guide/mock_remote_model_executor.h"
#include "chrome/browser/ttc/app/app_browser_test_base.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "chrome/browser/ttc/core/ttc_page_context_monitor.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/optimization_guide/proto/features/streaming/ttc.pb.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "pdf/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/protobuf/src/google/protobuf/message_lite.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace ttc {

namespace {

namespace proto = optimization_guide::proto;

std::vector<std::string> CollectText(const proto::ContentNode& node) {
  std::vector<std::string> text;
  if (node.content_attributes().has_text_data()) {
    text.push_back(node.content_attributes().text_data().text_content());
  }

  for (const proto::ContentNode& child : node.children_nodes()) {
    std::vector<std::string> child_text = CollectText(child);
    text.insert(text.end(), std::make_move_iterator(child_text.begin()),
                std::make_move_iterator(child_text.end()));
  }

  return text;
}

void ExpectClearedContextUpdate(const proto::ContextUpdate& update) {
  EXPECT_FALSE(update.has_active_tab());
  EXPECT_FALSE(update.has_annotated_page_content());
  EXPECT_FALSE(update.has_restriction_reason());
  EXPECT_EQ(update.restriction_reason(),
            proto::ContextUpdate::PAGE_RESTRICTION_REASON_UNSPECIFIED);
  EXPECT_EQ(update.ByteSizeLong(), 0u);
}

class TtcPageContextProtocolBrowserTest : public AppBrowserTestBase {
 public:
  TtcPageContextProtocolBrowserTest() = default;
  ~TtcPageContextProtocolBrowserTest() override = default;

  void StartSession() {
    ON_CALL(*model_execution_session(), Send)
        .WillByDefault([callback = context_updates_.GetRepeatingCallback()](
                           const google::protobuf::MessageLite& message) {
          proto::TtcClientFrame frame;
          CHECK(frame.ParseFromString(message.SerializeAsString()));
          if (frame.has_context_update()) {
            callback.Run(frame.context_update());
          }
        });

    StartSessionAndConnectBackend();
    RespondSessionStatus(proto::SessionStatusResponse::STATE_CONNECTED,
                         "session_1");
    ASSERT_EQ(session_controller()->GetSessionLifecycle(),
              SessionLifecycle::kLive);
    // Session startup invalidates page context when binding to the initial
    // active tab without starting a page context fetch.
    ExpectClearedContextUpdate(TakeNextContextUpdate());
  }

  void RespondUserTurnState(proto::UserTurnStateUpdate::State state) {
    proto::TtcServerFrame frame;
    frame.mutable_user_turn_state_update()->set_state(state);
    SimulateResponse(frame);
  }

  // Simulates a complete user turn (`TURN_STARTED` followed by `TURN_COMPLETED`
  // once context arrives) and returns the resulting `ContextUpdate`.
  proto::ContextUpdate TriggerUserTurnAndTakeContextUpdate() {
    RespondUserTurnState(proto::UserTurnStateUpdate::TURN_STARTED);
    proto::ContextUpdate update = TakeNextContextUpdate();
    RespondUserTurnState(proto::UserTurnStateUpdate::TURN_COMPLETED);
    return update;
  }

  void RespondModelTurnState(proto::ModelTurnStateUpdate::State state,
                             int64_t generation_id) {
    proto::TtcServerFrame frame;
    proto::ModelTurnStateUpdate* update =
        frame.mutable_model_turn_state_update();
    update->set_state(state);
    update->set_generation_id(generation_id);
    SimulateResponse(frame);
  }

  proto::ContextUpdate TakeNextContextUpdate() {
    return context_updates_.Take();
  }

  bool HasPendingContextUpdates() const { return context_updates_.IsReady(); }

  TtcPageContextMonitor* page_context_monitor() {
    return session_controller()
               ? session_controller()->page_context_monitor_for_testing()
               : nullptr;
  }

 private:
  base::test::TestFuture<proto::ContextUpdate> context_updates_{
      base::test::TestFutureMode::kQueue};
};

IN_PROC_BROWSER_TEST_F(TtcPageContextProtocolBrowserTest,
                       NavigationClearsContextAndUserTurnSendsUpdatedContext) {
  const GURL first_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), first_url));

  StartSession();
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  EXPECT_FALSE(HasPendingContextUpdates());

  proto::ContextUpdate initial_update = TriggerUserTurnAndTakeContextUpdate();
  EXPECT_EQ(initial_update.active_tab().url(), first_url.spec());
  EXPECT_EQ(initial_update.active_tab().title(), "OK");
  EXPECT_EQ(initial_update.active_tab().mime_type(), "text/html");
  ASSERT_TRUE(initial_update.has_annotated_page_content());
  EXPECT_THAT(CollectText(initial_update.annotated_page_content().root_node()),
              testing::Contains(testing::HasSubstr("Non empty simple page")));

  const GURL second_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), second_url));

  ExpectClearedContextUpdate(TakeNextContextUpdate());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  FlushMessageLoop();
  EXPECT_FALSE(HasPendingContextUpdates());

  proto::ContextUpdate navigation_update =
      TriggerUserTurnAndTakeContextUpdate();
  EXPECT_EQ(navigation_update.active_tab().url(), second_url.spec());
  EXPECT_EQ(navigation_update.active_tab().title(), "Title Of Awesomeness");
  ASSERT_TRUE(navigation_update.has_annotated_page_content());
  EXPECT_THAT(
      CollectText(navigation_update.annotated_page_content().root_node()),
      testing::Contains(testing::HasSubstr("This page has a title.")));
}

IN_PROC_BROWSER_TEST_F(TtcPageContextProtocolBrowserTest,
                       UserTurnStartSendsRefreshedContextUpdate) {
  const GURL url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  StartSession();
  ASSERT_NE(page_context_monitor(), nullptr);
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());

  RespondUserTurnState(proto::UserTurnStateUpdate::TURN_STARTED);
  EXPECT_TRUE(page_context_monitor()->IsFetchingForTesting());

  proto::ContextUpdate initial_update = TakeNextContextUpdate();
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  EXPECT_EQ(initial_update.active_tab().url(), url.spec());
  ASSERT_TRUE(initial_update.has_annotated_page_content());
  EXPECT_THAT(CollectText(initial_update.annotated_page_content().root_node()),
              testing::Contains(testing::HasSubstr("Non empty simple page")));

  RespondUserTurnState(proto::UserTurnStateUpdate::TURN_COMPLETED);
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());

  ASSERT_TRUE(content::ExecJs(
      web_contents(), "document.body.textContent = 'First dynamic update';"));

  RespondUserTurnState(proto::UserTurnStateUpdate::TURN_STARTED);
  EXPECT_TRUE(page_context_monitor()->IsFetchingForTesting());

  proto::ContextUpdate first_turn_update = TakeNextContextUpdate();
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  EXPECT_EQ(first_turn_update.active_tab().url(), url.spec());
  ASSERT_TRUE(first_turn_update.has_annotated_page_content());
  EXPECT_THAT(
      CollectText(first_turn_update.annotated_page_content().root_node()),
      testing::Contains(testing::HasSubstr("First dynamic update")));

  RespondUserTurnState(proto::UserTurnStateUpdate::TURN_COMPLETED);
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());

  ASSERT_TRUE(content::ExecJs(
      web_contents(), "document.body.textContent = 'Second dynamic update';"));

  constexpr int64_t kGenerationId = 1;
  RespondModelTurnState(proto::ModelTurnStateUpdate::TURN_STARTED,
                        kGenerationId);
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  RespondModelTurnState(proto::ModelTurnStateUpdate::GENERATION_COMPLETED,
                        kGenerationId);
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  RespondModelTurnState(proto::ModelTurnStateUpdate::TURN_COMPLETED,
                        kGenerationId);
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());

  RespondUserTurnState(proto::UserTurnStateUpdate::TURN_STARTED);
  EXPECT_TRUE(page_context_monitor()->IsFetchingForTesting());

  proto::ContextUpdate second_turn_update = TakeNextContextUpdate();
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  EXPECT_EQ(second_turn_update.active_tab().url(), url.spec());
  ASSERT_TRUE(second_turn_update.has_annotated_page_content());
  EXPECT_THAT(
      CollectText(second_turn_update.annotated_page_content().root_node()),
      testing::AllOf(
          testing::Contains(testing::HasSubstr("Second dynamic update")),
          testing::Not(
              testing::Contains(testing::HasSubstr("First dynamic update")))));
}

#if BUILDFLAG(ENABLE_PDF)
// A PDF has no APC, so its context update carries just the tab, including its
// MIME type.
IN_PROC_BROWSER_TEST_F(TtcPageContextProtocolBrowserTest,
                       PdfSendsContextUpdateWithMimeType) {
  const GURL html_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), html_url));

  StartSession();

  proto::ContextUpdate initial_update = TriggerUserTurnAndTakeContextUpdate();
  EXPECT_EQ(initial_update.active_tab().url(), html_url.spec());
  EXPECT_EQ(initial_update.active_tab().mime_type(), "text/html");
  EXPECT_TRUE(initial_update.has_annotated_page_content());

  const GURL pdf_url = embedded_test_server()->GetURL("/pdf/test.pdf");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), pdf_url));

  ExpectClearedContextUpdate(TakeNextContextUpdate());

  proto::ContextUpdate pdf_update = TriggerUserTurnAndTakeContextUpdate();
  EXPECT_EQ(pdf_update.active_tab().url(), pdf_url.spec());
  EXPECT_EQ(pdf_update.active_tab().mime_type(), "application/pdf");
  EXPECT_FALSE(pdf_update.has_annotated_page_content());
}
#endif  // BUILDFLAG(ENABLE_PDF)

IN_PROC_BROWSER_TEST_F(TtcPageContextProtocolBrowserTest,
                       RestrictedPageSendsRestrictionReasonWithoutTabDetails) {
  const GURL html_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), html_url));

  StartSession();

  proto::ContextUpdate initial_update = TriggerUserTurnAndTakeContextUpdate();
  EXPECT_EQ(initial_update.active_tab().url(), html_url.spec());
  EXPECT_EQ(initial_update.restriction_reason(),
            proto::ContextUpdate::PAGE_RESTRICTION_REASON_UNSPECIFIED);
  EXPECT_TRUE(initial_update.has_annotated_page_content());

  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL("chrome://version")));

  ExpectClearedContextUpdate(TakeNextContextUpdate());

  proto::ContextUpdate restricted_update =
      TriggerUserTurnAndTakeContextUpdate();
  EXPECT_EQ(restricted_update.restriction_reason(),
            proto::ContextUpdate::PAGE_RESTRICTION_REASON_UNSUPPORTED_SCHEME);
  EXPECT_FALSE(restricted_update.has_active_tab());
  EXPECT_FALSE(restricted_update.has_annotated_page_content());
}

IN_PROC_BROWSER_TEST_F(
    TtcPageContextProtocolBrowserTest,
    SwitchingTabsClearsContextAndUserTurnSendsNewTabContext) {
  const GURL first_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), first_url));

  const GURL second_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(AddTabAtIndex(1, second_url, ui::PAGE_TRANSITION_TYPED));

  StartSession();

  proto::ContextUpdate initial_update = TriggerUserTurnAndTakeContextUpdate();
  EXPECT_EQ(initial_update.active_tab().url(), second_url.spec());
  EXPECT_EQ(initial_update.active_tab().title(), "OK");
  EXPECT_TRUE(initial_update.has_annotated_page_content());

  browser()->GetTabStripModel()->ActivateTabAt(0);

  ExpectClearedContextUpdate(TakeNextContextUpdate());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  FlushMessageLoop();
  EXPECT_FALSE(HasPendingContextUpdates());

  proto::ContextUpdate switched_update = TriggerUserTurnAndTakeContextUpdate();
  EXPECT_EQ(switched_update.active_tab().url(), first_url.spec());
  EXPECT_EQ(switched_update.active_tab().title(), "Title Of Awesomeness");
  ASSERT_TRUE(switched_update.has_annotated_page_content());
  EXPECT_THAT(CollectText(switched_update.annotated_page_content().root_node()),
              testing::Contains(testing::HasSubstr("This page has a title.")));
}

IN_PROC_BROWSER_TEST_F(
    TtcPageContextProtocolBrowserTest,
    ClosingActiveTabClearsContextAndUserTurnSendsRemainingTabContext) {
  // Use distinct hosts so site isolation places the two tabs in separate
  // renderer processes, exercising fast shutdown when the active tab closes.
  const GURL first_url =
      embedded_test_server()->GetURL("a.test", "/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), first_url));

  const GURL second_url =
      embedded_test_server()->GetURL("b.test", "/simple.html");
  ASSERT_TRUE(AddTabAtIndex(1, second_url, ui::PAGE_TRANSITION_TYPED));

  StartSession();

  proto::ContextUpdate initial_update = TriggerUserTurnAndTakeContextUpdate();
  EXPECT_EQ(initial_update.active_tab().url(), second_url.spec());
  EXPECT_EQ(initial_update.active_tab().title(), "OK");
  EXPECT_TRUE(initial_update.has_annotated_page_content());

  browser()->GetTabStripModel()->CloseWebContentsAt(1,
                                                    TabCloseTypes::CLOSE_NONE);

  ExpectClearedContextUpdate(TakeNextContextUpdate());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  FlushMessageLoop();
  EXPECT_FALSE(HasPendingContextUpdates());

  proto::ContextUpdate remaining_update = TriggerUserTurnAndTakeContextUpdate();
  EXPECT_EQ(remaining_update.active_tab().url(), first_url.spec());
  EXPECT_EQ(remaining_update.active_tab().title(), "Title Of Awesomeness");
  ASSERT_TRUE(remaining_update.has_annotated_page_content());
  EXPECT_THAT(
      CollectText(remaining_update.annotated_page_content().root_node()),
      testing::Contains(testing::HasSubstr("This page has a title.")));
}

IN_PROC_BROWSER_TEST_F(TtcPageContextProtocolBrowserTest,
                       SlowNavigationClearsPageContextBeforeLoadCompletes) {
  const GURL initial_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), initial_url));

  StartSession();

  proto::ContextUpdate initial_update = TriggerUserTurnAndTakeContextUpdate();
  EXPECT_EQ(initial_update.active_tab().url(), initial_url.spec());
  EXPECT_TRUE(initial_update.has_annotated_page_content());

  // Hold back the embedded iframe so the new page commits without firing its
  // load event yet.
  const GURL main_url = embedded_test_server()->GetURL("/iframe.html");
  const GURL subframe_url = embedded_test_server()->GetURL("/title1.html");
  content::TestNavigationManager main_manager(web_contents(), main_url);
  content::TestNavigationManager subframe_manager(web_contents(), subframe_url);

  web_contents()->GetController().LoadURL(
      main_url, content::Referrer(), ui::PAGE_TRANSITION_TYPED, std::string());
  ASSERT_TRUE(main_manager.WaitForNavigationFinished());
  ASSERT_TRUE(subframe_manager.WaitForResponse());

  ExpectClearedContextUpdate(TakeNextContextUpdate());
  ASSERT_FALSE(web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  EXPECT_FALSE(HasPendingContextUpdates());

  ASSERT_TRUE(subframe_manager.WaitForNavigationFinished());
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  ASSERT_TRUE(web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame());
  EXPECT_FALSE(page_context_monitor()->IsFetchingForTesting());
  FlushMessageLoop();
  EXPECT_FALSE(HasPendingContextUpdates());

  proto::ContextUpdate loaded_update = TriggerUserTurnAndTakeContextUpdate();
  EXPECT_EQ(loaded_update.active_tab().url(), main_url.spec());
  EXPECT_EQ(loaded_update.active_tab().title(), "iframe test");
  EXPECT_TRUE(loaded_update.has_annotated_page_content());
}

IN_PROC_BROWSER_TEST_F(
    TtcPageContextProtocolBrowserTest,
    SwitchingTabsWhileUserTurnActiveClearsThenSendsNewContext) {
  const GURL first_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), first_url));

  const GURL second_url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(AddTabAtIndex(1, second_url, ui::PAGE_TRANSITION_TYPED));

  StartSession();

  // Keep the user turn active (`TURN_STARTED` without `TURN_COMPLETED`).
  RespondUserTurnState(proto::UserTurnStateUpdate::TURN_STARTED);
  proto::ContextUpdate initial_update = TakeNextContextUpdate();
  EXPECT_EQ(initial_update.active_tab().url(), second_url.spec());
  EXPECT_TRUE(initial_update.has_annotated_page_content());

  browser()->GetTabStripModel()->ActivateTabAt(0);

  ExpectClearedContextUpdate(TakeNextContextUpdate());

  proto::ContextUpdate switched_update = TakeNextContextUpdate();
  EXPECT_EQ(switched_update.active_tab().url(), first_url.spec());
  EXPECT_EQ(switched_update.active_tab().title(), "Title Of Awesomeness");
  ASSERT_TRUE(switched_update.has_annotated_page_content());
  EXPECT_THAT(CollectText(switched_update.annotated_page_content().root_node()),
              testing::Contains(testing::HasSubstr("This page has a title.")));
}

}  // namespace

}  // namespace ttc

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <string_view>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/critical_actions/critical_action_factory.h"
#include "chrome/browser/critical_actions/critical_action_ui_utils.h"
#include "chrome/browser/glic/actor/glic_actor_functional_browsertest.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/test_support/glic_api_test.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/common/webui_url_constants.h"
#include "components/actor/core/actor_features.h"
#include "components/critical_actions/core/browser/critical_action_metrics.h"
#include "components/critical_actions/core/browser/critical_action_service.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace glic::actor {
namespace {

// Must match `CONVERSATION_ID` in the .ts file.
constexpr char kConversationId[] = "c_chat_linkout_test";

// Tests that clicking "Open chat" on a critical action row on chrome://history
// opens Glic on the conversation at the turn where the action was taken.
//
// The JS side is the Glic web client: it records critical actions with
// performActions() and checks the PanelOpeningData that Glic receives. This
// side checks what is stored and clicks "Open chat" on chrome://history.
class GlicActorChatLinkoutFromHistoryBrowserTest
    : public GlicActorFunctionalBrowserTestBase {
 public:
  GlicActorChatLinkoutFromHistoryBrowserTest()
      : GlicActorFunctionalBrowserTestBase(GlicTestJsPath(
            "./glic_actor_chat_linkout_from_history_browsertest.js")) {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{blink::features::kWebMCP, {}},
         // For `window.toolManager`, which actor/script_tool.html uses.
         {blink::features::kWebMCPv2, {}},
         {::actor::kGlicActorEnableScriptTools, {}},
         {critical_actions::features::kCriticalActionHistory,
          {{"enable_turn_id_based_chat_linkouts", "true"}}}},
        /*disabled_features=*/{});
  }
  ~GlicActorChatLinkoutFromHistoryBrowserTest() override = default;

  void SetUpOnMainThread() override {
    GlicActorFunctionalBrowserTestBase::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
  }

 protected:
  critical_actions::CriticalActionService* GetCriticalActionService() {
    return critical_actions::CriticalActionFactory::GetForProfile(GetProfile());
  }

  // Returns the critical actions stored for `task_id`, once the pending ones
  // are written.
  std::vector<critical_actions::CriticalActionEntry>
  FlushAndGetCriticalActionsForTask(TaskId task_id) {
    history::BlockUntilHistoryProcessesPendingRequests(
        HistoryServiceFactory::GetForProfile(
            GetProfile(), ServiceAccessType::EXPLICIT_ACCESS));
    critical_actions::CriticalActionQueryOptions query_options;
    query_options.actor_task_id = base::NumberToString(task_id.value());
    TestFuture<std::vector<critical_actions::CriticalActionEntry>> future;
    GetCriticalActionService()->GetCriticalActions(query_options,
                                                   future.GetCallback());
    return future.Take();
  }

  // Closes the only Glic instance so the next linkout opens a closed panel and
  // delivers a fresh notifyPanelWillOpen(). Opening the conversation while the
  // panel is already open on the same tab is covered by
  // GlicInvokeConversationTurnBrowserTest. Use with ASSERT_NO_FATAL_FAILURE().
  void CloseOnlyGlicInstance() {
    GlicInstanceImpl* instance = GetOnlyGlicInstance();
    ASSERT_TRUE(instance);
    instance->CloseAllEmbedders({});
    ASSERT_OK(WaitForGlicClose(instance));
  }

  // Opens chrome://history in a new tab and clicks the control whose
  // `aria-label` is `aria_label`, then waits until Glic shows on that tab.
  // Closes Glic first so the click opens a closed panel and the web client gets
  // a new notifyPanelWillOpen(). Use with ASSERT_NO_FATAL_FAILURE().
  void OpenChatFromHistoryUi(std::string_view aria_label) {
    ASSERT_NO_FATAL_FAILURE(CloseOnlyGlicInstance());

    tabs::TabInterface* history_tab =
        CreateAndActivateTab(GURL(chrome::kChromeUIHistoryURL));

    // Recursively walks shadow roots to find the button by aria-label without
    // depending on chrome://history's internal DOM hierarchy.
    const std::string click_script = content::JsReplace(
        R"js(
          (() => {
            const findByAriaLabel = (root, label) => {
              for (const el of root.querySelectorAll('*')) {
                if (el.getAttribute('aria-label') === label) {
                  return el;
                }
                if (el.shadowRoot) {
                  const match = findByAriaLabel(el.shadowRoot, label);
                  if (match) {
                    return match;
                  }
                }
              }
              return null;
            };
            const button = findByAriaLabel(document, $1);
            if (!button) {
              return false;
            }
            button.click();
            return true;
          })()
        )js",
        aria_label);
    ASSERT_TRUE(base::test::RunUntil([&] {
      return content::EvalJs(history_tab->GetContents(), click_script) == true;
    })) << "No \"Open chat\" button labeled \""
        << aria_label << "\"";

    ASSERT_OK(WaitForGlicOpen(history_tab));
  }

  // Opens the conversation for `critical_action_id` on a new tab via the C++
  // linkout entry point (the same path chrome://history's Mojo handler
  // invokes), then waits until Glic shows on that tab. When `close_glic_first`
  // is true, closes Glic first so the linkout opens a closed panel and the web
  // client gets a new notifyPanelWillOpen(). Use with
  // ASSERT_NO_FATAL_FAILURE().
  void OpenChatForCriticalAction(std::string_view critical_action_id,
                                 bool close_glic_first = true) {
    if (close_glic_first) {
      ASSERT_NO_FATAL_FAILURE(CloseOnlyGlicInstance());
    }

    tabs::TabInterface* target_tab =
        CreateAndActivateTab(GURL(url::kAboutBlankURL));
    TestFuture<critical_actions::OpenConversationResult> result_future;
    critical_actions::OpenCriticalActionConversation(
        GetProfile(), target_tab->GetContents(), critical_action_id,
        critical_actions::OpenConversationSource::kCriticalActionRow,
        result_future.GetCallback());
    ASSERT_EQ(result_future.Get(),
              critical_actions::OpenConversationResult::kSuccess);

    ASSERT_OK(WaitForGlicOpen(target_tab));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicActorChatLinkoutFromHistoryBrowserTest,
                       testOpenChatLandsOnRecordedTurn) {
  ExecuteJsTest();
  const TaskId task_id = ExtractTaskIdFromStepData();

  std::vector<critical_actions::CriticalActionEntry> entries =
      FlushAndGetCriticalActionsForTask(task_id);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_NE(entries[0].visit_id, 0);
  EXPECT_EQ(entries[0].conversation_id, kConversationId);
  EXPECT_EQ(entries[0].conversation_anchor_id, "r_e2e_turn_42");

  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  ASSERT_NO_FATAL_FAILURE(
      OpenChatFromHistoryUi("Open chat for Used website tool: echo"));
  EXPECT_EQ(
      user_action_tester.GetActionCount("HistoryPage_CriticalActionOpenChat"),
      1);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !histogram_tester
                .GetAllSamples(
                    "CriticalActions.OpenConversationResult.CriticalActionRow")
                .empty();
  }));
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.OpenConversationResult.CriticalActionRow",
      critical_actions::OpenConversationResult::kSuccess, 1);
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.OpenConversation.HasConversationAnchor", true, 1);

  // The web client checks the PanelOpeningData.
  ContinueJsTest();
}

// A critical action recorded without a turn ID has no conversation anchor, so
// "Open chat" opens the conversation without a turn ID.
IN_PROC_BROWSER_TEST_F(GlicActorChatLinkoutFromHistoryBrowserTest,
                       testOpenChatWithoutTurnId) {
  ExecuteJsTest();
  const TaskId task_id = ExtractTaskIdFromStepData();

  std::vector<critical_actions::CriticalActionEntry> entries =
      FlushAndGetCriticalActionsForTask(task_id);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].conversation_id, kConversationId);
  EXPECT_EQ(entries[0].conversation_anchor_id, "");

  base::HistogramTester histogram_tester;
  ASSERT_NO_FATAL_FAILURE(
      OpenChatForCriticalAction(entries[0].critical_action_id));
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.OpenConversation.HasConversationAnchor", false, 1);

  ContinueJsTest();
}

// When a task records critical actions across two turns, opening each action's
// linkout lands on that action's own turn.
IN_PROC_BROWSER_TEST_F(GlicActorChatLinkoutFromHistoryBrowserTest,
                       testOpenChatSelectsTurnOfClickedAction) {
  ExecuteJsTest();
  const TaskId task_id = ExtractTaskIdFromStepData();

  std::vector<critical_actions::CriticalActionEntry> entries =
      FlushAndGetCriticalActionsForTask(task_id);
  ASSERT_EQ(entries.size(), 2u);
  std::string turn_1_action_id;
  std::string turn_2_action_id;
  for (const auto& entry : entries) {
    if (entry.conversation_anchor_id == "r_turn_1") {
      turn_1_action_id = entry.critical_action_id;
    } else if (entry.conversation_anchor_id == "r_turn_2") {
      turn_2_action_id = entry.critical_action_id;
    }
  }
  ASSERT_FALSE(turn_1_action_id.empty());
  ASSERT_FALSE(turn_2_action_id.empty());

  ASSERT_NO_FATAL_FAILURE(OpenChatForCriticalAction(turn_1_action_id));
  ContinueJsTest();
  ASSERT_NO_FATAL_FAILURE(OpenChatForCriticalAction(turn_2_action_id));
  ContinueJsTest();
}

// Opening a chat linkout while an actor task is still running in that
// conversation moves the panel to the new tab at the action's turn without
// cancelling the ongoing task, and subsequent actions on the task keep working.
IN_PROC_BROWSER_TEST_F(GlicActorChatLinkoutFromHistoryBrowserTest,
                       testOpenChatWhileTaskIsOngoing) {
  tabs::TabInterface* actuating_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(actuating_tab);
  ExecuteJsTest({.params = base::Value(base::NumberToString(
                     actuating_tab->GetHandle().raw_value()))});
  const TaskId task_id = ExtractTaskIdFromStepData();

  GlicInstanceImpl* instance = GetOnlyGlicInstance();
  ASSERT_TRUE(instance);
  EXPECT_TRUE(instance->IsActuating());

  std::vector<critical_actions::CriticalActionEntry> entries =
      FlushAndGetCriticalActionsForTask(task_id);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].conversation_id, kConversationId);
  EXPECT_EQ(entries[0].conversation_anchor_id, "r_turn_ongoing_1");

  // Keep Glic open on the actuating tab and open the linkout in a new tab.
  ASSERT_NO_FATAL_FAILURE(OpenChatForCriticalAction(
      entries[0].critical_action_id, /*close_glic_first=*/false));
  EXPECT_TRUE(instance->IsActuating());

  // The web client checks PanelOpeningData, then runs another action on the
  // still-running task before stopping it.
  ContinueJsTest();
  EXPECT_FALSE(instance->IsActuating());

  entries = FlushAndGetCriticalActionsForTask(task_id);
  EXPECT_THAT(
      entries,
      ::testing::UnorderedElementsAre(
          ::testing::Field(
              &critical_actions::CriticalActionEntry::conversation_anchor_id,
              "r_turn_ongoing_1"),
          ::testing::Field(
              &critical_actions::CriticalActionEntry::conversation_anchor_id,
              "r_turn_ongoing_2")));
}

}  // namespace
}  // namespace glic::actor

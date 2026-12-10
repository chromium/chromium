// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/webui_pinned_toolbar_actions.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ref.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/chrome_action_properties.h"
#include "chrome/browser/ui/ai_overlay_dialog/ai_overlay_dialog_controller.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/toolbar/download_button.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_pinned_toolbar_actions_test_base.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/webui_toolbar/utils/toolbar_button_utils.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_ui.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "components/collaboration/public/features.h"
#include "components/contextual_tasks/public/features.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/scoped_accessibility_mode_override.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_tree_update.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/accessibility/ax_update_notifier.h"
#include "ui/views/accessibility/ax_update_observer.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/webview/webview.h"

#if BUILDFLAG(IS_MAC)
#include "base/process/process_handle.h"
#include "content/public/browser/ax_inspect_factory.h"
#include "ui/accessibility/platform/inspect/ax_event_recorder.h"
#endif

namespace {

// Observes accessibility events to capture announcement text.
class AXAnnouncementObserver : public views::AXUpdateObserver {
 public:
  explicit AXAnnouncementObserver(views::AXUpdateNotifier* notifier) {
    observation_.Observe(notifier);
#if BUILDFLAG(IS_MAC)
    recorder_ = content::AXInspectFactory::CreateRecorder(
        content::AXInspectFactory::DefaultPlatformRecorderType(),
        /*manager=*/nullptr, base::GetCurrentProcId());
    recorder_->ListenToEvents(base::BindRepeating(
        &AXAnnouncementObserver::OnMacEvent, base::Unretained(this)));
#endif
  }

  // Waits for the expected announcement to be received. Returns true on
  // success, false on timeout.
  // On macOS, this will only wait for any announcement to be received.
  bool verify_last_announcement(int message_id) {
    bool result = base::test::RunUntil([&]() {
#if BUILDFLAG(IS_MAC)
      return mac_announcement_received_;
#else
      return last_announcement_ == l10n_util::GetStringUTF16(message_id);
#endif
    });
    // Reset after each verification to allow subsequent announcements to be
    // verified correctly.
    last_announcement_.clear();
#if BUILDFLAG(IS_MAC)
    mac_announcement_received_ = false;
#endif

    return result;
  }

 private:
  // views::AXUpdateObserver:
  void OnViewEvent(views::View* view, ax::mojom::Event event_type) override {
    if (event_type == ax::mojom::Event::kAlert) {
      ui::AXNodeData node_data;
      view->GetViewAccessibility().GetAccessibleNodeData(&node_data);
      last_announcement_ =
          node_data.GetString16Attribute(ax::mojom::StringAttribute::kName);
    }
  }

#if BUILDFLAG(IS_MAC)
  void OnMacEvent(const std::string& event) {
    if (event.find("AXAnnouncementRequested") != std::string::npos) {
      mac_announcement_received_ = true;
    }
  }

  std::unique_ptr<ui::AXEventRecorder> recorder_;
  bool mac_announcement_received_ = false;
#endif

  std::u16string last_announcement_;
  base::ScopedObservation<views::AXUpdateNotifier, views::AXUpdateObserver>
      observation_{this};
};

// Returns a copy of the first node in the accessibility tree of `web_contents`
// that satisfies `predicate`, or std::nullopt if there is none. A copy is
// returned so that callers can keep it across accessibility tree updates.
std::optional<ui::AXNodeData> FindAccessibilityNodeData(
    content::WebContents* web_contents,
    base::FunctionRef<bool(const ui::AXNodeData&)> predicate) {
  ui::AXTreeUpdate snapshot =
      content::GetAccessibilityTreeSnapshot(web_contents);
  auto it = std::ranges::find_if(snapshot.nodes, predicate);
  if (it == snapshot.nodes.end()) {
    return std::nullopt;
  }
  return *it;
}

constexpr char kPinnedActivationAction[] =
    "Actions.PinnedToolbarButtonActivation";

// Returns the per-action variant of `kPinnedActivationAction` for `action_id`.
std::string GetPinnedActivationActionName(actions::ActionId action_id) {
  std::optional<std::string> action_name =
      actions::ActionIdMap::ActionIdToString(action_id);
  CHECK(action_name.has_value());
  return base::StrCat({kPinnedActivationAction, ".", *action_name});
}

}  // namespace

class WebUIPinnedToolbarActionsBrowserTest
    : public WebUIPinnedToolbarActionsTestBase {
 protected:
  // Polls the accessibility tree of `web_contents` until the node with
  // `node_id` is a toggle button exposing `expected_name`,
  // `expected_description`, and `expected_checked_state`.
  testing::AssertionResult WaitForButtonAccessibleState(
      content::WebContents* web_contents,
      ui::AXNodeID node_id,
      std::string_view expected_name,
      std::string_view expected_description,
      ax::mojom::CheckedState expected_checked_state =
          ax::mojom::CheckedState::kFalse) {
    std::optional<ui::AXNodeData> node;
    if (base::test::RunUntil([&]() {
          node = FindAccessibilityNodeData(
              web_contents, [node_id](const ui::AXNodeData& data) {
                return data.id == node_id;
              });
          return node && node->role == ax::mojom::Role::kToggleButton &&
                 node->GetStringAttribute(ax::mojom::StringAttribute::kName) ==
                     expected_name &&
                 node->GetStringAttribute(
                     ax::mojom::StringAttribute::kDescription) ==
                     expected_description &&
                 node->GetCheckedState() == expected_checked_state;
        })) {
      return testing::AssertionSuccess();
    }
    return testing::AssertionFailure()
           << "Expected name=\"" << expected_name << "\" description=\""
           << expected_description
           << "\" checked_state=" << expected_checked_state
           << ". Actual: " << (node ? node->ToString() : "<missing>");
  }
};

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       PinUnpinIndividually) {
  for (const auto& [action_id, mojom_action] : kActionMappings) {
    PinAction(action_id, mojom_action);
    UnpinAction(action_id, mojom_action);
  }
}

// TODO(crbug.com/595432656): Flaky timeouts on Mac, Linux, and Windows CI.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
#define MAYBE_PinAllTogether DISABLED_PinAllTogether
#else
#define MAYBE_PinAllTogether PinAllTogether
#endif
IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       MAYBE_PinAllTogether) {
  for (const auto& [action_id, mojom_action] : kActionMappings) {
    PinAction(action_id, mojom_action);
    EXPECT_NO_FATAL_FAILURE(VerifyPinnedToolbarWidth());
  }

  for (const auto& [action_id, mojom_action] : kActionMappings) {
    UnpinAction(action_id, mojom_action);
  }
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest, RouteMediaIcons) {
  auto* action_item = static_cast<actions::StatefulImageActionItem*>(
      actions::ActionManager::Get().FindAction(
          kActionRouteMedia,
          BrowserActions::From(browser())->root_action_item()));

  struct Test {
    base::raw_ref<const gfx::VectorIcon> icon;
    std::string_view expected_icon;
  };

  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kRouteMedia;

  const auto kRouteMediaIcons =
      features::IsRoundedIconsEnabled()
          ? std::vector<Test>(
                {{base::raw_ref(vector_icons::kCastIcon),
                  std::string_view("webui-toolbar:cast")},
                 {base::raw_ref(vector_icons::kCastWarningIcon),
                  std::string_view("webui-toolbar:cast_warning")},
                 {base::raw_ref(vector_icons::kCastPauseIcon),
                  std::string_view("webui-toolbar:cast_pause")},
                 {base::raw_ref(vector_icons::kCastConnectedIcon),
                  std::string_view("webui-toolbar:cast_connected")}})
          : std::vector<Test>(
                {{base::raw_ref(
                      vector_icons::kMediaRouterIdleChromeRefreshOldIcon),
                  std::string_view(
                      "webui-toolbar:media_router_idle_chrome_refresh_old")},
                 {base::raw_ref(
                      vector_icons::kMediaRouterWarningChromeRefreshOldIcon),
                  std::string_view(
                      "webui-toolbar:media_router_warning_chrome_refresh_old")},
                 {base::raw_ref(vector_icons::kMediaRouterPausedOldIcon),
                  std::string_view("webui-toolbar:media_router_paused_old")},
                 {base::raw_ref(
                      vector_icons::kMediaRouterActiveChromeRefreshOldIcon),
                  std::string_view(
                      "webui-toolbar:media_router_active_chrome_refresh_old")},
                 {base::raw_ref(kCastChromeRefreshOldIcon),
                  std::string_view("webui-toolbar:cast_chrome_refresh_old")}});

  for (const auto& test : kRouteMediaIcons) {
    SCOPED_TRACE(test.expected_icon);
    action_item->SetStatefulImage(ui::ImageModel::FromVectorIcon(*test.icon));
    PinAction(kActionRouteMedia, mojom_action);

    // Make sure the icon got wired through.
    EXPECT_EQ(
        test.expected_icon,
        EvalJsOnPinnedAction(mojom_action, "return iconName || '(null)'"));

    // And the color. Like native pinned toolbar buttons, vector icons use the
    // toolbar button icon color rather than the action's own color. Check the
    // computed fill, as --iron-icon-fill-color is "currentColor" here; the
    // icon inherits its color from the toolbar-chip-button.
    const SkColor icon_color = BrowserView::GetBrowserViewForBrowser(browser())
                                   ->GetColorProvider()
                                   ->GetColor(kColorToolbarButtonIcon);
    ASSERT_EQ(SK_AlphaOPAQUE, SkColorGetA(icon_color));
    EXPECT_EQ(
        base::StringPrintf("rgb(%d, %d, %d)", SkColorGetR(icon_color),
                           SkColorGetG(icon_color), SkColorGetB(icon_color)),
        EvalJsOnPinnedAction(
            mojom_action,
            "const icon = btn?.querySelector('icon-from-table')"
            "    ?.shadowRoot?.querySelector('cr-icon'); "
            "return icon ? getComputedStyle(icon).fill : '(null)';"));

    UnpinAction(kActionRouteMedia, mojom_action);
  }
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       PasswordManagerIcon) {
  auto* action_item = static_cast<actions::StatefulImageActionItem*>(
      actions::ActionManager::Get().FindAction(
          kActionRouteMedia,
          BrowserActions::From(browser())->root_action_item()));
  action_item->SetStatefulImage(ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled()
          ? vector_icons::kPasswordManagerIcon
          : vector_icons::kPasswordManagerOldIcon));
  PinAction(
      kActionShowPasswordsBubbleOrPage,
      toolbar_ui_api::mojom::PinnedToolbarAction::kShowPasswordsBubbleOrPage);
  EXPECT_EQ(features::IsRoundedIconsEnabled()
                ? "webui-toolbar-shared:password_manager"
                : "webui-toolbar:password_manager_old",
            EvalJsOnPinnedAction(toolbar_ui_api::mojom::PinnedToolbarAction::
                                     kShowPasswordsBubbleOrPage,
                                 "return iconName || '(null)'"));
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest, SidePanelToggle) {
  actions::ActionId action_id = kActionSidePanelShowCustomizeChrome;
  auto mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kSidePanelShowCustomizeChrome;

  model_->UpdatePinnedState(action_id, true);
  ASSERT_TRUE(WaitForPinnedActionVisible(mojom_action));

  auto* side_panel_ui = SidePanelUI::From(browser());
  auto is_any_side_panel_showing = [&]() {
    return side_panel_ui->IsSidePanelShowing();
  };

  // Show side panel.
  EXPECT_TRUE(ClickPinnedAction(mojom_action));
  ASSERT_TRUE(base::test::RunUntil(is_any_side_panel_showing));

  // Dismiss side panel.
  EXPECT_TRUE(ClickPinnedAction(mojom_action));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !is_any_side_panel_showing(); }));
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       PinnedClickRecordsActivationUserActions) {
  constexpr actions::ActionId kActionId = kActionSidePanelShowCustomizeChrome;
  constexpr auto kMojomAction =
      toolbar_ui_api::mojom::PinnedToolbarAction::kSidePanelShowCustomizeChrome;
  base::UserActionTester user_action_tester;

  model_->UpdatePinnedState(kActionId, true);
  ASSERT_TRUE(WaitForPinnedActionVisible(kMojomAction));

  ASSERT_TRUE(ClickPinnedAction(kMojomAction));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return user_action_tester.GetActionCount(kPinnedActivationAction) == 1;
  }));
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   GetPinnedActivationActionName(kActionId)));
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       PoppedOutClickRecordsActivationUserActions) {
  constexpr actions::ActionId kActionId = kActionSidePanelShowCustomizeChrome;
  constexpr auto kMojomAction =
      toolbar_ui_api::mojom::PinnedToolbarAction::kSidePanelShowCustomizeChrome;
  base::UserActionTester user_action_tester;

  ASSERT_FALSE(model_->Contains(kActionId));
  GetPinnedToolbarActions()->ShowActionEphemerallyInToolbar(kActionId, true);
  ASSERT_TRUE(WaitForPinnedActionVisible(kMojomAction));

  ASSERT_TRUE(ClickPinnedAction(kMojomAction));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return user_action_tester.GetActionCount(kPinnedActivationAction) == 1;
  }));
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   GetPinnedActivationActionName(kActionId)));
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       DisabledActionDoesNotRecordActivationUserActions) {
  constexpr actions::ActionId kActionId = kActionSidePanelShowCustomizeChrome;
  constexpr auto kMojomAction =
      toolbar_ui_api::mojom::PinnedToolbarAction::kSidePanelShowCustomizeChrome;
  base::UserActionTester user_action_tester;
  actions::ActionItem* action_item = actions::ActionManager::Get().FindAction(
      kActionId, BrowserActions::From(browser())->root_action_item());
  ASSERT_TRUE(action_item);

  model_->UpdatePinnedState(kActionId, true);
  ASSERT_TRUE(WaitForPinnedActionVisible(kMojomAction));

  // Simulates a click that reaches the browser after the action was disabled
  // but before the WebUI received the disabled state.
  action_item->SetEnabled(false);
  GetPinnedToolbarActions()->Invoke(kMojomAction);
  EXPECT_EQ(0, user_action_tester.GetActionCount(kPinnedActivationAction));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   GetPinnedActivationActionName(kActionId)));
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest, InvokeActions) {
  // QR code generator and translate actions only work with a legitimate
  // non-chrome:// URL
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.ServeFilesFromSourceDirectory(GetChromeTestDataDir());
  ASSERT_TRUE(https_server.Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_server.GetURL("/href_translate_test.html")));

  for (const auto& [action_id, mojom_action] : kActionMappings) {
    auto* action_item = actions::ActionManager::Get().FindAction(
        action_id, BrowserActions::From(browser())->root_action_item());
    ASSERT_TRUE(action_item);
    action_item->SetEnabled(true);
    bool invoked = false;
    action_item->SetInvokeActionCallback(base::BindLambdaForTesting(
        [&](actions::ActionItem* item,
            actions::ActionInvocationContext context) { invoked = true; }));

    model_->UpdatePinnedState(action_id, true);
    ASSERT_TRUE(WaitForPinnedActionVisible(mojom_action));

    EXPECT_TRUE(ClickPinnedAction(mojom_action));
    ASSERT_TRUE(base::test::RunUntil([&]() { return invoked; }));
    model_->UpdatePinnedState(action_id, false);
    ASSERT_TRUE(WaitForPinnedActionHidden(mojom_action));
  }
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest, EphemeralActions) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());

  actions::ActionId action_id = kActionPrint;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint;

  // Initially not pinned and not visible.
  ASSERT_FALSE(model_->Contains(action_id));
  ASSERT_FALSE(IsPinnedActionVisible(mojom_action));

  // Show ephemerally.
  webui_toolbar_view->GetPinnedToolbarActions()->ShowActionEphemerallyInToolbar(
      action_id, true);

  ASSERT_TRUE(WaitForPinnedActionVisible(mojom_action));

  // Verify it's not highlighted.
  EXPECT_TRUE(EvalJsOnPinnedAction(mojom_action,
                                   "return !!btn && "
                                   "!btn.hasAttribute('is-menu-open');")
                  .ExtractBool());

  // Verify it's popped out and not prevented from overflowing.
  EXPECT_TRUE(EvalJsOnPinnedAction(
                  mojom_action,
                  "return actionEl.poppedOut && !actionEl.preventOverflow;")
                  .ExtractBool());

  // Hide ephemerally.
  webui_toolbar_view->GetPinnedToolbarActions()->ShowActionEphemerallyInToolbar(
      action_id, false);

  ASSERT_TRUE(WaitForPinnedActionHidden(mojom_action));
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       UpdateActionState) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());

  actions::ActionId action_id = kActionPrint;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint;

  // Initially not pinned and not visible.
  ASSERT_FALSE(model_->Contains(action_id));
  ASSERT_FALSE(IsPinnedActionVisible(mojom_action));

  // Activate action.
  webui_toolbar_view->GetPinnedToolbarActions()->UpdateActionState(action_id,
                                                                   true);

  ASSERT_TRUE(WaitForPinnedActionVisible(mojom_action));

  // Verify it's highlighted.
  EXPECT_TRUE(
      EvalJsOnPinnedAction(mojom_action,
                           "return !!btn && "
                           "btn.hasAttribute('is-menu-open') && "
                           "innerBtn.getAttribute('aria-pressed') === 'true';")
          .ExtractBool());

  // Deactivate action.
  webui_toolbar_view->GetPinnedToolbarActions()->UpdateActionState(action_id,
                                                                   false);

  ASSERT_TRUE(WaitForPinnedActionHidden(mojom_action));

  model_->UpdatePinnedState(action_id, true);

  ASSERT_TRUE(WaitForPinnedActionVisible(mojom_action));

  // Verify it's not highlighted.
  EXPECT_TRUE(
      EvalJsOnPinnedAction(mojom_action,
                           "return !!btn && "
                           "!btn.hasAttribute('is-menu-open') && "
                           "innerBtn.getAttribute('aria-pressed') === 'false';")
          .ExtractBool());

  // Activate action.
  webui_toolbar_view->GetPinnedToolbarActions()->UpdateActionState(action_id,
                                                                   true);

  // Verify it's highlighted.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJsOnPinnedAction(
               mojom_action,
               "return !!btn && "
               "btn.hasAttribute('is-menu-open') && "
               "innerBtn.getAttribute('aria-pressed') === 'true';")
        .ExtractBool();
  }));

  // Verify the action is prevented from overflowing, even though it's pinned
  // rather than popped out.
  EXPECT_TRUE(EvalJsOnPinnedAction(mojom_action,
                                   "return !actionEl.poppedOut && "
                                   "actionEl.state.highlighted && "
                                   "actionEl.preventOverflow;")
                  .ExtractBool());

  // Deactivate action.
  webui_toolbar_view->GetPinnedToolbarActions()->UpdateActionState(action_id,
                                                                   false);

  // Verify it may overflow again.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJsOnPinnedAction(mojom_action,
                                "return !actionEl.state.highlighted && "
                                "!actionEl.preventOverflow;")
        .ExtractBool();
  }));
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       ButtonEnabledState) {
  actions::ActionId action_id = kActionPrint;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint;

  model_->UpdatePinnedState(action_id, true);
  ASSERT_TRUE(WaitForPinnedActionVisible(mojom_action));

  auto* action_item = actions::ActionManager::Get().FindAction(
      action_id, BrowserActions::From(browser())->root_action_item());
  ASSERT_TRUE(action_item);

  const auto* color_provider =
      BrowserView::GetBrowserViewForBrowser(browser())->GetColorProvider();
  const auto expected_rgb = [color_provider](ui::ColorId color_id) {
    const SkColor color = color_provider->GetColor(color_id);
    EXPECT_EQ(SK_AlphaOPAQUE, SkColorGetA(color));
    return base::StringPrintf("rgb(%d, %d, %d)", SkColorGetR(color),
                              SkColorGetG(color), SkColorGetB(color));
  };
  constexpr char kGetIconFillJs[] =
      "const icon = btn?.querySelector('icon-from-table')"
      "    ?.shadowRoot?.querySelector('cr-icon'); "
      "return icon ? getComputedStyle(icon).fill : '(null)';";
  constexpr char kGetIconForcedColorAdjustJs[] =
      "const icon = btn?.querySelector('icon-from-table')"
      "    ?.shadowRoot?.querySelector('cr-icon'); "
      "return icon ? getComputedStyle(icon).forcedColorAdjust : '(null)';";
  constexpr char kGetInnerBtnOpacityJs[] =
      "return innerBtn ? getComputedStyle(innerBtn).opacity : '(null)';";

  // Disable the action.
  action_item->SetEnabled(false);

  // Verify button is disabled in WebUI and uses the inactive icon color
  // directly without dimming #button with disabled opacity.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return EvalJsOnPinnedAction(mojom_action, "return !!btn && btn.disabled;")
        .ExtractBool();
  }));
  EXPECT_EQ(expected_rgb(kColorToolbarButtonIconInactive),
            EvalJsOnPinnedAction(mojom_action, kGetIconFillJs));
  EXPECT_EQ("none",
            EvalJsOnPinnedAction(mojom_action, kGetIconForcedColorAdjustJs));
  EXPECT_EQ("1", EvalJsOnPinnedAction(mojom_action, kGetInnerBtnOpacityJs));

  // Re-enable.
  action_item->SetEnabled(true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !EvalJsOnPinnedAction(mojom_action, "return !!btn && btn.disabled;")
                .ExtractBool();
  }));
  EXPECT_EQ(expected_rgb(kColorToolbarButtonIcon),
            EvalJsOnPinnedAction(mojom_action, kGetIconFillJs));
  EXPECT_EQ("none",
            EvalJsOnPinnedAction(mojom_action, kGetIconForcedColorAdjustJs));
  EXPECT_EQ("1", EvalJsOnPinnedAction(mojom_action, kGetInnerBtnOpacityJs));
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest, PinUnpinnable) {
  actions::ActionId action_id = kActionPrint;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint;

  model_->UpdatePinnedState(action_id, true);
  ASSERT_TRUE(WaitForPinnedActionVisible(mojom_action));

  // Make unpinnable.
  SetPinnableProperty(action_id, false);
  ASSERT_TRUE(WaitForPinnedActionHidden(mojom_action));
  // Make sure it's still pinned.
  ASSERT_TRUE(model_->Contains(action_id));

  // Make pinnable.
  SetPinnableProperty(action_id, true);
  ASSERT_TRUE(WaitForPinnedActionVisible(mojom_action));
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest, ButtonVisibility) {
  actions::ActionId action_id = kActionShowTranslate;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kShowTranslate;

  model_->UpdatePinnedState(action_id, true);
  ASSERT_TRUE(WaitForPinnedActionVisible(mojom_action));

  auto* action_item = actions::ActionManager::Get().FindAction(
      action_id, BrowserActions::From(browser())->root_action_item());
  ASSERT_TRUE(action_item);

  // Hide the action item and verify it is no longer seen in the toolbar.
  action_item->SetVisible(false);
  ASSERT_TRUE(WaitForPinnedActionHidden(mojom_action));
  EXPECT_TRUE(model_->Contains(action_id));
  EXPECT_NO_FATAL_FAILURE(VerifyPinnedToolbarWidth());

  // Make the action item visible again and verify it reappears.
  action_item->SetVisible(true);
  ASSERT_TRUE(WaitForPinnedActionVisible(mojom_action));
  EXPECT_NO_FATAL_FAILURE(VerifyPinnedToolbarWidth());
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       ActivatedRendering) {
  actions::ActionId action_id = kActionPrint;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint;

  PinAction(action_id, mojom_action);

  auto verify_activated = [&](bool expected) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return EvalJsOnPinnedAction(
                 mojom_action,
                 base::StringPrintf(
                     "const indicator = "
                     "actionEl.shadowRoot.querySelector('.status-indicator'); "
                     "return btn.hasAttribute('is-activated') === %s && "
                     "!!indicator && indicator.checkVisibility() === %s;",
                     expected ? "true" : "false", expected ? "true" : "false"))
          .ExtractBool();
    }));
  };

  // Initially not activated.
  verify_activated(false);

  // Set activated.
  actions::ActionManager::Get()
      .FindAction(action_id,
                  BrowserActions::From(browser())->root_action_item())
      ->SetProperty(kActionItemUnderlineIndicatorKey, true);
  verify_activated(true);

  // Set not activated.
  actions::ActionManager::Get()
      .FindAction(action_id,
                  BrowserActions::From(browser())->root_action_item())
      ->SetProperty(kActionItemUnderlineIndicatorKey, false);
  verify_activated(false);
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       CircleHighlightEngagedIndicatorRendering) {
  actions::ActionId action_id = kActionPrint;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint;

  PinAction(action_id, mojom_action);

  auto verify_circle_highlight = [&](bool expected) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return EvalJsOnPinnedAction(
                 mojom_action,
                 base::StringPrintf(
                     "const indicator = "
                     "actionEl.shadowRoot.querySelector('.status-indicator'); "
                     "return !btn.hasAttribute('is-activated') && "
                     "btn.hasAttribute('has-circle-highlight') === %s && "
                     "!!indicator && !indicator.checkVisibility();",
                     expected ? "true" : "false"))
          .ExtractBool();
    }));
  };

  // Initially not highlighted.
  verify_circle_highlight(false);

  actions::ActionItem* const action_item =
      actions::ActionManager::Get().FindAction(
          action_id, BrowserActions::From(browser())->root_action_item());
  ASSERT_TRUE(action_item);

  const auto* color_provider =
      BrowserView::GetBrowserViewForBrowser(browser())->GetColorProvider();
  const SkColor highlight_color =
      color_provider->GetColor(kColorAvatarButtonHighlightDefault);
  ASSERT_EQ(SK_AlphaOPAQUE, SkColorGetA(highlight_color));
  const std::string expected_highlight_rgb = base::StringPrintf(
      "rgb(%d, %d, %d)", SkColorGetR(highlight_color),
      SkColorGetG(highlight_color), SkColorGetB(highlight_color));

  // Configure circle highlight engaged indicator style and activate the action.
  action_item->SetProperty(kActionItemEngagedIndicatorStyleKey,
                           ActionItemEngagedIndicatorStyle::kCircleHighlight);
  action_item->SetProperty(kActionItemUnderlineIndicatorKey, true);
  verify_circle_highlight(true);
  EXPECT_EQ(
      expected_highlight_rgb,
      EvalJsOnPinnedAction(
          mojom_action,
          "const bg = btn?.shadowRoot?.querySelector('#background'); "
          "return bg ? getComputedStyle(bg).backgroundColor : '(null)';"));

  // While the action is highlighted (e.g. side panel open), the circle
  // highlight background is suppressed.
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  webui_toolbar_view->GetPinnedToolbarActions()->UpdateActionState(action_id,
                                                                   true);
  verify_circle_highlight(false);

  webui_toolbar_view->GetPinnedToolbarActions()->UpdateActionState(action_id,
                                                                   false);
  verify_circle_highlight(true);

  // Deactivating the action removes the circle highlight.
  action_item->SetProperty(kActionItemUnderlineIndicatorKey, false);
  verify_circle_highlight(false);
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest, IconSizeDelta) {
  actions::ActionId action_id = kActionPrint;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint;

  PinAction(action_id, mojom_action);

  actions::ActionItem* const action_item =
      actions::ActionManager::Get().FindAction(
          action_id, BrowserActions::From(browser())->root_action_item());
  ASSERT_TRUE(action_item);

  // Returns the rendered width (in px) of the action's icon, or -1 if the
  // icon isn't rendered.
  auto get_icon_width = [&]() {
    return EvalJsOnPinnedAction(
               mojom_action,
               "const icon = btn?.querySelector('icon-from-table'); "
               "return icon ? icon.getBoundingClientRect().width : -1;")
        .ExtractDouble();
  };

  // Waits until the WebUI state reflects `expected_delta` and the icon is
  // rendered at `expected_width`.
  auto verify_icon_size = [&](int expected_delta, double expected_width) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return EvalJsOnPinnedAction(mojom_action,
                                  "return actionEl.state.iconSizeDelta;")
                     .ExtractInt() == expected_delta &&
             get_icon_width() == expected_width;
    }));
  };

  // The delta defaults to zero, and the icon is drawn at the default size.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return EvalJsOnPinnedAction(mojom_action,
                                "return actionEl.state.iconSizeDelta;")
                   .ExtractInt() == 0 &&
           get_icon_width() > 0;
  }));
  const double default_icon_width = get_icon_width();

  // Setting the property propagates to the WebUI state and shrinks the icon.
  constexpr int kIconSizeDelta = -2;
  action_item->SetProperty(chrome::kActionItemIconSizeDeltaKey, kIconSizeDelta);
  verify_icon_size(kIconSizeDelta, default_icon_width + kIconSizeDelta);

  // Clearing the property restores the default.
  action_item->SetProperty(chrome::kActionItemIconSizeDeltaKey, 0);
  verify_icon_size(0, default_icon_width);

  UnpinAction(action_id, mojom_action);
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       ProgressRingRendering) {
  actions::ActionId action_id = kActionShowDownloads;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kShowDownloads;

  PinAction(action_id, mojom_action);

  DownloadButton* download_button = GetWebUIToolbarWebView(browser())
                                        ->GetPinnedToolbarActions()
                                        ->GetDownloadButton();
  ASSERT_TRUE(download_button);

  // Describes the rendered ring as "<status>:<percent filled in>", or "none"
  // if no ring is rendered at all.
  auto verify_ring = [&](std::string_view expected) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return EvalJsOnPinnedAction(
                 mojom_action,
                 "const ring = "
                 "    actionEl.shadowRoot.querySelector('.progress-ring'); "
                 "if (!ring) { return 'none'; } "
                 "const fill = ring.querySelector('.fill'); "
                 "return ring.getAttribute('status') + ':' + "
                 "    (parseFloat(fill.style.strokeDasharray) || 0);")
                 .ExtractString() == expected;
    }));
  };

  // No ring is rendered while idle.
  verify_ring("none");

  download_button->UpdateProgressRing(
      ActionItemProgressRingStatus::kDownloading, 40);
  verify_ring("downloading:40");

  // The percentage doesn't apply to indeterminate rings.
  download_button->UpdateProgressRing(ActionItemProgressRingStatus::kScanning,
                                      40);
  verify_ring("scanning:0");

  download_button->UpdateProgressRing(ActionItemProgressRingStatus::kDormant,
                                      40);
  verify_ring("dormant:0");

  // Going back to idle removes the ring.
  download_button->UpdateProgressRing(ActionItemProgressRingStatus::kIdle, 0);
  verify_ring("none");

  // Unpinning the downloads button also resets the progress ring.
  download_button->UpdateProgressRing(
      ActionItemProgressRingStatus::kDownloading, 40);
  verify_ring("downloading:40");
  UnpinAction(action_id, mojom_action);
  PinAction(action_id, mojom_action);
  verify_ring("none");
  EXPECT_EQ(GetWebUIToolbarWebView(browser())
                ->GetPinnedToolbarActions()
                ->GetDownloadButton()
                ->GetProgressRingStatusForTesting(),
            ActionItemProgressRingStatus::kIdle);
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest, BadgeRendering) {
  actions::ActionId action_id = kActionShowDownloads;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kShowDownloads;

  PinAction(action_id, mojom_action);

  DownloadButton* download_button = GetWebUIToolbarWebView(browser())
                                        ->GetPinnedToolbarActions()
                                        ->GetDownloadButton();
  ASSERT_TRUE(download_button);

  auto verify_badge = [&](std::string_view expected) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return EvalJsOnPinnedAction(
                 mojom_action,
                 "const badge = "
                 "    actionEl.shadowRoot.querySelector('.badge'); "
                 "return badge ? badge.textContent.trim() : 'none';")
                 .ExtractString() == expected;
    }));
  };

  // No badge is rendered initially.
  verify_badge("none");

  // Inactive button with multiple downloads does not render a badge.
  download_button->UpdateBadge(/*is_active=*/false,
                               /*progress_download_count=*/2, SK_ColorBLACK,
                               SK_ColorWHITE);
  verify_badge("none");

  // Active button with a single download does not render a badge.
  download_button->UpdateBadge(/*is_active=*/true,
                               /*progress_download_count=*/1, SK_ColorBLACK,
                               SK_ColorWHITE);
  verify_badge("none");

  // Multiple concurrent downloads render the download count.
  download_button->UpdateBadge(/*is_active=*/true,
                               /*progress_download_count=*/2, SK_ColorBLACK,
                               SK_ColorWHITE);
  verify_badge("2");

  download_button->UpdateBadge(/*is_active=*/true,
                               /*progress_download_count=*/5, SK_ColorBLACK,
                               SK_ColorWHITE);
  verify_badge("5");

  // More than 9 downloads renders "9+".
  download_button->UpdateBadge(/*is_active=*/true,
                               /*progress_download_count=*/10, SK_ColorBLACK,
                               SK_ColorWHITE);
  verify_badge("9+");

  // Becoming inactive removes the badge.
  download_button->UpdateBadge(/*is_active=*/false,
                               /*progress_download_count=*/10, SK_ColorBLACK,
                               SK_ColorWHITE);
  verify_badge("none");

  // Re-activating with multiple downloads restores the badge.
  download_button->UpdateBadge(/*is_active=*/true,
                               /*progress_download_count=*/3, SK_ColorBLACK,
                               SK_ColorWHITE);
  verify_badge("3");

  // Dropping back to 1 download removes the badge.
  download_button->UpdateBadge(/*is_active=*/true,
                               /*progress_download_count=*/1, SK_ColorBLACK,
                               SK_ColorWHITE);
  verify_badge("none");

  // Unpinning the downloads button also resets the badge.
  download_button->UpdateBadge(/*is_active=*/true,
                               /*progress_download_count=*/2, SK_ColorBLACK,
                               SK_ColorWHITE);
  verify_badge("2");
  UnpinAction(action_id, mojom_action);
  PinAction(action_id, mojom_action);
  verify_badge("none");
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest, StateAccessors) {
  PinnedToolbarActions* view =
      GetWebUIToolbarWebView(browser())->GetPinnedToolbarActions();

  // Pin then pop out.
  EXPECT_FALSE(view->IsActionPinned(kActionPrint));
  EXPECT_FALSE(view->IsActionPoppedOut(kActionPrint));
  model_->UpdatePinnedState(kActionPrint, true);
  EXPECT_TRUE(view->IsActionPinned(kActionPrint));
  EXPECT_FALSE(view->IsActionPoppedOut(kActionPrint));
  view->ShowActionEphemerallyInToolbar(kActionPrint, true);
  EXPECT_TRUE(view->IsActionPinned(kActionPrint));
  EXPECT_FALSE(view->IsActionPoppedOut(kActionPrint));
  model_->UpdatePinnedState(kActionPrint, false);
  EXPECT_FALSE(view->IsActionPinned(kActionPrint));
  EXPECT_TRUE(view->IsActionPoppedOut(kActionPrint));
  view->ShowActionEphemerallyInToolbar(kActionPrint, false);
  EXPECT_FALSE(view->IsActionPinned(kActionPrint));
  EXPECT_FALSE(view->IsActionPoppedOut(kActionPrint));

  // Pop out then pin.
  view->ShowActionEphemerallyInToolbar(kActionPrint, true);
  EXPECT_FALSE(view->IsActionPinned(kActionPrint));
  EXPECT_TRUE(view->IsActionPoppedOut(kActionPrint));
  model_->UpdatePinnedState(kActionPrint, true);
  EXPECT_TRUE(view->IsActionPinned(kActionPrint));
  EXPECT_FALSE(view->IsActionPoppedOut(kActionPrint));
  view->ShowActionEphemerallyInToolbar(kActionPrint, false);
  EXPECT_TRUE(view->IsActionPinned(kActionPrint));
  EXPECT_FALSE(view->IsActionPoppedOut(kActionPrint));
  model_->UpdatePinnedState(kActionPrint, false);
  EXPECT_FALSE(view->IsActionPinned(kActionPrint));
  EXPECT_FALSE(view->IsActionPoppedOut(kActionPrint));
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       TextAndAriaLabelAttributes) {
  content::ScopedAccessibilityModeOverride mode_override(ui::kAXModeComplete);
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_contents = web_view->GetWebContents();

  actions::ActionId action_id = kActionPrint;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint;

  auto* action_item = actions::ActionManager::Get().FindAction(
      action_id, BrowserActions::From(browser())->root_action_item());
  ASSERT_TRUE(action_item);

  // Pin it so it renders.
  model_->UpdatePinnedState(action_id, true);
  ASSERT_TRUE(WaitForPinnedActionVisible(mojom_action));

  // Like native PinnedActionToolbarButton, a pinned action's accessible name
  // has the pinned state appended for screen readers.
  auto pinned_name = [](const std::u16string& name) {
    return base::UTF16ToUTF8(l10n_util::GetStringFUTF16(
        IDS_PINNED_ACTION_BUTTON_ACCESSIBLE_TITLE, name));
  };

  // Test the default appropriate values are set for the tooltip and ax text.
  std::string default_name =
      pinned_name(std::u16string(action_item->GetAccessibleName().empty()
                                     ? action_item->GetTooltipText()
                                     : action_item->GetAccessibleName()));
  // Like native PinnedActionToolbarButton, the accessible description is
  // explicitly empty; the tooltip is exposed separately.
  const std::string_view kEmptyDescription = "";

  // Locate the print button once by its default name and remember its AX node
  // id. Later lookups use the id rather than the name, since an empty name
  // would match unrelated nodes and would not prove the update has landed.
  std::optional<ui::AXNodeData> print_node;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    print_node = FindAccessibilityNodeData(
        web_contents, [&](const ui::AXNodeData& data) {
          return data.role == ax::mojom::Role::kToggleButton &&
                 data.GetStringAttribute(ax::mojom::StringAttribute::kName) ==
                     default_name;
        });
    return print_node.has_value();
  })) << "No toggle button named \""
      << default_name << "\" found.";
  const ui::AXNodeID print_node_id = print_node->id;

  ASSERT_TRUE(WaitForButtonAccessibleState(web_contents, print_node_id,
                                           default_name, kEmptyDescription,
                                           ax::mojom::CheckedState::kFalse));

  // Verify checked state updates when highlighted.
  webui_toolbar_view->GetPinnedToolbarActions()->UpdateActionState(action_id,
                                                                   true);
  ASSERT_TRUE(WaitForButtonAccessibleState(web_contents, print_node_id,
                                           default_name, kEmptyDescription,
                                           ax::mojom::CheckedState::kTrue));

  webui_toolbar_view->GetPinnedToolbarActions()->UpdateActionState(action_id,
                                                                   false);
  ASSERT_TRUE(WaitForButtonAccessibleState(web_contents, print_node_id,
                                           default_name, kEmptyDescription,
                                           ax::mojom::CheckedState::kFalse));

  // Test all values are provided.
  action_item->SetTooltipText(u"tooltip");
  action_item->SetAccessibleName(u"accessible_name");
  ASSERT_TRUE(WaitForButtonAccessibleState(web_contents, print_node_id,
                                           pinned_name(u"accessible_name"),
                                           kEmptyDescription));

  // Test accessible_name is empty (Fallback to Tooltip).
  action_item->SetAccessibleName(u"");
  ASSERT_TRUE(WaitForButtonAccessibleState(
      web_contents, print_node_id, pinned_name(u"tooltip"), kEmptyDescription));

  // Test tooltip and accessible_name are empty. No pinned suffix is added to an
  // empty name.
  action_item->SetTooltipText(u"");
  ASSERT_TRUE(WaitForButtonAccessibleState(web_contents, print_node_id, "",
                                           kEmptyDescription));

  // A popped-out (unpinned) action uses the plain name, and the name updates
  // when the pinned state changes.
  action_item->SetAccessibleName(u"accessible_name");
  ASSERT_TRUE(WaitForButtonAccessibleState(web_contents, print_node_id,
                                           pinned_name(u"accessible_name"),
                                           kEmptyDescription));
  webui_toolbar_view->GetPinnedToolbarActions()->ShowActionEphemerallyInToolbar(
      action_id, /*show=*/true);
  model_->UpdatePinnedState(action_id, false);
  std::optional<ui::AXNodeData> popped_out_node;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    popped_out_node = FindAccessibilityNodeData(
        web_contents, [&](const ui::AXNodeData& data) {
          return data.role == ax::mojom::Role::kToggleButton &&
                 data.GetStringAttribute(ax::mojom::StringAttribute::kName) ==
                     "accessible_name";
        });
    return popped_out_node.has_value();
  })) << "No popped-out toggle button named \"accessible_name\" found.";
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest, ToolbarDivider) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_contents = web_view->GetWebContents();

  // Clear any default pinned actions.
  std::vector<actions::ActionId> pinned_ids = model_->PinnedActionIds();
  for (actions::ActionId id : pinned_ids) {
    model_->UpdatePinnedState(id, false);
  }

  auto is_divider_visible = [&]() {
    return content::EvalJs(
               web_contents,
               base::StrCat({GetButtonAppJS("#pinnedToolbarActions"),
                             "?.shadowRoot?.querySelector('toolbar-"
                             "divider') !== null"}))
        .ExtractBool();
  };

  // Helper to check if divider is at expected position.
  // returns index of divider or -1 if not found.
  auto find_divider_index = [&]() {
    return content::EvalJs(web_contents,
                           base::StringPrintf(
                               R"(
      (() => {
        const children = Array.from(%s?.shadowRoot?.children || [])
                            .filter(el => ['pinned-toolbar-action',
                                           'toolbar-divider'].includes(
                                              el.tagName.toLowerCase()));
        return children.findIndex(
            el => el.tagName.toLowerCase() === 'toolbar-divider');
      })();
    )",
                               GetButtonAppJS("#pinnedToolbarActions").c_str()))
        .ExtractInt();
  };

  auto find_action_index =
      [&](toolbar_ui_api::mojom::PinnedToolbarAction action) {
        return content::EvalJs(
                   web_contents,
                   base::StringPrintf(
                       R"(
      (() => {
        const shadowRoot = %s?.shadowRoot;
        if (!shadowRoot) return -1;
        const children = Array.from(shadowRoot.children)
                            .filter(el => ['pinned-toolbar-action',
                                           'toolbar-divider'].includes(
                                              el.tagName.toLowerCase()));
        return children.findIndex(el => el.state && el.state.action === %d);
      })();
    )",
                       GetButtonAppJS("#pinnedToolbarActions").c_str(),
                       static_cast<int>(action)))
            .ExtractInt();
      };

  // 1) Initially no actions, no divider.
  ASSERT_TRUE(base::test::RunUntil([&]() { return !is_divider_visible(); }));

  // 2) Pin one action, divider should appear after it.
  actions::ActionId action1 = kActionPrint;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action1 =
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint;

  model_->UpdatePinnedState(action1, true);
  ASSERT_TRUE(base::test::RunUntil([&]() { return is_divider_visible(); }));

  int action1_index = find_action_index(mojom_action1);
  int divider_index = find_divider_index();
  EXPECT_EQ(divider_index, action1_index + 1);

  // 3) Pop out another action, divider should be between them.
  actions::ActionId action2 = kActionShowTranslate;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action2 =
      toolbar_ui_api::mojom::PinnedToolbarAction::kShowTranslate;

  webui_toolbar_view->GetPinnedToolbarActions()->ShowActionEphemerallyInToolbar(
      action2, true);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return find_action_index(mojom_action2) != -1; }));

  action1_index = find_action_index(mojom_action1);
  divider_index = find_divider_index();
  int action2_index = find_action_index(mojom_action2);

  EXPECT_LT(action1_index, divider_index);
  EXPECT_LT(divider_index, action2_index);
  EXPECT_EQ(divider_index, action1_index + 1);
  EXPECT_EQ(action2_index, divider_index + 1);

  // 4) Unpin action1 and hide action2 ephemerally, divider should disappear.
  model_->UpdatePinnedState(action1, false);
  webui_toolbar_view->GetPinnedToolbarActions()->ShowActionEphemerallyInToolbar(
      action2, false);
  ASSERT_TRUE(base::test::RunUntil([&]() { return !is_divider_visible(); }));
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       A11yAnnouncements) {
  AXAnnouncementObserver announcement_observer(views::AXUpdateNotifier::Get());

  actions::ActionId action_id = kActionSendSharedTabGroupFeedback;

  // Initial State: Unpinned.
  ASSERT_FALSE(model_->Contains(action_id));

  auto invoke_pin_unpin = [&](actions::ActionId pin_unpin_action) {
    actions::ActionManager::Get()
        .FindAction(pin_unpin_action,
                    BrowserActions::From(browser())->root_action_item())
        ->InvokeAction(actions::ActionInvocationContext::Builder()
                           .SetProperty(kActionIdKey, action_id)
                           .Build());
  };

  // Pin via Action Invocation.
  invoke_pin_unpin(kActionPinActionToToolbar);

  // Expect an announcement that the action was pinned.
  EXPECT_TRUE(announcement_observer.verify_last_announcement(
      IDS_TOOLBAR_BUTTON_PINNED));
  ASSERT_TRUE(model_->Contains(action_id));

  // Unpin via Action Invocation.
  invoke_pin_unpin(kActionUnpinActionFromToolbar);

  // Expect an announcement that the action was unpinned.
  EXPECT_TRUE(announcement_observer.verify_last_announcement(
      IDS_TOOLBAR_BUTTON_UNPINNED));
  ASSERT_FALSE(model_->Contains(action_id));
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       AboutThisSiteIcon) {
  // Pin "About This Site" action.
  PinAction(
      kActionSidePanelShowAboutThisSite,
      toolbar_ui_api::mojom::PinnedToolbarAction::kSidePanelShowAboutThisSite);

  // Define the expected icon name.
  std::string expected_icon;
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  expected_icon = "internal-icons:page_insights";
#else
  expected_icon = features::IsRoundedIconsEnabled()
                      ? "webui-toolbar:info"
                      : "webui-toolbar:info_chrome_refresh_old";
#endif

  // Verify the icon in WebUI.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJsOnPinnedAction(toolbar_ui_api::mojom::PinnedToolbarAction::
                                    kSidePanelShowAboutThisSite,
                                "return iconName || '';")
               .ExtractString() == expected_icon;
  }));
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       LensOverlayResultsIcon) {
  // Pin "Lens Overlay Results" action.
  PinAction(kActionSidePanelShowLensOverlayResults,
            toolbar_ui_api::mojom::PinnedToolbarAction::
                kSidePanelShowLensOverlayResults);

  // Define the expected icon name.
  std::string expected_icon;
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  expected_icon = "internal-icons:google_lens_monochrome_logo";
#else
  expected_icon = features::IsRoundedIconsEnabled()
                      ? "webui-toolbar:search"
                      : "webui-toolbar:search_chrome_refresh_old_icon";
#endif

  // Verify the icon in WebUI.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJsOnPinnedAction(toolbar_ui_api::mojom::PinnedToolbarAction::
                                    kSidePanelShowLensOverlayResults,
                                "return iconName || '';")
               .ExtractString() == expected_icon;
  }));
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       PostOrQueueActionAfterAnimation_SingleButton) {
  auto* pinned_actions = GetPinnedToolbarActions();
  actions::ActionId action_id = kActionSidePanelShowBookmarks;

  ASSERT_FALSE(pinned_actions->IsActionPinned(action_id));

  bool callback_called = false;
  base::RunLoop run_loop;

  model_->UpdatePinnedState(action_id, true);

  // The WebUI hasn't rendered the button yet, so its element can't be found.
  // Verify GetBubbleAnchor() falls back to the location bar.
  ASSERT_TRUE(pinned_actions->IsActionPinnedOrPoppedOut(action_id));
  ASSERT_FALSE(BrowserElements::From(browser())->GetElement(
      webui_toolbar::ActionIdToElementIdentifier(action_id)));
  pinned_actions->allow_missing_anchor_for_testing_ = true;
  EXPECT_EQ(pinned_actions->GetBubbleAnchor(action_id).GetIfView(),
            GetLocationBarView());
  pinned_actions->allow_missing_anchor_for_testing_ = false;

  pinned_actions->PostOrQueueActionAfterAnimation(
      base::BindLambdaForTesting([&]() {
        callback_called = true;
        views::BubbleAnchor anchor = pinned_actions->GetBubbleAnchor(action_id);
        EXPECT_FALSE(anchor.IsNull());
        run_loop.Quit();
      }));

  EXPECT_FALSE(callback_called);
  run_loop.Run();
  EXPECT_TRUE(callback_called);

  // Cleanup.
  model_->UpdatePinnedState(action_id, false);
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       PostOrQueueActionAfterAnimation_MultipleButtons) {
  auto* pinned_actions = GetPinnedToolbarActions();
  actions::ActionId action_id_1 = kActionSidePanelShowBookmarks;
  actions::ActionId action_id_2 = kActionSidePanelShowReadingList;

  ASSERT_FALSE(pinned_actions->IsActionPinned(action_id_1));
  ASSERT_FALSE(pinned_actions->IsActionPinned(action_id_2));

  bool callback_called = false;
  base::RunLoop run_loop;

  model_->UpdatePinnedState(action_id_1, true);
  model_->UpdatePinnedState(action_id_2, true);

  pinned_actions->PostOrQueueActionAfterAnimation(
      base::BindLambdaForTesting([&]() {
        callback_called = true;
        EXPECT_FALSE(pinned_actions->GetBubbleAnchor(action_id_1).IsNull());
        EXPECT_FALSE(pinned_actions->GetBubbleAnchor(action_id_2).IsNull());
        run_loop.Quit();
      }));

  EXPECT_FALSE(callback_called);
  run_loop.Run();
  EXPECT_TRUE(callback_called);

  // Cleanup.
  model_->UpdatePinnedState(action_id_1, false);
  model_->UpdatePinnedState(action_id_2, false);
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       PostOrQueueActionAfterAnimation_ImmediateEmpty) {
  auto* pinned_actions = GetPinnedToolbarActions();

  // Ensure nothing is pinned.
  for (const auto& [action_id, mojom_action] : kActionMappings) {
    if (pinned_actions->IsActionPinned(action_id)) {
      model_->UpdatePinnedState(action_id, false);
    }
  }

  bool callback_called = false;
  pinned_actions->PostOrQueueActionAfterAnimation(
      base::BindLambdaForTesting([&]() { callback_called = true; }));

  EXPECT_TRUE(callback_called);
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       PostOrQueueActionAfterAnimation_ImmediateWithPinned) {
  auto* pinned_actions = GetPinnedToolbarActions();
  actions::ActionId action_id = kActionSidePanelShowBookmarks;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kSidePanelShowBookmarks;

  PinAction(action_id, mojom_action);

  bool callback_called = false;
  pinned_actions->PostOrQueueActionAfterAnimation(
      base::BindLambdaForTesting([&]() { callback_called = true; }));

  EXPECT_TRUE(callback_called);

  UnpinAction(action_id, mojom_action);
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       MovePinnedAction_UpdatesModelAndOrder) {
  auto* pinned_actions = GetPinnedToolbarActions();

  // Ensure nothing is pinned before testing.
  while (!pinned_actions->PinnedActionIds().empty()) {
    model_->UpdatePinnedState(pinned_actions->PinnedActionIds().front(), false);
  }

  actions::ActionId action1 = kActionClearBrowsingData;
  actions::ActionId action2 = kActionPrint;

  model_->UpdatePinnedState(action1, true);
  model_->UpdatePinnedState(action2, true);

  const auto& ids_before = pinned_actions->PinnedActionIds();
  ASSERT_GE(ids_before.size(), 2u);

  pinned_actions->MovePinnedAction(action2, 0);

  const auto& ids_after = pinned_actions->PinnedActionIds();
  EXPECT_EQ(ids_after[0], action2);

  // Cleanup.
  model_->UpdatePinnedState(action1, false);
  model_->UpdatePinnedState(action2, false);
}

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       MovePinnedActionBy_RespectsBounds) {
  auto* pinned_actions = GetPinnedToolbarActions();

  // Ensure nothing is pinned before testing.
  while (!pinned_actions->PinnedActionIds().empty()) {
    model_->UpdatePinnedState(pinned_actions->PinnedActionIds().front(), false);
  }

  actions::ActionId action1 = kActionClearBrowsingData;
  actions::ActionId action2 = kActionPrint;

  model_->UpdatePinnedState(action1, true);
  model_->UpdatePinnedState(action2, true);

  pinned_actions->MovePinnedAction(action2, 0);
  EXPECT_EQ(pinned_actions->PinnedActionIds()[0], action2);

  pinned_actions->MovePinnedActionBy(action2, -1);
  EXPECT_EQ(pinned_actions->PinnedActionIds()[0], action2);

  pinned_actions->MovePinnedActionBy(action2, 1);
  EXPECT_NE(pinned_actions->PinnedActionIds()[0], action2);
  EXPECT_EQ(pinned_actions->PinnedActionIds()[1], action2);

  // Cleanup.
  model_->UpdatePinnedState(action1, false);
  model_->UpdatePinnedState(action2, false);
}

// A popped-out (active but unpinned) action can't be reordered. A reorder
// request for one, e.g. from a stale renderer, must be ignored rather than
// crash.
IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       MovePinnedActionBy_IgnoresPoppedOutAction) {
  auto* pinned_actions = GetPinnedToolbarActions();

  // Ensure nothing is pinned before testing.
  while (!pinned_actions->PinnedActionIds().empty()) {
    model_->UpdatePinnedState(pinned_actions->PinnedActionIds().front(),
                              /*should_pin=*/false);
  }

  actions::ActionId pinned1 = kActionClearBrowsingData;
  actions::ActionId pinned2 = kActionPrint;
  actions::ActionId popped_out = kActionTaskManager;

  model_->UpdatePinnedState(pinned1, /*should_pin=*/true);
  model_->UpdatePinnedState(pinned2, /*should_pin=*/true);
  pinned_actions->UpdateActionState(popped_out, /*is_active=*/true);
  ASSERT_TRUE(pinned_actions->IsActionPoppedOut(popped_out));

  const std::vector<actions::ActionId> expected_pinned = {pinned1, pinned2};
  ASSERT_EQ(pinned_actions->PinnedActionIds(), expected_pinned);

  pinned_actions->MovePinnedActionBy(popped_out, -1);

  EXPECT_EQ(pinned_actions->PinnedActionIds(), expected_pinned);
  EXPECT_TRUE(pinned_actions->IsActionPoppedOut(popped_out));

  pinned_actions->MovePinnedActionBy(popped_out, 1);

  EXPECT_EQ(pinned_actions->PinnedActionIds(), expected_pinned);
  EXPECT_TRUE(pinned_actions->IsActionPoppedOut(popped_out));

  // Cleanup.
  pinned_actions->UpdateActionState(popped_out, /*is_active=*/false);
  model_->UpdatePinnedState(pinned1, /*should_pin=*/false);
  model_->UpdatePinnedState(pinned2, /*should_pin=*/false);
}

// Pinned actions are reorderable in regular windows, while popped-out actions
// and the divider aren't.
IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsBrowserTest,
                       ReorderableStateInRegularWindow) {
  auto* pinned_actions = GetPinnedToolbarActions();

  // Ensure nothing is pinned before testing.
  while (!pinned_actions->PinnedActionIds().empty()) {
    model_->UpdatePinnedState(pinned_actions->PinnedActionIds().front(),
                              /*should_pin=*/false);
  }

  model_->UpdatePinnedState(kActionPrint, /*should_pin=*/true);
  pinned_actions->UpdateActionState(kActionTaskManager, /*is_active=*/true);
  ASSERT_TRUE(pinned_actions->IsActionPoppedOut(kActionTaskManager));

  bool found_print = false;
  bool found_task_manager = false;
  const WebUIToolbarControlDelegate* delegate =
      GetWebUIToolbarWebView(browser());
  for (const auto& state : delegate->GetState().pinned_toolbar_actions_state) {
    switch (state->action) {
      case toolbar_ui_api::mojom::PinnedToolbarAction::kPrint:
        found_print = true;
        EXPECT_TRUE(state->reorderable);
        break;
      case toolbar_ui_api::mojom::PinnedToolbarAction::kTaskManager:
        found_task_manager = true;
        EXPECT_FALSE(state->reorderable);
        break;
      case toolbar_ui_api::mojom::PinnedToolbarAction::kDivider:
        EXPECT_FALSE(state->reorderable);
        break;
      default:
        break;
    }
  }
  EXPECT_TRUE(found_print);
  EXPECT_TRUE(found_task_manager);

  // Cleanup.
  pinned_actions->UpdateActionState(kActionTaskManager, /*is_active=*/false);
  model_->UpdatePinnedState(kActionPrint, /*should_pin=*/false);
}

// Incognito windows share the original profile's pinned actions model. Like the
// Views toolbar, they must not reorder its pinned actions, by drag and drop or
// with the keyboard.
class WebUIPinnedToolbarActionsIncognitoBrowserTest
    : public WebUIPinnedToolbarActionsBrowserTest {
 public:
  WebUIPinnedToolbarActionsIncognitoBrowserTest() {
    // CommentsSidePanelCoordinator, which the base fixture enables, doesn't
    // support Incognito browsers, as it requires a TabGroupSyncService.
    feature_list_.InitAndDisableFeature(
        collaboration::features::kCollaborationComments);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsIncognitoBrowserTest,
                       DoesNotReorderPinnedActionsFromIncognito) {
  auto* pinned_actions = GetPinnedToolbarActions();

  // Ensure nothing is pinned before testing.
  while (!pinned_actions->PinnedActionIds().empty()) {
    model_->UpdatePinnedState(pinned_actions->PinnedActionIds().front(),
                              /*should_pin=*/false);
  }

  actions::ActionId action1 = kActionTaskManager;
  actions::ActionId action2 = kActionPrint;
  model_->UpdatePinnedState(action1, /*should_pin=*/true);
  model_->UpdatePinnedState(action2, /*should_pin=*/true);
  const std::vector<actions::ActionId> expected_pinned = {action1, action2};
  ASSERT_EQ(model_->PinnedActionIds(), expected_pinned);

  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(incognito_browser);
  ASSERT_EQ(model_.get(),
            PinnedToolbarActionsModel::Get(incognito_browser->GetProfile()));
  WebUIToolbarWebView* incognito_toolbar =
      GetWebUIToolbarWebView(incognito_browser);
  ASSERT_TRUE(incognito_toolbar);

  // Both actions are displayed, but the renderer is told that none of them is
  // reorderable.
  const WebUIToolbarControlDelegate* incognito_delegate = incognito_toolbar;
  const auto& states =
      incognito_delegate->GetState().pinned_toolbar_actions_state;
  ASSERT_EQ(3u, states.size());
  EXPECT_EQ(toolbar_ui_api::mojom::PinnedToolbarAction::kTaskManager,
            states[0]->action);
  EXPECT_EQ(toolbar_ui_api::mojom::PinnedToolbarAction::kPrint,
            states[1]->action);
  EXPECT_EQ(toolbar_ui_api::mojom::PinnedToolbarAction::kDivider,
            states[2]->action);
  for (const auto& state : states) {
    EXPECT_FALSE(state->reorderable) << state->action;
  }

  // Reorder requests from the renderer are ignored.
  incognito_toolbar->MovePinnedToolbarAction(
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint, 0);
  EXPECT_EQ(model_->PinnedActionIds(), expected_pinned);

  incognito_toolbar->MovePinnedToolbarActionBy(
      toolbar_ui_api::mojom::PinnedToolbarAction::kTaskManager, 1);
  EXPECT_EQ(model_->PinnedActionIds(), expected_pinned);

  incognito_toolbar->MovePinnedToolbarActionBy(
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint, -1);
  EXPECT_EQ(model_->PinnedActionIds(), expected_pinned);

  // The same requests from the regular window still reorder the actions.
  GetWebUIToolbarWebView(browser())->MovePinnedToolbarActionBy(
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint, -1);
  const std::vector<actions::ActionId> expected_reordered = {action2, action1};
  EXPECT_EQ(model_->PinnedActionIds(), expected_reordered);

  // Cleanup.
  model_->UpdatePinnedState(action1, /*should_pin=*/false);
  model_->UpdatePinnedState(action2, /*should_pin=*/false);
}

class WebUIPinnedToolbarActionsAiOverlayBrowserTest
    : public WebUIPinnedToolbarActionsBrowserTest {
 public:
  WebUIPinnedToolbarActionsAiOverlayBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kAiOverlayDialog);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsAiOverlayBrowserTest,
                       AutoPinnedOnStartup) {
  EXPECT_TRUE(model_->Contains(kActionShowAiOverlayDialog));
  UnpinAction(kActionShowAiOverlayDialog,
              toolbar_ui_api::mojom::PinnedToolbarAction::kShowAiOverlayDialog);
  PinAction(kActionShowAiOverlayDialog,
            toolbar_ui_api::mojom::PinnedToolbarAction::kShowAiOverlayDialog);
}

// Showing the overlay swaps the action's icon to a pause icon, and closing it
// swaps it back to the mic icon. Both must be reflected in the pinned button.
IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsAiOverlayBrowserTest,
                       ShowAndCloseOverlay) {
  constexpr auto kMojomAction =
      toolbar_ui_api::mojom::PinnedToolbarAction::kShowAiOverlayDialog;
  auto* controller = ttc::AiOverlayDialogController::From(browser());
  ASSERT_TRUE(controller);
  ASSERT_TRUE(WaitForPinnedActionVisible(kMojomAction));

  controller->ShowOverlay();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJsOnPinnedAction(kMojomAction, "return iconName || '(null)'") ==
           "webui-toolbar:pause_filled";
  }));

  controller->CloseOverlay();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJsOnPinnedAction(kMojomAction, "return iconName || '(null)'") ==
           "webui-toolbar:mic_filled";
  }));
}

// Showing the overlay pops out the action even when it isn't pinned, and
// closing the overlay hides it again.
IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsAiOverlayBrowserTest,
                       ShowOverlayWhileUnpinned) {
  constexpr auto kMojomAction =
      toolbar_ui_api::mojom::PinnedToolbarAction::kShowAiOverlayDialog;
  auto* controller = ttc::AiOverlayDialogController::From(browser());
  ASSERT_TRUE(controller);
  UnpinAction(kActionShowAiOverlayDialog, kMojomAction);

  controller->ShowOverlay();
  EXPECT_TRUE(WaitForPinnedActionVisible(kMojomAction));

  controller->CloseOverlay();
  EXPECT_TRUE(WaitForPinnedActionHidden(kMojomAction));
}

// While the overlay reports audio energy, the action's icon is a generated
// (non-vector) image. The pinned button must accept it.
IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsAiOverlayBrowserTest,
                       GeneratedImageIcon) {
  constexpr auto kMojomAction =
      toolbar_ui_api::mojom::PinnedToolbarAction::kShowAiOverlayDialog;
  actions::ActionItem* action_item = actions::ActionManager::Get().FindAction(
      kActionShowAiOverlayDialog,
      BrowserActions::From(browser())->root_action_item());
  ASSERT_TRUE(action_item);
  ASSERT_TRUE(WaitForPinnedActionVisible(kMojomAction));

  action_item->SetImage(ui::ImageModel::FromImageGenerator(
      base::BindRepeating([](const ui::ColorProvider* color_provider) {
        return gfx::CreateVectorIcon(vector_icons::kMicFilledIcon, 16,
                                     SK_ColorBLACK);
      }),
      gfx::Size(16, 16)));

  // Non-vector images are rasterized into a data URL rather than mapped to a
  // named icon.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJsOnPinnedAction(kMojomAction, "return iconName || '(null)'") ==
           "(null)";
  }));
  EXPECT_TRUE(IsPinnedActionVisible(kMojomAction));
}

class WebUIPinnedToolbarActionsTtcBrowserTest
    : public WebUIPinnedToolbarActionsBrowserTest {
 public:
  WebUIPinnedToolbarActionsTtcBrowserTest() {
    feature_list_.InitAndEnableFeature(ttc::kTtc);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsTtcBrowserTest,
                       AutoPinnedOnStartup) {
  EXPECT_TRUE(model_->Contains(kActionTtcToolbar));

  std::string expected_icon;
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  expected_icon = "internal-icons:audio_spark";
#else
  expected_icon = features::IsRoundedIconsEnabled()
                      ? "webui-toolbar:mic_filled"
                      : "webui-toolbar-shared:mic";
#endif

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJsOnPinnedAction(
               toolbar_ui_api::mojom::PinnedToolbarAction::kTtcToolbar,
               "return iconName || '';")
               .ExtractString() == expected_icon;
  }));

  UnpinAction(kActionTtcToolbar,
              toolbar_ui_api::mojom::PinnedToolbarAction::kTtcToolbar);
  PinAction(kActionTtcToolbar,
            toolbar_ui_api::mojom::PinnedToolbarAction::kTtcToolbar);
}

class WebUIPinnedToolbarActionsSmartSelectionBrowserTest
    : public WebUIPinnedToolbarActionsBrowserTest {
 public:
  WebUIPinnedToolbarActionsSmartSelectionBrowserTest() {
    feature_list_.InitWithFeatures({features::kGlicSmartSelectionToolbarButton,
                                    features::kGlicSelectionOverlayPromptBox},
                                   {});
  }

  void SetUpOnMainThread() override {
    WebUIPinnedToolbarActionsBrowserTest::SetUpOnMainThread();
    if (actions::ActionItem* action_item =
            actions::ActionManager::Get().FindAction(
                kActionGlicSmartSelectionToolbar,
                BrowserActions::From(browser())->root_action_item())) {
      action_item->SetVisible(true);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsSmartSelectionBrowserTest,
                       AutoPinnedOnStartup) {
  EXPECT_TRUE(model_->Contains(kActionGlicSmartSelectionToolbar));

  EXPECT_TRUE(base::test::RunUntil([this]() {
    return EvalJsOnPinnedAction(toolbar_ui_api::mojom::PinnedToolbarAction::
                                    kGlicSmartSelectionToolbar,
                                "return iconName || '';")
               .ExtractString() == "webui-toolbar:crop_auto";
  }));

  UnpinAction(
      kActionGlicSmartSelectionToolbar,
      toolbar_ui_api::mojom::PinnedToolbarAction::kGlicSmartSelectionToolbar);
  PinAction(
      kActionGlicSmartSelectionToolbar,
      toolbar_ui_api::mojom::PinnedToolbarAction::kGlicSmartSelectionToolbar);
}

class WebUIPinnedToolbarActionsContextualTasksEphemeralBrowserTest
    : public WebUIPinnedToolbarActionsBrowserTest {
 public:
  WebUIPinnedToolbarActionsContextualTasksEphemeralBrowserTest() {
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasksPinningV2,
         contextual_tasks::kContextualTasksEphemeralPinButtonRefactor},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Matches the Views toolbar: presses on the unpinned (ephemeral) Contextual
// Tasks button are not pinned toolbar button activations.
IN_PROC_BROWSER_TEST_F(
    WebUIPinnedToolbarActionsContextualTasksEphemeralBrowserTest,
    UnpinnedButtonSkipsActivationUserActions) {
  constexpr actions::ActionId kContextualTasksId =
      kActionSidePanelShowContextualTasks;
  constexpr auto kContextualTasksMojomAction =
      toolbar_ui_api::mojom::PinnedToolbarAction::kSidePanelShowContextualTasks;
  ASSERT_TRUE(
      contextual_tasks::IsContextualTasksEphemeralPinButtonRefactorEnabled());

  base::UserActionTester user_action_tester;
  WebUIPinnedToolbarActions* pinned_actions = GetPinnedToolbarActions();
  actions::ActionItem* contextual_tasks_action =
      actions::ActionManager::Get().FindAction(
          kContextualTasksId,
          BrowserActions::From(browser())->root_action_item());
  ASSERT_TRUE(contextual_tasks_action);

  // Click the unpinned, popped-out Contextual Tasks button.
  model_->UpdatePinnedState(kContextualTasksId, false);
  pinned_actions->ShowActionEphemerallyInToolbar(kContextualTasksId, true);
  ASSERT_TRUE(WaitForPinnedActionVisible(kContextualTasksMojomAction));
  ASSERT_FALSE(pinned_actions->IsActionPinned(kContextualTasksId));
  const int initial_invoke_count = contextual_tasks_action->GetInvokeCount();
  ASSERT_TRUE(ClickPinnedAction(kContextualTasksMojomAction));

  // Wait until the action runs, so that the click has been fully handled.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return contextual_tasks_action->GetInvokeCount() ==
           initial_invoke_count + 1;
  }));
  EXPECT_EQ(0, user_action_tester.GetActionCount(kPinnedActivationAction));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   GetPinnedActivationActionName(kContextualTasksId)));
}

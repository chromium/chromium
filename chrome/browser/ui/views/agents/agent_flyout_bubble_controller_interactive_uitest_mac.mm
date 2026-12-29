// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/files/file_path.h"
#include "base/mac/scoped_sending_event.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/agents/agent_flyout_bubble_controller.h"
#include "chrome/browser/ui/views/extensions/extension_popup.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "extensions/common/extension.h"
#include "extensions/test/test_extension_dir.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace agents {
namespace {

// Tests the agent popup flyout while AppKit is dispatching an event, when the
// popup closes asynchronously.
class AgentFlyoutBubbleControllerMacInteractiveTest
    : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  }

  views::View* anchor() {
    return BrowserView::GetBrowserViewForBrowser(browser())->GetViewByID(
        VIEW_ID_TOOLBAR);
  }

  // Loads an agent extension with an action popup, picks the agent flyout
  // content, and shows the flyout for a hover. Returns the popup's widget once
  // it is visible.
  views::Widget* ShowExtensionPopupForHover(
      AgentFlyoutBubbleController& controller) {
    test_extension_dir_.WriteManifest(R"({
                                        "name": "Test Agent",
                                        "manifest_version": 3,
                                        "version": "0.1",
                                        "action": {
                                          "default_popup": "popup.html"
                                        }
                                      })");
    test_extension_dir_.WriteFile(FILE_PATH_LITERAL("popup.html"),
                                  "<html>Agent popup</html>");
    agent_extension_ =
        extensions::ChromeTestExtensionLoader(browser()->GetProfile())
            .LoadExtension(test_extension_dir_.UnpackedPath());
    if (!agent_extension_) {
      return nullptr;
    }
    browser()->GetProfile()->GetPrefs()->SetInteger(
        prefs::kAgentsFlyoutContent,
        static_cast<int>(prefs::FlyoutContent::kAgent));
    controller.ShowForHover(views::BubbleAnchor(anchor()),
                            agent_extension_->id());
    ExtensionPopup* popup = ExtensionPopup::last_popup_for_testing();
    if (!popup) {
      return nullptr;
    }
    views::Widget* widget = popup->GetWidget();
    if (!base::test::RunUntil([&] { return widget->IsVisible(); })) {
      return nullptr;
    }
    return widget;
  }

 private:
  base::test::ScopedFeatureList feature_list_{features::kAgents};
  extensions::TestExtensionDir test_extension_dir_;
  scoped_refptr<const extensions::Extension> agent_extension_;
};

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerMacInteractiveTest,
                       ShowAllWhileSendingEventReplacesHoverExtensionPopup) {
  AgentFlyoutBubbleController controller(browser());
  views::Widget* popup_widget = ShowExtensionPopupForHover(controller);
  ASSERT_TRUE(popup_widget);
  views::test::WidgetDestroyedWaiter popup_destroyed_waiter(popup_widget);

  {
    base::mac::ScopedSendingEvent scoped_sending_event;
    controller.ShowAll(views::BubbleAnchor(anchor()));
  }
  popup_destroyed_waiter.Wait();

  EXPECT_TRUE(controller.IsShowingFor(
      AgentFlyoutBubbleController::Target::AllAgents()));
}

}  // namespace
}  // namespace agents

// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/file_system_access/file_system_access_restore_permission_bubble_view.h"

#include <algorithm>
#include <optional>
#include <string_view>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_occlusion_tracker.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/chrome_widget_sublevel.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_container_outline.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/permissions/permission_util.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/file_system_access_permission_context.h"
#include "content/public/browser/permission_controller_delegate.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/popup_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/metrics.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_client_view.h"

using AccessType = FileSystemAccessPermissionRequestManager::Access;
using HandleType = content::FileSystemAccessPermissionContext::HandleType;
using RequestData = FileSystemAccessPermissionRequestManager::RequestData;
using RequestType = FileSystemAccessPermissionRequestManager::RequestType;
using RestorePermissionButton =
    FileSystemAccessRestorePermissionBubbleView::RestorePermissionButton;

class FileSystemAccessRestorePermissionBubbleViewTest
    : public InProcessBrowserTest {
 public:
  content::WebContents* GetWebContents() {
    return browser()->GetTabStripModel()->GetWebContentsAt(0);
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    InProcessBrowserTest::SetUpOnMainThread();
  }

  GURL GetURL(const char* hostname) const {
    return embedded_test_server()->GetURL(hostname, "/title1.html");
  }

 protected:
  FileSystemAccessRestorePermissionBubbleView* ShowRestoreBubble(
      std::optional<permissions::PermissionAction>& callback_result) {
    return GetFileSystemAccessRestorePermissionDialogForTesting(
        kRequestData,
        base::BindLambdaForTesting(
            [&callback_result](permissions::PermissionAction result) {
              callback_result = result;
            }),
        GetWebContents());
  }

  void ClickButton(FileSystemAccessRestorePermissionBubbleView* bubble,
                   RestorePermissionButton choice) {
    views::View* buttons = bubble->GetExtraView();
    ASSERT_NE(buttons, nullptr);
    size_t index = static_cast<size_t>(choice);
    ASSERT_LT(index, buttons->children().size());
    auto* button =
        views::AsViewClass<views::MdTextButton>(buttons->children()[index]);
    ASSERT_NE(button, nullptr);

    views::test::ButtonTestApi(button).NotifyDefaultMouseClick();
  }

  void CloseBubbleAndWait(FileSystemAccessRestorePermissionBubbleView* bubble) {
    views::test::WidgetDestroyedWaiter bubble_destroyed(bubble->GetWidget());
    bubble->CloseBubble();
    bubble_destroyed.Wait();
  }

  const RequestData kRequestData =
      RequestData(RequestType::kRestorePermissions,
                  url::Origin::Create(GURL("https://example.com")),
                  {{content::PathInfo(FILE_PATH_LITERAL("/foo/bar.txt")),
                    HandleType::kFile, AccessType::kRead}});
};

IN_PROC_BROWSER_TEST_F(FileSystemAccessRestorePermissionBubbleViewTest,
                       AllowOnceButtonPressed) {
  std::optional<permissions::PermissionAction> callback_result;
  auto* bubble = ShowRestoreBubble(callback_result);
  ASSERT_NE(bubble, nullptr);
  // Disable early-click protection to test a deliberate button press.
  bubble->GetDialogClientView()->ResetViewShownTimeStampForTesting();
  ASSERT_NO_FATAL_FAILURE(
      ClickButton(bubble, RestorePermissionButton::kAllowOnce));

  EXPECT_EQ(callback_result, permissions::PermissionAction::GRANTED_ONCE);
}

IN_PROC_BROWSER_TEST_F(FileSystemAccessRestorePermissionBubbleViewTest,
                       AllowAlwaysButtonPressed) {
  std::optional<permissions::PermissionAction> callback_result;
  auto* bubble = ShowRestoreBubble(callback_result);
  ASSERT_NE(bubble, nullptr);
  bubble->GetDialogClientView()->ResetViewShownTimeStampForTesting();
  ASSERT_NO_FATAL_FAILURE(
      ClickButton(bubble, RestorePermissionButton::kAllowAlways));

  EXPECT_EQ(callback_result, permissions::PermissionAction::GRANTED);
}

IN_PROC_BROWSER_TEST_F(FileSystemAccessRestorePermissionBubbleViewTest,
                       IgnoresEarlyButtonPress) {
  std::optional<permissions::PermissionAction> callback_result;
  auto* bubble = ShowRestoreBubble(callback_result);
  ASSERT_NE(bubble, nullptr);

  bubble->TriggerInputProtection(/*force_early=*/true);
  ASSERT_NO_FATAL_FAILURE(
      ClickButton(bubble, RestorePermissionButton::kAllowAlways));
  ASSERT_FALSE(callback_result.has_value());

  // Disable early-click protection to verify a normal click still succeeds.
  bubble->GetDialogClientView()->ResetViewShownTimeStampForTesting();
  ASSERT_NO_FATAL_FAILURE(
      ClickButton(bubble, RestorePermissionButton::kAllowAlways));
  EXPECT_EQ(callback_result, permissions::PermissionAction::GRANTED);
}

IN_PROC_BROWSER_TEST_F(FileSystemAccessRestorePermissionBubbleViewTest,
                       IgnoresButtonPressDuringAndAfterOcclusion) {
  std::optional<permissions::PermissionAction> callback_result;
  auto* bubble = ShowRestoreBubble(callback_result);
  ASSERT_NE(bubble, nullptr);
  auto* tracker =
      PictureInPictureWindowManager::GetInstance()->GetOcclusionTracker();
  ASSERT_NE(tracker, nullptr);

  tracker->SetWidgetOcclusionStateForTesting(bubble->GetWidget(), true);
  bubble->GetDialogClientView()->ResetViewShownTimeStampForTesting();
  ASSERT_NO_FATAL_FAILURE(
      ClickButton(bubble, RestorePermissionButton::kAllowAlways));
  ASSERT_FALSE(callback_result.has_value());

  // Let the previous protection window expire before uncovering the bubble.
  bubble->TriggerInputProtection(/*force_early=*/true);
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(),
      views::GetDoubleClickInterval() + base::Milliseconds(50));
  run_loop.Run();

  tracker->SetWidgetOcclusionStateForTesting(bubble->GetWidget(), false);
  ASSERT_NO_FATAL_FAILURE(
      ClickButton(bubble, RestorePermissionButton::kAllowAlways));
  ASSERT_FALSE(callback_result.has_value());

  bubble->GetDialogClientView()->ResetViewShownTimeStampForTesting();
  ASSERT_NO_FATAL_FAILURE(
      ClickButton(bubble, RestorePermissionButton::kAllowAlways));
  EXPECT_EQ(callback_result, permissions::PermissionAction::GRANTED);
}

IN_PROC_BROWSER_TEST_F(FileSystemAccessRestorePermissionBubbleViewTest,
                       DenyButtonPressed) {
  std::optional<permissions::PermissionAction> callback_result;
  auto* bubble = ShowRestoreBubble(callback_result);
  ASSERT_NE(bubble, nullptr);
  bubble->GetDialogClientView()->ResetViewShownTimeStampForTesting();
  ASSERT_NO_FATAL_FAILURE(ClickButton(bubble, RestorePermissionButton::kDeny));

  EXPECT_EQ(callback_result, permissions::PermissionAction::DENIED);
}

IN_PROC_BROWSER_TEST_F(FileSystemAccessRestorePermissionBubbleViewTest,
                       CloseButtonPressed) {
  permissions::PermissionAction callback_result;
  auto* bubble = GetFileSystemAccessRestorePermissionDialogForTesting(
      kRequestData,
      base::BindLambdaForTesting([&](permissions::PermissionAction result) {
        callback_result = result;
      }),
      GetWebContents());
  bubble->Close();

  EXPECT_EQ(callback_result, permissions::PermissionAction::DISMISSED);
}

IN_PROC_BROWSER_TEST_F(FileSystemAccessRestorePermissionBubbleViewTest,
                       BubbleDismissedOnNavigation) {
  permissions::PermissionAction callback_result;
  GetFileSystemAccessRestorePermissionDialogForTesting(
      kRequestData,
      base::BindLambdaForTesting([&](permissions::PermissionAction result) {
        callback_result = result;
      }),
      GetWebContents());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("http://bar")));

  EXPECT_EQ(callback_result, permissions::PermissionAction::DISMISSED);
}

IN_PROC_BROWSER_TEST_F(FileSystemAccessRestorePermissionBubbleViewTest,
                       BubbleDismissedOnTabSwitch) {
  ASSERT_TRUE(AddTabAtIndex(1, GetURL("foo.com"),
                            ui::PageTransition::PAGE_TRANSITION_TYPED));
  browser()->GetTabStripModel()->ActivateTabAt(0);

  permissions::PermissionAction callback_result;
  GetFileSystemAccessRestorePermissionDialogForTesting(
      kRequestData,
      base::BindLambdaForTesting([&](permissions::PermissionAction result) {
        callback_result = result;
      }),
      browser()->GetTabStripModel()->GetWebContentsAt(0));

  browser()->GetTabStripModel()->ActivateTabAt(1);

  EXPECT_EQ(callback_result, permissions::PermissionAction::DISMISSED);
}

IN_PROC_BROWSER_TEST_F(FileSystemAccessRestorePermissionBubbleViewTest,
                       NotCreatedForInactiveTab) {
  ASSERT_TRUE(AddTabAtIndex(1, GetURL("foo.com"),
                            ui::PageTransition::PAGE_TRANSITION_TYPED));
  browser()->GetTabStripModel()->ActivateTabAt(1);

  auto* bubble = GetFileSystemAccessRestorePermissionDialogForTesting(
      kRequestData, base::DoNothing(),
      browser()->GetTabStripModel()->GetWebContentsAt(0));

  EXPECT_EQ(bubble, nullptr);
}

IN_PROC_BROWSER_TEST_F(FileSystemAccessRestorePermissionBubbleViewTest,
                       ShowFileSystemAccessDialog) {
  ASSERT_TRUE(AddTabAtIndex(0, GetURL("example.com"),
                            ui::PageTransition::PAGE_TRANSITION_TYPED));
  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  tab_strip_model->ActivateTabAt(0);
  tab_strip_model->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  std::vector<raw_ptr<ContentsContainerView>> contents_container_views =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetContentsContainerViews();
  ASSERT_EQ(contents_container_views.size(), 2U);
  EXPECT_FALSE(
      contents_container_views[0]->contents_outline_view()->is_highlighted());
  EXPECT_FALSE(
      contents_container_views[1]->contents_outline_view()->is_highlighted());

  GetFileSystemAccessRestorePermissionDialogForTesting(
      kRequestData, base::DoNothing(), GetWebContents());

  EXPECT_TRUE(
      contents_container_views[0]->contents_outline_view()->is_highlighted());
  EXPECT_FALSE(
      contents_container_views[1]->contents_outline_view()->is_highlighted());
}

IN_PROC_BROWSER_TEST_F(FileSystemAccessRestorePermissionBubbleViewTest,
                       ExclusionAreaBoundsAndSublevel) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetURL("example.com")));
  content::WebContents* web_contents = GetWebContents();
  content::PermissionControllerDelegate* permission_delegate =
      web_contents->GetBrowserContext()->GetPermissionControllerDelegate();
  ASSERT_NE(permission_delegate, nullptr);

  EXPECT_EQ(std::nullopt,
            permission_delegate->GetExclusionAreaBoundsInScreen(web_contents));

  std::optional<permissions::PermissionAction> callback_result;
  auto* bubble = ShowRestoreBubble(callback_result);
  ASSERT_NE(bubble, nullptr);
  ASSERT_NE(bubble->GetWidget(), nullptr);
  EXPECT_EQ(ChromeWidgetSublevel::kSublevelSecurity,
            bubble->GetWidget()->GetZOrderSublevel());

  const gfx::Rect bubble_bounds =
      bubble->GetWidget()->GetWindowBoundsInScreen();
  EXPECT_FALSE(bubble_bounds.IsEmpty());
  EXPECT_EQ(bubble_bounds,
            permission_delegate->GetExclusionAreaBoundsInScreen(web_contents));

  CloseBubbleAndWait(bubble);
  EXPECT_EQ(std::nullopt,
            permission_delegate->GetExclusionAreaBoundsInScreen(web_contents));

  // In split view, the exclusion area also covers the co-visible sibling pane
  // and clears once the bubble closes.
  ASSERT_TRUE(AddTabAtIndex(1, GetURL("foo.com"),
                            ui::PageTransition::PAGE_TRANSITION_TYPED));
  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  tab_strip_model->ActivateTabAt(1);
  tab_strip_model->AddToNewSplit(
      {0}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  content::WebContents* left_contents = tab_strip_model->GetWebContentsAt(0);
  content::WebContents* active_right_contents =
      tab_strip_model->GetWebContentsAt(1);
  auto* split_bubble = GetFileSystemAccessRestorePermissionDialogForTesting(
      kRequestData, base::DoNothing(), active_right_contents);
  ASSERT_NE(split_bubble, nullptr);
  const gfx::Rect split_bubble_bounds =
      split_bubble->GetWidget()->GetWindowBoundsInScreen();
  EXPECT_EQ(split_bubble_bounds,
            permission_delegate->GetExclusionAreaBoundsInScreen(left_contents));
  EXPECT_EQ(split_bubble_bounds,
            permission_delegate->GetExclusionAreaBoundsInScreen(
                active_right_contents));

  CloseBubbleAndWait(split_bubble);
  EXPECT_EQ(std::nullopt,
            permission_delegate->GetExclusionAreaBoundsInScreen(left_contents));
}

// macOS uses native NSMenu popups (via PopupMenuHelper) rather than Blink/Aura
// popup widgets tracked by WebContents::GetPopupWidgets().
#if !BUILDFLAG(IS_MAC)
class FileSystemAccessRestorePermissionBubblePopupTest
    : public FileSystemAccessRestorePermissionBubbleViewTest {
 public:
  FileSystemAccessRestorePermissionBubblePopupTest() {
    // Parallel browser_tests processes share a single Xvfb display, so disable
    // unfocused-window select blocking to test exclusion-area behavior
    // deterministically regardless of OS window focus across test shards.
    scoped_feature_list_.InitAndDisableFeature(
        blink::features::kBlockSelectPopupUnfocusedWindow);
  }

 protected:
  gfx::Rect ProbeBubbleBounds(content::WebContents* web_contents) {
    auto* probe_bubble = GetFileSystemAccessRestorePermissionDialogForTesting(
        kRequestData, base::DoNothing(), web_contents);
    EXPECT_NE(probe_bubble, nullptr);
    const gfx::Rect bubble_bounds =
        probe_bubble->GetWidget()->GetWindowBoundsInScreen();
    CloseBubbleAndWait(probe_bubble);
    return bubble_bounds;
  }

  void InsertTestSelectElements(content::WebContents* web_contents,
                                const gfx::Rect& bubble_bounds) {
    const gfx::Rect container_bounds = web_contents->GetContainerBounds();
    const int near_left =
        std::max(0, bubble_bounds.x() - container_bounds.x() + 10);
    const int flipped_top =
        std::max(28, bubble_bounds.bottom() - container_bounds.y() + 15);
    const int far_left = std::max(
        near_left + 350, bubble_bounds.right() - container_bounds.x() + 50);
    const int far_top = 20;

    ASSERT_TRUE(content::ExecJs(
        web_contents, content::JsReplace(
                          R"(
            document.body.style.margin = '0';
            function addSelect(id, left, top) {
              const s = document.createElement('select');
              s.id = id;
              s.style.position = 'fixed';
              s.style.left = left + 'px';
              s.style.top = top + 'px';
              s.style.width = '120px';
              s.style.height = '28px';
              for (let i = 0; i < 4; ++i) {
                const opt = document.createElement('option');
                opt.textContent = 'Item ' + i;
                opt.style.fontSize = '20px';
                s.appendChild(opt);
              }
              document.body.appendChild(s);
            }
            addSelect('near_select', $1, 0);
            addSelect('flipped_select', $1, $2);
            addSelect('far_select', $3, $4);
          )",
                          near_left, flipped_top, far_left, far_top)));

    // Ensure IntersectionObserver layout is up to date before showPicker().
    ASSERT_EQ(true, content::EvalJs(web_contents, R"(
      new Promise(resolve => {
        requestAnimationFrame(() => requestAnimationFrame(() => resolve(true)));
      })
    )"));
  }

  void OpenSelectPopup(content::WebContents* web_contents,
                       std::string_view select_id) {
    content::ShowPopupWidgetWaiter popup_waiter(
        web_contents, web_contents->GetPrimaryMainFrame());
    ASSERT_TRUE(content::ExecJs(
        web_contents,
        content::JsReplace("document.getElementById($1).showPicker();",
                           select_id)));
    popup_waiter.Wait();
  }

  void CloseSelectPopup(content::WebContents* web_contents,
                        std::string_view select_id) {
    ASSERT_TRUE(content::ExecJs(web_contents, content::JsReplace(
                                                  R"(
            const el = document.getElementById($1);
            el.style.display = 'none';
            el.offsetHeight;
            el.style.display = '';
          )",
                                                  select_id)));
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return web_contents->GetPopupWidgets().empty(); }));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(FileSystemAccessRestorePermissionBubblePopupTest,
                       ExclusionAreaBlocksIntersectingSelectPopup) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  browser_view->GetWidget()->SetBounds(gfx::Rect(0, 0, 1000, 800));
  views::test::RunScheduledLayout(browser_view);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetURL("example.com")));
  content::WebContents* web_contents = GetWebContents();

  std::optional<permissions::PermissionAction> callback_result;
  auto* bubble = ShowRestoreBubble(callback_result);
  ASSERT_NE(bubble, nullptr);
  const gfx::Rect bubble_bounds =
      bubble->GetWidget()->GetWindowBoundsInScreen();

  ASSERT_NO_FATAL_FAILURE(
      InsertTestSelectElements(web_contents, bubble_bounds));

  // A <select> dropdown intersecting the restore bubble is refused.
  ASSERT_NO_FATAL_FAILURE(OpenSelectPopup(web_contents, "near_select"));
  EXPECT_TRUE(web_contents->GetPopupWidgets().empty());

#if defined(USE_AURA)
  // On Aura, a <select> whose flipped anchor placement intersects the restore
  // bubble is also prevented from showing.
  ASSERT_NO_FATAL_FAILURE(OpenSelectPopup(web_contents, "flipped_select"));
  ASSERT_EQ(1u, web_contents->GetPopupWidgets().size());
  EXPECT_FALSE(web_contents->GetPopupWidgets()[0]->IsShowing());
  ASSERT_NO_FATAL_FAILURE(CloseSelectPopup(web_contents, "flipped_select"));
#endif  // defined(USE_AURA)

  // A <select> dropdown well outside the restore bubble still opens normally.
  ASSERT_NO_FATAL_FAILURE(OpenSelectPopup(web_contents, "far_select"));
  ASSERT_EQ(1u, web_contents->GetPopupWidgets().size());
  EXPECT_TRUE(web_contents->GetPopupWidgets()[0]->IsShowing());
  ASSERT_NO_FATAL_FAILURE(CloseSelectPopup(web_contents, "far_select"));

  // Closing the bubble clears the exclusion area so #near_select works again.
  CloseBubbleAndWait(bubble);
  ASSERT_NO_FATAL_FAILURE(OpenSelectPopup(web_contents, "near_select"));
  ASSERT_EQ(1u, web_contents->GetPopupWidgets().size());
  EXPECT_TRUE(web_contents->GetPopupWidgets()[0]->IsShowing());
}

IN_PROC_BROWSER_TEST_F(FileSystemAccessRestorePermissionBubblePopupTest,
                       ShowingBubbleClosesOpenIntersectingSelectPopup) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  browser_view->GetWidget()->SetBounds(gfx::Rect(0, 0, 1000, 800));
  views::test::RunScheduledLayout(browser_view);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetURL("example.com")));
  content::WebContents* web_contents = GetWebContents();

  const gfx::Rect bubble_bounds = ProbeBubbleBounds(web_contents);
  ASSERT_NO_FATAL_FAILURE(
      InsertTestSelectElements(web_contents, bubble_bounds));

  // Open an intersecting <select> popup BEFORE the restore bubble is shown.
  ASSERT_NO_FATAL_FAILURE(OpenSelectPopup(web_contents, "near_select"));
  ASSERT_EQ(1u, web_contents->GetPopupWidgets().size());
  ASSERT_TRUE(web_contents->GetPopupWidgets()[0]->IsShowing());

  // Showing the restore bubble inactive immediately closes the intersecting
  // popup.
  std::optional<permissions::PermissionAction> callback_result;
  auto* bubble = ShowRestoreBubble(callback_result);
  ASSERT_NE(bubble, nullptr);
  EXPECT_TRUE(bubble->GetWidget()->IsVisible());
  EXPECT_TRUE(web_contents->GetPopupWidgets().empty());
  EXPECT_FALSE(callback_result.has_value());
  CloseBubbleAndWait(bubble);

#if defined(USE_AURA)
  // On Desktop Aura, `flipped_select` sits below `bubble_bounds` so neither its
  // anchor nor its unflipped popup bounds overlap `bubble_bounds`, while its
  // vertically flipped anchor placement intersects `bubble_bounds`. Showing the
  // restore bubble closes it as well.
  ASSERT_NO_FATAL_FAILURE(OpenSelectPopup(web_contents, "flipped_select"));
  ASSERT_EQ(1u, web_contents->GetPopupWidgets().size());
  ASSERT_TRUE(web_contents->GetPopupWidgets()[0]->IsShowing());
  EXPECT_FALSE(bubble_bounds.Intersects(
      web_contents->GetPopupWidgets()[0]->GetViewBounds()));

  std::optional<permissions::PermissionAction> flipped_result;
  auto* flipped_bubble = ShowRestoreBubble(flipped_result);
  ASSERT_NE(flipped_bubble, nullptr);
  EXPECT_TRUE(flipped_bubble->GetWidget()->IsVisible());
  EXPECT_TRUE(web_contents->GetPopupWidgets().empty());
  CloseBubbleAndWait(flipped_bubble);
#endif  // defined(USE_AURA)

  // A non-intersecting <select> popup opened before the restore bubble appears
  // remains open when the restore bubble is shown inactive.
  ASSERT_NO_FATAL_FAILURE(OpenSelectPopup(web_contents, "far_select"));
  ASSERT_EQ(1u, web_contents->GetPopupWidgets().size());
  ASSERT_TRUE(web_contents->GetPopupWidgets()[0]->IsShowing());

  std::optional<permissions::PermissionAction> second_result;
  auto* second_bubble = ShowRestoreBubble(second_result);
  ASSERT_NE(second_bubble, nullptr);
  EXPECT_TRUE(second_bubble->GetWidget()->IsVisible());
  ASSERT_EQ(1u, web_contents->GetPopupWidgets().size());
  EXPECT_TRUE(web_contents->GetPopupWidgets()[0]->IsShowing());

  // Moving the bubble's anchor so it overlaps the open popup closes the popup
  // via OnAnchorBoundsChanged().
  const gfx::Rect far_popup_bounds =
      web_contents->GetPopupWidgets()[0]->GetViewBounds();
  second_bubble->SetAnchor(views::BubbleAnchor());
  second_bubble->SetAnchorRect(gfx::Rect(far_popup_bounds.origin(), {1, 1}));
  EXPECT_TRUE(web_contents->GetPopupWidgets().empty());

  CloseBubbleAndWait(second_bubble);
}

IN_PROC_BROWSER_TEST_F(FileSystemAccessRestorePermissionBubblePopupTest,
                       SplitViewSiblingPopupBlockedOverRestoreBubble) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  browser_view->GetWidget()->SetBounds(gfx::Rect(0, 0, 1200, 800));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetURL("example.com")));
  ASSERT_TRUE(AddTabAtIndex(1, GetURL("foo.com"),
                            ui::PageTransition::PAGE_TRANSITION_TYPED));

  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  tab_strip_model->ActivateTabAt(1);
  tab_strip_model->AddToNewSplit(
      {0}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  views::test::RunScheduledLayout(browser_view);

  content::WebContents* left_contents = tab_strip_model->GetWebContentsAt(0);
  content::WebContents* active_right_contents =
      tab_strip_model->GetWebContentsAt(1);

  const gfx::Rect bubble_bounds = ProbeBubbleBounds(active_right_contents);
  ASSERT_NO_FATAL_FAILURE(
      InsertTestSelectElements(left_contents, bubble_bounds));

  // An intersecting popup already open on the co-visible left split pane is
  // closed when the active right split pane displays the restore bubble.
  ASSERT_NO_FATAL_FAILURE(OpenSelectPopup(left_contents, "near_select"));
  ASSERT_EQ(1u, left_contents->GetPopupWidgets().size());
  ASSERT_TRUE(left_contents->GetPopupWidgets()[0]->IsShowing());

  auto* bubble = GetFileSystemAccessRestorePermissionDialogForTesting(
      kRequestData, base::DoNothing(), active_right_contents);
  ASSERT_NE(bubble, nullptr);
  EXPECT_TRUE(left_contents->GetPopupWidgets().empty());

  // While the bubble remains open on the right split pane, the co-visible left
  // split pane is also blocked from opening a new overlapping popup.
  ASSERT_NO_FATAL_FAILURE(OpenSelectPopup(left_contents, "near_select"));
  EXPECT_TRUE(left_contents->GetPopupWidgets().empty());

  CloseBubbleAndWait(bubble);
}
#endif  // !BUILDFLAG(IS_MAC)

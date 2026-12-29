// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/renderer_context_menu/render_view_context_menu_views.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/permissions/permission_prompt.h"
#include "components/permissions/permission_prompt_observer.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/permission_uma_constants.h"
#include "components/permissions/request_type.h"
#include "components/permissions/test/mock_permission_request.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/context_menu_data/context_menu_data.h"
#include "third_party/blink/public/mojom/context_menu/context_menu.mojom.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/page_transition_types.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_host.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "url/gurl.h"

namespace {

class TestPermissionPrompt : public permissions::PermissionPrompt {
 public:
  explicit TestPermissionPrompt(std::optional<gfx::Rect> bounds_in_screen)
      : bounds_in_screen_(std::move(bounds_in_screen)) {}

  ~TestPermissionPrompt() override = default;

  void set_bounds_in_screen(std::optional<gfx::Rect> bounds_in_screen) {
    bounds_in_screen_ = std::move(bounds_in_screen);
  }

  bool UpdateAnchor() override { return true; }
  TabSwitchingBehavior GetTabSwitchingBehavior() override {
    return TabSwitchingBehavior::kDestroyPromptButKeepRequestPending;
  }
  permissions::PermissionPromptDisposition GetPromptDisposition()
      const override {
    return permissions::PermissionPromptDisposition::ANCHORED_BUBBLE;
  }
  bool IsAskPrompt() const override { return true; }
  std::optional<gfx::Rect> GetViewBoundsInScreen() const override {
    return bounds_in_screen_;
  }
  std::vector<permissions::ElementAnchoredBubbleVariant> GetPromptVariants()
      const override {
    return {};
  }
  std::optional<permissions::feature_params::PermissionElementPromptPosition>
  GetPromptPosition() const override {
    return std::nullopt;
  }

 private:
  std::optional<gfx::Rect> bounds_in_screen_;
};

class TestRenderViewContextMenuViews : public RenderViewContextMenuViews {
 public:
  TestRenderViewContextMenuViews(content::RenderFrameHost& rfh,
                                 const content::ContextMenuParams& params)
      : RenderViewContextMenuViews(rfh,
                                   params,
                                   /*is_paste_enabled=*/false,
                                   /*is_paste_and_match_style_enabled=*/false) {
  }

  TestRenderViewContextMenuViews(const TestRenderViewContextMenuViews&) =
      delete;
  TestRenderViewContextMenuViews& operator=(
      const TestRenderViewContextMenuViews&) = delete;

  ~TestRenderViewContextMenuViews() override = default;

  using RenderViewContextMenuViews::GetAcceleratorForCommandId;
  using RenderViewContextMenuViews::IsCommandIdChecked;
  using RenderViewContextMenuViews::IsCommandIdEnabled;

  // Overridden as a no-op to prevent the production views code from calling
  // `views::MenuRunner::RunMenuAt()`, which would spin a nested message loop
  // and block the test thread synchronously (causing a test timeout). This
  // matches the pattern in `TestRenderViewContextMenu::Show()`.
  void Show() override {}
};

class RenderViewContextMenuViewsBrowserTest : public InProcessBrowserTest {
 public:
  content::WebContents* GetActiveWebContents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  content::RenderFrameHost& GetPrimaryMainFrame() {
    return *GetActiveWebContents()->GetPrimaryMainFrame();
  }
};

IN_PROC_BROWSER_TEST_F(RenderViewContextMenuViewsBrowserTest,
                       WritingDirectionVisibleForEditablePlugin) {
  content::ContextMenuParams params;
  params.is_editable = true;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kPlugin;
  params.writing_direction_default =
      blink::ContextMenuData::kCheckableMenuItemEnabled |
      blink::ContextMenuData::kCheckableMenuItemChecked;
  params.writing_direction_left_to_right =
      blink::ContextMenuData::kCheckableMenuItemEnabled;
  params.writing_direction_right_to_left =
      blink::ContextMenuData::kCheckableMenuItemEnabled;
  params.page_url = GURL("http://www.example.com/");

  TestRenderViewContextMenuViews menu(GetPrimaryMainFrame(), params);
  menu.Init();

  EXPECT_TRUE(menu.menu_model()
                  .GetIndexOfCommandId(IDC_WRITING_DIRECTION_MENU)
                  .has_value());
  EXPECT_TRUE(menu.IsCommandIdEnabled(IDC_WRITING_DIRECTION_DEFAULT));
  EXPECT_TRUE(menu.IsCommandIdChecked(IDC_WRITING_DIRECTION_DEFAULT));
  EXPECT_TRUE(menu.IsCommandIdEnabled(IDC_WRITING_DIRECTION_LTR));
  EXPECT_FALSE(menu.IsCommandIdChecked(IDC_WRITING_DIRECTION_LTR));
  EXPECT_TRUE(menu.IsCommandIdEnabled(IDC_WRITING_DIRECTION_RTL));
  EXPECT_FALSE(menu.IsCommandIdChecked(IDC_WRITING_DIRECTION_RTL));
}

IN_PROC_BROWSER_TEST_F(RenderViewContextMenuViewsBrowserTest,
                       WritingDirectionHiddenForNonEditablePlugin) {
  content::ContextMenuParams params;
  params.is_editable = false;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kPlugin;
  params.writing_direction_default =
      blink::ContextMenuData::kCheckableMenuItemDisabled;
  params.writing_direction_left_to_right =
      blink::ContextMenuData::kCheckableMenuItemDisabled;
  params.writing_direction_right_to_left =
      blink::ContextMenuData::kCheckableMenuItemDisabled;
  params.page_url = GURL("http://www.example.com/");

  TestRenderViewContextMenuViews menu(GetPrimaryMainFrame(), params);
  menu.Init();

  EXPECT_FALSE(menu.menu_model()
                   .GetIndexOfCommandId(IDC_WRITING_DIRECTION_MENU)
                   .has_value());
  EXPECT_FALSE(menu.IsCommandIdEnabled(IDC_WRITING_DIRECTION_DEFAULT));
  EXPECT_FALSE(menu.IsCommandIdEnabled(IDC_WRITING_DIRECTION_LTR));
  EXPECT_FALSE(menu.IsCommandIdEnabled(IDC_WRITING_DIRECTION_RTL));
}

// A writing direction must only reach the frame the menu was opened on.
IN_PROC_BROWSER_TEST_F(RenderViewContextMenuViewsBrowserTest,
                       WritingDirectionDroppedWhenSubframeTakesFocus) {
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(web_contents, GURL("about:blank")));
  content::RenderFrameHost* main_frame = &GetPrimaryMainFrame();
  // Editing commands require the page's view to have keyboard focus.
  web_contents->Focus();
  main_frame->GetRenderWidgetHost()->Focus();
  // The subframe is in the main frame's widget.
  ASSERT_TRUE(content::ExecJs(main_frame, R"(
    new Promise(resolve => {
      window.textarea = document.createElement('textarea');
      document.body.appendChild(textarea);
      const iframe = document.createElement('iframe');
      iframe.onload = () => resolve();
      iframe.srcdoc = '<textarea></textarea>';
      document.body.appendChild(iframe);
    });
  )",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  content::RenderFrameHost* subframe = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(subframe);

  ASSERT_TRUE(content::ExecJs(main_frame, "textarea.focus();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return web_contents->GetFocusedFrame() == main_frame; }));
  content::ContextMenuParams params;
  params.is_editable = true;
  TestRenderViewContextMenuViews menu(*main_frame, params);
  menu.Init();

  ASSERT_TRUE(content::ExecJs(subframe,
                              "document.querySelector('textarea').focus();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return web_contents->GetFocusedFrame() == subframe; }));

  menu.ExecuteCommand(IDC_WRITING_DIRECTION_RTL, /*event_flags=*/0);
  content::RunUntilInputProcessed(main_frame->GetRenderWidgetHost());
  EXPECT_EQ("",
            content::EvalJs(subframe, "document.querySelector('textarea').dir",
                            content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  // The direction applies once the main frame is focused again.
  ASSERT_TRUE(content::ExecJs(main_frame, "textarea.focus();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return web_contents->GetFocusedFrame() == main_frame; }));

  menu.ExecuteCommand(IDC_WRITING_DIRECTION_RTL, /*event_flags=*/0);
  EXPECT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(main_frame, "textarea.dir",
                           content::EXECUTE_SCRIPT_NO_USER_GESTURE)
               .ExtractString() == "rtl";
  }));
}

IN_PROC_BROWSER_TEST_F(RenderViewContextMenuViewsBrowserTest,
                       DictationAcceleratorSetFromPrefWhenOnboardingCompleted) {
  constexpr char kTestVoiceTypingHotkey[] = "Ctrl+Shift+D";
  browser()->GetProfile()->GetPrefs()->SetString(prefs::kVoiceTypingHotkey,
                                                 kTestVoiceTypingHotkey);
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kPrefDictationOnboardingCompleted, true);
  content::ContextMenuParams params;
  TestRenderViewContextMenuViews menu(GetPrimaryMainFrame(), params);
  ui::Accelerator accel;
  EXPECT_TRUE(
      menu.GetAcceleratorForCommandId(IDC_CONTENT_CONTEXT_DICTATION, &accel));
  EXPECT_EQ(ui::VKEY_D, accel.key_code());
  EXPECT_TRUE(accel.IsCtrlDown());
  EXPECT_TRUE(accel.IsShiftDown());
}

IN_PROC_BROWSER_TEST_F(RenderViewContextMenuViewsBrowserTest,
                       DictationAcceleratorNotSetWhenOnboardingIncomplete) {
  constexpr char kTestVoiceTypingHotkey[] = "Ctrl+Shift+D";
  browser()->GetProfile()->GetPrefs()->SetString(prefs::kVoiceTypingHotkey,
                                                 kTestVoiceTypingHotkey);
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kPrefDictationOnboardingCompleted, false);
  content::ContextMenuParams params;
  TestRenderViewContextMenuViews menu(GetPrimaryMainFrame(), params);
  ui::Accelerator accel;
  EXPECT_FALSE(
      menu.GetAcceleratorForCommandId(IDC_CONTENT_CONTEXT_DICTATION, &accel));
}

IN_PROC_BROWSER_TEST_F(RenderViewContextMenuViewsBrowserTest,
                       ClosesWhenMenuWidgetIntersectsPermissionPrompt) {
  content::WebContents* web_contents = GetActiveWebContents();
  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents);
  ASSERT_TRUE(manager);

  gfx::Rect container_bounds = web_contents->GetContainerBounds();
  // Place the permission prompt bounds to the right of the anchor point (10,
  // 10) so the anchor point itself does not intersect the prompt, but the
  // opened menu widget does.
  gfx::Rect prompt_bounds(container_bounds.x() + 40, container_bounds.y() + 10,
                          200, 100);
  manager->set_view_factory_for_testing(base::BindLambdaForTesting(
      [prompt_bounds](content::WebContents*,
                      permissions::PermissionPrompt::Delegate*)
          -> std::unique_ptr<permissions::PermissionPrompt> {
        return std::make_unique<TestPermissionPrompt>(prompt_bounds);
      }));

  auto request = std::make_unique<permissions::MockPermissionRequest>(
      GURL("https://example.com"), permissions::RequestType::kGeolocation);
  manager->AddRequest(&GetPrimaryMainFrame(), std::move(request));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return manager->IsRequestInProgress(); }));
  ASSERT_EQ(prompt_bounds, manager->GetPromptBubbleViewBoundsInScreen());

  content::ContextMenuParams params;
  params.x = 10;
  params.y = 10;
  params.page_url = GURL("https://example.com/");
  std::unique_ptr<RenderViewContextMenuViews> menu =
      RenderViewContextMenuViews::Create(
          GetPrimaryMainFrame(), params,
          /*is_paste_enabled=*/false,
          /*is_paste_and_match_style_enabled=*/false);
  menu->Init();
  menu->Show();

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !web_contents->IsShowingContextMenu(); }));
}

IN_PROC_BROWSER_TEST_F(RenderViewContextMenuViewsBrowserTest,
                       ClosesOpenMenuWhenPermissionPromptAdded) {
  content::WebContents* web_contents = GetActiveWebContents();
  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents);
  ASSERT_TRUE(manager);

  content::ContextMenuParams params;
  params.x = 10;
  params.y = 10;
  params.page_url = GURL("https://example.com/");
  std::unique_ptr<RenderViewContextMenuViews> menu =
      RenderViewContextMenuViews::Create(
          GetPrimaryMainFrame(), params,
          /*is_paste_enabled=*/false,
          /*is_paste_and_match_style_enabled=*/false);
  menu->Init();
  menu->Show();
  ASSERT_TRUE(web_contents->IsShowingContextMenu());

  gfx::Rect container_bounds = web_contents->GetContainerBounds();
  gfx::Rect prompt_bounds(container_bounds.x() + 20, container_bounds.y() + 20,
                          200, 100);
  manager->set_view_factory_for_testing(base::BindLambdaForTesting(
      [prompt_bounds](content::WebContents*,
                      permissions::PermissionPrompt::Delegate*)
          -> std::unique_ptr<permissions::PermissionPrompt> {
        return std::make_unique<TestPermissionPrompt>(prompt_bounds);
      }));

  auto request = std::make_unique<permissions::MockPermissionRequest>(
      GURL("https://example.com"), permissions::RequestType::kGeolocation);
  manager->AddRequest(&GetPrimaryMainFrame(), std::move(request));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return manager->IsRequestInProgress(); }));

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !web_contents->IsShowingContextMenu(); }));
}

IN_PROC_BROWSER_TEST_F(RenderViewContextMenuViewsBrowserTest,
                       ClosesWhenNestedSubmenuIntersectsPermissionPrompt) {
  content::WebContents* web_contents = GetActiveWebContents();
  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents);
  ASSERT_TRUE(manager);

  content::ContextMenuParams params;
  params.x = 10;
  params.y = 10;
  params.page_url = GURL("https://example.com/");
  auto submenu_item_data = blink::mojom::CustomContextMenuItem::New();
  submenu_item_data->label = u"Custom Submenu";
  submenu_item_data->type = blink::mojom::CustomContextMenuItemType::kSubMenu;
  submenu_item_data->enabled = true;
  auto child_item = blink::mojom::CustomContextMenuItem::New();
  child_item->label = u"Child Item With Wide Label For Overlap";
  child_item->type = blink::mojom::CustomContextMenuItemType::kOption;
  child_item->enabled = true;
  child_item->action = 1;
  submenu_item_data->submenu.push_back(std::move(child_item));
  params.custom_items.push_back(std::move(submenu_item_data));

  std::unique_ptr<RenderViewContextMenuViews> menu =
      RenderViewContextMenuViews::Create(
          GetPrimaryMainFrame(), params,
          /*is_paste_enabled=*/false,
          /*is_paste_and_match_style_enabled=*/false);
  menu->Init();
  menu->Show();
  ASSERT_TRUE(web_contents->IsShowingContextMenu());

  views::MenuController* controller =
      views::MenuController::GetActiveInstance();
  ASSERT_TRUE(controller);
  views::MenuItemView* root_item = controller->GetSelectedMenuItem();
  ASSERT_TRUE(root_item);
  views::SubmenuView* root_submenu = root_item->GetSubmenu();
  ASSERT_TRUE(root_submenu);
  ASSERT_TRUE(root_submenu->host());
  const gfx::Rect root_bounds = root_submenu->host()->GetWindowBoundsInScreen();

  // Place the permission prompt immediately to the right of the root menu so
  // the root menu itself does not intersect it, but opening the nested submenu
  // does.
  gfx::Rect prompt_bounds(root_bounds.right() + 5, root_bounds.y(), 200, 100);
  manager->set_view_factory_for_testing(base::BindLambdaForTesting(
      [prompt_bounds](content::WebContents*,
                      permissions::PermissionPrompt::Delegate*)
          -> std::unique_ptr<permissions::PermissionPrompt> {
        return std::make_unique<TestPermissionPrompt>(prompt_bounds);
      }));

  auto request = std::make_unique<permissions::MockPermissionRequest>(
      GURL("https://example.com"), permissions::RequestType::kGeolocation);
  manager->AddRequest(&GetPrimaryMainFrame(), std::move(request));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return manager->IsRequestInProgress(); }));
  // Root menu does not overlap the prompt, so it should remain open.
  EXPECT_TRUE(web_contents->IsShowingContextMenu());

  // Opening the nested submenu places the child widget over the prompt and
  // should cancel the entire menu.
  views::MenuItemView* submenu_item = nullptr;
  for (views::MenuItemView* item : root_submenu->GetMenuItems()) {
    if (item->HasSubmenu()) {
      submenu_item = item;
      break;
    }
  }
  ASSERT_TRUE(submenu_item);
  controller->SelectItemAndOpenSubmenu(submenu_item);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !web_contents->IsShowingContextMenu(); }));
}

IN_PROC_BROWSER_TEST_F(RenderViewContextMenuViewsBrowserTest,
                       AllowsMenuOutsidePermissionPrompt) {
  content::WebContents* web_contents = GetActiveWebContents();
  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents);
  ASSERT_TRUE(manager);

  gfx::Rect container_bounds = web_contents->GetContainerBounds();
  gfx::Rect distant_prompt_bounds(container_bounds.x() + 5000,
                                  container_bounds.y() + 5000, 100, 100);
  manager->set_view_factory_for_testing(base::BindLambdaForTesting(
      [distant_prompt_bounds](content::WebContents*,
                              permissions::PermissionPrompt::Delegate*)
          -> std::unique_ptr<permissions::PermissionPrompt> {
        return std::make_unique<TestPermissionPrompt>(distant_prompt_bounds);
      }));

  auto request = std::make_unique<permissions::MockPermissionRequest>(
      GURL("https://example.com"), permissions::RequestType::kGeolocation);
  manager->AddRequest(&GetPrimaryMainFrame(), std::move(request));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return manager->IsRequestInProgress(); }));

  content::ContextMenuParams params;
  params.x = 10;
  params.y = 10;
  params.page_url = GURL("https://example.com/");
  std::unique_ptr<RenderViewContextMenuViews> menu =
      RenderViewContextMenuViews::Create(
          GetPrimaryMainFrame(), params,
          /*is_paste_enabled=*/false,
          /*is_paste_and_match_style_enabled=*/false);
  menu->Init();
  menu->Show();

  EXPECT_TRUE(web_contents->IsShowingContextMenu());
  menu->Cancel();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !web_contents->IsShowingContextMenu(); }));
}

IN_PROC_BROWSER_TEST_F(RenderViewContextMenuViewsBrowserTest,
                       ClosesWhenAnchorPointIntersectsPermissionPrompt) {
  content::WebContents* web_contents = GetActiveWebContents();
  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents);
  ASSERT_TRUE(manager);

  gfx::Rect container_bounds = web_contents->GetContainerBounds();
  // Place the permission prompt directly over the anchor point (20, 20).
  gfx::Rect prompt_bounds(container_bounds.x() + 10, container_bounds.y() + 10,
                          200, 100);
  manager->set_view_factory_for_testing(base::BindLambdaForTesting(
      [prompt_bounds](content::WebContents*,
                      permissions::PermissionPrompt::Delegate*)
          -> std::unique_ptr<permissions::PermissionPrompt> {
        return std::make_unique<TestPermissionPrompt>(prompt_bounds);
      }));

  auto request = std::make_unique<permissions::MockPermissionRequest>(
      GURL("https://example.com"), permissions::RequestType::kGeolocation);
  manager->AddRequest(&GetPrimaryMainFrame(), std::move(request));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return manager->IsRequestInProgress(); }));

  content::ContextMenuParams params;
  params.x = 20;
  params.y = 20;
  params.page_url = GURL("https://example.com/");
  std::unique_ptr<RenderViewContextMenuViews> menu =
      RenderViewContextMenuViews::Create(
          GetPrimaryMainFrame(), params,
          /*is_paste_enabled=*/false,
          /*is_paste_and_match_style_enabled=*/false);
  menu->Init();
  menu->Show();

  EXPECT_FALSE(web_contents->IsShowingContextMenu());
}

IN_PROC_BROWSER_TEST_F(RenderViewContextMenuViewsBrowserTest,
                       ClosesOpenMenuWhenTabBecomesInactive) {
  content::WebContents* web_contents = GetActiveWebContents();
  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents);
  ASSERT_TRUE(manager);

  content::ContextMenuParams params;
  params.x = 10;
  params.y = 10;
  params.page_url = GURL("https://example.com/");
  std::unique_ptr<RenderViewContextMenuViews> menu =
      RenderViewContextMenuViews::Create(
          GetPrimaryMainFrame(), params,
          /*is_paste_enabled=*/false,
          /*is_paste_and_match_style_enabled=*/false);
  menu->Init();
  menu->Show();
  ASSERT_TRUE(web_contents->IsShowingContextMenu());

  // Opening a new foreground tab makes the current tab inactive and should
  // close the open context menu.
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !web_contents->IsShowingContextMenu(); }));
}

IN_PROC_BROWSER_TEST_F(
    RenderViewContextMenuViewsBrowserTest,
    ClosesWhenReopenedHiddenSubmenuIntersectsPermissionPrompt) {
  content::WebContents* web_contents = GetActiveWebContents();
  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents);
  ASSERT_TRUE(manager);

  content::ContextMenuParams params;
  params.x = 10;
  params.y = 10;
  params.page_url = GURL("https://example.com/");
  auto submenu_item_data = blink::mojom::CustomContextMenuItem::New();
  submenu_item_data->label = u"Custom Submenu";
  submenu_item_data->type = blink::mojom::CustomContextMenuItemType::kSubMenu;
  submenu_item_data->enabled = true;
  auto child_item = blink::mojom::CustomContextMenuItem::New();
  child_item->label = u"Child Item With Wide Label For Overlap";
  child_item->type = blink::mojom::CustomContextMenuItemType::kOption;
  child_item->enabled = true;
  child_item->action = 1;
  submenu_item_data->submenu.push_back(std::move(child_item));
  params.custom_items.push_back(std::move(submenu_item_data));

  std::unique_ptr<RenderViewContextMenuViews> menu =
      RenderViewContextMenuViews::Create(
          GetPrimaryMainFrame(), params,
          /*is_paste_enabled=*/false,
          /*is_paste_and_match_style_enabled=*/false);
  menu->Init();
  menu->Show();
  ASSERT_TRUE(web_contents->IsShowingContextMenu());

  views::MenuController* controller =
      views::MenuController::GetActiveInstance();
  ASSERT_TRUE(controller);
  views::MenuItemView* root_item = controller->GetSelectedMenuItem();
  ASSERT_TRUE(root_item);
  views::SubmenuView* root_submenu = root_item->GetSubmenu();
  ASSERT_TRUE(root_submenu);

  views::MenuItemView* submenu_item = nullptr;
  for (views::MenuItemView* item : root_submenu->GetMenuItems()) {
    if (item->HasSubmenu()) {
      submenu_item = item;
      break;
    }
  }
  ASSERT_TRUE(submenu_item);

  // Open the nested submenu once so its MenuHost is created and cached, then
  // hide it (leaving host_ non-null, matching MenuController::CloseMenu).
  controller->SelectItemAndOpenSubmenu(submenu_item);
  views::SubmenuView* nested_submenu = submenu_item->GetSubmenu();
  ASSERT_TRUE(nested_submenu);
  ASSERT_TRUE(nested_submenu->host());
  ASSERT_TRUE(nested_submenu->IsShowing());
  const gfx::Rect root_bounds = root_submenu->host()->GetWindowBoundsInScreen();
  const gfx::Rect nested_bounds =
      nested_submenu->host()->GetWindowBoundsInScreen();
  // Choose prompt bounds that overlap the hidden submenu's cached bounds
  // without intersecting the visible root menu (submenus can overlap the root
  // menu's border by a few pixels).
  const int prompt_x = std::max(nested_bounds.x(), root_bounds.right() + 5);
  gfx::Rect prompt_bounds(prompt_x, nested_bounds.y(),
                          std::max(10, nested_bounds.right() - prompt_x),
                          nested_bounds.height());
  ASSERT_FALSE(root_bounds.Intersects(prompt_bounds));
  ASSERT_TRUE(nested_bounds.Intersects(prompt_bounds));

  nested_submenu->Hide();
  ASSERT_FALSE(nested_submenu->IsShowing());
  ASSERT_TRUE(nested_submenu->host());

  // Add a permission prompt over the hidden submenu's cached bounds (outside
  // the root menu). The visible root menu should remain open while the nested
  // submenu is hidden.
  manager->set_view_factory_for_testing(base::BindLambdaForTesting(
      [prompt_bounds](content::WebContents*,
                      permissions::PermissionPrompt::Delegate*)
          -> std::unique_ptr<permissions::PermissionPrompt> {
        return std::make_unique<TestPermissionPrompt>(prompt_bounds);
      }));

  auto request = std::make_unique<permissions::MockPermissionRequest>(
      GURL("https://example.com"), permissions::RequestType::kGeolocation);
  manager->AddRequest(&GetPrimaryMainFrame(), std::move(request));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return manager->IsRequestInProgress(); }));
  ASSERT_TRUE(web_contents->IsShowingContextMenu());

  // Reopening the hidden submenu at the same cached bounds must not crash and
  // must cancel the menu via OnWidgetVisibilityChanged() -> PostCancel().
  controller->SelectItemAndOpenSubmenu(submenu_item);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !web_contents->IsShowingContextMenu(); }));
}

IN_PROC_BROWSER_TEST_F(RenderViewContextMenuViewsBrowserTest,
                       ClosesOpenMenuWhenDelayedPermissionPromptShown) {
  content::WebContents* web_contents = GetActiveWebContents();
  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents);
  ASSERT_TRUE(manager);

  content::ContextMenuParams params;
  params.x = 10;
  params.y = 10;
  params.page_url = GURL("https://example.com/");
  std::unique_ptr<RenderViewContextMenuViews> menu =
      RenderViewContextMenuViews::Create(
          GetPrimaryMainFrame(), params,
          /*is_paste_enabled=*/false,
          /*is_paste_and_match_style_enabled=*/false);
  menu->Init();
  menu->Show();
  ASSERT_TRUE(web_contents->IsShowingContextMenu());

  // Simulate PermissionPromptChip: OnPromptAdded() fires before the bubble
  // exists, so GetViewBoundsInScreen() initially returns std::nullopt.
  TestPermissionPrompt* prompt_ptr = nullptr;
  base::ScopedClosureRunner reset_view_factory(base::BindOnce(
      [](permissions::PermissionRequestManager* manager) {
        manager->set_view_factory_for_testing(base::BindRepeating(
            [](content::WebContents*, permissions::PermissionPrompt::Delegate*)
                -> std::unique_ptr<permissions::PermissionPrompt> {
              return nullptr;
            }));
      },
      manager));
  manager->set_view_factory_for_testing(base::BindLambdaForTesting(
      [&prompt_ptr](content::WebContents*,
                    permissions::PermissionPrompt::Delegate*)
          -> std::unique_ptr<permissions::PermissionPrompt> {
        auto prompt = std::make_unique<TestPermissionPrompt>(std::nullopt);
        prompt_ptr = prompt.get();
        return prompt;
      }));

  auto request = std::make_unique<permissions::MockPermissionRequest>(
      GURL("https://example.com"), permissions::RequestType::kGeolocation);
  manager->AddRequest(&GetPrimaryMainFrame(), std::move(request));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return manager->IsRequestInProgress(); }));
  ASSERT_TRUE(prompt_ptr);
  EXPECT_TRUE(web_contents->IsShowingContextMenu());

  // Once the delayed bubble actually shows and notifies
  // PermissionPromptObserver, the overlapping open context menu must close.
  gfx::Rect container_bounds = web_contents->GetContainerBounds();
  gfx::Rect prompt_bounds(container_bounds.x() + 20, container_bounds.y() + 20,
                          200, 100);
  prompt_ptr->set_bounds_in_screen(prompt_bounds);
  permissions::PermissionPromptObserver* prompt_observer =
      permissions::PermissionPromptObserver::FromWebContents(web_contents);
  ASSERT_TRUE(prompt_observer);
  prompt_observer->NotifyPermissionPromptChanged(/*is_showing=*/true,
                                                 prompt_bounds.size());

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !web_contents->IsShowingContextMenu(); }));
}

}  // namespace

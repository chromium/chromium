// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/extensions/extensions_toolbar_desktop.h"

#include <algorithm>
#include <optional>
#include <string>

#include "base/auto_reset.h"
#include "base/command_line.h"
#include "base/json/values_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/blocked_action_waiter.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/extensions/extension_action_runner.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_context_menu_model.h"
#include "chrome/browser/extensions/extension_service.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/extension_uninstall_dialog.h"
#include "chrome/browser/extensions/extension_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/extensions/extension_install_ui.h"
#include "chrome/browser/ui/extensions/extension_post_install_dialog.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/toolbar_action_view_model.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/controls/hover_button.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_coordinator.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_entry_view.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_main_page_view.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_site_permissions_page_view.h"
#include "chrome/browser/ui/views/extensions/extensions_request_access_button.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_button.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_interactive_uitest.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_extensions_container.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/strings/grit/components_strings.h"
#include "components/user_education/common/user_education_features.h"
#include "components/user_education/views/help_bubble_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "extensions/browser/disable_reason.h"
#include "extensions/browser/extension_host_test_helper.h"
#include "extensions/browser/extension_pref_names.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/host_access_request_helper.h"
#include "extensions/browser/permissions/scripting_permissions_modifier.h"
#include "extensions/browser/permissions_manager.h"
#include "extensions/browser/process_manager.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/browser/uninstall_reason.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/mojom/manifest.mojom-shared.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/test_extension_dir.h"
#include "net/dns/mock_host_resolver.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/animating_layout_manager_test_util.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/views_switches.h"
#include "ui/views/widget/widget.h"
#include "ui/webui/tracked_element/tracked_element_web_ui.h"
#include "url/origin.h"

namespace {

using ScriptingPermissionsModifier = extensions::ScriptingPermissionsModifier;
using PermissionsManager = extensions::PermissionsManager;

constexpr char kInjectionSucceededMessage[] = "injection succeeded";
constexpr char kTargetSitePermissionsButtonName[] =
    "TargetSitePermissionsButton";

views::Widget* CreateBubble(views::View* anchor_point) {
  std::unique_ptr<ui::DialogModel> dialog_model =
      ui::DialogModel::Builder().SetTitle(u"Title").Build();
  auto bubble = std::make_unique<views::BubbleDialogModelHost>(
      std::move(dialog_model), anchor_point, views::BubbleBorder::TOP_RIGHT);

  return views::BubbleDialogDelegate::CreateBubbleDeprecated(
      std::move(bubble), views::Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET);
}

}  // namespace

using UserSiteAccess = extensions::PermissionsManager::UserSiteAccess;
using SiteInteraction = extensions::SitePermissionsHelper::SiteInteraction;

class ExtensionsToolbarDesktopUITest : public ExtensionsToolbarUITest {
 public:
  enum class ExtensionRemovalMethod {
    kDisable,
    kUninstall,
    kBlocklist,
    kTerminate,
  };

  ExtensionsToolbarDesktopUITest()
      : ExtensionsToolbarDesktopUITest(std::vector<base::test::FeatureRef>{},
                                       std::vector<base::test::FeatureRef>{}) {}
  ExtensionsToolbarDesktopUITest(
      std::vector<base::test::FeatureRef> enabled_features,
      std::vector<base::test::FeatureRef> disabled_features) {
    disabled_features.push_back(features::kExtensionsPinnedByDefault);
    disabled_features.push_back(features::kWebUIExtensionsContainer);
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }
  ExtensionsToolbarDesktopUITest(const ExtensionsToolbarDesktopUITest&) =
      delete;
  ExtensionsToolbarDesktopUITest& operator=(
      const ExtensionsToolbarDesktopUITest&) = delete;
  ~ExtensionsToolbarDesktopUITest() override = default;

  void SetUpOnMainThread() override {
    ExtensionsToolbarUITest::SetUpOnMainThread();
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        views::switches::kDisableInputEventActivationProtectionForTesting);
    // InProcessBrowserTest will create the browser and request the hosting
    // NativeWidget's window activate. However, the NativeWidget's window can
    // resolve this activation request asynchronously. Showing the extension
    // popup is also done asynchronously.
    // Extension popups will close their bubble Widget if the hosting window
    // receives activation. If we do not wait for the activation first this
    // results in a race condition whereby if the bubble is created first it is
    // immediately closed when the activation event is propagated. Thus ensure
    // we first wait for the browser window activation here.
    ui_test_utils::BrowserActivationWaiter(browser()).WaitForActivation();
  }

  void ClickOnAction(ToolbarActionView* action) {
    ui::MouseEvent click_down_event(ui::EventType::kMousePressed, gfx::Point(),
                                    gfx::Point(), base::TimeTicks(),
                                    ui::EF_LEFT_MOUSE_BUTTON, 0);
    ui::MouseEvent click_up_event(ui::EventType::kMouseReleased, gfx::Point(),
                                  gfx::Point(), base::TimeTicks(),
                                  ui::EF_LEFT_MOUSE_BUTTON, 0);
    action->OnMouseEvent(&click_down_event);
    action->OnMouseEvent(&click_up_event);
  }

  void ShowUi(const std::string& name) override { NOTREACHED(); }

  void RemoveExtension(ExtensionRemovalMethod method,
                       const std::string& extension_id) {
    extensions::ExtensionService* const extension_service =
        extensions::ExtensionSystem::Get(browser()->GetProfile())
            ->extension_service();
    extensions::ExtensionRegistrar* const registrar =
        extensions::ExtensionRegistrar::Get(browser()->GetProfile());
    switch (method) {
      case ExtensionRemovalMethod::kDisable:
        registrar->DisableExtension(
            extension_id, {extensions::disable_reason::DISABLE_USER_ACTION});
        break;
      case ExtensionRemovalMethod::kUninstall:
        registrar->UninstallExtension(
            extension_id, extensions::UNINSTALL_REASON_FOR_TESTING, nullptr);
        break;
      case ExtensionRemovalMethod::kBlocklist:
        extension_service->BlocklistExtensionForTest(extension_id);
        break;
      case ExtensionRemovalMethod::kTerminate:
        registrar->TerminateExtension(extension_id);
        break;
    }

    // Removing an extension can result in the container changing visibility.
    // Allow it to finish laying out appropriately.
    auto* container = GetExtensionsToolbarDesktop();
    container->GetWidget()->LayoutRootViewIfNecessary();
  }

  void VerifyContainerVisibility(ExtensionRemovalMethod method,
                                 bool expected_visibility) {
    // An empty container should not be shown.
    EXPECT_FALSE(GetExtensionsToolbarDesktop()->GetVisible());

    // Loading the first extension should show the button (and container).
    LoadTestExtension("extensions/uitest/long_name");
    EXPECT_TRUE(GetExtensionsToolbarDesktop()->IsDrawn());

    // Add another extension so we can make sure that removing some don't change
    // the visibility.
    LoadTestExtension("extensions/uitest/window_open");

    // Remove 1/2 extensions, should still be drawn.
    RemoveExtension(method, extensions()[0]->id());
    EXPECT_TRUE(GetExtensionsToolbarDesktop()->IsDrawn());

    // Removing the last extension. All actions now have the same state.
    RemoveExtension(method, extensions()[1]->id());

    // Container should remain visible during the removal animation.
    EXPECT_TRUE(GetExtensionsToolbarDesktop()->IsDrawn());
    views::test::WaitForAnimatingLayoutManager(GetExtensionsToolbarDesktop());
    EXPECT_EQ(expected_visibility, GetExtensionsToolbarDesktop()->IsDrawn());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// TODO(devlin): There are probably some tests from
// ExtensionsMenuViewInteractiveUITest that should move here (if they test the
// toolbar container more than the menu).

// Tests that invocation metrics are properly recorded when triggering
// extensions from the toolbar.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopUITest, InvocationMetrics) {
  base::HistogramTester histogram_tester;
  scoped_refptr<const extensions::Extension> extension =
      LoadTestExtension("extensions/uitest/extension_with_action_and_command");

  EXPECT_EQ(1u, GetToolbarActionViews().size());
  EXPECT_EQ(0u, GetVisibleToolbarActionViews().size());

  ToolbarActionsModel* const model = ToolbarActionsModel::Get(profile());
  model->SetActionVisibility(extension->id(), true);

  auto* container = GetExtensionsToolbarDesktop();
  container->GetWidget()->LayoutRootViewIfNecessary();

  ASSERT_EQ(1u, GetVisibleToolbarActionViews().size());
  ToolbarActionView* const action = GetVisibleToolbarActionViews()[0];

  constexpr char kHistogramName[] = "Extensions.Toolbar.InvocationSource";
  histogram_tester.ExpectTotalCount(kHistogramName, 0);

  // Trigger the extension by clicking on it.
  ClickOnAction(action);

  histogram_tester.ExpectTotalCount(kHistogramName, 1);
  histogram_tester.ExpectBucketCount(
      kHistogramName, ToolbarActionViewModel::InvocationSource::kToolbarButton,
      1);
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopUITest,
                       InvisibleWithoutExtension_Disable) {
  VerifyContainerVisibility(ExtensionRemovalMethod::kDisable, false);
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopUITest,
                       InvisibleWithoutExtension_Uninstall) {
  VerifyContainerVisibility(ExtensionRemovalMethod::kUninstall, false);
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopUITest,
                       InvisibleWithoutExtension_Blocklist) {
  VerifyContainerVisibility(ExtensionRemovalMethod::kBlocklist, false);
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopUITest,
                       InvisibleWithoutExtension_Terminate) {
  // TODO(pbos): Keep the container visible when extensions are terminated
  // (crash). This lets users find and restart them. Then update this test
  // expectation to be kept visible by terminated extensions. Also update the
  // test name to reflect that the container should be visible with only
  // terminated extensions.
  VerifyContainerVisibility(ExtensionRemovalMethod::kTerminate, false);
}

// Tests that clicking on a second extension action will close a first if its
// popup was open.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopUITest,
                       ClickingOnASecondActionClosesTheFirst) {
  std::vector<extensions::TestExtensionDir> test_dirs;
  auto load_extension = [&](const char* extension_name) {
    constexpr char kManifestTemplate[] =
        R"({
             "name": "%s",
             "manifest_version": 3,
             "action": { "default_popup": "popup.html" },
             "version": "0.1"
           })";
    constexpr char kPopupHtml[] =
        R"(<html><script src="popup.js"></script></html>)";
    constexpr char kPopupJsTemplate[] =
        R"(chrome.test.sendMessage('%s popup opened');)";

    extensions::TestExtensionDir test_dir;
    test_dir.WriteManifest(
        base::StringPrintf(kManifestTemplate, extension_name));
    test_dir.WriteFile(FILE_PATH_LITERAL("popup.html"), kPopupHtml);
    test_dir.WriteFile(FILE_PATH_LITERAL("popup.js"),
                       base::StringPrintf(kPopupJsTemplate, extension_name));
    scoped_refptr<const extensions::Extension> extension =
        extensions::ChromeTestExtensionLoader(browser()->GetProfile())
            .LoadExtension(test_dir.UnpackedPath());
    test_dirs.push_back(std::move(test_dir));
    return extension;
  };

  // Load up a couple extensions with actions in the toolbar.
  scoped_refptr<const extensions::Extension> alpha = load_extension("alpha");
  ASSERT_TRUE(alpha);
  scoped_refptr<const extensions::Extension> beta = load_extension("beta");
  ASSERT_TRUE(beta);

  // Pin each to the toolbar, and grab their views.
  ToolbarActionsModel* const model = ToolbarActionsModel::Get(profile());
  model->SetActionVisibility(alpha->id(), true);
  model->SetActionVisibility(beta->id(), true);

  auto* container = GetExtensionsToolbarDesktop();
  container->GetWidget()->LayoutRootViewIfNecessary();

  auto toolbar_views = GetVisibleToolbarActionViews();
  ASSERT_EQ(2u, toolbar_views.size());

  ToolbarActionView* const alpha_action = toolbar_views[0];
  EXPECT_EQ(alpha->id(), alpha_action->view_model()->GetId());
  ToolbarActionView* const beta_action = toolbar_views[1];
  EXPECT_EQ(beta->id(), beta_action->view_model()->GetId());

  extensions::ProcessManager* const process_manager =
      extensions::ProcessManager::Get(profile());

  // To start, neither extensions should have any render frames (which here
  // equates to no open popus).
  EXPECT_EQ(
      0u, process_manager->GetRenderFrameHostsForExtension(alpha->id()).size());
  EXPECT_EQ(
      0u, process_manager->GetRenderFrameHostsForExtension(beta->id()).size());

  {
    // Click on Alpha and wait for it to open the popup.
    ExtensionTestMessageListener listener("alpha popup opened");
    ClickOnAction(alpha_action);
    EXPECT_TRUE(listener.WaitUntilSatisfied());
  }

  // Verify that Alpha (and only Alpha) has an active frame (i.e., popup).
  ASSERT_EQ(
      1u, process_manager->GetRenderFrameHostsForExtension(alpha->id()).size());
  EXPECT_EQ(
      0u, process_manager->GetRenderFrameHostsForExtension(beta->id()).size());
  // And confirm this matches the underlying controller's state.
  EXPECT_TRUE(alpha_action->view_model()->IsShowingPopup());
  EXPECT_FALSE(beta_action->view_model()->IsShowingPopup());

  {
    // Click on Beta. This should result in Beta's popup opening and Alpha's
    // closing.
    content::RenderFrameHost* const popup_frame =
        *process_manager->GetRenderFrameHostsForExtension(alpha->id()).begin();
    content::WebContentsDestroyedWatcher popup_destroyed(
        content::WebContents::FromRenderFrameHost(popup_frame));
    ExtensionTestMessageListener listener("beta popup opened");
    ClickOnAction(beta_action);
    EXPECT_TRUE(listener.WaitUntilSatisfied());
    popup_destroyed.Wait();
  }

  // Beta (and only Beta) should have an active popup.
  EXPECT_EQ(
      0u, process_manager->GetRenderFrameHostsForExtension(alpha->id()).size());
  ASSERT_EQ(
      1u, process_manager->GetRenderFrameHostsForExtension(beta->id()).size());
  EXPECT_FALSE(alpha_action->view_model()->IsShowingPopup());
  EXPECT_TRUE(beta_action->view_model()->IsShowingPopup());
}

// Tests that clicking an extension toolbar icon when the popup is open closes
// the popup.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopUITest,
                       DoubleClickToolbarActionToClose) {
  scoped_refptr<const extensions::Extension> extension =
      LoadTestExtension("extensions/ui/browser_action_popup");
  ASSERT_TRUE(extension);

  ToolbarActionsModel* const toolbar_model =
      ToolbarActionsModel::Get(profile());
  toolbar_model->SetActionVisibility(extension->id(), true);
  EXPECT_TRUE(toolbar_model->IsActionPinned(extension->id()));

  ExtensionsToolbarDesktop* const container = GetExtensionsToolbarDesktop();
  views::test::WaitForAnimatingLayoutManager(container);

  EXPECT_TRUE(container->IsActionVisibleOnToolbar(extension->id()));
  ToolbarActionView* const action_view =
      container->GetViewForId(extension->id());
  EXPECT_TRUE(action_view->GetVisible());

  ExtensionTestMessageListener listener("Popup opened");
  EXPECT_TRUE(ui_test_utils::SendMouseMoveSync(
      ui_test_utils::GetCenterInScreenCoordinates(action_view)));
  EXPECT_TRUE(ui_controls::SendMouseClick(ui_controls::LEFT));
  EXPECT_TRUE(listener.WaitUntilSatisfied());
  ToolbarActionViewModel* const view_model =
      container->GetToolbarViewModel()->GetActionForId(extension->id());
  EXPECT_TRUE(view_model->IsShowingPopup());
  EXPECT_EQ(view_model, container->popup_owner_for_testing());

  extensions::ExtensionHostTestHelper host_helper(profile(), extension->id());
  EXPECT_TRUE(
      ui_test_utils::SendMouseEventsSync(ui_controls::LEFT, ui_controls::DOWN));
  host_helper.WaitForHostDestroyed();

  EXPECT_FALSE(view_model->IsShowingPopup());
  EXPECT_EQ(nullptr, container->popup_owner_for_testing());

  // Releasing the mouse shouldn't result in the popup being shown again.
  EXPECT_TRUE(
      ui_test_utils::SendMouseEventsSync(ui_controls::LEFT, ui_controls::UP));
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(view_model->IsShowingPopup());
  EXPECT_EQ(nullptr, container->popup_owner_for_testing());
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopUITest,
                       ShowWidgetForExtension_Pinned) {
  scoped_refptr<const extensions::Extension> extension =
      LoadTestExtension("extensions/simple_with_popup");
  ASSERT_TRUE(extension);

  ExtensionsToolbarDesktop* const container = GetExtensionsToolbarDesktop();

  ToolbarActionsModel* const model = ToolbarActionsModel::Get(profile());
  model->SetActionVisibility(extension->id(), true);
  container->GetWidget()->LayoutRootViewIfNecessary();

  auto visible_actions = GetVisibleToolbarActionViews();
  ASSERT_EQ(1u, visible_actions.size());
  EXPECT_EQ(extension->id(), visible_actions[0]->view_model()->GetId());

  views::Widget* bubble = CreateBubble(container->GetExtensionsButton());
  container->ShowWidgetForExtension(bubble, extension->id());

  views::Widget* const bubble_widget =
      container->GetAnchoredWidgetForExtensionForTesting(extension->id());
  ASSERT_TRUE(bubble_widget);
  views::test::WidgetVisibleWaiter(bubble_widget).Wait();

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);
  destroyed_waiter.Wait();

  EXPECT_TRUE(container->IsActionVisibleOnToolbar(extension->id()));
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopUITest,
                       ShowWidgetForExtension_Unpinned) {
  scoped_refptr<const extensions::Extension> extension =
      LoadTestExtension("extensions/simple_with_popup");
  ASSERT_TRUE(extension);

  ExtensionsToolbarDesktop* const container = GetExtensionsToolbarDesktop();

  EXPECT_EQ(0u, GetVisibleToolbarActionViews().size());

  views::Widget* bubble = CreateBubble(container->GetExtensionsButton());
  container->ShowWidgetForExtension(bubble, extension->id());

  views::Widget* const bubble_widget =
      container->GetAnchoredWidgetForExtensionForTesting(extension->id());
  ASSERT_TRUE(bubble_widget);
  views::test::WidgetVisibleWaiter(bubble_widget).Wait();

  EXPECT_TRUE(container->IsActionVisibleOnToolbar(extension->id()));

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);
  destroyed_waiter.Wait();

  EXPECT_FALSE(container->IsActionVisibleOnToolbar(extension->id()));
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopUITest,
                       ShowWidgetForExtension_NoAction) {
  scoped_refptr<const extensions::Extension> extension =
      LoadTestExtension("extensions/simple_with_popup");
  ASSERT_TRUE(extension);

  // Disable the extension. Disabled extensions don't display in the toolbar.
  extensions::ExtensionRegistrar::Get(profile())->DisableExtension(
      extension->id(), {extensions::disable_reason::DISABLE_USER_ACTION});

  ExtensionsToolbarDesktop* const container = GetExtensionsToolbarDesktop();
  EXPECT_FALSE(
      container->GetToolbarViewModel()->GetActionForId(extension->id()));

  EXPECT_EQ(0u, GetVisibleToolbarActionViews().size());

  views::Widget* bubble = CreateBubble(container->GetExtensionsButton());
  container->ShowWidgetForExtension(bubble, extension->id());

  views::Widget* const bubble_widget =
      container->GetAnchoredWidgetForExtensionForTesting(extension->id());
  ASSERT_TRUE(bubble_widget);
  views::test::WidgetVisibleWaiter(bubble_widget).Wait();

  EXPECT_EQ(0u, GetVisibleToolbarActionViews().size());

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);
  destroyed_waiter.Wait();
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopUITest,
                       UninstallExtensionWithActivelyShownWidget) {
  scoped_refptr<const extensions::Extension> extension =
      LoadTestExtension("extensions/simple_with_popup");
  ASSERT_TRUE(extension);

  ExtensionsToolbarDesktop* const container = GetExtensionsToolbarDesktop();

  ToolbarActionsModel* const model = ToolbarActionsModel::Get(profile());
  model->SetActionVisibility(extension->id(), true);
  container->GetWidget()->LayoutRootViewIfNecessary();

  auto visible_actions = GetVisibleToolbarActionViews();
  ASSERT_EQ(1u, visible_actions.size());
  EXPECT_EQ(extension->id(), visible_actions[0]->view_model()->GetId());

  views::Widget* bubble = CreateBubble(container->GetExtensionsButton());
  container->ShowWidgetForExtension(bubble, extension->id());

  views::Widget* const bubble_widget =
      container->GetAnchoredWidgetForExtensionForTesting(extension->id());
  ASSERT_TRUE(bubble_widget);
  views::test::WidgetVisibleWaiter(bubble_widget).Wait();

  extensions::ExtensionRegistrar::Get(profile())->UninstallExtension(
      extension->id(), extensions::UNINSTALL_REASON_FOR_TESTING, nullptr);

  EXPECT_EQ(0u, GetVisibleToolbarActionViews().size());
  EXPECT_FALSE(
      container->GetToolbarViewModel()->GetActionForId(extension->id()));

  // TODO(devlin): When the extension is removed, we don't currently remove any
  // widgets associated with it. This test ensures we don't crash (yay!), but we
  // should very likely close the bubble as well. I wouldn't be surprised if
  // some bubble handlers don't expect the extension to be gone.
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
  destroyed_waiter.Wait();
}

// Verifies that dragging extension icons is disabled in incognito windows.
// https://crbug.com/40763731.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopUITest,
                       IncognitoDraggingIsDisabled) {
  // Load an extension, pin it, and enable it in incognito.
  scoped_refptr<const extensions::Extension> extension =
      LoadTestExtension("extensions/simple_with_popup");
  ASSERT_TRUE(extension);

  ToolbarActionsModel* const toolbar_model =
      ToolbarActionsModel::Get(profile());
  toolbar_model->SetActionVisibility(extension->id(), true);

  {
    extensions::TestExtensionRegistryObserver observer(
        extensions::ExtensionRegistry::Get(profile()), extension->id());
    extensions::util::SetIsIncognitoEnabled(extension->id(), profile(), true);
    ASSERT_TRUE(observer.WaitForExtensionLoaded());
  }

  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();

  views::test::WaitForAnimatingLayoutManager(GetExtensionsToolbarDesktop());
  views::test::WaitForAnimatingLayoutManager(
      GetExtensionsToolbarDesktopForBrowser(incognito_browser));

  // Verify the extension has a (visible) action for both the incognito and
  // on-the-record browser.
  std::vector<ToolbarActionView*> on_the_record_views = GetToolbarActionViews();
  ASSERT_EQ(1u, on_the_record_views.size());
  ToolbarActionView* on_the_record_view = on_the_record_views[0];
  EXPECT_EQ(extension->id(), on_the_record_view->view_model()->GetId());
  EXPECT_TRUE(on_the_record_view->GetVisible());

  std::vector<ToolbarActionView*> incognito_views =
      GetToolbarActionViewsForBrowser(incognito_browser);
  ASSERT_EQ(1u, incognito_views.size());
  ToolbarActionView* incognito_view = incognito_views[0];
  EXPECT_EQ(extension->id(), incognito_view->view_model()->GetId());
  EXPECT_TRUE(incognito_view->GetVisible());

  // Dragging should be enabled for the on-the-record view, but not the
  // incognito view.
  EXPECT_EQ(ui::DragDropTypes::DRAG_MOVE,
            on_the_record_view->GetDragOperationsForTest(gfx::Point()));
  EXPECT_EQ(ui::DragDropTypes::DRAG_NONE,
            incognito_view->GetDragOperationsForTest(gfx::Point()));

  // The two views should have the same notifiable event. This is important to
  // test, since it can be dependent on draggability.
  EXPECT_EQ(on_the_record_view->button_controller()->notify_action(),
            incognito_view->button_controller()->notify_action());
}

// Tests unloading an extension while the action is being slid out prior to the
// popup being shown. Regression test for https://crbug.com/40853587.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopUITest,
                       UnloadingExtensionWhileAboutToShowPopup) {
  // Load an extension.
  scoped_refptr<const extensions::Extension> extension =
      LoadTestExtension("extensions/simple_with_popup");
  ASSERT_TRUE(extension);

  // It should be unpinned.
  ExtensionsToolbarDesktop* const container = GetExtensionsToolbarDesktop();
  EXPECT_FALSE(container->IsActionVisibleOnToolbar(extension->id()));

  // Execute the action, which results in the extension sliding out while we
  // get ready to show the popup.
  ToolbarActionViewModel* const view_model =
      container->GetToolbarViewModel()->GetActionForId(extension->id());
  view_model->ExecuteUserAction(
      ToolbarActionViewModel::InvocationSource::kMenuEntry);

  // Unload the extension (before the popup is ready). This results in the
  // toolbar action being removed. The pending popup will never be shown. This
  // shouldn't crash.
  RemoveExtension(ExtensionRemovalMethod::kDisable, extension->id());

  EXPECT_EQ(nullptr,
            container->GetToolbarViewModel()->GetActionForId(extension->id()));
}

namespace {

class IncognitoExtensionsToolbarDesktopUITest
    : public ExtensionsToolbarDesktopUITest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ExtensionsToolbarDesktopUITest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kIncognito);
  }
};

}  // namespace

// Tests that first loading an extension action in an incognito profile, then
// removing the incognito profile and using the extension action in a normal
// profile doesn't crash.
// Regression test for crbug.com/40085916.
IN_PROC_BROWSER_TEST_F(IncognitoExtensionsToolbarDesktopUITest,
                       TestExtensionFirstLoadedInIncognitoMode) {
  EXPECT_TRUE(browser()->GetProfile()->IsOffTheRecord());

  scoped_refptr<const extensions::Extension> extension =
      LoadTestExtension("extensions/api_test/browser_action_with_icon",
                        /*allow_incognito=*/true);
  ASSERT_TRUE(extension);
  BrowserWindowInterface* second_browser =
      CreateBrowser(profile()->GetOriginalProfile());
  EXPECT_FALSE(second_browser->GetProfile()->IsOffTheRecord());

  CloseBrowserSynchronously(browser());

  std::vector<ToolbarActionView*> extension_views =
      GetToolbarActionViewsForBrowser(second_browser);
  ASSERT_EQ(1u, extension_views.size());

  gfx::ImageSkia icon = extension_views[0]->GetIconForTest();
  // Force the image to try and load a representation.
  icon.GetRepresentation(2.0);
}

class ExtensionsToolbarRuntimeHostPermissionsBrowserTest
    : public ExtensionsToolbarDesktopUITest,
      public testing::WithParamInterface<bool> {
 public:
  enum class ContentScriptRunLocation {
    DOCUMENT_START,
    DOCUMENT_IDLE,
  };

  ExtensionsToolbarRuntimeHostPermissionsBrowserTest() {
    scoped_feature_list_.InitWithFeatureState(
        extensions_features::kExtensionsMenuAccessControl, GetParam());
  }
  ExtensionsToolbarRuntimeHostPermissionsBrowserTest(
      const ExtensionsToolbarRuntimeHostPermissionsBrowserTest&) = delete;
  ExtensionsToolbarRuntimeHostPermissionsBrowserTest& operator=(
      const ExtensionsToolbarRuntimeHostPermissionsBrowserTest&) = delete;
  ~ExtensionsToolbarRuntimeHostPermissionsBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ExtensionsToolbarDesktopUITest::SetUpOnMainThread();

    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void LoadAllUrlsExtension(ContentScriptRunLocation run_location) {
    std::string run_location_str;
    switch (run_location) {
      case ContentScriptRunLocation::DOCUMENT_START:
        run_location_str = "document_start";
        break;
      case ContentScriptRunLocation::DOCUMENT_IDLE:
        run_location_str = "document_idle";
        break;
    }
    extension_dir_.WriteManifest(base::StringPrintf(R"({
             "name": "All Urls Extension",
             "description": "Runs a content script everywhere",
             "manifest_version": 2,
             "version": "0.1",
             "content_scripts": [{
               "matches": ["<all_urls>"],
               "js": ["script.js"],
               "run_at": "%s"
             }]
           })",
                                                    run_location_str.c_str()));
    extension_dir_.WriteFile(
        FILE_PATH_LITERAL("script.js"),
        base::StringPrintf("chrome.test.sendMessage('%s');",
                           kInjectionSucceededMessage));

    extension_ = extensions::ChromeTestExtensionLoader(profile()).LoadExtension(
        extension_dir_.UnpackedPath());
    ASSERT_TRUE(extension_);
    AppendExtension(extension_);
    extensions::ScriptingPermissionsModifier(profile(), extension_)
        .SetWithholdHostPermissions(true);
  }

  const extensions::Extension* extension() const { return extension_.get(); }

  extensions::ExtensionContextMenuModel* GetExtensionContextMenu() {
    ToolbarActionViewModel* const model =
        GetExtensionsToolbarDesktop()->GetToolbarViewModel()->GetActionForId(
            extension_->id());
    return static_cast<extensions::ExtensionContextMenuModel*>(
        model->GetContextMenu(extensions::ExtensionContextMenuModel::
                                  ContextMenuSource::kToolbarAction));
  }

  std::u16string GetActionTooltip() {
    return GetExtensionsToolbarDesktop()
        ->GetViewForId(extension_->id())
        ->GetTooltipText();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;

  extensions::TestExtensionDir extension_dir_;
  scoped_refptr<const extensions::Extension> extension_;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    ExtensionsToolbarRuntimeHostPermissionsBrowserTest,
    // False disables kExtensionsMenuAccessControl feature, true enables it.
    testing::Bool(),
    [](const testing::TestParamInfo<
        ExtensionsToolbarRuntimeHostPermissionsBrowserTest::ParamType>& info) {
      return info.param ? "ExtensionsMenuAccessControlFeatureEnabled"
                        : "ExtensionsMenuAccessControlFeatureDisabled";
    });

// Tests page access modifications through the context menu which require a page
// refresh.
IN_PROC_BROWSER_TEST_P(ExtensionsToolbarRuntimeHostPermissionsBrowserTest,
                       ContextMenuPageAccess_RefreshRequired) {
  LoadAllUrlsExtension(ContentScriptRunLocation::DOCUMENT_START);

  // When feature is enabled, tooltip is empty since a hover card is shown
  // instead. Testing for the hover card is done separately.
  bool feature_enabled = GetParam();
  std::u16string tooltip_wants_access =
      feature_enabled
          ? std::u16string()
          : base::JoinString({u"All Urls Extension",
                              l10n_util::GetStringUTF16(
                                  IDS_EXTENSIONS_WANTS_ACCESS_TO_SITE)},
                             u"\n");
  std::u16string tooltip_has_access =
      feature_enabled
          ? std::u16string()
          : base::JoinString(
                {u"All Urls Extension",
                 l10n_util::GetStringUTF16(IDS_EXTENSIONS_HAS_ACCESS_TO_SITE)},
                u"\n");

  ExtensionTestMessageListener injection_listener(kInjectionSucceededMessage);
  injection_listener.set_extension_id(extension()->id());

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  extensions::ExtensionActionRunner* runner =
      extensions::ExtensionActionRunner::GetForWebContents(web_contents);
  extensions::PermissionsManager* permissions_manager =
      extensions::PermissionsManager::Get(profile());

  // Navigate to urlA. The extension should have withheld access.
  GURL urlA = embedded_test_server()->GetURL("example.com", "/title1.html");
  {
    content::TestNavigationObserver observer(web_contents);
    extensions::BlockedActionWaiter blocked_action_waiter(runner);
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), urlA));
    EXPECT_TRUE(observer.last_navigation_succeeded());

    blocked_action_waiter.Wait();
    EXPECT_TRUE(runner->WantsToRun(extension()));
    EXPECT_FALSE(
        permissions_manager->HasGrantedHostPermission(*extension(), urlA));
    EXPECT_EQ(tooltip_wants_access, GetActionTooltip());
    EXPECT_FALSE(injection_listener.was_satisfied());
  }

  {
    // Open the extension's context menu.
    extensions::ExtensionContextMenuModel* extension_menu =
        GetExtensionContextMenu();
    ASSERT_TRUE(extension_menu);

    // Allow the extension to run on this site. This should show a refresh page
    // bubble. Accept the bubble.
    content::TestNavigationObserver observer(web_contents);
    auto reload_page_dialog_reset =
        extensions::ReloadPageDialogController::AcceptDialogForTesting(true);
    extension_menu->ExecuteCommand(
        extensions::ExtensionContextMenuModel::PAGE_ACCESS_RUN_ON_SITE,
        /*event_flags=*/0);
    observer.WaitForNavigationFinished();
    EXPECT_TRUE(observer.last_navigation_succeeded());

    // The extension should have injected and the extension should no longer
    // want to run.
    ASSERT_TRUE(injection_listener.WaitUntilSatisfied());
    injection_listener.Reset();
    EXPECT_FALSE(runner->WantsToRun(extension()));
    EXPECT_TRUE(
        permissions_manager->HasGrantedHostPermission(*extension(), urlA));
    EXPECT_EQ(tooltip_has_access, GetActionTooltip());
  }

  // Now navigate to a different host. The extension should have blocked
  // actions.
  GURL urlB = embedded_test_server()->GetURL("abc.com", "/title1.html");
  {
    content::TestNavigationObserver observer(web_contents);
    extensions::BlockedActionWaiter blocked_action_waiter(runner);
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), urlB));
    EXPECT_TRUE(observer.last_navigation_succeeded());

    blocked_action_waiter.Wait();
    EXPECT_TRUE(runner->WantsToRun(extension()));
    EXPECT_FALSE(
        permissions_manager->HasGrantedHostPermission(*extension(), urlB));
    EXPECT_EQ(tooltip_wants_access, GetActionTooltip());
    EXPECT_FALSE(injection_listener.was_satisfied());
  }

  {
    // Re open the menu again, since the menu contents don't update dynamically.
    extensions::ExtensionContextMenuModel* extension_menu =
        GetExtensionContextMenu();
    ASSERT_TRUE(extension_menu);

    // Allow the extension to run on all sites this time. This should again show
    // a refresh bubble. Dismiss it.
    auto reload_page_dialog_reset =
        extensions::ReloadPageDialogController::AcceptDialogForTesting(false);
    extension_menu->ExecuteCommand(
        extensions::ExtensionContextMenuModel::PAGE_ACCESS_RUN_ON_ALL_SITES,
        /*event_flags=*/0);

    // Permissions to the extension should now be been granted, and the
    // extension should still be in wants-to-run state because we didn't refresh
    // the page.
    EXPECT_TRUE(runner->WantsToRun(extension()));
    EXPECT_TRUE(
        permissions_manager->HasGrantedHostPermission(*extension(), urlB));
    EXPECT_EQ(tooltip_wants_access, GetActionTooltip());
    EXPECT_FALSE(injection_listener.was_satisfied());
  }
}

// Tests page access modifications through the context menu which don't require
// a page refresh.
IN_PROC_BROWSER_TEST_P(ExtensionsToolbarRuntimeHostPermissionsBrowserTest,
                       ContextMenuPageAccess_RefreshNotRequired) {
  LoadAllUrlsExtension(ContentScriptRunLocation::DOCUMENT_IDLE);

  // When feature is enabled, tooltip is empty since a hover card is shown
  // instead. Testing for the hover card is done separately.
  bool feature_enabled = GetParam();
  std::u16string tooltip_wants_access =
      feature_enabled
          ? std::u16string()
          : base::JoinString({u"All Urls Extension",
                              l10n_util::GetStringUTF16(
                                  IDS_EXTENSIONS_WANTS_ACCESS_TO_SITE)},
                             u"\n");
  std::u16string tooltip_has_access =
      feature_enabled
          ? std::u16string()
          : base::JoinString(
                {u"All Urls Extension",
                 l10n_util::GetStringUTF16(IDS_EXTENSIONS_HAS_ACCESS_TO_SITE)},
                u"\n");

  ExtensionTestMessageListener injection_listener(kInjectionSucceededMessage);
  injection_listener.set_extension_id(extension()->id());

  GURL url = embedded_test_server()->GetURL("example.com", "/title1.html");
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  extensions::ExtensionActionRunner* runner =
      extensions::ExtensionActionRunner::GetForWebContents(web_contents);
  extensions::BlockedActionWaiter blocked_action_waiter(runner);
  {
    content::TestNavigationObserver observer(web_contents);
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
    EXPECT_TRUE(observer.last_navigation_succeeded());
  }

  // Access to |url| should have been withheld.
  blocked_action_waiter.Wait();
  EXPECT_TRUE(runner->WantsToRun(extension()));
  extensions::PermissionsManager* permissions_manager =
      extensions::PermissionsManager::Get(profile());
  EXPECT_FALSE(
      permissions_manager->HasGrantedHostPermission(*extension(), url));
  EXPECT_EQ(tooltip_wants_access, GetActionTooltip());
  EXPECT_FALSE(injection_listener.was_satisfied());

  extensions::ExtensionContextMenuModel* extension_menu =
      GetExtensionContextMenu();
  ASSERT_TRUE(extension_menu);

  // Allow the extension to run on this site. Since the blocked actions don't
  // require a refresh, the permission should be granted and the page actions
  // should run.
  extension_menu->ExecuteCommand(
      extensions::ExtensionContextMenuModel::PAGE_ACCESS_RUN_ON_SITE,
      0 /* event_flags */);
  ASSERT_TRUE(injection_listener.WaitUntilSatisfied());
  EXPECT_FALSE(runner->WantsToRun(extension()));
  EXPECT_TRUE(permissions_manager->HasGrantedHostPermission(*extension(), url));
  EXPECT_EQ(tooltip_has_access, GetActionTooltip());
}

// Avoid adding test to this class. Instead, prefer using
// ExtensionsToolbarDesktopFeatureInteractiveTest that uses a better test
// framework.
// TODO(crbug.com/368205259): Migrate tests to use
// ExtensionsToolbarDesktopFeatureInteractiveTest.
class ExtensionsToolbarDesktopFeatureUITest
    : public ExtensionsToolbarDesktopUITest {
 public:
  ExtensionsToolbarDesktopFeatureUITest()
      : ExtensionsToolbarDesktopUITest(
            std::vector<base::test::FeatureRef>{
                extensions_features::kExtensionsMenuAccessControl},
            std::vector<base::test::FeatureRef>{}) {}
  ExtensionsToolbarDesktopFeatureUITest(
      const ExtensionsToolbarDesktopFeatureUITest&) = delete;
  const ExtensionsToolbarDesktopFeatureUITest& operator=(
      const ExtensionsToolbarDesktopFeatureUITest&) = delete;
  ~ExtensionsToolbarDesktopFeatureUITest() override = default;

  void SetUpOnMainThread() override {
    ExtensionsToolbarDesktopUITest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    web_contents_ = browser()->GetTabStripModel()->GetActiveWebContents();
  }

  void NavigateToUrl(const GURL& url) {
    NavigateTo(url);
    WaitForAnimation();
    GetExtensionsToolbarDesktop()->GetWidget()->LayoutRootViewIfNecessary();
  }

  ExtensionsRequestAccessButton* request_access_button() {
    return GetExtensionsToolbarDesktop()->GetRequestAccessButton();
  }

  ExtensionsToolbarButton* extensions_toolbar_button() {
    return GetExtensionsToolbarDesktop()->GetExtensionsButton();
  }

  ExtensionsMenuCoordinator* extensions_menu_coordinator() {
    return GetExtensionsToolbarDesktop()
        ->GetExtensionsMenuCoordinatorForTesting();
  }

  extensions::ExtensionContextMenuModel* GetContextMenuForExtension(
      const extensions::ExtensionId& extension_id) {
    return static_cast<extensions::ExtensionContextMenuModel*>(
        GetExtensionsToolbarDesktop()
            ->GetToolbarViewModel()
            ->GetActionForId(extension_id)
            ->GetContextMenu(extensions::ExtensionContextMenuModel::
                                 ContextMenuSource::kMenuItem));
  }

  // Returns the visible children in the order they appear on the extensions
  // toolbar container.
  std::vector<views::View*> GetVisibleChildrenInContainer() {
    std::vector<views::View*> visible_children;
    for (views::View* child : GetExtensionsToolbarDesktop()->children()) {
      if (child->GetVisible()) {
        visible_children.push_back(child);
      }
    }
    return visible_children;
  }

  content::WebContents* web_contents() { return web_contents_; }

 private:

  raw_ptr<content::WebContents, AcrossTasksDanglingUntriaged> web_contents_ =
      nullptr;
};

class ExtensionsToolbarDesktopFeatureUIReloadBubbleAcceptanceTest
    : public ExtensionsToolbarDesktopFeatureUITest,
      public testing::WithParamInterface<bool> {};

INSTANTIATE_TEST_SUITE_P(
    ,
    ExtensionsToolbarDesktopFeatureUIReloadBubbleAcceptanceTest,
    // False does not accept the refresh bubble, true accepts.
    testing::Bool(),
    [](const testing::TestParamInfo<
        ExtensionsToolbarDesktopFeatureUIReloadBubbleAcceptanceTest::ParamType>&
           info) {
      return info.param ? "ReloadBubbleAccepted" : "ReloadBubbleDismissed";
    });

// Tests that when clicking the request access button (and a refresh should be
// required to run blocked actions) it always grants site access to the
// extensions listed. Blocked actions are only run if the refresh is accepted.
IN_PROC_BROWSER_TEST_P(
    ExtensionsToolbarDesktopFeatureUIReloadBubbleAcceptanceTest,
    ClickingRequestAccessButtonRunsAction_RefreshRequired) {
  auto extensionA = InstallExtensionWithHostPermissions(
      "A Extension", "<all_urls>",
      /*content_script_run_location=*/"document_start");
  auto extensionB =
      InstallExtensionWithHostPermissions("B Extension", "http://example.com/");
  auto extensionC =
      InstallExtensionWithHostPermissions("C Extension", "<all_urls>");

  // Withheld site access for extensions A and B.
  ScriptingPermissionsModifier(profile(), extensionA)
      .SetWithholdHostPermissions(true);
  ScriptingPermissionsModifier(profile(), extensionB)
      .SetWithholdHostPermissions(true);

  // Navigate to a site where extensions A and B have withheld access.
  GURL url = embedded_test_server()->GetURL("example.com", "/title1.html");
  NavigateToUrl(url);

  // Add site access requests for extensions A and B.
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  AddHostAccessRequest(*extensionA, web_contents);
  AddHostAccessRequest(*extensionB, web_contents);
  WaitForAnimation();

  // Verify request access button is visible because extensions A and B have
  // site access requests.
  extensions::SitePermissionsHelper permissions_helper(browser()->GetProfile());
  auto* permissions_manager =
      extensions::PermissionsManager::Get(browser()->GetProfile());
  EXPECT_TRUE(request_access_button()->GetVisible());
  EXPECT_THAT(
      request_access_button()->GetExtensionIdsForTesting(),
      testing::UnorderedElementsAre(extensionA->id(), extensionB->id()));

  EXPECT_EQ(permissions_helper.GetSiteInteraction(*extensionA, web_contents),
            SiteInteraction::kWithheld);
  EXPECT_EQ(permissions_helper.GetSiteInteraction(*extensionB, web_contents),
            SiteInteraction::kWithheld);
  EXPECT_EQ(permissions_helper.GetSiteInteraction(*extensionC, web_contents),
            SiteInteraction::kGranted);
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extensionA, url),
            UserSiteAccess::kOnClick);
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extensionB, url),
            UserSiteAccess::kOnClick);
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extensionC, url),
            UserSiteAccess::kOnAllSites);

  // Don't show the confirmation since it's dependent on time, and we have other
  // tests for it.
  request_access_button()->remove_confirmation_for_testing(true);

  // Click the request access button to always grants site access. A reload
  // page dialog will appear since extension A needs a page reload to run its
  // action.
  const bool kReloadBubbleAccepted = GetParam();
  auto reload_page_dialog_reset =
      extensions::ReloadPageDialogController::AcceptDialogForTesting(
          kReloadBubbleAccepted);
  ExtensionTestMessageListener script_injection_listener("injection succeeded");
  ClickButton(request_access_button());
  WaitForAnimation();

  if (kReloadBubbleAccepted) {
    // Site interaction should change and script should be injected since
    // permission granted and page was reloaded. The request access button
    // should be hidden since we reloaded.
    EXPECT_TRUE(script_injection_listener.WaitUntilSatisfied());
    EXPECT_FALSE(request_access_button()->GetVisible());
  } else {
    // Site interaction should change but script should not be injected since
    // permission was granted but page was not reloaded. The request access
    // button should be hidden, even without a reload, because the user granted
    // access to the extensions.
    EXPECT_FALSE(request_access_button()->GetVisible());
    // TODO(crbug.com/40883928): Is there a way to confirm we didn't inject the
    // script besides reusing the
    // chrome/test/data/extensions/blocked_actions/content_scripts/ test
    // extension?
  }

  // Extension A and B should have 'granted' site interaction, since their
  // actions ran, and 'on site' site access.
  EXPECT_EQ(permissions_helper.GetSiteInteraction(*extensionA, web_contents),
            SiteInteraction::kGranted);
  EXPECT_EQ(permissions_helper.GetSiteInteraction(*extensionB, web_contents),
            SiteInteraction::kGranted);
  EXPECT_EQ(permissions_helper.GetSiteInteraction(*extensionC, web_contents),
            SiteInteraction::kGranted);
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extensionA, url),
            UserSiteAccess::kOnSite);
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extensionB, url),
            UserSiteAccess::kOnSite);
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extensionC, url),
            UserSiteAccess::kOnAllSites);
}

// Tests that the extension menu (puzzle piece menu) closes alongside the
// extensions context menu (3 dot while puzzle piece menu is open) when the side
// panel context menu item is selected.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopFeatureUITest,
                       SidePanelContextMenuItemClosesExtensionsMenu) {
  scoped_refptr<const extensions::Extension> extension =
      InstallExtension("Extension");

  EXPECT_FALSE(extensions_menu_coordinator()->IsShowing());

  ClickButton(extensions_toolbar_button());
  EXPECT_TRUE(extensions_menu_coordinator()->IsShowing());

  // Simulate selecting the "Open side panel" menu item.
  extensions::ExtensionContextMenuModel* menu =
      GetContextMenuForExtension(extension->id());
  menu->ExecuteCommand(
      extensions::ExtensionContextMenuModel::TOGGLE_SIDE_PANEL_VISIBILITY, 0);
  menu->MenuClosed(menu);

  EXPECT_FALSE(extensions_menu_coordinator()->IsShowing());
}

// Tests that clicking the request access button always grants site access to
// the extensions listed without needing a page refresh.
IN_PROC_BROWSER_TEST_F(
    ExtensionsToolbarDesktopFeatureUITest,
    ClickingRequestAccessButtonRunsAction_RefreshNotRequired) {
  constexpr char kExtensionAName[] = "A Extension";
  constexpr char kExtensionBName[] = "B Extension";
  constexpr char kExtensionCName[] = "C Extension";
  auto extensionA = InstallExtensionWithHostPermissions(
      kExtensionAName, "<all_urls>", "document_idle");
  auto extensionB = InstallExtensionWithHostPermissions(kExtensionBName,
                                                        "http://example.com/");
  auto extensionC =
      InstallExtensionWithHostPermissions(kExtensionCName, "<all_urls>");

  // Withheld site access for extensions A and B.
  ScriptingPermissionsModifier(profile(), extensionA)
      .SetWithholdHostPermissions(true);
  ScriptingPermissionsModifier(profile(), extensionB)
      .SetWithholdHostPermissions(true);

  // Navigate to a site where extensions A and B have withheld access.
  GURL url = embedded_test_server()->GetURL("example.com", "/title1.html");
  NavigateToUrl(url);

  // Add site access requests for extensions A and B.
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  AddHostAccessRequest(*extensionA, web_contents);
  AddHostAccessRequest(*extensionB, web_contents);
  WaitForAnimation();

  // Verify request access button is visible because extensions A and B have
  // site access requests.
  EXPECT_TRUE(request_access_button()->GetVisible());
  EXPECT_THAT(
      request_access_button()->GetExtensionIdsForTesting(),
      testing::UnorderedElementsAre(extensionA->id(), extensionB->id()));
  extensions::SitePermissionsHelper permissions_helper(browser()->GetProfile());
  auto* permissions_manager =
      extensions::PermissionsManager::Get(browser()->GetProfile());
  EXPECT_EQ(permissions_helper.GetSiteInteraction(*extensionA, web_contents),
            SiteInteraction::kWithheld);
  EXPECT_EQ(permissions_helper.GetSiteInteraction(*extensionB, web_contents),
            SiteInteraction::kWithheld);
  EXPECT_EQ(permissions_helper.GetSiteInteraction(*extensionC, web_contents),
            SiteInteraction::kGranted);
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extensionA, url),
            UserSiteAccess::kOnClick);
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extensionB, url),
            UserSiteAccess::kOnClick);
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extensionC, url),
            UserSiteAccess::kOnAllSites);

  // Don't show the confirmation since it's dependent on time, and we have other
  // tests for it.
  request_access_button()->remove_confirmation_for_testing(true);

  // Click the request access button to always grant site access. Since no
  // extensions need page refresh to run their actions, it immediately grants
  // access and the script is injected.
  ExtensionTestMessageListener script_injection_listener("injection succeeded");
  ClickButton(request_access_button());
  EXPECT_TRUE(script_injection_listener.WaitUntilSatisfied());
  WaitForAnimation();

  // Extension A and B should have 'granted' site interaction, since their
  // actions ran, and 'on site' site access. The request access button should be
  // hidden.
  EXPECT_FALSE(request_access_button()->GetVisible());
  EXPECT_EQ(permissions_helper.GetSiteInteraction(*extensionA, web_contents),
            SiteInteraction::kGranted);
  EXPECT_EQ(permissions_helper.GetSiteInteraction(*extensionB, web_contents),
            SiteInteraction::kGranted);
  EXPECT_EQ(permissions_helper.GetSiteInteraction(*extensionC, web_contents),
            SiteInteraction::kGranted);
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extensionA, url),
            UserSiteAccess::kOnSite);
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extensionB, url),
            UserSiteAccess::kOnSite);
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extensionC, url),
            UserSiteAccess::kOnAllSites);
}

// Tests that the request access button does not grant site access if the
// button's expected origin does not match the tab's current committed origin.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopFeatureUITest,
                       RequestAccessButton_DoesNotGrantIfOriginChanges) {
  auto extension =
      InstallExtensionWithHostPermissions("Test Extension", "<all_urls>");
  extensions::ScriptingPermissionsModifier(profile(), extension)
      .SetWithholdHostPermissions(true);

  auto* permissions_manager = extensions::PermissionsManager::Get(profile());
  auto* web_contents = browser()->tab_strip_model()->GetActiveWebContents();

  const GURL site_a_url =
      embedded_test_server()->GetURL("example.com", "/title1.html");
  NavigateToUrl(site_a_url);
  AddHostAccessRequest(*extension, web_contents);
  WaitForAnimation();

  EXPECT_TRUE(request_access_button()->GetVisible());
  EXPECT_THAT(request_access_button()->GetExtensionIdsForTesting(),
              testing::ElementsAre(extension->id()));
  const auto site_a_params = GetExtensionsToolbarDesktop()
                                 ->GetToolbarViewModel()
                                 ->GetRequestAccessButtonParams(web_contents);
  EXPECT_EQ(site_a_params.origin, url::Origin::Create(site_a_url));

  const GURL site_b_url =
      embedded_test_server()->GetURL("other.com", "/title1.html");
  NavigateToUrl(site_b_url);
  WaitForAnimation();

  // Navigation to site B reset the request access button. Manually update the
  // button with site A's info to simulate the race condition where the button
  // was displaying requests for site A when the click action was dispatched.
  request_access_button()->Update(site_a_params);

  EXPECT_TRUE(request_access_button()->GetVisible());
  EXPECT_THAT(request_access_button()->GetExtensionIdsForTesting(),
              testing::ElementsAre(extension->id()));

  // Don't show the timed confirmation overlay.
  request_access_button()->remove_confirmation_for_testing(true);

  EXPECT_FALSE(
      permissions_manager->HasGrantedHostPermission(*extension, site_a_url));
  EXPECT_FALSE(
      permissions_manager->HasGrantedHostPermission(*extension, site_b_url));

  // User action is processed when the button has site A details, but the tab
  // has already navigated to site B.
  ClickButton(request_access_button());
  WaitForAnimation();

  // Verify site access was not granted to either site and no confirmation was
  // shown.
  EXPECT_FALSE(request_access_button()->IsShowingConfirmation());
  EXPECT_FALSE(
      permissions_manager->HasGrantedHostPermission(*extension, site_b_url));
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extension, site_b_url),
            UserSiteAccess::kOnClick);
  EXPECT_FALSE(
      permissions_manager->HasGrantedHostPermission(*extension, site_a_url));
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extension, site_a_url),
            UserSiteAccess::kOnClick);

  // Also verify that direct view model calls with a mismatched expected origin
  // do not grant access.
  GetExtensionsToolbarDesktop()->GetToolbarViewModel()->GrantSiteAccess(
      web_contents, {extension->id()}, url::Origin::Create(site_a_url));
  EXPECT_FALSE(
      permissions_manager->HasGrantedHostPermission(*extension, site_b_url));
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extension, site_b_url),
            UserSiteAccess::kOnClick);
}

// Tests that when the user clicks on the request access button and immediately
// navigates to a different site, the confirmation text is collapsed and the
// button displays the extensions requesting access to the new site (if any).
// TODO(crbug.com/40918196): Flaky due to button's confirmation text animation.
IN_PROC_BROWSER_TEST_F(
    ExtensionsToolbarDesktopFeatureUITest,
    DISABLED_ClickingRequestAccessButton_ConfirmationCollapsedOnNavigation) {
  auto extension = InstallExtensionWithHostPermissions(
      "Extension", "<all_urls>", "document_idle");
  extensions::ScriptingPermissionsModifier(profile(), extension)
      .SetWithholdHostPermissions(true);

  // Navigate to a site where the extension has withheld access and add a site
  // access request for the extension.
  GURL url = embedded_test_server()->GetURL("example.com", "/title1.html");
  NavigateToUrl(url);
  AddHostAccessRequest(*extension,
                       browser()->GetTabStripModel()->GetActiveWebContents());
  WaitForAnimation();

  // Verify request access button is visible because extension added a site
  // access request.
  EXPECT_TRUE(request_access_button()->GetVisible());
  EXPECT_THAT(request_access_button()->GetExtensionIdsForTesting(),
              testing::ElementsAre(extension->id()));

  // Click the button to grant one-time access on example.com. Verify
  // confirmation message appears on the request access button.
  ClickButton(request_access_button());
  WaitForAnimation();
  EXPECT_TRUE(request_access_button()->GetVisible());
  EXPECT_EQ(request_access_button()->GetText(),
            l10n_util::GetStringUTF16(
                IDS_EXTENSIONS_REQUEST_ACCESS_BUTTON_DISMISSED_TEXT));

  // While the confirmation message is still visible, navigate to a site where
  // the extension has withheld access. Verify the button is not visible because
  // there are no site access requests added and confirmation is gone.
  NavigateToUrl(embedded_test_server()->GetURL("other.com", "/title1.html"));
  EXPECT_FALSE(request_access_button()->GetVisible());
}

// Tests that the container has its visible children in the correct order when
// there are dynamic updates (e.g extension is installed).
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopFeatureUITest,
                       CorrectReorderAfterDynamicChanges) {
  // Install extension A, withhold its host permissions (for request access
  // button to be visible) and pin it.
  auto extensionA =
      InstallExtensionWithHostPermissions("Extension A", "<all_urls>");
  extensions::ScriptingPermissionsModifier(profile(), extensionA)
      .SetWithholdHostPermissions(true);
  ToolbarActionsModel* const model = ToolbarActionsModel::Get(profile());
  model->SetActionVisibility(extensionA->id(), true);

  // Navigate to a site where extension A has withheld host permissions.
  GURL url = embedded_test_server()->GetURL("example.com", "/title1.html");
  NavigateToUrl(url);

  // Add site access request for extension A. This should make the request
  // access button visible.
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  AddHostAccessRequest(*extensionA, web_contents);

  // Verify order of visible items in container:
  //   A | ExtensionsRequestAccessButton | ExtensionsToolbarButton
  std::vector<views::View*> visible_children = GetVisibleChildrenInContainer();
  EXPECT_EQ(visible_children.size(), 3u);
  EXPECT_TRUE(views::IsViewClass<ToolbarActionView>(visible_children[0]));
  EXPECT_EQ(views::AsViewClass<ToolbarActionView>(visible_children[0])
                ->view_model()
                ->GetActionName(),
            u"Extension A");
  EXPECT_TRUE(
      views::IsViewClass<ExtensionsRequestAccessButton>(visible_children[1]));
  EXPECT_TRUE(views::IsViewClass<ExtensionsToolbarButton>(visible_children[2]));

  // Add a new extension B that has an action (so action can pop out when
  // triggered).
  constexpr char kExtensionBManifest[] =
      R"({
             "name": "Extension B",
             "manifest_version": 3,
             "action": { "default_popup": "popup.html" },
             "version": "0.1"
           })";
  constexpr char kPopupHtml[] =
      R"(<html><script src="popup.js"></script></html>)";
  constexpr char kPopupJsTemplate[] =
      R"(chrome.test.sendMessage('popup opened');)";

  extensions::TestExtensionDir test_dir;
  test_dir.WriteManifest(kExtensionBManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("popup.html"), kPopupHtml);
  test_dir.WriteFile(FILE_PATH_LITERAL("popup.js"), kPopupJsTemplate);
  scoped_refptr<const extensions::Extension> extensionB =
      extensions::ChromeTestExtensionLoader(browser()->GetProfile())
          .LoadExtension(test_dir.UnpackedPath());

  // Trigger the extension B action.
  ExtensionTestMessageListener listener("popup opened");
  ToolbarActionViewModel* const view_model =
      GetExtensionsToolbarDesktop()->GetToolbarViewModel()->GetActionForId(
          extensionB->id());
  view_model->ExecuteUserAction(
      ToolbarActionViewModel::InvocationSource::kMenuEntry);
  EXPECT_TRUE(listener.WaitUntilSatisfied());

  // Verify order of visible items in container:
  //   A | B | ExtensionsRequestAccessButton | ExtensionsToolbarButton
  visible_children = GetVisibleChildrenInContainer();
  EXPECT_EQ(visible_children.size(), 4u);
  EXPECT_TRUE(views::IsViewClass<ToolbarActionView>(visible_children[0]));
  EXPECT_EQ(views::AsViewClass<ToolbarActionView>(visible_children[0])
                ->view_model()
                ->GetActionName(),
            u"Extension A");
  EXPECT_TRUE(views::IsViewClass<ToolbarActionView>(visible_children[1]));
  EXPECT_EQ(views::AsViewClass<ToolbarActionView>(visible_children[1])
                ->view_model()
                ->GetActionName(),
            u"Extension B");
  EXPECT_TRUE(
      views::IsViewClass<ExtensionsRequestAccessButton>(visible_children[2]));
  EXPECT_TRUE(views::IsViewClass<ExtensionsToolbarButton>(visible_children[3]));
}

// Tests that the container hides its visible children in the correct order when
// the window shrinks. Regression test for crbug.com/40887037.
// TODO(crbug.com/450523412): Flaky on Linux Tests (dbg)(1) builder.
#if BUILDFLAG(IS_LINUX) && !defined(NDEBUG)
#define MAYBE_HidesInCorrectOrderAfterWindowShrinks \
  DISABLED_HidesInCorrectOrderAfterWindowShrinks
#else
#define MAYBE_HidesInCorrectOrderAfterWindowShrinks \
  HidesInCorrectOrderAfterWindowShrinks
#endif
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopFeatureUITest,
                       MAYBE_HidesInCorrectOrderAfterWindowShrinks) {
  // Install extension A and pin it.
  scoped_refptr<const extensions::Extension> extensionA =
      LoadTestExtension("extensions/ui/browser_action_popup");
  ASSERT_TRUE(extensionA);

  ToolbarActionsModel* const toolbar_model =
      ToolbarActionsModel::Get(profile());
  toolbar_model->SetActionVisibility(extensionA->id(), true);
  EXPECT_TRUE(toolbar_model->IsActionPinned(extensionA->id()));

  ExtensionsToolbarDesktop* const container = GetExtensionsToolbarDesktop();
  views::test::WaitForAnimatingLayoutManager(container);

  EXPECT_TRUE(container->IsActionVisibleOnToolbar(extensionA->id()));
  ToolbarActionView* const action_viewA =
      container->GetViewForId(extensionA->id());
  EXPECT_TRUE(action_viewA->GetVisible());

  // Install extension B and pin it.
  scoped_refptr<const extensions::Extension> extensionB =
      LoadTestExtension("extensions/simple_with_popup");
  ASSERT_TRUE(extensionB);

  toolbar_model->SetActionVisibility(extensionB->id(), true);
  EXPECT_TRUE(toolbar_model->IsActionPinned(extensionB->id()));

  views::test::WaitForAnimatingLayoutManager(container);

  EXPECT_TRUE(container->IsActionVisibleOnToolbar(extensionB->id()));
  ToolbarActionView* const action_viewB =
      container->GetViewForId(extensionB->id());
  EXPECT_TRUE(action_viewB->GetVisible());

  // Install extension C and pin it.
  scoped_refptr<const extensions::Extension> extensionC =
      LoadTestExtension("extensions/uitest/window_open");
  ASSERT_TRUE(extensionC);

  toolbar_model->SetActionVisibility(extensionC->id(), true);
  EXPECT_TRUE(toolbar_model->IsActionPinned(extensionC->id()));

  views::test::WaitForAnimatingLayoutManager(container);

  EXPECT_TRUE(container->IsActionVisibleOnToolbar(extensionC->id()));
  ToolbarActionView* const action_viewC =
      container->GetViewForId(extensionC->id());
  EXPECT_TRUE(action_viewC->GetVisible());

  // Verify order of visible items in container:
  //   A | B | C | ExtensionsToolbarButton
  std::vector<views::View*> visible_children = GetVisibleChildrenInContainer();
  EXPECT_EQ(visible_children.size(), 4u);
  EXPECT_TRUE(views::IsViewClass<ToolbarActionView>(visible_children[0]));
  EXPECT_EQ(views::AsViewClass<ToolbarActionView>(visible_children[0])
                ->view_model()
                ->GetActionName(),
            base::ASCIIToUTF16(extensionA->name()));
  EXPECT_TRUE(views::IsViewClass<ToolbarActionView>(visible_children[1]));
  EXPECT_EQ(views::AsViewClass<ToolbarActionView>(visible_children[1])
                ->view_model()
                ->GetActionName(),
            base::ASCIIToUTF16(extensionB->name()));
  EXPECT_TRUE(views::IsViewClass<ToolbarActionView>(visible_children[2]));
  EXPECT_EQ(views::AsViewClass<ToolbarActionView>(visible_children[2])
                ->view_model()
                ->GetActionName(),
            base::ASCIIToUTF16(extensionC->name()));
  EXPECT_TRUE(views::IsViewClass<ExtensionsToolbarButton>(visible_children[3]));

  // Shrink the window enough to hide the first pinned extension.
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);

  gfx::Size size_to_shrink(1, 1);
  gfx::Rect new_bounds(browser_view->GetBounds());
  while (visible_children[2]->GetVisible() && new_bounds.width() > 0 &&
         new_bounds.height() > 0) {
    new_bounds.set_size(browser_view->GetBounds().size() - size_to_shrink);
    browser_view->SetBounds(new_bounds);
  }

  // Verify order of visible items in container:
  //   A | B | ExtensionsToolbarButton
  visible_children = GetVisibleChildrenInContainer();
  EXPECT_EQ(visible_children.size(), 3u);
  EXPECT_TRUE(views::IsViewClass<ToolbarActionView>(visible_children[0]));
  EXPECT_EQ(views::AsViewClass<ToolbarActionView>(visible_children[0])
                ->view_model()
                ->GetActionName(),
            base::ASCIIToUTF16(extensionA->name()));
  EXPECT_TRUE(views::IsViewClass<ToolbarActionView>(visible_children[1]));
  EXPECT_EQ(views::AsViewClass<ToolbarActionView>(visible_children[1])
                ->view_model()
                ->GetActionName(),
            base::ASCIIToUTF16(extensionB->name()));
  EXPECT_TRUE(views::IsViewClass<ExtensionsToolbarButton>(visible_children[2]));
}

// Temporary test class to test functionality while kExtensionsMenuAccessControl
// feature is being rolled out.
// TODO(crbug.com/40857680): Remove once feature is fully enabled.
class ExtensionsToolbarDesktopFeatureRolloutInteractiveTest
    : public InteractiveBrowserTestMixin<extensions::ExtensionBrowserTest>,
      public testing::WithParamInterface<bool> {
 public:
  ExtensionsToolbarDesktopFeatureRolloutInteractiveTest() {
    if (GetParam()) {
      feature_list_.InitWithFeatures(
          /*enabled_features=*/{extensions_features::
                                    kExtensionsMenuAccessControl},
          /*disabled_features=*/{features::kExtensionsPinnedByDefault,
                                 features::kWebUIExtensionsContainer});
    } else {
      feature_list_.InitWithFeatures(
          /*enabled_features=*/{},
          /*disabled_features=*/{
              extensions_features::kExtensionsMenuAccessControl,
              features::kExtensionsPinnedByDefault,
              features::kWebUIExtensionsContainer});
    }
  }
  ExtensionsToolbarDesktopFeatureRolloutInteractiveTest(
      const ExtensionsToolbarDesktopFeatureRolloutInteractiveTest&) = delete;
  ExtensionsToolbarDesktopFeatureRolloutInteractiveTest& operator=(
      const ExtensionsToolbarDesktopFeatureRolloutInteractiveTest&) = delete;

  // Checks whether `extension_id` is installed in the extension registry.
  auto CheckExtensionInstalled(const extensions::ExtensionId& extension_id,
                               bool is_installed) {
    return CheckResult(
        [&]() {
          return extensions::ExtensionRegistry::Get(browser()->GetProfile())
                     ->GetInstalledExtension(extension_id) != nullptr;
        },
        is_installed);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(,
                         ExtensionsToolbarDesktopFeatureRolloutInteractiveTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "FeatureEnabled"
                                             : "FeatureDisabled";
                         });

// Verifies the post-install dialog pops out the extension icon in the toolbar.
IN_PROC_BROWSER_TEST_P(ExtensionsToolbarDesktopFeatureRolloutInteractiveTest,
                       InstallDialog) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab);
  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("uitest/long_name"));

  RunTestSequence(
      InstrumentTab(kTab), EnsureNotPresent(kToolbarActionViewElementId),
      // Trigger post-install dialog. We do manually since loading an
      // extension in the test doesn't go through the full install flow.
      Do([&]() {
        extensions::TriggerPostInstallDialog(
            browser()->GetProfile(), extension, SkBitmap(),
            base::BindOnce(
                [](BrowserWindowInterface* b) {
                  return b->GetTabStripModel()->GetActiveWebContents();
                },
                browser()));
      }),
      WaitForShow(kToolbarActionViewElementId));
}

// Verifies the uninstall dialog pops out the extension icon in the toolbar, and
// pops in the extension icon and uninstalls the extension when the dialog is
// accepted.
IN_PROC_BROWSER_TEST_P(ExtensionsToolbarDesktopFeatureRolloutInteractiveTest,
                       UninstallDialog_Accept) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab);
  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("uitest/long_name"));
  const extensions::ExtensionId extension_id = extension->id();

  RunTestSequence(
      InstrumentTab(kTab), EnsureNotPresent(kToolbarActionViewElementId),
      // Triggering the uninstall dialog should show the action in the
      // container.
      Do([&]() {
        extensions::ExtensionContextMenuModel menu_model(
            extension, browser(),
            /*is_pinned=*/true, nullptr,
            /*can_show_icon_in_toolbar=*/false,
            extensions::ExtensionContextMenuModel::ContextMenuSource::
                kMenuItem);
        menu_model.ExecuteCommand(
            extensions::ExtensionContextMenuModel::UNINSTALL, 0);
      }),
      WaitForShow(kToolbarActionViewElementId),
      // We cannot add an element identifier to the dialog when it's built using
      // DialogModel::Builder. Thus, we check for its existence by checking the
      // visibility of one of its elements.
      WaitForShow(extensions::ExtensionUninstallDialog::kOkButtonElementId),

      // Accepting the uninstall dialog should remove the action from the
      // container and uninstall the extension.
      PressButton(extensions::ExtensionUninstallDialog::kOkButtonElementId),
      WaitForHide(kToolbarActionViewElementId),
      CheckExtensionInstalled(extension_id, /*is_installed=*/false));
}

// Verifies the uninstall dialog pops out the extension icon in the toolbar, and
// pops in the extension icon when the dialog is canceled.
IN_PROC_BROWSER_TEST_P(ExtensionsToolbarDesktopFeatureRolloutInteractiveTest,
                       UninstallDialog_Cancel) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab);
  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("uitest/long_name"));
  const extensions::ExtensionId extension_id = extension->id();

  RunTestSequence(
      InstrumentTab(kTab), EnsureNotPresent(kToolbarActionViewElementId),
      // Triggering the uninstall dialog should show the action in the
      // container.
      Do([&]() {
        extensions::ExtensionContextMenuModel menu_model(
            extension, browser(),
            /*is_pinned=*/true, nullptr,
            /*can_show_icon_in_toolbar=*/false,
            extensions::ExtensionContextMenuModel::ContextMenuSource::
                kMenuItem);
        menu_model.ExecuteCommand(
            extensions::ExtensionContextMenuModel::UNINSTALL, 0);
      }),
      WaitForShow(kToolbarActionViewElementId),
      // We cannot add an element identifier to the dialog when it's built using
      // DialogModel::Builder. Thus, we check for its existence by checking the
      // visibility of one of its elements.
      WaitForShow(extensions::ExtensionUninstallDialog::kCancelButtonElementId),

      // Canceling the uninstall dialog should remove the action from the
      // container and leave the extension installed.
      PressButton(extensions::ExtensionUninstallDialog::kCancelButtonElementId),
      WaitForHide(kToolbarActionViewElementId),
      CheckExtensionInstalled(extension_id, /*is_installed=*/true));
}

class ExtensionsToolbarDesktopFeatureInteractiveTest
    : public InteractiveBrowserTest {
 public:
  ExtensionsToolbarDesktopFeatureInteractiveTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{extensions_features::
                                  kExtensionsMenuAccessControl},
        /*disabled_features=*/{features::kExtensionsPinnedByDefault,
                               features::kWebUIExtensionsContainer});
  }
  ExtensionsToolbarDesktopFeatureInteractiveTest(
      const ExtensionsToolbarDesktopFeatureInteractiveTest&) = delete;
  ExtensionsToolbarDesktopFeatureInteractiveTest& operator=(
      const ExtensionsToolbarDesktopFeatureInteractiveTest&) = delete;

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());

    cooldown_reset_.emplace(
        extensions::HostAccessRequestsHelper::SetCooldownForTesting(
            base::TimeDelta()));

    permissions_manager_ = PermissionsManager::Get(browser()->GetProfile());
  }

  void TearDownOnMainThread() override {
    // Null explicitly to avoid dangling pointers.
    permissions_manager_ = nullptr;
    InProcessBrowserTest::TearDownOnMainThread();
  }

  scoped_refptr<const extensions::Extension>
  InstallExtensionWithHostPermissions(const std::string& name,
                                      const std::string& host_permission) {
    extensions::TestExtensionDir extension_dir;
    extension_dir.WriteManifest(base::StringPrintf(
        R"({
              "name": "%s",
              "manifest_version": 3,
              "host_permissions": ["%s"],
              "version": "0.1"
            })",
        name.c_str(), host_permission.c_str()));
    scoped_refptr<const extensions::Extension> extension =
        extensions::ChromeTestExtensionLoader(browser()->GetProfile())
            .LoadExtension(extension_dir.UnpackedPath());
    return extension;
  }

  // Adds a site access request for `extension` on `tab_index`.
  void AddHostAccessRequest(int tab_index,
                            const extensions::Extension& extension) {
    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetWebContentsAt(tab_index);
    CHECK(web_contents);
    int tab_id = extensions::ExtensionTabUtil::GetTabId(web_contents);
    permissions_manager_->AddHostAccessRequest(web_contents, tab_id, extension);
  }

  // Removes site access requests for `extension` on `tab_index`.
  void RemoveHostAccessRequest(int tab_index,
                               const extensions::Extension& extension) {
    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetWebContentsAt(tab_index);
    CHECK(web_contents);
    int tab_id = extensions::ExtensionTabUtil::GetTabId(web_contents);
    permissions_manager_->RemoveHostAccessRequest(tab_id, extension.id());
  }

  // Returns whether `expected_extensions` match the extensions in the request
  // access button.
  static base::OnceCallback<bool(ExtensionsRequestAccessButton*)>
  CheckExtensionsInRequestAccessButton(
      const std::vector<extensions::ExtensionId>& expected_extensions) {
    return base::BindOnce(
        [](const std::vector<extensions::ExtensionId>& expected_extensions,
           ExtensionsRequestAccessButton* request_access_button) {
          std::vector<extensions::ExtensionId> actual_extensions =
              request_access_button->GetExtensionIdsForTesting();
          return expected_extensions == actual_extensions;
        },
        expected_extensions);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  raw_ptr<PermissionsManager> permissions_manager_;
  std::optional<base::AutoReset<base::TimeDelta>> cooldown_reset_;
};

// Verifies extensions can add site access requests on active and inactive tabs,
// but the request access button only shows extensions's requests for the
// current tab.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarDesktopFeatureInteractiveTest,
                       HostAccessRequestsForMultipleTabs) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFirstTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSecondTab);
  const GURL first_url("https://one.com/");
  const GURL second_url("https://two.com/");
  int first_tab_index = 0;
  int second_tab_index = 1;

  // Install two extensions and withhold their host permissions, so extensions
  // can add site access requests.
  auto extensionA =
      InstallExtensionWithHostPermissions("Extension A", "<all_urls>");
  auto extensionB =
      InstallExtensionWithHostPermissions("Extension B", "<all_urls>");
  extensions::ScriptingPermissionsModifier(browser()->GetProfile(), extensionA)
      .SetWithholdHostPermissions(true);
  extensions::ScriptingPermissionsModifier(browser()->GetProfile(), extensionB)
      .SetWithholdHostPermissions(true);

  RunTestSequence(
      // Open two tabs.
      InstrumentTab(kFirstTab), NavigateWebContents(kFirstTab, first_url),
      AddInstrumentedTab(kSecondTab, second_url),

      // Activate the first tab. Verify request access button is not visible
      // since no extension has added a request for such tab.
      SelectTab(kTabStripElementId, first_tab_index),
      EnsureNotPresent(kExtensionsRequestAccessButtonElementId),

      // Add a site access request for extension A on the (active) first tab.
      // Verify extension A is visible on the request access button.
      Do([&]() { AddHostAccessRequest(first_tab_index, *extensionA); }),
      WaitForShow(kExtensionsRequestAccessButtonElementId),
      CheckView(kExtensionsRequestAccessButtonElementId,
                CheckExtensionsInRequestAccessButton({extensionA->id()})),

      // Add a site access request for extension B on the (inactive) second tab.
      // Verify only extension A is visible on the request access button.
      Do([&]() { AddHostAccessRequest(second_tab_index, *extensionB); }),
      WaitForShow(kExtensionsRequestAccessButtonElementId),
      CheckView(kExtensionsRequestAccessButtonElementId,
                CheckExtensionsInRequestAccessButton({extensionA->id()})),

      // Activate the second tab. Verify extension B is visible on the request
      // access button.
      SelectTab(kTabStripElementId, second_tab_index),
      WaitForShow(kExtensionsRequestAccessButtonElementId),
      CheckView(kExtensionsRequestAccessButtonElementId,
                CheckExtensionsInRequestAccessButton({extensionB->id()})),

      // Remove site access request from the second tab. Verify request access
      // button is no longer visible since no extension have a request for such
      // tab.
      Do([&]() { RemoveHostAccessRequest(second_tab_index, *extensionB); }),
      WaitForHide(kExtensionsRequestAccessButtonElementId),

      // Activate the first tab. Verify request access button is visible because
      // Extension A request wasn't removed from that tab.
      SelectTab(kTabStripElementId, first_tab_index),
      WaitForShow(kExtensionsRequestAccessButtonElementId),
      CheckView(kExtensionsRequestAccessButtonElementId,
                CheckExtensionsInRequestAccessButton({extensionA->id()})));
}

class ExtensionsPinnedByDefaultInteractiveTest
    : public InteractiveFeaturePromoTest {
 public:
  ExtensionsPinnedByDefaultInteractiveTest()
      : InteractiveFeaturePromoTest(UseDefaultTrackerAllowingPromos(
            {feature_engagement::kIPHExtensionsPinnedByDefaultFeature})) {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kExtensionsPinnedByDefault},
        /*disabled_features=*/{features::kWebUIExtensionsContainer});
  }

  void SetUpOnMainThread() override {
    InteractiveFeaturePromoTest::SetUpOnMainThread();
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        prefs::kExtensionsPinnedByDefault, true);
  }

  scoped_refptr<const extensions::Extension>
  InstallExtensionWithHostPermissions(const std::string& name,
                                      const std::string& host_permission) {
    extensions::TestExtensionDir extension_dir;
    extension_dir.WriteManifest(base::StringPrintf(
        R"({
              "name": "%s",
              "manifest_version": 3,
              "host_permissions": ["%s"],
              "version": "0.1"
            })",
        name.c_str(), host_permission.c_str()));
    scoped_refptr<const extensions::Extension> extension =
        extensions::ChromeTestExtensionLoader(browser()->GetProfile())
            .LoadExtension(extension_dir.UnpackedPath());
    return extension;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ExtensionsPinnedByDefaultInteractiveTest,
                       PromoShowsOnInstall) {
  RunTestSequence(
      Do([this]() {
        scoped_refptr<const extensions::Extension> extension =
            InstallExtensionWithHostPermissions("Extension", "<all_urls>");
        auto install_ui = ExtensionInstallUI::Create(browser()->GetProfile());
        install_ui->OnInstallSuccess(extension, nullptr);
      }),
      // The extension install dialog pops up. Wait for it and close it.
      WaitForShow(views::BubbleFrameView::kCloseButtonElementId),
      PressButton(views::BubbleFrameView::kCloseButtonElementId),
      WaitForHide(views::BubbleFrameView::kCloseButtonElementId),
      // Once closed, the native IPH is triggered.
      WaitForPromo(feature_engagement::kIPHExtensionsPinnedByDefaultFeature),
      PressClosePromoButton());
}

// Hiding the anchor closes the promo, which must not re-enter ElementTracker
// while it's notifying that the anchor was hidden.
IN_PROC_BROWSER_TEST_F(ExtensionsPinnedByDefaultInteractiveTest,
                       PromoClosesWhenAnchorHidden) {
  RunTestSequence(
      Do([this]() {
        scoped_refptr<const extensions::Extension> extension =
            InstallExtensionWithHostPermissions("Extension", "<all_urls>");
        auto install_ui = ExtensionInstallUI::Create(browser()->GetProfile());
        install_ui->OnInstallSuccess(extension, nullptr);
      }),
      WaitForShow(views::BubbleFrameView::kCloseButtonElementId),
      PressButton(views::BubbleFrameView::kCloseButtonElementId),
      WaitForHide(views::BubbleFrameView::kCloseButtonElementId),
      WaitForPromo(feature_engagement::kIPHExtensionsPinnedByDefaultFeature),
      WithView(kExtensionsPinnedByDefaultElementId,
               [](views::View* view) { view->SetVisible(false); }),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting));
}

// Same as ExtensionsPinnedByDefaultInteractiveTest, but with the WebUI
// extensions container in place of the views ExtensionsToolbarDesktop.
class ExtensionsPinnedByDefaultWebUIInteractiveTest
    : public ExtensionsPinnedByDefaultInteractiveTest {
 public:
  ExtensionsPinnedByDefaultWebUIInteractiveTest() {
    webui_feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIToolbar}, {});
  }

  WebUIToolbarExtensionsContainer* GetContainer() {
    return static_cast<WebUIToolbarExtensionsContainer*>(
        ExtensionsContainer::From(*browser()));
  }

  // Returns whether the IPH system has the promo queued or showing.
  bool IsFeaturePromoQueuedOrActive() {
    BrowserUserEducationInterface* user_education =
        BrowserUserEducationInterface::From(browser());
    return user_education->IsFeaturePromoActive(
               feature_engagement::kIPHExtensionsPinnedByDefaultFeature) ||
           user_education->IsFeaturePromoQueued(
               feature_engagement::kIPHExtensionsPinnedByDefaultFeature);
  }

  // Returns whether the IPH has been requested and not yet cancelled or
  // closed. This includes the container waiting for the IPH anchor to be shown
  // before requesting the promo, as well as the promo being queued or shown.
  bool IsIphPendingOrShowing() {
    return GetContainer()
               ->pinned_by_default_iph_extension_id_for_testing()
               .has_value() ||
           IsFeaturePromoQueuedOrActive();
  }

  // Installs an extension (which pins it, since pinned-by-default is enabled),
  // then unpins it and waits for its button to be removed.
  scoped_refptr<const extensions::Extension> InstallUnpinnedExtension(
      const std::string& name) {
    scoped_refptr<const extensions::Extension> extension =
        InstallExtensionWithHostPermissions(name, "<all_urls>");
    if (!extension) {
      return nullptr;
    }
    ToolbarActionsModel::Get(browser()->GetProfile())
        ->SetActionVisibility(extension->id(), false);
    if (!base::test::RunUntil([&]() {
          return !GetContainer()->GetExtensionAnchor(extension->id());
        })) {
      return nullptr;
    }
    return extension;
  }

  content::WebContents* GetWebUIWebContents() {
    // GetWebContents() is private in ToolbarView, but public in
    // WebUIToolbarControlDelegate.
    WebUIToolbarControlDelegate* toolbar =
        BrowserView::GetBrowserViewForBrowser(browser())
            ->toolbar()
            ->GetWebUIToolbarViewForTesting();
    return toolbar->GetWebContents();
  }

  // Adds a fixed-width spacer to the WebUI toolbar, and lays out the toolbar
  // again.
  [[nodiscard]] testing::AssertionResult SetSpacerWidth(int width) {
    return content::ExecJs(GetWebUIWebContents(), content::JsReplace(R"(
          const app = document.querySelector('toolbar-app');
          let spacer = app.shadowRoot.querySelector('#test-spacer');
          if (!spacer) {
            spacer = document.createElement('div');
            spacer.id = 'test-spacer';
            spacer.style.flexShrink = '0';
            app.shadowRoot.appendChild(spacer);
          }
          spacer.style.width = $1 + 'px';
          app.layoutResponsiveControls();
        )",
                                                                     width));
  }

  // Returns whether the WebUI button for `extension_id` exists and is visible,
  // according to the renderer.
  bool IsExtensionButtonVisibleInRenderer(const std::string& extension_id) {
    // Use ExtractBool() so that script errors cause test failures, rather than
    // being treated as the button not being visible.
    return content::EvalJs(GetWebUIWebContents(),
                           content::JsReplace(R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const extensions = app.shadowRoot.querySelector('#extensions');
            const button = Array.from(
                extensions.shadowRoot.querySelectorAll(
                    'webui-toolbar-extension'))
                .find(el => el.dataset.key === $1);
            return !!button && button.checkVisibility();
          })()
        )",
                                              extension_id))
        .ExtractBool();
  }

 private:
  base::test::ScopedFeatureList webui_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ExtensionsPinnedByDefaultWebUIInteractiveTest,
                       PromoShowsOnInstall) {
  ASSERT_TRUE(features::IsWebUIExtensionsContainerEnabled());
  RunTestSequence(
      Do([this]() {
        scoped_refptr<const extensions::Extension> extension =
            InstallExtensionWithHostPermissions("Extension", "<all_urls>");
        auto install_ui = ExtensionInstallUI::Create(browser()->GetProfile());
        install_ui->OnInstallSuccess(extension, nullptr);
      }),
      // The extension install dialog pops up. Wait for it and close it.
      WaitForShow(views::BubbleFrameView::kCloseButtonElementId),
      PressButton(views::BubbleFrameView::kCloseButtonElementId),
      WaitForHide(views::BubbleFrameView::kCloseButtonElementId),
      // Once closed, the IPH is triggered, anchored to the WebUI extension
      // button.
      WaitForPromo(feature_engagement::kIPHExtensionsPinnedByDefaultFeature),
      CheckElement(
          kExtensionsPinnedByDefaultElementId,
          [](ui::TrackedElement* el) {
            return el->IsA<ui::TrackedElementWebUI>();
          },
          true),
      PressClosePromoButton(),
      // Closing the promo removes the temporary anchor.
      WaitForHide(kExtensionsPinnedByDefaultElementId));
}

// Tests that requesting the IPH for an extension while a previous IPH request
// is still waiting for its anchor is ignored, and the bubble for the first
// request is shown.
IN_PROC_BROWSER_TEST_F(ExtensionsPinnedByDefaultWebUIInteractiveTest,
                       PromoIgnoredWhilePromoPending) {
  scoped_refptr<const extensions::Extension> extension1 =
      InstallExtensionWithHostPermissions("Extension 1", "<all_urls>");
  ASSERT_TRUE(extension1);
  scoped_refptr<const extensions::Extension> extension2 =
      InstallExtensionWithHostPermissions("Extension 2", "<all_urls>");
  ASSERT_TRUE(extension2);
  WebUIToolbarExtensionsContainer* container = GetContainer();
  ASSERT_TRUE(container);

  RunTestSequence(
      Do([&]() {
        // The IPH anchor is registered asynchronously by the WebUI renderer,
        // so the first request is still pending when the second is made.
        container->ShowPinnedByDefaultIPH(extension1->id());
        EXPECT_EQ(container->pinned_by_default_iph_extension_id_for_testing(),
                  extension1->id());
        EXPECT_FALSE(IsFeaturePromoQueuedOrActive());
        container->ShowPinnedByDefaultIPH(extension2->id());
        EXPECT_EQ(container->pinned_by_default_iph_extension_id_for_testing(),
                  extension1->id());
      }),
      WaitForPromo(feature_engagement::kIPHExtensionsPinnedByDefaultFeature),
      // The IPH anchor should be on the first extension's button.
      Check([&]() {
        return container->GetExtensionElement(
                   kExtensionsPinnedByDefaultElementId, extension1->id()) !=
               nullptr;
      }),
      Check([&]() {
        return container->GetExtensionElement(
                   kExtensionsPinnedByDefaultElementId, extension2->id()) ==
               nullptr;
      }),
      PressClosePromoButton(),
      WaitForHide(kExtensionsPinnedByDefaultElementId));
}

// Tests that requesting the IPH for an extension while the IPH is showing for
// another extension is ignored.
IN_PROC_BROWSER_TEST_F(ExtensionsPinnedByDefaultWebUIInteractiveTest,
                       PromoIgnoredWhilePromoShowing) {
  scoped_refptr<const extensions::Extension> extension1 =
      InstallExtensionWithHostPermissions("Extension 1", "<all_urls>");
  ASSERT_TRUE(extension1);
  scoped_refptr<const extensions::Extension> extension2 =
      InstallExtensionWithHostPermissions("Extension 2", "<all_urls>");
  ASSERT_TRUE(extension2);
  WebUIToolbarExtensionsContainer* container = GetContainer();
  ASSERT_TRUE(container);

  RunTestSequence(
      Do([&]() { container->ShowPinnedByDefaultIPH(extension1->id()); }),
      WaitForPromo(feature_engagement::kIPHExtensionsPinnedByDefaultFeature),
      Do([&]() {
        container->ShowPinnedByDefaultIPH(extension2->id());
        // The anchor is still the first extension, and the promo is still
        // showing.
        EXPECT_EQ(container->pinned_by_default_iph_extension_id_for_testing(),
                  extension1->id());
        EXPECT_TRUE(IsFeaturePromoQueuedOrActive());
      }),
      Check([&]() {
        return container->GetExtensionElement(
                   kExtensionsPinnedByDefaultElementId, extension1->id()) !=
               nullptr;
      }),
      PressClosePromoButton(),
      WaitForHide(kExtensionsPinnedByDefaultElementId));
}

// Tests that the IPH is not shown if requested while an action is popped out.
IN_PROC_BROWSER_TEST_F(ExtensionsPinnedByDefaultWebUIInteractiveTest,
                       PromoIgnoredWhileActionPoppedOut) {
  // The IPH is only shown for extensions that are visible on the toolbar, so
  // it's requested for a pinned extension. The pop out is for an unpinned
  // extension, so that it waits for that extension's button to be shown,
  // rather than completing immediately.
  scoped_refptr<const extensions::Extension> pinned_extension =
      InstallExtensionWithHostPermissions("Pinned Extension", "<all_urls>");
  ASSERT_TRUE(pinned_extension);
  scoped_refptr<const extensions::Extension> unpinned_extension =
      InstallUnpinnedExtension("Unpinned Extension");
  ASSERT_TRUE(unpinned_extension);
  WebUIToolbarExtensionsContainer* container = GetContainer();
  ASSERT_TRUE(container);

  base::test::TestFuture<void> pop_out_future;
  container->PopOutAction(unpinned_extension->id(),
                          pop_out_future.GetCallback());
  // The popped out extension's button is shown asynchronously by the WebUI
  // renderer, so the callback shouldn't have been run yet.
  EXPECT_FALSE(pop_out_future.IsReady());

  // This should be ignored, rather than cancelling the pending pop out. If it
  // weren't, either the wrapper would CHECK on receiving a second pending pop
  // out, or the pending pop out's callback would be run early.
  container->ShowPinnedByDefaultIPH(pinned_extension->id());
  EXPECT_FALSE(IsIphPendingOrShowing());
  EXPECT_FALSE(pop_out_future.IsReady());

  EXPECT_TRUE(pop_out_future.Wait());
  EXPECT_FALSE(IsIphPendingOrShowing());

  container->UndoPopOut();
}

// Tests that popping out an action while an IPH request is waiting for its
// anchor cancels the IPH request, and that the IPH can be shown afterwards.
IN_PROC_BROWSER_TEST_F(ExtensionsPinnedByDefaultWebUIInteractiveTest,
                       PromoCancelledByPopOut) {
  scoped_refptr<const extensions::Extension> extension =
      InstallExtensionWithHostPermissions("Extension", "<all_urls>");
  ASSERT_TRUE(extension);
  WebUIToolbarExtensionsContainer* container = GetContainer();
  ASSERT_TRUE(container);

  // The IPH anchor is registered asynchronously by the WebUI renderer, so the
  // IPH request does not complete immediately.
  container->ShowPinnedByDefaultIPH(extension->id());
  EXPECT_TRUE(IsIphPendingOrShowing());
  // Calling PopOutAction() should cancel the pending IPH callback silently.
  base::test::TestFuture<void> pop_out_future;
  container->PopOutAction(extension->id(), pop_out_future.GetCallback());
  EXPECT_FALSE(IsIphPendingOrShowing());
  // Wait until `pop_out_future` has completed. Whether this completes
  // synchronously doesn't matter for this test.
  EXPECT_TRUE(pop_out_future.Wait());
  EXPECT_FALSE(IsIphPendingOrShowing());

  // The IPH should work once nothing is popped out.
  container->UndoPopOut();
  RunTestSequence(
      Do([&]() { container->ShowPinnedByDefaultIPH(extension->id()); }),
      WaitForPromo(feature_engagement::kIPHExtensionsPinnedByDefaultFeature),
      PressClosePromoButton(),
      WaitForHide(kExtensionsPinnedByDefaultElementId));
}

// Tests that the IPH is shown for an extension whose button has been hidden due
// to overflow, since the WebUI container forces the IPH anchor to be visible.
// This differs from Views, where the IPH fails to show in this case.
IN_PROC_BROWSER_TEST_F(ExtensionsPinnedByDefaultWebUIInteractiveTest,
                       PromoShowsWhenOverflowed) {
  scoped_refptr<const extensions::Extension> extension =
      InstallExtensionWithHostPermissions("Extension", "<all_urls>");
  ASSERT_TRUE(extension);
  const std::string extension_id = extension->id();
  WebUIToolbarExtensionsContainer* container = GetContainer();
  ASSERT_TRUE(container);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return container->GetExtensionAnchor(extension_id) != nullptr;
  }));

  // Make the spacer as wide as the window, which should overflow everything
  // that can be overflowed, including the extension's button.
  ASSERT_TRUE(SetSpacerWidth(browser()->GetWindow()->GetBounds().width()));

  // Wait for both the renderer and ElementTracker to consider the button
  // hidden before requesting the IPH. Otherwise, the IPH could be anchored to
  // the button before it's overflowed, and the test could pass even if the
  // button weren't forced to be visible. Nothing will make the button visible
  // again after this, other than the IPH request.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !IsExtensionButtonVisibleInRenderer(extension_id) &&
           !container->GetExtensionAnchor(extension_id);
  }));

  RunTestSequence(
      Do([&]() { container->ShowPinnedByDefaultIPH(extension_id); }),
      WaitForPromo(feature_engagement::kIPHExtensionsPinnedByDefaultFeature),
      // The extension's button should have been made visible to anchor the
      // IPH.
      Check([&]() {
        return IsExtensionButtonVisibleInRenderer(extension_id) &&
               container->GetExtensionAnchor(extension_id) != nullptr &&
               container->GetExtensionElement(
                   kExtensionsPinnedByDefaultElementId, extension_id) !=
                   nullptr;
      }),
      PressClosePromoButton(),
      WaitForHide(kExtensionsPinnedByDefaultElementId));

  // Once the promo is closed, the button should be hidden due to overflow
  // again.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !IsExtensionButtonVisibleInRenderer(extension_id) &&
           !container->GetExtensionAnchor(extension_id);
  }));
}

// Tests that popping out an action while the IPH is showing closes the IPH.
IN_PROC_BROWSER_TEST_F(ExtensionsPinnedByDefaultWebUIInteractiveTest,
                       ShowingPromoClosedByPopOut) {
  scoped_refptr<const extensions::Extension> pinned_extension =
      InstallExtensionWithHostPermissions("Pinned Extension", "<all_urls>");
  ASSERT_TRUE(pinned_extension);
  scoped_refptr<const extensions::Extension> unpinned_extension =
      InstallUnpinnedExtension("Unpinned Extension");
  ASSERT_TRUE(unpinned_extension);
  WebUIToolbarExtensionsContainer* container = GetContainer();
  ASSERT_TRUE(container);

  base::test::TestFuture<void> pop_out_future;
  RunTestSequence(
      Do([&]() { container->ShowPinnedByDefaultIPH(pinned_extension->id()); }),
      WaitForPromo(feature_engagement::kIPHExtensionsPinnedByDefaultFeature),
      Do([&]() {
        container->PopOutAction(unpinned_extension->id(),
                                pop_out_future.GetCallback());
        // The promo should be aborted synchronously, rather than waiting for
        // its anchor to be hidden by the renderer.
        EXPECT_FALSE(IsIphPendingOrShowing());
      }),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      WaitForHide(kExtensionsPinnedByDefaultElementId));
  EXPECT_TRUE(pop_out_future.Wait());
  container->UndoPopOut();
}

class ExtensionsManageSiteAccessTutorialInteractiveTest
    : public InteractiveFeaturePromoTestMixin<
          extensions::ExtensionBrowserTest> {
 public:
  explicit ExtensionsManageSiteAccessTutorialInteractiveTest(
      bool enable_install_site_access_options = true)
      : InteractiveFeaturePromoTestMixin<extensions::ExtensionBrowserTest>(
            UseDefaultTrackerAllowingPromos(
                {feature_engagement::kIPHExtensionsManageSiteAccessTutorial})) {
    std::vector<base::test::FeatureRef> enabled_features = {
        extensions_features::kExtensionsMenuAccessControl};
    std::vector<base::test::FeatureRef> disabled_features = {
        features::kExtensionsPinnedByDefault,
        features::kWebUIExtensionsContainer};
    if (enable_install_site_access_options) {
      enabled_features.push_back(
          extensions_features::kExtensionInstallSiteAccessOptions);
    } else {
      disabled_features.push_back(
          extensions_features::kExtensionInstallSiteAccessOptions);
    }
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUpOnMainThread() override {
    InteractiveFeaturePromoTestMixin<
        extensions::ExtensionBrowserTest>::SetUpOnMainThread();
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        views::switches::kDisableInputEventActivationProtectionForTesting);
    ui_test_utils::BrowserActivationWaiter(browser()).WaitForActivation();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  ExtensionsToolbarDesktop* GetExtensionsToolbarDesktop() {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->toolbar()
        ->extensions_container_for_testing();
  }

  scoped_refptr<const extensions::Extension> InstallTestExtension(
      const std::string& name,
      const std::string& host_permission,
      bool withhold_on_install = true) {
    extensions::TestExtensionDir extension_dir;
    extension_dir.WriteManifest(base::StringPrintf(
        R"({
             "name": "%s",
             "manifest_version": 3,
             "action": {},
             "host_permissions": ["%s"],
             "version": "0.1"
           })",
        name.c_str(), host_permission.c_str()));
    extensions::ChromeTestExtensionLoader loader(browser()->GetProfile());
    loader.set_pack_extension(true);
    loader.set_location(extensions::mojom::ManifestLocation::kInternal);
    loader.add_creation_flag(extensions::Extension::FROM_WEBSTORE);
    if (withhold_on_install) {
      loader.add_creation_flag(extensions::Extension::WITHHOLD_PERMISSIONS);
    }
    scoped_refptr<const extensions::Extension> extension =
        loader.LoadExtension(extension_dir.UnpackedPath());
    views::test::WaitForAnimatingLayoutManager(GetExtensionsToolbarDesktop());
    return extension;
  }

  auto WaitForHelpBubbleWithTitle(int title_id) {
    const std::u16string expected_title = l10n_util::GetStringUTF16(title_id);
    return InAnyContext(WaitForElementMatching(
        user_education::HelpBubbleView::kTitleTextIdForTesting,
        [expected_title](const ui::TrackedElement* el) {
          const auto* const tracked_view =
              el->AsA<views::TrackedElementViews>();
          const auto* const label =
              tracked_view
                  ? views::AsViewClass<views::Label>(tracked_view->view())
                  : nullptr;
          return label && label->GetText() == expected_title;
        },
        /*poll=*/false));
  }

  auto CheckHelpBubbleAnchoredToMenuEntry(
      const extensions::ExtensionId& expected_id) {
    return InAnyContext(CheckView(
        user_education::HelpBubbleView::kHelpBubbleElementIdForTesting,
        [this, expected_id](user_education::HelpBubbleView* help_bubble) {
          auto* const main_page =
              views::ElementTrackerViews::GetInstance()
                  ->GetFirstMatchingViewAs<ExtensionsMenuMainPageView>(
                      kExtensionsMenuMainPageElementId,
                      views::ElementTrackerViews::GetContextForView(
                          GetExtensionsToolbarDesktop()));
          ExtensionsMenuEntryView* const expected_entry =
              main_page ? main_page->GetMenuEntry(expected_id) : nullptr;
          return expected_entry &&
                 help_bubble->GetAnchorView() == expected_entry;
        }));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests the full 4-step tutorial flow when clicking "Show me how" on Step 1,
// verifying target-extension selection (over alphabetically earlier extensions
// with visible site permissions buttons), all step strings, button labels, that
// "Done" on Step 4 leaves the Extensions Menu open, and that the promo only
// shows once per profile.
IN_PROC_BROWSER_TEST_F(ExtensionsManageSiteAccessTutorialInteractiveTest,
                       FullTutorialFlowViaShowMeHow) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab);
  // Install an alphabetically earlier extension with granted host access on
  // example.com so its `site_permissions_button()` is also visible in the menu.
  scoped_refptr<const extensions::Extension> alpha_extension =
      InstallTestExtension("Alpha Extension", "*://example.com/*",
                           /*withhold_on_install=*/false);
  ASSERT_TRUE(alpha_extension);
  const extensions::ExtensionId alpha_id = alpha_extension->id();

  // Also install an older eligible extension so Step 1 and Step 3 must select
  // the most recently installed eligible extension ("Sample Extension").
  scoped_refptr<const extensions::Extension> older_eligible_extension =
      InstallTestExtension("Beta Extension", "*://example.com/*");
  ASSERT_TRUE(older_eligible_extension);
  const extensions::ExtensionId beta_id = older_eligible_extension->id();
  extensions::ExtensionPrefs::Get(browser()->GetProfile())
      ->UpdateExtensionPref(
          beta_id, extensions::kPrefFirstInstallTime,
          base::TimeToValue(base::Time::Now() - base::Minutes(5)));

  scoped_refptr<const extensions::Extension> eligible_extension =
      InstallTestExtension("Sample Extension", "*://example.com/*");
  ASSERT_TRUE(eligible_extension);
  const extensions::ExtensionId eligible_id = eligible_extension->id();

  const GURL ineligible_url =
      embedded_test_server()->GetURL("ineligible.com", "/title1.html");
  const GURL eligible_url =
      embedded_test_server()->GetURL("example.com", "/title1.html");
  const GURL second_eligible_url =
      embedded_test_server()->GetURL("example.com", "/title2.html");

  using user_education::HelpBubbleView;
  base::HistogramTester histogram_tester;

  RunTestSequence(
      InstrumentTab(kTab),
      // Navigating to a site where the extension did not request host access
      // should not trigger the promo.
      NavigateWebContents(kTab, ineligible_url),
      CheckPromoRequested(
          feature_engagement::kIPHExtensionsManageSiteAccessTutorial, false),

      // Navigating to an eligible site triggers Step 1 for the most recently
      // installed eligible extension ("Sample Extension").
      NavigateWebContents(kTab, eligible_url),
      WaitForPromo(feature_engagement::kIPHExtensionsManageSiteAccessTutorial),
      CheckViewProperty(HelpBubbleView::kTitleTextIdForTesting,
                        &views::Label::GetText,
                        l10n_util::GetStringFUTF16(
                            IDS_EXTENSIONS_MANAGE_SITE_ACCESS_IPH_TITLE,
                            u"Sample Extension")),
      CheckViewProperty(HelpBubbleView::kBodyTextIdForTesting,
                        &views::Label::GetText,
                        l10n_util::GetStringUTF16(
                            IDS_EXTENSIONS_MANAGE_SITE_ACCESS_IPH_BODY)),
      CheckViewProperty(HelpBubbleView::kFirstNonDefaultButtonIdForTesting,
                        &views::LabelButton::GetText,
                        l10n_util::GetStringUTF16(IDS_PROMO_SNOOZE_BUTTON)),
      CheckViewProperty(
          HelpBubbleView::kDefaultButtonIdForTesting,
          &views::LabelButton::GetText,
          l10n_util::GetStringUTF16(IDS_PROMO_SHOW_TUTORIAL_BUTTON)),

      // Click "Show me how" -> advances to Step 2 ("Open the extensions menu").
      PressDefaultPromoButton(),
      WaitForHelpBubbleWithTitle(
          IDS_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL_OPEN_MENU_TITLE),
      InAnyContext(CheckViewProperty(
          HelpBubbleView::kBodyTextIdForTesting, &views::Label::GetText,
          l10n_util::GetStringUTF16(
              IDS_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL_OPEN_MENU_BODY))),

      // Click the Extensions puzzle button -> opens menu and advances to Step 3
      // anchored specifically to "Sample Extension" (not the alphabetically
      // earlier entries that also have visible site permissions buttons).
      PressButton(kExtensionsMenuButtonElementId),
      WaitForShow(kExtensionsMenuMainPageElementId),
      WaitForHelpBubbleWithTitle(
          IDS_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL_SELECT_EXTENSION_TITLE),
      CheckView(kExtensionsMenuMainPageElementId,
                [alpha_id, beta_id](ExtensionsMenuMainPageView* main_page) {
                  auto* const alpha_entry = main_page->GetMenuEntry(alpha_id);
                  auto* const beta_entry = main_page->GetMenuEntry(beta_id);
                  return alpha_entry &&
                         alpha_entry->site_permissions_button()->GetVisible() &&
                         beta_entry &&
                         beta_entry->site_permissions_button()->GetVisible();
                }),
      CheckHelpBubbleAnchoredToMenuEntry(eligible_id),
      InAnyContext(CheckViewProperty(
          HelpBubbleView::kBodyTextIdForTesting, &views::Label::GetText,
          l10n_util::GetStringUTF16(
              IDS_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL_SELECT_EXTENSION_BODY))),

      // Click "Only when you click the extension" on the target extension row
      // -> opens the site permissions page and advances to Step 4.
      NameViewRelative(
          kExtensionsMenuMainPageElementId, kTargetSitePermissionsButtonName,
          [eligible_id](ExtensionsMenuMainPageView* page) -> views::View* {
            return page->GetMenuEntry(eligible_id)->site_permissions_button();
          }),
      PressButton(kTargetSitePermissionsButtonName),
      WaitForShow(kExtensionsMenuSiteAccessSectionElementId),
      WaitForHelpBubbleWithTitle(
          IDS_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL_CHOOSE_ACCESS_TITLE),
      InAnyContext(CheckViewProperty(
          HelpBubbleView::kBodyTextIdForTesting, &views::Label::GetText,
          l10n_util::GetStringUTF16(
              IDS_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL_CHOOSE_ACCESS_BODY))),
      InAnyContext(CheckViewProperty(HelpBubbleView::kDefaultButtonIdForTesting,
                                     &views::LabelButton::GetText,
                                     l10n_util::GetStringUTF16(IDS_DONE))),

      // Click "Done" on Step 4 -> closes only the help bubble and leaves the
      // Extensions Menu open on the site permissions page.
      InAnyContext(PressButton(HelpBubbleView::kDefaultButtonIdForTesting)),
      InAnyContext(WaitForHide(HelpBubbleView::kHelpBubbleElementIdForTesting)),
      EnsurePresent(kExtensionsMenuSiteAccessSectionElementId), Check([this]() {
        return GetExtensionsToolbarDesktop()->IsExtensionsMenuShowing();
      }),

      // Close the menu and navigate to another eligible URL -> promo should not
      // show again in this profile.
      Do([this]() {
        GetExtensionsToolbarDesktop()->CloseExtensionsMenuIfOpen();
      }),
      WaitForHide(kExtensionsMenuSiteAccessSectionElementId),
      NavigateWebContents(kTab, second_eligible_url),
      CheckPromoRequested(
          feature_engagement::kIPHExtensionsManageSiteAccessTutorial, false));

  histogram_tester.ExpectUniqueSample(
      "Tutorial.ExtensionsManageSiteAccess.IPHLinkClicked", true, 1);
}

// Tests that clicking the Extensions puzzle icon directly while Step 1 is
// showing skips Step 2, scrolls the menu past alphabetically earlier entries
// with visible site permissions buttons to the target extension row, and
// anchors Step 3 to it directly.
// TODO(crbug.com/593050976): Flaky on Linux.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_DirectPuzzleClickSkipsStep2AndScrollsToEntry \
  DISABLED_DirectPuzzleClickSkipsStep2AndScrollsToEntry
#else
#define MAYBE_DirectPuzzleClickSkipsStep2AndScrollsToEntry \
  DirectPuzzleClickSkipsStep2AndScrollsToEntry
#endif
IN_PROC_BROWSER_TEST_F(ExtensionsManageSiteAccessTutorialInteractiveTest,
                       MAYBE_DirectPuzzleClickSkipsStep2AndScrollsToEntry) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab);
  // Install several alphabetically earlier extensions requesting example.com
  // (with granted access so their site permissions buttons are visible) so the
  // target extension is below the initial scroll viewport in the menu.
  for (int i = 0; i < 10; ++i) {
    ASSERT_TRUE(InstallTestExtension(base::StringPrintf("Filler %02d", i),
                                     "*://example.com/*",
                                     /*withhold_on_install=*/false));
  }
  scoped_refptr<const extensions::Extension> eligible_extension =
      InstallTestExtension("Zeta Extension", "*://example.com/*");
  ASSERT_TRUE(eligible_extension);
  const extensions::ExtensionId eligible_id = eligible_extension->id();

  const GURL eligible_url =
      embedded_test_server()->GetURL("example.com", "/title1.html");

  using user_education::HelpBubbleView;

  RunTestSequence(
      InstrumentTab(kTab), NavigateWebContents(kTab, eligible_url),
      WaitForPromo(feature_engagement::kIPHExtensionsManageSiteAccessTutorial),

      // Click the puzzle icon directly without clicking "Show me how".
      PressButton(kExtensionsMenuButtonElementId),
      WaitForShow(kExtensionsMenuMainPageElementId),
      // Step 2 should be skipped; Step 3 should be showing immediately.
      WaitForHelpBubbleWithTitle(
          IDS_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL_SELECT_EXTENSION_TITLE),
      // Verify the menu scrolled so the target extension row is visible and
      // Step 3 is anchored to it specifically.
      CheckView(kExtensionsMenuMainPageElementId,
                [eligible_id](ExtensionsMenuMainPageView* main_page) {
                  ExtensionsMenuEntryView* entry =
                      main_page->GetMenuEntry(eligible_id);
                  return entry && !entry->GetVisibleBounds().IsEmpty();
                }),
      CheckHelpBubbleAnchoredToMenuEntry(eligible_id),

      // Advance to Step 4 and finish.
      NameViewRelative(
          kExtensionsMenuMainPageElementId, kTargetSitePermissionsButtonName,
          [eligible_id](ExtensionsMenuMainPageView* page) -> views::View* {
            return page->GetMenuEntry(eligible_id)->site_permissions_button();
          }),
      PressButton(kTargetSitePermissionsButtonName),
      WaitForShow(kExtensionsMenuSiteAccessSectionElementId),
      WaitForHelpBubbleWithTitle(
          IDS_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL_CHOOSE_ACCESS_TITLE),
      InAnyContext(PressButton(HelpBubbleView::kDefaultButtonIdForTesting)),
      InAnyContext(WaitForHide(HelpBubbleView::kHelpBubbleElementIdForTesting)),
      Check([this]() {
        return GetExtensionsToolbarDesktop()->IsExtensionsMenuShowing();
      }));
}

// Tests that closing the Extensions Menu during Step 3 cancels the tutorial,
// hides the help bubble, releases `manage_site_access_promo_handle_`, and does
// not re-show the promo on subsequent navigations.
IN_PROC_BROWSER_TEST_F(ExtensionsManageSiteAccessTutorialInteractiveTest,
                       ClosingMenuMidTutorialCancelsAndReleasesPromoHandle) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab);
  scoped_refptr<const extensions::Extension> eligible_extension =
      InstallTestExtension("Sample Extension", "*://example.com/*");
  ASSERT_TRUE(eligible_extension);
  const extensions::ExtensionId eligible_id = eligible_extension->id();

  const GURL eligible_url1 =
      embedded_test_server()->GetURL("example.com", "/title1.html");
  const GURL eligible_url2 =
      embedded_test_server()->GetURL("example.com", "/title2.html");

  using user_education::HelpBubbleView;
  base::HistogramTester histogram_tester;

  RunTestSequence(
      InstrumentTab(kTab), NavigateWebContents(kTab, eligible_url1),
      WaitForPromo(feature_engagement::kIPHExtensionsManageSiteAccessTutorial),
      PressButton(kExtensionsMenuButtonElementId),
      WaitForShow(kExtensionsMenuMainPageElementId),
      WaitForHelpBubbleWithTitle(
          IDS_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL_SELECT_EXTENSION_TITLE),
      Check([this, eligible_id]() {
        return BrowserUserEducationInterface::From(browser())
                   ->IsFeaturePromoActive(
                       feature_engagement::
                           kIPHExtensionsManageSiteAccessTutorial) &&
               GetExtensionsToolbarDesktop()
                       ->manage_site_access_tutorial_extension_id() ==
                   eligible_id;
      }),

      // Close the menu mid-tutorial -> tutorial cancels and releases the promo
      // handle.
      Do([this]() {
        GetExtensionsToolbarDesktop()->CloseExtensionsMenuIfOpen();
      }),
      WaitForHide(kExtensionsMenuMainPageElementId),
      InAnyContext(WaitForHide(HelpBubbleView::kHelpBubbleElementIdForTesting)),
      Check([this]() {
        return !BrowserUserEducationInterface::From(browser())
                    ->IsFeaturePromoActive(
                        feature_engagement::
                            kIPHExtensionsManageSiteAccessTutorial) &&
               !GetExtensionsToolbarDesktop()
                    ->manage_site_access_tutorial_extension_id()
                    .has_value();
      }),

      // Promo must not show again in this profile after being aborted.
      NavigateWebContents(kTab, eligible_url2),
      CheckPromoRequested(
          feature_engagement::kIPHExtensionsManageSiteAccessTutorial, false));

  histogram_tester.ExpectUniqueSample(
      "Tutorial.ExtensionsManageSiteAccess.Completion", false, 1);
}

// Tests that uninstalling the target extension while Step 1 is showing aborts
// the promo even when the Extensions toolbar button stays visible for another
// installed extension.
IN_PROC_BROWSER_TEST_F(ExtensionsManageSiteAccessTutorialInteractiveTest,
                       UninstallingTargetExtensionAbortsPromo) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab);
  // Keep a second extension installed so the puzzle icon stays visible when the
  // target extension is uninstalled.
  ASSERT_TRUE(InstallTestExtension("Other Extension", "*://other-allowed.com/*",
                                   /*withhold_on_install=*/false));
  scoped_refptr<const extensions::Extension> eligible_extension =
      InstallTestExtension("Sample Extension", "*://example.com/*");
  ASSERT_TRUE(eligible_extension);
  const extensions::ExtensionId eligible_id = eligible_extension->id();

  const GURL eligible_url =
      embedded_test_server()->GetURL("example.com", "/title1.html");
  base::HistogramTester histogram_tester;

  RunTestSequence(
      InstrumentTab(kTab), NavigateWebContents(kTab, eligible_url),
      WaitForPromo(feature_engagement::kIPHExtensionsManageSiteAccessTutorial),
      Do([this, eligible_id]() {
        extensions::ExtensionRegistrar::Get(browser()->GetProfile())
            ->UninstallExtension(
                eligible_id, extensions::UNINSTALL_REASON_FOR_TESTING, nullptr);
      }),
      InAnyContext(WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting)),
      EnsurePresent(kExtensionsMenuButtonElementId), Check([this]() {
        return !BrowserUserEducationInterface::From(browser())
                    ->IsFeaturePromoActive(
                        feature_engagement::
                            kIPHExtensionsManageSiteAccessTutorial);
      }));

  histogram_tester.ExpectTotalCount(
      "Tutorial.ExtensionsManageSiteAccess.IPHLinkClicked", 0);
}

// Tests that aborting Step 1 by navigating away without clicking a button
// puts the promo on User Education's abort cooldown and does not record
// IPHLinkClicked.
IN_PROC_BROWSER_TEST_F(ExtensionsManageSiteAccessTutorialInteractiveTest,
                       NavigationAbortPreventsImmediateReshow) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab);
  ASSERT_TRUE(InstallTestExtension("Sample Extension", "*://example.com/*"));

  const GURL eligible_url =
      embedded_test_server()->GetURL("example.com", "/title1.html");
  const GURL other_url =
      embedded_test_server()->GetURL("other.com", "/title1.html");

  base::HistogramTester histogram_tester;

  RunTestSequence(
      InstrumentTab(kTab), NavigateWebContents(kTab, eligible_url),
      WaitForPromo(feature_engagement::kIPHExtensionsManageSiteAccessTutorial),

      // Navigate away to abort the promo without clicking a button.
      NavigateWebContents(kTab, other_url),
      InAnyContext(WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting)),

      // Navigating back immediately must not re-show the promo.
      NavigateWebContents(kTab, eligible_url),
      CheckPromoRequested(
          feature_engagement::kIPHExtensionsManageSiteAccessTutorial, false));

  histogram_tester.ExpectTotalCount(
      "Tutorial.ExtensionsManageSiteAccess.IPHLinkClicked", 0);
}

// Tests that clicking "Remind me later" on Step 1 snoozes the promo, records
// IPHLinkClicked=false, prevents immediate reshow, and allows reshowing after
// the snooze cooldown elapses.
IN_PROC_BROWSER_TEST_F(ExtensionsManageSiteAccessTutorialInteractiveTest,
                       SnoozeDefersPromoAndReshowsAfterCooldown) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab);
  ASSERT_TRUE(InstallTestExtension("Sample Extension", "*://example.com/*"));

  const GURL eligible_url1 =
      embedded_test_server()->GetURL("example.com", "/title1.html");
  const GURL eligible_url2 =
      embedded_test_server()->GetURL("example.com", "/title2.html");
  const base::TimeDelta cooldown =
      std::max(user_education::features::GetSnoozeDuration(),
               user_education::features::GetLowPriorityCooldown()) +
      base::Hours(1);
  base::HistogramTester histogram_tester;

  RunTestSequence(
      InstrumentTab(kTab), NavigateWebContents(kTab, eligible_url1),
      WaitForPromo(feature_engagement::kIPHExtensionsManageSiteAccessTutorial),
      PressNonDefaultPromoButton(),
      InAnyContext(WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting)),
      NavigateWebContents(kTab, eligible_url2),
      CheckPromoRequested(
          feature_engagement::kIPHExtensionsManageSiteAccessTutorial, false),

      // After the snooze and low-priority cooldown elapse, navigating to an
      // eligible site re-shows Step 1.
      AdvanceTime(cooldown), NavigateWebContents(kTab, eligible_url1),
      WaitForPromo(feature_engagement::kIPHExtensionsManageSiteAccessTutorial));

  histogram_tester.ExpectUniqueSample(
      "Tutorial.ExtensionsManageSiteAccess.IPHLinkClicked", false, 1);
}

// Tests that navigating between two pages on an eligible site while the first
// promo request is still queued (during the user-education idle delay) does not
// let the canceled first request's async callback wipe the target extension ID
// for the second request.
IN_PROC_BROWSER_TEST_F(ExtensionsManageSiteAccessTutorialInteractiveTest,
                       QueuedPromoRapidNavigationTargetsCorrectExtension) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab);
  // Install an alphabetically earlier extension that already has site access on
  // example.com so the demo fallback would wrongly pick it if the target
  // extension ID were cleared.
  ASSERT_TRUE(InstallTestExtension("Alpha Extension", "*://example.com/*",
                                   /*withhold_on_install=*/false));
  scoped_refptr<const extensions::Extension> eligible_extension =
      InstallTestExtension("Sample Extension", "*://example.com/*");
  ASSERT_TRUE(eligible_extension);
  const extensions::ExtensionId eligible_id = eligible_extension->id();

  const GURL eligible_url1 =
      embedded_test_server()->GetURL("example.com", "/title1.html");
  const GURL eligible_url2 =
      embedded_test_server()->GetURL("example.com", "/title2.html");

  RunTestSequence(
      InstrumentTab(kTab),
      // Simulate recent keyboard input so `UserNotActivePrecondition` queues
      // the promo behind the idle delay rather than showing it immediately.
      Check([this]() {
        return ui_test_utils::SendKeyPressSync(browser(),
                                               ui::KeyboardCode::VKEY_SPACE,
                                               false, false, false, false);
      }),
      NavigateWebContents(kTab, eligible_url1), Check([this]() {
        auto* const user_ed = BrowserUserEducationInterface::From(browser());
        return user_ed->IsFeaturePromoQueued(
                   feature_engagement::
                       kIPHExtensionsManageSiteAccessTutorial) &&
               !user_ed->IsFeaturePromoActive(
                   feature_engagement::kIPHExtensionsManageSiteAccessTutorial);
      }),

      // Immediately navigate to another page on the same site before the idle
      // delay elapses, canceling the first queued promo and queueing a second.
      NavigateWebContents(kTab, eligible_url2), AdvanceTime(base::Seconds(5)),
      WaitForPromo(feature_engagement::kIPHExtensionsManageSiteAccessTutorial),

      // Continue into the tutorial and verify Step 3 still targets "Sample
      // Extension" rather than falling back to "Alpha Extension".
      PressDefaultPromoButton(),
      WaitForHelpBubbleWithTitle(
          IDS_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL_OPEN_MENU_TITLE),
      PressButton(kExtensionsMenuButtonElementId),
      WaitForShow(kExtensionsMenuMainPageElementId),
      WaitForHelpBubbleWithTitle(
          IDS_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL_SELECT_EXTENSION_TITLE),
      CheckHelpBubbleAnchoredToMenuEntry(eligible_id));
}

// Tests that switching to a second browser window in the same profile and
// navigating, switching tabs, or opening the Extensions Menu in that second
// window does not abort or hijack an active Manage Site Access promo in the
// first window.
IN_PROC_BROWSER_TEST_F(ExtensionsManageSiteAccessTutorialInteractiveTest,
                       SecondWindowNavigationDoesNotAbortPromo) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kWindowATab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kWindowBTab1);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kWindowBTab2);

  ASSERT_TRUE(InstallTestExtension("Alpha Extension", "*://example.com/*",
                                   /*withhold_on_install=*/false));
  scoped_refptr<const extensions::Extension> eligible_extension =
      InstallTestExtension("Sample Extension", "*://example.com/*");
  ASSERT_TRUE(eligible_extension);
  const extensions::ExtensionId eligible_id = eligible_extension->id();

  BrowserWindowInterface* const second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);

  const GURL eligible_url =
      embedded_test_server()->GetURL("example.com", "/title1.html");
  const GURL other_url1 =
      embedded_test_server()->GetURL("other.com", "/title1.html");
  const GURL other_url2 =
      embedded_test_server()->GetURL("other.com", "/title2.html");

  RunTestSequence(
      InstrumentTab(kWindowATab),
      InstrumentTab(kWindowBTab1, 0, second_browser),

      // Start the promo in WindowA (`browser()`).
      NavigateWebContents(kWindowATab, eligible_url),
      WaitForPromo(feature_engagement::kIPHExtensionsManageSiteAccessTutorial),

      // Activate WindowB, issue a cross-document navigation in WindowB's tab,
      // open/switch to another tab in WindowB, and open/close WindowB's
      // Extensions Menu.
      Do([second_browser]() { second_browser->GetWindow()->Activate(); }),
      InAnyContext(NavigateWebContents(kWindowBTab1, other_url1)),
      AddInstrumentedTab(kWindowBTab2, other_url2, 1, second_browser),
      Do([second_browser]() {
        auto* const second_toolbar =
            BrowserView::GetBrowserViewForBrowser(second_browser)
                ->toolbar()
                ->extensions_container_for_testing();
        second_toolbar->ToggleExtensionsMenu();
        second_toolbar->CloseExtensionsMenuIfOpen();
      }),

      // Verify the promo remains active and anchored in WindowA, and can still
      // continue into Step 3 targeting "Sample Extension".
      CheckPromoActive(
          feature_engagement::kIPHExtensionsManageSiteAccessTutorial, true),
      EnsurePresent(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      PressButton(kExtensionsMenuButtonElementId),
      WaitForShow(kExtensionsMenuMainPageElementId),
      WaitForHelpBubbleWithTitle(
          IDS_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL_SELECT_EXTENSION_TITLE),
      CheckHelpBubbleAnchoredToMenuEntry(eligible_id),
      Check([this, eligible_id]() {
        return GetExtensionsToolbarDesktop()
                   ->manage_site_access_tutorial_extension_id() == eligible_id;
      }));

  CloseBrowserSynchronously(second_browser);
}

// Tests that if the target extension's site permissions button is no longer
// visible when the Extensions Menu opens, the tutorial's NameElements callback
// names nullptr and aborts the tutorial cleanly without hitting NOTREACHED().
IN_PROC_BROWSER_TEST_F(ExtensionsManageSiteAccessTutorialInteractiveTest,
                       TutorialAbortsCleanlyWhenTargetEntryUnavailable) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab);
  ASSERT_TRUE(InstallTestExtension("Sample Extension", "*://example.com/*"));

  const GURL eligible_url =
      embedded_test_server()->GetURL("example.com", "/title1.html");
  base::HistogramTester histogram_tester;

  RunTestSequence(
      InstrumentTab(kTab), NavigateWebContents(kTab, eligible_url),
      WaitForPromo(feature_engagement::kIPHExtensionsManageSiteAccessTutorial),
      PressDefaultPromoButton(),
      WaitForHelpBubbleWithTitle(
          IDS_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL_OPEN_MENU_TITLE),

      // Block all extensions on example.com so the target entry's
      // `site_permissions_button()` is hidden when the menu opens.
      Do([this, eligible_url]() {
        extensions::PermissionsManager::Get(browser()->GetProfile())
            ->UpdateUserSiteSetting(url::Origin::Create(eligible_url),
                                    extensions::PermissionsManager::
                                        UserSiteSetting::kBlockAllExtensions);
      }),
      PressButton(kExtensionsMenuButtonElementId),
      WaitForShow(kExtensionsMenuMainPageElementId),
      InAnyContext(WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting)),
      Check([this]() {
        return !BrowserUserEducationInterface::From(browser())
                    ->IsFeaturePromoActive(
                        feature_engagement::
                            kIPHExtensionsManageSiteAccessTutorial) &&
               !GetExtensionsToolbarDesktop()
                    ->manage_site_access_tutorial_extension_id()
                    .has_value();
      }));

  histogram_tester.ExpectUniqueSample(
      "Tutorial.ExtensionsManageSiteAccess.Completion", false, 1);
}

class ExtensionsManageSiteAccessTutorialFlagDisabledInteractiveTest
    : public ExtensionsManageSiteAccessTutorialInteractiveTest {
 public:
  ExtensionsManageSiteAccessTutorialFlagDisabledInteractiveTest()
      : ExtensionsManageSiteAccessTutorialInteractiveTest(
            /*enable_install_site_access_options=*/false) {}
};

// Tests that the promo does not trigger when kExtensionInstallSiteAccessOptions
// is disabled.
IN_PROC_BROWSER_TEST_F(
    ExtensionsManageSiteAccessTutorialFlagDisabledInteractiveTest,
    DoesNotShowWhenFeatureDisabled) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab);
  ASSERT_TRUE(InstallTestExtension("Sample Extension", "*://example.com/*"));

  const GURL eligible_url =
      embedded_test_server()->GetURL("example.com", "/title1.html");

  RunTestSequence(
      InstrumentTab(kTab), NavigateWebContents(kTab, eligible_url),
      CheckPromoRequested(
          feature_engagement::kIPHExtensionsManageSiteAccessTutorial, false));
}

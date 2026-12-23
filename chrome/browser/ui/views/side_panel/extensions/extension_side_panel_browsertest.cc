// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/feature_list.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/json/json_reader.h"
#include "base/memory/ref_counted.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/icu_test_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/extensions/api/side_panel/side_panel_api.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_context_menu_model.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/extension_util.h"
#include "chrome/browser/extensions/extension_view_host_factory.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_registry.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_session.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/extensions/extension_action_test_helper.h"
#include "chrome/browser/ui/extensions/extension_side_panel_coordinator.h"
#include "chrome/browser/ui/extensions/extension_side_panel_manager.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_observer.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/toolbar/toolbar_action_view_model.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_button.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_desktop.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/browser/ui/views/side_panel/side_panel_coordinator.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/crx_file/id_util.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/extension_function.h"
#include "extensions/browser/extension_host_test_helper.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/test_event_router_observer.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/browser/test_image_loader.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/mojom/view_type.mojom-shared.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/result_catcher.h"
#include "extensions/test/test_extension_dir.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/actions/actions.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/event.h"
#include "ui/events/event_utils.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/select_file_dialog_factory.h"
#include "ui/shell_dialogs/select_file_policy.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view_utils.h"

namespace extensions {
namespace {
enum class CommandState {
  kAbsent,    // The command is not present in the menu.
  kEnabled,   // The command is present, and enabled.
  kDisabled,  // The command is present, and disabled.
};

CommandState GetCommandState(const ExtensionContextMenuModel& menu,
                             int command_id) {
  bool is_present = menu.GetIndexOfCommandId(command_id).has_value();
  bool is_visible = menu.IsCommandIdVisible(command_id);

  // The command is absent if the menu entry is not present, or the entry is
  // not visible.
  if (!is_present || !is_visible) {
    return CommandState::kAbsent;
  }

  bool is_enabled = menu.IsCommandIdEnabled(command_id);
  if (!is_enabled) {
    return CommandState::kDisabled;
  }

  return CommandState::kEnabled;
}

SidePanelEntry::Key GetKey(const ExtensionId& id) {
  return SidePanelEntry::Key(SidePanelEntry::Id::kExtension, id);
}

// A class which waits on various SidePanelEntryObserver events.
class TestSidePanelEntryWaiter : public SidePanelEntryObserver {
 public:
  explicit TestSidePanelEntryWaiter(SidePanelEntry* entry) {
    side_panel_entry_observation_.Observe(entry);
  }

  ~TestSidePanelEntryWaiter() override = default;
  TestSidePanelEntryWaiter(const TestSidePanelEntryWaiter& other) = delete;
  TestSidePanelEntryWaiter& operator=(const TestSidePanelEntryWaiter& other) =
      delete;

  void WaitForEntryShown() { entry_shown_run_loop_.Run(); }

  void WaitForEntryHidden() { entry_hidden_run_loop_.Run(); }

 private:
  void OnEntryShown(SidePanelEntry* entry) override {
    entry_shown_run_loop_.QuitWhenIdle();
  }

  void OnEntryHidden(SidePanelEntry* entry,
                     SidePanelEntryHideReason reason) override {
    entry_hidden_run_loop_.QuitWhenIdle();
  }

  base::RunLoop entry_shown_run_loop_;
  base::RunLoop entry_hidden_run_loop_;
  base::ScopedObservation<SidePanelEntry, SidePanelEntryObserver>
      side_panel_entry_observation_{this};
};

// A class which waits for an extension's SidePanelEntry to be registered and/or
// deregistered.
class ExtensionSidePanelRegistryWaiter {
 public:
  ExtensionSidePanelRegistryWaiter(SidePanelRegistry* registry,
                                   const ExtensionId& extension_id)
      : registry_(registry), extension_id_(extension_id) {}

  ~ExtensionSidePanelRegistryWaiter() = default;
  ExtensionSidePanelRegistryWaiter(
      const ExtensionSidePanelRegistryWaiter& other) = delete;
  ExtensionSidePanelRegistryWaiter& operator=(
      const ExtensionSidePanelRegistryWaiter& other) = delete;

  SidePanelEntry::Key GetKey() {
    return SidePanelEntry::Key(SidePanelEntry::Id::kExtension, extension_id_);
  }

  // Waits until the entry for `extension_id_` is registered.
  void WaitForRegistration() {
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return registry_->GetEntryForKey(GetKey()); }));
  }

  // Waits until the entry for `extension_id_` is deregistered.
  void WaitForDeregistration() {
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !registry_->GetEntryForKey(GetKey()); }));
  }

 private:
  raw_ptr<SidePanelRegistry> registry_;
  ExtensionId extension_id_;
};

class ExtensionSidePanelBrowserTest : public ExtensionBrowserTest {
 protected:
  int GetCurrentTabId() {
    return ExtensionTabUtil::GetTabId(
        browser()->GetTabStripModel()->GetActiveWebContents());
  }

  int GetCurrentWindowId() { return ExtensionTabUtil::GetWindowId(browser()); }

  SidePanelRegistry* GetCurrentTabRegistry() {
    return SidePanelRegistry::GetDeprecated(
        browser()->GetTabStripModel()->GetActiveWebContents());
  }

  void OpenNewForegroundTab() {
    int tab_count = browser()->GetTabStripModel()->count();
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), GURL("http://example.com"),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
    ASSERT_EQ(tab_count + 1, browser()->GetTabStripModel()->count());
  }

  // Calls chrome.sidePanel.setOptions() for the given `extension`, `path` and
  // `enabled` and returns when the API call is complete.
  void RunSetOptions(const Extension& extension,
                     std::optional<int> tab_id,
                     std::optional<std::string> path,
                     bool enabled) {
    auto function = base::MakeRefCounted<SidePanelSetOptionsFunction>();
    function->set_extension(&extension);

    std::string tab_id_arg =
        tab_id.has_value() ? base::StringPrintf(R"("tabId":%d,)", *tab_id) : "";
    std::string path_arg =
        path.has_value() ? base::StringPrintf(R"("path":"%s",)", path->c_str())
                         : "";
    std::string args =
        base::StringPrintf(R"([{%s%s"enabled":%s}])", tab_id_arg.c_str(),
                           path_arg.c_str(), base::ToString(enabled));
    EXPECT_TRUE(api_test_utils::RunFunction(function.get(), args, profile()))
        << function->GetError();
  }

  // Calls chrome.sidePanel.setPanelBehavior() for the given `extension` and
  // `openPanelOnActionClick`, and returns when the API call is complete.
  void RunSetPanelBehavior(const Extension& extension,
                           bool openPanelOnActionClick) {
    auto function = base::MakeRefCounted<SidePanelSetPanelBehaviorFunction>();
    function->set_extension(&extension);

    std::string args =
        base::StringPrintf(R"([{"openPanelOnActionClick":%s}])",
                           base::ToString(openPanelOnActionClick));
    EXPECT_TRUE(api_test_utils::RunFunction(function.get(), args, profile()))
        << function->GetError();
  }

  // Shows a side panel entry and waits for the entry to be shown.
  void ShowEntryAndWait(SidePanelRegistry& registry,
                        const SidePanelEntry::Key& key) {
    TestSidePanelEntryWaiter extension_entry_waiter(
        registry.GetEntryForKey(key));
    SidePanelUI* const side_panel_ui = GetSidePanelUI();
    side_panel_ui->Show(key);
    extension_entry_waiter.WaitForEntryShown();
    EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(key));
  }

  void ShowEntryAndWait(const SidePanelEntry::Key& key) {
    ShowEntryAndWait(*SidePanelRegistry::From(browser()), key);
  }

  // Displays the contextual entry correspodning to `key` in the currently-
  // active tab.
  void ShowContextualEntryAndWait(const SidePanelEntry::Key& key) {
    ShowEntryAndWait(*SidePanelRegistry::GetDeprecated(
                         browser()->GetTabStripModel()->GetActiveWebContents()),
                     key);
  }

  actions::ActionItem* GetActionItemForExtension(
      const extensions::Extension* extension,
      BrowserActions* browser_actions) {
    std::optional<actions::ActionId> extension_action_id =
        actions::ActionIdMap::StringToActionId(
            GetKey(extension->id()).ToString());
    EXPECT_TRUE(extension_action_id.has_value());
    actions::ActionItem* action_item = actions::ActionManager::Get().FindAction(
        extension_action_id.value(), browser_actions->root_action_item());
    return action_item;
  }

  // Returns the platform-abstract extensions container for `browser()`. This
  // works regardless of whether the toolbar hosts the Views-based
  // ExtensionsToolbarDesktop or the WebUI extensions container.
  ExtensionsContainer* GetExtensionsContainer() {
    ExtensionsContainer* container = ExtensionsContainer::From(*browser());
    CHECK(container);
    return container;
  }

  // Returns the view model for the action of `extension_id`.
  ToolbarActionViewModel* GetActionViewModel(const ExtensionId& extension_id) {
    ToolbarActionViewModel* view_model =
        GetExtensionsContainer()->GetActionForId(extension_id);
    CHECK(view_model) << "No toolbar action for extension " << extension_id;
    return view_model;
  }

  void WaitForSidePanelClose() {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return BrowserView::GetBrowserViewForBrowser(browser())
                 ->side_panel()
                 ->state() == SidePanel::State::kClosed;
    }));
  }

  extensions::ExtensionContextMenuModel* GetContextMenuForExtension(
      const ExtensionId& extension_id) {
    return static_cast<extensions::ExtensionContextMenuModel*>(
        GetActionViewModel(extension_id)
            ->GetContextMenu(extensions::ExtensionContextMenuModel::
                                 ContextMenuSource::kMenuItem));
  }

  ExtensionSidePanelCoordinator* GetCoordinator(
      const ExtensionId& extension_id,
      content::WebContents* web_contents) {
    auto* manager = web_contents
                        ? ExtensionSidePanelManager::From(
                              tabs::TabInterface::GetFromContents(web_contents))
                        : ExtensionSidePanelManager::From(browser());
    return manager->GetExtensionCoordinatorForTesting(extension_id);
  }

  // Runs a script in the extension's side panel WebContents to retrieve the
  // value of document.sidePanelTemp.
  std::string GetGlobalVariableInExtensionSidePanel(
      const ExtensionId& extension_id,
      content::WebContents* web_contents) {
    auto* extension_coordinator = GetCoordinator(extension_id, web_contents);

    static constexpr char kScript[] = R"(
      document.sidePanelTemp ? document.sidePanelTemp : 'undefined';
    )";

    return content::EvalJs(
               extension_coordinator->GetHostWebContentsForTesting(), kScript)
        .ExtractString();
  }

  // Runs a script in the extension's side panel WebContents to set the value of
  // document.sidePanelTemp to `value`.
  void SetGlobalVariableInExtensionSidePanel(const ExtensionId& extension_id,
                                             content::WebContents* web_contents,
                                             const std::string& value) {
    auto* extension_coordinator = GetCoordinator(extension_id, web_contents);

    std::string script =
        base::StringPrintf(R"(document.sidePanelTemp = "%s";)", value.c_str());
    ASSERT_TRUE(content::ExecJs(
        extension_coordinator->GetHostWebContentsForTesting(), script.c_str()));
  }

  SidePanelUI* GetSidePanelUI() { return SidePanelUI::From(browser()); }
};

// Test that only extensions with side panel content will have a SidePanelEntry
// registered.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       ExtensionEntryVisibleInSidePanel) {
  // Load two extensions: one with a side panel entry in its manifest and one
  // without.
  scoped_refptr<const extensions::Extension> no_side_panel_extension =
      LoadExtension(test_data_dir_.AppendASCII("common/background_script"));
  ASSERT_TRUE(no_side_panel_extension);

  scoped_refptr<const extensions::Extension> side_panel_extension =
      LoadExtension(
          test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(side_panel_extension);

  // Check if ActionItem is created.
  BrowserActions* browser_actions = BrowserActions::From(browser());
  actions::ActionItem* action_item =
      GetActionItemForExtension(side_panel_extension.get(), browser_actions);
  EXPECT_EQ(action_item->GetText(),
            base::UTF8ToUTF16(side_panel_extension->short_name()));
  EXPECT_FALSE(action_item->GetImage().IsEmpty());

  std::optional<actions::ActionId> no_side_panel_extension_action_id =
      actions::ActionIdMap::StringToActionId(
          GetKey(no_side_panel_extension->id()).ToString());

  EXPECT_FALSE(no_side_panel_extension_action_id.has_value());

  SidePanelRegistry* const global_registry = SidePanelRegistry::From(browser());

  // Check that only the extension with the side panel entry in its manifest is
  // shown as an entry in the global side panel registry.
  EXPECT_TRUE(global_registry->GetEntryForKey(SidePanelEntry::Key(
      SidePanelEntry::Id::kExtension, side_panel_extension->id())));
  EXPECT_FALSE(global_registry->GetEntryForKey(SidePanelEntry::Key(
      SidePanelEntry::Id::kExtension, no_side_panel_extension->id())));

  // Unloading the extension should remove it from the registry.
  UnloadExtension(side_panel_extension->id());
  EXPECT_FALSE(global_registry->GetEntryForKey(SidePanelEntry::Key(
      SidePanelEntry::Id::kExtension, side_panel_extension->id())));

  // Check if ActionItem is deleted.
  action_item =
      GetActionItemForExtension(side_panel_extension.get(), browser_actions);
  EXPECT_FALSE(action_item);
  // The other ActionItems should not be deleted.
  EXPECT_GE(
      browser_actions->root_action_item()->GetChildren().children().size(),
      1UL);
}

// Test that an extension's view is shown/behaves correctly in the side panel.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       ExtensionViewVisibleInsideSidePanel) {
  ExtensionTestMessageListener default_path_listener("default_path");

  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);

  SidePanelEntry::Key extension_key = GetKey(extension->id());
  SidePanelRegistry* const global_registry = SidePanelRegistry::From(browser());
  SidePanelEntry* const extension_entry =
      global_registry->GetEntryForKey(extension_key);
  ASSERT_TRUE(extension_entry);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());

  // The key for the extension should be registered, but the side panel isn't
  // shown yet.
  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());

  side_panel_ui->Show(extension_key);

  // Wait until the view in the side panel is active by listening for the
  // message sent from the view's script.
  ASSERT_TRUE(default_path_listener.WaitUntilSatisfied());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Reset the `default_path_listener`.
  default_path_listener.Reset();

  // Close and reopen the side panel. The extension's view should be recreated.
  side_panel_ui->Close();
  WaitForSidePanelClose();
  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
  side_panel_ui->Show(extension_key);

  ASSERT_TRUE(default_path_listener.WaitUntilSatisfied());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Now unload the extension. The key should no longer exist in the global
  // registry and the side panel should close as a result.
  UnloadExtension(extension->id());
  WaitForSidePanelClose();
  EXPECT_FALSE(global_registry->GetEntryForKey(extension_key));
  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
}

IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       UnloadExtensionWithOpenContextualSidePanelClosesPanel) {
  // Use an extension with a toolbar action so unload updates pinned action
  // state while removing the side-panel action item.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/with_action_onclick"));
  ASSERT_TRUE(extension);

  SidePanelEntry::Key extension_key = GetKey(extension->id());
  BrowserActions* browser_actions = BrowserActions::From(browser());
  ASSERT_TRUE(GetActionItemForExtension(extension.get(), browser_actions));

  ToolbarActionsModel* toolbar_model = ToolbarActionsModel::Get(profile());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return toolbar_model->HasAction(extension->id()); }));

  // Create the tab after the browser-scoped side-panel manager. During unload,
  // this keeps the contextual manager alive until after ActionItem removal.
  OpenNewForegroundTab();
  const int tab_id = GetCurrentTabId();
  SidePanelRegistry* contextual_registry = GetCurrentTabRegistry();
  ExtensionSidePanelRegistryWaiter waiter(contextual_registry, extension->id());
  RunSetOptions(*extension, tab_id, "default_path.html", /*enabled=*/true);
  waiter.WaitForRegistration();

  SidePanelUI* const side_panel_ui = GetSidePanelUI();
  ShowContextualEntryAndWait(extension_key);
  ASSERT_TRUE(
      side_panel_ui->IsSidePanelEntryShowing(extension_key, /*for_tab=*/true));

  // Extension disable and removal flows share the same unload notification.
  UnloadExtension(extension->id());
  WaitForSidePanelClose();

  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
  EXPECT_FALSE(contextual_registry->GetEntryForKey(extension_key));
  EXPECT_FALSE(
      SidePanelRegistry::From(browser())->GetEntryForKey(extension_key));
  EXPECT_FALSE(GetActionItemForExtension(extension.get(), browser_actions));
}

// Tests that closing a window with an extension side panel cleanly tears down
// the coordinator and deregisters the entry from the registry without
// use-after-free. Regression test for
// https://issues.chromium.org/issues/570026889.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       CloseWindowWithCachedSidePanelCleanTeardown) {
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);

  SidePanelEntry::Key extension_key = GetKey(extension->id());

  // Create a second browser window so that closing it does not exit the test.
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);

  SidePanelRegistry* const second_registry =
      SidePanelRegistry::From(second_browser);
  ASSERT_TRUE(second_registry);
  SidePanelEntry* const entry = second_registry->GetEntryForKey(extension_key);
  ASSERT_TRUE(entry);

  ExtensionSidePanelCoordinator* const coordinator =
      ExtensionSidePanelManager::From(second_browser)
          ->GetExtensionCoordinatorForTesting(extension->id());
  ASSERT_TRUE(coordinator);

  // Populate a cached view while the side panel is closed. Because the side
  // panel is closed, TearDownPreBrowserWindowDestruction() is a no-op
  // during window closure, ensuring that ~ExtensionSidePanelCoordinator() is
  // what deregisters the entry and tears down the cached view cleanly before
  // ExtensionViewHost is destroyed.
  entry->CacheView(entry->GetContent());
  EXPECT_TRUE(entry->CachedView());
  EXPECT_TRUE(coordinator->GetHostWebContentsForTesting());

  // Close the browser window. During teardown of BrowserWindowFeatures,
  // ExtensionSidePanelManager is destroyed before SidePanelRegistry.
  // The coordinator's destructor must deregister the entry and destroy the
  // cached view cleanly while ExtensionViewHost is still alive.
  CloseBrowserSynchronously(second_browser);
}

// Test that an extension's SidePanelEntry, coordinator, and action item are not
// registered for an incognito window or tab when the extension is not allowed
// to run in incognito.
// Regression test for crbug.com/513758047.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       NoEntryInIncognitoBrowserWithoutIncognitoAccess) {
  // Load an extension that is not allowed to run in incognito.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);
  ASSERT_FALSE(util::IsIncognitoEnabled(extension->id(), profile()));
  SidePanelEntry::Key extension_key = GetKey(extension->id());

  // The extension's entry is registered for the on-the-record browser.
  EXPECT_TRUE(
      SidePanelRegistry::From(browser())->GetEntryForKey(extension_key));

  // Open an incognito browser window.
  BrowserWindowInterface* incognito_browser =
      OpenURLOffTheRecord(browser()->GetProfile(), GURL("about:blank"));
  ASSERT_TRUE(incognito_browser);

  // The extension's entry, coordinator, and action item should not be
  // registered for the incognito window or its active tab.
  EXPECT_FALSE(SidePanelRegistry::From(incognito_browser)
                   ->GetEntryForKey(extension_key));
  EXPECT_FALSE(
      SidePanelRegistry::From(incognito_browser->GetActiveTabInterface())
          ->GetEntryForKey(extension_key));
  EXPECT_FALSE(ExtensionSidePanelManager::From(incognito_browser)
                   ->GetExtensionCoordinatorForTesting(extension->id()));
  EXPECT_FALSE(GetActionItemForExtension(
      extension.get(), BrowserActions::From(incognito_browser)));

  // Enable the extension in incognito while the incognito window is already
  // open.
  {
    TestExtensionRegistryObserver observer(ExtensionRegistry::Get(profile()),
                                           extension->id());
    util::SetIsIncognitoEnabled(extension->id(), profile(), true);
    extension = observer.WaitForExtensionLoaded();
  }
  ASSERT_TRUE(util::IsIncognitoEnabled(extension->id(), profile()));

  // The extension's entry, coordinator, and action item should now be
  // registered for the already-open incognito window (without creating a new
  // side panel registry).
  EXPECT_TRUE(SidePanelRegistry::From(incognito_browser)
                  ->GetEntryForKey(extension_key));
  EXPECT_TRUE(ExtensionSidePanelManager::From(incognito_browser)
                  ->GetExtensionCoordinatorForTesting(extension->id()));
  EXPECT_TRUE(GetActionItemForExtension(
      extension.get(), BrowserActions::From(incognito_browser)));
}

// Test that an extension's SidePanelEntry, coordinator, and action item are
// registered for an incognito window when the extension is allowed to run in
// incognito.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       EntryInIncognitoBrowserWithIncognitoAccess) {
  // Load an extension that is allowed to run in incognito.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"),
      {.allow_in_incognito = true});
  ASSERT_TRUE(extension);
  ASSERT_TRUE(util::IsIncognitoEnabled(extension->id(), profile()));
  SidePanelEntry::Key extension_key = GetKey(extension->id());

  // Open an incognito browser window.
  BrowserWindowInterface* incognito_browser =
      OpenURLOffTheRecord(browser()->GetProfile(), GURL("about:blank"));
  ASSERT_TRUE(incognito_browser);

  // The extension's entry, coordinator, and action item should be registered
  // for the incognito window.
  EXPECT_TRUE(SidePanelRegistry::From(incognito_browser)
                  ->GetEntryForKey(extension_key));
  EXPECT_TRUE(ExtensionSidePanelManager::From(incognito_browser)
                  ->GetExtensionCoordinatorForTesting(extension->id()));
  EXPECT_TRUE(GetActionItemForExtension(
      extension.get(), BrowserActions::From(incognito_browser)));
}

// Test that the shared action item is created when the first SidePanelEntry
// referencing it is registered and removed when the last one is deregistered.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       ActionItemTracksReferencingEntries) {
  // This extension declares no manifest side panel path, so it has no
  // SidePanelEntry and no action item until setOptions() enables one.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/setoptions"));
  ASSERT_TRUE(extension);

  SidePanelEntry::Key extension_key = GetKey(extension->id());
  actions::ActionItem* root_action_item =
      BrowserActions::From(browser())->root_action_item();
  auto action_item_exists = [&]() {
    std::optional<actions::ActionId> action_id =
        actions::ActionIdMap::StringToActionId(extension_key.ToString());
    return action_id.has_value() && actions::ActionManager::Get().FindAction(
                                        *action_id, root_action_item);
  };

  EXPECT_FALSE(action_item_exists());

  const int tab_id = GetCurrentTabId();
  SidePanelRegistry* contextual_registry = GetCurrentTabRegistry();
  {
    ExtensionSidePanelRegistryWaiter waiter(contextual_registry,
                                            extension->id());
    RunSetOptions(*extension, tab_id, "panel_1.html", /*enabled=*/true);
    waiter.WaitForRegistration();
  }
  EXPECT_TRUE(action_item_exists());

  {
    ExtensionSidePanelRegistryWaiter waiter(contextual_registry,
                                            extension->id());
    RunSetOptions(*extension, tab_id, /*path=*/std::nullopt,
                  /*enabled=*/false);
    waiter.WaitForDeregistration();
  }
  EXPECT_FALSE(action_item_exists());
}

// Test that dragging a tab whose contextual side panel is the only entry
// referencing the action item moves the action item to the destination window.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       ActionItemFollowsTabToNewWindow) {
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/setoptions"));
  ASSERT_TRUE(extension);

  OpenNewForegroundTab();
  const tabs::TabInterface* moved_tab =
      browser()->GetTabStripModel()->GetTabAtIndex(1);
  const int tab_id = GetCurrentTabId();
  {
    ExtensionSidePanelRegistryWaiter waiter(GetCurrentTabRegistry(),
                                            extension->id());
    RunSetOptions(*extension, tab_id, "panel_1.html", /*enabled=*/true);
    waiter.WaitForRegistration();
  }

  BrowserActions* first_actions = BrowserActions::From(browser());
  EXPECT_TRUE(GetActionItemForExtension(extension.get(), first_actions));

  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  BrowserActions* second_actions = BrowserActions::From(second_browser);
  EXPECT_FALSE(GetActionItemForExtension(extension.get(), second_actions));

  std::unique_ptr<tabs::TabModel> detached_tab =
      browser()->GetTabStripModel()->DetachTabAtForInsertion(/*index=*/1);
  ASSERT_EQ(moved_tab, detached_tab.get());
  second_browser->GetTabStripModel()->InsertDetachedTabAt(
      /*index=*/1, std::move(detached_tab), AddTabTypes::ADD_NONE);

  // The reference moves with the tab: gone from the source window, present in
  // the destination window.
  EXPECT_FALSE(GetActionItemForExtension(extension.get(), first_actions));
  EXPECT_TRUE(GetActionItemForExtension(extension.get(), second_actions));
}

// Test that closing a window whose tab still has a registered contextual side
// panel entry releases the entry's action item reference without crashing.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       ClosingWindowWithContextualEntryDoesNotCrash) {
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/setoptions"));
  ASSERT_TRUE(extension);

  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  content::WebContents* second_contents =
      second_browser->GetTabStripModel()->GetActiveWebContents();
  {
    ExtensionSidePanelRegistryWaiter waiter(
        SidePanelRegistry::GetDeprecated(second_contents), extension->id());
    RunSetOptions(*extension, ExtensionTabUtil::GetTabId(second_contents),
                  "panel_1.html", /*enabled=*/true);
    waiter.WaitForRegistration();
  }
  EXPECT_TRUE(GetActionItemForExtension(extension.get(),
                                        BrowserActions::From(second_browser)));

  CloseBrowserSynchronously(second_browser);
}

// Test that releasing one of several references to the shared action item keeps
// the item alive, and only the final release removes it.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       ActionItemSurvivesNonLastReferenceRelease) {
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/setoptions"));
  ASSERT_TRUE(extension);

  // Register a contextual entry on two tabs of the same window. Both entries
  // reference the window's single shared action item.
  const int first_tab_id = GetCurrentTabId();
  SidePanelRegistry* first_tab_registry = GetCurrentTabRegistry();
  {
    ExtensionSidePanelRegistryWaiter waiter(first_tab_registry,
                                            extension->id());
    RunSetOptions(*extension, first_tab_id, "panel_1.html", /*enabled=*/true);
    waiter.WaitForRegistration();
  }

  OpenNewForegroundTab();
  const int second_tab_id = GetCurrentTabId();
  SidePanelRegistry* second_tab_registry = GetCurrentTabRegistry();
  {
    ExtensionSidePanelRegistryWaiter waiter(second_tab_registry,
                                            extension->id());
    RunSetOptions(*extension, second_tab_id, "panel_1.html", /*enabled=*/true);
    waiter.WaitForRegistration();
  }

  BrowserActions* browser_actions = BrowserActions::From(browser());
  EXPECT_TRUE(GetActionItemForExtension(extension.get(), browser_actions));

  // Releasing one of the two references leaves the action item in place.
  {
    ExtensionSidePanelRegistryWaiter waiter(second_tab_registry,
                                            extension->id());
    RunSetOptions(*extension, second_tab_id, /*path=*/std::nullopt,
                  /*enabled=*/false);
    waiter.WaitForDeregistration();
  }
  EXPECT_TRUE(GetActionItemForExtension(extension.get(), browser_actions));

  // Releasing the last reference removes the action item.
  {
    ExtensionSidePanelRegistryWaiter waiter(first_tab_registry,
                                            extension->id());
    RunSetOptions(*extension, first_tab_id, /*path=*/std::nullopt,
                  /*enabled=*/false);
    waiter.WaitForDeregistration();
  }
  EXPECT_FALSE(GetActionItemForExtension(extension.get(), browser_actions));
}

// Test that closing a tab whose contextual side panel is showing deregisters
// the entry and releases its action item reference without crashing.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       ClosingTabWithShowingContextualEntryDoesNotCrash) {
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/setoptions"));
  ASSERT_TRUE(extension);

  SidePanelEntry::Key extension_key = GetKey(extension->id());
  OpenNewForegroundTab();
  const int tab_id = GetCurrentTabId();
  {
    ExtensionSidePanelRegistryWaiter waiter(GetCurrentTabRegistry(),
                                            extension->id());
    RunSetOptions(*extension, tab_id, "panel_1.html", /*enabled=*/true);
    waiter.WaitForRegistration();
  }
  ShowContextualEntryAndWait(extension_key);
  ASSERT_TRUE(GetSidePanelUI()->IsSidePanelEntryShowing(extension_key,
                                                        /*for_tab=*/true));
  ASSERT_TRUE(GetActionItemForExtension(extension.get(),
                                        BrowserActions::From(browser())));

  // Closing the active tab triggers the kDelete detach path, which deregisters
  // the showing entry and releases the last reference to the action item.
  browser()->GetTabStripModel()->CloseWebContentsAt(
      browser()->GetTabStripModel()->active_index(),
      TabCloseTypes::CLOSE_USER_GESTURE);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !GetActionItemForExtension(extension.get(),
                                      BrowserActions::From(browser()));
  }));
}

// Test that closing a background tab with a contextual entry does not close
// the same extension's contextual side panel showing on the active tab.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       ClosingBackgroundTabKeepsActiveTabContextualPanelOpen) {
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/setoptions"));
  ASSERT_TRUE(extension);

  SidePanelEntry::Key extension_key = GetKey(extension->id());
  OpenNewForegroundTab();
  const int background_index = browser()->GetTabStripModel()->active_index();
  {
    ExtensionSidePanelRegistryWaiter waiter(GetCurrentTabRegistry(),
                                            extension->id());
    RunSetOptions(*extension, GetCurrentTabId(), "panel_1.html",
                  /*enabled=*/true);
    waiter.WaitForRegistration();
  }

  OpenNewForegroundTab();
  {
    ExtensionSidePanelRegistryWaiter waiter(GetCurrentTabRegistry(),
                                            extension->id());
    RunSetOptions(*extension, GetCurrentTabId(), "panel_1.html",
                  /*enabled=*/true);
    waiter.WaitForRegistration();
  }
  ShowContextualEntryAndWait(extension_key);
  ASSERT_TRUE(GetSidePanelUI()->IsSidePanelEntryShowing(extension_key,
                                                        /*for_tab=*/true));

  browser()->GetTabStripModel()->CloseWebContentsAt(
      background_index, TabCloseTypes::CLOSE_USER_GESTURE);

  EXPECT_TRUE(GetSidePanelUI()->IsSidePanelEntryShowing(extension_key,
                                                        /*for_tab=*/true));
}

// Test that dragging a tab whose contextual side panel is actively showing to
// another window moves the action item without the source window resolving a
// removed action item.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       MovingTabWithShowingContextualEntryDoesNotCrash) {
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/setoptions"));
  ASSERT_TRUE(extension);

  SidePanelEntry::Key extension_key = GetKey(extension->id());
  OpenNewForegroundTab();
  const tabs::TabInterface* moved_tab =
      browser()->GetTabStripModel()->GetTabAtIndex(1);
  const int tab_id = GetCurrentTabId();
  {
    ExtensionSidePanelRegistryWaiter waiter(GetCurrentTabRegistry(),
                                            extension->id());
    RunSetOptions(*extension, tab_id, "panel_1.html", /*enabled=*/true);
    waiter.WaitForRegistration();
  }
  ShowContextualEntryAndWait(extension_key);
  ASSERT_TRUE(GetSidePanelUI()->IsSidePanelEntryShowing(extension_key,
                                                        /*for_tab=*/true));

  BrowserActions* first_actions = BrowserActions::From(browser());
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  BrowserActions* second_actions = BrowserActions::From(second_browser);

  // Drag the showing tab out of its window and into the second window.
  std::unique_ptr<tabs::TabModel> detached_tab =
      browser()->GetTabStripModel()->DetachTabAtForInsertion(/*index=*/1);
  ASSERT_EQ(moved_tab, detached_tab.get());
  second_browser->GetTabStripModel()->InsertDetachedTabAt(
      /*index=*/1, std::move(detached_tab), AddTabTypes::ADD_ACTIVE);

  // The reference follows the tab: gone from the source window, present in the
  // destination window.
  EXPECT_FALSE(GetActionItemForExtension(extension.get(), first_actions));
  EXPECT_TRUE(GetActionItemForExtension(extension.get(), second_actions));
}

// Test that disabling a contextual side panel entry while its tab is detached
// from any window (e.g. mid drag between windows) deregisters the entry without
// a window to close, and does not crash.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       DisablingContextualEntryWhileTabDetachedDoesNotCrash) {
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/setoptions"));
  ASSERT_TRUE(extension);

  OpenNewForegroundTab();
  const tabs::TabInterface* moved_tab =
      browser()->GetTabStripModel()->GetTabAtIndex(1);
  const int tab_id = GetCurrentTabId();
  {
    ExtensionSidePanelRegistryWaiter waiter(GetCurrentTabRegistry(),
                                            extension->id());
    RunSetOptions(*extension, tab_id, "panel_1.html", /*enabled=*/true);
    waiter.WaitForRegistration();
  }
  EXPECT_TRUE(GetActionItemForExtension(extension.get(),
                                        BrowserActions::From(browser())));

  // Detach the tab so it temporarily belongs to no window.
  std::unique_ptr<tabs::TabModel> detached_tab =
      browser()->GetTabStripModel()->DetachTabAtForInsertion(/*index=*/1);
  ASSERT_EQ(moved_tab, detached_tab.get());

  // Disabling the entry while the tab is detached must not crash.
  RunSetOptions(*extension, tab_id, /*path=*/std::nullopt, /*enabled=*/false);

  // Reinserting the tab tears down cleanly; the disabled entry is not restored.
  browser()->GetTabStripModel()->InsertDetachedTabAt(
      /*index=*/1, std::move(detached_tab), AddTabTypes::ADD_NONE);
  EXPECT_FALSE(GetActionItemForExtension(extension.get(),
                                         BrowserActions::From(browser())));
}

// Test that the extension's pinned-toolbar state survives the action item being
// destroyed and recreated, since it is keyed by extension id rather than stored
// on the action item.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       PinnedStateSurvivesActionItemRecreation) {
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/with_action_onclick"));
  ASSERT_TRUE(extension);

  SidePanelEntry::Key extension_key = GetKey(extension->id());
  ToolbarActionsModel* toolbar_model = ToolbarActionsModel::Get(profile());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return toolbar_model->HasAction(extension->id()); }));
  if (!toolbar_model->IsActionPinned(extension->id())) {
    toolbar_model->SetActionVisibility(extension->id(), /*visible=*/true);
  }
  ASSERT_TRUE(toolbar_model->IsActionPinned(extension->id()));

  BrowserActions* browser_actions = BrowserActions::From(browser());
  SidePanelRegistry* global_registry = SidePanelRegistry::From(browser());
  ASSERT_TRUE(GetActionItemForExtension(extension.get(), browser_actions));

  {
    ExtensionSidePanelRegistryWaiter waiter(global_registry, extension->id());
    RunSetOptions(*extension, /*tab_id=*/std::nullopt, /*path=*/std::nullopt,
                  /*enabled=*/false);
    waiter.WaitForDeregistration();
  }
  EXPECT_FALSE(GetActionItemForExtension(extension.get(), browser_actions));

  {
    ExtensionSidePanelRegistryWaiter waiter(global_registry, extension->id());
    RunSetOptions(*extension, /*tab_id=*/std::nullopt, "default_path.html",
                  /*enabled=*/true);
    waiter.WaitForRegistration();
  }
  EXPECT_TRUE(GetActionItemForExtension(extension.get(), browser_actions));
  EXPECT_TRUE(toolbar_model->IsActionPinned(extension->id()));
}

// Test that an extension's SidePanelEntry is registered for new browser
// windows.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest, MultipleBrowsers) {
  // Load an extension and verify that its SidePanelEntry is registered.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);
  SidePanelEntry::Key extension_key = GetKey(extension->id());

  SidePanelRegistry* const first_global_registry =
      SidePanelRegistry::From(browser());
  EXPECT_TRUE(first_global_registry->GetEntryForKey(extension_key));
  BrowserActions* browser_actions = BrowserActions::From(browser());
  actions::ActionItem* browser_one_action_item =
      GetActionItemForExtension(extension.get(), browser_actions);
  EXPECT_EQ(browser_one_action_item->GetText(),
            base::UTF8ToUTF16(extension->short_name()));

  // Open a new browser window. The extension's SidePanelEntry should also be
  // registered for the new window's global SidePanelRegistry.
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  BrowserActions* browser_actions_second_browser =
      BrowserActions::From(second_browser);

  SidePanelRegistry* const second_global_registry =
      SidePanelRegistry::From(second_browser);
  EXPECT_TRUE(second_global_registry->GetEntryForKey(extension_key));
  EXPECT_TRUE(first_global_registry->GetEntryForKey(extension_key));

  actions::ActionItem* browser_two_action_item = GetActionItemForExtension(
      extension.get(), browser_actions_second_browser);

  // Validate the state of the action items are still correct.
  EXPECT_EQ(browser_one_action_item->GetText(),
            base::UTF8ToUTF16(extension->short_name()));
  EXPECT_EQ(browser_two_action_item->GetText(),
            base::UTF8ToUTF16(extension->short_name()));
  // Unloading the extension should remove it from the registry.
  UnloadExtension(extension->id());
  EXPECT_FALSE(first_global_registry->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kExtension, extension->id())));
  EXPECT_FALSE(second_global_registry->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kExtension, extension->id())));

  browser_one_action_item =
      GetActionItemForExtension(extension.get(), browser_actions);
  browser_two_action_item = GetActionItemForExtension(
      extension.get(), browser_actions_second_browser);

  EXPECT_FALSE(browser_one_action_item);
  EXPECT_FALSE(browser_two_action_item);
}

// Test that if the side panel is closed while the extension's side panel view
// is still loading, there will not be a crash. Regression for
// crbug.com/40062350.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest, SidePanelQuicklyClosed) {
  // Load an extension and verify that its SidePanelEntry is registered.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);
  SidePanelEntry::Key extension_key = GetKey(extension->id());

  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  SidePanelEntry* entry =
      SidePanelRegistry::From(browser())->GetEntryForKey(extension_key);
  EXPECT_TRUE(entry);
  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());

  // Quickly open the side panel showing the extension's side panel entry then
  // close it. The test should not cause any crashes after it is complete.
  side_panel_ui->Show(extension_key);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
  side_panel_ui->Close();
}

// Test that the extension's side panel entry shows the extension's icon.
// TODO(crbug.com/40915500): Re-enable this test
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#define MAYBE_EntryShowsExtensionIcon DISABLED_EntryShowsExtensionIcon
#else
#define MAYBE_EntryShowsExtensionIcon EntryShowsExtensionIcon
#endif
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       MAYBE_EntryShowsExtensionIcon) {
  // Load an extension and verify that its SidePanelEntry is registered.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);

  BrowserActions* browser_actions = BrowserActions::From(browser());
  actions::ActionItem* action_item =
      GetActionItemForExtension(extension.get(), browser_actions);

  // Check that the entry's icon bitmap is identical to the bitmap of the
  // extension's icon scaled down to `extension_misc::EXTENSION_ICON_BITTY`.
  SkBitmap expected_icon_bitmap = TestImageLoader::LoadAndGetExtensionBitmap(
      extension.get(), "icon.png", extension_misc::EXTENSION_ICON_BITTY);
  const SkBitmap& actual_icon_bitmap =
      *action_item->GetImage().GetImage().ToSkBitmap();
  EXPECT_TRUE(
      gfx::test::AreBitmapsEqual(expected_icon_bitmap, actual_icon_bitmap));
}

// Test that sidePanel.setOptions() will register and deregister the extension's
// SidePanelEntry when called with enabled: true/false.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest, SetOptions_Enabled) {
  ExtensionTestMessageListener panel_2_listener("panel_2");

  // Load an extension without a default side panel path.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/setoptions"));
  ASSERT_TRUE(extension);
  SidePanelEntry::Key extension_key = GetKey(extension->id());
  SidePanelRegistry* const global_registry = SidePanelRegistry::From(browser());
  EXPECT_FALSE(global_registry->GetEntryForKey(extension_key));

  {
    // Call setOptions({enabled: true}) and wait for the extension's
    // SidePanelEntry to be registered.
    ExtensionSidePanelRegistryWaiter waiter(global_registry, extension->id());
    RunSetOptions(*extension, /*tab_id=*/std::nullopt, "panel_1.html",
                  /*enabled=*/true);
    waiter.WaitForRegistration();
  }

  EXPECT_TRUE(global_registry->GetEntryForKey(extension_key));

  {
    // Call setOptions({enabled: false}) and wait for the extension's
    // SidePanelEntry to be deregistered.
    ExtensionSidePanelRegistryWaiter waiter(global_registry, extension->id());
    RunSetOptions(*extension, /*tab_id=*/std::nullopt, /*path=*/std::nullopt,
                  /*enabled=*/false);
    waiter.WaitForDeregistration();
  }

  EXPECT_FALSE(global_registry->GetEntryForKey(extension_key));

  {
    // Sanity check that re-enabling the side panel will register the entry
    // again and a view with the new side panel path can be shown.
    ExtensionSidePanelRegistryWaiter waiter(global_registry, extension->id());
    RunSetOptions(*extension, /*tab_id=*/std::nullopt, "panel_2.html",
                  /*enabled=*/true);
    waiter.WaitForRegistration();
  }

  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_TRUE(global_registry->GetEntryForKey(extension_key));
  side_panel_ui->Show(extension_key);

  // Wait until the view in the side panel is active by listening for the
  // message sent from the view's script.
  ASSERT_TRUE(panel_2_listener.WaitUntilSatisfied());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  {
    // Calling setOptions({enabled: false}) when the extension's SidePanelEntry
    // is shown should close the side panel.
    ExtensionSidePanelRegistryWaiter waiter(global_registry, extension->id());
    RunSetOptions(*extension, /*tab_id=*/std::nullopt, /*path=*/std::nullopt,
                  /*enabled=*/false);
    waiter.WaitForDeregistration();
    WaitForSidePanelClose();
  }

  EXPECT_FALSE(global_registry->GetEntryForKey(extension_key));
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
}

// Test that sidePanel.setOptions() will change what is shown in the extension's
// SidePanelEntry's view when called with different paths.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest, SetOptions_Path) {
  ExtensionTestMessageListener default_path_listener("default_path");
  ExtensionTestMessageListener panel_1_listener("panel_1");

  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);
  auto* extension_coordinator =
      GetCoordinator(extension->id(), /*web_contents=*/nullptr);

  SidePanelEntry::Key extension_key = GetKey(extension->id());
  SidePanelRegistry* const global_registry = SidePanelRegistry::From(browser());
  EXPECT_TRUE(global_registry->GetEntryForKey(extension_key));

  // Check that the extension's side panel view shows the most recently set
  // path.
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, "panel_1.html",
                /*enabled=*/true);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->Show(extension_key);
  ASSERT_TRUE(panel_1_listener.WaitUntilSatisfied());
  EXPECT_FALSE(default_path_listener.was_satisfied());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Check that changing the path while the view is active will cause the view
  // to navigate to the new path.
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, "default_path.html",
                /*enabled=*/true);
  ASSERT_TRUE(default_path_listener.WaitUntilSatisfied());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Switch to the reading list in the side panel and check that the extension
  // view is cached (i.e. the view exists but is not shown, and its web contents
  // still exists).
  ShowEntryAndWait(SidePanelEntry::Key(SidePanelEntry::Id::kReadingList));

  EXPECT_TRUE(global_registry->GetEntryForKey(extension_key)->CachedView());

  panel_1_listener.Reset();
  content::WebContentsDestroyedWatcher destroyed_watcher(
      extension_coordinator->GetHostWebContentsForTesting());

  // Test calling setOptions with a different path when the extension's view is
  // cached. The cached view should then be invalidated and its web contents are
  // destroyed.
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, "panel_1.html",
                /*enabled=*/true);
  destroyed_watcher.Wait();

  // When the extension's entry is shown again, the view with the updated path
  // should be active.
  side_panel_ui->Show(extension_key);
  ASSERT_TRUE(panel_1_listener.WaitUntilSatisfied());
}

// Test that sidePanel.setOptions() can be called with an HTTP/HTTPS URL.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest, SetOptions_Url) {
  const auto kExtensionDir =
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default");

  embedded_test_server()->ServeFilesFromDirectory(kExtensionDir);
  auto test_server_handle = embedded_test_server()->StartAndReturnHandle();
  ASSERT_TRUE(test_server_handle);
  const GURL kPanelUrl = embedded_test_server()->GetURL("/panel_dom.html");

  scoped_refptr<const extensions::Extension> extension =
      LoadExtension(kExtensionDir);
  ASSERT_TRUE(extension);
  SidePanelEntry::Key extension_key = GetKey(extension->id());
  EXPECT_TRUE(
      SidePanelRegistry::From(browser())->GetEntryForKey(extension_key));

  // Test calling setOptions with an HTTP/HTTPS URL works.
  content::DOMMessageQueue message_queue;
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, kPanelUrl.spec(),
                /*enabled=*/true);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->Show(extension_key);

  // Note: We use DOMMessageQueue here because since this isn't an extension
  // page, it doesn't have access to any chrome.* APIs, including chrome.test.
  std::string message;
  ASSERT_TRUE(message_queue.WaitForMessage(&message));
  EXPECT_EQ("\"panel_dom\"", message);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
}

// Test that calling window.close() from an extension side panel deletes the
// panel's web contents and closes the extension's side panel if it's also
// shown.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest, WindowCloseCalled) {
  // Install an extension and show its side panel.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);
  SidePanelEntry::Key extension_key = GetKey(extension->id());
  SidePanelRegistry* const global_registry = SidePanelRegistry::From(browser());
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_TRUE(global_registry->GetEntryForKey(extension_key));

  {
    ExtensionTestMessageListener default_path_listener("default_path");
    side_panel_ui->Show(extension_key);
    ASSERT_TRUE(default_path_listener.WaitUntilSatisfied());
    EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
  }

  auto* extension_coordinator =
      GetCoordinator(extension->id(), /*web_contents=*/nullptr);

  // Call window.close() from the extension's side panel page and wait for the
  // web contents to be destroyed.
  {
    content::WebContentsDestroyedWatcher destroyed_watcher(
        extension_coordinator->GetHostWebContentsForTesting());
    ASSERT_TRUE(
        content::ExecJs(extension_coordinator->GetHostWebContentsForTesting(),
                        "window.close();"));
    destroyed_watcher.Wait();
  }

  // The side panel should now be closed.
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Show the extension's side panel again.
  ExtensionTestMessageListener default_path_listener("default_path");
  side_panel_ui->Show(extension_key);
  ASSERT_TRUE(default_path_listener.WaitUntilSatisfied());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Show another side panel type so the extension's panel's view gets cached.
  ShowEntryAndWait(SidePanelEntry::Key(SidePanelEntry::Id::kReadingList));
  EXPECT_TRUE(global_registry->GetEntryForKey(extension_key)->CachedView());

  // Calling window.close() from within the panel should invalidate the cached
  // view when the extension panel is not shown.
  content::WebContentsDestroyedWatcher destroyed_watcher(
      extension_coordinator->GetHostWebContentsForTesting());
  ASSERT_TRUE(
      content::ExecJs(extension_coordinator->GetHostWebContentsForTesting(),
                      "window.close();"));
  destroyed_watcher.Wait();

  // The side panel should be open because the reading list entry is still
  // shown.
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kReadingList)));
}

// Test that calling window.close() from an extension's side panel deletes the
// panel's web contents and closes the extension's side panel if it's also
// shown.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       WindowCloseCalledFromTabSpecificPanel) {
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/setoptions"));
  ASSERT_TRUE(extension);

  content::WebContents* active_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  SidePanelEntry::Key extension_key = GetKey(extension->id());
  // Call setOptions({enabled: true}) with a tab ID and new path, and wait for
  // the extension's SidePanelEntry to be registered.
  ExtensionSidePanelRegistryWaiter waiter(
      SidePanelRegistry::GetDeprecated(active_web_contents), extension->id());
  RunSetOptions(*extension, GetCurrentTabId(), "panel_2.html",
                /*enabled=*/true);
  waiter.WaitForRegistration();

  ExtensionTestMessageListener panel_2_listener("panel_2");
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->Show(extension_key);

  // Wait until the view in the side panel is active by listening for the
  // message sent from the view's script.
  ASSERT_TRUE(panel_2_listener.WaitUntilSatisfied());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  auto* extension_coordinator =
      GetCoordinator(extension->id(), active_web_contents);
  content::WebContentsDestroyedWatcher destroyed_watcher(
      extension_coordinator->GetHostWebContentsForTesting());
  ASSERT_TRUE(
      content::ExecJs(extension_coordinator->GetHostWebContentsForTesting(),
                      "window.close();"));
  destroyed_watcher.Wait();
}

// Test that calling window.close() from an extension side panel when it is
// shown closes the side panel even if another entry is loading and will be
// shown.
// TODO(crbug.com/347643170) Test is flaky.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       DISABLED_WindowCloseCalledWhenLoading) {
  // Install an extension and show its side panel.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);
  SidePanelEntry::Key extension_key = GetKey(extension->id());
  SidePanelRegistry* const global_registry = SidePanelRegistry::From(browser());
  EXPECT_TRUE(global_registry->GetEntryForKey(extension_key));
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());

  {
    ExtensionTestMessageListener default_path_listener("default_path");
    side_panel_ui->Show(extension_key);
    ASSERT_TRUE(default_path_listener.WaitUntilSatisfied());
    EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
  }

  auto* extension_coordinator =
      GetCoordinator(extension->id(), /*web_contents=*/nullptr);

  // Start showing another entry and call window.close() from the extension's
  // side panel page while the other entry is still loading but not shown. The
  // extension's side panel web content should still be destroyed and the side
  // panel will close.
  {
    side_panel_ui->Show(SidePanelEntry::Id::kReadingList);

    content::WebContentsDestroyedWatcher destroyed_watcher(
        extension_coordinator->GetHostWebContentsForTesting());
    ASSERT_TRUE(
        content::ExecJs(extension_coordinator->GetHostWebContentsForTesting(),
                        "window.close();"));
    destroyed_watcher.Wait();
  }

  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
}

// Tests that global options are not affected by tab options.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       GlobalOptionsUnaffectedByTabOptions) {
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  SidePanelRegistry* const global_registry = SidePanelRegistry::From(browser());

  // Global side panel is enabled by default.
  SidePanelEntry::Key extension_key = GetKey(extension->id());
  EXPECT_TRUE(global_registry->GetEntryForKey(extension_key));

  // Register a tab side panel.
  int tab_id = GetCurrentTabId();
  ExtensionSidePanelRegistryWaiter waiter(GetCurrentTabRegistry(),
                                          extension->id());
  RunSetOptions(*extension, tab_id, "default_path.html",
                /*enabled=*/true);
  waiter.WaitForRegistration();
  EXPECT_TRUE(GetCurrentTabRegistry()->GetEntryForKey(extension_key));

  // Show the extension side panel. This should show the tab-scoped side panel.
  side_panel_ui->Show(extension_key);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return SidePanelUI::From(browser())->IsSidePanelEntryShowing(
        extension_key,
        /*for_tab=*/true);
  }));

  // Disable the extension's side panel for the current tab.
  RunSetOptions(*extension, tab_id, /*path=*/std::nullopt,
                /*enabled=*/false);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !side_panel_ui->IsSidePanelShowing(); }));

  // The global panel should still be registered, even though the side panel
  // isn't showing.
  EXPECT_TRUE(global_registry->GetEntryForKey(extension_key));

  // The global side panel can be shown even though the tab-side panel is
  // disabled.
  side_panel_ui->Show(extension_key);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_ui->IsSidePanelShowing(); }));

  // Calling setOptions({enabled: false}) should deregister the global entry and
  // hide the side panel.
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, /*path=*/std::nullopt,
                /*enabled=*/false);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !global_registry->GetEntryForKey(extension_key); }));
  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
}

// Test that when switching tabs, the new tab shows the extension's contextual
// entry if one exists, or the global entry if there is no tab-specific entry
// specified for that tab.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       ShowTabSpecificPaneOnTabSwitch) {
  // Open a second tab and switch back to the first tab.
  OpenNewForegroundTab();
  ASSERT_TRUE(browser()->GetTabStripModel()->IsTabSelected(1));

  int second_tab_id = GetCurrentTabId();
  browser()->GetTabStripModel()->ActivateTabAt(0);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  SidePanelRegistry* const global_registry = SidePanelRegistry::From(browser());

  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);

  SidePanelEntry::Key extension_key = GetKey(extension->id());
  EXPECT_TRUE(global_registry->GetEntryForKey(extension_key));

  // Call setOptions for the second tab.
  ExtensionSidePanelRegistryWaiter waiter(
      SidePanelRegistry::GetDeprecated(
          browser()->GetTabStripModel()->GetWebContentsAt(1)),
      extension->id());
  RunSetOptions(*extension, second_tab_id, "panel_1.html",
                /*enabled=*/true);
  waiter.WaitForRegistration();

  // Show the extension's side panel on the first tab.
  ShowEntryAndWait(extension_key);

  // Switch to the second tab: this should cause the extension's entry for that
  // tab to be shown.
  ExtensionTestMessageListener panel_1_listener("panel_1");
  browser()->GetTabStripModel()->ActivateTabAt(1);
  ASSERT_TRUE(panel_1_listener.WaitUntilSatisfied());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Switch back to the first tab: the global entry should be shown.
  TestSidePanelEntryWaiter entry_shown_waiter(
      global_registry->GetEntryForKey(extension_key));
  browser()->GetTabStripModel()->ActivateTabAt(0);
  entry_shown_waiter.WaitForEntryShown();
}

// Test that the view state between the extension's global side panel entry and
// all of its tab-specific side panel entries are independent of each other.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       TabSpecificPanelsOwnViewState) {
  // Open a second tab and switch back to the first tab.
  OpenNewForegroundTab();
  ASSERT_TRUE(browser()->GetTabStripModel()->IsTabSelected(1));

  int second_tab_id = GetCurrentTabId();
  browser()->GetTabStripModel()->ActivateTabAt(0);
  int first_tab_id = GetCurrentTabId();

  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);

  // Set a local variable's value to "GLOBAL" for the extension's global side
  // panel's WebContents.
  SidePanelEntry::Key extension_key = GetKey(extension->id());
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());

  {
    ExtensionTestMessageListener default_path_listener("default_path");
    side_panel_ui->Show(extension_key);
    ASSERT_TRUE(default_path_listener.WaitUntilSatisfied());
    EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
  }

  EXPECT_EQ("undefined", GetGlobalVariableInExtensionSidePanel(
                             extension->id(), /*web_contents=*/nullptr));
  SetGlobalVariableInExtensionSidePanel(extension->id(),
                                        /*web_contents=*/nullptr, "GLOBAL");
  EXPECT_EQ("GLOBAL", GetGlobalVariableInExtensionSidePanel(
                          extension->id(), /*web_contents=*/nullptr));

  auto* first_tab_contents = browser()->GetTabStripModel()->GetWebContentsAt(0);
  auto* second_tab_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(1);

  {
    // Set a local variable's value to "TAB 1" for the extension's side panel's
    // view on the first tab.
    ExtensionTestMessageListener default_path_listener("default_path");

    SidePanelRegistry* first_tab_registry =
        SidePanelRegistry::GetDeprecated(first_tab_contents);
    ExtensionSidePanelRegistryWaiter waiter(first_tab_registry,
                                            extension->id());

    // Register and show the tab-scoped side panel.
    RunSetOptions(*extension, first_tab_id, "default_path.html",
                  /*enabled=*/true);
    waiter.WaitForRegistration();
    SidePanelUI::From(browser())->Show(extension_key,
                                       /*open_trigger=*/std::nullopt,
                                       /*suppress_animations=*/true);

    ASSERT_TRUE(default_path_listener.WaitUntilSatisfied());

    // Despite sharing the same path, the instance of default_path.html that is
    // specifically registered for `first_tab_id` is a different entry/view than
    // default_path.html registered for all tabs.
    EXPECT_EQ("undefined", GetGlobalVariableInExtensionSidePanel(
                               extension->id(), first_tab_contents));
    SetGlobalVariableInExtensionSidePanel(extension->id(), first_tab_contents,
                                          "TAB 1");
  }

  {
    // Set a local variable's value to "TAB 2" for the extension's side panel's
    // view on the second tab.
    SidePanelRegistry* second_tab_registry =
        SidePanelRegistry::GetDeprecated(second_tab_contents);
    ExtensionSidePanelRegistryWaiter waiter(second_tab_registry,
                                            extension->id());
    RunSetOptions(*extension, second_tab_id, "default_path.html",
                  /*enabled=*/true);
    waiter.WaitForRegistration();

    TestSidePanelEntryWaiter entry_shown_waiter(
        second_tab_registry->GetEntryForKey(extension_key));
    browser()->GetTabStripModel()->ActivateTabAt(1);
    entry_shown_waiter.WaitForEntryShown();

    EXPECT_EQ("undefined", GetGlobalVariableInExtensionSidePanel(
                               extension->id(), second_tab_contents));
    SetGlobalVariableInExtensionSidePanel(extension->id(), second_tab_contents,
                                          "TAB 2");
  }

  // Check that the global variable's value for the extension's global and
  // contextual (first tab) entries are not affected.
  EXPECT_EQ("GLOBAL", GetGlobalVariableInExtensionSidePanel(
                          extension->id(), /*web_contents=*/nullptr));
  EXPECT_EQ("TAB 1", GetGlobalVariableInExtensionSidePanel(extension->id(),
                                                           first_tab_contents));
}

// Test that unloading an extension after its tab-specific side panel is moved
// to another browser does not crash. This tests a rare use case where the
// extension's contextual SidePanelEntry is deregistered before its global one,
// all while the extension itself is being unloaded. See
// ExtensionSidePanelCoordinator::CreateVIew for more details.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       UnloadExtensionAfterMovingTab) {
  OpenNewForegroundTab();
  ASSERT_TRUE(browser()->GetTabStripModel()->IsTabSelected(1));
  const tabs::TabInterface* second_tab =
      browser()->GetTabStripModel()->GetTabAtIndex(1);
  ASSERT_TRUE(second_tab);
  int second_tab_id = GetCurrentTabId();

  // Load an extension and verify that its SidePanelEntry is registered.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);
  SidePanelEntry::Key extension_key = GetKey(extension->id());
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  SidePanelRegistry* const global_registry = SidePanelRegistry::From(browser());
  EXPECT_TRUE(global_registry->GetEntryForKey(extension_key));

  {
    // Register a SidePanelEntry for the extension for the second tab.
    SidePanelRegistry* second_tab_registry =
        SidePanelRegistry::GetDeprecated(second_tab->GetContents());
    ExtensionSidePanelRegistryWaiter waiter(second_tab_registry,
                                            extension->id());
    RunSetOptions(*extension, second_tab_id, "panel_1.html",
                  /*enabled=*/true);
    waiter.WaitForRegistration();

    ExtensionTestMessageListener panel_1_listener("panel_1");
    side_panel_ui->Show(extension_key);
    ASSERT_TRUE(panel_1_listener.WaitUntilSatisfied());
  }

  // Open a new browser window.
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  TabStripModel* target_tab_strip = second_browser->GetTabStripModel();

  // Detach the second tab from `browser()` and add it to the new browser.
  std::unique_ptr<tabs::TabModel> detached_tab =
      browser()->GetTabStripModel()->DetachTabAtForInsertion(
          /*index=*/1);
  ASSERT_EQ(second_tab, detached_tab.get());

  target_tab_strip->InsertDetachedTabAt(
      /*index=*/1, std::move(detached_tab), AddTabTypes::ADD_NONE);

  // Switch to the newly moved tab.
  ASSERT_EQ(2, second_browser->GetTabStripModel()->count());
  second_browser->GetTabStripModel()->ActivateTabAt(1);
  EXPECT_TRUE(side_panel_ui->IsSidePanelShowing());

  // Unloading the extension at this point should not crash the browser.
  UnloadExtension(extension->id());
  WaitForSidePanelClose();
  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
}

// Test that when the openSidePanelOnClick pref is true, clicking the extension
// icon will show the extension's entry if it's not shown, or close
// the side panel if the extension's entry is shown.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       ToggleExtensionEntryOnUserAction) {
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);

  // Create a helper that will click the extension's icon from the menu to
  // trigger an extension action.
  std::unique_ptr<ExtensionActionTestHelper> action_helper =
      ExtensionActionTestHelper::Create(browser());

  SidePanelEntry::Key extension_key = GetKey(extension->id());
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  SidePanelRegistry* const global_registry = SidePanelRegistry::From(browser());

  RunSetPanelBehavior(*extension, /*openPanelOnActionClick=*/true);
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  {
    ExtensionTestMessageListener default_path_listener("default_path");
    // Clicking the icon should show the extension's entry.
    action_helper->Press(extension->id());
    ASSERT_TRUE(default_path_listener.WaitUntilSatisfied());
    EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
  }

  // Switch over to another side panel entry.
  ShowEntryAndWait(SidePanelEntry::Key(SidePanelEntry::Id::kReadingList));

  {
    TestSidePanelEntryWaiter entry_shown_waiter(
        global_registry->GetEntryForKey(extension_key));
    // Since the extension's entry is not shown, clicking the icon should show
    // it.
    action_helper->Press(extension->id());
    entry_shown_waiter.WaitForEntryShown();
    EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
  }

  {
    TestSidePanelEntryWaiter entry_hidden_waiter(
        global_registry->GetEntryForKey(extension_key));
    // Clicking the icon when the extension's entry is shown should close the
    // side panel.
    action_helper->Press(extension->id());
    entry_hidden_waiter.WaitForEntryHidden();
  }

  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
}

// Test that extension action behavior falls back to defaults if the extension
// has no side panel panel for the current tab (global or contextual) or if the
// openSidePanelOnClick pref is false.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       FallbackActionWithoutSidePanel) {
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/with_action_onclick"));
  ASSERT_TRUE(extension);

  // Create a helper that will click the extension's icon from the menu to
  // trigger an extension action.
  std::unique_ptr<ExtensionActionTestHelper> action_helper =
      ExtensionActionTestHelper::Create(browser());

  SidePanelEntry::Key extension_key = GetKey(extension->id());
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  SidePanelRegistry* const global_registry = SidePanelRegistry::From(browser());

  RunSetPanelBehavior(*extension, /*openPanelOnActionClick=*/true);
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  {
    ExtensionTestMessageListener default_path_listener("default_path");
    // Clicking the icon should show the extension's entry.
    action_helper->Press(extension->id());
    ASSERT_TRUE(default_path_listener.WaitUntilSatisfied());
    EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
  }

  // Set the pref to false.
  RunSetPanelBehavior(*extension, /*openPanelOnActionClick=*/false);

  {
    ExtensionTestMessageListener action_clicked_listener("action_clicked");
    // Since the pref is false, clicking the icon will fall back to triggering
    // chrome.action.onClicked, which satisfies `action_clicked_listener`.
    action_helper->Press(extension->id());
    ASSERT_TRUE(action_clicked_listener.WaitUntilSatisfied());
    EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
  }

  // Set the pref to true but disable the extension's side panel.
  RunSetPanelBehavior(*extension, /*openPanelOnActionClick=*/true);
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, /*path=*/std::nullopt,
                /*enabled=*/false);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !global_registry->GetEntryForKey(extension_key); }));

  {
    ExtensionTestMessageListener default_path_listener("default_path");
    ExtensionTestMessageListener action_clicked_listener("action_clicked");
    // Clicking the icon will fall back to triggering chrome.action.onClicked,
    action_helper->Press(extension->id());
    ASSERT_TRUE(action_clicked_listener.WaitUntilSatisfied());
    EXPECT_FALSE(default_path_listener.was_satisfied());
  }
}

// Fixture for tests that exercise the Views-based ExtensionsToolbarDesktop
// (e.g. its close side panel button). ToolbarView only creates that container
// when features::IsWebUIExtensionsContainerEnabled() is false, so the feature
// is explicitly disabled here.
class ExtensionSidePanelViewsToolbarBrowserTest
    : public ExtensionSidePanelBrowserTest {
 public:
  ExtensionSidePanelViewsToolbarBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kWebUIExtensionsContainer);
  }
  ~ExtensionSidePanelViewsToolbarBrowserTest() override = default;

 protected:
  ExtensionsToolbarDesktop* GetExtensionsToolbarDesktop() const {
    ExtensionsToolbarDesktop* container =
        BrowserView::GetBrowserViewForBrowser(browser())
            ->toolbar()
            ->extensions_container_for_testing();
    CHECK(container);
    return container;
  }

  void WaitForSidePanelToolbarCloseButtonVisibility(bool visible) {
    auto* container = GetExtensionsToolbarDesktop();
    auto* button = container->GetCloseSidePanelButtonForTesting();
    if (!visible && !container->GetVisible()) {
      return;
    }

    if (button->GetVisible() == visible) {
      return;
    }

    base::RunLoop run_loop;
    auto button_subscription =
        button->AddVisibleChangedCallback(run_loop.QuitClosure());
    auto container_subscription =
        container->AddVisibleChangedCallback(run_loop.QuitClosure());
    run_loop.Run();
    bool is_visible = button->GetVisible() && container->GetVisible();
    EXPECT_EQ(visible, is_visible);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ExtensionSidePanelViewsToolbarBrowserTest,
                       CloseSidePanelButtonVisibleWhenExtensionsSidePanelOpen) {
  ExtensionTestMessageListener default_path_listener("default_path");

  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);

  // Check if ActionItem is created.
  BrowserActions* browser_actions = BrowserActions::From(browser());
  actions::ActionItem* action_item =
      GetActionItemForExtension(extension.get(), browser_actions);
  EXPECT_EQ(action_item->GetText(), base::UTF8ToUTF16(extension->short_name()));
  EXPECT_FALSE(action_item->GetImage().IsEmpty());

  SidePanelEntry::Key extension_key = GetKey(extension->id());
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  SidePanelRegistry* const global_registry = SidePanelRegistry::From(browser());
  SidePanelEntry* extension_entry =
      global_registry->GetEntryForKey(extension_key);
  ASSERT_TRUE(extension_entry);

  // The key for the extension should be registered, but the side panel isn't
  // shown yet and the close side panel button is not visible.
  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
  EXPECT_FALSE(GetExtensionsToolbarDesktop()
                   ->GetCloseSidePanelButtonForTesting()
                   ->GetVisible());

  side_panel_ui->Show(extension_key);

  // Wait until the view in the side panel is active by listening for the
  // message sent from the view's script. Verify the close side panel button is
  // visible.
  ASSERT_TRUE(default_path_listener.WaitUntilSatisfied());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
  EXPECT_TRUE(GetExtensionsToolbarDesktop()
                  ->GetCloseSidePanelButtonForTesting()
                  ->GetVisible());

  // Now unload the extension. The key should no longer exist in the global
  // registry and the side panel should close as a result and the close side
  // panel button should not be visible.
  UnloadExtension(extension->id());
  WaitForSidePanelClose();
  EXPECT_FALSE(global_registry->GetEntryForKey(extension_key));
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
  WaitForSidePanelToolbarCloseButtonVisibility(false);
}

class ExtensionSidePanelPWABrowserTest : public ExtensionSidePanelBrowserTest {
 public:
  ExtensionSidePanelPWABrowserTest() = default;
  ~ExtensionSidePanelPWABrowserTest() override = default;

 private:
  web_app::OsIntegrationTestOverrideBlockingRegistration override_registration_;
};

// Tests that moving an extension side panel in a PWA app window to a normal
// browser window does not crash.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelPWABrowserTest, OpenInChrome) {
  // Load side-panel extension.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);

  // Make a PWA app window.
  GURL example_url("https://example.com");
  auto web_app_info =
      web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(example_url);
  web_app_info->user_display_mode =
      web_app::mojom::UserDisplayMode::kStandalone;
  web_app_info->title = u"A Web App";
  webapps::AppId app_id =
      web_app::test::InstallWebApp(profile(), std::move(web_app_info));
  BrowserWindowInterface* browser =
      web_app::LaunchWebAppBrowserAndWait(profile(), app_id);
  SidePanelEntry::Key extension_key = GetKey(extension->id());

  // Call setOptions({enabled: true}) with a tab ID and new path, and wait for
  // the extension's SidePanelEntry to be registered. This simulates the
  // extension registering a tab-specific side panel.
  // This logic needs to be scoped so that waiter leaves scope before the call
  // to chrome::OpenInChrome. This avoids a dangling reference to the
  // side_panel_registry.
  // Note that side-panel is not supported in PWAs. However, that does not
  // prevent extensions from running and setting state, which will be carried
  // over when the WebContents is moved to a normal browser window.
  {
    content::WebContents* web_contents =
        browser->GetTabStripModel()->GetActiveWebContents();
    int tab_id = ExtensionTabUtil::GetTabId(web_contents);
    auto* registry = SidePanelRegistry::From(browser->GetActiveTabInterface());
    ExtensionSidePanelRegistryWaiter waiter(registry, extension->id());
    RunSetOptions(*extension, tab_id, "panel_1.html",
                  /*enabled=*/true);
    waiter.WaitForRegistration();
  }

  // Should not crash.
  chrome::OpenInChrome(browser);
}

class ExtensionOpenSidePanelBrowserTest : public ExtensionSidePanelBrowserTest {
 public:
  ExtensionOpenSidePanelBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{metrics::kCriticalUserJourneyService,
                              metrics::kPinExtensionJourney},
        /*disabled_features=*/{features::kExtensionsPinnedByDefault});
  }
  ~ExtensionOpenSidePanelBrowserTest() override = default;

 protected:
  // Loads up a stub side panel extension.
  const Extension* LoadSidePanelExtension(bool allow_in_incognito = false,
                                          bool split_mode = false) {
    TestExtensionDir test_dir;
    static constexpr char kManifest[] =
        R"({
             "name": "Side Panel Extension",
             "manifest_version": 3,
             "version": "0.1",
             "permissions": ["sidePanel"],
             "incognito" : "%s"
           })";
    test_dir.WriteManifest(
        base::StringPrintf(kManifest, split_mode ? "split" : "spanning"));
    test_dir.WriteFile(FILE_PATH_LITERAL("panel.html"), "<html>hello</html>");
    const Extension* extension = LoadExtension(
        test_dir.UnpackedPath(), {.allow_in_incognito = allow_in_incognito});
    test_dirs_.push_back(std::move(test_dir));
    return extension;
  }

  // Loads up a stub extension.
  const Extension* LoadNoSidePanelExtension() {
    TestExtensionDir test_dir;
    static constexpr char kManifest[] =
        R"({
             "name": "No Side Panel Extension",
             "manifest_version": 3,
             "version": "0.1"
           })";
    test_dir.WriteManifest(kManifest);
    const Extension* extension = LoadExtension(test_dir.UnpackedPath());
    test_dirs_.push_back(std::move(test_dir));
    return extension;
  }

  void RunOpenPanelForTab(const Extension& extension, int tab_id) {
    RunOpenPanel(extension, tab_id, /*window_id=*/std::nullopt, profile());
  }
  void RunOpenPanelForWindow(const Extension& extension, int window_id) {
    RunOpenPanel(extension, /*tab_id=*/std::nullopt, window_id, profile());
  }
  void RunOpenPanelForTabAndProfile(const Extension& extension,
                                    int tab_id,
                                    Profile* profile) {
    RunOpenPanel(extension, tab_id, /*window_id=*/std::nullopt, profile);
  }
  void RunOpenPanelForWindowAndProfile(const Extension& extension,
                                       int window_id,
                                       Profile* profile) {
    RunOpenPanel(extension, /*tab_id=*/std::nullopt, window_id, profile);
  }

 private:
  void RunOpenPanel(const Extension& extension,
                    std::optional<int> tab_id,
                    std::optional<int> window_id,
                    Profile* profile) {
    auto function = base::MakeRefCounted<SidePanelOpenFunction>();
    function->set_extension(&extension);

    base::DictValue options;
    if (tab_id) {
      options.Set("tabId", *tab_id);
    }
    if (window_id) {
      options.Set("windowId", *window_id);
    }
    std::string args_str =
        base::WriteJson(base::ListValue().Append(std::move(options)))
            .value_or("");
    ExtensionFunction::ScopedUserGestureForTests scoped_user_gesture;
    EXPECT_TRUE(api_test_utils::RunFunction(function.get(), args_str, profile))
        << function->GetError();
  }

  std::vector<TestExtensionDir> test_dirs_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that calling `sidePanel.open()` for an extension with a global panel
// registered opens the panel on the specified tab.
IN_PROC_BROWSER_TEST_F(ExtensionOpenSidePanelBrowserTest,
                       OpenSidePanel_OpenGlobalPanelOnActiveTab) {
  const Extension* extension = LoadSidePanelExtension();
  ASSERT_TRUE(extension);
  // Register a global side panel.
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, "panel.html",
                /*enabled=*/true);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());

  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
  // Run `sidePanel.open()`. The panel should open.
  RunOpenPanelForTab(*extension, GetCurrentTabId());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
}

// Tests that calling `sidePanel.open()` for an extension with a global panel
// registered opens the panel on the specified tab when using an incognito
// window. Regression test for https://crbug.com/329211590.
IN_PROC_BROWSER_TEST_F(ExtensionOpenSidePanelBrowserTest,
                       OpenSidePanel_OpenGlobalPanelOnActiveTab_Incognito) {
  const Extension* extension =
      LoadSidePanelExtension(/*allow_in_incognito=*/true, /*split_mode=*/true);
  ASSERT_TRUE(extension);
  // Register a global side panel.
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, "panel.html",
                /*enabled=*/true);

  // For clarity sake, use a named reference to the non-incognito browser.
  BrowserWindowInterface* non_incognito_browser = browser();

  // Open a tab in an incognito browser window to use.
  BrowserWindowInterface* incognito_browser =
      OpenURLOffTheRecord(browser()->GetProfile(), GURL("about:blank"));
  ASSERT_TRUE(incognito_browser);
  int incognito_tab_id = ExtensionTabUtil::GetTabId(
      incognito_browser->GetTabStripModel()->GetActiveWebContents());

  SidePanelUI* const incognito_panel_ui = SidePanelUI::From(incognito_browser);
  SidePanelUI* const non_incognito_panel_ui =
      SidePanelUI::From(non_incognito_browser);
  EXPECT_FALSE(incognito_panel_ui->IsSidePanelShowing());
  EXPECT_FALSE(non_incognito_panel_ui->IsSidePanelShowing());

  // Run `sidePanel.open()` for the incognito profile. The panel should only
  // open in the incognito browser and not the non-incognito browser.
  RunOpenPanelForTabAndProfile(*extension, incognito_tab_id,
                               incognito_browser->GetProfile());
  EXPECT_TRUE(
      incognito_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
  EXPECT_FALSE(
      non_incognito_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
}

// Tests that calling `sidePanel.open()` for an extension with a global panel
// registered opens the panel on all tabs (since the registration is global,
// rather than contextual).
IN_PROC_BROWSER_TEST_F(ExtensionOpenSidePanelBrowserTest,
                       OpenSidePanel_OpenGlobalPanelOnInactiveTab) {
  const Extension* extension = LoadSidePanelExtension();
  ASSERT_TRUE(extension);
  // Register a global side panel.
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, "panel.html",
                /*enabled=*/true);

  int tab_id = GetCurrentTabId();
  // Open a new tab.
  OpenNewForegroundTab();
  int new_tab_id = GetCurrentTabId();
  ASSERT_NE(new_tab_id, tab_id);

  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());

  // Open the side panel on the original tab.
  RunOpenPanelForTab(*extension, tab_id);

  // Because it's a global side panel, it should be displaying in both the
  // original and the new tab.
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
}

// Tests that calling `sidePanel.open()` will override a different, active
// global side panel in the tab when the active tab's tab ID is provided.
IN_PROC_BROWSER_TEST_F(
    ExtensionOpenSidePanelBrowserTest,
    OpenSidePanel_OverridesGlobalPanelWithActiveTabIdProvided) {
  const Extension* extension = LoadSidePanelExtension();
  ASSERT_TRUE(extension);
  // Register a global side panel.
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, "panel.html",
                /*enabled=*/true);

  // Open a different global side panel (reading list).
  ShowEntryAndWait(SidePanelEntry::Key(SidePanelEntry::Id::kReadingList));
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kReadingList)));

  // Call `sidePanel.open()` on the current tab.
  RunOpenPanelForTab(*extension, GetCurrentTabId());

  // The extension side panel should be able to override the currently-open
  // side panel.
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
}

// Tests that calling `sidePanel.open()` will override a different, active
// global side panel in the tab when an inactive tab ID is provided.
IN_PROC_BROWSER_TEST_F(
    ExtensionOpenSidePanelBrowserTest,
    OpenSidePanel_OverridesGlobalPanelWithInactiveTabIdProvided) {
  const Extension* extension = LoadSidePanelExtension();
  ASSERT_TRUE(extension);
  // Register a global side panel.
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, "panel.html",
                /*enabled=*/true);

  int first_tab_id = GetCurrentTabId();
  OpenNewForegroundTab();

  // Open a different global side panel (reading list).
  ShowEntryAndWait(SidePanelEntry::Key(SidePanelEntry::Id::kReadingList));
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kReadingList)));

  // Call `sidePanel.open()` on the inactive tab.
  RunOpenPanelForTab(*extension, first_tab_id);

  // Even though the tab ID provided was for an inactive tab, the extension side
  // panel should be able to override the currently-open side panel in the
  // active tab since they are both global entries.
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
}

// Tests that calling `sidePanel.open()` with a contextual panel on the active
// tab will open that contextual panel and will not override a global panel
// that's open in a different tab.
IN_PROC_BROWSER_TEST_F(ExtensionOpenSidePanelBrowserTest,
                       OpenSidePanel_OpenContextualPanelInActiveTab) {
  const Extension* extension = LoadSidePanelExtension();
  ASSERT_TRUE(extension);

  // Open a global side panel (reading list) on the first tab.
  ShowEntryAndWait(SidePanelEntry::Key(SidePanelEntry::Id::kReadingList));
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kReadingList)));

  // Open a new tab.
  OpenNewForegroundTab();
  int new_tab_id = GetCurrentTabId();

  // Register a contextual side panel in the new tab.
  RunSetOptions(*extension, new_tab_id, "panel.html", /*enabled=*/true);

  // Call `sidePanel.open()` on the current tab.
  RunOpenPanelForTab(*extension, GetCurrentTabId());

  // The contextual side panel should show on the current tab.
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));

  // Switching back to the first tab, the global side panel (reading list)
  // should be active.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kReadingList)));
}

// Tests that calling `sidePanel.open()` for a different tab will not override
// an active contextual panel.
IN_PROC_BROWSER_TEST_F(
    ExtensionOpenSidePanelBrowserTest,
    OpenSidePanel_DoesNotOverrideActiveContextualPanelIfOtherTabIdProvided) {
  // Load two side panel extensions.
  const Extension* extension1 = LoadSidePanelExtension();
  ASSERT_TRUE(extension1);
  const Extension* extension2 = LoadSidePanelExtension();
  ASSERT_TRUE(extension2);

  // Create three tabs (the initial tab + two more).
  int first_tab_id = GetCurrentTabId();
  OpenNewForegroundTab();
  OpenNewForegroundTab();
  int third_tab_id = GetCurrentTabId();

  // Register a global side panel in the first extension.
  RunSetOptions(*extension1, /*tab_id=*/std::nullopt, "panel.html",
                /*enabled=*/true);
  // Register a contextual side panel in the second extension.
  RunSetOptions(*extension2, third_tab_id, "panel.html", /*enabled=*/true);

  SidePanelEntry::Key extension1_key = GetKey(extension1->id());
  SidePanelEntry::Key extension2_key = GetKey(extension2->id());

  // Show the contextual entry for the second extension on the active (third)
  // tab.
  ShowContextualEntryAndWait(extension2_key);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension2_key));

  // Now, run `sidePanel.open()` from the first extension. This is a global
  // panel, and shouldn't override the current tab's contextual panel.
  RunOpenPanelForTab(*extension1, first_tab_id);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension2_key));

  // However, the global panel of the first extension should be displayed in the
  // other two tabs (both the one explicitly specified and the second tab).
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension1_key));
  browser()->GetTabStripModel()->ActivateTabAt(1);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension1_key));
}

// Tests that calling `sidePanel.open()` will override an open contextual panel
// in an inactive tab if the tab ID provided matches.
IN_PROC_BROWSER_TEST_F(
    ExtensionOpenSidePanelBrowserTest,
    OpenSidePanel_OverridesContextualEntryInInactiveTabIfTabIdMatches) {
  // Load two side panel extensions.
  const Extension* extension1 = LoadSidePanelExtension();
  ASSERT_TRUE(extension1);
  const Extension* extension2 = LoadSidePanelExtension();
  ASSERT_TRUE(extension2);

  int first_tab_id = GetCurrentTabId();
  OpenNewForegroundTab();

  // Register a global side panel in the first extension.
  RunSetOptions(*extension1, /*tab_id=*/std::nullopt, "panel.html",
                /*enabled=*/true);
  // Register a contextual side panel in the second extension.
  RunSetOptions(*extension2, first_tab_id, "panel.html", /*enabled=*/true);

  SidePanelEntry::Key extension1_key = GetKey(extension1->id());
  SidePanelEntry::Key extension2_key = GetKey(extension2->id());

  // Show the contextual entry for the second extension on the inactive (first)
  // tab. The panel shouldn't be displayed on the active tab since it's
  // contextual.
  RunOpenPanelForTab(*extension2, first_tab_id);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(extension2_key));

  // Now, run `sidePanel.open()` from the first extension on the inactive
  // (first) tab. Even though this is a global side panel, in this case, it
  // *should* override the contextual panel because the tab ID was explicitly
  // specified.
  RunOpenPanelForTab(*extension1, first_tab_id);

  // As a result, the panel should be showing on the active tab (since it's
  // global)...
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension1_key));

  // ... As well as on the inactive (first) tab.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension1_key));
}

// Tests that calling `sidePanel.open()` can override an active contextual
// panel if the `tabId` of that tab is specified.
IN_PROC_BROWSER_TEST_F(ExtensionOpenSidePanelBrowserTest,
                       OpenSidePanel_OverridesActiveContextualPanelOnSameTab) {
  // Load two side panel extensions.
  const Extension* extension1 = LoadSidePanelExtension();
  ASSERT_TRUE(extension1);
  const Extension* extension2 = LoadSidePanelExtension();
  ASSERT_TRUE(extension2);

  int current_tab_id = GetCurrentTabId();

  // Register a global side panel in the first extension.
  RunSetOptions(*extension1, /*tab_id=*/std::nullopt, "panel.html",
                /*enabled=*/true);
  // Register a contextual side panel in the second extension.
  RunSetOptions(*extension2, current_tab_id, "panel.html", /*enabled=*/true);

  SidePanelEntry::Key extension1_key = GetKey(extension1->id());
  SidePanelEntry::Key extension2_key = GetKey(extension2->id());

  // Show the contextual entry for the second extension on the active (third)
  // tab.
  ShowContextualEntryAndWait(extension2_key);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension2_key));

  // Now, run `sidePanel.open()` from the first extension. This should override
  // the current (contextual) panel since the active tab ID was provided.
  RunOpenPanelForTab(*extension1, current_tab_id);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension1_key));
}

// Tests that calling `sidePanel.open()` on an inactive tab with a contextual
// side panel sets that panel as the active entry for that tab, but does not
// open the side panel in the active tab.
IN_PROC_BROWSER_TEST_F(ExtensionOpenSidePanelBrowserTest,
                       OpenSidePanel_OpenContextualPanelInInactiveTab) {
  const Extension* extension = LoadSidePanelExtension();
  ASSERT_TRUE(extension);

  int first_tab_id = GetCurrentTabId();
  SidePanelEntry::Key extension_key = GetKey(extension->id());

  // Open a new tab.
  OpenNewForegroundTab();

  // Register a contextual side panel in the first tab.
  RunSetOptions(*extension, first_tab_id, "panel.html", true);

  // Call `sidePanel.open()` on the first tab.
  RunOpenPanelForTab(*extension, first_tab_id);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());

  // The contextual side panel should not show on the current tab.
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Switch to the first tab; the contextual panel should be shown.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
}

// Tests calling `sidePanel.open()` with a given window ID will open the
// side panel in that window when there is no active side panel.
IN_PROC_BROWSER_TEST_F(ExtensionOpenSidePanelBrowserTest,
                       OpenSidePanel_WindowId_OpenWithNoActivePanel) {
  const Extension* extension = LoadSidePanelExtension();
  ASSERT_TRUE(extension);
  // Register a global side panel.
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, "panel.html",
                /*enabled=*/true);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());

  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
  // Run `sidePanel.open()`. The panel should open.
  RunOpenPanelForWindow(*extension, GetCurrentWindowId());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
}

// Tests calling `sidePanel.open()` with a given window ID for an incognito
// window will open the side panel in that window when there is no active side
// panel.
IN_PROC_BROWSER_TEST_F(ExtensionOpenSidePanelBrowserTest,
                       OpenSidePanel_WindowId_OpenWithNoActivePanel_Incognito) {
  const Extension* extension =
      LoadSidePanelExtension(/*allow_in_incognito=*/true, /*split_mode=*/true);
  ASSERT_TRUE(extension);
  // Register a global side panel.
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, "panel.html",
                /*enabled=*/true);

  // For clarity sake, use a named reference to the non-incognito browser.
  BrowserWindowInterface* non_incognito_browser = browser();

  // Open an incognito browser window to use and get the window id.
  BrowserWindowInterface* incognito_browser =
      OpenURLOffTheRecord(browser()->GetProfile(), GURL("about:blank"));
  ASSERT_TRUE(incognito_browser);
  int incognito_window_id = ExtensionTabUtil::GetWindowId(incognito_browser);

  SidePanelUI* const incognito_panel_ui = SidePanelUI::From(incognito_browser);
  SidePanelUI* const non_incognito_panel_ui =
      SidePanelUI::From(non_incognito_browser);
  EXPECT_FALSE(incognito_panel_ui->IsSidePanelShowing());
  EXPECT_FALSE(non_incognito_panel_ui->IsSidePanelShowing());

  // Run `sidePanel.open()`. The panel should open in the active tab of the
  // incognito browser.
  RunOpenPanelForWindowAndProfile(*extension, incognito_window_id,
                                  incognito_browser->GetProfile());
  EXPECT_TRUE(
      incognito_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
  EXPECT_FALSE(
      non_incognito_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
}

// Tests calling `sidePanel.open()` with a given window ID will override an
// active global side panel in that window.
IN_PROC_BROWSER_TEST_F(ExtensionOpenSidePanelBrowserTest,
                       OpenSidePanel_WindowId_OverridesActiveGlobalPanel) {
  const Extension* extension = LoadSidePanelExtension();
  ASSERT_TRUE(extension);
  // Register a global side panel.
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, "panel.html",
                /*enabled=*/true);

  // Open a different global side panel (reading list).
  ShowEntryAndWait(SidePanelEntry::Key(SidePanelEntry::Id::kReadingList));
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntry::Id::kReadingList)));

  // Call `sidePanel.open()` on the current tab.
  RunOpenPanelForWindow(*extension, GetCurrentWindowId());

  // The extension side panel should be able to override the currently-open
  // side panel.
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
}

// Tests calling `sidePanel.open()` with a given window ID will not override an
// active contextual panel.
IN_PROC_BROWSER_TEST_F(
    ExtensionOpenSidePanelBrowserTest,
    OpenSidePanel_WindowId_DoesNotOverrideActiveContextualPanel) {
  // Load two side panel extensions.
  const Extension* extension1 = LoadSidePanelExtension();
  ASSERT_TRUE(extension1);
  const Extension* extension2 = LoadSidePanelExtension();
  ASSERT_TRUE(extension2);

  OpenNewForegroundTab();
  int second_tab_id = GetCurrentTabId();

  // Register a global side panel in the first extension.
  RunSetOptions(*extension1, /*tab_id=*/std::nullopt, "panel.html",
                /*enabled=*/true);
  // Register a contextual side panel in the second extension.
  RunSetOptions(*extension2, second_tab_id, "panel.html", /*enabled=*/true);

  SidePanelEntry::Key extension1_key = GetKey(extension1->id());
  SidePanelEntry::Key extension2_key = GetKey(extension2->id());

  // Show the contextual entry for the second extension on the active tab.
  ShowContextualEntryAndWait(extension2_key);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension2_key));

  // Now, run `sidePanel.open()` from the first extension. This is a global
  // panel, and shouldn't override the current tab's contextual panel.
  RunOpenPanelForWindow(*extension1, GetCurrentWindowId());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension2_key));

  // However, the global panel of the first extension should be displayed in
  // the other tab.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension1_key));
}

// Tests calling `sidePanel.open()` with a given window ID will not override an
// inactive contextual panel.
IN_PROC_BROWSER_TEST_F(
    ExtensionOpenSidePanelBrowserTest,
    OpenSidePanel_WindowId_DoesNotOverrideInactiveContextualPanel) {
  // Load two side panel extensions.
  const Extension* extension1 = LoadSidePanelExtension();
  ASSERT_TRUE(extension1);
  const Extension* extension2 = LoadSidePanelExtension();
  ASSERT_TRUE(extension2);

  int first_tab_id = GetCurrentTabId();
  OpenNewForegroundTab();

  // Register a global side panel in the first extension.
  RunSetOptions(*extension1, /*tab_id=*/std::nullopt, "panel.html",
                /*enabled=*/true);
  // Register a contextual side panel in the second extension.
  RunSetOptions(*extension2, first_tab_id, "panel.html", /*enabled=*/true);

  SidePanelEntry::Key extension1_key = GetKey(extension1->id());
  SidePanelEntry::Key extension2_key = GetKey(extension2->id());

  // Show the contextual entry for the second extension on the inactive tab.
  RunOpenPanelForTab(*extension2, first_tab_id);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());

  // Now, run `sidePanel.open()` from the first extension. This is a global
  // panel, and shouldn't override the inactive tab's contextual panel, but
  // it should be displayed in the active tab.
  RunOpenPanelForWindow(*extension1, GetCurrentWindowId());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension1_key));

  // The first tab should still show the contextual panel.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension2_key));
}

// Tests calling `sidePanel.open()` with `kCurrentWindowId` opens the side panel
// in the current window.
IN_PROC_BROWSER_TEST_F(ExtensionOpenSidePanelBrowserTest,
                       OpenSidePanel_CurrentWindow) {
  const Extension* extension = LoadSidePanelExtension();
  ASSERT_TRUE(extension);

  // Register a global side panel.
  RunSetOptions(*extension, /*tab_id=*/std::nullopt, "panel.html",
                /*enabled=*/true);

  // Open a second browser window.
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);
  ui_test_utils::BrowserDidBecomeActiveWaiter(second_browser).Wait();

  SidePanelUI* const first_side_panel_ui = SidePanelUI::From(browser());
  SidePanelUI* const second_side_panel_ui = SidePanelUI::From(second_browser);

  EXPECT_FALSE(
      first_side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
  EXPECT_FALSE(
      second_side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));

  // Run `sidePanel.open()` with `kCurrentWindowId`.
  // Since this test runs the function manually with no specific window,
  // `WINDOW_ID_CURRENT` should fall back to the foremost one.
  RunOpenPanelForWindow(*extension, extension_misc::kCurrentWindowId);

  EXPECT_FALSE(
      first_side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
  EXPECT_TRUE(
      second_side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
}

// Tests that extension context menus show the "(Open / Close) side panel" menu
// item when appropriate, and that the menu item toggles the global side panel.
IN_PROC_BROWSER_TEST_F(
    ExtensionOpenSidePanelBrowserTest,
    OpenSidePanel_ContextMenu_GlobalPanel_ToggleSidePanelVisibility) {
  // Intentionally navigate and commit a new tab. The first tab in the browser
  // does not do this, this causes a failure in the origin_ CHECK since a tuple
  // origin and an opaque origin are never the same. More info in url/origin.h.
  OpenNewForegroundTab();

  {
    // Verify the "Open side panel" entry is absent if the extension does not
    // have the side panel permission.
    const Extension* no_side_panel_extension = LoadNoSidePanelExtension();
    ASSERT_TRUE(no_side_panel_extension);

    auto* menu = GetContextMenuForExtension(no_side_panel_extension->id());
    EXPECT_EQ(
        GetCommandState(
            *menu, ExtensionContextMenuModel::TOGGLE_SIDE_PANEL_VISIBILITY),
        CommandState::kAbsent);
  }

  const Extension* side_panel_extension = LoadSidePanelExtension();
  ASSERT_TRUE(side_panel_extension);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(
      GetKey(side_panel_extension->id())));

  {
    // Verify the "Open side panel" entry is absent if the extension has the
    // side panel permission but hasn't set a global panel for the tab.
    auto* menu = GetContextMenuForExtension(side_panel_extension->id());
    EXPECT_EQ(
        GetCommandState(
            *menu, ExtensionContextMenuModel::TOGGLE_SIDE_PANEL_VISIBILITY),
        CommandState::kAbsent);
  }

  {
    // Verify the "Open side panel" entry is present if the extension has the
    // side panel permission and sets a global panel.
    RunSetOptions(*side_panel_extension, /*tab_id=*/std::nullopt,
                  /*path=*/"panel_1.html",
                  /*enabled=*/true);
    auto* menu = GetContextMenuForExtension(side_panel_extension->id());
    EXPECT_EQ(
        GetCommandState(
            *menu, ExtensionContextMenuModel::TOGGLE_SIDE_PANEL_VISIBILITY),
        CommandState::kEnabled);

    // Simulate clicking on the "Open side panel" menu item. This should open
    // the side panel.
    menu->ExecuteCommand(
        extensions::ExtensionContextMenuModel::TOGGLE_SIDE_PANEL_VISIBILITY, 0);
    EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(
        GetKey(side_panel_extension->id())));

    // Clicking on the menu item again should close the side panel.
    menu->ExecuteCommand(
        extensions::ExtensionContextMenuModel::TOGGLE_SIDE_PANEL_VISIBILITY, 0);
    WaitForSidePanelClose();
    EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(
        GetKey(side_panel_extension->id())));
  }
}

// Fixture for tests that press the Views-based ExtensionsToolbarButton, which
// ToolbarView only creates when features::IsWebUIExtensionsContainerEnabled()
// is false.
class ExtensionOpenSidePanelViewsToolbarBrowserTest
    : public ExtensionOpenSidePanelBrowserTest {
 public:
  ExtensionOpenSidePanelViewsToolbarBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kWebUIExtensionsContainer);
  }
  ~ExtensionOpenSidePanelViewsToolbarBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ExtensionOpenSidePanelViewsToolbarBrowserTest,
                       PinExtensionViaSidePanelJourneyCompletion) {
  // Intentionally navigate and commit a new tab. The first tab in the browser
  // does not do this, this causes a failure in the origin_ CHECK since a tuple
  // origin and an opaque origin are never the same. More info in url/origin.h.
  OpenNewForegroundTab();

  const Extension* side_panel_extension = LoadSidePanelExtension();
  ASSERT_TRUE(side_panel_extension);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(
      GetKey(side_panel_extension->id())));

  base::HistogramTester histograms;
  const std::string step_reached =
      base::StrCat({"CriticalUserJourney.", metrics::kPinExtensionJourney.name,
                    ".StepReached"});
  const std::string result = base::StrCat(
      {"CriticalUserJourney.", metrics::kPinExtensionJourney.name, ".Result"});
  constexpr int kMenuShownStep =
      static_cast<int>(metrics::PinExtensionJourneySteps::kExtensionsMenuShown);
  constexpr int kPinViaMenuStep = static_cast<int>(
      metrics::PinExtensionJourneySteps::kPinExtensionsViaMenuItem);
  constexpr int kPinViaSidePanelStep = static_cast<int>(
      metrics::PinExtensionJourneySteps::kPinExtensionsViaSidePanelPinButton);
  histograms.ExpectBucketCount(step_reached, kMenuShownStep, 0);
  histograms.ExpectBucketCount(step_reached, kPinViaSidePanelStep, 0);

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());

  ExtensionsToolbarButton* const extensions_button =
      browser_view->toolbar()->GetExtensionsButton();
  ASSERT_TRUE(extensions_button);

  // Start the pin extension journey by opening the extensions menu.
  views::test::InteractionTestUtilSimulatorViews::PressButton(
      extensions_button, ui::test::InteractionTestUtil::InputType::kMouse);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(step_reached, kMenuShownStep) > 0;
  }));
  histograms.ExpectBucketCount(step_reached, kPinViaMenuStep, 0);

  // Open the extensions side panel
  RunSetOptions(*side_panel_extension, /*tab_id=*/std::nullopt,
                /*path=*/"panel_1.html",
                /*enabled=*/true);
  auto* menu = GetContextMenuForExtension(side_panel_extension->id());
  menu->ExecuteCommand(
      extensions::ExtensionContextMenuModel::TOGGLE_SIDE_PANEL_VISIBILITY, 0);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(
      GetKey(side_panel_extension->id())));

  // Pin the extensions side panel
  views::ToggleImageButton* const pin_button =
      views::ElementTrackerViews::GetInstance()
          ->GetUniqueViewAs<views::ToggleImageButton>(
              kSidePanelPinButtonElementId,
              views::ElementTrackerViews::GetContextForView(browser_view));
  EXPECT_TRUE(pin_button->GetVisible());
  views::test::InteractionTestUtilSimulatorViews::PressButton(
      pin_button, ui::test::InteractionTestUtil::InputType::kMouse);
  histograms.ExpectBucketCount(step_reached, kMenuShownStep, 1);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(step_reached, kPinViaSidePanelStep) > 0;
  }));
  histograms.ExpectUniqueSample(
      result, metrics::CriticalUserJourneySession::JourneyResult::kCompleted,
      1);
}

// Tests that extension context menus show the "(Open / Close) side panel" menu
// item when appropriate, and that the menu item toggles the contextual side
// panel.
IN_PROC_BROWSER_TEST_F(
    ExtensionOpenSidePanelBrowserTest,
    OpenSidePanel_ContextMenu_ContextualPanel_ToggleSidePanelVisibility) {
  const Extension* side_panel_extension = LoadSidePanelExtension();
  ASSERT_TRUE(side_panel_extension);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(
      GetKey(side_panel_extension->id())));

  // Add a second tab to the browser and set a contextual panel for it.
  OpenNewForegroundTab();
  int new_tab_id = GetCurrentTabId();
  RunSetOptions(*side_panel_extension, /*tab_id=*/new_tab_id,
                /*path=*/"panel_1.html",
                /*enabled=*/true);

  {
    // Verify the "Open side panel" entry is present if the extension has the
    // side panel permission and a contextual panel is set for the tab.
    auto* menu = GetContextMenuForExtension(side_panel_extension->id());
    EXPECT_EQ(
        GetCommandState(
            *menu, ExtensionContextMenuModel::TOGGLE_SIDE_PANEL_VISIBILITY),
        CommandState::kEnabled);

    // Simulate clicking on the "Open side panel" menu item. This should open
    // the side panel.
    menu->ExecuteCommand(
        extensions::ExtensionContextMenuModel::TOGGLE_SIDE_PANEL_VISIBILITY, 0);
    EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(
        GetKey(side_panel_extension->id())));

    // Clicking on the menu item again should close the side panel.
    menu->ExecuteCommand(
        extensions::ExtensionContextMenuModel::TOGGLE_SIDE_PANEL_VISIBILITY, 0);
    WaitForSidePanelClose();
    EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(
        GetKey(side_panel_extension->id())));
  }

  // Activate the first tab which does not have a contextual panel.
  browser()->GetTabStripModel()->ActivateTabAt(0);

  {
    // Verify the "Open side panel" entry is absent if the extension has the
    // side panel permission but no contextual panel set on the tab.
    auto* menu = GetContextMenuForExtension(side_panel_extension->id());
    EXPECT_EQ(
        GetCommandState(
            *menu, ExtensionContextMenuModel::TOGGLE_SIDE_PANEL_VISIBILITY),
        CommandState::kAbsent);
  }
}

// Tests that the extension context menus "(Open / Close) side panel" menu item
// does nothing if the page navigated while the menu is open.
IN_PROC_BROWSER_TEST_F(
    ExtensionOpenSidePanelBrowserTest,
    OpenSidePanel_ContextMenu_ContextualPanel_PageNavigations) {
  scoped_refptr<const extensions::Extension> side_panel_extension =
      LoadSidePanelExtension();

  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(
      GetKey(side_panel_extension->id())));

  // Intentionally add a new tab in order to update the origin url in the
  // context menus.
  OpenNewForegroundTab();

  int new_tab_id = GetCurrentTabId();
  RunSetOptions(*side_panel_extension, /*tab_id=*/new_tab_id,
                /*path=*/"panel_1.html",
                /*enabled=*/true);

  {
    // Verify the "Open side panel" entry is present if the extension has the
    // side panel permission and a contextual panel is set for the tab.
    auto* menu = GetContextMenuForExtension(side_panel_extension->id());
    EXPECT_EQ(GetCommandState(*menu, extensions::ExtensionContextMenuModel::
                                         TOGGLE_SIDE_PANEL_VISIBILITY),
              CommandState::kEnabled);

    // Navigate to another page while the menu is open.
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("https://2.com")));

    // Ensure that the menu item does not open the side panel.
    menu->ExecuteCommand(
        extensions::ExtensionContextMenuModel::TOGGLE_SIDE_PANEL_VISIBILITY, 0);
    EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(
        GetKey(side_panel_extension->id())));
  }
}

// Verify that sidePanel.getLayout() reflects the current side panel
// alignment ("left" or "right").
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest, GetLayout) {
  TestExtensionDir dir;
  dir.WriteManifest(R"({
    "name": "GetLayout Test",
    "version": "1.0",
    "manifest_version": 3,
    "permissions": ["sidePanel"],
    "background": { "service_worker": "bg.js" }
  })");
  dir.WriteFile(FILE_PATH_LITERAL("bg.js"), R"(
    let side = null;

    function fetchLayout() {
      chrome.sidePanel.getLayout(res => {
        if (!res || !res.side) {
          return false;
        }
        side = res.side;
      });
      return true;
    }

    function isLayout(expectedSide) {
      return side === expectedSide;
    }

    function reset() {
      side = null;
      return true;
    }
  )");
  const Extension* ext = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(ext);

  auto* prefs = browser()->GetProfile()->GetPrefs();

  // Helper that sets the side panel alignment preference and
  // then verifies that getLayout() returns the expected side.
  auto runCheck = [&](bool pref, const char* expectedSide) {
    // Set the side panel alignment preference.
    prefs->SetBoolean(prefs::kSidePanelHorizontalAlignment, pref);

    // Call getLayout(), and verify whether the retrieved panel layout
    // contains the side value.
    EXPECT_TRUE(ExecuteScriptInBackgroundPage(
                    ext->id(), "chrome.test.sendScriptResult(fetchLayout());")
                    .GetBool());

    // Verify the retrieved side matches the expected side.
    EXPECT_TRUE(
        ExecuteScriptInBackgroundPage(
            ext->id(),
            base::StringPrintf("chrome.test.sendScriptResult(isLayout('%s'));",
                               expectedSide))
            .GetBool());

    // Reset the stored side value.
    EXPECT_TRUE(ExecuteScriptInBackgroundPage(
                    ext->id(), "chrome.test.sendScriptResult(reset());")
                    .GetBool());
  };

  // Verify that the side panel is aligned to the left when the preference is
  // false, and to the right when it’s true.
  runCheck(false, "left");
  runCheck(true, "right");
}

class ExtensionCloseSidePanelBrowserTest
    : public ExtensionSidePanelBrowserTest {
 public:
  ExtensionCloseSidePanelBrowserTest() = default;
  ~ExtensionCloseSidePanelBrowserTest() override = default;

 protected:
  void RunClosePanel(const Extension& extension,
                     std::optional<int> tab_id,
                     std::optional<int> window_id) {
    auto function = base::MakeRefCounted<SidePanelCloseFunction>();
    function->set_extension(&extension);

    base::DictValue options;
    if (tab_id) {
      options.Set("tabId", *tab_id);
    }
    if (window_id) {
      options.Set("windowId", *window_id);
    }

    std::string args_str =
        base::WriteJson(base::ListValue().Append(std::move(options)))
            .value_or("");
    EXPECT_TRUE(
        api_test_utils::RunFunction(function.get(), args_str, profile()))
        << function->GetError();
  }
};

// Tests closing the global side panel using the windowId.
IN_PROC_BROWSER_TEST_F(ExtensionCloseSidePanelBrowserTest,
                       CloseGlobalSidePanel_ByWindowId) {
  // Load the extension and verify its global panel registration.
  scoped_refptr<const Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(extension);
  SidePanelEntry::Key extension_key = GetKey(extension->id());
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  EXPECT_TRUE(
      SidePanelRegistry::From(browser())->GetEntryForKey(extension_key));

  // Show the extension's side panel and verify it is visible.
  side_panel_ui->Show(extension_key);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Close the panel by calling the API with only the `windowId` specified.
  RunClosePanel(*extension, /*tab_id=*/std::nullopt, GetCurrentWindowId());

  WaitForSidePanelClose();
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
}

// Tests closing a contextual side panel on the active tab using the tabId.
IN_PROC_BROWSER_TEST_F(ExtensionCloseSidePanelBrowserTest,
                       CloseContextualSidePanelOnActiveTab_ByTabId) {
  scoped_refptr<const Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/setoptions"));
  ASSERT_TRUE(extension);

  content::WebContents* active_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  SidePanelEntry::Key extension_key = GetKey(extension->id());

  // Enable a contextual panel for the active tab.
  RunSetOptions(*extension, GetCurrentTabId(), "panel_2.html",
                /*enabled=*/true);
  SidePanelRegistry* contextual_registry =
      SidePanelRegistry::GetDeprecated(active_web_contents);
  ASSERT_TRUE(contextual_registry->GetEntryForKey(extension_key));

  // Show the panel and verify it is visible.
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->Show(extension_key);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Close the panel by calling the API with only the `tabId` specified.
  RunClosePanel(*extension, GetCurrentTabId(), /*window_id=*/std::nullopt);
  WaitForSidePanelClose();
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
}

// Tests that closing a contextual panel on an inactive tab resets that tab's
// panel state, preventing it from reopening on a future tab switch.
IN_PROC_BROWSER_TEST_F(ExtensionCloseSidePanelBrowserTest,
                       CloseContextualPanelOnInactiveTab) {
  scoped_refptr<const Extension> extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/setoptions"));
  ASSERT_TRUE(extension);
  SidePanelEntry::Key extension_key = GetKey(extension->id());

  // We start on the first tab.
  content::WebContents* first_tab_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(first_tab_contents);
  RunSetOptions(*extension, GetCurrentTabId(), "panel_2.html",
                /*enabled=*/true);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->Show(extension_key);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Open a second tab.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("about:blank"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  content::WebContents* second_tab_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  int second_tab_id = ExtensionTabUtil::GetTabId(second_tab_contents);

  // In the second tab, enable and show a contextual panel.
  SidePanelRegistry* second_tab_registry =
      SidePanelRegistry::GetDeprecated(second_tab_contents);
  ASSERT_TRUE(second_tab_registry);
  RunSetOptions(*extension, second_tab_id, "panel_2.html", /*enabled=*/true);
  side_panel_ui->Show(extension_key);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
  EXPECT_TRUE(second_tab_registry->GetActiveEntry().has_value());

  // Switch back to the first tab, making the second tab inactive.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_EQ(first_tab_contents,
            browser()->GetTabStripModel()->GetActiveWebContents());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // From the first tab, call `sidePanel.close()` targeting the inactive second
  // tab.
  RunClosePanel(*extension, second_tab_id, /*window_id=*/std::nullopt);

  // Directly check that the inactive tab's registry has been reset.
  EXPECT_FALSE(second_tab_registry->GetActiveEntry().has_value());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Switch back to the second tab to confirm the panel does not reopen.
  browser()->GetTabStripModel()->ActivateTabAt(1);
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(extension_key));
}

// Tests that closing a global panel with a windowId resets its state and
// prevents it from reopening on a future tab switch when a contextual panel is
// active on the current tab.
IN_PROC_BROWSER_TEST_F(ExtensionCloseSidePanelBrowserTest,
                       CloseGlobalPanel_WhenContextualPanelIsActive) {
  // Load an extension with a global panel and another with a contextual panel.
  scoped_refptr<const Extension> global_extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/simple_default"));
  ASSERT_TRUE(global_extension);
  SidePanelEntry::Key global_key = GetKey(global_extension->id());

  scoped_refptr<const Extension> contextual_extension = LoadExtension(
      test_data_dir_.AppendASCII("api_test/side_panel/setoptions"));
  ASSERT_TRUE(contextual_extension);
  SidePanelEntry::Key contextual_key = GetKey(contextual_extension->id());
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  SidePanelRegistry* const global_registry = SidePanelRegistry::From(browser());

  // Show the global panel first to set it as the window's active global entry.
  side_panel_ui->Show(global_key);
  ASSERT_TRUE(side_panel_ui->IsSidePanelEntryShowing(global_key));

  ASSERT_TRUE(global_registry->GetActiveEntry().has_value());

  // Enable and show the contextual panel, which will replace the global
  // panel in the UI.
  RunSetOptions(*contextual_extension, GetCurrentTabId(), "panel_2.html", true);
  side_panel_ui->Show(contextual_key);
  ASSERT_TRUE(side_panel_ui->IsSidePanelEntryShowing(contextual_key));

  // Call close with a windowId on the `global_extension`.
  RunClosePanel(*global_extension, /*tab_id=*/std::nullopt,
                GetCurrentWindowId());

  // The contextual panel should remain visible.
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(contextual_key));
  // The global registry's active entry should be reset.
  EXPECT_FALSE(global_registry->GetActiveEntry().has_value());
}

class ExtensionOnOpenedEventSidePanelBrowserTest
    : public ExtensionSidePanelBrowserTest {
 protected:
  const Extension* CreateOnOpenedTestExtension(
      const std::string& message_to_send = "\"panel_opened\"") {
    test_dirs_.emplace_back();
    TestExtensionDir& test_dir = test_dirs_.back();

    test_dir.WriteFile(FILE_PATH_LITERAL("panel.html"), "<html></html>");
    test_dir.WriteFile(FILE_PATH_LITERAL("manifest.json"), R"({
      "name": "Side Panel onOpened Test",
      "version": "1.0", "manifest_version": 3,
      "permissions": ["sidePanel"],
      "background": { "service_worker": "background.js" }
    })");
    test_dir.WriteFile(FILE_PATH_LITERAL("background.js"),
                       base::StringPrintf(R"(
      chrome.sidePanel.onOpened.addListener((openInfo) => {
        chrome.test.sendMessage(%s);
      });
      chrome.test.sendMessage("ready");
    )",
                                          message_to_send.c_str()));

    ExtensionTestMessageListener ready_listener("ready");
    const Extension* extension = LoadExtension(test_dir.UnpackedPath());
    if (!extension || !ready_listener.WaitUntilSatisfied()) {
      return nullptr;
    }
    return extension;
  }

 private:
  std::vector<TestExtensionDir> test_dirs_;
};

// Tests that onOpened fires when the panel is opened for the first time.
IN_PROC_BROWSER_TEST_F(ExtensionOnOpenedEventSidePanelBrowserTest,
                       OnOpened_FiresOnShow) {
  const Extension* extension = CreateOnOpenedTestExtension();
  ASSERT_TRUE(extension);

  // Set up a listener for the message from the extension's onOpened event.
  ExtensionTestMessageListener opened_listener("panel_opened");

  // Enable the panel and show it.
  RunSetOptions(*extension, GetCurrentTabId(), "panel.html", /*enabled=*/true);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->Show(GetKey(extension->id()));

  // Assert that the onOpened event fired and our listener received the message.
  EXPECT_TRUE(opened_listener.WaitUntilSatisfied());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
}

// Tests that onOpened is NOT fired when switching back to a tab where the panel
// was already open.
IN_PROC_BROWSER_TEST_F(ExtensionOnOpenedEventSidePanelBrowserTest,
                       OnOpened_NotFiredOnTabSwitch) {
  const Extension* extension = CreateOnOpenedTestExtension();
  ASSERT_TRUE(extension);
  SidePanelEntry::Key extension_key = GetKey(extension->id());

  // Set up a listener for the message from the onOpened event.
  ExtensionTestMessageListener opened_listener("panel_opened");

  // Show the panel on the first tab.
  RunSetOptions(*extension, GetCurrentTabId(), "panel.html", /*enabled=*/true);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->Show(extension_key);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Verify the onOpened event fired for this initial opening.
  ASSERT_TRUE(opened_listener.WaitUntilSatisfied());

  // Open a new tab, which hides the panel.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("about:blank"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  EXPECT_FALSE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Set up a new observer to capture events from this point forward.
  TestEventRouterObserver observer(EventRouter::Get(profile()));

  // Switch back to the first tab. The panel should reopen.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(extension_key));

  // Verify that the onOpened event key is NOT in the dispatched events.
  EXPECT_EQ(0u, observer.dispatched_events().count(
                    api::side_panel::OnOpened::kEventName));
}

// Tests that the sidePanel.onOpened event fires with the correct event payload.
IN_PROC_BROWSER_TEST_F(ExtensionOnOpenedEventSidePanelBrowserTest,
                       OnOpened_FiresWithCorrectEventPayload) {
  // Create an extension that sends the event payload as a JSON string when the
  // onOpened event fires.
  const Extension* extension = CreateOnOpenedTestExtension(
      /*message_to_send=*/"JSON.stringify(openInfo)");
  ASSERT_TRUE(extension);

  // Listen for the message from the extension.
  ExtensionTestMessageListener opened_listener;

  // Enable and show the side panel.
  RunSetOptions(*extension, GetCurrentTabId(), "panel.html", /*enabled=*/true);
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->Show(GetKey(extension->id()));

  // Wait for the onOpened event to fire and send its message.
  ASSERT_TRUE(opened_listener.WaitUntilSatisfied());
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));

  // Parse the JSON string received from the extension.
  std::optional<base::Value> value = base::JSONReader::Read(
      opened_listener.message(), base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(value);
  ASSERT_TRUE(value->is_dict());
  const base::DictValue& open_info = value->GetDict();

  // Verify that the `tabId` from the event payload matches where the panel was
  // opened.
  std::optional<int> tab_id_from_event = open_info.FindInt("tabId");
  ASSERT_TRUE(tab_id_from_event.has_value());
  EXPECT_EQ(GetCurrentTabId(), tab_id_from_event.value());

  // Verify that the `windowId` from the event payload matches where the panel
  // was opened.
  std::optional<int> window_id_from_event = open_info.FindInt("windowId");
  ASSERT_TRUE(window_id_from_event.has_value());
  EXPECT_EQ(GetCurrentWindowId(), window_id_from_event.value());

  // Verify that the `path` from the event payload matches the path set for the
  // panel.
  const std::string* path_from_event = open_info.FindString("path");
  ASSERT_TRUE(path_from_event);
  EXPECT_EQ("/panel.html", *path_from_event);
}

class ExtensionOnClosedEventSidePanelBrowserTest
    : public ExtensionSidePanelBrowserTest {
 public:
  ExtensionOnClosedEventSidePanelBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kExtensionsPinnedByDefault);
  }

 protected:
  // Helper to load a test extension configured for the onClosed event tests.
  const Extension* CreateOnClosedTestExtension() {
    test_dirs_.emplace_back();
    extensions::TestExtensionDir& test_dir = test_dirs_.back();

    test_dir.WriteFile(FILE_PATH_LITERAL("panel.html"), "<html></html>");
    test_dir.WriteFile(FILE_PATH_LITERAL("manifest.json"), R"({
      "name": "Side Panel onClosed Test",
      "version": "1.0", "manifest_version": 3,
      "permissions": ["sidePanel", "tabs"],
      "background": { "service_worker": "background.js" }
    })");
    test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), R"(
      let expectedWindowId, expectedTabId;

      // This function is used only in tests where the context of the opened
      // side panel has been changed.
      function updateExpectedContext(newContext) {
        if (newContext && newContext.windowId && newContext.tabId) {
          expectedWindowId = newContext.windowId;
          expectedTabId = newContext.tabId;
          return true;
        }
        return false;
      }

      chrome.test.runTests([
        // Test that the onClosed event fires with the correct arguments.
        async function onClosedEventFires() {
          const [tab] = await chrome.tabs.query(
              {active: true, currentWindow: true});
          expectedWindowId = tab.windowId;
          expectedTabId = tab.id;

          chrome.sidePanel.onClosed.addListener(function listener(closeInfo) {
            chrome.test.assertEq(expectedTabId, closeInfo.tabId);
            chrome.test.assertEq('/panel.html', closeInfo.path);
            chrome.test.assertEq(expectedWindowId, closeInfo.windowId);
            chrome.sidePanel.onClosed.removeListener(listener);
            chrome.test.succeed();
          });

          // Enable the side panel and let the C++ test know it can proceed.
          await chrome.sidePanel.setOptions(
              {tabId: tab.id, path: 'panel.html', enabled: true});
          chrome.test.sendMessage("ready");
        }
      ]);
  )");

    ExtensionTestMessageListener ready_listener("ready");
    const Extension* extension = LoadExtension(test_dir.UnpackedPath());
    if (!extension) {
      return nullptr;
    }

    // Wait for the extension to be ready before returning.
    if (!ready_listener.WaitUntilSatisfied()) {
      return nullptr;
    }
    return extension;
  }

 private:
  std::vector<extensions::TestExtensionDir> test_dirs_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that onClosed fires when the hosting tab is closed.
IN_PROC_BROWSER_TEST_F(ExtensionOnClosedEventSidePanelBrowserTest,
                       OnClosedEvent_TabClosed) {
  // Open a new tab first to prevent the browser from shutting down.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("about:blank"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());

  extensions::ResultCatcher result_catcher;

  // Create and load the test extension.
  const Extension* extension = CreateOnClosedTestExtension();
  ASSERT_TRUE(extension);

  // Show the extension's panel and verify it is active.
  SidePanelEntry* extension_entry =
      GetCurrentTabRegistry()->GetEntryForKey(GetKey(extension->id()));
  ASSERT_TRUE(extension_entry);

  // Restrict the helper to ONLY wait for the side panel host. This prevents it
  // from accidentally catching the background page's load event.
  extensions::ExtensionHostTestHelper host_helper(profile(), extension->id());
  host_helper.RestrictToType(extensions::mojom::ViewType::kExtensionSidePanel);

  ShowContextualEntryAndWait(GetKey(extension->id()));

  // Strictly block until the side panel is fully loaded.
  host_helper.WaitForHostCompletedFirstLoad();

  // Close the active tab, which has the panel. This action should trigger the
  // onClosed event in the extension.
  browser()->GetTabStripModel()->CloseWebContentsAt(
      browser()->GetTabStripModel()->active_index(),
      TabCloseTypes::CLOSE_USER_GESTURE);

  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

// Tests that onClosed fires when the panel is replaced by another.
IN_PROC_BROWSER_TEST_F(ExtensionOnClosedEventSidePanelBrowserTest,
                       OnClosedEvent_PanelReplaced) {
  extensions::ResultCatcher result_catcher;

  // Create and load the test extension.
  const Extension* extension = CreateOnClosedTestExtension();
  ASSERT_TRUE(extension);

  // Show the extension's panel and verify it is active.
  SidePanelEntry* extension_entry =
      GetCurrentTabRegistry()->GetEntryForKey(GetKey(extension->id()));
  ASSERT_TRUE(extension_entry);
  ShowContextualEntryAndWait(GetKey(extension->id()));
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());

  // Show a different panel, which should cause the extension's panel to close.
  // This action should trigger the onClosed event in the extension.
  {
    TestSidePanelEntryWaiter waiter(extension_entry);
    side_panel_ui->Show(SidePanelEntry::Id::kReadingList);
    waiter.WaitForEntryHidden();
  }

  ASSERT_FALSE(side_panel_ui->IsSidePanelEntryShowing(GetKey(extension->id())));
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

// Tests that onClosed fires when the panel is closed directly.
IN_PROC_BROWSER_TEST_F(ExtensionOnClosedEventSidePanelBrowserTest,
                       OnClosedEvent_PanelClosed) {
  extensions::ResultCatcher result_catcher;

  // Create and load the test extension.
  const Extension* extension = CreateOnClosedTestExtension();
  ASSERT_TRUE(extension);

  // Show the extension's panel and verify it is active.
  SidePanelEntry* extension_entry =
      GetCurrentTabRegistry()->GetEntryForKey(GetKey(extension->id()));
  ASSERT_TRUE(extension_entry);
  ShowContextualEntryAndWait(GetKey(extension->id()));
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());

  // Close the panel. This action should trigger the onClosed event in the
  // extension.
  {
    TestSidePanelEntryWaiter waiter(extension_entry);
    side_panel_ui->Close();
    waiter.WaitForEntryHidden();
  }

  ASSERT_FALSE(side_panel_ui->IsSidePanelShowing());
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

// Tests that onClosed fires when the hosting browser window is closed.
IN_PROC_BROWSER_TEST_F(ExtensionOnClosedEventSidePanelBrowserTest,
                       OnClosedEvent_WindowClosed) {
  // The initial `browser()` will remain open to keep the process alive.
  // We create a new browser window to perform the test actions and then close.
  // Creating a new browser makes it the active one by default.
  BrowserWindowInterface* browser_to_close =
      CreateBrowser(browser()->GetProfile());

  extensions::ResultCatcher result_catcher;

  // Load the test extension. Its background script will run against the
  // newly created active window (`browser_to_close`).
  const Extension* extension = CreateOnClosedTestExtension();
  ASSERT_TRUE(extension);

  // Get the side panel registry and entry for `browser_to_close`.
  content::WebContents* active_contents =
      browser_to_close->GetTabStripModel()->GetActiveWebContents();
  SidePanelRegistry* registry =
      SidePanelRegistry::GetDeprecated(active_contents);
  SidePanelEntry* extension_entry =
      registry->GetEntryForKey(GetKey(extension->id()));
  ASSERT_TRUE(extension_entry);

  // Show the panel in `browser_to_close` and wait for it to be visible.
  {
    SidePanelUI* const browser_to_close_ui =
        SidePanelUI::From(browser_to_close);
    TestSidePanelEntryWaiter waiter(extension_entry);

    // Prepare to wait for Extensionhost so that onOpened can be dispatched.
    extensions::ExtensionHostTestHelper host_helper(profile(), extension->id());

    browser_to_close_ui->Show(GetKey(extension->id()));
    waiter.WaitForEntryShown();

    // Ensures onOpened is dispatched before closing the window.
    host_helper.WaitForHostCompletedFirstLoad();

    EXPECT_TRUE(browser_to_close_ui->IsSidePanelShowing());
  }

  // Close the test browser window. This should trigger the onClosed event in
  // the extension.
  CloseBrowserSynchronously(browser_to_close);
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

// Tests that the sidePanel.onClosed event fires with the correct payload when
// its hosting tab is dragged into a new window, and the panel is then closed
// within that new window.
IN_PROC_BROWSER_TEST_F(ExtensionOnClosedEventSidePanelBrowserTest,
                       OnClosedEvent_TabDraggedToNewWindow) {
  extensions::ResultCatcher result_catcher;
  // Create and load the test extension. This enables the panel on the initial
  // tab.
  const Extension* extension = CreateOnClosedTestExtension();
  ASSERT_TRUE(extension);

  // Show the extension's panel to ensure it is active before proceeding.
  SidePanelEntry* extension_entry =
      GetCurrentTabRegistry()->GetEntryForKey(GetKey(extension->id()));
  ASSERT_TRUE(extension_entry);
  ShowContextualEntryAndWait(GetKey(extension->id()));

  // Add a second tab to ensure the original window doesn't close when we move
  // the first tab.
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_LINK));
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());

  // Ensure the tab with the panel is the active one before moving it.
  browser()->GetTabStripModel()->ActivateTabAt(0);

  // Move the first tab (at index 0) to a new window. This action correctly
  // simulates the user dragging the tab out.
  ui_test_utils::BrowserCreatedObserver observer;
  chrome::MoveTabsToNewWindow(browser(), {0});

  // Get the new browser window.
  BrowserWindowInterface* new_browser = observer.Wait();
  ASSERT_TRUE(new_browser);
  EXPECT_NE(BrowserWindow::FromBrowser(browser()),
            BrowserWindow::FromBrowser(new_browser));

  // Get the session IDs for the new window and its active tab.
  const int new_window_id = new_browser->GetSessionID().id();
  content::WebContents* new_tab =
      new_browser->GetTabStripModel()->GetActiveWebContents();
  const int new_tab_id = ExtensionTabUtil::GetTabId(new_tab);

  // Send the new window and tab IDs to the extension's background script. This
  // updates the script's expectations for the onClosed event payload.
  EXPECT_TRUE(ExecuteScriptInBackgroundPage(
                  extension->id(),
                  base::StringPrintf(
                      "chrome.test.sendScriptResult(updateExpectedContext({"
                      "windowId: %d, tabId: %d}))",
                      new_window_id, new_tab_id))
                  .GetBool());

  SidePanelUI::From(new_browser)->Close();
  // Verify the extension's test succeeded, confirming onClosed was fired with
  // the correct details from the new window.
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}
// TODO(crbug.com/40243760): Add a test here which requires a browser in
// ExtensionViewHost for both global and contextual extension entries. One
// example of this is having a link in the page that the user can open in a new
// tab.

// A SelectFileDialog that immediately reports `folder` as the chosen folder,
// letting a test drive the <input webkitdirectory> upload flow without real
// user interaction with the file picker.
class FolderUploadSelectFileDialog : public ui::SelectFileDialog {
 public:
  FolderUploadSelectFileDialog(Listener* listener,
                               std::unique_ptr<ui::SelectFilePolicy> policy,
                               const base::FilePath& folder)
      : ui::SelectFileDialog(listener, std::move(policy)), folder_(folder) {}

 private:
  ~FolderUploadSelectFileDialog() override = default;

  // ui::SelectFileDialog:
  void SelectFileImpl(Type type,
                      const std::u16string& title,
                      const base::FilePath& default_path,
                      const FileTypeInfo* file_types,
                      int file_type_index,
                      const base::FilePath::StringType& default_extension,
                      gfx::NativeWindow owning_window,
                      const GURL* caller) override {
    listener_->FileSelected(ui::SelectedFileInfo(folder_), /*index=*/0);
  }

  bool IsRunning(gfx::NativeWindow owning_window) const override {
    return true;
  }

  void ListenerDestroyed() override {}

  bool HasMultipleFileTypeChoicesImpl() override { return false; }

  base::FilePath folder_;
};

class FolderUploadSelectFileDialogFactory : public ui::SelectFileDialogFactory {
 public:
  explicit FolderUploadSelectFileDialogFactory(const base::FilePath& folder)
      : folder_(folder) {}

  ui::SelectFileDialog* Create(
      ui::SelectFileDialog::Listener* listener,
      std::unique_ptr<ui::SelectFilePolicy> policy) override {
    return new FolderUploadSelectFileDialog(listener, std::move(policy),
                                            folder_);
  }

 private:
  base::FilePath folder_;
};

// Regression test for crbug.com/513847620. Using <input webkitdirectory> in an
// extension side panel used to crash the browser: selecting a folder shows the
// "Upload N files to this site?" confirmation as a tab-modal dialog, but the
// side panel's WebContents had no WebContentsModalDialogManager attached, so
// showing the dialog dereferenced a null manager. Drive the real folder-upload
// flow end to end and verify the confirmation dialog is shown without crashing.
IN_PROC_BROWSER_TEST_F(ExtensionSidePanelBrowserTest,
                       WebModalDialogInSidePanelDoesNotCrash) {
  static constexpr char kManifest[] =
      R"({
           "name": "Side Panel Extension",
           "version": "1.0",
           "manifest_version": 3,
           "permissions": ["sidePanel"],
           "side_panel": {"default_path": "panel.html"}
         })";
  static constexpr char kPanelHtml[] =
      R"(<body><input type="file" webkitdirectory></body>)";

  TestExtensionDir test_dir;
  test_dir.WriteManifest(kManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("panel.html"), kPanelHtml);
  scoped_refptr<const Extension> extension =
      LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Open the extension's side panel and wait for its view to be shown.
  SidePanelEntry::Key extension_key = GetKey(extension->id());
  ShowEntryAndWait(extension_key);

  ExtensionSidePanelCoordinator* coordinator =
      GetCoordinator(extension->id(), /*web_contents=*/nullptr);
  ASSERT_TRUE(coordinator);
  content::WebContents* side_panel_contents =
      coordinator->GetHostWebContentsForTesting();
  ASSERT_TRUE(side_panel_contents);
  ASSERT_TRUE(content::WaitForLoadStop(side_panel_contents));

  // The side panel's WebContents must have a WebContentsModalDialogManager so
  // it can host the folder-upload confirmation dialog. Its absence is what
  // caused the crash.
  web_modal::WebContentsModalDialogManager* manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(
          side_panel_contents);
  ASSERT_TRUE(manager);

  // Observe the manager to detect when a dialog is shown. The observer quits
  // a RunLoop the instant ShowDialogWithManager fires OnWillShow, which is
  // synchronous and immune to timing issues with dialog widget lifecycle.
  base::RunLoop dialog_run_loop(base::RunLoop::Type::kNestableTasksAllowed);
  class DialogShownObserver
      : public web_modal::WebContentsModalDialogManager::Observer {
   public:
    explicit DialogShownObserver(base::OnceClosure quit)
        : quit_(std::move(quit)) {}
    void OnWillShow() override {
      if (quit_) {
        std::move(quit_).Run();
      }
    }

   private:
    base::OnceClosure quit_;
  } dialog_observer(dialog_run_loop.QuitClosure());
  manager->AddObserver(&dialog_observer);

  // Create a folder with a file in it for the fake picker to "select". Declare
  // the blocking-allowed scope before `upload_dir` so it outlives it: the
  // ScopedTempDir destructor deletes the folder (blocking I/O) at end of test,
  // which must also run while blocking is permitted.
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir upload_dir;
  ASSERT_TRUE(upload_dir.CreateUniqueTempDir());
  ASSERT_TRUE(
      base::WriteFile(upload_dir.GetPath().AppendASCII("file.txt"), "data"));
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FolderUploadSelectFileDialogFactory>(
          upload_dir.GetPath()));

  // Click the folder-upload input. This drives the exact flow that crashed:
  // FileSelectHelper opens the folder picker (satisfied by the fake dialog
  // above), enumerates the folder, then shows the "Upload N files to this
  // site?" confirmation as a tab-modal dialog on the side panel's WebContents.
  ASSERT_TRUE(
      content::ExecJs(side_panel_contents,
                      "document.querySelector('input[type=file]').click();"));

  // Wait for the confirmation dialog to be shown without crashing.
  dialog_run_loop.Run();

  // Clean up: close any active dialog to avoid leak reports.
  if (manager->IsDialogActive()) {
    manager->CloseAllDialogs();
  }
  base::RunLoop().RunUntilIdle();
  manager->RemoveObserver(&dialog_observer);
}

class AgentExtensionSidePanelBrowserTest
    : public ExtensionSidePanelBrowserTest {
 public:
  AgentExtensionSidePanelBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, extensions_features::kApiAgent}, {});
  }

 protected:
  const Extension* LoadSidePanelExtension(TestExtensionDir& dir,
                                          const std::string& name,
                                          bool is_agent,
                                          bool allow_in_incognito = false) {
    const std::string agent_field = is_agent ? R"("agent": {},)" : "";
    const std::string incognito_field =
        allow_in_incognito ? R"("incognito": "split",)" : "";
    dir.WriteManifest(base::StringPrintf(
        R"({
          "name": "%s",
          "version": "1.0",
          "manifest_version": 3,
          %s
          %s
          "permissions": ["sidePanel"],
          "side_panel": {"default_path": "panel.html"}
        })",
        name.c_str(), agent_field.c_str(), incognito_field.c_str()));
    dir.WriteFile(FILE_PATH_LITERAL("panel.html"),
                  "<html><body></body></html>");
    return LoadExtension(dir.UnpackedPath(),
                         {.allow_in_incognito = allow_in_incognito});
  }

  std::string RunGetLayoutSide(const Extension& extension,
                               content::BrowserContext* context = nullptr) {
    auto function = base::MakeRefCounted<SidePanelGetLayoutFunction>();
    function->set_extension(&extension);
    std::optional<base::Value> result =
        api_test_utils::RunFunctionAndReturnSingleResult(
            function.get(), "[]", context ? context : profile());
    EXPECT_TRUE(result.has_value());
    if (!result || !result->is_dict()) {
      return {};
    }
    std::optional<std::string_view> side = result->GetDict().FindStr("side");
    return side ? std::string(*side) : std::string();
  }

  views::View* GetResizeArea(BrowserView* browser_view) {
    return views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
        kSidePanelResizeAreaElementId, browser_view->GetElementContext());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(AgentExtensionSidePanelBrowserTest,
                       AlignedLeftByDefaultAndIndependentOfGlobalPref) {
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanel* side_panel = browser_view->side_panel();
  side_panel->DisableAnimationsForTesting();

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetBoolean(prefs::kSidePanelHorizontalAlignment, true);

  TestExtensionDir agent_dir;
  const Extension* agent_ext =
      LoadSidePanelExtension(agent_dir, "Agent Ext", /*is_agent=*/true);
  ASSERT_TRUE(agent_ext);

  const SidePanelEntry::Key agent_key = GetKey(agent_ext->id());
  ShowEntryAndWait(agent_key);
  browser_view->GetWidget()->LayoutRootViewIfNecessary();

  EXPECT_EQ(GetSidePanelUI()->GetCurrentEntryKey(), agent_key);
  EXPECT_EQ(side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kLeft);
  EXPECT_FALSE(side_panel->IsRightAligned());
  EXPECT_GT(side_panel->width(), 0);
  EXPECT_LE(side_panel->bounds().right(),
            browser_view->contents_container()->bounds().x());

  views::View* resize_area = GetResizeArea(browser_view);
  ASSERT_TRUE(resize_area);
  EXPECT_GT(resize_area->bounds().x(),
            side_panel->GetLocalBounds().width() / 2);

  // Toggling the global side panel alignment pref should not move an open agent
  // extension side panel away from the leading (left) edge.
  prefs->SetBoolean(prefs::kSidePanelHorizontalAlignment, false);
  EXPECT_EQ(side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kLeft);
  prefs->SetBoolean(prefs::kSidePanelHorizontalAlignment, true);
  EXPECT_EQ(side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kLeft);
}

IN_PROC_BROWSER_TEST_F(AgentExtensionSidePanelBrowserTest,
                       SwitchBetweenNormalAndAgentExtensionFlipsAlignment) {
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanel* side_panel = browser_view->side_panel();
  side_panel->DisableAnimationsForTesting();

  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kSidePanelHorizontalAlignment, true);

  TestExtensionDir normal_dir;
  const Extension* normal_ext =
      LoadSidePanelExtension(normal_dir, "Normal Ext", /*is_agent=*/false);
  ASSERT_TRUE(normal_ext);

  TestExtensionDir agent_dir;
  const Extension* agent_ext =
      LoadSidePanelExtension(agent_dir, "Agent Ext", /*is_agent=*/true);
  ASSERT_TRUE(agent_ext);

  // Opening a normal extension respects the global right-alignment pref.
  ShowEntryAndWait(GetKey(normal_ext->id()));
  browser_view->GetWidget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kRight);
  EXPECT_GE(side_panel->bounds().x(),
            browser_view->contents_container()->bounds().right());
  views::View* resize_area = GetResizeArea(browser_view);
  ASSERT_TRUE(resize_area);
  EXPECT_EQ(resize_area->bounds().x(), 0);

  // Switching directly to an agent extension flips alignment and resize handle
  // to the left side.
  ShowEntryAndWait(GetKey(agent_ext->id()));
  browser_view->GetWidget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kLeft);
  EXPECT_LE(side_panel->bounds().right(),
            browser_view->contents_container()->bounds().x());
  EXPECT_GT(resize_area->bounds().x(),
            side_panel->GetLocalBounds().width() / 2);

  // Switching back to the normal extension restores right alignment and handle.
  ShowEntryAndWait(GetKey(normal_ext->id()));
  browser_view->GetWidget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kRight);
  EXPECT_GE(side_panel->bounds().x(),
            browser_view->contents_container()->bounds().right());
  EXPECT_EQ(resize_area->bounds().x(), 0);
}

IN_PROC_BROWSER_TEST_F(AgentExtensionSidePanelBrowserTest,
                       AlignedLeftAlongsideVerticalTabs) {
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanel* side_panel = browser_view->side_panel();
  side_panel->DisableAnimationsForTesting();

  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kSidePanelHorizontalAlignment, true);

  auto* vertical_tabs_controller =
      tabs::VerticalTabStripStateController::From(browser());
  ASSERT_TRUE(vertical_tabs_controller);
  vertical_tabs_controller->SetVerticalTabsEnabled(true);
  browser_view->GetWidget()->LayoutRootViewIfNecessary();

  TestExtensionDir agent_dir;
  const Extension* agent_ext =
      LoadSidePanelExtension(agent_dir, "Agent Ext", /*is_agent=*/true);
  ASSERT_TRUE(agent_ext);

  ShowEntryAndWait(GetKey(agent_ext->id()));
  browser_view->GetWidget()->LayoutRootViewIfNecessary();

  VerticalTabStripRegionView* vertical_tab_strip =
      browser_view->vertical_tab_strip_region_view_for_testing();
  ASSERT_TRUE(vertical_tab_strip);
  EXPECT_TRUE(vertical_tab_strip->GetVisible());
  EXPECT_GT(vertical_tab_strip->width(), 0);

  EXPECT_EQ(side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kLeft);
  EXPECT_GT(side_panel->width(), 0);
  // Layout order from left to right: VerticalTabStrip -> SidePanel -> Contents.
  EXPECT_LE(vertical_tab_strip->bounds().right(), side_panel->bounds().x());
  EXPECT_LE(side_panel->bounds().right(),
            browser_view->contents_container()->bounds().x());
}

IN_PROC_BROWSER_TEST_F(AgentExtensionSidePanelBrowserTest,
                       GetLayoutReturnsLeftForAgentExtension) {
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetBoolean(prefs::kSidePanelHorizontalAlignment, true);

  TestExtensionDir normal_dir;
  const Extension* normal_ext =
      LoadSidePanelExtension(normal_dir, "Normal Ext", /*is_agent=*/false);
  ASSERT_TRUE(normal_ext);

  TestExtensionDir agent_dir;
  const Extension* agent_ext =
      LoadSidePanelExtension(agent_dir, "Agent Ext", /*is_agent=*/true);
  ASSERT_TRUE(agent_ext);

  EXPECT_EQ(RunGetLayoutSide(*agent_ext), "left");
  EXPECT_EQ(RunGetLayoutSide(*normal_ext), "right");

  prefs->SetBoolean(prefs::kSidePanelHorizontalAlignment, false);
  EXPECT_EQ(RunGetLayoutSide(*agent_ext), "left");
  EXPECT_EQ(RunGetLayoutSide(*normal_ext), "left");
}

IN_PROC_BROWSER_TEST_F(AgentExtensionSidePanelBrowserTest, AlignedRightInRtl) {
  base::test::ScopedRestoreICUDefaultLocale scoped_locale("he");
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanel* side_panel = browser_view->side_panel();
  side_panel->DisableAnimationsForTesting();

  // In RTL, false (left) is the trailing side and true (right) is the leading
  // side. Agent extensions should align to the leading (right) edge.
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kSidePanelHorizontalAlignment, false);

  TestExtensionDir agent_dir;
  const Extension* agent_ext =
      LoadSidePanelExtension(agent_dir, "Agent Ext RTL", /*is_agent=*/true);
  ASSERT_TRUE(agent_ext);

  ShowEntryAndWait(GetKey(agent_ext->id()));
  EXPECT_EQ(side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kRight);
  EXPECT_EQ(RunGetLayoutSide(*agent_ext), "right");
}

IN_PROC_BROWSER_TEST_F(AgentExtensionSidePanelBrowserTest,
                       IncognitoFallsBackToGlobalPrefAndGetLayoutMatches) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kSidePanelHorizontalAlignment, true);

  TestExtensionDir agent_dir;
  const Extension* agent_ext = LoadSidePanelExtension(
      agent_dir, "Incognito Agent Ext", /*is_agent=*/true,
      /*allow_in_incognito=*/true);
  ASSERT_TRUE(agent_ext);

  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  auto* incognito_view =
      BrowserView::GetBrowserViewForBrowser(incognito_browser);
  SidePanel* incognito_side_panel = incognito_view->side_panel();
  incognito_side_panel->DisableAnimationsForTesting();

  const SidePanelEntry::Key agent_key = GetKey(agent_ext->id());
  SidePanelRegistry* incognito_registry =
      SidePanelRegistry::From(incognito_browser);
  ASSERT_TRUE(incognito_registry);
  TestSidePanelEntryWaiter waiter(
      incognito_registry->GetEntryForKey(agent_key));
  SidePanelUI* incognito_side_panel_ui = SidePanelUI::From(incognito_browser);
  incognito_side_panel_ui->Show(agent_key);
  waiter.WaitForEntryShown();
  ASSERT_TRUE(incognito_side_panel_ui->IsSidePanelEntryShowing(agent_key));

  // Agents are only enabled for regular profiles, so an Incognito window
  // respects the global alignment preference, and `chrome.sidePanel.getLayout`
  // matches for the Incognito context while still returning "left" for the
  // regular profile.
  EXPECT_EQ(incognito_side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kRight);
  EXPECT_EQ(RunGetLayoutSide(*agent_ext, incognito_browser->GetProfile()),
            "right");
  EXPECT_EQ(RunGetLayoutSide(*agent_ext, profile()), "left");
}

IN_PROC_BROWSER_TEST_F(AgentExtensionSidePanelBrowserTest,
                       SidePanelAlignmentPrefControlsAgentSidePanelAlignment) {
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanel* side_panel = browser_view->side_panel();
  side_panel->DisableAnimationsForTesting();

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetBoolean(prefs::kSidePanelHorizontalAlignment, false);

  TestExtensionDir normal_dir;
  const Extension* normal_ext =
      LoadSidePanelExtension(normal_dir, "Normal Ext", /*is_agent=*/false);
  ASSERT_TRUE(normal_ext);

  TestExtensionDir agent_dir;
  const Extension* agent_ext =
      LoadSidePanelExtension(agent_dir, "Agent Ext", /*is_agent=*/true);
  ASSERT_TRUE(agent_ext);

  ShowEntryAndWait(GetKey(agent_ext->id()));
  browser_view->GetWidget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kLeft);
  EXPECT_EQ(RunGetLayoutSide(*agent_ext), "left");

  // Setting kAgentsSidePanelRightAligned to true moves the open agent side
  // panel live to the right edge and updates chrome.sidePanel.getLayout().
  prefs->SetBoolean(agents::prefs::kAgentsSidePanelRightAligned, true);
  browser_view->GetWidget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kRight);
  EXPECT_GE(side_panel->bounds().x(),
            browser_view->contents_container()->bounds().right());
  EXPECT_EQ(RunGetLayoutSide(*agent_ext), "right");

  // Switching back to false moves it back to the left edge.
  prefs->SetBoolean(agents::prefs::kAgentsSidePanelRightAligned, false);
  browser_view->GetWidget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kLeft);
  EXPECT_LE(side_panel->bounds().right(),
            browser_view->contents_container()->bounds().x());
  EXPECT_EQ(RunGetLayoutSide(*agent_ext), "left");

  // Non-agent extensions stay controlled by the global side panel pref even
  // when the agent side panel pref targets the right edge.
  prefs->SetBoolean(agents::prefs::kAgentsSidePanelRightAligned, true);
  ShowEntryAndWait(GetKey(normal_ext->id()));
  browser_view->GetWidget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kLeft);
}

class AgentExtensionSidePanelViewsToolbarBrowserTest
    : public AgentExtensionSidePanelBrowserTest {
 public:
  AgentExtensionSidePanelViewsToolbarBrowserTest() {
    views_toolbar_feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{features::kWebUIExtensionsContainer,
                               features::kWebUILocationBar});
  }

 protected:
  ExtensionsToolbarDesktop* GetExtensionsToolbarDesktop() const {
    ExtensionsToolbarDesktop* container =
        BrowserView::GetBrowserViewForBrowser(browser())
            ->toolbar()
            ->extensions_container_for_testing();
    CHECK(container);
    return container;
  }

  ToolbarButton* GetCloseSidePanelButton() {
    ToolbarButton* button =
        GetExtensionsToolbarDesktop()->GetCloseSidePanelButtonForTesting();
    CHECK(button);
    return button;
  }

  void WaitForSidePanelToolbarCloseButtonVisibility(bool visible) {
    auto* container = GetExtensionsToolbarDesktop();
    auto* button = GetCloseSidePanelButton();
    if (!visible && !container->GetVisible()) {
      return;
    }
    if (button->GetVisible() == visible) {
      return;
    }
    base::RunLoop run_loop;
    auto button_subscription =
        button->AddVisibleChangedCallback(run_loop.QuitClosure());
    auto container_subscription =
        container->AddVisibleChangedCallback(run_loop.QuitClosure());
    run_loop.Run();
    const bool is_visible = button->GetVisible() && container->GetVisible();
    EXPECT_EQ(visible, is_visible);
  }

  const gfx::VectorIcon* GetCloseSidePanelButtonIcon() {
    const std::optional<ui::ImageModel> image_model =
        GetCloseSidePanelButton()->GetImageModel(views::Button::STATE_NORMAL);
    CHECK(image_model.has_value());
    return image_model->GetVectorIcon().vector_icon();
  }

  agents::AgentToolbarButton* GetAgentToolbarButton(
      const ExtensionId& extension_id) {
    agents::AgentToolbarButtonsContainer* container =
        BrowserView::GetBrowserViewForBrowser(browser())
            ->toolbar()
            ->agent_buttons_container_for_testing();
    CHECK(container);
    for (views::View* child : container->children()) {
      auto* button = views::AsViewClass<agents::AgentToolbarButton>(child);
      if (button && button->extension_id() == extension_id) {
        return button;
      }
    }
    return nullptr;
  }

 private:
  base::test::ScopedFeatureList views_toolbar_feature_list_;
};

IN_PROC_BROWSER_TEST_F(AgentExtensionSidePanelViewsToolbarBrowserTest,
                       SidePanelStateReflectedOnAgentToolbarButton) {
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  browser_view->side_panel()->DisableAnimationsForTesting();

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetBoolean(prefs::kSidePanelHorizontalAlignment, true);

  TestExtensionDir normal_dir;
  const Extension* normal_ext =
      LoadSidePanelExtension(normal_dir, "Normal Ext", /*is_agent=*/false);
  ASSERT_TRUE(normal_ext);

  TestExtensionDir agent_dir_a;
  const Extension* agent_ext_a =
      LoadSidePanelExtension(agent_dir_a, "Agent A", /*is_agent=*/true);
  ASSERT_TRUE(agent_ext_a);

  TestExtensionDir agent_dir_b;
  const Extension* agent_ext_b =
      LoadSidePanelExtension(agent_dir_b, "Agent B", /*is_agent=*/true);
  ASSERT_TRUE(agent_ext_b);

  agents::AgentToolbarButton* agent_button_a =
      GetAgentToolbarButton(agent_ext_a->id());
  agents::AgentToolbarButton* agent_button_b =
      GetAgentToolbarButton(agent_ext_b->id());
  ASSERT_TRUE(agent_button_a);
  ASSERT_TRUE(agent_button_b);

  const gfx::VectorIcon* expected_right_icon =
      features::IsRoundedIconsEnabled() ? &kRightPanelCloseFlippableIcon
                                        : &kRightPanelCloseOldIcon;

  // Standard extension side panels use the right-side close button.
  ShowEntryAndWait(GetKey(normal_ext->id()));
  WaitForSidePanelToolbarCloseButtonVisibility(true);
  EXPECT_EQ(GetCloseSidePanelButtonIcon(), expected_right_icon);
  EXPECT_FALSE(agent_button_a->is_side_panel_active());
  EXPECT_FALSE(agent_button_b->is_side_panel_active());

  // Switching directly to an agent extension hides the right-side close button
  // and highlights the agent's own toolbar button.
  ShowEntryAndWait(GetKey(agent_ext_a->id()));
  WaitForSidePanelToolbarCloseButtonVisibility(false);
  EXPECT_TRUE(agent_button_a->is_side_panel_active());
  EXPECT_FALSE(agent_button_b->is_side_panel_active());

  // Switching directly to a second agent moves the active highlight cleanly.
  ShowEntryAndWait(GetKey(agent_ext_b->id()));
  WaitForSidePanelToolbarCloseButtonVisibility(false);
  EXPECT_FALSE(agent_button_a->is_side_panel_active());
  EXPECT_TRUE(agent_button_b->is_side_panel_active());

  // Clicking the active agent toolbar button closes its side panel and clears
  // its active state.
  views::test::ButtonTestApi(agent_button_b)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(), 0, 0));
  WaitForSidePanelClose();
  EXPECT_FALSE(SidePanelUI::From(browser())->IsSidePanelShowing());
  EXPECT_FALSE(agent_button_b->is_side_panel_active());
  WaitForSidePanelToolbarCloseButtonVisibility(false);

  // Switching directly from an agent extension back to a standard extension
  // clears the agent button highlight and shows the right-side close button.
  ShowEntryAndWait(GetKey(agent_ext_a->id()));
  EXPECT_TRUE(agent_button_a->is_side_panel_active());
  WaitForSidePanelToolbarCloseButtonVisibility(false);

  ShowEntryAndWait(GetKey(normal_ext->id()));
  EXPECT_FALSE(agent_button_a->is_side_panel_active());
  WaitForSidePanelToolbarCloseButtonVisibility(true);
  EXPECT_EQ(GetCloseSidePanelButtonIcon(), expected_right_icon);

  // Unloading an agent extension while its side panel is open closes the panel
  // cleanly without showing the right-side close button.
  ShowEntryAndWait(GetKey(agent_ext_a->id()));
  EXPECT_TRUE(agent_button_a->is_side_panel_active());
  WaitForSidePanelToolbarCloseButtonVisibility(false);
  UnloadExtension(agent_ext_a->id());
  WaitForSidePanelClose();
  EXPECT_FALSE(SidePanelUI::From(browser())->IsSidePanelShowing());
  WaitForSidePanelToolbarCloseButtonVisibility(false);
}

IN_PROC_BROWSER_TEST_F(AgentExtensionSidePanelViewsToolbarBrowserTest,
                       UnpinnedAgentSidePanelPopsOutAgentButton) {
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  browser_view->side_panel()->DisableAnimationsForTesting();

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetBoolean(prefs::kSidePanelHorizontalAlignment, true);

  TestExtensionDir agent_dir;
  const Extension* agent_ext =
      LoadSidePanelExtension(agent_dir, "Unpinned Agent", /*is_agent=*/true);
  ASSERT_TRUE(agent_ext);

  agents::AgentToolbarButtonsContainer* container =
      browser_view->toolbar()->agent_buttons_container_for_testing();
  ASSERT_TRUE(container);
  agents::AgentToolbarButton* agent_button =
      GetAgentToolbarButton(agent_ext->id());
  ASSERT_TRUE(agent_button);
  EXPECT_TRUE(agent_button->GetVisible());

  // Unpinning the agent hides its button and the now-empty container.
  agents::prefs::SetAgentPinned(prefs, agent_ext->id(), false);
  EXPECT_FALSE(agent_button->GetVisible());
  EXPECT_FALSE(container->GetVisible());

  // Opening the unpinned agent's side panel pops out and highlights its button
  // instead of showing the extensions container close button.
  ShowEntryAndWait(GetKey(agent_ext->id()));
  WaitForSidePanelToolbarCloseButtonVisibility(false);
  EXPECT_TRUE(container->GetVisible());
  EXPECT_TRUE(agent_button->GetVisible());
  EXPECT_TRUE(agent_button->is_side_panel_active());

  // Clicking the popped-out button closes the side panel and hides it again.
  views::test::ButtonTestApi(agent_button)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(), 0, 0));
  WaitForSidePanelClose();
  EXPECT_FALSE(SidePanelUI::From(browser())->IsSidePanelShowing());
  EXPECT_FALSE(agent_button->is_side_panel_active());
  EXPECT_FALSE(agent_button->GetVisible());
  EXPECT_FALSE(container->GetVisible());
  WaitForSidePanelToolbarCloseButtonVisibility(false);
}

IN_PROC_BROWSER_TEST_F(
    AgentExtensionSidePanelViewsToolbarBrowserTest,
    ClosingTabWithContextualAgentSidePanelClearsActiveButton) {
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  browser_view->side_panel()->DisableAnimationsForTesting();

  // Open a global built-in side panel so closing the contextual tab falls back
  // directly to a non-extension side panel.
  const SidePanelEntry::Key reading_list_key(SidePanelEntry::Id::kReadingList);
  ShowEntryAndWait(reading_list_key);

  OpenNewForegroundTab();
  ASSERT_TRUE(browser()->GetTabStripModel()->IsTabSelected(1));
  const tabs::TabInterface* second_tab =
      browser()->GetTabStripModel()->GetTabAtIndex(1);
  ASSERT_TRUE(second_tab);
  const int second_tab_id = GetCurrentTabId();

  TestExtensionDir agent_dir;
  agent_dir.WriteManifest(R"({
    "name": "Contextual Agent",
    "version": "1.0",
    "manifest_version": 3,
    "agent": {},
    "permissions": ["sidePanel"]
  })");
  agent_dir.WriteFile(FILE_PATH_LITERAL("panel.html"),
                      "<html><body></body></html>");
  const Extension* agent_ext = LoadExtension(agent_dir.UnpackedPath());
  ASSERT_TRUE(agent_ext);

  agents::AgentToolbarButton* agent_button =
      GetAgentToolbarButton(agent_ext->id());
  ASSERT_TRUE(agent_button);

  SidePanelRegistry* second_tab_registry =
      SidePanelRegistry::GetDeprecated(second_tab->GetContents());
  ASSERT_TRUE(second_tab_registry);
  {
    ExtensionSidePanelRegistryWaiter registry_waiter(second_tab_registry,
                                                     agent_ext->id());
    RunSetOptions(*agent_ext, second_tab_id, "panel.html", /*enabled=*/true);
    registry_waiter.WaitForRegistration();
  }

  const SidePanelEntry::Key agent_key = GetKey(agent_ext->id());
  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  {
    TestSidePanelEntryWaiter waiter(
        second_tab_registry->GetEntryForKey(agent_key));
    side_panel_ui->Show(agent_key);
    waiter.WaitForEntryShown();
  }
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(agent_key));
  EXPECT_TRUE(agent_button->is_side_panel_active());
  WaitForSidePanelToolbarCloseButtonVisibility(false);

  // Switching to Tab 0 falls back to the global built-in side panel and clears
  // the agent toolbar button; switching back to Tab 1 restores it.
  SidePanelRegistry* global_registry = SidePanelRegistry::From(browser());
  ASSERT_TRUE(global_registry);
  {
    TestSidePanelEntryWaiter waiter(
        global_registry->GetEntryForKey(reading_list_key));
    browser()->GetTabStripModel()->ActivateTabAt(0);
    waiter.WaitForEntryShown();
  }
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(reading_list_key));
  EXPECT_FALSE(agent_button->is_side_panel_active());
  WaitForSidePanelToolbarCloseButtonVisibility(false);

  {
    TestSidePanelEntryWaiter waiter(
        second_tab_registry->GetEntryForKey(agent_key));
    browser()->GetTabStripModel()->ActivateTabAt(1);
    waiter.WaitForEntryShown();
  }
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(agent_key));
  EXPECT_TRUE(agent_button->is_side_panel_active());

  // Closing the tab while its contextual agent side panel is open closes the
  // side panel and clears the agent toolbar button's active state.
  browser()->GetTabStripModel()->CloseWebContentsAt(
      1, TabCloseTypes::CLOSE_USER_GESTURE);
  WaitForSidePanelClose();
  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
  EXPECT_FALSE(agent_button->is_side_panel_active());
  WaitForSidePanelToolbarCloseButtonVisibility(false);
}

class AgentExtensionSidePanelFeatureDisabledBrowserTest
    : public ExtensionSidePanelBrowserTest {
 public:
  AgentExtensionSidePanelFeatureDisabledBrowserTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{extensions_features::kApiAgent},
        /*disabled_features=*/{features::kAgents});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(AgentExtensionSidePanelFeatureDisabledBrowserTest,
                       FallsBackToGlobalPrefWhenAgentsFeatureDisabled) {
  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  SidePanel* side_panel = browser_view->side_panel();
  side_panel->DisableAnimationsForTesting();

  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kSidePanelHorizontalAlignment, true);

  TestExtensionDir agent_dir;
  agent_dir.WriteManifest(R"({
    "name": "Agent Ext Flag Off",
    "version": "1.0",
    "manifest_version": 3,
    "agent": {},
    "permissions": ["sidePanel"],
    "side_panel": {"default_path": "panel.html"}
  })");
  agent_dir.WriteFile(FILE_PATH_LITERAL("panel.html"),
                      "<html><body></body></html>");
  const Extension* agent_ext = LoadExtension(agent_dir.UnpackedPath());
  ASSERT_TRUE(agent_ext);

  ShowEntryAndWait(GetKey(agent_ext->id()));
  EXPECT_EQ(side_panel->horizontal_alignment(),
            SidePanel::HorizontalAlignment::kRight);

  auto function = base::MakeRefCounted<SidePanelGetLayoutFunction>();
  function->set_extension(agent_ext);
  std::optional<base::Value> result =
      api_test_utils::RunFunctionAndReturnSingleResult(function.get(), "[]",
                                                       profile());
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result->is_dict());
  EXPECT_EQ(result->GetDict().FindStr("side"), "right");
}

}  // namespace
}  // namespace extensions

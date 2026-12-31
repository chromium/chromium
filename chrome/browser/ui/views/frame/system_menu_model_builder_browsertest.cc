// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/test/scoped_feature_list.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/agents/agent_tab_strip_button.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/immersive_mode_controller_stub.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/menu_model.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"

#if BUILDFLAG(IS_MAC)
#include "ui/base/test/scoped_fake_nswindow_fullscreen.h"
#endif

namespace {
// Returns true if there exists a visible command with specified id and
// (optionally) label in the given menu. False otherwise.
bool ContainsCommand(const ui::MenuModel* menu,
                     int command_id,
                     std::optional<int> label_id) {
  CHECK(menu);
  for (size_t index = 0; index < menu->GetItemCount(); index++) {
    if (menu->GetCommandIdAt(index) == command_id && menu->IsVisibleAt(index) &&
        (!label_id.has_value() ||
         menu->GetLabelAt(index) ==
             l10n_util::GetStringUTF16(label_id.value()))) {
      return true;
    }
  }
  return false;
}

bool HasVisibleAgentButton(
    const agents::AgentToolbarButtonsContainer* container,
    std::string_view extension_id) {
  for (const views::View* child : container->children()) {
    if (!child->GetVisible()) {
      continue;
    }
    if (const auto* button =
            views::AsViewClass<agents::AgentToolbarButton>(child);
        button && button->extension_id() == extension_id) {
      return true;
    }
    if (const auto* button =
            views::AsViewClass<agents::AgentTabStripButton>(child);
        button && button->extension_id() == extension_id) {
      return true;
    }
  }
  return false;
}
}  // namespace

class SystemMenuModelBuilderGlicTest : public InProcessBrowserTest {
 private:
  glic::GlicTestEnvironment glic_test_env_;
};

// Check if the toggle tab search pinning option exists and has the right label
// based on relevant prefs.
IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderGlicTest, ToggleTabSearchPinning) {
  PrefService* profile_prefs = browser()->GetProfile()->GetPrefs();
  ui::MenuModel* menu = BrowserView::GetBrowserViewForBrowser(browser())
                            ->browser_widget()
                            ->GetSystemMenuModel();

  profile_prefs->SetBoolean(prefs::kTabSearchPinnedToTabstrip, false);
  EXPECT_TRUE(ContainsCommand(menu, IDC_TAB_SEARCH_TOGGLE_PIN,
                              IDS_TAB_STRIP_PIN_TAB_SEARCH));

  profile_prefs->SetBoolean(prefs::kTabSearchPinnedToTabstrip, true);
  EXPECT_TRUE(ContainsCommand(menu, IDC_TAB_SEARCH_TOGGLE_PIN,
                              IDS_TAB_STRIP_UNPIN_TAB_SEARCH));
}

// Check if the toggle glic pinning option exists and has the right label based
// on relevant prefs.
IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderGlicTest, ToggleGlicPinning) {
  PrefService* profile_prefs = browser()->GetProfile()->GetPrefs();
  ui::MenuModel* menu = BrowserView::GetBrowserViewForBrowser(browser())
                            ->browser_widget()
                            ->GetSystemMenuModel();

  profile_prefs->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_FALSE(ContainsCommand(menu, IDC_GLIC_TOGGLE_PIN, std::nullopt));

  profile_prefs->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  profile_prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, false);
  EXPECT_TRUE(ContainsCommand(menu, IDC_GLIC_TOGGLE_PIN, IDS_GLIC_PIN));

  profile_prefs->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  profile_prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, true);
  EXPECT_TRUE(ContainsCommand(menu, IDC_GLIC_TOGGLE_PIN, IDS_GLIC_UNPIN));
}

// Verify that executing the tab search toggle command actually changes the
// pref.
IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderGlicTest,
                       ExecuteTabSearchToggleCommand) {
  PrefService* profile_prefs = browser()->GetProfile()->GetPrefs();

  profile_prefs->SetBoolean(prefs::kTabSearchPinnedToTabstrip, false);
  chrome::ExecuteCommand(browser(), IDC_TAB_SEARCH_TOGGLE_PIN);
  EXPECT_TRUE(profile_prefs->GetBoolean(prefs::kTabSearchPinnedToTabstrip));
  chrome::ExecuteCommand(browser(), IDC_TAB_SEARCH_TOGGLE_PIN);
  EXPECT_FALSE(profile_prefs->GetBoolean(prefs::kTabSearchPinnedToTabstrip));
}

class SystemMenuModelBuilderTabStripUnificationTest
    : public InProcessBrowserTest {
 public:
  SystemMenuModelBuilderTabStripUnificationTest() {
    scoped_feature_list_.InitAndEnableFeature(tabs::kTabStripUnification);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Check if the toggle tab scroll buttons pinning option exists and has the
// right label based on relevant prefs.
// TODO(crbug.com/549762016): Flaky on Mac builds.
#if BUILDFLAG(IS_MAC)
#define MAYBE_ToggleTabScrollButtonsPinning \
  DISABLED_ToggleTabScrollButtonsPinning
#else
#define MAYBE_ToggleTabScrollButtonsPinning ToggleTabScrollButtonsPinning
#endif
IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderTabStripUnificationTest,
                       MAYBE_ToggleTabScrollButtonsPinning) {
  PrefService* profile_prefs = browser()->GetProfile()->GetPrefs();
  ui::MenuModel* menu = BrowserView::GetBrowserViewForBrowser(browser())
                            ->browser_widget()
                            ->GetSystemMenuModel();

  profile_prefs->SetBoolean(prefs::kTabScrollButtonsPinnedToTabstrip, false);
  EXPECT_TRUE(ContainsCommand(menu, IDC_TAB_SCROLL_BUTTONS_TOGGLE_PIN,
                              IDS_TAB_SCROLL_PIN_BUTTONS_SYSTEM_MENU));

  profile_prefs->SetBoolean(prefs::kTabScrollButtonsPinnedToTabstrip, true);
  EXPECT_TRUE(ContainsCommand(menu, IDC_TAB_SCROLL_BUTTONS_TOGGLE_PIN,
                              IDS_TAB_SCROLL_UNPIN_BUTTONS_SYSTEM_MENU));
}

// Verify that executing the tab scroll buttons toggle command actually changes
// the pref.
IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderTabStripUnificationTest,
                       ExecuteTabScrollButtonsToggleCommand) {
  PrefService* profile_prefs = browser()->GetProfile()->GetPrefs();

  profile_prefs->SetBoolean(prefs::kTabScrollButtonsPinnedToTabstrip, false);
  chrome::ExecuteCommand(browser(), IDC_TAB_SCROLL_BUTTONS_TOGGLE_PIN);
  EXPECT_TRUE(
      profile_prefs->GetBoolean(prefs::kTabScrollButtonsPinnedToTabstrip));
  chrome::ExecuteCommand(browser(), IDC_TAB_SCROLL_BUTTONS_TOGGLE_PIN);
  EXPECT_FALSE(
      profile_prefs->GetBoolean(prefs::kTabScrollButtonsPinnedToTabstrip));
}

class SystemMenuModelBuilderSimplificationTest : public InProcessBrowserTest {
 protected:
  void SetUp() override {
    scoped_feature_list_.InitAndEnableFeature(features::kMenuSimplification);
    InProcessBrowserTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

#if BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderSimplificationTest,
                       WindowsMenuOrder) {
  ui::MenuModel* menu = BrowserView::GetBrowserViewForBrowser(browser())
                            ->browser_widget()
                            ->GetSystemMenuModel();

  EXPECT_EQ(menu->GetCommandIdAt(0), IDC_RESTORE_WINDOW);
  EXPECT_EQ(menu->GetCommandIdAt(1), IDC_MOVE_WINDOW);
  EXPECT_EQ(menu->GetCommandIdAt(2), IDC_SIZE_WINDOW);
  EXPECT_EQ(menu->GetCommandIdAt(3), IDC_MINIMIZE_WINDOW);
  EXPECT_EQ(menu->GetCommandIdAt(4), IDC_MAXIMIZE_WINDOW);

  size_t count = menu->GetItemCount();
  EXPECT_EQ(menu->GetCommandIdAt(count - 1), IDC_CLOSE_WINDOW);
}
#endif

#if BUILDFLAG(IS_LINUX)
// On Linux the system menu is much more dynamic than that of Windows. In order
// to accommodate all the variations that could run in the commit queue this
// test would need to recreate the implementation of
// SystemMenuModelBuilder::BuildSystemMenuForBrowserWindow. Now that wouldn't be
// a very good test so instead this one verifies what is known to be stable
// (the top and botom of the menus).
IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderSimplificationTest,
                       LinuxMenuOrder) {
  ui::MenuModel* menu = BrowserView::GetBrowserViewForBrowser(browser())
                            ->browser_widget()
                            ->GetSystemMenuModel();

  size_t count = menu->GetItemCount();
  ASSERT_GE(count, 11u);  // Expect at least 11 items total

  // Check top items
  EXPECT_EQ(menu->GetCommandIdAt(0), IDC_MINIMIZE_WINDOW);
  EXPECT_EQ(menu->GetCommandIdAt(1), IDC_MAXIMIZE_WINDOW);
  EXPECT_EQ(menu->GetCommandIdAt(2), IDC_RESTORE_WINDOW);
  EXPECT_EQ(menu->GetTypeAt(3), ui::MenuModel::TYPE_SEPARATOR);
  EXPECT_EQ(menu->GetCommandIdAt(4), IDC_NEW_TAB);
  EXPECT_EQ(menu->GetCommandIdAt(5), IDC_RESTORE_TAB);

  // Check bottom items (reverse order)
  EXPECT_EQ(menu->GetCommandIdAt(count - 1), IDC_CLOSE_WINDOW);
  EXPECT_EQ(menu->GetTypeAt(count - 2), ui::MenuModel::TYPE_SEPARATOR);
}
#endif

using SystemMenuModelBuilderVerticalTabsTest = InProcessBrowserTest;

#if BUILDFLAG(IS_MAC)
constexpr int kSwitchToVerticalTabStringId = IDS_SWITCH_TO_VERTICAL_TAB_MAC;
constexpr int kSwitchToHorizontalTabStringId = IDS_SWITCH_TO_HORIZONTAL_TAB_MAC;
#else
constexpr int kSwitchToVerticalTabStringId = IDS_SWITCH_TO_VERTICAL_TAB;
constexpr int kSwitchToHorizontalTabStringId = IDS_SWITCH_TO_HORIZONTAL_TAB;
#endif

IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderVerticalTabsTest,
                       VerticalTabsSystemMenu) {
#if BUILDFLAG(IS_MAC)
  ui::test::ScopedFakeNSWindowFullscreen fake_fullscreen;
#endif
  auto* controller = tabs::VerticalTabStripStateController::From(browser());
  ASSERT_TRUE(controller);

  // Horizontal Tabs
  ASSERT_FALSE(controller->ShouldDisplayVerticalTabs());

  ui::MenuModel* menu = BrowserView::GetBrowserViewForBrowser(browser())
                            ->browser_widget()
                            ->GetSystemMenuModel();

  // In horizontal tabs, we should show:
  // - IDC_TOGGLE_VERTICAL_TABS (to switch to vertical tabs)
  EXPECT_TRUE(ContainsCommand(menu, IDC_TOGGLE_VERTICAL_TABS,
                              kSwitchToVerticalTabStringId));
  EXPECT_FALSE(ContainsCommand(menu, IDC_TOGGLE_VERTICAL_TABS_EXPAND_ON_HOVER,
                               std::nullopt));

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC)
  // Horizontal Tabs + Immersive Mode (only exists on Mac and ChromeOS).
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(ImmersiveModeController::From(browser())->IsEnabled());

  menu = BrowserView::GetBrowserViewForBrowser(browser())
             ->browser_widget()
             ->GetSystemMenuModel();

  EXPECT_TRUE(ContainsCommand(menu, IDC_TOGGLE_VERTICAL_TABS,
                              kSwitchToVerticalTabStringId));
  EXPECT_FALSE(ContainsCommand(menu, IDC_TOGGLE_VERTICAL_TABS_EXPAND_ON_HOVER,
                               std::nullopt));

  // Exit immersive fullscreen so that we can change tab strip orientations.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_FALSE(ImmersiveModeController::From(browser())->IsEnabled());
#endif

  // Vertical Tabs
  controller->SetVerticalTabsEnabled(true);
  ASSERT_TRUE(controller->ShouldDisplayVerticalTabs());

  menu = BrowserView::GetBrowserViewForBrowser(browser())
             ->browser_widget()
             ->GetSystemMenuModel();

  // In vertical tabs, we should show:
  // - IDC_TOGGLE_VERTICAL_TABS (to switch to horizontal tabs)
  // - IDC_TOGGLE_VERTICAL_TABS_COLLAPSE
  // - IDC_TOGGLE_VERTICAL_TABS_EXPAND_ON_HOVER
  EXPECT_TRUE(ContainsCommand(menu, IDC_TOGGLE_VERTICAL_TABS,
                              kSwitchToHorizontalTabStringId));
  EXPECT_TRUE(ContainsCommand(menu, IDC_TOGGLE_VERTICAL_TABS_COLLAPSE,
                              IDS_COLLAPSE_VERTICAL_TABS));
  EXPECT_TRUE(ContainsCommand(menu, IDC_TOGGLE_VERTICAL_TABS_EXPAND_ON_HOVER,
                              std::nullopt));

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC)
  // Vertical Tabs + Immersive Mode.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(ImmersiveModeController::From(browser())->IsEnabled());

  menu = BrowserView::GetBrowserViewForBrowser(browser())
             ->browser_widget()
             ->GetSystemMenuModel();

  EXPECT_TRUE(ContainsCommand(menu, IDC_TOGGLE_VERTICAL_TABS,
                              kSwitchToHorizontalTabStringId));
  EXPECT_TRUE(ContainsCommand(menu, IDC_TOGGLE_VERTICAL_TABS_COLLAPSE,
                              IDS_COLLAPSE_VERTICAL_TABS));
  EXPECT_TRUE(ContainsCommand(menu, IDC_TOGGLE_VERTICAL_TABS_EXPAND_ON_HOVER,
                              std::nullopt));

  // Exit immersive fullscreen at the end of the test.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_FALSE(ImmersiveModeController::From(browser())->IsEnabled());
#endif
}

class SystemMenuModelBuilderAgentsTest : public InProcessBrowserTest {
 protected:
  static constexpr char kAgentIdA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  static constexpr char kAgentIdB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

  SystemMenuModelBuilderAgentsTest() {
    scoped_feature_list_.InitAndEnableFeature(features::kAgents);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    SetEntryPointPosition(agents::prefs::EntryPointPosition::kTabStrip);
  }

  void SetEntryPointPosition(agents::prefs::EntryPointPosition position) {
    browser()->GetProfile()->GetPrefs()->SetInteger(
        agents::prefs::kAgentsEntryPointPosition, static_cast<int>(position));
  }

  agents::AgentService* agent_service() {
    return agents::AgentServiceFactory::GetForProfile(browser()->GetProfile());
  }

  static std::optional<size_t> FindCommandIndex(const ui::MenuModel* menu,
                                                int command_id) {
    CHECK(menu);
    for (size_t i = 0; i < menu->GetItemCount(); ++i) {
      if (menu->GetCommandIdAt(i) == command_id) {
        return i;
      }
    }
    return std::nullopt;
  }

  static agents::Agent MakeAgent(const std::string& id,
                                 const std::u16string& title) {
    agents::Agent agent(id);
    agent.title = title;
    return agent;
  }

 private:
  glic::GlicTestEnvironment glic_test_env_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderAgentsTest, SingleAgentTogglePin) {
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));

  ASSERT_TRUE(agent_service());
  agent_service()->SetAgentsForTesting({MakeAgent(kAgentIdA, u"Agent Alpha")});

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ui::MenuModel* menu = browser_view->browser_widget()->GetSystemMenuModel();
  EXPECT_FALSE(FindCommandIndex(menu, IDC_AGENTS_PIN_SUBMENU).has_value());
  EXPECT_FALSE(ContainsCommand(menu, IDC_GLIC_TOGGLE_PIN, std::nullopt));

  const std::optional<size_t> index =
      FindCommandIndex(menu, IDC_AGENTS_TOGGLE_PIN_FIRST);
  ASSERT_TRUE(index.has_value());
  EXPECT_TRUE(menu->IsVisibleAt(*index));
  EXPECT_TRUE(menu->IsEnabledAt(*index));
  EXPECT_EQ(
      menu->GetLabelAt(*index),
      l10n_util::GetStringFUTF16(IDS_SYSTEM_MENU_UNPIN_AGENT, u"Agent Alpha"));

  auto* tabstrip_agents =
      browser_view->GetTabStripAgentToolbarButtonsContainer();
  ASSERT_TRUE(tabstrip_agents);
  EXPECT_TRUE(HasVisibleAgentButton(tabstrip_agents, kAgentIdA));
  EXPECT_TRUE(tabstrip_agents->GetVisible());

  // Activating unpins the agent and hides it in the tab strip.
  menu->ActivatedAt(*index);
  EXPECT_FALSE(agents::prefs::IsAgentPinned(prefs, kAgentIdA));
  EXPECT_FALSE(HasVisibleAgentButton(tabstrip_agents, kAgentIdA));
  EXPECT_FALSE(tabstrip_agents->GetVisible());
  EXPECT_EQ(
      menu->GetLabelAt(*index),
      l10n_util::GetStringFUTF16(IDS_SYSTEM_MENU_PIN_AGENT, u"Agent Alpha"));

  // Activating again re-pins the agent and restores it in the tab strip.
  menu->ActivatedAt(*index);
  EXPECT_TRUE(agents::prefs::IsAgentPinned(prefs, kAgentIdA));
  EXPECT_TRUE(HasVisibleAgentButton(tabstrip_agents, kAgentIdA));
  EXPECT_TRUE(tabstrip_agents->GetVisible());
  EXPECT_EQ(
      menu->GetLabelAt(*index),
      l10n_util::GetStringFUTF16(IDS_SYSTEM_MENU_UNPIN_AGENT, u"Agent Alpha"));

  // Windows WM_SYSCOMMAND dispatch via ExecuteWindowsCommand() toggles the
  // single agent, while bulk pin/unpin commands are ignored when no submenu
  // is active.
  EXPECT_TRUE(browser_view->ExecuteWindowsCommand(IDC_AGENTS_TOGGLE_PIN_FIRST));
  EXPECT_FALSE(agents::prefs::IsAgentPinned(prefs, kAgentIdA));
  EXPECT_FALSE(browser_view->ExecuteWindowsCommand(IDC_AGENTS_PIN_ALL));
  EXPECT_FALSE(agents::prefs::IsAgentPinned(prefs, kAgentIdA));
  EXPECT_TRUE(browser_view->ExecuteWindowsCommand(IDC_AGENTS_TOGGLE_PIN_FIRST));
  EXPECT_TRUE(agents::prefs::IsAgentPinned(prefs, kAgentIdA));
  EXPECT_FALSE(browser_view->ExecuteWindowsCommand(IDC_AGENTS_UNPIN_ALL));
  EXPECT_TRUE(agents::prefs::IsAgentPinned(prefs, kAgentIdA));
}

IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderAgentsTest,
                       MultipleAgentsSubmenuAndPinUnpinAll) {
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));

  ASSERT_TRUE(agent_service());
  agent_service()->SetAgentsForTesting({MakeAgent(kAgentIdA, u"Agent Alpha"),
                                        MakeAgent(kAgentIdB, u"Agent Beta")});

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ui::MenuModel* menu = browser_view->browser_widget()->GetSystemMenuModel();
  const std::optional<size_t> submenu_index =
      FindCommandIndex(menu, IDC_AGENTS_PIN_SUBMENU);
  ASSERT_TRUE(submenu_index.has_value());
  EXPECT_EQ(menu->GetLabelAt(*submenu_index),
            l10n_util::GetStringUTF16(IDS_SYSTEM_MENU_MANAGE_AGENTS));

  ui::MenuModel* submenu = menu->GetSubmenuModelAt(*submenu_index);
  ASSERT_TRUE(submenu);
  ASSERT_EQ(submenu->GetItemCount(), 5u);
  EXPECT_EQ(submenu->GetCommandIdAt(0), IDC_AGENTS_TOGGLE_PIN_FIRST);
  EXPECT_EQ(submenu->GetCommandIdAt(1), IDC_AGENTS_TOGGLE_PIN_FIRST + 1);
  EXPECT_EQ(submenu->GetTypeAt(2), ui::MenuModel::TYPE_SEPARATOR);
  EXPECT_EQ(submenu->GetCommandIdAt(3), IDC_AGENTS_PIN_ALL);
  EXPECT_EQ(submenu->GetCommandIdAt(4), IDC_AGENTS_UNPIN_ALL);

  EXPECT_FALSE(submenu->GetIconAt(0).IsEmpty());
  EXPECT_FALSE(submenu->GetIconAt(1).IsEmpty());
  EXPECT_FALSE(submenu->IsEnabledAt(3));  // Pin all disabled when all pinned.
  EXPECT_TRUE(submenu->IsEnabledAt(4));   // Unpin all enabled.

  auto* tabstrip_agents =
      browser_view->GetTabStripAgentToolbarButtonsContainer();
  ASSERT_TRUE(tabstrip_agents);
  EXPECT_TRUE(HasVisibleAgentButton(tabstrip_agents, kAgentIdA));
  EXPECT_TRUE(HasVisibleAgentButton(tabstrip_agents, kAgentIdB));

  // Unpinning one agent hides only its button while keeping the Manage agents
  // submenu label stable.
  submenu->ActivatedAt(0);
  EXPECT_FALSE(agents::prefs::IsAgentPinned(prefs, kAgentIdA));
  EXPECT_TRUE(agents::prefs::IsAgentPinned(prefs, kAgentIdB));
  EXPECT_FALSE(HasVisibleAgentButton(tabstrip_agents, kAgentIdA));
  EXPECT_TRUE(HasVisibleAgentButton(tabstrip_agents, kAgentIdB));
  EXPECT_EQ(menu->GetLabelAt(*submenu_index),
            l10n_util::GetStringUTF16(IDS_SYSTEM_MENU_MANAGE_AGENTS));
  EXPECT_EQ(
      submenu->GetLabelAt(0),
      l10n_util::GetStringFUTF16(IDS_SYSTEM_MENU_PIN_AGENT, u"Agent Alpha"));
  EXPECT_TRUE(submenu->IsEnabledAt(3));
  EXPECT_TRUE(submenu->IsEnabledAt(4));

  // Unpin all hides all agents in the tab strip and leaves Gemini's pin pref
  // untouched when Gemini is disabled.
  prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, true);
  submenu->ActivatedAt(4);
  EXPECT_TRUE(prefs->GetBoolean(glic::prefs::kGlicPinnedToTabstrip));
  EXPECT_FALSE(agents::prefs::IsAgentPinned(prefs, kAgentIdA));
  EXPECT_FALSE(agents::prefs::IsAgentPinned(prefs, kAgentIdB));
  EXPECT_FALSE(tabstrip_agents->GetVisible());
  EXPECT_TRUE(submenu->IsEnabledAt(3));
  EXPECT_FALSE(submenu->IsEnabledAt(4));

  // Clicking Pin all restores both buttons in the tab strip container without
  // modifying Gemini's pin pref.
  prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, false);
  submenu->ActivatedAt(3);
  EXPECT_FALSE(prefs->GetBoolean(glic::prefs::kGlicPinnedToTabstrip));
  EXPECT_TRUE(agents::prefs::IsAgentPinned(prefs, kAgentIdA));
  EXPECT_TRUE(agents::prefs::IsAgentPinned(prefs, kAgentIdB));
  EXPECT_TRUE(tabstrip_agents->GetVisible());
  EXPECT_TRUE(HasVisibleAgentButton(tabstrip_agents, kAgentIdA));
  EXPECT_TRUE(HasVisibleAgentButton(tabstrip_agents, kAgentIdB));
  EXPECT_EQ(menu->GetLabelAt(*submenu_index),
            l10n_util::GetStringUTF16(IDS_SYSTEM_MENU_MANAGE_AGENTS));
  EXPECT_FALSE(submenu->IsEnabledAt(3));
  EXPECT_TRUE(submenu->IsEnabledAt(4));
}

IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderAgentsTest,
                       HiddenWhenAgentsInToolbarOrVerticalTabs) {
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  ASSERT_TRUE(agent_service());
  agent_service()->SetAgentsForTesting({MakeAgent(kAgentIdA, u"Agent Alpha"),
                                        MakeAgent(kAgentIdB, u"Agent Beta")});

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());

  // When agents are placed in the toolbar and Gemini is disabled, neither the
  // Manage agents submenu nor individual agent items appear in the tab strip
  // system menu.
  prefs->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  for (const auto position :
       {agents::prefs::EntryPointPosition::kRightOfOmnibox,
        agents::prefs::EntryPointPosition::kLeftOfOmnibox}) {
    SetEntryPointPosition(position);
    ui::MenuModel* menu = browser_view->browser_widget()->GetSystemMenuModel();
    EXPECT_FALSE(FindCommandIndex(menu, IDC_AGENTS_PIN_SUBMENU).has_value());
    EXPECT_FALSE(
        FindCommandIndex(menu, IDC_AGENTS_TOGGLE_PIN_FIRST).has_value());
    EXPECT_FALSE(ContainsCommand(menu, IDC_GLIC_TOGGLE_PIN, std::nullopt));
  }

  // When agents are in the toolbar and Gemini is enabled, the system menu falls
  // back to the standalone Pin/Unpin Gemini item.
  prefs->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, true);
  SetEntryPointPosition(agents::prefs::EntryPointPosition::kRightOfOmnibox);
  {
    ui::MenuModel* menu = browser_view->browser_widget()->GetSystemMenuModel();
    EXPECT_FALSE(FindCommandIndex(menu, IDC_AGENTS_PIN_SUBMENU).has_value());
    EXPECT_FALSE(
        FindCommandIndex(menu, IDC_AGENTS_TOGGLE_PIN_FIRST).has_value());
    EXPECT_TRUE(ContainsCommand(menu, IDC_GLIC_TOGGLE_PIN, IDS_GLIC_UNPIN));
  }

  // Switching to the tab strip exposes the Manage agents submenu.
  SetEntryPointPosition(agents::prefs::EntryPointPosition::kTabStrip);
  {
    ui::MenuModel* menu = browser_view->browser_widget()->GetSystemMenuModel();
    EXPECT_TRUE(FindCommandIndex(menu, IDC_AGENTS_PIN_SUBMENU).has_value());
  }

  // In vertical tabs, agents fall back to the toolbar even when the entry point
  // position pref is kTabStrip, so the system menu omits the Manage agents
  // submenu and falls back to standalone Pin/Unpin Gemini.
  auto* vertical_tab_controller =
      tabs::VerticalTabStripStateController::From(browser());
  ASSERT_TRUE(vertical_tab_controller);
  vertical_tab_controller->SetVerticalTabsEnabled(true);
  ASSERT_TRUE(vertical_tab_controller->ShouldDisplayVerticalTabs());
  {
    ui::MenuModel* menu = browser_view->browser_widget()->GetSystemMenuModel();
    EXPECT_FALSE(FindCommandIndex(menu, IDC_AGENTS_PIN_SUBMENU).has_value());
    EXPECT_FALSE(
        FindCommandIndex(menu, IDC_AGENTS_TOGGLE_PIN_FIRST).has_value());
    EXPECT_TRUE(ContainsCommand(menu, IDC_GLIC_TOGGLE_PIN, IDS_GLIC_UNPIN));
  }

  // Switching back to horizontal tabs restores the Manage agents submenu.
  vertical_tab_controller->SetVerticalTabsEnabled(false);
  ASSERT_FALSE(vertical_tab_controller->ShouldDisplayVerticalTabs());
  {
    ui::MenuModel* menu = browser_view->browser_widget()->GetSystemMenuModel();
    EXPECT_TRUE(FindCommandIndex(menu, IDC_AGENTS_PIN_SUBMENU).has_value());
  }
}

class SystemMenuModelBuilderAgentsFollowGlicInTabStripTest
    : public SystemMenuModelBuilderAgentsTest {
 public:
  SystemMenuModelBuilderAgentsFollowGlicInTabStripTest() {
    glic_tab_strip_feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        {features::kGlicHorizontalTabToolbarButton,
         features::kGlicHorizontalTabToolbarButtonWhitespace});
  }

 private:
  base::test::ScopedFeatureList glic_tab_strip_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderAgentsFollowGlicInTabStripTest,
                       FollowGlicFollowsTabStripVisibility) {
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, true);
  ASSERT_TRUE(agent_service());
  agent_service()->SetAgentsForTesting({MakeAgent(kAgentIdA, u"Agent Alpha"),
                                        MakeAgent(kAgentIdB, u"Agent Beta")});

  SetEntryPointPosition(agents::prefs::EntryPointPosition::kFollowGlic);
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view->toolbar()->ShouldShowAgentsInTabStrip());
  {
    ui::MenuModel* menu = browser_view->browser_widget()->GetSystemMenuModel();
    EXPECT_TRUE(FindCommandIndex(menu, IDC_AGENTS_PIN_SUBMENU).has_value());
  }

  // In vertical tabs, kFollowGlic moves agents to the toolbar, so the system
  // menu hides Manage agents and falls back to standalone Pin/Unpin Gemini.
  auto* vertical_tab_controller =
      tabs::VerticalTabStripStateController::From(browser());
  ASSERT_TRUE(vertical_tab_controller);
  vertical_tab_controller->SetVerticalTabsEnabled(true);
  ASSERT_FALSE(browser_view->toolbar()->ShouldShowAgentsInTabStrip());
  {
    ui::MenuModel* menu = browser_view->browser_widget()->GetSystemMenuModel();
    EXPECT_FALSE(FindCommandIndex(menu, IDC_AGENTS_PIN_SUBMENU).has_value());
    EXPECT_FALSE(
        FindCommandIndex(menu, IDC_AGENTS_TOGGLE_PIN_FIRST).has_value());
    EXPECT_TRUE(ContainsCommand(menu, IDC_GLIC_TOGGLE_PIN, IDS_GLIC_UNPIN));
  }
}

IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderAgentsTest,
                       UnifiedGeminiAndAgentsSubmenu) {
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, true);

  ASSERT_TRUE(agent_service());
  agent_service()->SetAgentsForTesting({MakeAgent(kAgentIdA, u"Agent Alpha"),
                                        MakeAgent(kAgentIdB, u"Agent Beta")});

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ui::MenuModel* menu = browser_view->browser_widget()->GetSystemMenuModel();
  const std::optional<size_t> submenu_index =
      FindCommandIndex(menu, IDC_AGENTS_PIN_SUBMENU);
  ASSERT_TRUE(submenu_index.has_value());
  EXPECT_EQ(menu->GetLabelAt(*submenu_index),
            l10n_util::GetStringUTF16(IDS_SYSTEM_MENU_MANAGE_AGENTS));

  ui::MenuModel* submenu = menu->GetSubmenuModelAt(*submenu_index);
  ASSERT_TRUE(submenu);
  ASSERT_EQ(submenu->GetItemCount(), 6u);
  EXPECT_EQ(submenu->GetCommandIdAt(0), IDC_GLIC_TOGGLE_PIN);
  EXPECT_EQ(submenu->GetLabelAt(0), l10n_util::GetStringUTF16(IDS_GLIC_UNPIN));
  EXPECT_FALSE(submenu->GetIconAt(0).IsEmpty());
  EXPECT_EQ(submenu->GetCommandIdAt(1), IDC_AGENTS_TOGGLE_PIN_FIRST);
  EXPECT_EQ(submenu->GetCommandIdAt(2), IDC_AGENTS_TOGGLE_PIN_FIRST + 1);
  EXPECT_EQ(submenu->GetTypeAt(3), ui::MenuModel::TYPE_SEPARATOR);
  EXPECT_EQ(submenu->GetCommandIdAt(4), IDC_AGENTS_PIN_ALL);
  EXPECT_EQ(submenu->GetCommandIdAt(5), IDC_AGENTS_UNPIN_ALL);

  // Toggling Gemini unpins only Gemini while keeping the Manage agents label.
  submenu->ActivatedAt(0);
  EXPECT_FALSE(prefs->GetBoolean(glic::prefs::kGlicPinnedToTabstrip));
  EXPECT_TRUE(agents::prefs::IsAgentPinned(prefs, kAgentIdA));
  EXPECT_TRUE(agents::prefs::IsAgentPinned(prefs, kAgentIdB));
  EXPECT_EQ(submenu->GetLabelAt(0), l10n_util::GetStringUTF16(IDS_GLIC_PIN));
  EXPECT_EQ(menu->GetLabelAt(*submenu_index),
            l10n_util::GetStringUTF16(IDS_SYSTEM_MENU_MANAGE_AGENTS));

  // Unpin all unpins Gemini and all agents.
  submenu->ActivatedAt(5);
  EXPECT_FALSE(prefs->GetBoolean(glic::prefs::kGlicPinnedToTabstrip));
  EXPECT_FALSE(agents::prefs::IsAgentPinned(prefs, kAgentIdA));
  EXPECT_FALSE(agents::prefs::IsAgentPinned(prefs, kAgentIdB));
  EXPECT_TRUE(submenu->IsEnabledAt(4));
  EXPECT_FALSE(submenu->IsEnabledAt(5));

  // Pin all pins Gemini and all agents.
  submenu->ActivatedAt(4);
  EXPECT_TRUE(prefs->GetBoolean(glic::prefs::kGlicPinnedToTabstrip));
  EXPECT_TRUE(agents::prefs::IsAgentPinned(prefs, kAgentIdA));
  EXPECT_TRUE(agents::prefs::IsAgentPinned(prefs, kAgentIdB));
  EXPECT_EQ(menu->GetLabelAt(*submenu_index),
            l10n_util::GetStringUTF16(IDS_SYSTEM_MENU_MANAGE_AGENTS));
  EXPECT_FALSE(submenu->IsEnabledAt(4));
  EXPECT_TRUE(submenu->IsEnabledAt(5));
}

IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderAgentsTest,
                       EscapesAmpersandsAndDisablesBulkActionsWhenEmpty) {
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));

  ASSERT_TRUE(agent_service());
  agent_service()->SetAgentsForTesting(
      {MakeAgent(kAgentIdA, u"R&D Agent"), MakeAgent(kAgentIdB, u"Q&A Agent")});

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ui::MenuModel* menu = browser_view->browser_widget()->GetSystemMenuModel();
  const std::optional<size_t> submenu_index =
      FindCommandIndex(menu, IDC_AGENTS_PIN_SUBMENU);
  ASSERT_TRUE(submenu_index.has_value());
  ui::MenuModel* submenu = menu->GetSubmenuModelAt(*submenu_index);
  ASSERT_TRUE(submenu);
  ASSERT_EQ(submenu->GetItemCount(), 5u);

  // Ampersands in agent titles are escaped so menus don't treat them as
  // mnemonics.
  EXPECT_EQ(
      submenu->GetLabelAt(0),
      l10n_util::GetStringFUTF16(IDS_SYSTEM_MENU_UNPIN_AGENT, u"R&&D Agent"));
  EXPECT_EQ(
      submenu->GetLabelAt(1),
      l10n_util::GetStringFUTF16(IDS_SYSTEM_MENU_UNPIN_AGENT, u"Q&&A Agent"));

  // If all agents are removed while a menu model is open, both Pin all and
  // Unpin all are disabled and dynamic labels retain their fallback title.
  agent_service()->SetAgentsForTesting({});
  EXPECT_FALSE(submenu->IsEnabledAt(0));
  EXPECT_FALSE(submenu->IsEnabledAt(1));
  EXPECT_FALSE(submenu->IsEnabledAt(3));
  EXPECT_FALSE(submenu->IsEnabledAt(4));
  EXPECT_EQ(
      submenu->GetLabelAt(0),
      l10n_util::GetStringFUTF16(IDS_SYSTEM_MENU_UNPIN_AGENT, u"R&&D Agent"));
}

IN_PROC_BROWSER_TEST_F(SystemMenuModelBuilderAgentsTest,
                       SingleAgentWithGeminiAndRasterIconResize) {
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, true);

  SkBitmap bitmap;
  bitmap.allocN32Pixels(32, 32);
  bitmap.eraseColor(SK_ColorBLUE);
  agents::Agent agent = MakeAgent(kAgentIdA, u"Agent Alpha");
  agent.icon =
      ui::ImageModel::FromImage(gfx::Image::CreateFrom1xBitmap(bitmap));

  ASSERT_TRUE(agent_service());
  agent_service()->SetAgentsForTesting({std::move(agent)});

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ui::MenuModel* menu = browser_view->browser_widget()->GetSystemMenuModel();
  const std::optional<size_t> submenu_index =
      FindCommandIndex(menu, IDC_AGENTS_PIN_SUBMENU);
  ASSERT_TRUE(submenu_index.has_value());

  ui::MenuModel* submenu = menu->GetSubmenuModelAt(*submenu_index);
  ASSERT_TRUE(submenu);
  ASSERT_EQ(submenu->GetItemCount(), 5u);
  EXPECT_EQ(submenu->GetCommandIdAt(0), IDC_GLIC_TOGGLE_PIN);
  EXPECT_EQ(submenu->GetCommandIdAt(1), IDC_AGENTS_TOGGLE_PIN_FIRST);
  EXPECT_EQ(submenu->GetTypeAt(2), ui::MenuModel::TYPE_SEPARATOR);
  EXPECT_EQ(submenu->GetCommandIdAt(3), IDC_AGENTS_PIN_ALL);
  EXPECT_EQ(submenu->GetCommandIdAt(4), IDC_AGENTS_UNPIN_ALL);

  // Non-default-sized raster icons are resized to kDefaultIconSize.
  const ui::ImageModel icon = submenu->GetIconAt(1);
  ASSERT_TRUE(icon.IsImage());
  EXPECT_EQ(icon.Size(), gfx::Size(ui::SimpleMenuModel::kDefaultIconSize,
                                   ui::SimpleMenuModel::kDefaultIconSize));

  // Windows WM_SYSCOMMAND dispatch via ExecuteWindowsCommand() executes both
  // per-agent toggle and bulk actions in the submenu.
  EXPECT_TRUE(browser_view->ExecuteWindowsCommand(IDC_AGENTS_UNPIN_ALL));
  EXPECT_FALSE(prefs->GetBoolean(glic::prefs::kGlicPinnedToTabstrip));
  EXPECT_FALSE(agents::prefs::IsAgentPinned(prefs, kAgentIdA));

  EXPECT_TRUE(browser_view->ExecuteWindowsCommand(IDC_AGENTS_PIN_ALL));
  EXPECT_TRUE(prefs->GetBoolean(glic::prefs::kGlicPinnedToTabstrip));
  EXPECT_TRUE(agents::prefs::IsAgentPinned(prefs, kAgentIdA));
}

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/infobars/browser_infobar_manager.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/infobars/confirm_infobar_creation_allowlist.h"
#include "chrome/browser/infobars/confirm_infobar_creator.h"
#include "chrome/browser/infobars/infobar_spec.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/infobars/core/confirm_infobar_delegate.h"
#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_delegate.h"
#include "components/infobars/core/infobars_switches.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/navigation_details.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/ui_base_types.h"
#include "ui/base/unowned_user_data/user_data_factory.h"
#include "ui/gfx/switches.h"
#include "ui/gfx/text_constants.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/controls/label.h"
#include "ui/views/view.h"
#include "url/gurl.h"

namespace infobars {

namespace {

using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;

class FakeBrowserWindow {
 public:
  explicit FakeBrowserWindow(TestingProfile* profile,
                             BrowserWindowInterface::Type type =
                                 BrowserWindowInterface::Type::TYPE_NORMAL)
      : profile_(profile), tab_strip_model_(&delegate_, profile) {
    delegate_.SetBrowserWindowInterface(&browser_window_);

    ON_CALL(browser_window_, GetTabStripModel())
        .WillByDefault(Return(&tab_strip_model_));
    ON_CALL(std::as_const(browser_window_), GetTabStripModel())
        .WillByDefault(Return(&tab_strip_model_));
    ON_CALL(browser_window_, GetProfile()).WillByDefault(Return(profile_));
    ON_CALL(std::as_const(browser_window_), GetProfile())
        .WillByDefault(Return(profile_));
    ON_CALL(browser_window_, GetType()).WillByDefault(Return(type));
    ON_CALL(browser_window_, IsDeleteScheduled()).WillByDefault(Return(false));
    ON_CALL(browser_window_, GetActiveTabInterface()).WillByDefault([this]() {
      return tab_strip_model_.GetActiveTab();
    });
    ON_CALL(browser_window_, RegisterActiveTabDidChange(_))
        .WillByDefault(
            [this](BrowserWindowInterface::ActiveTabChangeCallback callback) {
              return active_tab_changed_callbacks_.Add(std::move(callback));
            });

    BrowserCollectionObserver* collection_delegate =
        GlobalBrowserCollection::GetInstance()->GetPlatformDelegate();
    collection_delegate->OnBrowserCreated(&browser_window_);
    collection_delegate->OnBrowserActivated(&browser_window_);
  }

  ~FakeBrowserWindow() {
    Close();
    delegate_.SetBrowserWindowInterface(nullptr);
  }

  content::WebContents* AddTab(bool foreground = true,
                               bool render_frame_live = true) {
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
    content::WebContents* raw_contents = web_contents.get();
    ContentInfoBarManager::CreateForWebContents(raw_contents);
    if (render_frame_live) {
      content::RenderFrameHostTester::For(raw_contents->GetPrimaryMainFrame())
          ->InitializeRenderFrameIfNeeded();
    }
    const content::WebContents* old_active =
        tab_strip_model_.GetActiveWebContents();
    tab_strip_model_.AppendWebContents(std::move(web_contents), foreground);
    if (tab_strip_model_.GetActiveWebContents() != old_active) {
      active_tab_changed_callbacks_.Notify(&browser_window_);
    }
    return raw_contents;
  }

  void ActivateTabAt(int index) {
    const content::WebContents* old_active =
        tab_strip_model_.GetActiveWebContents();
    tab_strip_model_.ActivateTabAt(index);
    if (tab_strip_model_.GetActiveWebContents() != old_active) {
      active_tab_changed_callbacks_.Notify(&browser_window_);
    }
  }

  void Close(bool remove_infobars_before_closing_tabs = true) {
    if (closed_) {
      return;
    }
    closed_ = true;
    ON_CALL(browser_window_, IsDeleteScheduled()).WillByDefault(Return(true));
    if (remove_infobars_before_closing_tabs) {
      for (int i = 0; i < tab_strip_model_.count(); ++i) {
        if (auto* mgr = ContentInfoBarManager::FromWebContents(
                tab_strip_model_.GetWebContentsAt(i))) {
          mgr->RemoveAllInfoBars(/*animate=*/false);
        }
      }
    }
    tab_strip_model_.CloseAllTabs();
    active_tab_changed_callbacks_.Notify(&browser_window_);
    BrowserCollectionObserver* collection_delegate =
        GlobalBrowserCollection::GetInstance()->GetPlatformDelegate();
    collection_delegate->OnBrowserClosed(&browser_window_);
  }

  void NotifyActiveTabChanged() {
    active_tab_changed_callbacks_.Notify(&browser_window_);
  }

  void DetachDelegateBrowserWindow() {
    delegate_.SetBrowserWindowInterface(nullptr);
  }

  NiceMock<MockBrowserWindowInterface>& window() { return browser_window_; }
  TabStripModel& tab_strip_model() { return tab_strip_model_; }

 private:
  raw_ptr<TestingProfile> profile_;
  TestTabStripModelDelegate delegate_;
  TabStripModel tab_strip_model_;
  NiceMock<MockBrowserWindowInterface> browser_window_;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)>
      active_tab_changed_callbacks_;
  bool closed_ = false;
};

class DummyConfirmDelegate : public ConfirmInfoBarDelegate {
 public:
  InfoBarIdentifier GetIdentifier() const override { return TEST_INFOBAR; }
  std::u16string GetMessageText() const override { return u"dummy"; }
};

class ReplaceOnDestroyObserver : public InfoBarManager::Observer {
 public:
  ReplaceOnDestroyObserver(BrowserInfoBarManager* bim,
                           InfoBarManager* observed_manager,
                           InfoBarDelegate::InfoBarIdentifier replacement_id)
      : bim_(bim), replacement_id_(replacement_id) {
    observation_.Observe(observed_manager);
  }

  void OnInfoBarRemoved(InfoBar* infobar, bool animate) override {
    EXPECT_NE(nullptr, infobar->owner());
    replace_result_ = bim_->Replace(infobar, replacement_id_);
    called_ = true;
  }

  void OnManagerWillBeDestroyed(InfoBarManager* manager) override {
    observation_.Reset();
  }

  bool called() const { return called_; }
  InfoBar* replace_result() const { return replace_result_; }

 private:
  raw_ptr<BrowserInfoBarManager> bim_;
  InfoBarDelegate::InfoBarIdentifier replacement_id_;
  base::ScopedObservation<InfoBarManager, InfoBarManager::Observer>
      observation_{this};
  raw_ptr<InfoBar> replace_result_ = nullptr;
  bool called_ = false;
};

class DetachedWebContentsActionObserver : public InfoBarManager::Observer {
 public:
  DetachedWebContentsActionObserver(BrowserInfoBarManager* bim,
                                    InfoBarManager* observed_manager,
                                    InfoBarDelegate::InfoBarIdentifier id)
      : bim_(bim), id_(id) {
    observation_.Observe(observed_manager);
  }

  void OnInfoBarRemoved(InfoBar* infobar, bool animate) override {
    bim_->Hide(id_);
    infobar->delegate()->AsConfirmInfoBarDelegate()->Accept();
  }

  void OnManagerWillBeDestroyed(InfoBarManager* manager) override {
    observation_.Reset();
  }

 private:
  raw_ptr<BrowserInfoBarManager> bim_;
  InfoBarDelegate::InfoBarIdentifier id_;
  base::ScopedObservation<InfoBarManager, InfoBarManager::Observer>
      observation_{this};
};

class HideOnAddObserver : public InfoBarManager::Observer {
 public:
  HideOnAddObserver(InfoBarManager* tab_manager,
                    BrowserInfoBarManager* browser_manager,
                    InfoBarDelegate::InfoBarIdentifier identifier)
      : browser_manager_(browser_manager), identifier_(identifier) {
    observation_.Observe(tab_manager);
  }

  void OnInfoBarAdded(InfoBar* infobar) override {
    if (infobar->GetIdentifier() == identifier_) {
      browser_manager_->Hide(identifier_);
    }
  }

 private:
  raw_ptr<BrowserInfoBarManager> browser_manager_;
  InfoBarDelegate::InfoBarIdentifier identifier_;
  base::ScopedObservation<InfoBarManager, InfoBarManager::Observer>
      observation_{this};
};

}  // namespace

class BrowserInfoBarManagerUnitTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_NE(nullptr, GlobalBrowserCollection::GetInstance());
    ASSERT_NE(nullptr, manager());
    profile_ = std::make_unique<TestingProfile>();
  }

  void TearDown() override { profile_.reset(); }

  BrowserInfoBarManager* manager() {
    return BrowserInfoBarManager::From(TestingBrowserProcess::GetGlobal());
  }

  std::unique_ptr<FakeBrowserWindow> CreateBrowserWindow(
      BrowserWindowInterface::Type type =
          BrowserWindowInterface::Type::TYPE_NORMAL) {
    return CreateBrowserWindowForProfile(profile_.get(), type);
  }

  std::unique_ptr<FakeBrowserWindow> CreateBrowserWindowForProfile(
      TestingProfile* profile,
      BrowserWindowInterface::Type type =
          BrowserWindowInterface::Type::TYPE_NORMAL) {
    return std::make_unique<FakeBrowserWindow>(profile, type);
  }

  content::BrowserTaskEnvironment task_environment_;
  ChromeLayoutProvider layout_provider_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  tabs::TabModel::PreventFeatureInitializationForTesting prevent_tab_features_;
  std::unique_ptr<TestingProfile> profile_;
};

class BrowserInfoBarManagerPreExistingBrowsersUnitTest
    : public BrowserInfoBarManagerUnitTest {
 protected:
  BrowserInfoBarManagerPreExistingBrowsersUnitTest()
      : manager_override_(
            GlobalFeatures::GetUserDataFactoryForTesting()
                .AddOverrideForTesting(base::BindRepeating([](BrowserProcess&) {
                  // This test constructs and owns the manager itself.
                  return std::unique_ptr<BrowserInfoBarManager>();
                }))) {}

  void SetUp() override {
    // Recreate GlobalFeatures so the override applies before creating any
    // browser windows.
    TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
        /*profile_manager=*/false);
    ASSERT_NE(nullptr, GlobalBrowserCollection::GetInstance());
    ASSERT_EQ(nullptr, manager());
    profile_ = std::make_unique<TestingProfile>();
  }

  void TearDown() override {
    profile_.reset();
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
  }

  ui::UserDataFactory::ScopedOverride manager_override_;
};

TEST_F(BrowserInfoBarManagerUnitTest, RegisterAndIsRegistered) {
  ASSERT_NE(nullptr, manager());
  const auto id = InfoBarDelegate::TEST_INFOBAR;
  EXPECT_FALSE(manager()->IsRegistered(id));

  manager()->Register(
      InfoBarSpec::Builder(id).SetMessageText(u"Hello").Build());
  EXPECT_TRUE(manager()->IsRegistered(id));
}

TEST_F(BrowserInfoBarManagerPreExistingBrowsersUnitTest,
       ConstructorObservesPreExistingBrowsers) {
  std::unique_ptr<BrowserInfoBarManager> owned_manager;
  auto browser = CreateBrowserWindow();
  browser->AddTab();

  owned_manager = std::make_unique<BrowserInfoBarManager>(
      TestingBrowserProcess::GetGlobal());
  ASSERT_EQ(owned_manager.get(), manager());

  const auto id = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(id)
                          .SetMessageText(u"Global message")
                          .SetScope(InfoBarScope::kGlobal)
                          .Build());

  EXPECT_TRUE(manager()->ShowGlobally(id));
  content::WebContents* tab0 = browser->tab_strip_model().GetWebContentsAt(0);
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab0)->infobars().size());

  content::WebContents* tab1 = browser->AddTab(/*foreground=*/true);
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(tab0)->infobars().size());
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab1)->infobars().size());
}

TEST_F(BrowserInfoBarManagerUnitTest, ShowEdgeCases) {
  const auto id = InfoBarDelegate::TEST_INFOBAR;
  const auto unregistered_id = InfoBarDelegate::ALTERNATE_NAV_INFOBAR_DELEGATE;

  auto browser = CreateBrowserWindow();
  browser->AddTab();
  tabs::TabInterface* tab = browser->tab_strip_model().GetActiveTab();

  EXPECT_EQ(nullptr, manager()->Show(tab, unregistered_id));

  manager()->Register(
      InfoBarSpec::Builder(id).SetMessageText(u"Buttonless").Build());

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(nullptr));
  EXPECT_EQ(nullptr, manager()->Show(&mock_tab, id));

  // WebContents without an attached ContentInfoBarManager.
  std::unique_ptr<content::WebContents> bare_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(bare_contents.get()));
  EXPECT_EQ(nullptr, manager()->Show(&mock_tab, id));

  infobars::InfoBar* infobar = manager()->Show(tab, id);
  ASSERT_NE(nullptr, infobar);
  EXPECT_EQ(nullptr, manager()->Show(tab, id));

  // With --disable-infobars and --headless, buttonless infobars are rejected
  // by InfoBarManager::ShouldShowInfoBar().
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableInfoBars);
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kHeadless);

  browser->AddTab();
  tabs::TabInterface* disabled_tab = browser->tab_strip_model().GetActiveTab();
  EXPECT_EQ(nullptr, manager()->Show(disabled_tab, id));
}

TEST_F(BrowserInfoBarManagerUnitTest, ReplaceEdgeCases) {
  const auto id_with_button = InfoBarDelegate::TEST_INFOBAR;
  const auto id_buttonless = InfoBarDelegate::PAGE_INFO_INFOBAR_DELEGATE;
  const auto unregistered_id = InfoBarDelegate::ALTERNATE_NAV_INFOBAR_DELEGATE;

  manager()->Register(InfoBarSpec::Builder(id_with_button)
                          .SetMessageText(u"With button")
                          .AddOkButton(u"OK", base::DoNothing())
                          .SetAllowDuplicates(true)
                          .Build());
  manager()->Register(InfoBarSpec::Builder(id_buttonless)
                          .SetMessageText(u"Buttonless")
                          .SetAllowDuplicates(true)
                          .Build());

  auto browser = CreateBrowserWindow();
  content::WebContents* contents = browser->AddTab();
  tabs::TabInterface* tab = browser->tab_strip_model().GetActiveTab();

  infobars::InfoBar* infobar = manager()->Show(tab, id_with_button);
  ASSERT_NE(nullptr, infobar);
  EXPECT_EQ(nullptr, manager()->Replace(infobar, unregistered_id));

  infobars::InfoBar* replaced = manager()->Replace(infobar, id_buttonless);
  ASSERT_NE(nullptr, replaced);
  EXPECT_EQ(u"Buttonless",
            replaced->delegate()->AsConfirmInfoBarDelegate()->GetMessageText());

  std::unique_ptr<infobars::InfoBar> unowned_infobar = CreateConfirmInfoBar(
      ConfirmInfoBarCreationAllowlist::GetPassKeyForTesting(),
      std::make_unique<DummyConfirmDelegate>());
  ASSERT_EQ(nullptr, unowned_infobar->owner());
  EXPECT_EQ(nullptr, manager()->Replace(unowned_infobar.get(), id_buttonless));

  // During ~WebContents(), WebContentsDestroyed() clears the delegate's
  // web_contents() before ~ContentInfoBarManager() removes remaining infobars,
  // while owner() is still non-null.
  auto* content_manager = ContentInfoBarManager::FromWebContents(contents);
  ReplaceOnDestroyObserver observer(manager(), content_manager, id_buttonless);
  browser->tab_strip_model().CloseAllTabs();
  EXPECT_TRUE(observer.called());
  EXPECT_EQ(nullptr, observer.replace_result());

  // With --disable-infobars and --headless, replacing an allowed infobar (with
  // buttons) with a buttonless infobar is rejected by ReplaceInfoBar().
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableInfoBars);
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kHeadless);

  browser->AddTab();
  tabs::TabInterface* disabled_tab = browser->tab_strip_model().GetActiveTab();
  infobars::InfoBar* infobar_with_btn =
      manager()->Show(disabled_tab, id_with_button);
  ASSERT_NE(nullptr, infobar_with_btn);
  EXPECT_EQ(nullptr, manager()->Replace(infobar_with_btn, id_buttonless));
}

TEST_F(BrowserInfoBarManagerUnitTest, HideOverloadsAndTrackedGlobalInstances) {
  const auto tab_id = InfoBarDelegate::TEST_INFOBAR;
  const auto other_tab_id = InfoBarDelegate::PAGE_INFO_INFOBAR_DELEGATE;
  const auto global_id = InfoBarDelegate::DEFAULT_BROWSER_INFOBAR_DELEGATE;
  const auto unregistered_id = InfoBarDelegate::ALTERNATE_NAV_INFOBAR_DELEGATE;

  manager()->Register(
      InfoBarSpec::Builder(tab_id).SetMessageText(u"Tab 1").Build());
  manager()->Register(
      InfoBarSpec::Builder(other_tab_id).SetMessageText(u"Tab 2").Build());
  manager()->Register(InfoBarSpec::Builder(global_id)
                          .SetMessageText(u"Global")
                          .SetScope(InfoBarScope::kGlobal)
                          .Build());

  std::unique_ptr<infobars::InfoBar> unowned_infobar = CreateConfirmInfoBar(
      ConfirmInfoBarCreationAllowlist::GetPassKeyForTesting(),
      std::make_unique<DummyConfirmDelegate>());
  manager()->Hide(unowned_infobar.get());

  manager()->Hide(unregistered_id);
  manager()->Hide(global_id);

  auto browser = CreateBrowserWindow();

  std::unique_ptr<content::WebContents> bare_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  manager()->Hide(bare_contents.get(), unregistered_id);
  manager()->Hide(bare_contents.get(), tab_id);

  content::WebContents* tab0 = browser->AddTab(/*foreground=*/true);
  content::WebContents* tab1 = browser->AddTab(/*foreground=*/false);
  tabs::TabInterface* tab0_interface =
      browser->tab_strip_model().GetTabAtIndex(0);
  tabs::TabInterface* tab1_interface =
      browser->tab_strip_model().GetTabAtIndex(1);

  infobars::InfoBar* tab0_infobar = manager()->Show(tab0_interface, tab_id);
  ASSERT_NE(nullptr, tab0_infobar);
  ASSERT_NE(nullptr, manager()->Show(tab0_interface, other_tab_id));
  EXPECT_EQ(2u,
            ContentInfoBarManager::FromWebContents(tab0)->infobars().size());
  manager()->Hide(tab0, other_tab_id);
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab0)->infobars().size());

  manager()->Hide(tab0_infobar);
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(tab0)->infobars().size());

  ASSERT_TRUE(manager()->ShowGlobally(global_id));
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab0)->infobars().size());

  ASSERT_NE(nullptr, manager()->Show(tab0_interface, tab_id));
  manager()->Hide(tab0, tab_id);

  // Tracked global instances are ignored by the WebContents-scoped overload.
  manager()->Hide(tab0, global_id);
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab0)->infobars().size());

  // A tab-scoped override of a global identifier on another tab is removed.
  InfoBarShowParams tab_override_params;
  tab_override_params.scope = InfoBarScope::kTab;
  ASSERT_NE(nullptr, manager()->Show(tab1_interface, global_id,
                                     std::move(tab_override_params)));
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab1)->infobars().size());
  manager()->Hide(tab1, global_id);
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(tab1)->infobars().size());
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab0)->infobars().size());

  manager()->Hide(global_id);
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(tab0)->infobars().size());
}

TEST_F(BrowserInfoBarManagerUnitTest, DelegatePropertiesAndButtonGetters) {
  const auto id_custom = InfoBarDelegate::TEST_INFOBAR;
  const auto id_defaults = InfoBarDelegate::PAGE_INFO_INFOBAR_DELEGATE;

  bool custom_view_created = false;
  manager()->Register(
      InfoBarSpec::Builder(id_custom)
          .SetMessageTextTemplate(u"Hello $1")
          .SetMessageElideBehavior(gfx::ELIDE_HEAD)
          .SetLinkText(u"Spec link")
          .SetLinkAccessibleText(u"Accessible link")
          .SetLinkNavigationUrl(GURL("https://example.com/help"))
          .SetShouldShowLinkBeforeButton(true)
          .SetLinkSpacingWhenPositionedBeforeButton(14)
          .SetIconId(42)
          .SetIcon(vector_icons::kInfoOutlineOldIcon)
          .SetDarkModeIcon(vector_icons::kWarningIcon)
          .AddOkButton(u"Spec OK", base::DoNothing())
          .AddCancelButton(u"Spec Cancel", base::DoNothing())
          .AddExtraButton(u"Spec Extra", base::DoNothing())
          .SetExpireOnNavigation(true)
          .SetShouldHideInFullscreen(true)
          .SetShouldAnimate(false)
          .SetIsCloseable(false)
          .SetPriority(InfoBarDelegate::InfobarPriority::kCriticalSecurity)
          .SetAllowDuplicates(true)
          .SetCustomViewCallback(base::BindLambdaForTesting(
              [&](content::WebContents*) -> std::unique_ptr<views::View> {
                custom_view_created = true;
                return std::make_unique<views::Label>(u"Custom spec view");
              }))
          .Build());

  manager()->Register(InfoBarSpec::Builder(id_defaults)
                          .SetMessageTextTemplate(u"Template without callback")
                          .SetExpireOnNavigation(false)
                          .SetAllowDuplicates(true)
                          .Build());

  auto browser = CreateBrowserWindow();
  browser->AddTab();
  tabs::TabInterface* tab = browser->tab_strip_model().GetActiveTab();

  InfoBarShowParams params;
  params.ok_button.label = u"Param OK";
  params.ok_button.image =
      ui::ImageModel::FromVectorIcon(vector_icons::kInfoOutlineOldIcon);
  params.ok_button.enabled = false;
  params.ok_button.tooltip = u"OK Tooltip";
  params.ok_button.style = ui::ButtonStyle::kProminent;
  params.ok_button.use_text_color_for_icon = false;
  params.substitutions = {
      MessageSubstitution(u"World", /*is_link=*/false, std::nullopt)};

  infobars::InfoBar* infobar =
      manager()->Show(tab, id_custom, std::move(params));
  ASSERT_NE(nullptr, infobar);
  EXPECT_TRUE(custom_view_created);

  auto* delegate = infobar->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_NE(nullptr, delegate);

  EXPECT_EQ(id_custom, delegate->GetIdentifier());
  EXPECT_FALSE(delegate->EqualsDelegate(delegate));
  EXPECT_EQ(u"Hello World", delegate->GetMessageText());
  EXPECT_EQ(u"Hello $1", delegate->GetMessageTextTemplate());
  EXPECT_EQ(gfx::ELIDE_HEAD, delegate->GetMessageElideBehavior());
  EXPECT_EQ(1u, delegate->GetMessageSubstitutions().size());
  EXPECT_EQ(u"Spec link", delegate->GetLinkText());
  EXPECT_EQ(std::optional<std::u16string>(u"Accessible link"),
            delegate->GetLinkAccessibleText());
  EXPECT_EQ(GURL("https://example.com/help"), delegate->GetLinkURL());
  EXPECT_TRUE(delegate->ShouldShowLinkBeforeButton());
  EXPECT_EQ(14, delegate->GetLinkSpacingWhenPositionedBeforeButton());
  EXPECT_EQ(42, delegate->GetIconId());

  delegate->set_dark_mode(false);
  EXPECT_EQ(&vector_icons::kInfoOutlineOldIcon, &delegate->GetVectorIcon());
  delegate->set_dark_mode(true);
  EXPECT_EQ(&vector_icons::kWarningIcon, &delegate->GetVectorIcon());

  EXPECT_EQ(ConfirmInfoBarDelegate::BUTTON_OK |
                ConfirmInfoBarDelegate::BUTTON_CANCEL |
                ConfirmInfoBarDelegate::BUTTON_EXTRA,
            delegate->GetButtons());
  EXPECT_EQ(u"Param OK",
            delegate->GetButtonLabel(ConfirmInfoBarDelegate::BUTTON_OK));
  EXPECT_EQ(u"Spec Cancel",
            delegate->GetButtonLabel(ConfirmInfoBarDelegate::BUTTON_CANCEL));
  EXPECT_EQ(u"Spec Extra",
            delegate->GetButtonLabel(ConfirmInfoBarDelegate::BUTTON_EXTRA));

  EXPECT_FALSE(
      delegate->GetButtonImage(ConfirmInfoBarDelegate::BUTTON_OK).IsEmpty());
  EXPECT_TRUE(delegate->GetButtonImage(ConfirmInfoBarDelegate::BUTTON_CANCEL)
                  .IsEmpty());
  EXPECT_TRUE(
      delegate->GetButtonImage(ConfirmInfoBarDelegate::BUTTON_NONE).IsEmpty());

  EXPECT_FALSE(delegate->GetButtonEnabled(ConfirmInfoBarDelegate::BUTTON_OK));
  EXPECT_TRUE(
      delegate->GetButtonEnabled(ConfirmInfoBarDelegate::BUTTON_CANCEL));
  EXPECT_TRUE(delegate->GetButtonEnabled(ConfirmInfoBarDelegate::BUTTON_NONE));

  EXPECT_EQ(u"OK Tooltip",
            delegate->GetButtonTooltip(ConfirmInfoBarDelegate::BUTTON_OK));
  EXPECT_EQ(u"",
            delegate->GetButtonTooltip(ConfirmInfoBarDelegate::BUTTON_CANCEL));
  EXPECT_EQ(u"",
            delegate->GetButtonTooltip(ConfirmInfoBarDelegate::BUTTON_NONE));

  EXPECT_EQ(ui::ButtonStyle::kProminent,
            delegate->GetButtonStyle(ConfirmInfoBarDelegate::BUTTON_OK));
  EXPECT_EQ(std::nullopt,
            delegate->GetButtonStyle(ConfirmInfoBarDelegate::BUTTON_CANCEL));
  EXPECT_EQ(std::nullopt,
            delegate->GetButtonStyle(ConfirmInfoBarDelegate::BUTTON_NONE));

  EXPECT_FALSE(delegate->ShouldUseTextColorForButtonIcon(
      ConfirmInfoBarDelegate::BUTTON_OK));
  EXPECT_TRUE(delegate->ShouldUseTextColorForButtonIcon(
      ConfirmInfoBarDelegate::BUTTON_CANCEL));
  EXPECT_TRUE(delegate->ShouldUseTextColorForButtonIcon(
      ConfirmInfoBarDelegate::BUTTON_NONE));

  EXPECT_TRUE(delegate->ShouldHideInFullscreen());
  EXPECT_FALSE(delegate->ShouldAnimate());
  EXPECT_FALSE(delegate->IsCloseable());
  EXPECT_EQ(InfoBarDelegate::InfobarPriority::kCriticalSecurity,
            delegate->GetPriority());

  InfoBarDelegate::NavigationDetails nav_details;
  nav_details.entry_id = 999;
  nav_details.is_navigation_to_different_page = true;
  nav_details.did_replace_entry = false;
  nav_details.is_reload = false;
  nav_details.is_redirect = false;
  EXPECT_TRUE(delegate->ShouldExpire(nav_details));

  bool param_custom_view_called = false;
  InfoBarShowParams override_params;
  override_params.message_text = u"Overridden message";
  override_params.link_text = u"Overridden link";
  override_params.cancel_button.label = u"Param Cancel";
  override_params.extra_button.label = u"Param Extra";
  override_params.custom_view_callback = base::BindLambdaForTesting(
      [&](content::WebContents*) -> std::unique_ptr<views::View> {
        param_custom_view_called = true;
        return std::make_unique<views::Label>(u"Param view");
      });

  infobars::InfoBar* override_infobar =
      manager()->Show(tab, id_custom, std::move(override_params));
  ASSERT_NE(nullptr, override_infobar);
  EXPECT_TRUE(param_custom_view_called);
  auto* override_delegate =
      override_infobar->delegate()->AsConfirmInfoBarDelegate();
  EXPECT_EQ(u"Overridden message", override_delegate->GetMessageText());
  EXPECT_EQ(u"", override_delegate->GetMessageTextTemplate());
  EXPECT_EQ(u"Overridden link", override_delegate->GetLinkText());
  EXPECT_EQ(u"Param Cancel", override_delegate->GetButtonLabel(
                                 ConfirmInfoBarDelegate::BUTTON_CANCEL));
  EXPECT_EQ(u"Param Extra", override_delegate->GetButtonLabel(
                                ConfirmInfoBarDelegate::BUTTON_EXTRA));

  infobars::InfoBar* defaults_infobar = manager()->Show(tab, id_defaults);
  ASSERT_NE(nullptr, defaults_infobar);
  auto* defaults_delegate =
      defaults_infobar->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_NE(nullptr, defaults_delegate);
  EXPECT_EQ(ConfirmInfoBarDelegate::BUTTON_NONE,
            defaults_delegate->GetButtons());
  EXPECT_EQ(gfx::ELIDE_TAIL, defaults_delegate->GetMessageElideBehavior());
  EXPECT_TRUE(defaults_delegate->GetMessageSubstitutions().empty());
  EXPECT_TRUE(defaults_delegate->GetVectorIcon().is_empty());
  EXPECT_FALSE(
      defaults_delegate->GetButtonLabel(ConfirmInfoBarDelegate::BUTTON_OK)
          .empty());
  EXPECT_FALSE(
      defaults_delegate->GetButtonLabel(ConfirmInfoBarDelegate::BUTTON_CANCEL)
          .empty());
  EXPECT_TRUE(
      defaults_delegate->GetButtonLabel(ConfirmInfoBarDelegate::BUTTON_EXTRA)
          .empty());
  EXPECT_FALSE(defaults_delegate->ShouldExpire(nav_details));

  InfoBarShowParams callback_only_params;
  callback_only_params.ok_button_callback = base::DoNothing();
  callback_only_params.cancel_button_callback = base::DoNothing();
  callback_only_params.extra_button_callback = base::DoNothing();
  infobars::InfoBar* callback_only_infobar =
      manager()->Show(tab, id_defaults, std::move(callback_only_params));
  ASSERT_NE(nullptr, callback_only_infobar);
  EXPECT_EQ(ConfirmInfoBarDelegate::BUTTON_OK |
                ConfirmInfoBarDelegate::BUTTON_CANCEL |
                ConfirmInfoBarDelegate::BUTTON_EXTRA,
            callback_only_infobar->delegate()
                ->AsConfirmInfoBarDelegate()
                ->GetButtons());
}

TEST_F(BrowserInfoBarManagerUnitTest,
       ActionCallbackSynchronouslyDestroyingDelegateReportsOnce) {
  const auto id = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  bool callback_ran = false;

  manager()->Register(
      InfoBarSpec::Builder(id)
          .SetMessageText(u"Destroy in callback")
          .AddOkButton(
              u"OK",
              base::BindLambdaForTesting([&](content::WebContents* contents) {
                callback_ran = true;
                ContentInfoBarManager::FromWebContents(contents)
                    ->RemoveAllInfoBars(/*animate=*/false);
              }))
          .SetResultCallback(base::BindLambdaForTesting(
              [&](content::WebContents*, InfoBarResult result) {
                results.push_back(result);
              }))
          .Build());

  auto browser = CreateBrowserWindow();
  browser->AddTab();
  tabs::TabInterface* tab = browser->tab_strip_model().GetActiveTab();

  infobars::InfoBar* infobar = manager()->Show(tab, id);
  ASSERT_NE(nullptr, infobar);
  auto* delegate = infobar->delegate()->AsConfirmInfoBarDelegate();

  EXPECT_FALSE(delegate->Accept());
  EXPECT_TRUE(callback_ran);
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kAccepted, results[0]);
}

TEST_F(BrowserInfoBarManagerUnitTest,
       DelegateInteractionsAndHideDuringInteraction) {
  const auto id = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;

  manager()->Register(
      InfoBarSpec::Builder(id)
          .SetMessageTextTemplate(u"Click $1")
          .SetSubstitutionsCallback(
              base::BindLambdaForTesting([](content::WebContents*) {
                return std::vector<MessageSubstitution>{MessageSubstitution(
                    u"here", /*is_link=*/true, std::nullopt)};
              }))
          .SetLinkText(u"Learn more")
          .SetCloseOnAccept(false)
          .SetCloseOnCancel(false)
          .SetCloseOnExtraButton(false)
          .AddOkButton(u"OK", base::DoNothing())
          .AddCancelButton(u"Cancel", base::DoNothing())
          .AddExtraButton(u"Extra", base::DoNothing())
          .SetDismissAction(base::DoNothing())
          .SetInlineLinkCallback(base::BindLambdaForTesting(
              [](content::WebContents*, size_t,
                 ui::mojom::WindowOpenDisposition) { return false; }))
          .SetResultCallback(base::BindLambdaForTesting(
              [&](content::WebContents*, InfoBarResult result) {
                results.push_back(result);
              }))
          .SetAllowDuplicates(true)
          .Build());

  auto browser = CreateBrowserWindow();
  content::WebContents* contents = browser->AddTab();
  tabs::TabInterface* tab = browser->tab_strip_model().GetActiveTab();

  // Calling Hide(infobar) during a non-closing action forces close on return.
  infobars::InfoBar* infobar = nullptr;
  InfoBarShowParams params;
  params.cancel_button_callback = base::BindLambdaForTesting(
      [&](content::WebContents*) { manager()->Hide(infobar); });
  infobar = manager()->Show(tab, id, std::move(params));
  ASSERT_NE(nullptr, infobar);
  EXPECT_TRUE(infobar->delegate()->AsConfirmInfoBarDelegate()->Cancel());
  infobar->RemoveSelf();
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kCancelled, results[0]);

  // Spec callbacks for ExtraButtonPressed, Cancel, and InfoBarDismissed.
  results.clear();
  infobars::InfoBar* infobar2 = manager()->Show(tab, id);
  ASSERT_NE(nullptr, infobar2);
  EXPECT_FALSE(
      infobar2->delegate()->AsConfirmInfoBarDelegate()->ExtraButtonPressed());
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kExtraButtonPressed, results[0]);
  EXPECT_FALSE(infobar2->delegate()->AsConfirmInfoBarDelegate()->Cancel());
  infobar2->delegate()->InfoBarDismissed();
  infobar2->RemoveSelf();
  EXPECT_EQ(1u, results.size());

  // InfoBarShowParams callback overrides for Accept, ExtraButtonPressed, and
  // result_callback.
  bool param_ok_called = false;
  bool param_extra_called = false;
  std::vector<InfoBarResult> param_results;
  InfoBarShowParams action_override_params;
  action_override_params.ok_button_callback = base::BindLambdaForTesting(
      [&](content::WebContents*) { param_ok_called = true; });
  action_override_params.extra_button_callback = base::BindLambdaForTesting(
      [&](content::WebContents*) { param_extra_called = true; });
  action_override_params.result_callback = base::BindLambdaForTesting(
      [&](content::WebContents*, InfoBarResult result) {
        param_results.push_back(result);
      });
  infobars::InfoBar* override_infobar =
      manager()->Show(tab, id, std::move(action_override_params));
  ASSERT_NE(nullptr, override_infobar);
  EXPECT_FALSE(
      override_infobar->delegate()->AsConfirmInfoBarDelegate()->Accept());
  EXPECT_TRUE(param_ok_called);
  EXPECT_FALSE(override_infobar->delegate()
                   ->AsConfirmInfoBarDelegate()
                   ->ExtraButtonPressed());
  EXPECT_TRUE(param_extra_called);
  override_infobar->RemoveSelf();
  ASSERT_EQ(1u, param_results.size());
  EXPECT_EQ(InfoBarResult::kAccepted, param_results[0]);

  results.clear();
  infobars::InfoBar* infobar3 = manager()->Show(tab, id);
  ASSERT_NE(nullptr, infobar3);
  EXPECT_FALSE(infobar3->delegate()
                   ->AsConfirmInfoBarDelegate()
                   ->InlineSubstitutionLinkClicked(
                       0u, ui::mojom::WindowOpenDisposition::kCurrentTab));
  EXPECT_FALSE(infobar3->delegate()->LinkClicked(
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab));
  ContentInfoBarManager::FromWebContents(contents)->RemoveInfoBar(infobar3);
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kLinkClicked, results[0]);

  results.clear();
  InfoBarShowParams inline_params;
  inline_params.inline_link_callback = base::BindLambdaForTesting(
      [](content::WebContents*, size_t, ui::mojom::WindowOpenDisposition) {
        return true;
      });
  infobars::InfoBar* infobar4 =
      manager()->Show(tab, id, std::move(inline_params));
  ASSERT_NE(nullptr, infobar4);
  EXPECT_TRUE(infobar4->delegate()
                  ->AsConfirmInfoBarDelegate()
                  ->InlineSubstitutionLinkClicked(
                      0u, ui::mojom::WindowOpenDisposition::kCurrentTab));
  infobar4->RemoveSelf();
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kLinkClicked, results[0]);

  // Hiding inside a closing inline-link callback suppresses result reporting.
  results.clear();
  infobars::InfoBar* infobar5 = nullptr;
  InfoBarShowParams inline_hide_params;
  inline_hide_params.inline_link_callback = base::BindLambdaForTesting(
      [&](content::WebContents*, size_t, ui::mojom::WindowOpenDisposition) {
        manager()->Hide(infobar5);
        return true;
      });
  infobar5 = manager()->Show(tab, id, std::move(inline_hide_params));
  ASSERT_NE(nullptr, infobar5);
  EXPECT_TRUE(infobar5->delegate()
                  ->AsConfirmInfoBarDelegate()
                  ->InlineSubstitutionLinkClicked(
                      0u, ui::mojom::WindowOpenDisposition::kCurrentTab));
  infobar5->RemoveSelf();
  EXPECT_TRUE(results.empty());
}

TEST_F(BrowserInfoBarManagerUnitTest, GlobalShowFilterAndTabSwitching) {
  const auto global_id = InfoBarDelegate::TEST_INFOBAR;
  const auto unregistered_id = InfoBarDelegate::ALTERNATE_NAV_INFOBAR_DELEGATE;

  EXPECT_FALSE(manager()->IsActiveGlobally(unregistered_id));
  EXPECT_FALSE(manager()->ShowGlobally(unregistered_id));

  FakeBrowserWindow* active_browser_ptr = nullptr;
  manager()->Register(
      InfoBarSpec::Builder(global_id)
          .SetMessageText(u"Global message")
          .SetScope(InfoBarScope::kGlobal)
          .SetCloseOnAccept(false)
          .SetBrowserFilter(
              base::BindLambdaForTesting([](BrowserWindowInterface* bwi) {
                return bwi->GetType() ==
                       BrowserWindowInterface::Type::TYPE_NORMAL;
              }))
          .AddOkButton(u"OK",
                       base::BindLambdaForTesting([&](content::WebContents*) {
                         if (active_browser_ptr) {
                           active_browser_ptr->AddTab(/*foreground=*/true);
                           active_browser_ptr->ActivateTabAt(0);
                         }
                       }))
          .Build());

  EXPECT_FALSE(manager()->ShowGlobally(global_id));
  EXPECT_FALSE(manager()->IsActiveGlobally(global_id));

  auto popup_browser =
      CreateBrowserWindow(BrowserWindowInterface::Type::TYPE_POPUP);
  popup_browser->AddTab();
  EXPECT_FALSE(manager()->ShowGlobally(global_id));
  EXPECT_FALSE(manager()->IsActiveGlobally(global_id));

  auto browser = CreateBrowserWindow();
  content::WebContents* tab0 = browser->AddTab();

  ASSERT_TRUE(manager()->ShowGlobally(global_id));
  EXPECT_TRUE(manager()->IsActiveGlobally(global_id));
  EXPECT_FALSE(manager()->ShowGlobally(global_id));

  content::WebContents* popup_tab1 = popup_browser->AddTab(/*foreground=*/true);
  EXPECT_EQ(
      0u,
      ContentInfoBarManager::FromWebContents(popup_tab1)->infobars().size());

  browser->NotifyActiveTabChanged();
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab0)->infobars().size());

  // Round-trip tab switch mid-interaction keeps the infobar on the origin tab.
  active_browser_ptr = browser.get();
  infobars::InfoBar* tab0_infobar =
      ContentInfoBarManager::FromWebContents(tab0)->infobars()[0];
  EXPECT_FALSE(tab0_infobar->delegate()->AsConfirmInfoBarDelegate()->Accept());
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab0)->infobars().size());

  // Normal tab switch moves the global infobar to the newly activated tab.
  active_browser_ptr = nullptr;
  browser->ActivateTabAt(1);
  content::WebContents* tab1 = browser->tab_strip_model().GetWebContentsAt(1);
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(tab0)->infobars().size());
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab1)->infobars().size());
  manager()->Hide(global_id);
  EXPECT_FALSE(manager()->IsActiveGlobally(global_id));
}

TEST_F(BrowserInfoBarManagerUnitTest, GlobalCascadeCloseAndTeardown) {
  const auto global_id = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;

  manager()->Register(
      InfoBarSpec::Builder(global_id)
          .SetMessageText(u"Global")
          .SetScope(InfoBarScope::kGlobal)
          .AddOkButton(u"OK", base::DoNothing())
          .SetInlineLinkCallback(base::BindLambdaForTesting(
              [](content::WebContents*, size_t,
                 ui::mojom::WindowOpenDisposition) { return true; }))
          .SetResultCallback(base::BindLambdaForTesting(
              [&](content::WebContents*, InfoBarResult result) {
                results.push_back(result);
              }))
          .Build());

  auto browser1 = CreateBrowserWindow();
  content::WebContents* b1_tab0 = browser1->AddTab();
  auto browser2 = CreateBrowserWindow();
  content::WebContents* b2_tab0 = browser2->AddTab();

  // Removing in one live window cascades across windows and reports kIgnored.
  ASSERT_TRUE(manager()->ShowGlobally(global_id));
  ContentInfoBarManager::FromWebContents(b1_tab0)->RemoveInfoBar(
      ContentInfoBarManager::FromWebContents(b1_tab0)->infobars()[0]);
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(b1_tab0)->infobars().size());
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(b2_tab0)->infobars().size());
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kIgnored, results[0]);

  // Closing via Accept() hides across windows and reports kAccepted.
  results.clear();
  ASSERT_TRUE(manager()->ShowGlobally(global_id));
  infobars::InfoBar* b1_infobar =
      ContentInfoBarManager::FromWebContents(b1_tab0)->infobars()[0];
  EXPECT_TRUE(b1_infobar->delegate()->AsConfirmInfoBarDelegate()->Accept());
  b1_infobar->RemoveSelf();
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(b1_tab0)->infobars().size());
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(b2_tab0)->infobars().size());
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kAccepted, results[0]);

  // Closing via InlineSubstitutionLinkClicked() hides across windows.
  results.clear();
  ASSERT_TRUE(manager()->ShowGlobally(global_id));
  infobars::InfoBar* b2_infobar =
      ContentInfoBarManager::FromWebContents(b2_tab0)->infobars()[0];
  EXPECT_TRUE(b2_infobar->delegate()
                  ->AsConfirmInfoBarDelegate()
                  ->InlineSubstitutionLinkClicked(
                      0u, ui::mojom::WindowOpenDisposition::kCurrentTab));
  b2_infobar->RemoveSelf();
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(b1_tab0)->infobars().size());
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(b2_tab0)->infobars().size());
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kLinkClicked, results[0]);

  // Closing one window while another remains active reports only when the last
  // window closes.
  results.clear();
  ASSERT_TRUE(manager()->ShowGlobally(global_id));
  browser1->Close();
  EXPECT_TRUE(results.empty());
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(b2_tab0)->infobars().size());
  browser2->Close();
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kIgnored, results[0]);
  manager()->Hide(global_id);

  // Removal when TabInterface::GetBrowserWindowInterface() is null, when
  // !IsRenderFrameLive(), when ContentInfoBarManager is destroyed, and when
  // web_contents() is already detached during tab closure.
  auto browser3 = CreateBrowserWindow();
  content::WebContents* b3_tab0 =
      browser3->AddTab(/*foreground=*/true, /*render_frame_live=*/false);
  ASSERT_TRUE(manager()->ShowGlobally(global_id));
  ContentInfoBarManager::FromWebContents(b3_tab0)->RemoveAllInfoBars(false);
  manager()->Hide(global_id);

  content::WebContents* b3_tab1 = browser3->AddTab(/*foreground=*/true);
  ASSERT_TRUE(manager()->ShowGlobally(global_id));
  browser3->DetachDelegateBrowserWindow();
  ContentInfoBarManager::FromWebContents(b3_tab1)->RemoveAllInfoBars(false);
  // Exercise OnManagerWillBeDestroyed() cleanup for last_active_managers_.
  b3_tab1->RemoveUserData(ContentInfoBarManager::UserDataKey());
  manager()->Hide(global_id);

  auto browser4 = CreateBrowserWindow();
  content::WebContents* b4_tab0 = browser4->AddTab(/*foreground=*/true);
  ASSERT_TRUE(manager()->ShowGlobally(global_id));
  DetachedWebContentsActionObserver detached_observer(
      manager(), ContentInfoBarManager::FromWebContents(b4_tab0), global_id);
  browser4->Close(/*remove_infobars_before_closing_tabs=*/false);
}

TEST_F(BrowserInfoBarManagerUnitTest,
       PromotionalSpecsRespectPromotionsEnabledPref) {
  const auto promo_tab_id = InfoBarDelegate::TEST_INFOBAR;
  const auto promo_global_id =
      InfoBarDelegate::DEFAULT_BROWSER_INFOBAR_DELEGATE;
  const auto non_promo_tab_id = InfoBarDelegate::PAGE_INFO_INFOBAR_DELEGATE;

  manager()->Register(InfoBarSpec::Builder(promo_tab_id)
                          .SetMessageText(u"Promo Tab")
                          .SetScope(InfoBarScope::kTab)
                          .SetIsPromotional(true)
                          .SetAllowDuplicates(true)
                          .Build());
  manager()->Register(InfoBarSpec::Builder(promo_global_id)
                          .SetMessageText(u"Promo Global")
                          .SetScope(InfoBarScope::kGlobal)
                          .SetIsPromotional(true)
                          .Build());
  manager()->Register(InfoBarSpec::Builder(non_promo_tab_id)
                          .SetMessageText(u"Non-Promo Tab")
                          .SetScope(InfoBarScope::kTab)
                          .Build());

  auto browser = CreateBrowserWindow();
  content::WebContents* contents = browser->AddTab();
  tabs::TabInterface* tab = browser->tab_strip_model().GetActiveTab();
  auto* content_manager = ContentInfoBarManager::FromWebContents(contents);

  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  ASSERT_NE(nullptr, local_state);

  base::HistogramTester histogram_tester;

  // When promotions are disabled by policy/pref, promotional infobars are
  // suppressed across Show(), Replace(), and ShowGlobally(), while
  // non-promotional infobars still show.
  local_state->SetBoolean(prefs::kPromotionsEnabled, false);

  EXPECT_EQ(nullptr, manager()->Show(tab, promo_tab_id));
  EXPECT_FALSE(manager()->ShowGlobally(promo_global_id));
  EXPECT_EQ(0u, content_manager->infobars().size());
  histogram_tester.ExpectBucketCount("InfoBar.Centralized.SuppressedByPolicy",
                                     promo_tab_id, 1);
  histogram_tester.ExpectBucketCount("InfoBar.Centralized.SuppressedByPolicy",
                                     promo_global_id, 1);

  infobars::InfoBar* non_promo = manager()->Show(tab, non_promo_tab_id);
  ASSERT_NE(nullptr, non_promo);
  EXPECT_EQ(1u, content_manager->infobars().size());

  // Replacing a shown infobar with a promotional spec is also suppressed.
  EXPECT_EQ(nullptr, manager()->Replace(non_promo, promo_tab_id));
  EXPECT_EQ(1u, content_manager->infobars().size());
  EXPECT_EQ(non_promo_tab_id,
            content_manager->infobars()[0]->delegate()->GetIdentifier());
  histogram_tester.ExpectBucketCount("InfoBar.Centralized.SuppressedByPolicy",
                                     promo_tab_id, 2);

  // Re-enabling promotions allows promotional infobars to be shown and
  // replaced.
  local_state->SetBoolean(prefs::kPromotionsEnabled, true);

  infobars::InfoBar* replaced = manager()->Replace(non_promo, promo_tab_id);
  ASSERT_NE(nullptr, replaced);
  EXPECT_EQ(promo_tab_id, replaced->delegate()->GetIdentifier());

  EXPECT_NE(nullptr, manager()->Show(tab, promo_tab_id));
  EXPECT_TRUE(manager()->ShowGlobally(promo_global_id));
  EXPECT_EQ(3u, content_manager->infobars().size());
}

TEST_F(BrowserInfoBarManagerUnitTest, ShowAndHideForNonTabWebContents) {
  const auto id = InfoBarDelegate::COLLECTED_COOKIES_INFOBAR_DELEGATE;
  content::WebContents* callback_contents = nullptr;
  manager()->Register(
      InfoBarSpec::Builder(id)
          .SetMessageText(u"Reload needed")
          .SetScope(InfoBarScope::kTab)
          .AddOkButton(u"Reload",
                       base::BindLambdaForTesting([&](content::WebContents* c) {
                         callback_contents = c;
                       }))
          .Build());

  auto browser1 = CreateBrowserWindow();
  auto browser2 = CreateBrowserWindow();

  std::unique_ptr<content::WebContents> side_panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  ContentInfoBarManager::CreateForWebContents(side_panel_contents.get());
  ASSERT_EQ(nullptr, tabs::TabInterface::MaybeGetFromContents(
                         side_panel_contents.get()));
  webui::SetBrowserWindowInterface(side_panel_contents.get(),
                                   &browser1->window());

  auto* content_manager =
      ContentInfoBarManager::FromWebContents(side_panel_contents.get());
  base::HistogramTester histogram_tester;

  infobars::InfoBar* infobar = manager()->Show(side_panel_contents.get(), id);
  ASSERT_NE(nullptr, infobar);
  ASSERT_EQ(1u, content_manager->infobars().size());
  histogram_tester.ExpectBucketCount("InfoBar.Centralized.Show", id, 1);

  EXPECT_TRUE(infobar->delegate()->AsConfirmInfoBarDelegate()->Accept());
  content_manager->RemoveInfoBar(infobar);
  EXPECT_EQ(side_panel_contents.get(), callback_contents);
  histogram_tester.ExpectBucketCount("InfoBar.Centralized.Accept", id, 1);

  // Re-show and verify browser-filtered `Hide()` resolves the embedding
  // browser via `webui::GetBrowserWindowInterface()`.
  ASSERT_NE(nullptr, manager()->Show(side_panel_contents.get(), id));
  ASSERT_EQ(1u, content_manager->infobars().size());

  manager()->Hide(id,
                  base::BindLambdaForTesting([&](BrowserWindowInterface* b) {
                    return b == &browser2->window();
                  }));
  EXPECT_EQ(1u, content_manager->infobars().size());

  manager()->Hide(id,
                  base::BindLambdaForTesting([&](BrowserWindowInterface* b) {
                    return b == &browser1->window();
                  }));
  EXPECT_EQ(0u, content_manager->infobars().size());

  webui::SetBrowserWindowInterface(side_panel_contents.get(), nullptr);
}

TEST_F(BrowserInfoBarManagerUnitTest,
       PrepareForActiveTabChangePopulatesIncomingTabAndPreservesOrder) {
  EXPECT_EQ(nullptr, BrowserInfoBarManager::From(nullptr));

  constexpr auto lower_id = InfoBarDelegate::TEST_INFOBAR;
  constexpr auto higher_id = InfoBarDelegate::DEFAULT_BROWSER_INFOBAR_DELEGATE;
  static_assert(higher_id > lower_id);

  std::vector<InfoBarResult> results;
  auto record_result = base::BindLambdaForTesting(
      [&](content::WebContents*, InfoBarResult result) {
        results.push_back(result);
      });

  auto browser_filter =
      base::BindLambdaForTesting([](BrowserWindowInterface* bwi) {
        return bwi->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL;
      });

  manager()->Register(InfoBarSpec::Builder(higher_id)
                          .SetMessageText(u"First Global")
                          .SetScope(InfoBarScope::kGlobal)
                          .SetBrowserFilter(browser_filter)
                          .SetResultCallback(record_result)
                          .Build());
  manager()->Register(InfoBarSpec::Builder(lower_id)
                          .SetMessageText(u"Second Global")
                          .SetScope(InfoBarScope::kGlobal)
                          .SetBrowserFilter(browser_filter)
                          .SetResultCallback(record_result)
                          .Build());

  auto fake_browser = CreateBrowserWindow();
  content::WebContents* tab0 = fake_browser->AddTab(/*foreground=*/true);
  content::WebContents* tab1 = fake_browser->AddTab(/*foreground=*/false);

  manager()->PrepareForActiveTabChange(&fake_browser->window());
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(tab0)->infobars().size());

  ASSERT_TRUE(manager()->ShowGlobally(higher_id));
  ASSERT_TRUE(manager()->ShowGlobally(lower_id));

  auto* tab0_manager = ContentInfoBarManager::FromWebContents(tab0);
  auto* tab1_manager = ContentInfoBarManager::FromWebContents(tab1);
  ASSERT_EQ(2u, tab0_manager->infobars().size());
  EXPECT_EQ(higher_id, tab0_manager->infobars()[0]->GetIdentifier());
  EXPECT_EQ(lower_id, tab0_manager->infobars()[1]->GetIdentifier());
  EXPECT_EQ(0u, tab1_manager->infobars().size());

  // Mirror Browser::OnActiveTabChanged(): prepare before notifying.
  fake_browser->tab_strip_model().ActivateTabAt(1);
  manager()->PrepareForActiveTabChange(&fake_browser->window());

  ASSERT_EQ(2u, tab1_manager->infobars().size());
  infobars::InfoBar* tab1_first = tab1_manager->infobars()[0];
  infobars::InfoBar* tab1_second = tab1_manager->infobars()[1];
  EXPECT_EQ(higher_id, tab1_first->GetIdentifier());
  EXPECT_EQ(lower_id, tab1_second->GetIdentifier());
  EXPECT_EQ(2u, tab0_manager->infobars().size());

  fake_browser->NotifyActiveTabChanged();

  EXPECT_EQ(0u, tab0_manager->infobars().size());
  ASSERT_EQ(2u, tab1_manager->infobars().size());
  EXPECT_EQ(tab1_first, tab1_manager->infobars()[0]);
  EXPECT_EQ(tab1_second, tab1_manager->infobars()[1]);
  EXPECT_TRUE(results.empty());

  auto popup_browser =
      CreateBrowserWindow(BrowserWindowInterface::Type::TYPE_POPUP);
  std::unique_ptr<tabs::TabModel> detached =
      fake_browser->tab_strip_model().DetachTabAtForInsertion(1);
  popup_browser->tab_strip_model().AppendTab(std::move(detached),
                                             /*foreground=*/true);
  manager()->PrepareForActiveTabChange(&popup_browser->window());
  popup_browser->NotifyActiveTabChanged();
  EXPECT_EQ(0u, tab1_manager->infobars().size());
  EXPECT_TRUE(results.empty());

  manager()->Hide(higher_id);
  manager()->Hide(lower_id);
}

TEST_F(BrowserInfoBarManagerUnitTest,
       PrepareForActiveTabChangeHandlesReentrantHideDuringCreationOrAdd) {
  constexpr auto custom_view_hide_id = InfoBarDelegate::TEST_INFOBAR;
  constexpr auto observer_hide_id =
      InfoBarDelegate::DEFAULT_BROWSER_INFOBAR_DELEGATE;

  bool hide_in_custom_view = false;
  manager()->Register(
      InfoBarSpec::Builder(custom_view_hide_id)
          .SetMessageText(u"Hide In Custom View")
          .SetScope(InfoBarScope::kGlobal)
          .SetCustomViewCallback(base::BindLambdaForTesting(
              [&](content::WebContents*) -> std::unique_ptr<views::View> {
                if (hide_in_custom_view) {
                  manager()->Hide(custom_view_hide_id);
                }
                return nullptr;
              }))
          .Build());
  manager()->Register(InfoBarSpec::Builder(observer_hide_id)
                          .SetMessageText(u"Hide In Observer")
                          .SetScope(InfoBarScope::kGlobal)
                          .Build());

  auto fake_browser = CreateBrowserWindow();
  content::WebContents* tab0 = fake_browser->AddTab(/*foreground=*/true);
  content::WebContents* tab1 = fake_browser->AddTab(/*foreground=*/false);
  auto* tab0_manager = ContentInfoBarManager::FromWebContents(tab0);
  auto* tab1_manager = ContentInfoBarManager::FromWebContents(tab1);

  ASSERT_TRUE(manager()->ShowGlobally(custom_view_hide_id));
  ASSERT_TRUE(manager()->ShowGlobally(observer_hide_id));
  ASSERT_EQ(2u, tab0_manager->infobars().size());

  hide_in_custom_view = true;
  HideOnAddObserver hide_on_add(tab1_manager, manager(), observer_hide_id);

  fake_browser->tab_strip_model().ActivateTabAt(1);
  manager()->PrepareForActiveTabChange(&fake_browser->window());
  fake_browser->NotifyActiveTabChanged();

  EXPECT_EQ(0u, tab0_manager->infobars().size());
  EXPECT_EQ(0u, tab1_manager->infobars().size());
}

TEST_F(BrowserInfoBarManagerUnitTest,
       ShowGloballyHandlesReentrantHideInFilterOrObserver) {
  constexpr auto filter_hide_id = InfoBarDelegate::TEST_INFOBAR;
  constexpr auto observer_hide_id =
      InfoBarDelegate::DEFAULT_BROWSER_INFOBAR_DELEGATE;

  auto browser1 = CreateBrowserWindow();
  content::WebContents* tab1 = browser1->AddTab(/*foreground=*/true);
  auto browser2 = CreateBrowserWindow();
  content::WebContents* tab2 = browser2->AddTab(/*foreground=*/true);
  auto* tab1_manager = ContentInfoBarManager::FromWebContents(tab1);
  auto* tab2_manager = ContentInfoBarManager::FromWebContents(tab2);

  int filter_calls = 0;
  manager()->Register(InfoBarSpec::Builder(filter_hide_id)
                          .SetMessageText(u"Hide In Filter")
                          .SetScope(InfoBarScope::kGlobal)
                          .SetBrowserFilter(base::BindLambdaForTesting(
                              [&](BrowserWindowInterface*) {
                                if (++filter_calls == 2) {
                                  manager()->Hide(filter_hide_id);
                                }
                                return true;
                              }))
                          .Build());

  manager()->ShowGlobally(filter_hide_id);
  EXPECT_EQ(0u, tab1_manager->infobars().size());
  EXPECT_EQ(0u, tab2_manager->infobars().size());

  manager()->Register(InfoBarSpec::Builder(observer_hide_id)
                          .SetMessageText(u"Hide In Add Observer")
                          .SetScope(InfoBarScope::kGlobal)
                          .Build());
  HideOnAddObserver hide_on_add1(tab1_manager, manager(), observer_hide_id);
  HideOnAddObserver hide_on_add2(tab2_manager, manager(), observer_hide_id);

  EXPECT_FALSE(manager()->ShowGlobally(observer_hide_id));
  EXPECT_EQ(0u, tab1_manager->infobars().size());
  EXPECT_EQ(0u, tab2_manager->infobars().size());
}

TEST_F(BrowserInfoBarManagerUnitTest,
       WebContentsDestroyedMidActionReportsNullContents) {
  constexpr auto accept_id = InfoBarDelegate::TEST_INFOBAR;
  constexpr auto inline_link_id =
      InfoBarDelegate::DEFAULT_BROWSER_INFOBAR_DELEGATE;

  auto browser = CreateBrowserWindow();
  std::vector<std::pair<content::WebContents*, InfoBarResult>> calls;
  auto record = base::BindLambdaForTesting(
      [&](content::WebContents* contents, InfoBarResult result) {
        calls.emplace_back(contents, result);
      });

  manager()->Register(
      InfoBarSpec::Builder(accept_id)
          .SetMessageText(u"Close Tab On Accept")
          .AddOkButton(u"OK",
                       base::BindLambdaForTesting([&](content::WebContents*) {
                         browser->tab_strip_model().CloseAllTabs();
                       }))
          .SetResultCallback(record)
          .Build());
  manager()->Register(
      InfoBarSpec::Builder(inline_link_id)
          .SetMessageTextTemplate(u"Click $1")
          .SetSubstitutionsCallback(
              base::BindLambdaForTesting([](content::WebContents*) {
                return std::vector<MessageSubstitution>{MessageSubstitution(
                    u"here", /*is_link=*/true, std::nullopt)};
              }))
          .SetInlineLinkCallback(
              base::BindLambdaForTesting([&](content::WebContents*, size_t,
                                             ui::mojom::WindowOpenDisposition) {
                browser->tab_strip_model().CloseAllTabs();
                return true;
              }))
          .SetResultCallback(record)
          .Build());

  // Destroying WebContents inside a button action callback.
  browser->AddTab(/*foreground=*/true);
  infobars::InfoBar* accept_infobar =
      manager()->Show(browser->tab_strip_model().GetActiveTab(), accept_id);
  ASSERT_NE(nullptr, accept_infobar);
  EXPECT_FALSE(
      accept_infobar->delegate()->AsConfirmInfoBarDelegate()->Accept());

  ASSERT_EQ(1u, calls.size());
  EXPECT_EQ(nullptr, calls[0].first);
  EXPECT_EQ(InfoBarResult::kAccepted, calls[0].second);

  // Destroying WebContents inside an inline substitution link callback.
  browser->AddTab(/*foreground=*/true);
  infobars::InfoBar* link_infobar = manager()->Show(
      browser->tab_strip_model().GetActiveTab(), inline_link_id);
  ASSERT_NE(nullptr, link_infobar);
  EXPECT_FALSE(link_infobar->delegate()
                   ->AsConfirmInfoBarDelegate()
                   ->InlineSubstitutionLinkClicked(
                       0u, ui::mojom::WindowOpenDisposition::kCurrentTab));

  ASSERT_EQ(2u, calls.size());
  EXPECT_EQ(nullptr, calls[1].first);
  EXPECT_EQ(InfoBarResult::kLinkClicked, calls[1].second);
}

TEST_F(BrowserInfoBarManagerUnitTest,
       HideForWebContentsIgnoresNonRegistryInfoBar) {
  constexpr auto id = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(id)
                          .SetMessageText(u"Registry InfoBar")
                          .SetAllowDuplicates(true)
                          .Build());

  auto browser = CreateBrowserWindow();
  content::WebContents* contents = browser->AddTab(/*foreground=*/true);
  auto* content_manager = ContentInfoBarManager::FromWebContents(contents);

  infobars::InfoBar* legacy_infobar =
      content_manager->AddInfoBar(CreateConfirmInfoBar(
          ConfirmInfoBarCreationAllowlist::GetPassKeyForTesting(),
          std::make_unique<DummyConfirmDelegate>()));
  ASSERT_NE(nullptr, legacy_infobar);

  // Hiding by WebContents and identifier leaves untracked legacy infobars
  // untouched.
  manager()->Hide(contents, id);
  ASSERT_EQ(1u, content_manager->infobars().size());
  EXPECT_EQ(legacy_infobar, content_manager->infobars()[0]);

  // When a tracked registry infobar shares the same identifier, only the
  // tracked registry infobar is removed.
  infobars::InfoBar* registry_infobar = manager()->Show(contents, id);
  ASSERT_NE(nullptr, registry_infobar);
  ASSERT_EQ(2u, content_manager->infobars().size());

  manager()->Hide(contents, id);
  ASSERT_EQ(1u, content_manager->infobars().size());
  EXPECT_EQ(legacy_infobar, content_manager->infobars()[0]);
}

TEST_F(BrowserInfoBarManagerUnitTest,
       MultipleTabInfoBarsOnSameTabKeepObservingUntilLastRemoved) {
  constexpr auto first_id = InfoBarDelegate::TEST_INFOBAR;
  constexpr auto second_id = InfoBarDelegate::DEFAULT_BROWSER_INFOBAR_DELEGATE;

  manager()->Register(
      InfoBarSpec::Builder(first_id).SetMessageText(u"First").Build());
  manager()->Register(
      InfoBarSpec::Builder(second_id).SetMessageText(u"Second").Build());

  auto browser = CreateBrowserWindow();
  content::WebContents* contents = browser->AddTab(/*foreground=*/true);
  auto* content_manager = ContentInfoBarManager::FromWebContents(contents);

  infobars::InfoBar* first = manager()->Show(contents, first_id);
  infobars::InfoBar* second = manager()->Show(contents, second_id);
  ASSERT_NE(nullptr, first);
  ASSERT_NE(nullptr, second);
  ASSERT_EQ(2u, content_manager->infobars().size());

  // Removing the first infobar must keep observing the manager so external
  // removal of the second infobar is also observed and untracked.
  content_manager->RemoveInfoBar(first);
  ASSERT_EQ(1u, content_manager->infobars().size());
  content_manager->RemoveInfoBar(second);
  ASSERT_EQ(0u, content_manager->infobars().size());

  // If the manager had stopped observing after `first` left, `second` would
  // still be tracked as a dangling pointer and Hide(second_id) would UAF.
  manager()->Hide(second_id);
}

TEST_F(BrowserInfoBarManagerUnitTest,
       ShowForProfileFiltersAndSupportsConcurrentProfiles) {
  constexpr auto global_id = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(
      InfoBarSpec::Builder(global_id)
          .SetMessageText(u"Profile-scoped global")
          .SetScope(InfoBarScope::kGlobal)
          .SetBrowserFilter(
              base::BindRepeating([](BrowserWindowInterface* bwi) {
                return bwi->GetType() ==
                       BrowserWindowInterface::Type::TYPE_NORMAL;
              }))
          .Build());

  auto other_profile = std::make_unique<TestingProfile>();

  auto normal_a1 = CreateBrowserWindowForProfile(profile_.get());
  content::WebContents* tab_a1 = normal_a1->AddTab();
  auto popup_a = CreateBrowserWindowForProfile(
      profile_.get(), BrowserWindowInterface::Type::TYPE_POPUP);
  content::WebContents* tab_popup_a = popup_a->AddTab();
  auto normal_b1 = CreateBrowserWindowForProfile(other_profile.get());
  content::WebContents* tab_b1 = normal_b1->AddTab();

  ASSERT_TRUE(manager()->ShowForProfile(profile_.get(), global_id));
  // Duplicate ShowForProfile for the same profile returns false.
  EXPECT_FALSE(manager()->ShowForProfile(profile_.get(), global_id));

  // Matches normal browser for target profile, but not popup (spec filter) or
  // other profile.
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab_a1)->infobars().size());
  EXPECT_EQ(
      0u,
      ContentInfoBarManager::FromWebContents(tab_popup_a)->infobars().size());
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(tab_b1)->infobars().size());

  // Showing the same identifier for another profile succeeds concurrently
  // without colliding or hiding the first profile's infobar.
  ASSERT_TRUE(manager()->ShowForProfile(other_profile.get(), global_id));
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab_a1)->infobars().size());
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab_b1)->infobars().size());

  // Browsers created later inherit their own profile's active infobar.
  auto normal_a2 = CreateBrowserWindowForProfile(profile_.get());
  content::WebContents* tab_a2 = normal_a2->AddTab();
  auto normal_b2 = CreateBrowserWindowForProfile(other_profile.get());
  content::WebContents* tab_b2 = normal_b2->AddTab();
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab_a2)->infobars().size());
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab_b2)->infobars().size());

  // Profile-scoped Hide() removes only that profile's instances.
  manager()->Hide(profile_.get(), global_id);
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(tab_a1)->infobars().size());
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(tab_a2)->infobars().size());
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab_b1)->infobars().size());
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab_b2)->infobars().size());

  // Dismissing an instance in `other_profile` cascades across `other_profile`.
  infobars::InfoBar* b1_infobar =
      ContentInfoBarManager::FromWebContents(tab_b1)->infobars()[0];
  b1_infobar->delegate()->InfoBarDismissed();
  b1_infobar->RemoveSelf();
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(tab_b1)->infobars().size());
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(tab_b2)->infobars().size());
}

TEST_F(BrowserInfoBarManagerUnitTest,
       ShowForProfileEvictsContextOnProfileDestroyed) {
  constexpr auto global_id = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(global_id)
                          .SetMessageText(u"Profile-scoped global")
                          .SetScope(InfoBarScope::kGlobal)
                          .Build());

  auto ephemeral_profile = std::make_unique<TestingProfile>();
  auto ephemeral_browser =
      CreateBrowserWindowForProfile(ephemeral_profile.get());
  content::WebContents* ephemeral_tab = ephemeral_browser->AddTab();

  auto other_browser = CreateBrowserWindowForProfile(profile_.get());
  content::WebContents* other_tab = other_browser->AddTab();

  auto callback_destroyed = std::make_shared<bool>(false);
  auto destroy_sentinel =
      std::make_shared<base::ScopedClosureRunner>(base::BindLambdaForTesting(
          [callback_destroyed]() { *callback_destroyed = true; }));
  InfoBarShowParams params;
  params.ok_button_callback =
      base::BindLambdaForTesting([destroy_sentinel](content::WebContents*) {});

  ASSERT_TRUE(manager()->ShowForProfile(ephemeral_profile.get(), global_id,
                                        std::move(params)));
  destroy_sentinel.reset();
  EXPECT_FALSE(*callback_destroyed);
  EXPECT_EQ(
      1u,
      ContentInfoBarManager::FromWebContents(ephemeral_tab)->infobars().size());
  EXPECT_EQ(
      0u, ContentInfoBarManager::FromWebContents(other_tab)->infobars().size());

  // Closing the browser alone leaves the armed GlobalInfoBarContext (and its
  // ok_button_callback) alive for future windows of that profile.
  ephemeral_browser.reset();
  EXPECT_FALSE(*callback_destroyed);

  // Destroying the target profile must evict the GlobalInfoBarContext
  // (releasing its callbacks) and never leak to other profiles.
  ephemeral_profile.reset();
  EXPECT_TRUE(*callback_destroyed);

  auto later_other_browser = CreateBrowserWindowForProfile(profile_.get());
  content::WebContents* later_other_tab = later_other_browser->AddTab();
  EXPECT_EQ(0u, ContentInfoBarManager::FromWebContents(later_other_tab)
                    ->infobars()
                    .size());
}

TEST_F(BrowserInfoBarManagerUnitTest,
       HideForProfileHidesOnlyMatchingTabScopedInstances) {
  constexpr auto tab_id = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(
      InfoBarSpec::Builder(tab_id).SetMessageText(u"Tab-scoped").Build());

  auto other_profile = std::make_unique<TestingProfile>();
  auto browser_a = CreateBrowserWindowForProfile(profile_.get());
  content::WebContents* tab_a = browser_a->AddTab();
  auto browser_b = CreateBrowserWindowForProfile(other_profile.get());
  content::WebContents* tab_b = browser_b->AddTab();

  ASSERT_NE(nullptr, manager()->Show(tab_a, tab_id));
  ASSERT_NE(nullptr, manager()->Show(tab_b, tab_id));

  manager()->Hide(profile_.get(), tab_id);
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(tab_a)->infobars().size());
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab_b)->infobars().size());
}

TEST_F(BrowserInfoBarManagerUnitTest,
       ShowForProfileReturnsFalseWhenProfileShutdownStarted) {
  constexpr auto global_id = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(global_id)
                          .SetMessageText(u"Profile-scoped global")
                          .SetScope(InfoBarScope::kGlobal)
                          .Build());

  auto shutting_down_profile = std::make_unique<TestingProfile>();
  auto browser = CreateBrowserWindowForProfile(shutting_down_profile.get());
  content::WebContents* tab = browser->AddTab();

  shutting_down_profile->NotifyWillBeDestroyed();
  ASSERT_TRUE(shutting_down_profile->ShutdownStarted());

  EXPECT_FALSE(
      manager()->ShowForProfile(shutting_down_profile.get(), global_id));
  EXPECT_EQ(0u, ContentInfoBarManager::FromWebContents(tab)->infobars().size());
}

TEST_F(BrowserInfoBarManagerUnitTest,
       ShowGloballyAndShowForProfileAreMutuallyExclusiveForSameIdentifier) {
  constexpr auto global_id = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(global_id)
                          .SetMessageText(u"Actionable global")
                          .SetScope(InfoBarScope::kGlobal)
                          .AddOkButton(u"OK", base::DoNothing())
                          .Build());

  auto profile_b = std::make_unique<TestingProfile>();
  auto browser_a1 = CreateBrowserWindowForProfile(profile_.get());
  content::WebContents* tab_a1 = browser_a1->AddTab();
  auto browser_a2 = CreateBrowserWindowForProfile(profile_.get());
  content::WebContents* tab_a2 = browser_a2->AddTab();
  auto browser_b = CreateBrowserWindowForProfile(profile_b.get());
  content::WebContents* tab_b = browser_b->AddTab();

  // While profile-scoped is active, process-wide ShowGlobally() is rejected.
  ASSERT_TRUE(manager()->ShowForProfile(profile_.get(), global_id));
  EXPECT_FALSE(manager()->IsActiveGlobally(global_id));
  EXPECT_FALSE(manager()->ShowGlobally(global_id));

  // A second profile can still show the same identifier concurrently.
  ASSERT_TRUE(manager()->ShowForProfile(profile_b.get(), global_id));
  EXPECT_FALSE(manager()->IsActiveGlobally(global_id));

  // Accepting `profile_`'s infobar on `tab_a1` hides `tab_a2` via
  // `on_global_close` without dismissing `profile_b`'s instance.
  auto* manager_a1 = ContentInfoBarManager::FromWebContents(tab_a1);
  ASSERT_EQ(1u, manager_a1->infobars().size());
  infobars::InfoBar* infobar_a1 = manager_a1->infobars()[0];
  ASSERT_TRUE(infobar_a1->delegate()->AsConfirmInfoBarDelegate()->Accept());
  infobar_a1->RemoveSelf();

  EXPECT_EQ(0u, manager_a1->infobars().size());
  EXPECT_EQ(0u,
            ContentInfoBarManager::FromWebContents(tab_a2)->infobars().size());
  EXPECT_EQ(1u,
            ContentInfoBarManager::FromWebContents(tab_b)->infobars().size());

  // Once all profile-scoped instances are hidden, ShowGlobally() succeeds and
  // blocks ShowForProfile() for the same identifier.
  manager()->Hide(profile_b.get(), global_id);
  ASSERT_TRUE(manager()->ShowGlobally(global_id));
  EXPECT_TRUE(manager()->IsActiveGlobally(global_id));
  EXPECT_FALSE(manager()->ShowForProfile(profile_.get(), global_id));
  EXPECT_FALSE(manager()->ShowForProfile(profile_b.get(), global_id));
}

}  // namespace infobars

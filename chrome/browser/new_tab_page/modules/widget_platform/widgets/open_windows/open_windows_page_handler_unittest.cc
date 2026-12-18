// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/open_windows/open_windows_page_handler.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/tab_list/mock_tab_list_interface.h"  // nogncheck
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/mock_tab_interface.h"  // nogncheck
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#else
#include "chrome/browser/ui/tabs/tab_list_bridge.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/window_metadata/window_metadata_controller.h"
#endif

namespace {

using OpenWindow = OpenWindowPageHandler::OpenWindow;
using testing::ElementsAre;
using testing::IsEmpty;
using testing::NiceMock;
using testing::Return;

class TestBrowserCollection : public BrowserCollection {
 public:
  TestBrowserCollection() = default;
  ~TestBrowserCollection() override = default;

  bool IsEmpty() const override { return activation_order_.empty(); }
  size_t GetSize() const override { return activation_order_.size(); }

  BrowserVector GetBrowsers(Order order) override {
    return order == Order::kActivation ? activation_order_ : creation_order_;
  }

  void AddBrowser(BrowserWindowInterface* browser) {
    creation_order_.push_back(browser);
    activation_order_.insert(activation_order_.begin(), browser);
  }

  void Clear() {
    creation_order_.clear();
    activation_order_.clear();
  }

 private:
  BrowserVector creation_order_;
  BrowserVector activation_order_;
};

// Test helper representing a browser window across Desktop platforms.
class FakeBrowserWindow {
 public:
  explicit FakeBrowserWindow(TestingProfile* profile,
                             const std::string& user_title = "",
                             BrowserWindowInterface::Type type =
                                 BrowserWindowInterface::Type::TYPE_NORMAL,
                             bool delete_scheduled = false)
      : profile_(profile)
#if BUILDFLAG(IS_ANDROID)
        ,
        tab_list_registration_(
            browser_window_interface_.GetUnownedUserDataHost(),
            tab_list_)
#endif
  {
    ON_CALL(browser_window_interface_, GetProfile())
        .WillByDefault(Return(profile_));
    ON_CALL(std::as_const(browser_window_interface_), GetProfile())
        .WillByDefault(Return(profile_));
    ON_CALL(browser_window_interface_, GetType()).WillByDefault(Return(type));
    ON_CALL(browser_window_interface_, IsDeleteScheduled())
        .WillByDefault(Return(delete_scheduled));

#if BUILDFLAG(IS_ANDROID)
    ON_CALL(tab_list_, GetTabCount()).WillByDefault([this]() {
      return static_cast<int>(tabs_.size());
    });
    ON_CALL(tab_list_, GetActiveTab())
        .WillByDefault([this]() -> tabs::TabInterface* {
          if (active_index_ < 0 ||
              active_index_ >= static_cast<int>(tabs_.size())) {
            return nullptr;
          }
          return tabs_[active_index_].tab.get();
        });
    ON_CALL(tab_list_, ListTabGroups()).WillByDefault([this]() {
      return groups_;
    });
#else
    delegate_.SetBrowserWindowInterface(&browser_window_interface_);
    tab_strip_model_ = std::make_unique<TabStripModel>(&delegate_, profile_);
    ON_CALL(browser_window_interface_, GetTabStripModel())
        .WillByDefault(Return(tab_strip_model_.get()));
    ON_CALL(std::as_const(browser_window_interface_), GetTabStripModel())
        .WillByDefault(Return(tab_strip_model_.get()));

    tab_list_bridge_ = std::make_unique<TabListBridge>(
        *tab_strip_model_, browser_window_interface_.GetUnownedUserDataHost());
    window_metadata_controller_ = std::make_unique<WindowMetadataController>(
        browser_window_interface_, user_title);
#endif
  }

  ~FakeBrowserWindow() {
#if !BUILDFLAG(IS_ANDROID)
    tab_strip_model_->CloseAllTabs();
#endif
  }

  content::WebContents* AppendTab(const std::u16string& title,
                                  bool foreground = true) {
    auto web_contents = CreateCommittedWebContents(title);
    content::WebContents* raw_contents = web_contents.get();
#if BUILDFLAG(IS_ANDROID)
    auto mock_tab = std::make_unique<tabs::MockTabInterface>();
    ON_CALL(*mock_tab, GetContents()).WillByDefault(Return(raw_contents));

    const int index = static_cast<int>(tabs_.size());
    tabs_.push_back({std::move(web_contents), std::move(mock_tab)});
    if (foreground || active_index_ < 0) {
      active_index_ = index;
    }
#else
    auto tab_model = std::make_unique<tabs::TabModel>(std::move(web_contents),
                                                      tab_strip_model_.get());
    tab_strip_model_->AppendTab(std::move(tab_model), foreground);
#endif
    return raw_contents;
  }

  void AddTabToNewGroup(int tab_index) {
#if BUILDFLAG(IS_ANDROID)
    groups_.push_back(tab_groups::TabGroupId::GenerateNew());
#else
    tab_strip_model_->AddToNewGroup({tab_index});
#endif
  }

  BrowserWindowInterface* browser_window_interface() {
    return &browser_window_interface_;
  }

 private:
  std::unique_ptr<content::WebContents> CreateCommittedWebContents(
      const std::u16string& title) {
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
    content::WebContentsTester::For(web_contents.get())
        ->NavigateAndCommit(GURL("https://example.com"));
    web_contents->UpdateTitleForEntry(
        web_contents->GetController().GetLastCommittedEntry(), title);
    return web_contents;
  }

  raw_ptr<TestingProfile> profile_;
  NiceMock<MockBrowserWindowInterface> browser_window_interface_;
#if BUILDFLAG(IS_ANDROID)
  struct FakeTab {
    std::unique_ptr<content::WebContents> contents;
    std::unique_ptr<tabs::MockTabInterface> tab;
  };

  NiceMock<MockTabListInterface> tab_list_;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration_;
  std::vector<FakeTab> tabs_;
  std::vector<tab_groups::TabGroupId> groups_;
  int active_index_ = -1;
#else
  TestTabStripModelDelegate delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  std::unique_ptr<TabListBridge> tab_list_bridge_;
  std::unique_ptr<WindowMetadataController> window_metadata_controller_;
#endif
};

class OpenWindowsPageHandlerTest : public testing::Test {
 public:
  void SetUp() override {
    handler_ = std::make_unique<OpenWindowPageHandler>(
        remote_.BindNewPipeAndPassReceiver(), &collection_,
        base::BindRepeating(&OpenWindowsPageHandlerTest::GetCurrentBrowser,
                            base::Unretained(this)),
        &profile_);
  }

  FakeBrowserWindow* CreateWindow(const std::string& user_title = "",
                                  BrowserWindowInterface::Type type =
                                      BrowserWindowInterface::Type::TYPE_NORMAL,
                                  bool delete_scheduled = false) {
    windows_.push_back(std::make_unique<FakeBrowserWindow>(
        &profile_, user_title, type, delete_scheduled));
    return windows_.back().get();
  }

  void TearDown() override {
    handler_.reset();
    remote_.reset();
    current_browser_ = nullptr;
    collection_.Clear();
    windows_.clear();
  }

  void set_current_browser(BrowserWindowInterface* browser) {
    current_browser_ = browser;
  }
  BrowserWindowInterface* GetCurrentBrowser() { return current_browser_; }
  TestBrowserCollection& collection() { return collection_; }
  OpenWindowPageHandler& handler() { return *handler_; }
  TestingProfile* profile() { return &profile_; }

 private:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
#if !BUILDFLAG(IS_ANDROID)
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
#endif
  std::vector<std::unique_ptr<FakeBrowserWindow>> windows_;
  TestBrowserCollection collection_;
  raw_ptr<BrowserWindowInterface> current_browser_ = nullptr;
  mojo::Remote<ntp::open_windows::mojom::PageHandler> remote_;
  std::unique_ptr<OpenWindowPageHandler> handler_;
};

TEST_F(OpenWindowsPageHandlerTest,
       GetOpenWindows_OrdersCurrentWindowFirstThenByActivation) {
  FakeBrowserWindow* oldest = CreateWindow();
  oldest->AppendTab(u"Iceland trip");

  FakeBrowserWindow* current = CreateWindow();
  current->AppendTab(u"New Tab");
  current->AppendTab(u"Docs");
  current->AddTabToNewGroup(0);

  FakeBrowserWindow* newest = CreateWindow();
  newest->AppendTab(u"Mail");
  newest->AppendTab(u"Calendar");
  newest->AppendTab(u"Drive");
  newest->AddTabToNewGroup(0);
  newest->AddTabToNewGroup(1);

  // Activation order becomes: newest, current, oldest.
  collection().AddBrowser(oldest->browser_window_interface());
  collection().AddBrowser(current->browser_window_interface());
  collection().AddBrowser(newest->browser_window_interface());

  set_current_browser(current->browser_window_interface());

  EXPECT_THAT(handler().GetOpenWindows(), ElementsAre(
                                              OpenWindow{
                                                  .title = "This window",
                                                  .tab_count = 2,
                                                  .group_count = 1,
                                                  .is_current = true,
                                              },
                                              OpenWindow{
                                                  .title = "Drive",
                                                  .tab_count = 3,
                                                  .group_count = 2,
                                                  .is_current = false,
                                              },
                                              OpenWindow{
                                                  .title = "Iceland trip",
                                                  .tab_count = 1,
                                                  .group_count = 0,
                                                  .is_current = false,
                                              }));
}

TEST_F(OpenWindowsPageHandlerTest,
       GetOpenWindows_FiltersNonNormalClosingAndEmptyWindows) {
  FakeBrowserWindow* normal = CreateWindow();
  normal->AppendTab(u"Normal");

  FakeBrowserWindow* popup =
      CreateWindow("", BrowserWindowInterface::Type::TYPE_POPUP);
  popup->AppendTab(u"Popup");

  FakeBrowserWindow* closing = CreateWindow(
      "", BrowserWindowInterface::Type::TYPE_NORMAL, /*delete_scheduled=*/true);
  closing->AppendTab(u"Closing");

  FakeBrowserWindow* empty = CreateWindow();

  collection().AddBrowser(normal->browser_window_interface());
  collection().AddBrowser(popup->browser_window_interface());
  collection().AddBrowser(closing->browser_window_interface());
  collection().AddBrowser(empty->browser_window_interface());

  set_current_browser(normal->browser_window_interface());

  EXPECT_THAT(handler().GetOpenWindows(), ElementsAre(OpenWindow{
                                              .title = "This window",
                                              .tab_count = 1,
                                              .group_count = 0,
                                              .is_current = true,
                                          }));
}

TEST_F(OpenWindowsPageHandlerTest,
       GetOpenWindows_NullBrowserCollectionReturnsEmpty) {
  mojo::Remote<ntp::open_windows::mojom::PageHandler> remote;
  OpenWindowPageHandler null_collection_handler(
      remote.BindNewPipeAndPassReceiver(), /*browser_collection=*/nullptr,
      OpenWindowPageHandler::BrowserWindowGetter(), profile());

  EXPECT_THAT(null_collection_handler.GetOpenWindows(), IsEmpty());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(OpenWindowsPageHandlerTest, UsesDesktopUserTitleOverActiveTabTitle) {
  FakeBrowserWindow* current_named =
      CreateWindow(/*user_title=*/"Current Name");
  current_named->AppendTab(u"New Tab");

  FakeBrowserWindow* named = CreateWindow(/*user_title=*/"Q4 Roadmap");
  named->AppendTab(u"Docs");

  FakeBrowserWindow* unnamed = CreateWindow();
  unnamed->AppendTab(u"Iceland trip");

  collection().AddBrowser(unnamed->browser_window_interface());
  collection().AddBrowser(named->browser_window_interface());
  collection().AddBrowser(current_named->browser_window_interface());

  set_current_browser(current_named->browser_window_interface());

  EXPECT_THAT(handler().GetOpenWindows(), ElementsAre(
                                              OpenWindow{
                                                  .title = "This window",
                                                  .tab_count = 1,
                                                  .group_count = 0,
                                                  .is_current = true,
                                              },
                                              OpenWindow{
                                                  .title = "Q4 Roadmap",
                                                  .tab_count = 1,
                                                  .group_count = 0,
                                                  .is_current = false,
                                              },
                                              OpenWindow{
                                                  .title = "Iceland trip",
                                                  .tab_count = 1,
                                                  .group_count = 0,
                                                  .is_current = false,
                                              }));
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

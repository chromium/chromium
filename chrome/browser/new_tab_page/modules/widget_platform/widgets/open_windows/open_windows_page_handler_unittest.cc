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
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/test/base/testing_profile.h"
#include "components/sessions/core/session_id.h"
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
#include "base/observer_list.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"  // nogncheck
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface_observer.h"
#include "chrome/browser/tab_list/tab_removed_reason.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/mock_tab_interface.h"  // nogncheck
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#else
#include "chrome/browser/ui/tabs/tab_enums.h"  // nogncheck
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
using testing::ReturnRef;

class TestBrowserCollection : public BrowserCollection {
 public:
  TestBrowserCollection() = default;
  ~TestBrowserCollection() override = default;

  bool IsEmpty() const override { return activation_order_.empty(); }
  size_t GetSize() const override { return activation_order_.size(); }

  BrowserVector GetBrowsers(Order order) override {
    return order == Order::kActivation ? activation_order_ : creation_order_;
  }

  void AddBrowser(BrowserWindowInterface* browser, bool notify = false) {
    creation_order_.push_back(browser);
    activation_order_.insert(activation_order_.begin(), browser);
    if (notify) {
      for (auto& observer : observers()) {
        observer.OnBrowserCreated(browser);
      }
    }
  }

  void ActivateBrowser(BrowserWindowInterface* browser) {
    std::erase(activation_order_, browser);
    activation_order_.insert(activation_order_.begin(), browser);
    for (auto& observer : observers()) {
      observer.OnBrowserActivated(browser);
    }
  }

  void CloseBrowser(BrowserWindowInterface* browser) {
    std::erase(creation_order_, browser);
    std::erase(activation_order_, browser);
    for (auto& observer : observers()) {
      observer.OnBrowserClosed(browser);
    }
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
    ON_CALL(browser_window_interface_, GetSessionID())
        .WillByDefault(ReturnRef(session_id_));
    ON_CALL(browser_window_interface_, GetType()).WillByDefault(Return(type));
    ON_CALL(browser_window_interface_, IsDeleteScheduled())
        .WillByDefault(Return(delete_scheduled));

#if BUILDFLAG(IS_ANDROID)
    ON_CALL(tab_list_, AddTabListInterfaceObserver(testing::_))
        .WillByDefault([this](TabListInterfaceObserver* observer) {
          observers_.AddObserver(observer);
        });
    ON_CALL(tab_list_, RemoveTabListInterfaceObserver(testing::_))
        .WillByDefault([this](TabListInterfaceObserver* observer) {
          observers_.RemoveObserver(observer);
        });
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
    tabs::TabInterface* raw_tab = mock_tab.get();
    ON_CALL(*mock_tab, GetContents()).WillByDefault(Return(raw_contents));

    const int index = static_cast<int>(tabs_.size());
    tabs_.push_back({std::move(web_contents), std::move(mock_tab)});
    if (foreground || active_index_ < 0) {
      active_index_ = index;
    }

    for (auto& observer : observers_) {
      observer.OnTabAdded(tab_list_, raw_tab, index);
    }
#else
    auto tab_model = std::make_unique<tabs::TabModel>(std::move(web_contents),
                                                      tab_strip_model_.get());
    tab_strip_model_->AppendTab(std::move(tab_model), foreground);
#endif
    return raw_contents;
  }

  void ActivateTabAt(int index) {
#if BUILDFLAG(IS_ANDROID)
    active_index_ = index;
    tabs::TabInterface* tab = tabs_[index].tab.get();
    for (auto& observer : observers_) {
      observer.OnActiveTabChanged(tab_list_, tab);
    }
#else
    tab_strip_model_->ActivateTabAt(index);
#endif
  }

  void RenameTabAt(int index, const std::u16string& new_title) {
#if BUILDFLAG(IS_ANDROID)
    content::WebContents* web_contents = tabs_[index].contents.get();
#else
    content::WebContents* web_contents =
        tab_strip_model_->GetWebContentsAt(index);
#endif
    web_contents->UpdateTitleForEntry(
        web_contents->GetController().GetLastCommittedEntry(), new_title);
  }

  void ReplaceWebContentsAt(int index, const std::u16string& new_title) {
    auto new_contents = CreateCommittedWebContents(new_title);
#if BUILDFLAG(IS_ANDROID)
    content::WebContents* old_raw = tabs_[index].contents.get();
    content::WebContents* new_raw = new_contents.get();
    auto old_contents =
        std::exchange(tabs_[index].contents, std::move(new_contents));
    ON_CALL(*tabs_[index].tab, GetContents()).WillByDefault(Return(new_raw));
    tabs::TabInterface* raw_tab = tabs_[index].tab.get();
    for (auto& observer : observers_) {
      observer.OnWebContentsReplaced(tab_list_, raw_tab, old_raw, new_raw);
    }
#else
    tab_strip_model_->DiscardWebContents(
        tab_strip_model_->GetWebContentsAt(index), std::move(new_contents));
#endif
  }

  void RemoveTabAt(int index) {
#if BUILDFLAG(IS_ANDROID)
    auto removed = std::move(tabs_[index]);
    tabs_.erase(tabs_.begin() + index);
    if (tabs_.empty()) {
      active_index_ = -1;
    } else if (active_index_ >= static_cast<int>(tabs_.size())) {
      active_index_ = static_cast<int>(tabs_.size()) - 1;
    }
    for (auto& observer : observers_) {
      observer.OnTabRemoved(tab_list_, removed.tab.get(),
                            TabRemovedReason::kDeleted);
    }
#else
    tab_strip_model_->CloseWebContentsAt(index, TabCloseTypes::CLOSE_NONE);
#endif
  }

  void AddTabToNewGroup(int tab_index) {
#if BUILDFLAG(IS_ANDROID)
    groups_.push_back(tab_groups::TabGroupId::GenerateNew());
#else
    tab_strip_model_->AddToNewGroup({tab_index});
#endif
  }

  void RemoveTabFromGroup(int tab_index) {
#if BUILDFLAG(IS_ANDROID)
    if (!groups_.empty()) {
      groups_.pop_back();
    }
#else
    tab_strip_model_->RemoveFromGroup({tab_index});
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
  SessionID session_id_ = SessionID::InvalidValue();
  NiceMock<MockBrowserWindowInterface> browser_window_interface_;
#if BUILDFLAG(IS_ANDROID)
  struct FakeTab {
    std::unique_ptr<content::WebContents> contents;
    std::unique_ptr<tabs::MockTabInterface> tab;
  };

  NiceMock<MockTabListInterface> tab_list_;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration_;
  base::ObserverList<TabListInterfaceObserver> observers_;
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
        &profile_, /*web_contents=*/nullptr,
        base::BindRepeating(&OpenWindowsPageHandlerTest::OnWindowsChanged,
                            base::Unretained(this)));
  }

  FakeBrowserWindow* CreateWindow(const std::string& user_title = "",
                                  BrowserWindowInterface::Type type =
                                      BrowserWindowInterface::Type::TYPE_NORMAL,
                                  bool delete_scheduled = false) {
    windows_.push_back(std::make_unique<FakeBrowserWindow>(
        &profile_, user_title, type, delete_scheduled));
    return windows_.back().get();
  }

  void CreateHandler(BrowserCollection* collection,
                     BrowserWindowInterface* current_browser,
                     content::WebContents* web_contents = nullptr) {
    current_browser_ = current_browser;
    last_pushed_windows_.clear();
    push_count_ = 0;
    remote_.reset();
    handler_ = std::make_unique<OpenWindowPageHandler>(
        remote_.BindNewPipeAndPassReceiver(), collection,
        base::BindRepeating(&OpenWindowsPageHandlerTest::GetCurrentBrowser,
                            base::Unretained(this)),
        &profile_, web_contents,
        base::BindRepeating(&OpenWindowsPageHandlerTest::OnWindowsChanged,
                            base::Unretained(this)));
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
  TestingProfile* profile() { return &profile_; }
  TestBrowserCollection& collection() { return collection_; }
  OpenWindowPageHandler& handler() { return *handler_; }
  const std::vector<OpenWindow>& last_pushed_windows() const {
    return last_pushed_windows_;
  }
  int push_count() const { return push_count_; }

 private:
  void OnWindowsChanged(std::vector<OpenWindow> windows) {
    ++push_count_;
    last_pushed_windows_ = std::move(windows);
  }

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
  std::vector<OpenWindow> last_pushed_windows_;
  int push_count_ = 0;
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
      OpenWindowPageHandler::BrowserWindowGetter(), profile(),
      /*web_contents=*/nullptr);

  EXPECT_THAT(null_collection_handler.GetOpenWindows(), IsEmpty());
}

TEST_F(OpenWindowsPageHandlerTest, ObservesBrowserCreateActivateAndClose) {
  FakeBrowserWindow* current = CreateWindow();
  current->AppendTab(u"New Tab");
  collection().AddBrowser(current->browser_window_interface());

  CreateHandler(&collection(), current->browser_window_interface());
  EXPECT_THAT(last_pushed_windows(), IsEmpty());

  // Opening new windows pushes updates immediately.
  FakeBrowserWindow* second = CreateWindow();
  second->AppendTab(u"Second");
  collection().AddBrowser(second->browser_window_interface(), /*notify=*/true);

  ASSERT_EQ(2u, last_pushed_windows().size());
  EXPECT_EQ("Second", last_pushed_windows()[1].title);

  FakeBrowserWindow* third = CreateWindow();
  third->AppendTab(u"Third");
  collection().AddBrowser(third->browser_window_interface(), /*notify=*/true);

  ASSERT_EQ(3u, last_pushed_windows().size());
  EXPECT_EQ("Third", last_pushed_windows()[1].title);
  EXPECT_EQ("Second", last_pushed_windows()[2].title);

  // Activating `second` moves it ahead of `third`.
  collection().ActivateBrowser(second->browser_window_interface());

  ASSERT_EQ(3u, last_pushed_windows().size());
  EXPECT_EQ("Second", last_pushed_windows()[1].title);
  EXPECT_EQ("Third", last_pushed_windows()[2].title);

  // Closing `second` removes it from the list.
  collection().CloseBrowser(second->browser_window_interface());

  ASSERT_EQ(2u, last_pushed_windows().size());
  EXPECT_EQ("Third", last_pushed_windows()[1].title);
}

TEST_F(OpenWindowsPageHandlerTest,
       ObservesTabAddRemoveActivateTitleAndWebContentsReplace) {
  FakeBrowserWindow* current = CreateWindow();
  current->AppendTab(u"New Tab");

  FakeBrowserWindow* other = CreateWindow();
  other->AppendTab(u"First");

  collection().AddBrowser(other->browser_window_interface());
  collection().AddBrowser(current->browser_window_interface());

  CreateHandler(&collection(), current->browser_window_interface());

  // Adding a foreground tab increases tab count and updates active title.
  other->AppendTab(u"Second", /*foreground=*/true);
  ASSERT_EQ(2u, last_pushed_windows().size());
  EXPECT_EQ("Second", last_pushed_windows()[1].title);
  EXPECT_EQ(2, last_pushed_windows()[1].tab_count);

  // Switching active tab updates the title without changing count.
  other->ActivateTabAt(0);
  ASSERT_EQ(2u, last_pushed_windows().size());
  EXPECT_EQ("First", last_pushed_windows()[1].title);
  EXPECT_EQ(2, last_pushed_windows()[1].tab_count);

  // Renaming the active tab pushes a title update via `TitleWasSet`.
  other->RenameTabAt(0, u"Renamed First");
  ASSERT_EQ(2u, last_pushed_windows().size());
  EXPECT_EQ("Renamed First", last_pushed_windows()[1].title);

  // Replacing the active tab's WebContents updates title and continues
  // observing title changes on the new WebContents.
  other->ReplaceWebContentsAt(0, u"Replaced Tab");
  ASSERT_EQ(2u, last_pushed_windows().size());
  EXPECT_EQ("Replaced Tab", last_pushed_windows()[1].title);

  other->RenameTabAt(0, u"Renamed Replaced");
  ASSERT_EQ(2u, last_pushed_windows().size());
  EXPECT_EQ("Renamed Replaced", last_pushed_windows()[1].title);

  // Closing a tab decreases tab count.
  other->RemoveTabAt(1);
  ASSERT_EQ(2u, last_pushed_windows().size());
  EXPECT_EQ(1, last_pushed_windows()[1].tab_count);
}

TEST_F(OpenWindowsPageHandlerTest, DefersUpdatesWhileHiddenOrOccluded) {
  FakeBrowserWindow* current = CreateWindow();
  content::WebContents* ntp_contents = current->AppendTab(u"New Tab");
  ntp_contents->WasShown();

  FakeBrowserWindow* other = CreateWindow();
  other->AppendTab(u"First");

  collection().AddBrowser(other->browser_window_interface());
  collection().AddBrowser(current->browser_window_interface());

  CreateHandler(&collection(), current->browser_window_interface(),
                ntp_contents);

  // Changes while hidden are deferred until the NTP becomes visible again.
  ntp_contents->WasHidden();
  other->AppendTab(u"Second", /*foreground=*/true);
  other->RenameTabAt(1, u"Renamed Second");
  EXPECT_EQ(0, push_count());

  ntp_contents->WasShown();
  EXPECT_EQ(1, push_count());
  ASSERT_EQ(2u, last_pushed_windows().size());
  EXPECT_EQ("Renamed Second", last_pushed_windows()[1].title);
  EXPECT_EQ(2, last_pushed_windows()[1].tab_count);

  // Changes while occluded are also deferred until visible.
  ntp_contents->WasOccluded();
  other->AppendTab(u"Third", /*foreground=*/true);
  EXPECT_EQ(1, push_count());

  ntp_contents->WasShown();
  EXPECT_EQ(2, push_count());
  ASSERT_EQ(2u, last_pushed_windows().size());
  EXPECT_EQ("Third", last_pushed_windows()[1].title);
  EXPECT_EQ(3, last_pushed_windows()[1].tab_count);

  // Returning to visible with no pending changes does not push.
  ntp_contents->WasHidden();
  ntp_contents->WasShown();
  EXPECT_EQ(2, push_count());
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

TEST_F(OpenWindowsPageHandlerTest, ObservesTabGroupCreateAndClose) {
  FakeBrowserWindow* current = CreateWindow();
  current->AppendTab(u"New Tab");

  FakeBrowserWindow* other = CreateWindow();
  other->AppendTab(u"First");
  other->AppendTab(u"Second");

  collection().AddBrowser(other->browser_window_interface());
  collection().AddBrowser(current->browser_window_interface());

  CreateHandler(&collection(), current->browser_window_interface());

  // Creating a tab group increments `group_count`.
  other->AddTabToNewGroup(0);
  ASSERT_EQ(2u, last_pushed_windows().size());
  EXPECT_EQ(2, last_pushed_windows()[1].tab_count);
  EXPECT_EQ(1, last_pushed_windows()[1].group_count);

  // Removing the last tab from the group closes it without off-by-one.
  other->RemoveTabFromGroup(0);
  ASSERT_EQ(2u, last_pushed_windows().size());
  EXPECT_EQ(2, last_pushed_windows()[1].tab_count);
  EXPECT_EQ(0, last_pushed_windows()[1].group_count);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

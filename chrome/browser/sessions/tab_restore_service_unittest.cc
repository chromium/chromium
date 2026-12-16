// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sessions/core/tab_restore_service.h"

#include <stddef.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "chrome/browser/sessions/chrome_tab_restore_service_client.h"
#include "chrome/browser/sessions/exit_type_service.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/sessions/session_service_utils.h"
#include "chrome/browser/sessions/session_tab_helper_factory.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/sessions/tab_restore_service_load_waiter.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/chrome_render_view_test.h"
#include "chrome/test/base/testing_profile.h"
#include "components/history/core/common/pref_names.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/content_live_tab.h"
#include "components/sessions/content/content_test_helper.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/command_storage_manager.h"
#include "components/sessions/core/live_tab.h"
#include "components/sessions/core/serialized_navigation_entry_test_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/session_types.h"
#include "components/sessions/core/tab_restore_service_client.h"
#include "components/sessions/core/tab_restore_service_impl.h"
#include "components/sessions/core/tab_restore_service_observer.h"
#include "components/sessions/core/tab_restore_types.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/render_view_test.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/user_agent/user_agent_metadata.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/mojom/window_show_state.mojom.h"

typedef sessions::tab_restore::Entry Entry;
typedef sessions::tab_restore::Tab Tab;
typedef sessions::tab_restore::Window Window;
typedef std::map<std::string, std::string> ExtraData;

using content::NavigationEntry;
using content::WebContentsTester;
using sessions::ContentTestHelper;
using sessions::SerializedNavigationEntry;
using sessions::SerializedNavigationEntryTestHelper;
using RestoreStatus = sessions::TabRestoreService::RestoreResult::Status;
using WindowOpenDisposition = ui::mojom::WindowOpenDisposition;

using ::testing::_;
using ::testing::ElementsAre;
using ::testing::FieldsAre;
using ::testing::IsEmpty;
using ::testing::Return;

// Counts TabRestoreServiceChanged() notifications.
class ChangeCounter : public sessions::TabRestoreServiceObserver {
 public:
  void TabRestoreServiceChanged(sessions::TabRestoreService*) override {
    ++count;
  }
  void TabRestoreServiceDestroyed(sessions::TabRestoreService*) override {}
  int count = 0;
};

class MockLiveTab : public sessions::LiveTab {
 public:
  MockLiveTab() = default;
  ~MockLiveTab() override = default;

  MOCK_METHOD0(IsInitialBlankNavigation, bool());
  MOCK_CONST_METHOD0(GetSessionID, SessionID());
  MOCK_METHOD0(GetCurrentEntryIndex, int());
  MOCK_METHOD0(GetPendingEntryIndex, int());
  MOCK_METHOD1(GetEntryAtIndex, sessions::SerializedNavigationEntry(int index));
  MOCK_METHOD0(GetPendingEntry, sessions::SerializedNavigationEntry());
  MOCK_METHOD0(GetEntryCount, int());
  MOCK_METHOD0(
      GetPlatformSpecificTabData,
      std::unique_ptr<sessions::tab_restore::PlatformSpecificTabData>());
  MOCK_METHOD0(GetUserAgentOverride, sessions::SerializedUserAgentOverride());

  base::WeakPtr<sessions::LiveTab> GetWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<MockLiveTab> weak_ptr_factory_{this};
};

class MockLiveTabContext : public sessions::LiveTabContext {
 public:
  MockLiveTabContext() = default;
  ~MockLiveTabContext() override = default;

  MOCK_METHOD0(ShowBrowserWindow, void());
  MOCK_CONST_METHOD0(GetSessionID, SessionID());
  MOCK_CONST_METHOD0(GetWindowType, sessions::SessionWindow::WindowType());
  MOCK_CONST_METHOD0(GetTabCount, int());
  MOCK_CONST_METHOD0(GetSelectedIndex, int());
  MOCK_CONST_METHOD0(GetAppName, std::string());
  MOCK_CONST_METHOD0(GetUserTitle, std::string());
  MOCK_CONST_METHOD1(GetLiveTabAt, sessions::LiveTab*(int index));
  MOCK_CONST_METHOD0(GetActiveLiveTab, sessions::LiveTab*());
  MOCK_CONST_METHOD1(GetExtraDataForTab,
                     std::map<std::string, std::string>(int index));
  MOCK_CONST_METHOD0(GetExtraDataForWindow,
                     std::map<std::string, std::string>());
  MOCK_CONST_METHOD1(GetTabGroupForTab,
                     std::optional<tab_groups::TabGroupId>(int index));
  MOCK_CONST_METHOD1(GetSplitForTab,
                     std::optional<split_tabs::SplitTabId>(int index));
  MOCK_CONST_METHOD1(GetVisualDataForGroup,
                     const tab_groups::TabGroupVisualData*(
                         const tab_groups::TabGroupId& group));
  MOCK_CONST_METHOD1(GetVisualDataForSplit,
                     const split_tabs::SplitTabVisualData*(
                         const split_tabs::SplitTabId& split_id));
  MOCK_CONST_METHOD1(
      GetSavedTabGroupIdForGroup,
      const std::optional<base::Uuid>(const tab_groups::TabGroupId& group));
  MOCK_CONST_METHOD1(
      GetGroupIdForSavedGroup,
      const std::optional<tab_groups::TabGroupId>(const base::Uuid& saved));
  MOCK_CONST_METHOD1(IsEphemeralTabGroup,
                     bool(const tab_groups::TabGroupId& group));
  MOCK_CONST_METHOD1(IsTabPinned, bool(int index));
  MOCK_METHOD2(SetVisualDataForGroup,
               void(const tab_groups::TabGroupId& group,
                    const tab_groups::TabGroupVisualData& visual_data));
  MOCK_CONST_METHOD0(GetInitialFocusedTabGroup,
                     const std::optional<tab_groups::TabGroupId>());
  MOCK_METHOD1(SetFocusedTabGroup, void(const tab_groups::TabGroupId& group));
  MOCK_CONST_METHOD0(GetRestoredBounds, const gfx::Rect());
  MOCK_CONST_METHOD0(GetRestoredState, ui::mojom::WindowShowState());
  MOCK_CONST_METHOD0(GetWorkspace, std::string());
  MOCK_METHOD(sessions::LiveTab*,
              AddRestoredTab,
              ((const sessions::tab_restore::Tab&),
               int,
               bool,
               bool,
               sessions::tab_restore::Type),
              (override));
  MOCK_METHOD(sessions::LiveTab*,
              ReplaceRestoredTab,
              ((const sessions::tab_restore::Tab&)),
              (override));
  MOCK_METHOD4(ReconstructSplit,
               void(sessions::LiveTab* leading_tab,
                    sessions::LiveTab* trailing_tab,
                    split_tabs::SplitTabId split_id,
                    const split_tabs::SplitTabVisualData& visual_data));
  MOCK_METHOD0(CloseTab, void());
};

class MockTabRestoreServiceClient : public sessions::TabRestoreServiceClient {
 public:
  MockTabRestoreServiceClient() = default;
  ~MockTabRestoreServiceClient() override = default;

  MOCK_METHOD8(CreateLiveTabContext,
               sessions::LiveTabContext*(
                   sessions::LiveTabContext* existing_context,
                   sessions::SessionWindow::WindowType type,
                   const std::string& app_name,
                   const gfx::Rect& bounds,
                   ui::mojom::WindowShowState show_state,
                   const std::string& workspace,
                   const std::string& user_title,
                   const std::map<std::string, std::string>& extra_data));
  MOCK_METHOD1(FindLiveTabContextForTab,
               sessions::LiveTabContext*(const sessions::LiveTab* tab));
  MOCK_METHOD1(FindLiveTabContextWithID,
               sessions::LiveTabContext*(SessionID desired_id));
  MOCK_METHOD1(FindLiveTabContextWithGroup,
               sessions::LiveTabContext*(tab_groups::TabGroupId group));
  MOCK_METHOD1(ShouldTrackURLForRestore, bool(const GURL& url));
  MOCK_METHOD1(GetExtensionAppIDForTab, std::string(sessions::LiveTab* tab));
  MOCK_METHOD0(GetPathToSaveTo, base::FilePath());
  MOCK_METHOD0(GetNewTabURL, GURL());
  MOCK_METHOD0(HasLastSession, bool());
  MOCK_METHOD1(GetLastSession, void(sessions::GetLastSessionCallback callback));
  MOCK_METHOD1(OnTabRestored, void(const GURL& url));
};

// Create subclass that overrides TimeNow so that we can control the time used
// for closed tabs and windows.
class TabRestoreTimeFactory : public sessions::tab_restore::TimeFactory {
 public:
  TabRestoreTimeFactory() : time_(base::Time::Now()) {}

  ~TabRestoreTimeFactory() override = default;

  base::Time TimeNow() override { return time_; }

 private:
  base::Time time_;
};

class TabRestoreServiceImplTest : public ChromeRenderViewHostTestHarness {
 public:
  TabRestoreServiceImplTest()
      : url1_("http://1"),
        url2_("http://2"),
        url3_("http://3"),
        user_agent_override_(blink::UserAgentOverride::UserAgentOnly(
            "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/535.19"
            " (KHTML, like Gecko) Chrome/18.0.1025.45 Safari/535.19")),
        time_factory_(nullptr),
        window_id_(SessionID::FromSerializedValue(1)),
        tab_id_(SessionID::FromSerializedValue(2)) {
    os_crypt_async_ = os_crypt_async::GetTestOSCryptAsyncForTesting(true);
    user_agent_override_.ua_metadata_override.emplace();
    user_agent_override_.ua_metadata_override->brand_version_list.emplace_back(
        "Chrome", "18");
    user_agent_override_.ua_metadata_override->brand_full_version_list
        .emplace_back("Chrome", "18.0.1025.45");
    user_agent_override_.ua_metadata_override->full_version = "18.0.1025.45";
    user_agent_override_.ua_metadata_override->platform = "Linux";
    user_agent_override_.ua_metadata_override->architecture = "x86_64";
    user_agent_override_.ua_metadata_override->bitness = "32";
  }

  ~TabRestoreServiceImplTest() override = default;

  SessionID tab_id() const { return tab_id_; }
  SessionID window_id() const { return window_id_; }

 protected:
  enum {
    kMaxEntries = sessions::TabRestoreServiceHelper::kMaxEntries,
  };

  // testing::Test:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    CreateSessionServiceTabHelper(web_contents());
    live_tab_ = base::WrapUnique(new sessions::ContentLiveTab(web_contents()));
    time_factory_ = new TabRestoreTimeFactory();

    CreateService();
  }

  void TearDown() override {
    service_->Shutdown();
    service_.reset();
    delete time_factory_;
    ChromeRenderViewHostTestHarness::TearDown();
  }

  sessions::TabRestoreService::Entries* mutable_entries() {
    return service_->mutable_entries();
  }

  void PruneEntries() { service_->PruneEntries(); }

  void AddThreeNavigations() {
    // Navigate to three URLs.
    NavigateAndCommit(url1_);
    NavigateAndCommit(url2_);
    NavigateAndCommit(url3_);
  }

  void NavigateToIndex(int index) {
    // Navigate back. We have to do this song and dance as NavigationController
    // isn't happy if you navigate immediately while going back.
    controller().GoToIndex(index);
    WebContentsTester::For(web_contents())->CommitPendingNavigation();
  }

  virtual void CreateService() {
    service_ = std::make_unique<sessions::TabRestoreServiceImpl>(
        std::make_unique<ChromeTabRestoreServiceClient>(profile()),
        profile()->GetPrefs(), time_factory_, os_crypt_async_.get());
  }

  void RecreateService() {
    // Must set service to null first so that it is destroyed before the new
    // one is created.
    service_->Shutdown();
    content::RunAllTasksUntilIdle();
    service_.reset();
    // TabRestoreService indirectly owns a CommandStorageBackend, which
    // inherits from RefCountedDeleteOnSequence. This ensures the
    // CommandStorageBackend is cleaned up before creating the new service.
    content::RunAllTasksUntilIdle();

    CreateService();
    SynchronousLoadTabsFromLastSession();
  }

  // Adds a window with one tab and url to the profile's session
  // service. If |pinned| is true, the tab is marked as pinned in the
  // session service. If |group| is present, sets the tab's group ID. If
  // |group_visual_data| is also present, sets |group|'s visual data.
  void AddWindowWithOneTabToSessionService(
      bool pinned,
      std::optional<tab_groups::TabGroupId> group = std::nullopt,
      std::optional<tab_groups::TabGroupVisualData> group_visual_data =
          std::nullopt,
      std::optional<ExtraData> extra_data = std::nullopt) {
    // Create new window / tab IDs so that these remain distinct.
    window_id_ = SessionID::NewUnique();
    tab_id_ = SessionID::NewUnique();

    SessionService* session_service =
        SessionServiceFactory::GetForProfile(profile());
    session_service->SetWindowType(window_id(),
                                   BrowserWindowInterface::TYPE_NORMAL);
    session_service->SetTabWindow(window_id(), tab_id());
    session_service->SetTabIndexInWindow(window_id(), tab_id(), 0);
    session_service->SetSelectedTabInWindow(window_id(), 0);
    if (pinned)
      session_service->SetPinnedState(window_id(), tab_id(), true);
    if (group)
      session_service->SetTabGroup(window_id(), tab_id(), group);
    if (group && group_visual_data)
      session_service->SetTabGroupMetadata(window_id(), *group,
                                           &*group_visual_data);

    session_service->UpdateTabNavigation(
        window_id(), tab_id(),
        ContentTestHelper::CreateNavigation(url1_.spec(), "title"));
  }

  // Creates a SessionService and assigns it to the Profile. The SessionService
  // is configured with a single window with a single tab pointing at url1_ by
  // way of AddWindowWithOneTabToSessionService. If |pinned| is true, the
  // tab is marked as pinned in the session service.
  void CreateSessionServiceWithOneWindow(bool pinned) {
    std::unique_ptr<SessionService> session_service(
        new SessionService(profile()));
    SessionServiceFactory::SetForTestProfile(profile(),
                                             std::move(session_service));

    AddWindowWithOneTabToSessionService(pinned);

    // Set this, otherwise previous session won't be loaded.
    ExitTypeService::GetInstanceForProfile(profile())
        ->SetLastSessionExitTypeForTest(ExitType::kCrashed);
  }

  void SynchronousLoadTabsFromLastSession() {
    // Ensures that the load is complete before continuing.
    TabRestoreServiceLoadWaiter waiter(service_.get());
    service_->LoadTabsFromLastSession();
    waiter.Wait();
  }

  sessions::LiveTab* live_tab() { return live_tab_.get(); }

  GURL url1_;
  GURL url2_;
  GURL url3_;
  blink::UserAgentOverride user_agent_override_;
  std::unique_ptr<sessions::LiveTab> live_tab_;
  std::unique_ptr<sessions::TabRestoreServiceImpl> service_;
  raw_ptr<TabRestoreTimeFactory, DanglingUntriaged> time_factory_;
  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async_;
  SessionID window_id_;
  SessionID tab_id_;
};

class TabRestoreServiceImplWithMockClientTest
    : public TabRestoreServiceImplTest {
 public:
  TabRestoreServiceImplWithMockClientTest() = default;
  ~TabRestoreServiceImplWithMockClientTest() override = default;

 protected:
  void CreateService() override {
    std::unique_ptr<MockTabRestoreServiceClient> service_client =
        std::make_unique<testing::NiceMock<MockTabRestoreServiceClient>>();
    mock_tab_restore_service_client_ = service_client.get();
    ON_CALL(*mock_tab_restore_service_client_, GetPathToSaveTo())
        .WillByDefault(Return(profile()->GetPath()));

    service_ = std::make_unique<sessions::TabRestoreServiceImpl>(
        std::move(service_client), profile()->GetPrefs(), time_factory_,
        os_crypt_async_.get());
  }

  void SetupMockSplit(MockLiveTabContext* context,
                      MockLiveTab* tab1,
                      MockLiveTab* tab2,
                      const GURL& url1,
                      const GURL& url2,
                      const split_tabs::SplitTabId& split_id) {
    SessionID id1 = SessionID::NewUnique();
    SessionID id2 = SessionID::NewUnique();

    ON_CALL(*context, GetSessionID())
        .WillByDefault(Return(SessionID::NewUnique()));
    ON_CALL(*context, GetTabCount()).WillByDefault(Return(2));

    ON_CALL(*tab1, GetSessionID()).WillByDefault(Return(id1));
    ON_CALL(*tab2, GetSessionID()).WillByDefault(Return(id2));

    ON_CALL(*tab1, GetEntryCount()).WillByDefault(Return(1));
    ON_CALL(*tab2, GetEntryCount()).WillByDefault(Return(1));
    ON_CALL(*tab1, GetEntryAtIndex(_))
        .WillByDefault(Return(
            sessions::ContentTestHelper::CreateNavigation(url1.spec(), "T1")));
    ON_CALL(*tab2, GetEntryAtIndex(_))
        .WillByDefault(Return(
            sessions::ContentTestHelper::CreateNavigation(url2.spec(), "T2")));

    ON_CALL(*context, GetLiveTabAt(0)).WillByDefault(Return(tab1));
    ON_CALL(*context, GetLiveTabAt(1)).WillByDefault(Return(tab2));
    ON_CALL(*context, GetSplitForTab(_)).WillByDefault(Return(split_id));

    ON_CALL(*mock_tab_restore_service_client_, FindLiveTabContextForTab(_))
        .WillByDefault(Return(context));
  }

  raw_ptr<MockTabRestoreServiceClient, DanglingUntriaged>
      mock_tab_restore_service_client_;
};

class TabRestoreNestedEntryTest
    : public TabRestoreServiceImplWithMockClientTest {
 protected:
  void SetUp() override {
    TabRestoreServiceImplWithMockClientTest::SetUp();
    ON_CALL(context_, GetSessionID())
        .WillByDefault(Return(SessionID::NewUnique()));
  }

  std::vector<std::unique_ptr<Tab>> MakeTabs() {
    std::vector<std::unique_ptr<Tab>> tabs;
    for (const GURL& url : {url1_, url2_, url3_}) {
      auto tab = std::make_unique<Tab>();
      tab->navigations.push_back(
          ContentTestHelper::CreateNavigation(url.spec(), "title"));
      tab->current_navigation_index = 0;
      tab->browser_id = 42;
      tab->tabstrip_index = static_cast<int>(tabs.size());
      tabs.push_back(std::move(tab));
    }
    return tabs;
  }

  std::unique_ptr<Window> MakeWindow() {
    auto window = std::make_unique<Window>();
    window->tabs = MakeTabs();
    window->selected_tab_index = 2;
    return window;
  }

  void AddSplitToFirstTwoTabs(std::vector<std::unique_ptr<Tab>>& tabs) {
    for (size_t i = 0; i < 2; ++i) {
      tabs[i]->split_id = split_id_;
      tabs[i]->split_visual_data.emplace();
    }
  }

  void ExpectSplitReconstruction() {
    EXPECT_CALL(context_,
                ReconstructSplit(&first_tab_, &second_tab_, split_id_, _));
  }

  void RejectNewWindow() {
    mutable_entries()->front()->timestamp =
        time_factory_->TimeNow() - base::Minutes(1);
    ChangeCounter change_counter;
    base::ScopedObservation<sessions::TabRestoreService,
                            sessions::TabRestoreServiceObserver>
        observation{&change_counter};
    observation.Observe(service_.get());
    base::HistogramTester histograms;
    EXPECT_CALL(*mock_tab_restore_service_client_,
                CreateLiveTabContext(_, _, _, _, _, _, _, _))
        .WillOnce(Return(nullptr));
    EXPECT_THAT(service_->RestoreEntryById(nullptr, nested_id_,
                                           WindowOpenDisposition::kNewWindow),
                FieldsAre(RestoreStatus::kWindowCreationFailed, IsEmpty()));
    EXPECT_FALSE(service_->IsRestoring());
    EXPECT_EQ(0, change_counter.count);
    histograms.ExpectTotalCount(
        "TabRestore.Window.TimeBetweenClosedAndRestored", 0);
    histograms.ExpectTotalCount("TabRestore.Group.TimeBetweenClosedAndRestored",
                                0);
  }

  void RestoreIntoOneContext(WindowOpenDisposition disposition) {
    EXPECT_CALL(*mock_tab_restore_service_client_,
                CreateLiveTabContext(_, _, _, _, _, _, _, _))
        .WillOnce(Return(&context_));
    EXPECT_CALL(context_, AddRestoredTab(_, _, _, _, _))
        .WillOnce(Return(&first_tab_))
        .WillOnce(Return(&second_tab_));
    EXPECT_CALL(context_, ShowBrowserWindow());
    EXPECT_THAT(service_->RestoreEntryById(nullptr, nested_id_, disposition),
                FieldsAre(RestoreStatus::kRestored,
                          ElementsAre(&first_tab_, &second_tab_)));
    EXPECT_FALSE(service_->IsRestoring());
  }

  void RestoreIntoCurrentTab() {
    // The second tab's saved index (1) is not the end of the destination.
    constexpr int kTabCount = 4;
    ON_CALL(context_, GetTabCount()).WillByDefault(Return(kTabCount));
    ON_CALL(context_, GetActiveLiveTab()).WillByDefault(Return(&second_tab_));
    EXPECT_CALL(context_, CloseTab()).Times(0);
    testing::Sequence order;
    EXPECT_CALL(context_,
                ReplaceRestoredTab(testing::Field(&Tab::tabstrip_index, 0)))
        .InSequence(order)
        .WillOnce(Return(&first_tab_));
    EXPECT_CALL(context_,
                AddRestoredTab(testing::Field(&Tab::tabstrip_index, 1),
                               kTabCount, /*select=*/true, _, _))
        .InSequence(order)
        .WillOnce(Return(&second_tab_));
    EXPECT_THAT(service_->RestoreEntryById(&context_, nested_id_,
                                           WindowOpenDisposition::kCurrentTab),
                FieldsAre(RestoreStatus::kRestored,
                          ElementsAre(&first_tab_, &second_tab_)));
  }

  void RestoreLastTabAndExpectParentRemoved(SessionID tab_id) {
    ChangeCounter changes;
    base::ScopedObservation<sessions::TabRestoreService,
                            sessions::TabRestoreServiceObserver>
        observation{&changes};
    observation.Observe(service_.get());
    EXPECT_CALL(context_, AddRestoredTab(_, _, _, _, _))
        .WillOnce(Return(&first_tab_));
    EXPECT_CALL(context_, ShowBrowserWindow()).WillOnce([&] {
      EXPECT_THAT(service_->entries(), IsEmpty());
      EXPECT_EQ(0, changes.count);
    });
    EXPECT_THAT(
        service_->RestoreEntryById(&context_, tab_id,
                                   WindowOpenDisposition::kNewForegroundTab),
        FieldsAre(RestoreStatus::kRestored, ElementsAre(&first_tab_)));
    EXPECT_EQ(2, changes.count);
  }

  void ExpectRemainingWindowTab() {
    ASSERT_EQ(1u, service_->entries().size());
    ASSERT_EQ(sessions::tab_restore::WINDOW, service_->entries().front()->type);
    const auto& window =
        static_cast<const Window&>(*service_->entries().front());
    ASSERT_EQ(1u, window.tabs.size());
    ASSERT_EQ(1u, window.tabs[0]->navigations.size());
    EXPECT_EQ(url3_, window.tabs[0]->navigations[0].virtual_url());
    EXPECT_EQ(0, window.selected_tab_index);
    EXPECT_TRUE(window.tab_groups.empty());
    EXPECT_TRUE(window.split_tabs.empty());
  }

  SessionID nested_id_ = SessionID::InvalidValue();
  const split_tabs::SplitTabId split_id_ =
      split_tabs::SplitTabId::GenerateNew();
  testing::NiceMock<MockLiveTabContext> context_;
  testing::NiceMock<MockLiveTab> first_tab_, second_tab_;
};

class TabRestoreGroupInWindowTest : public TabRestoreNestedEntryTest {
 protected:
  void SetUp() override {
    TabRestoreNestedEntryTest::SetUp();
    auto window = MakeWindow();
    auto group = std::make_unique<sessions::tab_restore::Group>();
    nested_id_ = group->id;
    group->group_id = tab_groups::TabGroupId::GenerateNew();
    window->tabs[0]->group = group->group_id;
    window->tabs[1]->group = group->group_id;
    window->tab_groups.emplace(group->group_id, std::move(group));
    mutable_entries()->push_front(std::move(window));
  }
};

TEST_F(TabRestoreGroupInWindowTest, OpensOnlyOneNewWindowForGroup) {
  RestoreIntoOneContext(WindowOpenDisposition::kNewWindow);
  ExpectRemainingWindowTab();
}

TEST_F(TabRestoreGroupInWindowTest, RejectedWindowPreservesEntryForRetry) {
  RejectNewWindow();
  ASSERT_EQ(1u, service_->entries().size());
  ASSERT_EQ(sessions::tab_restore::WINDOW, service_->entries().front()->type);
  const auto& window = static_cast<const Window&>(*service_->entries().front());
  EXPECT_EQ(3u, window.tabs.size());
  EXPECT_EQ(2, window.selected_tab_index);
  EXPECT_EQ(1u, window.tab_groups.size());
  EXPECT_TRUE(window.split_tabs.empty());

  RestoreIntoOneContext(WindowOpenDisposition::kNewWindow);
  ExpectRemainingWindowTab();
}

TEST_F(TabRestoreGroupInWindowTest, CurrentTabReplacesFirstAndAppendsNext) {
  RestoreIntoCurrentTab();
  ExpectRemainingWindowTab();
}

TEST_F(TabRestoreGroupInWindowTest, RemovesEmptiedWindowBeforeShowingBrowser) {
  RestoreIntoOneContext(WindowOpenDisposition::kNewWindow);
  ASSERT_EQ(1u, service_->entries().size());
  const auto& window = static_cast<const Window&>(*service_->entries().front());
  ASSERT_EQ(1u, window.tabs.size());
  RestoreLastTabAndExpectParentRemoved(window.tabs.front()->id);
}

class TabRestoreSplitInWindowTest : public TabRestoreNestedEntryTest {
 protected:
  void SetUp() override {
    TabRestoreNestedEntryTest::SetUp();
    auto window = MakeWindow();
    AddSplitToFirstTwoTabs(window->tabs);
    auto split = sessions::tab_restore::Split::FromTab(*window->tabs[0]);
    nested_id_ = split->id;
    window->split_tabs.emplace(split_id_, std::move(split));
    mutable_entries()->push_front(std::move(window));
  }
};

TEST_F(TabRestoreSplitInWindowTest, ReusesChosenContextForRemainingTabs) {
  ExpectSplitReconstruction();
  RestoreIntoOneContext(WindowOpenDisposition::kUnknown);
  ExpectRemainingWindowTab();
}

TEST_F(TabRestoreSplitInWindowTest, RejectedWindowPreservesEntryForRetry) {
  RejectNewWindow();
  ASSERT_EQ(1u, service_->entries().size());
  ASSERT_EQ(sessions::tab_restore::WINDOW, service_->entries().front()->type);
  const auto& window = static_cast<const Window&>(*service_->entries().front());
  EXPECT_EQ(3u, window.tabs.size());
  EXPECT_EQ(2, window.selected_tab_index);
  EXPECT_TRUE(window.tab_groups.empty());
  EXPECT_EQ(1u, window.split_tabs.size());

  ExpectSplitReconstruction();
  RestoreIntoOneContext(WindowOpenDisposition::kNewWindow);
  ExpectRemainingWindowTab();
}

TEST_F(TabRestoreSplitInWindowTest, CurrentTabReplacesFirstAndAppendsNext) {
  ExpectSplitReconstruction();
  RestoreIntoCurrentTab();
  ExpectRemainingWindowTab();
}

class TabRestoreSplitInGroupTest : public TabRestoreNestedEntryTest {
 protected:
  void SetUp() override {
    TabRestoreNestedEntryTest::SetUp();
    auto group = std::make_unique<sessions::tab_restore::Group>();
    group->group_id = tab_groups::TabGroupId::GenerateNew();
    group->tabs = MakeTabs();
    for (auto& tab : group->tabs) {
      tab->group = group->group_id;
    }
    AddSplitToFirstTwoTabs(group->tabs);
    auto split = sessions::tab_restore::Split::FromTab(*group->tabs[0]);
    nested_id_ = split->id;
    group->split_tabs.emplace(split_id_, std::move(split));
    mutable_entries()->push_front(std::move(group));
  }

  void ExpectRemainingGroupTab() {
    ASSERT_EQ(1u, service_->entries().size());
    ASSERT_EQ(sessions::tab_restore::GROUP, service_->entries().front()->type);
    const auto& group = static_cast<const sessions::tab_restore::Group&>(
        *service_->entries().front());
    ASSERT_EQ(1u, group.tabs.size());
    ASSERT_EQ(1u, group.tabs[0]->navigations.size());
    EXPECT_EQ(url3_, group.tabs[0]->navigations[0].virtual_url());
    EXPECT_TRUE(group.split_tabs.empty());
  }
};

TEST_F(TabRestoreSplitInGroupTest, ReusesChosenContextForRemainingTabs) {
  ExpectSplitReconstruction();
  RestoreIntoOneContext(WindowOpenDisposition::kUnknown);
  ExpectRemainingGroupTab();
}

TEST_F(TabRestoreSplitInGroupTest, RejectedWindowPreservesEntryForRetry) {
  RejectNewWindow();
  ASSERT_EQ(1u, service_->entries().size());
  ASSERT_EQ(sessions::tab_restore::GROUP, service_->entries().front()->type);
  const auto& group = static_cast<const sessions::tab_restore::Group&>(
      *service_->entries().front());
  EXPECT_EQ(3u, group.tabs.size());
  EXPECT_EQ(1u, group.split_tabs.size());

  ExpectSplitReconstruction();
  RestoreIntoOneContext(WindowOpenDisposition::kNewWindow);
  ExpectRemainingGroupTab();
}

TEST_F(TabRestoreSplitInGroupTest, CurrentTabReplacesFirstAndAppendsNext) {
  ExpectSplitReconstruction();
  RestoreIntoCurrentTab();
  ExpectRemainingGroupTab();
}

TEST_F(TabRestoreSplitInGroupTest, RemovesEmptiedGroupBeforeShowingBrowser) {
  ExpectSplitReconstruction();
  RestoreIntoOneContext(WindowOpenDisposition::kNewWindow);
  ASSERT_EQ(1u, service_->entries().size());
  const auto& group = static_cast<const sessions::tab_restore::Group&>(
      *service_->entries().front());
  ASSERT_EQ(1u, group.tabs.size());
  RestoreLastTabAndExpectParentRemoved(group.tabs.front()->id);
}

class TabRestoreRejectedWindowTest
    : public TabRestoreServiceImplWithMockClientTest,
      public testing::WithParamInterface<sessions::tab_restore::Type> {};

TEST_P(TabRestoreRejectedWindowTest,
       NotifiesAndRecordsOnlyAfterSuccessfulRetry) {
  auto make_tab = [&]() {
    auto tab = std::make_unique<Tab>();
    tab->navigations.push_back(
        ContentTestHelper::CreateNavigation(url1_.spec(), "title"));
    tab->current_navigation_index = 0;
    return tab;
  };
  std::unique_ptr<Entry> entry;
  std::string histogram;
  if (GetParam() == sessions::tab_restore::Type::TAB) {
    entry = make_tab();
    histogram = "TabRestore.Tab.TimeBetweenClosedAndRestored";
  } else if (GetParam() == sessions::tab_restore::Type::WINDOW) {
    auto window = std::make_unique<Window>();
    window->tabs.push_back(make_tab());
    window->selected_tab_index = 0;
    entry = std::move(window);
    histogram = "TabRestore.Window.TimeBetweenClosedAndRestored";
  } else if (GetParam() == sessions::tab_restore::Type::GROUP) {
    auto group = std::make_unique<sessions::tab_restore::Group>();
    group->group_id = tab_groups::TabGroupId::GenerateNew();
    group->tabs.push_back(make_tab());
    group->tabs.front()->group = group->group_id;
    entry = std::move(group);
    histogram = "TabRestore.Group.TimeBetweenClosedAndRestored";
  } else {
    auto split = std::make_unique<sessions::tab_restore::Split>();
    split->tabs.push_back(make_tab());
    split->tabs.push_back(make_tab());
    entry = std::move(split);
    histogram = "TabRestore.Split.TimeBetweenClosedAndRestored";
  }
  entry->timestamp = time_factory_->TimeNow() - base::Minutes(1);
  const SessionID id = entry->id;
  mutable_entries()->push_front(std::move(entry));
  ChangeCounter change_counter;
  base::ScopedObservation<sessions::TabRestoreService,
                          sessions::TabRestoreServiceObserver>
      observation{&change_counter};
  observation.Observe(service_.get());
  base::HistogramTester histograms;
  testing::NiceMock<MockLiveTabContext> context;
  testing::NiceMock<MockLiveTab> restored_tab;
  EXPECT_CALL(*mock_tab_restore_service_client_,
              CreateLiveTabContext(_, _, _, _, _, _, _, _))
      .WillOnce(Return(nullptr))
      .WillOnce(Return(&context));
  ON_CALL(context, AddRestoredTab(_, _, _, _, _))
      .WillByDefault(Return(&restored_tab));

  EXPECT_THAT(
      service_->RestoreEntryById(nullptr, id, WindowOpenDisposition::kUnknown),
      FieldsAre(RestoreStatus::kWindowCreationFailed, IsEmpty()));
  EXPECT_FALSE(service_->IsRestoring());
  EXPECT_EQ(0, change_counter.count);
  histograms.ExpectTotalCount(histogram, 0);
  ASSERT_EQ(1u, service_->entries().size());
  EXPECT_EQ(id, service_->entries().front()->id);

  testing::StrictMock<MockLiveTabContext> existing_context;
  EXPECT_THAT(service_->RestoreEntryById(&existing_context, id,
                                         WindowOpenDisposition::kNewWindow),
              FieldsAre(RestoreStatus::kRestored, testing::Not(IsEmpty())));
  // Removing the entry and completing the restore each notify observers.
  EXPECT_EQ(2, change_counter.count);
  histograms.ExpectTotalCount(histogram, 1);
  EXPECT_TRUE(service_->entries().empty());
}

INSTANTIATE_TEST_SUITE_P(All,
                         TabRestoreRejectedWindowTest,
                         testing::Values(sessions::tab_restore::Type::TAB,
                                         sessions::tab_restore::Type::WINDOW,
                                         sessions::tab_restore::Type::GROUP,
                                         sessions::tab_restore::Type::SPLIT));

TEST_F(TabRestoreServiceImplWithMockClientTest, RestoreGroupedTabByOriginalId) {
  auto group = std::make_unique<sessions::tab_restore::Group>();
  group->group_id = tab_groups::TabGroupId::GenerateNew();
  for (const GURL& url : {url1_, url2_}) {
    auto tab = std::make_unique<Tab>();
    tab->group = group->group_id;
    tab->current_navigation_index = 0;
    tab->navigations.push_back(
        ContentTestHelper::CreateNavigation(url.spec(), "title"));
    group->tabs.push_back(std::move(tab));
  }
  const SessionID original_id = SessionID::NewUnique();
  group->tabs.back()->original_id = original_id;
  const SessionID sibling_id = group->tabs.front()->id;
  testing::NiceMock<MockLiveTabContext> context;
  testing::NiceMock<MockLiveTab> restored_tab;
  EXPECT_CALL(context, AddRestoredTab(testing::Ref(*group->tabs.back()), _, _,
                                      _, sessions::tab_restore::Type::GROUP))
      .WillOnce(Return(&restored_tab));
  mutable_entries()->push_front(std::move(group));

  EXPECT_THAT(
      service_->RestoreEntryById(&context, original_id,
                                 WindowOpenDisposition::kNewForegroundTab),
      FieldsAre(RestoreStatus::kRestored, ElementsAre(&restored_tab)));
  ASSERT_EQ(1u, service_->entries().size());
  const auto& remaining = static_cast<const sessions::tab_restore::Group&>(
      *service_->entries().front());
  ASSERT_EQ(1u, remaining.tabs.size());
  EXPECT_EQ(sibling_id, remaining.tabs.front()->id);
}

TEST_F(TabRestoreServiceImplTest, Basic) {
  AddThreeNavigations();

  // Have the service record the tab.
  service_->CreateHistoricalTab(live_tab(), -1);

  // Make sure an entry was created.
  ASSERT_EQ(1U, service_->entries().size());

  // Make sure the entry matches.
  Entry* entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  Tab* tab = static_cast<Tab*>(entry);
  EXPECT_FALSE(tab->pinned);
  EXPECT_TRUE(tab->extension_app_id.empty());
  ASSERT_EQ(3U, tab->navigations.size());
  EXPECT_TRUE(url1_ == tab->navigations[0].virtual_url());
  EXPECT_TRUE(url2_ == tab->navigations[1].virtual_url());
  EXPECT_TRUE(url3_ == tab->navigations[2].virtual_url());
  EXPECT_EQ("", tab->user_agent_override.ua_string_override);
  EXPECT_TRUE(!blink::UserAgentMetadata::Demarshal(
                   tab->user_agent_override.opaque_ua_metadata_override)
                   .has_value());
  EXPECT_EQ(2, tab->current_navigation_index);
  EXPECT_EQ(
      time_factory_->TimeNow().ToDeltaSinceWindowsEpoch().InMicroseconds(),
      tab->timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds());

  NavigateToIndex(1);

  // And check again, but set the user agent override this time.
  web_contents()->SetUserAgentOverride(user_agent_override_, false);
  service_->CreateHistoricalTab(live_tab(), -1);

  // There should be two entries now.
  ASSERT_EQ(2U, service_->entries().size());

  // Make sure the entry matches.
  entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  tab = static_cast<Tab*>(entry);
  EXPECT_FALSE(tab->pinned);
  ASSERT_EQ(3U, tab->navigations.size());
  EXPECT_EQ(url1_, tab->navigations[0].virtual_url());
  EXPECT_EQ(url2_, tab->navigations[1].virtual_url());
  EXPECT_EQ(url3_, tab->navigations[2].virtual_url());
  EXPECT_EQ(user_agent_override_.ua_string_override,
            tab->user_agent_override.ua_string_override);
  std::optional<blink::UserAgentMetadata> client_hints_override =
      blink::UserAgentMetadata::Demarshal(
          tab->user_agent_override.opaque_ua_metadata_override);
  EXPECT_EQ(user_agent_override_.ua_metadata_override, client_hints_override);
  EXPECT_EQ(1, tab->current_navigation_index);
  EXPECT_EQ(
      time_factory_->TimeNow().ToDeltaSinceWindowsEpoch().InMicroseconds(),
      tab->timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds());
}

TEST_F(TabRestoreServiceImplWithMockClientTest,
       TabExtraDataPresentInHistoricalTab) {
  constexpr std::string_view kSampleKey = "test";
  constexpr std::string_view kSampleValue = "true";

  std::unique_ptr<MockLiveTabContext> mock_live_tab_context_ptr(
      new ::testing::NiceMock<MockLiveTabContext>());
  SessionID sample_session_id = SessionID::NewUnique();
  EXPECT_CALL(*mock_live_tab_context_ptr, GetSessionID)
      .WillOnce(Return(sample_session_id));
  EXPECT_CALL(*mock_live_tab_context_ptr, GetExtraDataForTab)
      .WillOnce([kSampleKey, kSampleValue]() {
        std::map<std::string, std::string> sample_extra_data;
        sample_extra_data.emplace(kSampleKey, kSampleValue);
        return sample_extra_data;
      });
  ON_CALL(*mock_tab_restore_service_client_, FindLiveTabContextForTab(_))
      .WillByDefault(Return(mock_live_tab_context_ptr.get()));
  ON_CALL(*mock_tab_restore_service_client_, GetNewTabURL())
      .WillByDefault(Return(GURL("https://www.google.com")));

  NavigateAndCommit(url1_);
  // Have the service record the tab.
  service_->CreateHistoricalTab(live_tab(), -1);

  // Make sure an entry was created.
  ASSERT_EQ(1U, service_->entries().size());
  // Make sure the entry data matches.
  Entry* entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  Tab* tab = static_cast<Tab*>(entry);
  ASSERT_EQ(1U, tab->navigations.size());
  EXPECT_EQ(url1_, tab->navigations[0].virtual_url());
  ASSERT_EQ(1U, tab->extra_data.size());
  ASSERT_EQ(kSampleValue, tab->extra_data[std::string(kSampleKey)]);
}

// Ensure fields are written and read from saved state.
TEST_F(TabRestoreServiceImplWithMockClientTest, WindowRestore) {
  ON_CALL(*mock_tab_restore_service_client_, ShouldTrackURLForRestore(_))
      .WillByDefault(Return(true));

  SerializedNavigationEntry navigation_entry =
      SerializedNavigationEntryTestHelper::CreateNavigationForTest();
  testing::NiceMock<MockLiveTab> mock_live_tab;
  ON_CALL(mock_live_tab, GetSessionID)
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(mock_live_tab, GetEntryCount).WillByDefault(Return(1));
  ON_CALL(mock_live_tab, GetEntryAtIndex)
      .WillByDefault(Return(navigation_entry));

  testing::NiceMock<MockLiveTabContext> mock_live_tab_context;
  SessionID session_id = SessionID::NewUnique();
  ON_CALL(mock_live_tab_context, GetSessionID)
      .WillByDefault(Return(session_id));
  ON_CALL(mock_live_tab_context, GetWindowType)
      .WillByDefault(Return(sessions::SessionWindow::TYPE_APP_POPUP));
  ON_CALL(mock_live_tab_context, GetAppName).WillByDefault(Return("app-name"));
  ON_CALL(mock_live_tab_context, GetUserTitle)
      .WillByDefault(Return("user-title"));
  ON_CALL(mock_live_tab_context, GetRestoredBounds)
      .WillByDefault(Return(gfx::Rect(10, 20, 30, 40)));
  ON_CALL(mock_live_tab_context, GetRestoredState)
      .WillByDefault(Return(ui::mojom::WindowShowState::kMaximized));
  ON_CALL(mock_live_tab_context, GetWorkspace)
      .WillByDefault(Return("workspace"));
  ON_CALL(mock_live_tab_context, GetTabCount).WillByDefault(Return(1));
  ON_CALL(mock_live_tab_context, GetLiveTabAt)
      .WillByDefault(Return(&mock_live_tab));

  service_->BrowserClosing(&mock_live_tab_context);

  // Validate while entries are in memory.
  auto validate = [&]() {
    ASSERT_EQ(1u, service_->entries().size());
    Entry* entry = service_->entries().front().get();
    EXPECT_EQ(sessions::tab_restore::Type::WINDOW, entry->type);
    Window* window = static_cast<Window*>(entry);
    EXPECT_EQ(sessions::SessionWindow::TYPE_APP_POPUP, window->window_type);
    EXPECT_EQ(0, window->selected_tab_index);
    EXPECT_EQ("app-name", window->app_name);
    EXPECT_EQ("user-title", window->user_title);
    EXPECT_EQ(gfx::Rect(10, 20, 30, 40), window->bounds);
    EXPECT_EQ(ui::mojom::WindowShowState::kMaximized, window->show_state);
    EXPECT_EQ("workspace", window->workspace);
  };
  validate();

  // Validate after persisting and reading from storage.
  RecreateService();
  validate();
}

TEST_F(TabRestoreServiceImplWithMockClientTest, BrowserClosingReturnsWindowId) {
  SerializedNavigationEntry navigation_entry =
      SerializedNavigationEntryTestHelper::CreateNavigationForTest();
  testing::NiceMock<MockLiveTab> mock_live_tab;
  ON_CALL(mock_live_tab, GetSessionID)
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(mock_live_tab, GetEntryCount).WillByDefault(Return(1));
  ON_CALL(mock_live_tab, GetEntryAtIndex)
      .WillByDefault(Return(navigation_entry));

  testing::NiceMock<MockLiveTabContext> mock_live_tab_context;
  ON_CALL(mock_live_tab_context, GetSessionID)
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(mock_live_tab_context, GetTabCount).WillByDefault(Return(1));
  ON_CALL(mock_live_tab_context, GetLiveTabAt)
      .WillByDefault(Return(&mock_live_tab));

  std::optional<SessionID> id =
      service_->BrowserClosing(&mock_live_tab_context);
  ASSERT_TRUE(id.has_value());
  ASSERT_EQ(1u, service_->entries().size());
  EXPECT_EQ(*id, service_->entries().front()->id);
}

TEST_F(TabRestoreServiceImplWithMockClientTest,
       BrowserClosingReturnsNulloptWithNoNavigations) {
  testing::NiceMock<MockLiveTab> mock_live_tab;
  ON_CALL(mock_live_tab, GetSessionID)
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(mock_live_tab, GetEntryCount).WillByDefault(Return(0));

  testing::NiceMock<MockLiveTabContext> mock_live_tab_context;
  ON_CALL(mock_live_tab_context, GetSessionID)
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(mock_live_tab_context, GetTabCount).WillByDefault(Return(1));
  ON_CALL(mock_live_tab_context, GetLiveTabAt)
      .WillByDefault(Return(&mock_live_tab));

  std::optional<SessionID> id =
      service_->BrowserClosing(&mock_live_tab_context);
  EXPECT_EQ(std::nullopt, id);
  EXPECT_TRUE(service_->entries().empty());
}

TEST_F(TabRestoreServiceImplWithMockClientTest,
       CreateHistoricalGroupReturnsGroupId) {
  SerializedNavigationEntry navigation_entry =
      SerializedNavigationEntryTestHelper::CreateNavigationForTest();
  testing::NiceMock<MockLiveTab> mock_live_tab;
  ON_CALL(mock_live_tab, GetSessionID)
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(mock_live_tab, GetEntryCount).WillByDefault(Return(1));
  ON_CALL(mock_live_tab, GetEntryAtIndex)
      .WillByDefault(Return(navigation_entry));

  tab_groups::TabGroupId group_id = tab_groups::TabGroupId::GenerateNew();
  testing::NiceMock<MockLiveTabContext> mock_live_tab_context;
  ON_CALL(mock_live_tab_context, GetSessionID)
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(mock_live_tab_context, GetTabCount).WillByDefault(Return(1));
  ON_CALL(mock_live_tab_context, GetLiveTabAt)
      .WillByDefault(Return(&mock_live_tab));
  ON_CALL(mock_live_tab_context, GetTabGroupForTab(0))
      .WillByDefault(Return(group_id));

  tab_groups::TabGroupVisualData visual_data;
  ON_CALL(mock_live_tab_context, GetVisualDataForGroup(testing::_))
      .WillByDefault(Return(&visual_data));

  std::optional<SessionID> id =
      service_->CreateHistoricalGroup(&mock_live_tab_context, group_id);
  EXPECT_NE(std::nullopt, id);
  ASSERT_EQ(1u, service_->entries().size());
  EXPECT_EQ(*id, service_->entries().front()->id);
}

// Make sure TabRestoreService doesn't create an entry for a tab with no
// navigations.
TEST_F(TabRestoreServiceImplTest, DontCreateEmptyTab) {
  service_->CreateHistoricalTab(live_tab(), -1);
  EXPECT_TRUE(service_->entries().empty());
}

TEST_F(TabRestoreServiceImplTest, CreateHistoricalTabReturnsStoredEntryId) {
  AddThreeNavigations();
  std::optional<SessionID> id = service_->CreateHistoricalTab(live_tab(), -1);
  ASSERT_TRUE(id.has_value());
  ASSERT_EQ(1U, service_->entries().size());
  EXPECT_EQ(*id, service_->entries().front()->id);
}

TEST_F(TabRestoreServiceImplTest,
       CreateHistoricalTabReturnsNulloptWhenFiltered) {
  NavigateAndCommit(GURL(chrome::kChromeUINewTabURL));
  std::optional<SessionID> id = service_->CreateHistoricalTab(live_tab(), -1);
  EXPECT_EQ(std::nullopt, id);
  EXPECT_TRUE(service_->entries().empty());
}

// Tests restoring a single tab.
TEST_F(TabRestoreServiceImplTest, Restore) {
  AddThreeNavigations();

  // Have the service record the tab.
  service_->CreateHistoricalTab(live_tab(), -1);
  EXPECT_EQ(1U, service_->entries().size());

  // Recreate the service and have it load the tabs.
  RecreateService();

  // One entry should be created.
  ASSERT_EQ(1U, service_->entries().size());

  // And verify the entry.
  Entry* entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  Tab* tab = static_cast<Tab*>(entry);
  EXPECT_FALSE(tab->pinned);
  ASSERT_EQ(3U, tab->navigations.size());
  EXPECT_TRUE(url1_ == tab->navigations[0].virtual_url());
  EXPECT_TRUE(url2_ == tab->navigations[1].virtual_url());
  EXPECT_TRUE(url3_ == tab->navigations[2].virtual_url());
  EXPECT_EQ(2, tab->current_navigation_index);
  EXPECT_EQ(
      time_factory_->TimeNow().ToDeltaSinceWindowsEpoch().InMicroseconds(),
      tab->timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds());
}

// Tests restoring a tab with more than gMaxPersistNavigationCount entries.
TEST_F(TabRestoreServiceImplTest, RestoreManyNavigations) {
  AddThreeNavigations();
  AddThreeNavigations();
  AddThreeNavigations();

  // Have the service record the tab.
  service_->CreateHistoricalTab(live_tab(), -1);

  // Recreate the service and have it load the tabs.
  RecreateService();

  // One entry should be created.
  ASSERT_EQ(1U, service_->entries().size());

  // And verify the entry.
  Entry* entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  Tab* tab = static_cast<Tab*>(entry);
  // Only gMaxPersistNavigationCount + 1 (current navigation) are persisted.
  ASSERT_EQ(7U, tab->navigations.size());
  // Check that they are created with correct indices.
  EXPECT_EQ(0, tab->navigations[0].index());
  EXPECT_EQ(6, tab->navigations[6].index());
  EXPECT_EQ(6, tab->current_navigation_index);
}

// Tests restoring a single pinned tab.
TEST_F(TabRestoreServiceImplTest, RestorePinnedAndApp) {
  AddThreeNavigations();

  // Have the service record the tab.
  service_->CreateHistoricalTab(live_tab(), -1);

  // One entry should be created.
  ASSERT_EQ(1U, service_->entries().size());

  // We have to explicitly mark the tab as pinned as there is no browser for
  // these tests.
  Entry* entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  Tab* tab = static_cast<Tab*>(entry);
  tab->pinned = true;
  const std::string extension_app_id("test");
  tab->extension_app_id = extension_app_id;

  // Recreate the service and have it load the tabs.
  RecreateService();

  // One entry should be created.
  ASSERT_EQ(1U, service_->entries().size());

  // And verify the entry.
  entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  tab = static_cast<Tab*>(entry);
  EXPECT_TRUE(tab->pinned);
  ASSERT_EQ(3U, tab->navigations.size());
  EXPECT_TRUE(url1_ == tab->navigations[0].virtual_url());
  EXPECT_TRUE(url2_ == tab->navigations[1].virtual_url());
  EXPECT_TRUE(url3_ == tab->navigations[2].virtual_url());
  EXPECT_EQ(2, tab->current_navigation_index);
  EXPECT_TRUE(extension_app_id == tab->extension_app_id);
}

// Make sure TabRestoreService doesn't create a restored entry.
TEST_F(TabRestoreServiceImplTest, DontCreateRestoredEntry) {
  AddThreeNavigations();

  // Have the service record the tab.
  service_->CreateHistoricalTab(live_tab(), -1);
  EXPECT_EQ(1U, service_->entries().size());

  // Record the tab's id.
  Entry* entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  SessionID first_id = entry->id;

  // Service record the second tab.
  service_->CreateHistoricalTab(live_tab(), -1);
  EXPECT_EQ(2U, service_->entries().size());

  // Record the tab's id.
  entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  SessionID second_id = entry->id;

  service_->Shutdown();

  // Add a restored entry command
  service_->CreateRestoredEntryCommandForTest(second_id);

  // Recreate the service
  RecreateService();

  // Only one entry should be created.
  ASSERT_EQ(1U, service_->entries().size());

  // And verify the entry.
  entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  ASSERT_EQ(first_id, entry->original_id);
}

// Tests deleting entries.
TEST_F(TabRestoreServiceImplTest, DeleteNavigationEntries) {
  SynchronousLoadTabsFromLastSession();
  AddThreeNavigations();

  // Have the service record the tab.
  service_->CreateHistoricalTab(live_tab(), -1);

  service_->DeleteNavigationEntries(
      base::BindLambdaForTesting([&](const SerializedNavigationEntry& entry) {
        return entry.virtual_url() == url2_;
      }));

  // The entry should still exist but url2_ was removed and indices adjusted.
  ASSERT_EQ(1U, service_->entries().size());
  Entry* entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  Tab* tab = static_cast<Tab*>(entry);
  ASSERT_EQ(2U, tab->navigations.size());
  EXPECT_EQ(url1_, tab->navigations[0].virtual_url());
  EXPECT_EQ(0, tab->navigations[0].index());
  EXPECT_EQ(url3_, tab->navigations[1].virtual_url());
  EXPECT_EQ(1, tab->navigations[1].index());
  EXPECT_EQ(1, tab->current_navigation_index);

  service_->DeleteNavigationEntries(base::BindRepeating(
      [](const SerializedNavigationEntry& entry) { return true; }));

  // The entry should be removed.
  EXPECT_EQ(0U, service_->entries().size());
}

// Tests deleting entries.
TEST_F(TabRestoreServiceImplTest, DeleteCurrentEntry) {
  SynchronousLoadTabsFromLastSession();
  AddThreeNavigations();

  // Have the service record the tab.
  service_->CreateHistoricalTab(live_tab(), -1);

  service_->DeleteNavigationEntries(
      base::BindLambdaForTesting([&](const SerializedNavigationEntry& entry) {
        return entry.virtual_url() == url3_;
      }));

  // The entry should be deleted because the current url was deleted.
  EXPECT_EQ(0U, service_->entries().size());
}

// Tests deleting entries.
TEST_F(TabRestoreServiceImplTest, DeleteEntriesAndRecreate) {
  SynchronousLoadTabsFromLastSession();
  AddThreeNavigations();

  // Have the service record the tab.
  service_->CreateHistoricalTab(live_tab(), -1);

  // Delete the navigation for url2_.
  service_->DeleteNavigationEntries(
      base::BindLambdaForTesting([&](const SerializedNavigationEntry& entry) {
        return entry.virtual_url() == url2_;
      }));
  // Recreate the service and have it load the tabs.
  RecreateService();
  // The entry should still exist but url2_ was removed and indices adjusted.
  ASSERT_EQ(1U, service_->entries().size());
  Entry* entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  Tab* tab = static_cast<Tab*>(entry);
  ASSERT_EQ(2U, tab->navigations.size());
  EXPECT_EQ(url1_, tab->navigations[0].virtual_url());
  EXPECT_EQ(0, tab->navigations[0].index());
  EXPECT_EQ(url3_, tab->navigations[1].virtual_url());
  EXPECT_EQ(1, tab->navigations[1].index());
  EXPECT_EQ(1, tab->current_navigation_index);

  // Delete all entries.
  service_->DeleteNavigationEntries(base::BindRepeating(
      [](const SerializedNavigationEntry& entry) { return true; }));
  // Recreate the service and have it load the tabs.
  RecreateService();
  // The entry should be removed.
  ASSERT_EQ(0U, service_->entries().size());
}

// Make sure we persist entries to disk that have post data.
TEST_F(TabRestoreServiceImplTest, DontPersistPostData) {
  AddThreeNavigations();
  controller().GetEntryAtIndex(0)->SetHasPostData(true);
  controller().GetEntryAtIndex(1)->SetHasPostData(true);
  controller().GetEntryAtIndex(2)->SetHasPostData(true);

  // Have the service record the tab.
  service_->CreateHistoricalTab(live_tab(), -1);
  ASSERT_EQ(1U, service_->entries().size());

  // Recreate the service and have it load the tabs.
  RecreateService();

  // One entry should be created.
  ASSERT_EQ(1U, service_->entries().size());

  const Entry* restored_entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, restored_entry->type);

  const Tab* restored_tab = static_cast<const Tab*>(restored_entry);
  // There should be 3 navs.
  ASSERT_EQ(3U, restored_tab->navigations.size());
  EXPECT_EQ(
      time_factory_->TimeNow().ToDeltaSinceWindowsEpoch().InMicroseconds(),
      restored_tab->timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds());
}

// Make sure we don't persist entries to disk that have post data. This
// differs from DontPersistPostData1 in that all the navigations have post
// data, so that nothing should be persisted.
TEST_F(TabRestoreServiceImplTest, DontLoadTwice) {
  AddThreeNavigations();

  // Have the service record the tab.
  service_->CreateHistoricalTab(live_tab(), -1);
  ASSERT_EQ(1U, service_->entries().size());

  // Recreate the service and have it load the tabs.
  RecreateService();

  SynchronousLoadTabsFromLastSession();

  // There should only be one entry.
  ASSERT_EQ(1U, service_->entries().size());
}

// Makes sure we load the previous session as necessary.
TEST_F(TabRestoreServiceImplTest, LoadPreviousSession) {
  CreateSessionServiceWithOneWindow(false);

  SessionServiceFactory::GetForProfile(profile())
      ->MoveCurrentSessionToLastSession();

  EXPECT_FALSE(service_->IsLoaded());

  SynchronousLoadTabsFromLastSession();

  // Make sure we get back one entry with one tab whose url is url1.
  ASSERT_EQ(1U, service_->entries().size());
  Entry* entry2 = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::WINDOW, entry2->type);
  sessions::tab_restore::Window* window =
      static_cast<sessions::tab_restore::Window*>(entry2);
  EXPECT_EQ(sessions::SessionWindow::TYPE_NORMAL, window->window_type);
  ASSERT_EQ(1U, window->tabs.size());
  EXPECT_EQ(0, window->timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds());
  EXPECT_EQ(0, window->selected_tab_index);
  ASSERT_EQ(1U, window->tabs[0]->navigations.size());
  EXPECT_EQ(0, window->tabs[0]->current_navigation_index);
  EXPECT_EQ(
      0,
      window->tabs[0]->timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds());
  EXPECT_TRUE(url1_ == window->tabs[0]->navigations[0].virtual_url());
}

// Makes sure we don't attempt to load previous sessions after a restore.
TEST_F(TabRestoreServiceImplTest, DontLoadAfterRestore) {
  CreateSessionServiceWithOneWindow(false);

  SessionServiceFactory::GetForProfile(profile())
      ->MoveCurrentSessionToLastSession();

  profile()->set_restored_last_session(true);

  SynchronousLoadTabsFromLastSession();

  // Because we restored a session TabRestoreService shouldn't load the tabs.
  ASSERT_EQ(0U, service_->entries().size());
}

// Makes sure we don't attempt to load previous sessions after a clean exit.
TEST_F(TabRestoreServiceImplTest, DontLoadAfterCleanExit) {
  CreateSessionServiceWithOneWindow(false);

  SessionServiceFactory::GetForProfile(profile())
      ->MoveCurrentSessionToLastSession();

  ExitTypeService::GetInstanceForProfile(profile())
      ->SetLastSessionExitTypeForTest(ExitType::kClean);

  SynchronousLoadTabsFromLastSession();

  ASSERT_EQ(0U, service_->entries().size());
}

// Makes sure we don't save sessions when saving history is disabled.
TEST_F(TabRestoreServiceImplTest, DontSaveWhenSavingIsDisabled) {
  profile()->GetPrefs()->SetBoolean(prefs::kSavingBrowserHistoryDisabled, true);

  CreateSessionServiceWithOneWindow(false);

  SessionServiceFactory::GetForProfile(profile())
      ->MoveCurrentSessionToLastSession();

  SynchronousLoadTabsFromLastSession();

  ASSERT_EQ(0U, service_->entries().size());
}

// Makes sure we don't attempt to load previous sessions when saving history is
// disabled.
TEST_F(TabRestoreServiceImplTest, DontLoadWhenSavingIsDisabled) {
  CreateSessionServiceWithOneWindow(false);

  SessionServiceFactory::GetForProfile(profile())
      ->MoveCurrentSessionToLastSession();

  profile()->GetPrefs()->SetBoolean(prefs::kSavingBrowserHistoryDisabled, true);

  SynchronousLoadTabsFromLastSession();

  ASSERT_EQ(0U, service_->entries().size());
}

// Makes sure toggling the policy mid-session immediately clears temporary
// in-memory tab restore entries and prevents subsequent entries.
TEST_F(TabRestoreServiceImplTest,
       SavingBrowserHistoryDisabledMidSessionClearsEntries) {
  AddThreeNavigations();

  // Have the service record a closed tab.
  service_->CreateHistoricalTab(live_tab(), -1);
  EXPECT_EQ(1U, service_->entries().size());

  // Enable the policy mid-session.
  profile()->GetPrefs()->SetBoolean(prefs::kSavingBrowserHistoryDisabled, true);

  // Temporary restore entries should be wiped immediately from memory for
  // privacy.
  EXPECT_EQ(0U, service_->entries().size());

  // Attempt to record another historical tab.
  AddThreeNavigations();
  std::optional<SessionID> result =
      service_->CreateHistoricalTab(live_tab(), -1);

  // New tab restores should be blocked.
  EXPECT_EQ(std::nullopt, result);
  EXPECT_EQ(0U, service_->entries().size());
}

// Regression test to ensure Window::show_state is set correctly when reading
// TabRestoreSession from saved state.
TEST_F(TabRestoreServiceImplTest, WindowShowStateIsSet) {
  CreateSessionServiceWithOneWindow(false);

  SessionServiceFactory::GetForProfile(profile())
      ->MoveCurrentSessionToLastSession();

  SynchronousLoadTabsFromLastSession();

  RecreateService();

  // There should be at least one window and its show state should be the
  // default.
  bool got_window = false;
  for (auto& entry : service_->entries()) {
    if (entry->type == sessions::tab_restore::Type::WINDOW) {
      got_window = true;
      Window* window = static_cast<Window*>(entry.get());
      EXPECT_EQ(window->show_state, ui::mojom::WindowShowState::kDefault);
    }
  }
  EXPECT_TRUE(got_window);
}

TEST_F(TabRestoreServiceImplTest, LoadPreviousSessionAndTabs) {
  CreateSessionServiceWithOneWindow(false);

  SessionServiceFactory::GetForProfile(profile())
      ->MoveCurrentSessionToLastSession();

  AddThreeNavigations();

  service_->CreateHistoricalTab(live_tab(), -1);

  RecreateService();

  // We should get back two entries, one from the previous session and one from
  // the tab restore service. The previous session entry should be first.
  ASSERT_EQ(2U, service_->entries().size());
  // The first entry should come from the session service.
  Entry* entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::WINDOW, entry->type);
  sessions::tab_restore::Window* window =
      static_cast<sessions::tab_restore::Window*>(entry);
  ASSERT_EQ(1U, window->tabs.size());
  EXPECT_EQ(0, window->selected_tab_index);
  EXPECT_EQ(0, window->timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds());
  ASSERT_EQ(1U, window->tabs[0]->navigations.size());
  EXPECT_EQ(0, window->tabs[0]->current_navigation_index);
  EXPECT_EQ(
      0,
      window->tabs[0]->timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds());
  EXPECT_TRUE(url1_ == window->tabs[0]->navigations[0].virtual_url());

  // Then the closed tab.
  entry = (++service_->entries().begin())->get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  Tab* tab = static_cast<Tab*>(entry);
  ASSERT_FALSE(tab->pinned);
  ASSERT_EQ(3U, tab->navigations.size());
  EXPECT_EQ(2, tab->current_navigation_index);
  EXPECT_EQ(
      time_factory_->TimeNow().ToDeltaSinceWindowsEpoch().InMicroseconds(),
      tab->timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds());
  EXPECT_TRUE(url1_ == tab->navigations[0].virtual_url());
  EXPECT_TRUE(url2_ == tab->navigations[1].virtual_url());
  EXPECT_TRUE(url3_ == tab->navigations[2].virtual_url());
}

// Make sure window bounds and workspace are properly loaded from the session
// service.
TEST_F(TabRestoreServiceImplTest, LoadWindowBoundsAndWorkspace) {
  constexpr gfx::Rect kBounds(10, 20, 640, 480);
  constexpr ui::mojom::WindowShowState kShowState =
      ui::mojom::WindowShowState::kMinimized;
  constexpr char kWorkspace[] = "workspace";

  CreateSessionServiceWithOneWindow(false);

  // Set the bounds, show state and workspace.
  SessionService* session_service =
      SessionServiceFactory::GetForProfile(profile());
  session_service->SetWindowBounds(window_id(), kBounds, kShowState);
  session_service->SetWindowWorkspace(window_id(), kWorkspace);

  session_service->MoveCurrentSessionToLastSession();

  AddThreeNavigations();

  service_->CreateHistoricalTab(live_tab(), -1);

  RecreateService();

  // We should get back two entries, one from the previous session and one from
  // the tab restore service. The previous session entry should be first.
  ASSERT_EQ(2U, service_->entries().size());

  // The first entry should come from the session service.
  Entry* entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::WINDOW, entry->type);
  sessions::tab_restore::Window* window =
      static_cast<sessions::tab_restore::Window*>(entry);
  ASSERT_EQ(kBounds, window->bounds);
  ASSERT_EQ(kShowState, window->show_state);
  ASSERT_EQ(kWorkspace, window->workspace);
  ASSERT_EQ(1U, window->tabs.size());
  EXPECT_EQ(0, window->selected_tab_index);
  EXPECT_FALSE(window->tabs[0]->pinned);
  ASSERT_EQ(1U, window->tabs[0]->navigations.size());
  EXPECT_EQ(0, window->tabs[0]->current_navigation_index);
  EXPECT_TRUE(url1_ == window->tabs[0]->navigations[0].virtual_url());

  // Then the closed tab.
  entry = (++service_->entries().begin())->get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  Tab* tab = static_cast<Tab*>(entry);
  ASSERT_FALSE(tab->pinned);
  ASSERT_EQ(3U, tab->navigations.size());
  EXPECT_EQ(2, tab->current_navigation_index);
  EXPECT_TRUE(url1_ == tab->navigations[0].virtual_url());
  EXPECT_TRUE(url2_ == tab->navigations[1].virtual_url());
  EXPECT_TRUE(url3_ == tab->navigations[2].virtual_url());
}

// Make sure window user title and app name are properly loaded from the session
// service after a crash or forced shutdown (crbug.com/569565958).
TEST_F(TabRestoreServiceImplTest, LoadWindowUserTitleAndAppName) {
  constexpr char kUserTitle[] = "My Work Task Window";
  constexpr char kAppName[] = "test-app";

  CreateSessionServiceWithOneWindow(false);

  SessionService* session_service =
      SessionServiceFactory::GetForProfile(profile());
  session_service->SetWindowUserTitle(window_id(), kUserTitle);
  session_service->SetWindowAppName(window_id(), kAppName);

  session_service->MoveCurrentSessionToLastSession();

  RecreateService();

  ASSERT_EQ(1U, service_->entries().size());
  Entry* entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::WINDOW, entry->type);
  sessions::tab_restore::Window* window =
      static_cast<sessions::tab_restore::Window*>(entry);
  EXPECT_EQ(kUserTitle, window->user_title);
  EXPECT_EQ(kAppName, window->app_name);
}

// Make sure pinned state is correctly loaded from session service.
TEST_F(TabRestoreServiceImplTest, LoadPreviousSessionAndTabsPinned) {
  CreateSessionServiceWithOneWindow(true);

  SessionServiceFactory::GetForProfile(profile())
      ->MoveCurrentSessionToLastSession();

  AddThreeNavigations();

  service_->CreateHistoricalTab(live_tab(), -1);

  RecreateService();

  // We should get back two entries, one from the previous session and one from
  // the tab restore service. The previous session entry should be first.
  ASSERT_EQ(2U, service_->entries().size());
  // The first entry should come from the session service.
  Entry* entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::WINDOW, entry->type);
  sessions::tab_restore::Window* window =
      static_cast<sessions::tab_restore::Window*>(entry);
  ASSERT_EQ(1U, window->tabs.size());
  EXPECT_EQ(0, window->selected_tab_index);
  EXPECT_TRUE(window->tabs[0]->pinned);
  ASSERT_EQ(1U, window->tabs[0]->navigations.size());
  EXPECT_EQ(0, window->tabs[0]->current_navigation_index);
  EXPECT_TRUE(url1_ == window->tabs[0]->navigations[0].virtual_url());

  // Then the closed tab.
  entry = (++service_->entries().begin())->get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
  Tab* tab = static_cast<Tab*>(entry);
  ASSERT_FALSE(tab->pinned);
  ASSERT_EQ(3U, tab->navigations.size());
  EXPECT_EQ(2, tab->current_navigation_index);
  EXPECT_TRUE(url1_ == tab->navigations[0].virtual_url());
  EXPECT_TRUE(url2_ == tab->navigations[1].virtual_url());
  EXPECT_TRUE(url3_ == tab->navigations[2].virtual_url());
}

// Creates kMaxEntries + 1 windows in the session service and makes sure we only
// get back kMaxEntries on restore.
TEST_F(TabRestoreServiceImplTest, ManyWindowsInSessionService) {
  CreateSessionServiceWithOneWindow(false);

  for (size_t i = 0; i < kMaxEntries; ++i)
    AddWindowWithOneTabToSessionService(false);

  SessionServiceFactory::GetForProfile(profile())
      ->MoveCurrentSessionToLastSession();

  AddThreeNavigations();

  service_->CreateHistoricalTab(live_tab(), -1);

  RecreateService();

  // We should get back kMaxEntries entries. We added more, but
  // TabRestoreService only allows up to kMaxEntries.
  ASSERT_EQ(static_cast<size_t>(kMaxEntries), service_->entries().size());

  // The first entry should come from the session service.
  Entry* entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::WINDOW, entry->type);
  sessions::tab_restore::Window* window =
      static_cast<sessions::tab_restore::Window*>(entry);
  ASSERT_EQ(1U, window->tabs.size());
  EXPECT_EQ(0, window->selected_tab_index);
  EXPECT_EQ(0, window->timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds());
  ASSERT_EQ(1U, window->tabs[0]->navigations.size());
  EXPECT_EQ(0, window->tabs[0]->current_navigation_index);
  EXPECT_EQ(
      0,
      window->tabs[0]->timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds());
  EXPECT_TRUE(url1_ == window->tabs[0]->navigations[0].virtual_url());
}

// Makes sure we restore timestamps correctly.
TEST_F(TabRestoreServiceImplTest, TimestampSurvivesRestore) {
  base::Time tab_timestamp(
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(123456789)));

  AddThreeNavigations();

  // Have the service record the tab.
  service_->CreateHistoricalTab(live_tab(), -1);

  // Make sure an entry was created.
  ASSERT_EQ(1U, service_->entries().size());

  // Make sure the entry matches.
  std::vector<SerializedNavigationEntry> old_navigations;
  {
    // |entry|/|tab| doesn't survive after RecreateService().
    Entry* entry = service_->entries().front().get();
    ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
    Tab* tab = static_cast<Tab*>(entry);
    tab->timestamp = tab_timestamp;
    old_navigations = tab->navigations;
  }

  EXPECT_EQ(3U, old_navigations.size());
  for (size_t i = 0; i < old_navigations.size(); ++i) {
    EXPECT_FALSE(old_navigations[i].timestamp().is_null());
  }

  // Set this, otherwise previous session won't be loaded.
  ExitTypeService::GetInstanceForProfile(profile())
      ->SetLastSessionExitTypeForTest(ExitType::kCrashed);

  RecreateService();

  // One entry should be created.
  ASSERT_EQ(1U, service_->entries().size());

  // And verify the entry.
  Entry* restored_entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, restored_entry->type);
  Tab* restored_tab = static_cast<Tab*>(restored_entry);
  EXPECT_EQ(
      tab_timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds(),
      restored_tab->timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds());
  ASSERT_EQ(old_navigations.size(), restored_tab->navigations.size());
  for (size_t i = 0; i < restored_tab->navigations.size(); ++i) {
    EXPECT_EQ(old_navigations[i].timestamp(),
              restored_tab->navigations[i].timestamp());
  }
}

// Makes sure we restore status codes correctly.
TEST_F(TabRestoreServiceImplTest, StatusCodesSurviveRestore) {
  AddThreeNavigations();

  // Have the service record the tab.
  service_->CreateHistoricalTab(live_tab(), -1);

  // Make sure an entry was created.
  ASSERT_EQ(1U, service_->entries().size());

  // Make sure the entry matches.
  std::vector<sessions::SerializedNavigationEntry> old_navigations;
  {
    // |entry|/|tab| doesn't survive after RecreateService().
    Entry* entry = service_->entries().front().get();
    ASSERT_EQ(sessions::tab_restore::Type::TAB, entry->type);
    Tab* tab = static_cast<Tab*>(entry);
    old_navigations = tab->navigations;
  }

  EXPECT_EQ(3U, old_navigations.size());
  for (size_t i = 0; i < old_navigations.size(); ++i) {
    EXPECT_EQ(200, old_navigations[i].http_status_code());
  }

  // Set this, otherwise previous session won't be loaded.
  ExitTypeService::GetInstanceForProfile(profile())
      ->SetLastSessionExitTypeForTest(ExitType::kCrashed);

  RecreateService();

  // One entry should be created.
  ASSERT_EQ(1U, service_->entries().size());

  // And verify the entry.
  Entry* restored_entry = service_->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, restored_entry->type);
  Tab* restored_tab = static_cast<Tab*>(restored_entry);
  ASSERT_EQ(old_navigations.size(), restored_tab->navigations.size());
  for (size_t i = 0; i < restored_tab->navigations.size(); ++i) {
    EXPECT_EQ(200, restored_tab->navigations[i].http_status_code());
  }
}

TEST_F(TabRestoreServiceImplTest, PruneEntries) {
  service_->ClearEntries();
  ASSERT_TRUE(service_->entries().empty());

  const size_t max_entries = kMaxEntries;
  for (size_t i = 0; i < max_entries + 5; i++) {
    SerializedNavigationEntry navigation = ContentTestHelper::CreateNavigation(
        base::StringPrintf("http://%d", static_cast<int>(i)),
        base::NumberToString(i));

    auto tab = std::make_unique<Tab>();
    tab->navigations.push_back(navigation);
    tab->current_navigation_index = 0;

    mutable_entries()->push_back(std::move(tab));
  }

  // Only keep kMaxEntries around.
  EXPECT_EQ(max_entries + 5, service_->entries().size());
  PruneEntries();
  EXPECT_EQ(max_entries, service_->entries().size());
  // Pruning again does nothing.
  PruneEntries();
  EXPECT_EQ(max_entries, service_->entries().size());

  // Prune older first.
  const char kRecentUrl[] = "http://recent";
  SerializedNavigationEntry navigation =
      ContentTestHelper::CreateNavigation(kRecentUrl, "Most recent");
  auto tab = std::make_unique<Tab>();
  tab->navigations.push_back(navigation);
  tab->current_navigation_index = 0;
  mutable_entries()->push_front(std::move(tab));
  EXPECT_EQ(max_entries + 1, service_->entries().size());
  PruneEntries();
  EXPECT_EQ(max_entries, service_->entries().size());
  EXPECT_EQ(GURL(kRecentUrl), static_cast<Tab&>(*service_->entries().front())
                                  .navigations[0]
                                  .virtual_url());

  // Ignore NTPs.
  navigation = ContentTestHelper::CreateNavigation(chrome::kChromeUINewTabURL,
                                                   "New tab");

  tab = std::make_unique<Tab>();
  tab->navigations.push_back(navigation);
  tab->current_navigation_index = 0;
  mutable_entries()->push_front(std::move(tab));

  EXPECT_EQ(max_entries + 1, service_->entries().size());
  PruneEntries();
  EXPECT_EQ(max_entries, service_->entries().size());
  EXPECT_EQ(GURL(kRecentUrl), static_cast<Tab&>(*service_->entries().front())
                                  .navigations[0]
                                  .virtual_url());

  // Don't prune pinned NTPs.
  tab = std::make_unique<Tab>();
  tab->pinned = true;
  tab->current_navigation_index = 0;
  tab->navigations.push_back(navigation);
  mutable_entries()->push_front(std::move(tab));
  EXPECT_EQ(max_entries + 1, service_->entries().size());
  PruneEntries();
  EXPECT_EQ(max_entries, service_->entries().size());
  EXPECT_EQ(chrome::ChromeUINewTabURLAsGURL(),
            static_cast<Tab*>(service_->entries().front().get())
                ->navigations[0]
                .virtual_url());

  // Don't prune NTPs that have multiple navigations.
  // (Erase the last NTP first.)
  mutable_entries()->erase(mutable_entries()->begin());
  tab = std::make_unique<Tab>();
  tab->current_navigation_index = 1;
  tab->navigations.push_back(navigation);
  tab->navigations.push_back(navigation);
  mutable_entries()->push_front(std::move(tab));
  EXPECT_EQ(max_entries, service_->entries().size());
  PruneEntries();
  EXPECT_EQ(max_entries, service_->entries().size());
  EXPECT_EQ(chrome::ChromeUINewTabURLAsGURL(),
            static_cast<Tab*>(service_->entries().front().get())
                ->navigations[1]
                .virtual_url());
}

// Regression test for crbug.com/40122191
TEST_F(TabRestoreServiceImplTest, PruneIsCalled) {
  CreateSessionServiceWithOneWindow(false);

  SessionServiceFactory::GetForProfile(profile())
      ->MoveCurrentSessionToLastSession();

  profile()->set_restored_last_session(true);

  const size_t max_entries = kMaxEntries;
  for (size_t i = 0; i < max_entries + 5; i++) {
    NavigateAndCommit(
        GURL(base::StringPrintf("http://%d", static_cast<int>(i))));
    service_->CreateHistoricalTab(live_tab(), -1);
  }

  EXPECT_EQ(max_entries, service_->entries().size());
  // This should not crash.
  SynchronousLoadTabsFromLastSession();
  EXPECT_EQ(max_entries, service_->entries().size());
}

// Makes sure invoking LoadTabsFromLastSession() when the max number of entries
// have been added results in IsLoaded() returning true and notifies observers.
TEST_F(TabRestoreServiceImplTest, GoToLoadedWhenHaveMaxEntries) {
  const size_t max_entries = kMaxEntries;
  for (size_t i = 0; i < max_entries + 5; i++) {
    NavigateAndCommit(
        GURL(base::StringPrintf("http://%d", static_cast<int>(i))));
    service_->CreateHistoricalTab(live_tab(), -1);
  }

  EXPECT_FALSE(service_->IsLoaded());
  EXPECT_EQ(max_entries, service_->entries().size());
  SynchronousLoadTabsFromLastSession();
  EXPECT_TRUE(service_->IsLoaded());
}

// Ensures tab group data is restored from previous session.
TEST_F(TabRestoreServiceImplTest, TabGroupsRestoredFromSessionData) {
  CreateSessionServiceWithOneWindow(false);

  auto group = tab_groups::TabGroupId::GenerateNew();
  auto group_visual_data = tab_groups::TabGroupVisualData(
      u"Foo", tab_groups::TabGroupColorId::kBlue);
  AddWindowWithOneTabToSessionService(false, group, group_visual_data);

  SessionServiceFactory::GetForProfile(profile())
      ->MoveCurrentSessionToLastSession();
  EXPECT_FALSE(service_->IsLoaded());
  SynchronousLoadTabsFromLastSession();

  ASSERT_EQ(2u, service_->entries().size());
  Entry* entry = service_->entries().back().get();
  ASSERT_EQ(sessions::tab_restore::Type::WINDOW, entry->type);
  auto* window = static_cast<sessions::tab_restore::Window*>(entry);
  ASSERT_EQ(1u, window->tabs.size());
  EXPECT_EQ(group, window->tabs[0]->group);
  EXPECT_EQ(group_visual_data, window->tab_groups[group]->visual_data);
}

// Ensures tab extra data is restored from previous session.
TEST_F(TabRestoreServiceImplTest, TabExtraDataRestoredFromSessionData) {
  const char kSampleKey[] = "test";
  const char kSampleData[] = "true";

  CreateSessionServiceWithOneWindow(false);
  AddWindowWithOneTabToSessionService(false);

  SessionService* session_service =
      SessionServiceFactory::GetForProfile(profile());
  session_service->AddTabExtraData(window_id(), tab_id(), kSampleKey,
                                   kSampleData);

  SessionServiceFactory::GetForProfile(profile())
      ->MoveCurrentSessionToLastSession();
  EXPECT_FALSE(service_->IsLoaded());
  SynchronousLoadTabsFromLastSession();

  ASSERT_EQ(2U, service_->entries().size());
  Entry* entry = service_->entries().back().get();
  ASSERT_EQ(sessions::tab_restore::Type::WINDOW, entry->type);
  auto* window = static_cast<sessions::tab_restore::Window*>(entry);
  ASSERT_EQ(1U, window->tabs.size());
  ASSERT_EQ(1U, window->tabs[0]->extra_data.size());
  EXPECT_EQ(kSampleData, window->tabs[0]->extra_data[kSampleKey]);
}

// Ensures split tab data is saved as an entry type, that the correct tabs
// are restored, and that the creation and suppression of tabs is handled
// correctly.
TEST_F(TabRestoreServiceImplWithMockClientTest, SplitCreationAndSuppression) {
  testing::NiceMock<MockLiveTabContext> mock_live_tab_context;
  testing::NiceMock<MockLiveTab> mock_tab1, mock_tab2;
  split_tabs::SplitTabId split_id = split_tabs::SplitTabId::GenerateNew();

  SetupMockSplit(&mock_live_tab_context, &mock_tab1, &mock_tab2,
                 GURL("http://split1"), GURL("http://split2"), split_id);

  // Create the Historical Split
  service_->CreateHistoricalSplit(&mock_live_tab_context, split_id);
  ASSERT_EQ(1U, service_->entries().size());
  ASSERT_EQ(sessions::tab_restore::Type::SPLIT,
            service_->entries().front()->type);

  // Simulate closure of the component tabs. Verify that the system prevents
  // duplicate history creation.
  EXPECT_FALSE(service_->CreateHistoricalTab(&mock_tab1, 0).has_value());
  EXPECT_FALSE(service_->CreateHistoricalTab(&mock_tab2, 1).has_value());
  EXPECT_EQ(1U, service_->entries().size());

  // Verify that a third unrelated tab is not suppressed while the split
  // closure is active.
  testing::NiceMock<MockLiveTab> mock_tab3;
  ON_CALL(mock_tab3, GetSessionID())
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(mock_tab3, GetEntryCount()).WillByDefault(Return(1));
  ON_CALL(mock_tab3, GetEntryAtIndex(_))
      .WillByDefault(Return(
          sessions::ContentTestHelper::CreateNavigation("http://tab3", "T3")));
  EXPECT_TRUE(service_->CreateHistoricalTab(&mock_tab3, 2).has_value());
  EXPECT_EQ(2U, service_->entries().size());

  // An additional closure attempt on the same tab now processes normally as a
  // standard tab entry.
  service_->SplitClosed(split_id);
  EXPECT_TRUE(service_->CreateHistoricalTab(&mock_tab1, 0).has_value());
  ASSERT_EQ(3U, service_->entries().size());
  EXPECT_EQ(sessions::tab_restore::Type::TAB,
            service_->entries().front()->type);
}

TEST_F(TabRestoreServiceImplWithMockClientTest, SplitVisualDataPersistence) {
  testing::NiceMock<MockLiveTabContext> mock_live_tab_context;
  testing::NiceMock<MockLiveTab> mock_tab1, mock_tab2;
  split_tabs::SplitTabId split_id = split_tabs::SplitTabId::GenerateNew();

  SetupMockSplit(&mock_live_tab_context, &mock_tab1, &mock_tab2,
                 GURL("http://split1"), GURL("http://split2"), split_id);

  ON_CALL(mock_live_tab_context, AddRestoredTab(_, _, _, _, _))
      .WillByDefault(testing::Return(&mock_tab1));

  split_tabs::SplitTabVisualData visual_data(
      split_tabs::SplitTabLayout::kStacked, 0.3);

  ON_CALL(mock_live_tab_context, GetVisualDataForSplit(split_id))
      .WillByDefault(testing::Return(&visual_data));

  // Create the Historical Split
  service_->CreateHistoricalSplit(&mock_live_tab_context, split_id);
  ASSERT_EQ(1U, service_->entries().size());

  auto& entry = service_->entries().front();
  ASSERT_EQ(sessions::tab_restore::Type::SPLIT, entry->type);

  auto* split_entry = static_cast<sessions::tab_restore::Split*>(entry.get());
  EXPECT_EQ(visual_data, split_entry->visual_data);

  // Now verify that restoring the split passes the correct visual data.
  EXPECT_CALL(mock_live_tab_context,
              ReconstructSplit(_, _, split_id, testing::Eq(visual_data)))
      .Times(1);

  service_->RestoreEntryById(
      &mock_live_tab_context, entry->id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
}

TEST_F(TabRestoreServiceImplWithMockClientTest,
       WindowSplitVisualDataPersistence) {
  testing::NiceMock<MockLiveTabContext> mock_live_tab_context;
  testing::NiceMock<MockLiveTab> mock_tab1, mock_tab2;
  split_tabs::SplitTabId split_id = split_tabs::SplitTabId::GenerateNew();

  SetupMockSplit(&mock_live_tab_context, &mock_tab1, &mock_tab2,
                 GURL("http://split1"), GURL("http://split2"), split_id);

  ON_CALL(mock_live_tab_context, AddRestoredTab(_, _, _, _, _))
      .WillByDefault(testing::Return(&mock_tab1));

  split_tabs::SplitTabVisualData visual_data(
      split_tabs::SplitTabLayout::kStacked, 0.3);

  ON_CALL(mock_live_tab_context, GetVisualDataForSplit(split_id))
      .WillByDefault(testing::Return(&visual_data));

  ON_CALL(mock_live_tab_context, GetWindowType)
      .WillByDefault(testing::Return(sessions::SessionWindow::TYPE_NORMAL));

  ON_CALL(*mock_tab_restore_service_client_,
          CreateLiveTabContext(_, _, _, _, _, _, _, _))
      .WillByDefault(testing::Return(&mock_live_tab_context));

  // Create the Historical Window (via BrowserClosing)
  service_->BrowserClosing(&mock_live_tab_context);
  ASSERT_EQ(1U, service_->entries().size());

  auto& entry = service_->entries().front();
  ASSERT_EQ(sessions::tab_restore::Type::WINDOW, entry->type);

  auto* window_entry = static_cast<sessions::tab_restore::Window*>(entry.get());
  ASSERT_EQ(2U, window_entry->tabs.size());

  // Verify that the tabs inside the window preserved the split visual data.
  EXPECT_EQ(split_id, window_entry->tabs[0]->split_id);
  EXPECT_EQ(visual_data, window_entry->tabs[0]->split_visual_data);

  // Now verify that restoring the window passes the correct visual data.
  EXPECT_CALL(mock_live_tab_context,
              ReconstructSplit(_, _, split_id, testing::Eq(visual_data)))
      .Times(1);

  service_->RestoreEntryById(
      &mock_live_tab_context, entry->id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
}

TEST_F(TabRestoreServiceImplWithMockClientTest,
       SplitVisualDataPersistenceAfterRestart) {
  ON_CALL(*mock_tab_restore_service_client_, ShouldTrackURLForRestore(_))
      .WillByDefault(testing::Return(true));

  testing::NiceMock<MockLiveTabContext> mock_live_tab_context;
  testing::NiceMock<MockLiveTab> mock_tab1, mock_tab2;
  split_tabs::SplitTabId split_id = split_tabs::SplitTabId::GenerateNew();

  SetupMockSplit(&mock_live_tab_context, &mock_tab1, &mock_tab2,
                 GURL("http://split1"), GURL("http://split2"), split_id);

  ON_CALL(mock_live_tab_context, AddRestoredTab(_, _, _, _, _))
      .WillByDefault(testing::Return(&mock_tab1));

  split_tabs::SplitTabVisualData visual_data(
      split_tabs::SplitTabLayout::kStacked, 0.3);

  ON_CALL(mock_live_tab_context, GetVisualDataForSplit(split_id))
      .WillByDefault(testing::Return(&visual_data));

  // Create the Historical Split
  service_->CreateHistoricalSplit(&mock_live_tab_context, split_id);
  ASSERT_EQ(1U, service_->entries().size());

  RecreateService();

  // Set expectation on the new mock client created inside RecreateService.
  ON_CALL(*mock_tab_restore_service_client_, ShouldTrackURLForRestore(_))
      .WillByDefault(testing::Return(true));

  // Verify the split visual data survived the restart.
  ASSERT_EQ(1U, service_->entries().size());
  auto& entry = service_->entries().front();
  ASSERT_EQ(sessions::tab_restore::Type::SPLIT, entry->type);

  auto* split_entry = static_cast<sessions::tab_restore::Split*>(entry.get());
  EXPECT_EQ(visual_data, split_entry->visual_data);

  // Now verify that restoring the split after restart passes the correct visual
  // data.
  EXPECT_CALL(mock_live_tab_context,
              ReconstructSplit(_, _, split_id, testing::Eq(visual_data)))
      .Times(1);

  service_->RestoreEntryById(
      &mock_live_tab_context, entry->id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
}

TEST_F(TabRestoreServiceImplWithMockClientTest,
       RejectedSplitRestoreDoesNotScheduleSave) {
  ON_CALL(*mock_tab_restore_service_client_, ShouldTrackURLForRestore(_))
      .WillByDefault(Return(true));
  testing::NiceMock<MockLiveTabContext> context;
  testing::NiceMock<MockLiveTab> tab1, tab2;
  const auto split_id = split_tabs::SplitTabId::GenerateNew();
  SetupMockSplit(&context, &tab1, &tab2, url1_, url2_, split_id);
  service_->CreateHistoricalSplit(&context, split_id);
  ASSERT_EQ(1u, service_->entries().size());
  const SessionID id = service_->entries().front()->id;
  auto* storage = service_->command_storage_manager_for_testing();
  storage->Save();

  EXPECT_CALL(*mock_tab_restore_service_client_,
              CreateLiveTabContext(_, _, _, _, _, _, _, _))
      .WillOnce(Return(nullptr));
  EXPECT_THAT(service_->RestoreEntryById(nullptr, id,
                                         WindowOpenDisposition::kNewWindow),
              FieldsAre(RestoreStatus::kWindowCreationFailed, IsEmpty()));
  EXPECT_TRUE(storage->pending_commands().empty());
  EXPECT_FALSE(storage->pending_reset());

  RecreateService();
  ASSERT_EQ(1u, service_->entries().size());
  const Entry& entry = *service_->entries().front();
  ASSERT_EQ(sessions::tab_restore::SPLIT, entry.type);
  const auto& split = static_cast<const sessions::tab_restore::Split&>(entry);
  EXPECT_EQ(id, split.original_id);
  EXPECT_EQ(2u, split.tabs.size());
}

TEST_F(TabRestoreServiceImplWithMockClientTest,
       PartialWindowRestoreBeforeFirstSavePreservesPendingWindow) {
  ON_CALL(*mock_tab_restore_service_client_, ShouldTrackURLForRestore(_))
      .WillByDefault(Return(true));

  // Flush the initial full rewrite while the history is empty. The window's
  // first save must depend on the pending entry count, not a full rewrite.
  auto* storage = service_->command_storage_manager_for_testing();
  service_->ClearEntries();
  storage->Save();

  testing::NiceMock<MockLiveTabContext> closing_context;
  testing::NiceMock<MockLiveTab> tab1, tab2;
  ON_CALL(closing_context, GetSessionID())
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(closing_context, GetTabCount()).WillByDefault(Return(2));
  ON_CALL(closing_context, GetLiveTabAt(0)).WillByDefault(Return(&tab1));
  ON_CALL(closing_context, GetLiveTabAt(1)).WillByDefault(Return(&tab2));
  ON_CALL(tab1, GetEntryCount()).WillByDefault(Return(1));
  ON_CALL(tab2, GetEntryCount()).WillByDefault(Return(1));
  ON_CALL(tab1, GetEntryAtIndex(0))
      .WillByDefault(
          Return(ContentTestHelper::CreateNavigation(url1_.spec(), "first")));
  ON_CALL(tab2, GetEntryAtIndex(0))
      .WillByDefault(
          Return(ContentTestHelper::CreateNavigation(url2_.spec(), "second")));

  const std::optional<SessionID> parent_id =
      service_->BrowserClosing(&closing_context);
  ASSERT_TRUE(parent_id.has_value());
  service_->BrowserClosed(&closing_context);
  ASSERT_EQ(1u, service_->entries().size());
  const Entry& entry = *service_->entries().front();
  ASSERT_EQ(sessions::tab_restore::WINDOW, entry.type);
  const auto& window = static_cast<const Window&>(entry);
  ASSERT_EQ(2u, window.tabs.size());
  const SessionID remaining_id = window.tabs[1]->id;

  testing::NiceMock<MockLiveTabContext> context;
  ON_CALL(context, GetSessionID())
      .WillByDefault(Return(SessionID::NewUnique()));
  EXPECT_CALL(context,
              AddRestoredTab(testing::Ref(*window.tabs[0]), _, _, _, _))
      .WillOnce(Return(&tab1));
  ASSERT_THAT(
      service_->RestoreEntryById(&context, window.tabs[0]->id,
                                 WindowOpenDisposition::kNewForegroundTab),
      FieldsAre(RestoreStatus::kRestored, ElementsAre(&tab1)));

  // The child was removed, but the same top-level window is still pending.
  ASSERT_EQ(1u, service_->entries().size());
  ASSERT_EQ(*parent_id, service_->entries().front()->id);
  ASSERT_FALSE(storage->pending_reset());
  storage->Save();
  RecreateService();

  ASSERT_EQ(1u, service_->entries().size());
  const Entry& reloaded = *service_->entries().front();
  ASSERT_EQ(sessions::tab_restore::WINDOW, reloaded.type);
  EXPECT_EQ(*parent_id, reloaded.original_id);
  const auto& reloaded_window = static_cast<const Window&>(reloaded);
  ASSERT_EQ(1u, reloaded_window.tabs.size());
  const Tab& tab = *reloaded_window.tabs[0];
  EXPECT_EQ(remaining_id, tab.original_id);
  ASSERT_EQ(1u, tab.navigations.size());
  EXPECT_EQ(url2_, tab.navigations[0].virtual_url());
}

TEST_F(TabRestoreServiceImplWithMockClientTest, RestoreOneTabFromSplit) {
  testing::NiceMock<MockLiveTabContext> mock_live_tab_context;
  testing::NiceMock<MockLiveTab> mock_tab1, mock_tab2;
  split_tabs::SplitTabId split_id = split_tabs::SplitTabId::GenerateNew();

  SetupMockSplit(&mock_live_tab_context, &mock_tab1, &mock_tab2,
                 GURL("http://split1"), GURL("http://split2"), split_id);

  EXPECT_CALL(mock_live_tab_context, AddRestoredTab(_, _, _, _, _))
      .WillOnce(Return(&mock_tab1))
      .WillOnce(Return(&mock_tab2));

  // Create the Historical Split
  service_->CreateHistoricalSplit(&mock_live_tab_context, split_id);
  ASSERT_EQ(1U, service_->entries().size());

  auto& entry = service_->entries().front();
  ASSERT_EQ(sessions::tab_restore::Type::SPLIT, entry->type);

  auto* split_entry = static_cast<sessions::tab_restore::Split*>(entry.get());
  ASSERT_EQ(2U, split_entry->tabs.size());

  const SessionID tab1_id = split_entry->tabs[0]->id;
  const SessionID tab2_id = split_entry->tabs[1]->id;

  // Restore only tab1 from the split.
  ASSERT_THAT(
      service_->RestoreEntryById(&mock_live_tab_context, tab1_id,
                                 WindowOpenDisposition::kNewForegroundTab),
      FieldsAre(RestoreStatus::kRestored, ElementsAre(&mock_tab1)));

  // Verify the Split entry has been replaced by the remaining tab entry.
  ASSERT_EQ(1U, service_->entries().size());
  auto& remaining_entry = service_->entries().front();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, remaining_entry->type);

  auto* tab_entry =
      static_cast<sessions::tab_restore::Tab*>(remaining_entry.get());
  EXPECT_EQ(tab2_id, tab_entry->id);
  EXPECT_EQ(std::nullopt, tab_entry->split_id);
  EXPECT_EQ(std::nullopt, tab_entry->split_visual_data);

  // The sibling is still restorable as a standalone tab.
  EXPECT_THAT(
      service_->RestoreEntryById(&mock_live_tab_context, tab2_id,
                                 WindowOpenDisposition::kNewForegroundTab),
      FieldsAre(RestoreStatus::kRestored, ElementsAre(&mock_tab2)));

  EXPECT_TRUE(service_->entries().empty());
}

TEST_F(TabRestoreServiceImplWithMockClientTest,
       RestoreOneTabFromSplitByOriginalId) {
  testing::NiceMock<MockLiveTabContext> context;
  testing::NiceMock<MockLiveTab> tab1, tab2;
  const auto split_id = split_tabs::SplitTabId::GenerateNew();
  SetupMockSplit(&context, &tab1, &tab2, url1_, url2_, split_id);
  service_->CreateHistoricalSplit(&context, split_id);
  ASSERT_EQ(1u, service_->entries().size());
  Entry& entry = *service_->entries().front();
  ASSERT_EQ(sessions::tab_restore::SPLIT, entry.type);
  auto& split = static_cast<sessions::tab_restore::Split&>(entry);
  ASSERT_EQ(2u, split.tabs.size());
  const SessionID original_id = SessionID::NewUnique();
  split.tabs[1]->original_id = original_id;
  const SessionID sibling_id = split.tabs[0]->id;

  EXPECT_CALL(context, AddRestoredTab(testing::Ref(*split.tabs[1]), _, _, _, _))
      .WillOnce(Return(&tab2));
  EXPECT_THAT(
      service_->RestoreEntryById(&context, original_id,
                                 WindowOpenDisposition::kNewForegroundTab),
      FieldsAre(RestoreStatus::kRestored, ElementsAre(&tab2)));
  ASSERT_EQ(1u, service_->entries().size());
  EXPECT_EQ(sessions::tab_restore::TAB, service_->entries().front()->type);
  EXPECT_EQ(sibling_id, service_->entries().front()->id);
}

TEST_F(TabRestoreServiceImplWithMockClientTest,
       DontCreateGroupEntryWhileRestoring) {
  ON_CALL(*mock_tab_restore_service_client_, ShouldTrackURLForRestore(_))
      .WillByDefault(Return(true));

  // Create a group entry with two tabs and place it at the back of the list so
  // that it would be the first entry dropped if the list were ever pruned.
  auto group = std::make_unique<sessions::tab_restore::Group>();
  group->group_id = tab_groups::TabGroupId::GenerateNew();
  for (int i = 0; i < 2; ++i) {
    auto tab = std::make_unique<Tab>();
    tab->navigations.push_back(ContentTestHelper::CreateNavigation(
        base::StringPrintf("http://group/%d", i), "title"));
    tab->current_navigation_index = 0;
    group->tabs.push_back(std::move(tab));
  }
  const SessionID group_entry_id = group->id;
  mutable_entries()->push_back(std::move(group));

  // Fill the rest of the list up to kMaxEntries with tab entries that are
  // newer than the group entry.
  const size_t max_entries = kMaxEntries;
  for (size_t i = 0; i < max_entries - 1; ++i) {
    auto tab = std::make_unique<Tab>();
    tab->navigations.push_back(ContentTestHelper::CreateNavigation(
        base::StringPrintf("http://%d", static_cast<int>(i)), "title"));
    tab->current_navigation_index = 0;
    mutable_entries()->push_front(std::move(tab));
  }
  ASSERT_EQ(max_entries, service_->entries().size());

  // A separate context that simulates a tab group closure being committed
  // while the restore below is in progress.
  testing::NiceMock<MockLiveTabContext> closing_context;
  testing::NiceMock<MockLiveTab> closing_tab;
  tab_groups::TabGroupId closing_group_id =
      tab_groups::TabGroupId::GenerateNew();
  tab_groups::TabGroupVisualData closing_group_visual_data;
  ON_CALL(closing_context, GetSessionID())
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(closing_context, GetTabCount()).WillByDefault(Return(1));
  ON_CALL(closing_context, GetTabGroupForTab(0))
      .WillByDefault(Return(closing_group_id));
  ON_CALL(closing_context, GetVisualDataForGroup(_))
      .WillByDefault(Return(&closing_group_visual_data));
  ON_CALL(closing_context, GetLiveTabAt(0)).WillByDefault(Return(&closing_tab));
  ON_CALL(closing_tab, GetEntryCount()).WillByDefault(Return(1));
  ON_CALL(closing_tab, GetEntryAtIndex(_))
      .WillByDefault(
          Return(ContentTestHelper::CreateNavigation("http://closing", "T")));

  // Restoring a tab can synchronously commit pending tab group closures, which
  // calls back into CreateHistoricalGroup. The service must not add a new
  // entry while a restore is already in progress.
  testing::NiceMock<MockLiveTabContext> restore_context;
  int restored_tab_count = 0;
  ON_CALL(restore_context, AddRestoredTab(_, _, _, _, _))
      .WillByDefault([&](const sessions::tab_restore::Tab&, int, bool, bool,
                         sessions::tab_restore::Type) -> sessions::LiveTab* {
        ++restored_tab_count;
        EXPECT_TRUE(service_->IsRestoring());
        EXPECT_EQ(std::nullopt, service_->CreateHistoricalGroup(
                                    &closing_context, closing_group_id));
        EXPECT_EQ(group_entry_id, service_->entries().back()->id);
        return nullptr;
      });

  service_->RestoreEntryById(
      &restore_context, group_entry_id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);

  EXPECT_EQ(2, restored_tab_count);
  EXPECT_EQ(max_entries - 1, service_->entries().size());
}

// A promotion that arrives while another entry is being restored must still be
// applied. Otherwise the promoted group's closed tabs would stay ephemeral and
// be written to disk without their group.
TEST_F(TabRestoreServiceImplWithMockClientTest,
       PromoteEphemeralTabGroupWhileRestoring) {
  const tab_groups::TabGroupId group_id = tab_groups::TabGroupId::GenerateNew();

  // An entry closed while `group_id` was ephemeral.
  auto ephemeral_tab = std::make_unique<Tab>();
  ephemeral_tab->navigations.push_back(
      ContentTestHelper::CreateNavigation("http://ephemeral", "E"));
  ephemeral_tab->current_navigation_index = 0;
  ephemeral_tab->ephemeral_group = group_id;
  const Tab* ephemeral_tab_ptr = ephemeral_tab.get();
  mutable_entries()->push_back(std::move(ephemeral_tab));

  // An unrelated entry that will be restored, plus one more for a baseline
  // restore without promotion.
  auto tab_to_restore = std::make_unique<Tab>();
  tab_to_restore->navigations.push_back(
      ContentTestHelper::CreateNavigation("http://restore", "R"));
  tab_to_restore->current_navigation_index = 0;
  const SessionID tab_to_restore_id = tab_to_restore->id;
  mutable_entries()->push_front(std::move(tab_to_restore));
  auto baseline_tab = std::make_unique<Tab>();
  baseline_tab->navigations.push_back(
      ContentTestHelper::CreateNavigation("http://baseline", "B"));
  baseline_tab->current_navigation_index = 0;
  const SessionID baseline_tab_id = baseline_tab->id;
  mutable_entries()->push_front(std::move(baseline_tab));

  ChangeCounter change_counter;
  service_->AddObserver(&change_counter);

  // How many notifications a plain restore sends.
  testing::NiceMock<MockLiveTabContext> baseline_context;
  service_->RestoreEntryById(
      &baseline_context, baseline_tab_id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  const int notifications_per_restore = change_counter.count;
  change_counter.count = 0;

  // Promote the group from inside the restore, as a re-entrant call would.
  const tab_groups::TabGroupVisualData promoted_visuals(
      u"Promoted", tab_groups::TabGroupColorId::kBlue);
  testing::NiceMock<MockLiveTabContext> restore_context;
  ON_CALL(restore_context, AddRestoredTab(_, _, _, _, _))
      .WillByDefault([&](const Tab&, int, bool, bool,
                         sessions::tab_restore::Type) -> sessions::LiveTab* {
        EXPECT_TRUE(service_->IsRestoring());
        service_->PromoteEphemeralTabGroup(group_id, promoted_visuals);
        return nullptr;
      });
  service_->RestoreEntryById(
      &restore_context, tab_to_restore_id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  service_->RemoveObserver(&change_counter);

  // The promotion must not add a notification mid-restore; the restore's own
  // notifications cover it.
  EXPECT_EQ(notifications_per_restore, change_counter.count);

  ASSERT_EQ(1U, service_->entries().size());
  ASSERT_EQ(ephemeral_tab_ptr, service_->entries().front().get());
  EXPECT_EQ(std::nullopt, ephemeral_tab_ptr->ephemeral_group);
  EXPECT_EQ(group_id, ephemeral_tab_ptr->group);
  EXPECT_EQ(promoted_visuals, ephemeral_tab_ptr->group_visual_data);
}

// Restoring a window with a tab that's closed again before the restore
// completes (e.g. while the browser window is being shown) excludes that tab
// from the returned vector.
TEST_F(TabRestoreServiceImplWithMockClientTest,
       RestoreWindowEntryOmitsTabsClosedDuringRestore) {
  // Create a window entry with three tabs.
  auto window = std::make_unique<Window>();
  for (int i = 0; i < 3; ++i) {
    auto tab = std::make_unique<Tab>();
    tab->navigations.push_back(ContentTestHelper::CreateNavigation(
        base::StringPrintf("http://%d", i), base::NumberToString(i)));
    tab->current_navigation_index = 0;
    window->tabs.push_back(std::move(tab));
  }
  window->selected_tab_index = 0;
  const SessionID entry_id = window->id;
  mutable_entries()->push_back(std::move(window));

  testing::NiceMock<MockLiveTabContext> restore_context;
  ON_CALL(restore_context, GetSessionID())
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(*mock_tab_restore_service_client_,
          CreateLiveTabContext(_, _, _, _, _, _, _, _))
      .WillByDefault(Return(&restore_context));

  auto restored_tab1 = std::make_unique<testing::NiceMock<MockLiveTab>>();
  auto restored_tab2 = std::make_unique<testing::NiceMock<MockLiveTab>>();
  // A tab that can't be created for a tab entry should be excluded from the
  // list, rather than included as a nullptr.
  EXPECT_CALL(restore_context, AddRestoredTab(_, _, _, _, _))
      .WillOnce(Return(restored_tab1.get()))
      .WillOnce(Return(restored_tab2.get()))
      .WillOnce(Return(nullptr));

  // Close the first restored tab while the window is being shown, which happens
  // before RestoreEntryById() returns.
  EXPECT_CALL(restore_context, ShowBrowserWindow()).WillOnce([&]() {
    restored_tab1.reset();
  });

  // The result should omit tab 1 (closed during restore) and tab 3 (not
  // created), returning only `restored_tab2`.
  EXPECT_THAT(
      service_->RestoreEntryById(&restore_context, entry_id,
                                 WindowOpenDisposition::kNewForegroundTab),
      FieldsAre(RestoreStatus::kRestored, ElementsAre(restored_tab2.get())));
}

// Restoring an entry where all tabs are closed before the restore completes
// returns an empty vector.
TEST_F(TabRestoreServiceImplWithMockClientTest,
       RestoreWindowEntryAllTabsClosed) {
  auto window = std::make_unique<Window>();
  auto tab = std::make_unique<Tab>();
  tab->navigations.push_back(
      ContentTestHelper::CreateNavigation("http://0", "0"));
  tab->current_navigation_index = 0;
  window->tabs.push_back(std::move(tab));
  window->selected_tab_index = 0;
  const SessionID entry_id = window->id;
  mutable_entries()->push_back(std::move(window));

  testing::NiceMock<MockLiveTabContext> restore_context;
  ON_CALL(restore_context, GetSessionID())
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(*mock_tab_restore_service_client_,
          CreateLiveTabContext(_, _, _, _, _, _, _, _))
      .WillByDefault(Return(&restore_context));

  auto restored_tab = std::make_unique<testing::NiceMock<MockLiveTab>>();
  EXPECT_CALL(restore_context, AddRestoredTab(_, _, _, _, _))
      .WillOnce(Return(restored_tab.get()));

  EXPECT_CALL(restore_context, ShowBrowserWindow()).WillOnce([&]() {
    restored_tab.reset();
  });

  EXPECT_THAT(
      service_->RestoreEntryById(&restore_context, entry_id,
                                 WindowOpenDisposition::kNewForegroundTab),
      FieldsAre(RestoreStatus::kRestored, IsEmpty()));
}

TEST_F(TabRestoreServiceImplWithMockClientTest, RestoreEntryByIdInvalidId) {
  testing::NiceMock<MockLiveTabContext> restore_context;
  auto tab = std::make_unique<Tab>();
  tab->navigations.push_back(
      ContentTestHelper::CreateNavigation(url1_.spec(), "title"));
  tab->current_navigation_index = 0;
  mutable_entries()->push_front(std::move(tab));
  for (SessionID id : {SessionID::NewUnique(), SessionID::InvalidValue()}) {
    EXPECT_THAT(
        service_->RestoreEntryById(&restore_context, id,
                                   WindowOpenDisposition::kNewForegroundTab),
        FieldsAre(RestoreStatus::kEntryNotFound, IsEmpty()));
  }
  EXPECT_EQ(1u, service_->entries().size());
}

TEST_F(TabRestoreServiceImplWithMockClientTest, RemoveEntryByIdInvalidId) {
  auto tab = std::make_unique<Tab>();
  const SessionID id = tab->id;
  mutable_entries()->push_front(std::move(tab));

  ChangeCounter change_counter;
  service_->AddObserver(&change_counter);
  service_->RemoveEntryById(SessionID::InvalidValue());
  service_->RemoveObserver(&change_counter);

  EXPECT_EQ(0, change_counter.count);
  ASSERT_EQ(1u, service_->entries().size());
  EXPECT_EQ(id, service_->entries().front()->id);
}

TEST_F(TabRestoreServiceImplWithMockClientTest,
       RestoreMostRecentEntryWhenEmptyDoesNotNotify) {
  ASSERT_TRUE(service_->entries().empty());
  ChangeCounter change_counter;
  service_->AddObserver(&change_counter);
  service_->RestoreMostRecentEntry(nullptr);
  service_->RemoveObserver(&change_counter);
  EXPECT_EQ(0, change_counter.count);
}

TEST_F(TabRestoreServiceImplWithMockClientTest, PromoteEphemeralTabGroup) {
  ON_CALL(*mock_tab_restore_service_client_, ShouldTrackURLForRestore(_))
      .WillByDefault(Return(true));

  testing::NiceMock<MockLiveTabContext> mock_live_tab_context;
  testing::NiceMock<MockLiveTab> split_tab1, split_tab2, single_tab,
      unpromoted_tab;
  const split_tabs::SplitTabId split_id = split_tabs::SplitTabId::GenerateNew();
  const tab_groups::TabGroupId promoted_group_id =
      tab_groups::TabGroupId::GenerateNew();
  const tab_groups::TabGroupId unpromoted_group_id =
      tab_groups::TabGroupId::GenerateNew();
  const tab_groups::TabGroupVisualData initial_visuals(
      u"", tab_groups::TabGroupColorId::kGrey);

  SetupMockSplit(&mock_live_tab_context, &split_tab1, &split_tab2,
                 GURL("http://split1"), GURL("http://split2"), split_id);
  ON_CALL(mock_live_tab_context, GetTabGroupForTab(0))
      .WillByDefault(Return(promoted_group_id));
  ON_CALL(mock_live_tab_context, GetTabGroupForTab(1))
      .WillByDefault(Return(promoted_group_id));
  ON_CALL(mock_live_tab_context, GetTabGroupForTab(2))
      .WillByDefault(Return(promoted_group_id));
  ON_CALL(mock_live_tab_context, GetTabGroupForTab(3))
      .WillByDefault(Return(unpromoted_group_id));
  ON_CALL(mock_live_tab_context, GetSplitForTab(2))
      .WillByDefault(Return(std::nullopt));
  ON_CALL(mock_live_tab_context, GetSplitForTab(3))
      .WillByDefault(Return(std::nullopt));
  ON_CALL(mock_live_tab_context, GetVisualDataForGroup(_))
      .WillByDefault(Return(&initial_visuals));
  ON_CALL(mock_live_tab_context, IsEphemeralTabGroup(promoted_group_id))
      .WillByDefault(Return(true));
  ON_CALL(mock_live_tab_context, IsEphemeralTabGroup(unpromoted_group_id))
      .WillByDefault(Return(true));

  ON_CALL(single_tab, GetSessionID())
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(single_tab, GetEntryCount()).WillByDefault(Return(1));
  ON_CALL(single_tab, GetEntryAtIndex(_))
      .WillByDefault(Return(
          sessions::ContentTestHelper::CreateNavigation("http://tab3", "T3")));

  ON_CALL(unpromoted_tab, GetSessionID())
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(unpromoted_tab, GetEntryCount()).WillByDefault(Return(1));
  ON_CALL(unpromoted_tab, GetEntryAtIndex(_))
      .WillByDefault(Return(
          sessions::ContentTestHelper::CreateNavigation("http://tab4", "T4")));

  // Record a historical split and a historical tab in `promoted_group_id`, plus
  // a historical tab in `unpromoted_group_id`.
  service_->CreateHistoricalSplit(&mock_live_tab_context, split_id);
  service_->SplitClosed(split_id);
  service_->CreateHistoricalTab(&single_tab, 2);
  service_->CreateHistoricalTab(&unpromoted_tab, 3);
  ASSERT_EQ(3U, service_->entries().size());

  auto it = service_->entries().begin();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, (*it)->type);
  const auto* unpromoted_entry =
      static_cast<const sessions::tab_restore::Tab*>(it->get());
  EXPECT_EQ(std::nullopt, unpromoted_entry->group);
  EXPECT_EQ(unpromoted_group_id, unpromoted_entry->ephemeral_group);

  ++it;
  ASSERT_EQ(sessions::tab_restore::Type::TAB, (*it)->type);
  const auto* promoted_tab_entry =
      static_cast<const sessions::tab_restore::Tab*>(it->get());
  EXPECT_EQ(std::nullopt, promoted_tab_entry->group);
  EXPECT_EQ(promoted_group_id, promoted_tab_entry->ephemeral_group);

  ++it;
  ASSERT_EQ(sessions::tab_restore::Type::SPLIT, (*it)->type);
  const auto* promoted_split_entry =
      static_cast<const sessions::tab_restore::Split*>(it->get());
  ASSERT_EQ(2U, promoted_split_entry->tabs.size());
  EXPECT_EQ(std::nullopt, promoted_split_entry->tabs[0]->group);
  EXPECT_EQ(promoted_group_id, promoted_split_entry->tabs[0]->ephemeral_group);
  EXPECT_EQ(std::nullopt, promoted_split_entry->tabs[1]->group);
  EXPECT_EQ(promoted_group_id, promoted_split_entry->tabs[1]->ephemeral_group);

  ChangeCounter change_counter;
  service_->AddObserver(&change_counter);

  // A saved group id for a group that is still ephemeral is ignored: the
  // entry is ungrouped until promoted, so there is nothing to persist.
  const base::Uuid saved_group_id = base::Uuid::GenerateRandomV4();
  service_->UpdateSavedTabGroupId(promoted_group_id, saved_group_id);
  EXPECT_EQ(0, change_counter.count);
  EXPECT_EQ(std::nullopt, promoted_tab_entry->group);
  EXPECT_EQ(promoted_group_id, promoted_tab_entry->ephemeral_group);
  EXPECT_EQ(std::nullopt, promoted_tab_entry->saved_group_id);

  // Flush to disk. All entries are still ephemeral, so the file holds them
  // without their groups. From here on nothing reaches disk unless the code
  // under test schedules a rewrite, so the reload below verifies that
  // PromoteEphemeralTabGroup() does.
  service_->command_storage_manager_for_testing()->Save();

  // Promote `promoted_group_id`: populates `group` and `group_visual_data` and
  // clears `ephemeral_group`.
  const tab_groups::TabGroupVisualData promoted_visuals(
      u"Promoted", tab_groups::TabGroupColorId::kBlue);
  service_->PromoteEphemeralTabGroup(promoted_group_id, promoted_visuals);
  EXPECT_EQ(1, change_counter.count);
  EXPECT_EQ(std::nullopt, promoted_tab_entry->ephemeral_group);
  EXPECT_EQ(promoted_group_id, promoted_tab_entry->group);
  EXPECT_EQ(std::nullopt, promoted_tab_entry->saved_group_id);
  EXPECT_EQ(promoted_visuals, promoted_tab_entry->group_visual_data);
  for (const auto& tab : promoted_split_entry->tabs) {
    EXPECT_EQ(std::nullopt, tab->ephemeral_group);
    EXPECT_EQ(promoted_group_id, tab->group);
    EXPECT_EQ(promoted_visuals, tab->group_visual_data);
  }

  // Promoting again is a no-op: the entries are no longer ephemeral, so their
  // visuals are not overwritten and nothing is rewritten.
  service_->PromoteEphemeralTabGroup(
      promoted_group_id, tab_groups::TabGroupVisualData(
                             u"Other", tab_groups::TabGroupColorId::kRed));
  EXPECT_EQ(1, change_counter.count);
  EXPECT_EQ(promoted_visuals, promoted_tab_entry->group_visual_data);

  // Flush so that the saved id below only reaches disk if
  // UpdateSavedTabGroupId() schedules a rewrite.
  service_->command_storage_manager_for_testing()->Save();

  // Once promoted, the saved group id is recorded on every entry of the group.
  service_->UpdateSavedTabGroupId(promoted_group_id, saved_group_id);
  EXPECT_EQ(2, change_counter.count);
  EXPECT_EQ(saved_group_id, promoted_tab_entry->saved_group_id);
  for (const auto& tab : promoted_split_entry->tabs) {
    EXPECT_EQ(saved_group_id, tab->saved_group_id);
  }

  // Recording the same saved group id again is a no-op.
  service_->UpdateSavedTabGroupId(promoted_group_id, saved_group_id);
  EXPECT_EQ(2, change_counter.count);

  // Entries of a group that is never promoted are left alone.
  service_->UpdateSavedTabGroupId(unpromoted_group_id,
                                  base::Uuid::GenerateRandomV4());
  EXPECT_EQ(2, change_counter.count);
  EXPECT_EQ(std::nullopt, unpromoted_entry->group);
  EXPECT_EQ(unpromoted_group_id, unpromoted_entry->ephemeral_group);
  EXPECT_EQ(std::nullopt, unpromoted_entry->saved_group_id);

  // Closing an unpromoted ephemeral group clears `ephemeral_group` without
  // notifying observers or writing to disk.
  service_->GroupClosed(unpromoted_group_id);
  EXPECT_EQ(2, change_counter.count);
  EXPECT_EQ(std::nullopt, unpromoted_entry->ephemeral_group);

  service_->RemoveObserver(&change_counter);

  // Reload. The promoted entries keep their group metadata only if promotion
  // scheduled a rewrite; the unpromoted ephemeral entry has no group.
  RecreateService();
  ON_CALL(*mock_tab_restore_service_client_, ShouldTrackURLForRestore(_))
      .WillByDefault(Return(true));

  ASSERT_EQ(3U, service_->entries().size());
  it = service_->entries().begin();
  ASSERT_EQ(sessions::tab_restore::Type::TAB, (*it)->type);
  unpromoted_entry = static_cast<const sessions::tab_restore::Tab*>(it->get());
  EXPECT_EQ(std::nullopt, unpromoted_entry->group);
  EXPECT_EQ(std::nullopt, unpromoted_entry->ephemeral_group);
  EXPECT_EQ(std::nullopt, unpromoted_entry->saved_group_id);
  EXPECT_EQ(std::nullopt, unpromoted_entry->group_visual_data);

  ++it;
  ASSERT_EQ(sessions::tab_restore::Type::TAB, (*it)->type);
  promoted_tab_entry =
      static_cast<const sessions::tab_restore::Tab*>(it->get());
  EXPECT_EQ(promoted_group_id, promoted_tab_entry->group);
  EXPECT_EQ(saved_group_id, promoted_tab_entry->saved_group_id);
  EXPECT_EQ(promoted_visuals, promoted_tab_entry->group_visual_data);

  ++it;
  ASSERT_EQ(sessions::tab_restore::Type::SPLIT, (*it)->type);
  promoted_split_entry =
      static_cast<const sessions::tab_restore::Split*>(it->get());
  ASSERT_EQ(2U, promoted_split_entry->tabs.size());
  for (const auto& tab : promoted_split_entry->tabs) {
    EXPECT_EQ(promoted_group_id, tab->group);
    EXPECT_EQ(saved_group_id, tab->saved_group_id);
    EXPECT_EQ(promoted_visuals, tab->group_visual_data);
  }

  // Re-saving the group under a new id (e.g. migration) after promotion is
  // persisted only if UpdateSavedTabGroupId() schedules a rewrite. Loading
  // queued the loaded entries for writing, so flush first.
  service_->command_storage_manager_for_testing()->Save();
  const base::Uuid migrated_group_id = base::Uuid::GenerateRandomV4();
  service_->UpdateSavedTabGroupId(promoted_group_id, migrated_group_id);
  RecreateService();
  ON_CALL(*mock_tab_restore_service_client_, ShouldTrackURLForRestore(_))
      .WillByDefault(Return(true));

  ASSERT_EQ(3U, service_->entries().size());
  it = std::next(service_->entries().begin());
  ASSERT_EQ(sessions::tab_restore::Type::TAB, (*it)->type);
  EXPECT_EQ(migrated_group_id,
            static_cast<const sessions::tab_restore::Tab*>(it->get())
                ->saved_group_id);
  ++it;
  ASSERT_EQ(sessions::tab_restore::Type::SPLIT, (*it)->type);
  for (const auto& tab :
       static_cast<const sessions::tab_restore::Split*>(it->get())->tabs) {
    EXPECT_EQ(migrated_group_id, tab->saved_group_id);
  }
}

TEST_F(TabRestoreServiceImplWithMockClientTest,
       UpdateSavedTabGroupIdInGroupAndWindowEntries) {
  const tab_groups::TabGroupId group_id = tab_groups::TabGroupId::GenerateNew();
  const base::Uuid initial_saved_id = base::Uuid::GenerateRandomV4();
  const base::Uuid migrated_saved_id = base::Uuid::GenerateRandomV4();

  auto group_entry = std::make_unique<sessions::tab_restore::Group>();
  group_entry->group_id = group_id;
  group_entry->saved_group_id = initial_saved_id;
  auto group_tab = std::make_unique<Tab>();
  group_tab->group = group_id;
  group_tab->saved_group_id = initial_saved_id;
  group_entry->tabs.push_back(std::move(group_tab));
  const sessions::tab_restore::Group* group_ptr = group_entry.get();
  mutable_entries()->push_back(std::move(group_entry));

  auto window_entry = std::make_unique<Window>();
  auto window_tab = std::make_unique<Tab>();
  window_tab->group = group_id;
  window_tab->saved_group_id = initial_saved_id;
  window_entry->tabs.push_back(std::move(window_tab));
  auto window_group = std::make_unique<sessions::tab_restore::Group>();
  window_group->group_id = group_id;
  window_group->saved_group_id = initial_saved_id;
  window_entry->tab_groups[group_id] = std::move(window_group);
  const Window* window_ptr = window_entry.get();
  mutable_entries()->push_back(std::move(window_entry));

  service_->UpdateSavedTabGroupId(group_id, migrated_saved_id);

  EXPECT_EQ(migrated_saved_id, group_ptr->saved_group_id);
  EXPECT_EQ(migrated_saved_id, group_ptr->tabs[0]->saved_group_id);
  EXPECT_EQ(migrated_saved_id, window_ptr->tabs[0]->saved_group_id);
  EXPECT_EQ(migrated_saved_id,
            window_ptr->tab_groups.at(group_id)->saved_group_id);
}

namespace {

std::unique_ptr<Window> CreateSingleTabWindowEntry(
    std::optional<tab_groups::TabGroupId> group_id = std::nullopt,
    std::optional<base::Uuid> saved_group_id = std::nullopt,
    std::optional<tab_groups::TabGroupVisualData> group_visuals =
        std::nullopt) {
  auto window = std::make_unique<Window>();
  auto tab = std::make_unique<Tab>();
  tab->navigations.push_back(
      ContentTestHelper::CreateNavigation("http://0", "0"));
  tab->current_navigation_index = 0;
  tab->group = group_id;
  window->tabs.push_back(std::move(tab));
  if (group_id.has_value()) {
    auto group = std::make_unique<sessions::tab_restore::Group>();
    group->group_id = *group_id;
    group->saved_group_id = saved_group_id;
    if (group_visuals.has_value()) {
      group->visual_data = *group_visuals;
    }
    window->tab_groups[*group_id] = std::move(group);
  }
  window->selected_tab_index = 0;
  return window;
}

}  // namespace

TEST_F(TabRestoreServiceImplWithMockClientTest,
       RestoreSoleTabFromWindowDoesNotRestoreFocusedTabGroup) {
  auto window = CreateSingleTabWindowEntry();
  const SessionID restored_tab_id = window->tabs[0]->id;
  mutable_entries()->push_back(std::move(window));

  const tab_groups::TabGroupId existing_focused_group =
      tab_groups::TabGroupId::GenerateNew();
  testing::NiceMock<MockLiveTabContext> existing_context;
  testing::NiceMock<MockLiveTab> restored_live_tab;
  ON_CALL(existing_context, GetSessionID())
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(existing_context, GetInitialFocusedTabGroup())
      .WillByDefault(Return(existing_focused_group));
  ON_CALL(existing_context, AddRestoredTab(_, _, _, _, _))
      .WillByDefault(Return(&restored_live_tab));
  EXPECT_CALL(existing_context, GetInitialFocusedTabGroup()).Times(0);
  EXPECT_CALL(existing_context, SetFocusedTabGroup(_)).Times(0);

  EXPECT_THAT(
      service_->RestoreEntryById(
          &existing_context, restored_tab_id,
          ui::mojom::WindowOpenDisposition::kNewForegroundTab),
      FieldsAre(RestoreStatus::kRestored, ElementsAre(&restored_live_tab)));
  EXPECT_TRUE(service_->entries().empty());
}

TEST_F(TabRestoreServiceImplWithMockClientTest,
       RestoreWindowWithLocalFocusedTabGroup) {
  const tab_groups::TabGroupId focused_group =
      tab_groups::TabGroupId::GenerateNew();
  auto window = CreateSingleTabWindowEntry(focused_group);
  const SessionID window_entry_id = window->id;
  mutable_entries()->push_back(std::move(window));

  testing::NiceMock<MockLiveTabContext> existing_context;
  ON_CALL(existing_context, GetInitialFocusedTabGroup())
      .WillByDefault(Return(tab_groups::TabGroupId::GenerateNew()));
  EXPECT_CALL(existing_context, GetInitialFocusedTabGroup()).Times(0);
  EXPECT_CALL(existing_context, SetFocusedTabGroup(_)).Times(0);

  testing::NiceMock<MockLiveTabContext> restored_context;
  ON_CALL(restored_context, GetSessionID())
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(restored_context, GetInitialFocusedTabGroup())
      .WillByDefault(Return(focused_group));
  EXPECT_CALL(*mock_tab_restore_service_client_,
              CreateLiveTabContext(&existing_context, _, _, _, _, _, _, _))
      .WillOnce(Return(&restored_context));
  EXPECT_CALL(restored_context, GetGroupIdForSavedGroup(_)).Times(0);
  EXPECT_CALL(restored_context, SetFocusedTabGroup(focused_group)).Times(1);

  service_->RestoreEntryById(
      &existing_context, window_entry_id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  EXPECT_TRUE(service_->entries().empty());
}

TEST_F(TabRestoreServiceImplWithMockClientTest,
       RestoreWindowWithSavedFocusedTabGroupRemapsGroupId) {
  const tab_groups::TabGroupId old_group_id =
      tab_groups::TabGroupId::GenerateNew();
  const tab_groups::TabGroupId remapped_group_id =
      tab_groups::TabGroupId::GenerateNew();
  const base::Uuid saved_group_id = base::Uuid::GenerateRandomV4();
  const tab_groups::TabGroupVisualData group_visuals(
      u"Saved", tab_groups::TabGroupColorId::kBlue, /*is_collapsed=*/true);

  auto window =
      CreateSingleTabWindowEntry(old_group_id, saved_group_id, group_visuals);
  const SessionID window_entry_id = window->id;
  mutable_entries()->push_back(std::move(window));

  testing::NiceMock<MockLiveTabContext> existing_context;
  ON_CALL(existing_context, GetInitialFocusedTabGroup())
      .WillByDefault(Return(tab_groups::TabGroupId::GenerateNew()));
  EXPECT_CALL(existing_context, GetInitialFocusedTabGroup()).Times(0);
  EXPECT_CALL(existing_context, SetFocusedTabGroup(_)).Times(0);

  testing::NiceMock<MockLiveTabContext> restored_context;
  ON_CALL(restored_context, GetSessionID())
      .WillByDefault(Return(SessionID::NewUnique()));
  ON_CALL(restored_context, GetInitialFocusedTabGroup())
      .WillByDefault(Return(old_group_id));
  ON_CALL(restored_context, GetGroupIdForSavedGroup(saved_group_id))
      .WillByDefault(Return(remapped_group_id));
  EXPECT_CALL(*mock_tab_restore_service_client_,
              CreateLiveTabContext(&existing_context, _, _, _, _, _, _, _))
      .WillOnce(Return(&restored_context));

  {
    testing::InSequence seq;
    EXPECT_CALL(restored_context,
                SetVisualDataForGroup(remapped_group_id, group_visuals))
        .Times(1);
    EXPECT_CALL(restored_context, SetFocusedTabGroup(remapped_group_id))
        .Times(1);
  }

  service_->RestoreEntryById(
      &existing_context, window_entry_id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  EXPECT_TRUE(service_->entries().empty());
}

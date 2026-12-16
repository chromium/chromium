// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/recently_closed/recently_closed_page_handler.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/recently_closed/recently_closed.mojom.h"
#include "components/sessions/core/live_tab_context.h"
#include "components/sessions/core/mock_tab_restore_service.h"
#include "components/sessions/core/serialized_navigation_entry_test_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/session_types.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_service_observer.h"
#include "components/sessions/core/tab_restore_types.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"

namespace {

using ntp::recently_closed::mojom::EntryType;
using ntp::recently_closed::mojom::RecentlyClosedEntry;
using ntp::recently_closed::mojom::RecentlyClosedEntryPtr;
using ::testing::_;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::NiceMock;
using ::testing::Pointee;
using ::testing::Return;
using ::testing::ReturnRef;
using ::testing::SaveArg;
using RestoreResult = sessions::TabRestoreService::RestoreResult;

class MockPage : public ntp::recently_closed::mojom::Page {
 public:
  MockPage() = default;
  ~MockPage() override = default;

  mojo::PendingRemote<ntp::recently_closed::mojom::Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  MOCK_METHOD(void,
              SetRecentlyClosedEntries,
              (std::vector<RecentlyClosedEntryPtr> entries),
              (override));

 private:
  mojo::Receiver<ntp::recently_closed::mojom::Page> receiver_{this};
};

class StubLiveTabContext : public sessions::LiveTabContext {
 public:
  ~StubLiveTabContext() override = default;
  void ShowBrowserWindow() override { NOTREACHED(); }
  SessionID GetSessionID() const override { NOTREACHED(); }
  sessions::SessionWindow::WindowType GetWindowType() const override {
    NOTREACHED();
  }
  int GetTabCount() const override { NOTREACHED(); }
  int GetSelectedIndex() const override { NOTREACHED(); }
  std::string GetAppName() const override { NOTREACHED(); }
  std::string GetUserTitle() const override { NOTREACHED(); }
  sessions::LiveTab* GetLiveTabAt(int) const override { NOTREACHED(); }
  sessions::LiveTab* GetActiveLiveTab() const override { NOTREACHED(); }
  std::map<std::string, std::string> GetExtraDataForTab(int) const override {
    NOTREACHED();
  }
  std::map<std::string, std::string> GetExtraDataForWindow() const override {
    NOTREACHED();
  }
  std::optional<tab_groups::TabGroupId> GetTabGroupForTab(int) const override {
    NOTREACHED();
  }
  std::optional<split_tabs::SplitTabId> GetSplitForTab(int) const override {
    NOTREACHED();
  }
  const tab_groups::TabGroupVisualData* GetVisualDataForGroup(
      const tab_groups::TabGroupId&) const override {
    NOTREACHED();
  }
  const split_tabs::SplitTabVisualData* GetVisualDataForSplit(
      const split_tabs::SplitTabId&) const override {
    NOTREACHED();
  }
  const std::optional<base::Uuid> GetSavedTabGroupIdForGroup(
      const tab_groups::TabGroupId&) const override {
    NOTREACHED();
  }
  const std::optional<tab_groups::TabGroupId> GetGroupIdForSavedGroup(
      const base::Uuid&) const override {
    NOTREACHED();
  }
  bool IsEphemeralTabGroup(const tab_groups::TabGroupId&) const override {
    NOTREACHED();
  }
  bool IsTabPinned(int) const override { NOTREACHED(); }
  void SetVisualDataForGroup(const tab_groups::TabGroupId&,
                             const tab_groups::TabGroupVisualData&) override {
    NOTREACHED();
  }
  const std::optional<tab_groups::TabGroupId> GetInitialFocusedTabGroup()
      const override {
    NOTREACHED();
  }
  void SetFocusedTabGroup(const tab_groups::TabGroupId&) override {
    NOTREACHED();
  }
  const gfx::Rect GetRestoredBounds() const override { NOTREACHED(); }
  ui::mojom::WindowShowState GetRestoredState() const override { NOTREACHED(); }
  std::string GetWorkspace() const override { NOTREACHED(); }
  sessions::LiveTab* AddRestoredTab(const sessions::tab_restore::Tab&,
                                    int,
                                    bool,
                                    bool,
                                    sessions::tab_restore::Type) override {
    NOTREACHED();
  }
  sessions::LiveTab* ReplaceRestoredTab(
      const sessions::tab_restore::Tab&) override {
    NOTREACHED();
  }
  void ReconstructSplit(sessions::LiveTab*,
                        sessions::LiveTab*,
                        split_tabs::SplitTabId,
                        const split_tabs::SplitTabVisualData&) override {
    NOTREACHED();
  }
  void CloseTab() override { NOTREACHED(); }
};

auto MatchesEntry(EntryType type,
                  std::string_view title,
                  std::optional<GURL> url,
                  std::string_view time_since_closed_text,
                  ::testing::Matcher<int32_t> session_id = _) {
  return Pointee(
      AllOf(Field(&RecentlyClosedEntry::session_id, std::move(session_id)),
            Field(&RecentlyClosedEntry::type, type),
            Field(&RecentlyClosedEntry::title, std::string(title)),
            Field(&RecentlyClosedEntry::url, std::move(url)),
            Field(&RecentlyClosedEntry::time_since_closed_text,
                  std::string(time_since_closed_text))));
}

std::unique_ptr<sessions::tab_restore::Tab> MakeTab(
    base::Time timestamp,
    bool with_navigation = true,
    const std::u16string& title = u"Example Tab",
    const GURL& url = GURL("https://example.com/")) {
  auto tab = std::make_unique<sessions::tab_restore::Tab>();
  tab->timestamp = timestamp;
  if (with_navigation) {
    sessions::SerializedNavigationEntry nav = sessions::
        SerializedNavigationEntryTestHelper::CreateNavigationForTest();
    nav.set_title(title);
    sessions::SerializedNavigationEntryTestHelper::SetVirtualURL(url, &nav);
    tab->navigations.push_back(std::move(nav));
    tab->current_navigation_index = 0;
  }
  return tab;
}

std::unique_ptr<sessions::tab_restore::Window> MakeWindow(
    base::Time timestamp,
    sessions::SessionWindow::WindowType window_type =
        sessions::SessionWindow::TYPE_NORMAL,
    size_t tab_count = 1) {
  auto window = std::make_unique<sessions::tab_restore::Window>();
  window->timestamp = timestamp;
  window->window_type = window_type;
  for (size_t i = 0; i < tab_count; ++i) {
    window->tabs.push_back(MakeTab(timestamp));
  }
  if (tab_count > 0) {
    window->selected_tab_index = 0;
  }
  return window;
}

class RecentlyClosedPageHandlerTest : public testing::Test {
 public:
  void SetUp() override {
    ON_CALL(mock_tab_restore_service_, entries())
        .WillByDefault(ReturnRef(entries_));
    ON_CALL(mock_tab_restore_service_, IsLoaded()).WillByDefault(Return(true));
    ON_CALL(mock_tab_restore_service_, AddObserver(_))
        .WillByDefault(SaveArg<0>(&observer_));
    ON_CALL(mock_tab_restore_service_, RemoveObserver(_))
        .WillByDefault([this](auto*) { observer_ = nullptr; });
    handler_ = std::make_unique<RecentlyClosedPageHandler>(
        mojo::PendingReceiver<ntp::recently_closed::mojom::PageHandler>(),
        page_.BindAndGetRemote(), &mock_tab_restore_service_,
        base::BindRepeating(
            [](sessions::LiveTabContext* context) { return context; },
            base::Unretained(&stub_live_tab_context_)));
  }

 protected:
  SessionID AddEntry(std::unique_ptr<sessions::tab_restore::Entry> entry) {
    SessionID id = entry->id;
    entries_.push_back(std::move(entry));
    return id;
  }

  std::vector<RecentlyClosedEntryPtr> FetchEntries(
      RecentlyClosedPageHandler* handler,
      MockPage* page) {
    base::test::TestFuture<std::vector<RecentlyClosedEntryPtr>> future;
    EXPECT_CALL(*page, SetRecentlyClosedEntries(_))
        .WillOnce([&future](std::vector<RecentlyClosedEntryPtr> entries) {
          future.SetValue(std::move(entries));
        });
    handler->UpdateRecentlyClosedEntries();
    return future.Take();
  }

  bool RestoreEntry(RecentlyClosedPageHandler* handler, int32_t session_id) {
    base::test::TestFuture<bool> future;
    handler->RestoreEntry(session_id, future.GetCallback());
    return future.Take();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  sessions::TabRestoreService::Entries entries_;
  raw_ptr<sessions::TabRestoreServiceObserver> observer_ = nullptr;
  NiceMock<MockTabRestoreService> mock_tab_restore_service_;
  MockPage page_;
  StubLiveTabContext stub_live_tab_context_;
  std::unique_ptr<RecentlyClosedPageHandler> handler_;
};

TEST_F(RecentlyClosedPageHandlerTest, NoEntriesWhenServiceIsNull) {
  MockPage null_service_page;
  RecentlyClosedPageHandler null_service_handler(
      mojo::PendingReceiver<ntp::recently_closed::mojom::PageHandler>(),
      null_service_page.BindAndGetRemote(), nullptr,
      RecentlyClosedPageHandler::LiveTabContextGetter());
  EXPECT_THAT(FetchEntries(&null_service_handler, &null_service_page),
              IsEmpty());
}

TEST_F(RecentlyClosedPageHandlerTest, ReturnsEmptyWhenNoEntries) {
  EXPECT_THAT(FetchEntries(handler_.get(), &page_), IsEmpty());
}

TEST_F(RecentlyClosedPageHandlerTest,
       ReturnsRecentTabsAndNormalWindowsInOrder) {
  const base::Time now = base::Time::Now();
  const SessionID tab_id =
      AddEntry(MakeTab(now - base::Seconds(20), /*with_navigation=*/true,
                       u"test", GURL("https://test1.com/")));
  const SessionID window_id = AddEntry(
      MakeWindow(now - base::Minutes(9), sessions::SessionWindow::TYPE_NORMAL,
                 /*tab_count=*/4));
  const SessionID url_fallback_tab_id =
      AddEntry(MakeTab(now - base::Minutes(45), /*with_navigation=*/true, u"",
                       GURL("https://test2.com/")));
  const SessionID single_tab_window_id = AddEntry(
      MakeWindow(now - base::Minutes(1), sessions::SessionWindow::TYPE_NORMAL,
                 /*tab_count=*/1));

  EXPECT_THAT(
      FetchEntries(handler_.get(), &page_),
      ElementsAre(
          MatchesEntry(EntryType::kTab, "test", GURL("https://test1.com/"),
                       "Just now", tab_id.id()),
          MatchesEntry(EntryType::kWindow, "Window · 4 tabs", std::nullopt,
                       "9 min", window_id.id()),
          MatchesEntry(EntryType::kTab, "https://test2.com/",
                       GURL("https://test2.com/"), "45 min",
                       url_fallback_tab_id.id()),
          MatchesEntry(EntryType::kWindow, "Window · 1 tab", std::nullopt,
                       "1 min", single_tab_window_id.id())));
}

TEST_F(RecentlyClosedPageHandlerTest, RespectsOneHourBoundary) {
  const base::Time now = base::Time::Now();
  AddEntry(
      MakeTab(now - base::Hours(1), /*with_navigation=*/true, u"Boundary Tab"));
  AddEntry(MakeTab(now - base::Hours(1) - base::Seconds(1)));
  AddEntry(MakeWindow(now - base::Hours(1) - base::Minutes(10)));

  EXPECT_THAT(
      FetchEntries(handler_.get(), &page_),
      ElementsAre(MatchesEntry(EntryType::kTab, "Boundary Tab",
                               GURL("https://example.com/"), "60 min")));
}

TEST_F(RecentlyClosedPageHandlerTest,
       SkipsNullTimestampsWithoutStoppingIteration) {
  const base::Time now = base::Time::Now();
  AddEntry(MakeTab(base::Time()));
  AddEntry(MakeWindow(base::Time()));
  AddEntry(
      MakeTab(now - base::Minutes(10), /*with_navigation=*/true, u"Valid Tab"));

  EXPECT_THAT(
      FetchEntries(handler_.get(), &page_),
      ElementsAre(MatchesEntry(EntryType::kTab, "Valid Tab",
                               GURL("https://example.com/"), "10 min")));
}

TEST_F(RecentlyClosedPageHandlerTest, SkipsGroupAndSplitEntries) {
  const base::Time now = base::Time::Now();
  auto group = std::make_unique<sessions::tab_restore::Group>();
  group->timestamp = now - base::Minutes(5);
  group->tabs.push_back(MakeTab(now - base::Minutes(5)));
  AddEntry(std::move(group));

  auto split = std::make_unique<sessions::tab_restore::Split>();
  split->timestamp = now - base::Minutes(6);
  split->tabs.push_back(MakeTab(now - base::Minutes(6)));
  AddEntry(std::move(split));

  AddEntry(
      MakeTab(now - base::Minutes(10), /*with_navigation=*/true, u"Solo Tab"));

  EXPECT_THAT(
      FetchEntries(handler_.get(), &page_),
      ElementsAre(MatchesEntry(EntryType::kTab, "Solo Tab",
                               GURL("https://example.com/"), "10 min")));
}

TEST_F(RecentlyClosedPageHandlerTest, SkipsEmptyTabsAndEmptyWindows) {
  const base::Time now = base::Time::Now();
  AddEntry(MakeTab(now - base::Minutes(2), /*with_navigation=*/false));
  AddEntry(MakeWindow(now - base::Minutes(3),
                      sessions::SessionWindow::TYPE_NORMAL, /*tab_count=*/0));
  AddEntry(MakeWindow(now - base::Minutes(5),
                      sessions::SessionWindow::TYPE_NORMAL, /*tab_count=*/2));

  EXPECT_THAT(FetchEntries(handler_.get(), &page_),
              ElementsAre(MatchesEntry(EntryType::kWindow, "Window · 2 tabs",
                                       std::nullopt, "5 min")));
}

TEST_F(RecentlyClosedPageHandlerTest, SkipsTabsWithInvalidUrl) {
  const base::Time now = base::Time::Now();
  AddEntry(MakeTab(now - base::Minutes(2), /*with_navigation=*/true,
                   u"Empty Url", GURL()));
  AddEntry(MakeTab(now - base::Minutes(3), /*with_navigation=*/true, u"",
                   GURL("not-a-valid-url")));
  AddEntry(
      MakeTab(now - base::Minutes(5), /*with_navigation=*/true, u"Valid Tab"));

  EXPECT_THAT(FetchEntries(handler_.get(), &page_),
              ElementsAre(MatchesEntry(EntryType::kTab, "Valid Tab",
                                       GURL("https://example.com/"), "5 min")));
}

TEST_F(RecentlyClosedPageHandlerTest, SkipsNonNormalWindows) {
  const base::Time now = base::Time::Now();
  AddEntry(
      MakeWindow(now - base::Minutes(2), sessions::SessionWindow::TYPE_POPUP));
  AddEntry(
      MakeWindow(now - base::Minutes(3), sessions::SessionWindow::TYPE_APP));
  AddEntry(MakeWindow(now - base::Minutes(4),
                      sessions::SessionWindow::TYPE_DEVTOOLS));
  AddEntry(MakeWindow(now - base::Minutes(5),
                      sessions::SessionWindow::TYPE_APP_POPUP));
  AddEntry(MakeWindow(now - base::Minutes(6),
                      sessions::SessionWindow::TYPE_NORMAL, /*tab_count=*/3));

  EXPECT_THAT(FetchEntries(handler_.get(), &page_),
              ElementsAre(MatchesEntry(EntryType::kWindow, "Window · 3 tabs",
                                       std::nullopt, "6 min")));
}

TEST_F(RecentlyClosedPageHandlerTest, LoadsFromLastSessionWhenNotLoaded) {
  EXPECT_CALL(mock_tab_restore_service_, IsLoaded()).WillOnce(Return(false));
  EXPECT_CALL(mock_tab_restore_service_, LoadTabsFromLastSession());

  EXPECT_THAT(FetchEntries(handler_.get(), &page_), IsEmpty());

  const base::Time now = base::Time::Now();
  AddEntry(
      MakeTab(now - base::Minutes(4), /*with_navigation=*/true, u"Loaded Tab"));

  base::test::TestFuture<std::vector<RecentlyClosedEntryPtr>> future;
  EXPECT_CALL(page_, SetRecentlyClosedEntries(_))
      .WillOnce([&future](std::vector<RecentlyClosedEntryPtr> entries) {
        future.SetValue(std::move(entries));
      });
  ASSERT_NE(observer_, nullptr);
  observer_->TabRestoreServiceChanged(&mock_tab_restore_service_);

  EXPECT_THAT(future.Take(),
              ElementsAre(MatchesEntry(EntryType::kTab, "Loaded Tab",
                                       GURL("https://example.com/"), "4 min")));
}

TEST_F(RecentlyClosedPageHandlerTest,
       PushesUpdatesWhenTabRestoreServiceChanges) {
  const base::Time now = base::Time::Now();
  AddEntry(MakeTab(now - base::Minutes(2), /*with_navigation=*/true, u"Tab 1"));

  base::test::TestFuture<std::vector<RecentlyClosedEntryPtr>> future;
  EXPECT_CALL(page_, SetRecentlyClosedEntries(_))
      .WillOnce([&future](std::vector<RecentlyClosedEntryPtr> entries) {
        future.SetValue(std::move(entries));
      });
  ASSERT_NE(observer_, nullptr);
  observer_->TabRestoreServiceChanged(&mock_tab_restore_service_);

  EXPECT_THAT(future.Take(),
              ElementsAre(MatchesEntry(EntryType::kTab, "Tab 1",
                                       GURL("https://example.com/"), "2 min")));
}

TEST_F(RecentlyClosedPageHandlerTest, HandlesTabRestoreServiceDestroyed) {
  const base::Time now = base::Time::Now();
  AddEntry(MakeTab(now - base::Minutes(2), /*with_navigation=*/true, u"Tab 1"));

  ASSERT_NE(observer_, nullptr);
  observer_->TabRestoreServiceDestroyed(&mock_tab_restore_service_);

  EXPECT_THAT(FetchEntries(handler_.get(), &page_), IsEmpty());
}

TEST_F(RecentlyClosedPageHandlerTest, RestoreEntryRestoresById) {
  const SessionID id = SessionID::NewUnique();
  EXPECT_CALL(mock_tab_restore_service_,
              RestoreEntryById(&stub_live_tab_context_, id,
                               ui::mojom::WindowOpenDisposition::kUnknown))
      .WillOnce(
          Return(RestoreResult{.status = RestoreResult::Status::kRestored}));

  EXPECT_TRUE(RestoreEntry(handler_.get(), id.id()));
}

TEST_F(RecentlyClosedPageHandlerTest, RestoreEntryReturnsFalseWhenMissing) {
  const SessionID id = SessionID::NewUnique();
  EXPECT_CALL(mock_tab_restore_service_,
              RestoreEntryById(&stub_live_tab_context_, id,
                               ui::mojom::WindowOpenDisposition::kUnknown))
      .WillOnce(Return(
          RestoreResult{.status = RestoreResult::Status::kEntryNotFound}));

  EXPECT_FALSE(RestoreEntry(handler_.get(), id.id()));
}

TEST_F(RecentlyClosedPageHandlerTest,
       RestoreEntryRejectsInvalidSessionIdAndNullService) {
  EXPECT_CALL(mock_tab_restore_service_, RestoreEntryById(_, _, _)).Times(0);
  EXPECT_FALSE(RestoreEntry(handler_.get(), 0));
  EXPECT_FALSE(RestoreEntry(handler_.get(), -1));

  MockPage null_service_page;
  RecentlyClosedPageHandler null_service_handler(
      mojo::PendingReceiver<ntp::recently_closed::mojom::PageHandler>(),
      null_service_page.BindAndGetRemote(), nullptr,
      RecentlyClosedPageHandler::LiveTabContextGetter());
  EXPECT_FALSE(
      RestoreEntry(&null_service_handler, SessionID::NewUnique().id()));
}

TEST_F(RecentlyClosedPageHandlerTest, RestoreEntryReturnsFalseWhenNoContext) {
  EXPECT_CALL(mock_tab_restore_service_, RestoreEntryById(_, _, _)).Times(0);

  MockPage null_context_page;
  RecentlyClosedPageHandler null_context_handler(
      mojo::PendingReceiver<ntp::recently_closed::mojom::PageHandler>(),
      null_context_page.BindAndGetRemote(), &mock_tab_restore_service_,
      base::BindRepeating(
          []() -> sessions::LiveTabContext* { return nullptr; }));
  EXPECT_FALSE(
      RestoreEntry(&null_context_handler, SessionID::NewUnique().id()));
}

}  // namespace

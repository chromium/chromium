// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/recently_closed/recently_closed_page_handler.h"

#include <memory>
#include <utility>

#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/sessions/core/mock_tab_restore_service.h"
#include "components/sessions/core/serialized_navigation_entry_test_helper.h"
#include "components/sessions/core/session_types.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_types.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::NiceMock;
using ::testing::ReturnRef;

std::unique_ptr<sessions::tab_restore::Tab> MakeTab(
    base::Time timestamp,
    bool with_navigation = true) {
  auto tab = std::make_unique<sessions::tab_restore::Tab>();
  tab->timestamp = timestamp;
  if (with_navigation) {
    tab->navigations.push_back(sessions::SerializedNavigationEntryTestHelper::
                                   CreateNavigationForTest());
    tab->current_navigation_index = 0;
  }
  return tab;
}

std::unique_ptr<sessions::tab_restore::Window> MakeWindow(
    base::Time timestamp,
    sessions::SessionWindow::WindowType window_type =
        sessions::SessionWindow::TYPE_NORMAL,
    bool with_tab = true) {
  auto window = std::make_unique<sessions::tab_restore::Window>();
  window->timestamp = timestamp;
  window->window_type = window_type;
  if (with_tab) {
    window->tabs.push_back(MakeTab(timestamp));
    window->selected_tab_index = 0;
  }
  return window;
}

class RecentlyClosedPageHandlerTest : public testing::Test {
 public:
  void SetUp() override {
    ON_CALL(mock_tab_restore_service_, entries())
        .WillByDefault(ReturnRef(entries_));
    handler_ =
        std::make_unique<RecentlyClosedPageHandler>(&mock_tab_restore_service_);
  }

 protected:
  const sessions::tab_restore::Entry* AddEntry(
      std::unique_ptr<sessions::tab_restore::Entry> entry) {
    const sessions::tab_restore::Entry* raw_entry = entry.get();
    entries_.push_back(std::move(entry));
    return raw_entry;
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  sessions::TabRestoreService::Entries entries_;
  NiceMock<MockTabRestoreService> mock_tab_restore_service_;
  std::unique_ptr<RecentlyClosedPageHandler> handler_;
};

TEST_F(RecentlyClosedPageHandlerTest, NoEntriesWhenServiceIsNull) {
  RecentlyClosedPageHandler null_service_handler(nullptr);
  EXPECT_THAT(null_service_handler.GetRecentlyClosedEntries(), IsEmpty());
}

TEST_F(RecentlyClosedPageHandlerTest, ReturnsEmptyWhenNoEntries) {
  EXPECT_THAT(handler_->GetRecentlyClosedEntries(), IsEmpty());
}

TEST_F(RecentlyClosedPageHandlerTest,
       ReturnsRecentTabsAndNormalWindowsInOrder) {
  const base::Time now = base::Time::Now();
  const auto* tab = AddEntry(MakeTab(now - base::Minutes(5)));
  const auto* window = AddEntry(MakeWindow(now - base::Minutes(20)));
  const auto* older_tab = AddEntry(MakeTab(now - base::Minutes(45)));

  EXPECT_THAT(handler_->GetRecentlyClosedEntries(),
              ElementsAre(tab, window, older_tab));
}

TEST_F(RecentlyClosedPageHandlerTest, RespectsOneHourBoundary) {
  const base::Time now = base::Time::Now();
  const auto* exact_boundary_tab = AddEntry(MakeTab(now - base::Hours(1)));
  AddEntry(MakeTab(now - base::Hours(1) - base::Seconds(1)));
  AddEntry(MakeWindow(now - base::Hours(1) - base::Minutes(10)));

  EXPECT_THAT(handler_->GetRecentlyClosedEntries(),
              ElementsAre(exact_boundary_tab));
}

TEST_F(RecentlyClosedPageHandlerTest,
       SkipsNullTimestampsWithoutStoppingIteration) {
  const base::Time now = base::Time::Now();
  AddEntry(MakeTab(base::Time()));
  AddEntry(MakeWindow(base::Time()));
  const auto* valid_tab = AddEntry(MakeTab(now - base::Minutes(10)));

  EXPECT_THAT(handler_->GetRecentlyClosedEntries(), ElementsAre(valid_tab));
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

  const auto* tab = AddEntry(MakeTab(now - base::Minutes(10)));

  EXPECT_THAT(handler_->GetRecentlyClosedEntries(), ElementsAre(tab));
}

TEST_F(RecentlyClosedPageHandlerTest, SkipsEmptyTabsAndEmptyWindows) {
  const base::Time now = base::Time::Now();
  AddEntry(MakeTab(now - base::Minutes(2), /*with_navigation=*/false));
  AddEntry(MakeWindow(now - base::Minutes(3),
                      sessions::SessionWindow::TYPE_NORMAL,
                      /*with_tab=*/false));
  const auto* valid_window = AddEntry(MakeWindow(now - base::Minutes(5)));

  EXPECT_THAT(handler_->GetRecentlyClosedEntries(), ElementsAre(valid_window));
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
  const auto* normal_window = AddEntry(MakeWindow(now - base::Minutes(6)));

  EXPECT_THAT(handler_->GetRecentlyClosedEntries(), ElementsAre(normal_window));
}

}  // namespace

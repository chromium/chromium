// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/undo_close_tab_tool.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/test/test_future.h"
#include "base/uuid.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/actor/tools/undo_close_tab_tool_request.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/task_id.h"
#include "components/sessions/core/live_tab.h"
#include "components/sessions/core/live_tab_context.h"
#include "components/sessions/core/mock_tab_restore_service.h"
#include "components/sessions/core/serialized_navigation_entry.h"
#include "components/sessions/core/serialized_user_agent_override.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/session_types.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_service_observer.h"
#include "components/sessions/core/tab_restore_types.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/gfx/geometry/rect.h"

namespace actor {
namespace {

using ::base::test::TestFuture;
using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;
using RestoreResult = sessions::TabRestoreService::RestoreResult;

// Minimal stubs because UndoCloseTabTool only passes these pointers through and
// never dereferences them.
class StubLiveTab : public sessions::LiveTab {
 public:
  ~StubLiveTab() override = default;
  SessionID GetSessionID() const override { NOTREACHED(); }
  bool IsInitialBlankNavigation() override { NOTREACHED(); }
  int GetCurrentEntryIndex() override { NOTREACHED(); }
  int GetPendingEntryIndex() override { NOTREACHED(); }
  sessions::SerializedNavigationEntry GetEntryAtIndex(int) override {
    NOTREACHED();
  }
  sessions::SerializedNavigationEntry GetPendingEntry() override {
    NOTREACHED();
  }
  int GetEntryCount() override { NOTREACHED(); }
  sessions::SerializedUserAgentOverride GetUserAgentOverride() override {
    NOTREACHED();
  }
  base::WeakPtr<sessions::LiveTab> GetWeakPtr() override { NOTREACHED(); }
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
  ::ui::mojom::WindowShowState GetRestoredState() const override {
    NOTREACHED();
  }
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

class UndoCloseTabToolTest : public testing::Test {
 public:
  UndoCloseTabToolTest() = default;
  ~UndoCloseTabToolTest() override = default;

  void SetUp() override {
    profile_ = TestingProfile::Builder().Build();
    ON_CALL(delegate_, GetProfile()).WillByDefault(ReturnRef(*profile_));
    ON_CALL(delegate_, GetJournal()).WillByDefault(ReturnRef(journal_));
    resolved_context_ = &stub_context_;
  }

  void TearDown() override {
    observer_ = nullptr;
    mock_service_ = nullptr;
    resolved_context_ = nullptr;
    profile_.reset();
  }

  MockTabRestoreService& InstallMockTabRestoreService(bool is_loaded = true) {
    is_loaded_ = is_loaded;
    auto service = std::make_unique<NiceMock<MockTabRestoreService>>();
    mock_service_ = service.get();
    ON_CALL(*mock_service_, IsLoaded()).WillByDefault([this]() {
      return is_loaded_;
    });
    ON_CALL(*mock_service_, entries()).WillByDefault(ReturnRef(entries_));
    ON_CALL(*mock_service_, AddObserver(_))
        .WillByDefault([this](sessions::TabRestoreServiceObserver* observer) {
          observer_ = observer;
        });
    ON_CALL(*mock_service_, RemoveObserver(_))
        .WillByDefault([this](sessions::TabRestoreServiceObserver* observer) {
          if (observer_ == observer) {
            observer_ = nullptr;
          }
        });
    TabRestoreServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        profile_.get(),
        base::BindOnce([](std::unique_ptr<KeyedService> owned_service,
                          content::BrowserContext*) { return owned_service; },
                       std::move(service)));
    return *mock_service_;
  }

  SessionID PushEntry(std::unique_ptr<sessions::tab_restore::Entry> entry) {
    const SessionID id = entry->id;
    entries_.push_front(std::move(entry));
    return id;
  }

  SessionID PushTab() {
    return PushEntry(std::make_unique<sessions::tab_restore::Tab>());
  }

  void ClearEntries() { entries_.clear(); }

  void NotifyLoaded() {
    is_loaded_ = true;
    if (observer_) {
      observer_->TabRestoreServiceLoaded(mock_service_);
    }
  }

  void NotifyDestroyed() {
    if (observer_) {
      observer_->TabRestoreServiceDestroyed(mock_service_);
    }
  }

  std::unique_ptr<UndoCloseTabTool> CreateTool() {
    return std::make_unique<UndoCloseTabTool>(
        TaskId(1), delegate_, window_id_,
        base::BindRepeating(&UndoCloseTabToolTest::ResolveLiveTabContext,
                            base::Unretained(this)));
  }

  mojom::ActionResultPtr RunValidate(UndoCloseTabTool& tool) {
    TestFuture<mojom::ActionResultPtr> future;
    tool.Validate(future.GetCallback());
    return future.Take();
  }

  ToolResult RunInvoke(UndoCloseTabTool& tool) {
    TestFuture<ToolResult> future;
    tool.Invoke(future.GetCallback());
    return future.Take();
  }

  void set_resolved_context(sessions::LiveTabContext* context) {
    resolved_context_ = context;
  }

  StubLiveTabContext& stub_context() { return stub_context_; }
  StubLiveTab& stub_live_tab() { return stub_live_tab_; }

 private:
  sessions::LiveTabContext* ResolveLiveTabContext(Profile& profile,
                                                  SessionID window_id) {
    return resolved_context_;
  }

  content::BrowserTaskEnvironment task_environment_;
  const SessionID window_id_ = SessionID::NewUnique();
  StubLiveTab stub_live_tab_;
  StubLiveTabContext stub_context_;
  AggregatedJournal journal_;
  sessions::TabRestoreService::Entries entries_;
  bool is_loaded_ = true;
  std::unique_ptr<TestingProfile> profile_;
  NiceMock<MockToolDelegate> delegate_;
  raw_ptr<sessions::LiveTabContext> resolved_context_ = nullptr;
  raw_ptr<NiceMock<MockTabRestoreService>> mock_service_ = nullptr;
  raw_ptr<sessions::TabRestoreServiceObserver> observer_ = nullptr;
};

TEST_F(UndoCloseTabToolTest, RequestActsOnWebContentsReturnsFalse) {
  EXPECT_FALSE(UndoCloseTabToolRequest().ActsOnWebContents());
}

TEST_F(UndoCloseTabToolTest, ValidateReturnsServiceUnavailableWhenServiceNull) {
  std::unique_ptr<UndoCloseTabTool> tool = CreateTool();

  mojom::ActionResultPtr result = RunValidate(*tool);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code,
            mojom::ActionResultCode::kUndoCloseTabServiceUnavailable);
}

TEST_F(UndoCloseTabToolTest, ValidateReturnsNoClosedEntriesWhenEmpty) {
  InstallMockTabRestoreService(/*is_loaded=*/true);
  std::unique_ptr<UndoCloseTabTool> tool = CreateTool();

  mojom::ActionResultPtr result = RunValidate(*tool);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code,
            mojom::ActionResultCode::kUndoCloseTabNoClosedEntries);
}

TEST_F(UndoCloseTabToolTest,
       ValidateReturnsNoClosedEntriesWhenOnlyNonTabEntriesExist) {
  InstallMockTabRestoreService(/*is_loaded=*/true);
  PushEntry(std::make_unique<sessions::tab_restore::Window>());
  PushEntry(std::make_unique<sessions::tab_restore::Group>());
  PushEntry(std::make_unique<sessions::tab_restore::Split>());
  std::unique_ptr<UndoCloseTabTool> tool = CreateTool();

  mojom::ActionResultPtr result = RunValidate(*tool);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code,
            mojom::ActionResultCode::kUndoCloseTabNoClosedEntries);
}

TEST_F(UndoCloseTabToolTest,
       ValidateReturnsWindowWentAwayWhenContextResolverReturnsNull) {
  InstallMockTabRestoreService(/*is_loaded=*/true);
  PushTab();
  set_resolved_context(nullptr);
  std::unique_ptr<UndoCloseTabTool> tool = CreateTool();

  mojom::ActionResultPtr result = RunValidate(*tool);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kWindowWentAway);
}

TEST_F(UndoCloseTabToolTest, ValidateWaitsForAsyncLoadAndSucceeds) {
  InstallMockTabRestoreService(/*is_loaded=*/false);
  std::unique_ptr<UndoCloseTabTool> tool = CreateTool();

  TestFuture<mojom::ActionResultPtr> future;
  tool->Validate(future.GetCallback());
  ASSERT_FALSE(future.IsReady());

  PushTab();
  NotifyLoaded();
  mojom::ActionResultPtr result = future.Take();
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
}

TEST_F(UndoCloseTabToolTest, ValidateSucceedsWhenLoadCompletesSynchronously) {
  MockTabRestoreService& service =
      InstallMockTabRestoreService(/*is_loaded=*/false);
  ON_CALL(service, LoadTabsFromLastSession()).WillByDefault([this]() {
    PushTab();
    NotifyLoaded();
  });
  std::unique_ptr<UndoCloseTabTool> tool = CreateTool();

  mojom::ActionResultPtr result = RunValidate(*tool);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kOk);
}

TEST_F(UndoCloseTabToolTest,
       ValidateReturnsServiceUnavailableWhenServiceDestroyedDuringLoad) {
  InstallMockTabRestoreService(/*is_loaded=*/false);
  std::unique_ptr<UndoCloseTabTool> tool = CreateTool();

  TestFuture<mojom::ActionResultPtr> future;
  tool->Validate(future.GetCallback());
  NotifyDestroyed();
  mojom::ActionResultPtr result = future.Take();
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code,
            mojom::ActionResultCode::kUndoCloseTabServiceUnavailable);
}

TEST_F(UndoCloseTabToolTest,
       CancelDuringPendingLoadReturnsInvokeCanceledAndIgnoresLateLoad) {
  InstallMockTabRestoreService(/*is_loaded=*/false);
  std::unique_ptr<UndoCloseTabTool> tool = CreateTool();

  TestFuture<mojom::ActionResultPtr> future;
  tool->Validate(future.GetCallback());
  tool->Cancel();
  PushTab();
  NotifyLoaded();
  mojom::ActionResultPtr result = future.Take();
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kInvokeCanceled);
}

TEST_F(UndoCloseTabToolTest,
       InvokeRestoresMostRecentTabEntryWithUnknownDisposition) {
  MockTabRestoreService& service =
      InstallMockTabRestoreService(/*is_loaded=*/true);
  PushTab();
  const SessionID most_recent_tab_id = PushTab();
  EXPECT_CALL(service,
              RestoreEntryById(&stub_context(), most_recent_tab_id,
                               ::ui::mojom::WindowOpenDisposition::kUnknown))
      .WillOnce(Return(RestoreResult{.status = RestoreResult::Status::kRestored,
                                     .restored_tabs = {&stub_live_tab()}}));
  std::unique_ptr<UndoCloseTabTool> tool = CreateTool();

  mojom::ActionResultPtr validate_result = RunValidate(*tool);
  ASSERT_TRUE(validate_result);
  ASSERT_EQ(validate_result->code, mojom::ActionResultCode::kOk);

  RunInvoke(*tool);
}

TEST_F(UndoCloseTabToolTest, InvokeSkipsNewerNonTabEntries) {
  MockTabRestoreService& service =
      InstallMockTabRestoreService(/*is_loaded=*/true);
  PushTab();
  const SessionID target_tab_id = PushTab();
  PushEntry(std::make_unique<sessions::tab_restore::Group>());
  PushEntry(std::make_unique<sessions::tab_restore::Window>());
  ON_CALL(service, RestoreEntryById(_, target_tab_id, _))
      .WillByDefault(
          Return(RestoreResult{.status = RestoreResult::Status::kRestored,
                               .restored_tabs = {&stub_live_tab()}}));
  std::unique_ptr<UndoCloseTabTool> tool = CreateTool();

  mojom::ActionResultPtr validate_result = RunValidate(*tool);
  ASSERT_TRUE(validate_result);
  ASSERT_EQ(validate_result->code, mojom::ActionResultCode::kOk);

  EXPECT_TRUE(RunInvoke(*tool).Ok());
}

TEST_F(UndoCloseTabToolTest, InvokeReturnsRestoreFailedWhenEntryNotFound) {
  InstallMockTabRestoreService(/*is_loaded=*/true);
  PushTab();
  std::unique_ptr<UndoCloseTabTool> tool = CreateTool();

  mojom::ActionResultPtr validate_result = RunValidate(*tool);
  ASSERT_TRUE(validate_result);
  ASSERT_EQ(validate_result->code, mojom::ActionResultCode::kOk);

  ToolResult result = RunInvoke(*tool);
  ASSERT_TRUE(result.error().has_value());
  EXPECT_EQ(result.error()->code,
            mojom::ActionResultCode::kUndoCloseTabRestoreFailed);
}

TEST_F(UndoCloseTabToolTest,
       InvokeReturnsRestoreFailedWhenRestoreEntryByIdReturnsEmptyVector) {
  MockTabRestoreService& service =
      InstallMockTabRestoreService(/*is_loaded=*/true);
  PushTab();
  ON_CALL(service, RestoreEntryById)
      .WillByDefault(
          Return(RestoreResult{.status = RestoreResult::Status::kRestored}));
  std::unique_ptr<UndoCloseTabTool> tool = CreateTool();

  mojom::ActionResultPtr validate_result = RunValidate(*tool);
  ASSERT_TRUE(validate_result);
  ASSERT_EQ(validate_result->code, mojom::ActionResultCode::kOk);

  ToolResult result = RunInvoke(*tool);
  ASSERT_TRUE(result.error().has_value());
  EXPECT_EQ(result.error()->code,
            mojom::ActionResultCode::kUndoCloseTabRestoreFailed);
}

TEST_F(UndoCloseTabToolTest,
       InvokeReturnsNoClosedEntriesWhenTabEntriesClearedAfterValidate) {
  InstallMockTabRestoreService(/*is_loaded=*/true);
  PushTab();
  std::unique_ptr<UndoCloseTabTool> tool = CreateTool();

  mojom::ActionResultPtr validate_result = RunValidate(*tool);
  ASSERT_TRUE(validate_result);
  ASSERT_EQ(validate_result->code, mojom::ActionResultCode::kOk);

  ClearEntries();

  ToolResult result = RunInvoke(*tool);
  ASSERT_TRUE(result.error().has_value());
  EXPECT_EQ(result.error()->code,
            mojom::ActionResultCode::kUndoCloseTabNoClosedEntries);
}

TEST_F(UndoCloseTabToolTest,
       InvokeReturnsWindowWentAwayWhenContextDisappearsAfterValidate) {
  InstallMockTabRestoreService(/*is_loaded=*/true);
  PushTab();
  std::unique_ptr<UndoCloseTabTool> tool = CreateTool();

  mojom::ActionResultPtr validate_result = RunValidate(*tool);
  ASSERT_TRUE(validate_result);
  ASSERT_EQ(validate_result->code, mojom::ActionResultCode::kOk);

  set_resolved_context(nullptr);

  ToolResult result = RunInvoke(*tool);
  ASSERT_TRUE(result.error().has_value());
  EXPECT_EQ(result.error()->code, mojom::ActionResultCode::kWindowWentAway);
}

}  // namespace
}  // namespace actor

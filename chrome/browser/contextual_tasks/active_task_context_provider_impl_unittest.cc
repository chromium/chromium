// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/active_task_context_provider_impl.h"

#include <memory>
#include <set>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_test_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_panel_controller.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "components/contextual_tasks/public/context_decoration_params.h"
#include "components/contextual_tasks/public/contextual_task.h"
#include "components/contextual_tasks/public/contextual_task_context.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/mock_contextual_tasks_service.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/optimization_guide/content/browser/page_context_eligibility.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/lens_server_proto/search_communication.pb.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/gfx/range/range.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#endif

namespace contextual_tasks {

using testing::_;
using testing::Invoke;
using testing::NiceMock;
using testing::Return;
using testing::ReturnRef;

class MockObserver : public ActiveTaskContextProvider::Observer {
 public:
  MOCK_METHOD(void,
              OnContextTabsChanged,
              (const std::set<tabs::TabHandle>&),
              (override));
  MOCK_METHOD(void, OnActiveTaskContextProviderDestroyed, (), (override));
};

class ActiveTaskContextProviderImplTest : public testing::Test {
 public:
  void SetUp() override {
    SKIP_IF_CONTEXTUAL_TASKS_UNSUPPORTED();
    InitializeFeatureList();
    profile_ = std::make_unique<TestingProfile>();
    browser_window_ = std::make_unique<NiceMock<MockBrowserWindowInterface>>();

    ContextualTasksServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(), base::BindOnce([](content::BrowserContext* context) {
          return std::unique_ptr<KeyedService>(
              std::make_unique<NiceMock<MockContextualTasksService>>());
        }));
    contextual_tasks_service_ = static_cast<MockContextualTasksService*>(
        ContextualTasksServiceFactory::GetForProfile(profile_.get()));

    ON_CALL(*browser_window_, GetProfile())
        .WillByDefault(Return(profile_.get()));
    ON_CALL(*browser_window_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(unowned_user_data_host_));

    tab_list_ = std::make_unique<NiceMock<MockTabListInterface>>();
    ON_CALL(*tab_list_, AddTabListInterfaceObserver(_))
        .WillByDefault([this](TabListInterfaceObserver* observer) {
          tab_list_observers_.AddObserver(observer);
        });
    ON_CALL(*tab_list_, RemoveTabListInterfaceObserver(_))
        .WillByDefault([this](TabListInterfaceObserver* observer) {
          tab_list_observers_.RemoveObserver(observer);
        });

    contextual_tasks_panel_controller_ =
        std::make_unique<NiceMock<MockContextualTasksPanelController>>();

    // Inject into host using production-compatible keys.
    tab_list_registration_ =
        std::make_unique<ui::ScopedUnownedUserData<TabListInterface>>(
            unowned_user_data_host_, *tab_list_);

    provider_ = std::make_unique<ActiveTaskContextProviderImpl>(
        browser_window_.get(), contextual_tasks_service_);
    provider_->SetContextualTasksPanelController(
        contextual_tasks_panel_controller_.get());
    provider_->AddObserver(&observer_);
  }

  virtual void InitializeFeatureList() {
    // Context management is enabled by the tests that cover it.
    feature_list_.InitWithFeatures({kContextualTasks},
                                   {omnibox::kContextManagementInComposebox});
  }

  void TearDown() override {
    if (IsSkipped()) {
      return;
    }
    provider_->RemoveObserver(&observer_);
    provider_.reset();
    contextual_tasks_panel_controller_.reset();
    tab_list_registration_.reset();
    tab_list_.reset();
    contextual_tasks_service_ = nullptr;
    browser_window_.reset();

    // WebContents must be destroyed before Profile.
    web_contents_.clear();
    tabs_.clear();

    profile_.reset();
  }

  tabs::TabInterface* CreateMockTab() {
    auto tab = std::make_unique<tabs::MockTabInterface>();
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                          nullptr);
    content::WebContents* web_contents_ptr = web_contents.get();
    sessions::SessionTabHelper::CreateForWebContents(web_contents_ptr,
                                                     base::NullCallback());
    ContextualSearchWebContentsHelper::CreateForWebContents(web_contents_ptr);
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents_ptr,
                                                         tab.get());

    ON_CALL(*tab, GetContents()).WillByDefault(Return(web_contents_ptr));
    ON_CALL(*tab, GetBrowserWindowInterface())
        .WillByDefault(Return(browser_window_.get()));

    tabs::TabInterface* tab_ptr = tab.get();
    tabs_.push_back(std::move(tab));
    web_contents_.push_back(std::move(web_contents));
    return tab_ptr;
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  std::unique_ptr<MockBrowserWindowInterface> browser_window_;
  raw_ptr<MockContextualTasksService> contextual_tasks_service_;

  std::unique_ptr<MockTabListInterface> tab_list_;
  std::unique_ptr<ui::ScopedUnownedUserData<TabListInterface>>
      tab_list_registration_;

  std::unique_ptr<MockContextualTasksPanelController>
      contextual_tasks_panel_controller_;

  base::ObserverList<TabListInterfaceObserver> tab_list_observers_;
  std::unique_ptr<ActiveTaskContextProviderImpl> provider_;
  NiceMock<MockObserver> observer_;
  contextual_search::MockContextualSearchSessionHandle dummy_handle_;
  std::vector<std::unique_ptr<tabs::TabInterface>> tabs_;
  std::vector<std::unique_ptr<content::WebContents>> web_contents_;
};

TEST_F(ActiveTaskContextProviderImplTest, RefreshContextNoTaskId) {
  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillOnce(Return(std::make_pair(std::nullopt, nullptr)));
  EXPECT_CALL(observer_, OnContextTabsChanged(std::set<tabs::TabHandle>()))
      .Times(1);

  provider_->RefreshContext();
}

TEST_F(ActiveTaskContextProviderImplTest, RefreshContextWithTabs) {
  tabs::TabInterface* tab1 = CreateMockTab();
  SessionID id1 = sessions::SessionTabHelper::IdForTab(tab1->GetContents());

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  UrlResource resource(GURL("https://example.com"), ResourceType::kWebpage);
  resource.tab_id = id1;
  task.AddUrlResource(resource);

  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillOnce(Return(std::make_pair(task_id, &dummy_handle_)));

  EXPECT_CALL(*contextual_tasks_service_, GetContextForTask(task_id, _, _, _))
      .WillOnce([&task](const base::Uuid&,
                        const std::set<ContextualTaskContextSource>&,
                        std::unique_ptr<ContextDecorationParams>,
                        base::OnceCallback<void(
                            std::unique_ptr<ContextualTaskContext>)> callback) {
        std::move(callback).Run(std::make_unique<ContextualTaskContext>(task));
      });

  EXPECT_CALL(*tab_list_, GetTabCount()).WillRepeatedly(Return(1));
  EXPECT_CALL(*tab_list_, GetTab(0)).WillRepeatedly(Return(tab1));

  std::set<tabs::TabHandle> expected_tabs = {tab1->GetHandle()};
  base::RunLoop run_loop;
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  provider_->RefreshContext();
  run_loop.Run();
}

// Regression test: the underline must survive even when the task context
// (populated from server-echoed URL resources) has no attachment carrying a
// tab id, as long as the session still holds the tab as submitted/persisted
// context.
TEST_F(ActiveTaskContextProviderImplTest,
       RefreshContextUsesSessionSubmittedTabsWhenContextLacksTabId) {
  tabs::TabInterface* tab1 = CreateMockTab();
  SessionID id1 = sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  const GURL url("https://example.com");

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  // Server-style resource: same URL, but no tab id.
  task.AddUrlResource(UrlResource(url, ResourceType::kWebpage));

  contextual_search::FileInfo file_info;
  file_info.tab_session_id = id1;
  file_info.tab_url = url;
  file_info.tab_title = "Example";
  EXPECT_CALL(dummy_handle_, GetSubmittedContextFileInfos())
      .WillRepeatedly(
          Return(std::vector<contextual_search::FileInfo>{file_info}));

  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillOnce(Return(std::make_pair(task_id, &dummy_handle_)));

  EXPECT_CALL(*contextual_tasks_service_, GetContextForTask(task_id, _, _, _))
      .WillOnce([&task](const base::Uuid&,
                        const std::set<ContextualTaskContextSource>&,
                        std::unique_ptr<ContextDecorationParams>,
                        base::OnceCallback<void(
                            std::unique_ptr<ContextualTaskContext>)> callback) {
        std::move(callback).Run(std::make_unique<ContextualTaskContext>(task));
      });

  EXPECT_CALL(*tab_list_, GetTabCount()).WillRepeatedly(Return(1));
  EXPECT_CALL(*tab_list_, GetTab(0)).WillRepeatedly(Return(tab1));

  std::set<tabs::TabHandle> expected_tabs = {tab1->GetHandle()};
  base::RunLoop run_loop;
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  provider_->RefreshContext();
  run_loop.Run();
}

// Session-sourced tabs are subject to the same token gate as context
// attachments: if the session no longer has a token for the tab, it is not
// underlined.
TEST_F(ActiveTaskContextProviderImplTest,
       RefreshContextIgnoresSessionSubmittedTabWithoutToken) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      omnibox::kContextManagementInComposebox);

  tabs::TabInterface* tab1 = CreateMockTab();
  SessionID id1 = sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  const GURL url("https://example.com");

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);

  contextual_search::FileInfo file_info;
  file_info.tab_session_id = id1;
  file_info.tab_url = url;
  EXPECT_CALL(dummy_handle_, GetSubmittedContextFileInfos())
      .WillRepeatedly(
          Return(std::vector<contextual_search::FileInfo>{file_info}));
  // `dummy_handle_` holds no uploaded/submitted/persisted tokens, so
  // GetTokenForTab(id1) is empty.

  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillOnce(Return(std::make_pair(task_id, &dummy_handle_)));

  EXPECT_CALL(*contextual_tasks_service_, GetContextForTask(task_id, _, _, _))
      .WillOnce([&task](const base::Uuid&,
                        const std::set<ContextualTaskContextSource>&,
                        std::unique_ptr<ContextDecorationParams>,
                        base::OnceCallback<void(
                            std::unique_ptr<ContextualTaskContext>)> callback) {
        std::move(callback).Run(std::make_unique<ContextualTaskContext>(task));
      });

  EXPECT_CALL(*tab_list_, GetTabCount()).WillRepeatedly(Return(1));
  EXPECT_CALL(*tab_list_, GetTab(0)).WillRepeatedly(Return(tab1));

  base::RunLoop run_loop;
  EXPECT_CALL(observer_, OnContextTabsChanged(std::set<tabs::TabHandle>()))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  provider_->RefreshContext();
  run_loop.Run();
}

TEST_F(ActiveTaskContextProviderImplTest,
       RefreshContextClearsUnderlinesWhenSmartTabSharingToggled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      omnibox::kContextManagementInComposebox);

  tabs::TabInterface* tab1 = CreateMockTab();
  SessionID id1 = sessions::SessionTabHelper::IdForTab(tab1->GetContents());

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  UrlResource resource(GURL("https://example.com"), ResourceType::kWebpage);
  resource.tab_id = id1;
  task.AddUrlResource(resource);

  dummy_handle_.set_smart_tab_sharing_toggled_since_last_turn(true);

  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillOnce(Return(std::make_pair(task_id, &dummy_handle_)));

  EXPECT_CALL(*contextual_tasks_service_, GetContextForTask(task_id, _, _, _))
      .WillOnce([&task](const base::Uuid&,
                        const std::set<ContextualTaskContextSource>&,
                        std::unique_ptr<ContextDecorationParams>,
                        base::OnceCallback<void(
                            std::unique_ptr<ContextualTaskContext>)> callback) {
        std::move(callback).Run(std::make_unique<ContextualTaskContext>(task));
      });

  EXPECT_CALL(*tab_list_, GetTabCount()).WillRepeatedly(Return(1));
  EXPECT_CALL(*tab_list_, GetTab(0)).WillRepeatedly(Return(tab1));

  base::RunLoop run_loop;
  EXPECT_CALL(observer_, OnContextTabsChanged(std::set<tabs::TabHandle>()))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  provider_->RefreshContext();
  run_loop.Run();
}

TEST_F(ActiveTaskContextProviderImplTest, AutoSuggestedTab) {
  tabs::TabInterface* tab1 = CreateMockTab();

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);

  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillOnce(Return(std::make_pair(task_id, &dummy_handle_)));

  EXPECT_CALL(*contextual_tasks_service_, GetContextForTask(task_id, _, _, _))
      .WillOnce([&task](const base::Uuid&,
                        const std::set<ContextualTaskContextSource>&,
                        std::unique_ptr<ContextDecorationParams>,
                        base::OnceCallback<void(
                            std::unique_ptr<ContextualTaskContext>)> callback) {
        std::move(callback).Run(std::make_unique<ContextualTaskContext>(task));
      });

  // Mock controller behavior.
  EXPECT_CALL(*contextual_tasks_panel_controller_,
              IsPanelOpenForContextualTask())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*contextual_tasks_panel_controller_, GetAutoSuggestedTabHandle())
      .WillRepeatedly(Return(tab1->GetHandle()));

  // Expected tabs should include tab1.
  std::set<tabs::TabHandle> expected_tabs = {tab1->GetHandle()};
  base::RunLoop run_loop;
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  provider_->RefreshContext();
  run_loop.Run();
}

TEST_F(ActiveTaskContextProviderImplTest, RefreshContextStaleCallback) {
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);

  base::OnceCallback<void(std::unique_ptr<ContextualTaskContext>)>
      captured_callback;

  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillRepeatedly(Return(std::make_pair(task_id, &dummy_handle_)));

  EXPECT_CALL(*contextual_tasks_service_, GetContextForTask(task_id, _, _, _))
      .WillOnce(
          [&captured_callback](
              const base::Uuid&, const std::set<ContextualTaskContextSource>&,
              std::unique_ptr<ContextDecorationParams>,
              base::OnceCallback<void(std::unique_ptr<ContextualTaskContext>)>
                  callback) { captured_callback = std::move(callback); })
      .WillOnce(
          [](const base::Uuid&, const std::set<ContextualTaskContextSource>&,
             std::unique_ptr<ContextDecorationParams>,
             base::OnceCallback<void(std::unique_ptr<ContextualTaskContext>)>
                 callback) {
            std::move(callback).Run(std::make_unique<ContextualTaskContext>(
                ContextualTask(base::Uuid::GenerateRandomV4())));
          });

  // First call to RefreshContext.
  provider_->RefreshContext();
  EXPECT_TRUE(captured_callback);

  // Second call to RefreshContext should invalidate the first callback.
  // This second call will trigger OnContextTabsChanged immediately due to our
  // mock.
  base::RunLoop run_loop;
  EXPECT_CALL(observer_, OnContextTabsChanged(_))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
  provider_->RefreshContext();
  run_loop.Run();

  // Run the first (stale) callback. It should NOT trigger OnContextTabsChanged.
  EXPECT_CALL(observer_, OnContextTabsChanged(_)).Times(0);
  std::move(captured_callback)
      .Run(std::make_unique<ContextualTaskContext>(task));
}

TEST_F(ActiveTaskContextProviderImplTest, ServiceObserversTriggerRefresh) {
  // Set expectations for RefreshContext which will be called by each observer.
  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillRepeatedly(Return(std::make_pair(std::nullopt, nullptr)));
  EXPECT_CALL(observer_, OnContextTabsChanged(_)).Times(5);

  ContextualTask task(base::Uuid::GenerateRandomV4());
  provider_->OnTaskAdded(task, ContextualTasksService::TriggerSource::kUnknown);
  provider_->OnTaskUpdated(task,
                           ContextualTasksService::TriggerSource::kUnknown);
  provider_->OnTaskRemoved(task.GetTaskId(),
                           ContextualTasksService::TriggerSource::kUnknown);
  provider_->OnTaskAssociatedToTab(task.GetTaskId(), SessionID::NewUnique());
  provider_->OnTaskDisassociatedFromTab(task.GetTaskId(),
                                        SessionID::NewUnique());
}

TEST_F(ActiveTaskContextProviderImplTest, ActiveTabChanged) {
  tabs::TabInterface* tab1 = CreateMockTab();

  // When active tab changes, RefreshContext is called.
  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillOnce(Return(std::make_pair(std::nullopt, nullptr)));
  EXPECT_CALL(observer_, OnContextTabsChanged(_)).Times(1);

  // Simulate active tab change.
  for (auto& observer : tab_list_observers_) {
    observer.OnActiveTabChanged(*tab_list_, tab1);
  }
}

TEST_F(ActiveTaskContextProviderImplTest, PrimaryPageChanged) {
  tabs::TabInterface* tab = CreateMockTab();

  // When active tab changes, RefreshContext is called.
  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillRepeatedly(Return(std::make_pair(std::nullopt, nullptr)));
  EXPECT_CALL(observer_, OnContextTabsChanged(_)).Times(1);

  for (auto& observer : tab_list_observers_) {
    observer.OnActiveTabChanged(*tab_list_, tab);
  }

  // Simulate primary page change on the active tab.
  EXPECT_CALL(observer_, OnContextTabsChanged(_)).Times(1);
  provider_->PrimaryPageChanged(tab->GetContents()->GetPrimaryPage());
}

TEST_F(ActiveTaskContextProviderImplTest, LocalTabUnderlines) {
  tabs::TabInterface* tab1 = CreateMockTab();
  tabs::TabInterface* tab2 = CreateMockTab();

  // Add a tab and expect `onContextTabsChanged` to be called once.
  std::set<tabs::TabHandle> expected_tabs = {tab1->GetHandle()};
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs)).Times(1);
  provider_->AddLocalTabUnderline(tab1->GetHandle(), tab1->GetContents());

  // Add another tab and expect `onContextTabsChanged` to be called again.
  expected_tabs = {tab1->GetHandle(), tab2->GetHandle()};
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs)).Times(1);
  provider_->AddLocalTabUnderline(tab2->GetHandle(), tab1->GetContents());

  // Remove one tab and expect `onContextTabsChanged` to be called again.
  expected_tabs = {tab2->GetHandle()};
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs)).Times(1);
  provider_->RemoveLocalTabUnderline(tab1->GetHandle(), tab1->GetContents());

  // Clear all local underlines and expect that `onContextTabsChanged` to be
  // called again.
  EXPECT_CALL(observer_, OnContextTabsChanged(std::set<tabs::TabHandle>()))
      .Times(1);
  provider_->ClearAllLocalTabUnderlines();
}

TEST_F(ActiveTaskContextProviderImplTest,
       AddLocalTabUnderlineIgnoresInvalidDetachedAndCrossWindowTabs) {
  // `AddLocalTabUnderline()` is a no-op for a null source, so pass a live
  // source `WebContents` to exercise the tab checks.
  tabs::TabInterface* own_tab = CreateMockTab();
  content::WebContents* const source_contents = own_tab->GetContents();

  MockBrowserWindowInterface other_window;
  std::unique_ptr<content::WebContents> cross_window_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  tabs::MockTabInterface cross_window_tab;
  ON_CALL(cross_window_tab, GetContents())
      .WillByDefault(Return(cross_window_contents.get()));
  ON_CALL(cross_window_tab, GetBrowserWindowInterface())
      .WillByDefault(Return(&other_window));

  std::unique_ptr<content::WebContents> detached_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  tabs::MockTabInterface detached_tab;
  ON_CALL(detached_tab, GetContents())
      .WillByDefault(Return(detached_contents.get()));
  ON_CALL(detached_tab, GetBrowserWindowInterface())
      .WillByDefault(Return(nullptr));

  int32_t closed_handle_id = tabs::TabHandle::NullValue;
  {
    tabs::MockTabInterface closed_tab;
    closed_handle_id = closed_tab.GetHandle().raw_value();
  }

  EXPECT_CALL(observer_, OnContextTabsChanged(_)).Times(0);
  provider_->AddLocalTabUnderline(tabs::TabHandle::Null(), source_contents);
  provider_->AddLocalTabUnderline(tabs::TabHandle(closed_handle_id),
                                  source_contents);
  provider_->AddLocalTabUnderline(cross_window_tab.GetHandle(),
                                  source_contents);
  provider_->AddLocalTabUnderline(detached_tab.GetHandle(), source_contents);

  // Navigating rejected tabs must not fire navigation-observer updates on
  // `provider_`.
  content::WebContentsTester::For(cross_window_contents.get())
      ->NavigateAndCommit(GURL("https://example.com/cross"));
  content::WebContentsTester::For(detached_contents.get())
      ->NavigateAndCommit(GURL("https://example.com/detached"));
  testing::Mock::VerifyAndClearExpectations(&observer_);

  // Positive control: a same-window tab is underlined without leaking any of
  // the rejected handles into the active underline set.
  std::set<tabs::TabHandle> expected_tabs = {own_tab->GetHandle()};
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs)).Times(1);
  provider_->AddLocalTabUnderline(own_tab->GetHandle(), source_contents);
}

TEST_F(ActiveTaskContextProviderImplTest,
       PrimaryPageChangedClearsLocalUnderlines) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      omnibox::kContextManagementInComposebox);

  tabs::TabInterface* tab = CreateMockTab();

  // Mock panel controller to return nullopt session to avoid context fetching
  // for side panel that is not being used in the test.
  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillRepeatedly(Return(std::make_pair(std::nullopt, nullptr)));
  EXPECT_CALL(*tab_list_, GetActiveTab()).WillRepeatedly(Return(tab));

  // Add local tab underline and expect `onContextTabsChanged` to be called.
  std::set<tabs::TabHandle> expected_tabs = {tab->GetHandle()};
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs)).Times(1);
  provider_->AddLocalTabUnderline(tab->GetHandle(), tab->GetContents());

  // Simulate active tab change, which should trigger `onContextTabsChanged`.
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs)).Times(1);
  for (auto& observer : tab_list_observers_) {
    observer.OnActiveTabChanged(*tab_list_, tab);
  }

  // Simulate primary page change on the active tab (navigating away from AIM to
  // normal URL). This should clear local underlines and notify observers.
  EXPECT_CALL(observer_, OnContextTabsChanged(std::set<tabs::TabHandle>()))
      .Times(1);
  provider_->PrimaryPageChanged(tab->GetContents()->GetPrimaryPage());
}

TEST_F(ActiveTaskContextProviderImplTest,
       ActiveTabNavigationDoesNotClearTabUnderlines) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      omnibox::kContextManagementInComposebox);

  tabs::TabInterface* tab1 = CreateMockTab();
  tabs::TabInterface* tab2 = CreateMockTab();

  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillRepeatedly(Return(std::make_pair(std::nullopt, nullptr)));

  // `tab1` is the active tab initially.
  EXPECT_CALL(*tab_list_, GetActiveTab()).WillRepeatedly(Return(tab1));
  EXPECT_CALL(*tab_list_, GetTabCount()).WillRepeatedly(Return(2));
  EXPECT_CALL(*tab_list_, GetTab(0)).WillRepeatedly(Return(tab1));
  EXPECT_CALL(*tab_list_, GetTab(1)).WillRepeatedly(Return(tab2));

  // Add `tab2` as local tab underline for active `tab1`.
  std::set<tabs::TabHandle> expected_tabs = {tab2->GetHandle()};
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs)).Times(1);
  provider_->AddLocalTabUnderline(tab2->GetHandle(), tab1->GetContents());

  // Simulate active tab switch to `tab2`. Should have no tab underlines.
  EXPECT_CALL(*tab_list_, GetActiveTab()).WillRepeatedly(Return(tab2));
  EXPECT_CALL(observer_, OnContextTabsChanged(std::set<tabs::TabHandle>()))
      .Times(1);
  for (auto& observer : tab_list_observers_) {
    observer.OnActiveTabChanged(*tab_list_, tab2);
  }

  // Simulate primary page change on the active tab `tab2` (navigating away to
  // normal URL). This should not clear `tab1`'s underlines. Since `tab2`
  // doesn't have local underlines, `OnContextTabsChanged` is called with empty
  // set.
  EXPECT_CALL(observer_, OnContextTabsChanged(std::set<tabs::TabHandle>()))
      .Times(1);
  provider_->PrimaryPageChanged(tab2->GetContents()->GetPrimaryPage());

  // Simulate switching active tab back to `tab1`. `tab2` underline under
  // `tab1` reappears because it was not cleared.
  EXPECT_CALL(*tab_list_, GetActiveTab()).WillRepeatedly(Return(tab1));
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs)).Times(1);
  for (auto& observer : tab_list_observers_) {
    observer.OnActiveTabChanged(*tab_list_, tab1);
  }
}

TEST_F(ActiveTaskContextProviderImplTest,
       ActiveTabSwitchingHidesAndRestoresLocalUnderlines) {
  tabs::TabInterface* tab1 = CreateMockTab();
  tabs::TabInterface* tab2 = CreateMockTab();

  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillRepeatedly(Return(std::make_pair(std::nullopt, nullptr)));

  // `tab1` is the active tab initially.
  EXPECT_CALL(*tab_list_, GetActiveTab()).WillRepeatedly(Return(tab1));

  // Add local tab underline while `tab1` is active.
  std::set<tabs::TabHandle> expected_tabs = {tab2->GetHandle()};
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs)).Times(1);
  provider_->AddLocalTabUnderline(tab2->GetHandle(), tab1->GetContents());

  // Simulate active tab switch to `tab2`.
  EXPECT_CALL(*tab_list_, GetActiveTab()).WillRepeatedly(Return(tab2));
  EXPECT_CALL(observer_, OnContextTabsChanged(std::set<tabs::TabHandle>()))
      .Times(1);
  for (auto& observer : tab_list_observers_) {
    observer.OnActiveTabChanged(*tab_list_, tab2);
  }

  // Simulate switching active tab back to `tab1`. Underline reappears.
  EXPECT_CALL(*tab_list_, GetActiveTab()).WillRepeatedly(Return(tab1));
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs)).Times(1);
  for (auto& observer : tab_list_observers_) {
    observer.OnActiveTabChanged(*tab_list_, tab1);
  }
}

TEST_F(ActiveTaskContextProviderImplTest, ObserverNotifiedOnDestruction) {
  NiceMock<MockBrowserWindowInterface> local_window;
  ui::UnownedUserDataHost local_user_data_host;
  ON_CALL(local_window, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(local_user_data_host));

  auto local_provider = std::make_unique<ActiveTaskContextProviderImpl>(
      &local_window, contextual_tasks_service_);

  NiceMock<MockObserver> local_observer;
  local_provider->AddObserver(&local_observer);

  EXPECT_CALL(local_observer, OnActiveTaskContextProviderDestroyed()).Times(1);

  local_provider.reset();
}

class ActiveTaskContextProviderImplSidePanelOnlyTest
    : public ActiveTaskContextProviderImplTest {
 public:
  void InitializeFeatureList() override {
    feature_list_.InitWithFeatures({kContextualTasksSidePanel},
                                   {kContextualTasks});
  }
};

TEST_F(ActiveTaskContextProviderImplSidePanelOnlyTest,
       RefreshContextWhenSidePanelOnlyEnabled) {
  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillOnce(testing::Return(std::make_pair(std::nullopt, nullptr)));

  provider_->RefreshContext();
}

TEST_F(ActiveTaskContextProviderImplTest,
       Rearchitecture_TabNavigationClearsUnderlineAndRemovesSessionTabContext) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksRearchitecture}, {});

  tabs::TabInterface* tab1 = CreateMockTab();
  SessionID id1 = sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  const GURL url1("https://example.com/1");
  const GURL url2("https://other.com/2");
  content::WebContentsTester::For(tab1->GetContents())->NavigateAndCommit(url1);

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);
  UrlResource resource(url1, ResourceType::kWebpage);
  resource.tab_id = id1;
  task.AddUrlResource(resource);

  base::UnguessableToken token = base::UnguessableToken::Create();
  dummy_handle_.GetUploadedContextTokensForTesting().push_back(token);
  dummy_handle_.AttachTabPendingUpload(token, id1.id(), url1, "Example 1");

  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillRepeatedly(Return(std::make_pair(task_id, &dummy_handle_)));
  EXPECT_CALL(*contextual_tasks_service_, GetContextForTask(task_id, _, _, _))
      .WillRepeatedly(
          [&task](
              const base::Uuid&, const std::set<ContextualTaskContextSource>&,
              std::unique_ptr<ContextDecorationParams>,
              base::OnceCallback<void(std::unique_ptr<ContextualTaskContext>)>
                  callback) {
            std::move(callback).Run(
                std::make_unique<ContextualTaskContext>(task));
          });

  EXPECT_CALL(*tab_list_, GetTabCount()).WillRepeatedly(Return(1));
  EXPECT_CALL(*tab_list_, GetTab(0)).WillRepeatedly(Return(tab1));
  EXPECT_CALL(*tab_list_, GetActiveTab()).WillRepeatedly(Return(tab1));

  // Add a local tab underline (as `CaptureAndUploadTabContext` does) and
  // refresh backend context.
  provider_->AddLocalTabUnderline(tab1->GetHandle(), tab1->GetContents());
  std::set<tabs::TabHandle> expected_tabs = {tab1->GetHandle()};
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs))
      .Times(testing::AtLeast(1));
  provider_->RefreshContext();
  ASSERT_EQ(1u, dummy_handle_.GetTabContextState().attached.size());

  // Navigating `tab1` to `url2` must clear both its local and backend
  // underlines and remove `tab1` from the session handle's attached tabs.
  EXPECT_CALL(observer_, OnContextTabsChanged(std::set<tabs::TabHandle>()))
      .Times(testing::AtLeast(1));
  content::WebContentsTester::For(tab1->GetContents())->NavigateAndCommit(url2);
  EXPECT_TRUE(dummy_handle_.GetTabContextState().attached.empty());

  // Even after `TakeRemovedContexts()` drains `displaced_submitted_tabs_`,
  // navigating `tab1` back to `url1` must not restore the backend underline.
  dummy_handle_.TakeRemovedContexts();
  EXPECT_CALL(observer_, OnContextTabsChanged(std::set<tabs::TabHandle>()))
      .Times(testing::AtLeast(1));
  content::WebContentsTester::For(tab1->GetContents())->NavigateAndCommit(url1);
}

TEST_F(ActiveTaskContextProviderImplTest,
       Rearchitecture_TabCloseClearsUnderlineAndRemovesSessionTabContext) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksRearchitecture}, {});

  tabs::TabInterface* tab1 = CreateMockTab();
  SessionID id1 = sessions::SessionTabHelper::IdForTab(tab1->GetContents());
  const GURL url1("https://example.com/1");
  content::WebContentsTester::For(tab1->GetContents())->NavigateAndCommit(url1);

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualTask task(task_id);

  contextual_search::TabInfo restored_tab;
  restored_tab.tab_id = id1.id();
  restored_tab.url = url1;
  restored_tab.title = "Example 1";
  restored_tab.submitted = true;
  dummy_handle_.SetRestoredTabs({restored_tab});

  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillRepeatedly(Return(std::make_pair(task_id, &dummy_handle_)));
  EXPECT_CALL(*contextual_tasks_service_, GetContextForTask(task_id, _, _, _))
      .WillRepeatedly(
          [&task](
              const base::Uuid&, const std::set<ContextualTaskContextSource>&,
              std::unique_ptr<ContextDecorationParams>,
              base::OnceCallback<void(std::unique_ptr<ContextualTaskContext>)>
                  callback) {
            std::move(callback).Run(
                std::make_unique<ContextualTaskContext>(task));
          });

  EXPECT_CALL(*tab_list_, GetTabCount()).WillRepeatedly(Return(1));
  EXPECT_CALL(*tab_list_, GetTab(0)).WillRepeatedly(Return(tab1));
  EXPECT_CALL(*tab_list_, GetActiveTab()).WillRepeatedly(Return(tab1));

  provider_->AddLocalTabUnderline(tab1->GetHandle(), tab1->GetContents());
  std::set<tabs::TabHandle> expected_tabs = {tab1->GetHandle()};
  EXPECT_CALL(observer_, OnContextTabsChanged(expected_tabs))
      .Times(testing::AtLeast(1));
  provider_->RefreshContext();
  ASSERT_EQ(1u, dummy_handle_.GetTabContextState().restored.size());

  // Simulate closing `tab1`.
  EXPECT_CALL(*tab_list_, GetTabCount()).WillRepeatedly(Return(0));
  EXPECT_CALL(observer_, OnContextTabsChanged(std::set<tabs::TabHandle>()))
      .Times(testing::AtLeast(1));
  for (auto& observer : tab_list_observers_) {
    observer.OnTabRemoved(*tab_list_, tab1, TabRemovedReason::kDeleted);
  }
  EXPECT_TRUE(dummy_handle_.GetTabContextState().restored.empty());
}

namespace {

class FakePageContextEligibilityHelper
    : public tabs::PageContextEligibilityHelper {
 public:
  FakePageContextEligibilityHelper(
      tabs::TabInterface& tab,
      optimization_guide::PageContextEligibilityStatus status)
      : tabs::PageContextEligibilityHelper(tab), status_(status) {}

  optimization_guide::PageContextEligibilityStatus IsPageContextEligible()
      const override {
    return status_;
  }

  optimization_guide::PageContextEligibilityStatus
  GetLastKnownPageContextEligibility() const override {
    return status_;
  }

 private:
  optimization_guide::PageContextEligibilityStatus status_;
};

}  // namespace

TEST_F(ActiveTaskContextProviderImplTest,
       UpdateTabPickerVisibilityOnTabLifecycleEvents) {
  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillRepeatedly(Return(std::make_pair(std::nullopt, nullptr)));

  // Set up a tab-hosted AIM WebContents (completed handshake) and a non-AIM
  // tab carrying `ContextualTasksWebContentsUserData` without handshake.
  tabs::TabInterface* aim_tab = CreateMockTab();
  content::WebContentsTester::For(aim_tab->GetContents())
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));
  tabs::TabInterface* non_aim_tab = CreateMockTab();
  content::WebContentsTester::For(non_aim_tab->GetContents())
      ->NavigateAndCommit(GURL("chrome://newtab"));

  std::vector<tabs::TabInterface*> open_tabs = {aim_tab, non_aim_tab};
  ON_CALL(*tab_list_, GetAllTabs())
      .WillByDefault(testing::ReturnPointee(&open_tabs));
  ON_CALL(*tab_list_, GetTabCount()).WillByDefault([&]() {
    return static_cast<int>(open_tabs.size());
  });
  ON_CALL(*tab_list_, GetTab(_)).WillByDefault([&](int index) {
    return open_tabs[index];
  });

  auto* aim_tab_user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          aim_tab->GetContents());
  auto* non_aim_user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          non_aim_tab->GetContents());

  std::vector<bool> aim_tab_picker_states;
  aim_tab_user_data->SetSearchMessageDispatcherForTesting(
      base::BindLambdaForTesting([&](const lens::ClientToSearchMessage& msg) {
        if (msg.has_inject_chrome_input() &&
            msg.inject_chrome_input().input_type() ==
                lens::ClientToSearchMessage::InjectChromeInput::TAB_PICKER) {
          aim_tab_picker_states.push_back(
              msg.inject_chrome_input().is_active());
        }
      }));
  std::vector<bool> non_aim_tab_picker_states;
  non_aim_user_data->SetSearchMessageDispatcherForTesting(
      base::BindLambdaForTesting([&](const lens::ClientToSearchMessage& msg) {
        if (msg.has_inject_chrome_input() &&
            msg.inject_chrome_input().input_type() ==
                lens::ClientToSearchMessage::InjectChromeInput::TAB_PICKER) {
          non_aim_tab_picker_states.push_back(
              msg.inject_chrome_input().is_active());
        }
      }));

#if !BUILDFLAG(IS_ANDROID)
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  webui::SetBrowserWindowInterface(panel_contents.get(), browser_window_.get());
  auto* panel_user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          panel_contents.get());
  std::vector<bool> panel_tab_picker_states;
  panel_user_data->SetSearchMessageDispatcherForTesting(
      base::BindLambdaForTesting([&](const lens::ClientToSearchMessage& msg) {
        if (msg.has_inject_chrome_input() &&
            msg.inject_chrome_input().input_type() ==
                lens::ClientToSearchMessage::InjectChromeInput::TAB_PICKER) {
          panel_tab_picker_states.push_back(
              msg.inject_chrome_input().is_active());
        }
      }));
  // Return `panel_contents` in both `GetPanelWebContentsList()` and
  // `GetActiveWebContents()` to verify deduplication.
  ON_CALL(*contextual_tasks_panel_controller_, GetPanelWebContentsList())
      .WillByDefault(
          Return(std::vector<content::WebContents*>{panel_contents.get()}));
  ON_CALL(*contextual_tasks_panel_controller_, GetActiveWebContents())
      .WillByDefault(Return(panel_contents.get()));
  panel_user_data->OnHandshakeComplete();
#endif

  aim_tab_user_data->OnHandshakeComplete();
  EXPECT_TRUE(aim_tab_picker_states.empty());

  // `OnTabAdded` with an eligible tab injects `TAB_PICKER` (`true`).
  tabs::TabInterface* eligible_tab = CreateMockTab();
  FakePageContextEligibilityHelper eligibility_helper(
      *eligible_tab,
      optimization_guide::PageContextEligibilityStatus::kEligible);
  content::WebContentsTester::For(eligible_tab->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/1"));
  open_tabs.push_back(eligible_tab);
  for (auto& observer : tab_list_observers_) {
    observer.OnTabAdded(*tab_list_, eligible_tab, 2);
  }
  EXPECT_THAT(aim_tab_picker_states, testing::ElementsAre(true));
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(panel_tab_picker_states, testing::ElementsAre(true));
#endif

  // Navigating `eligible_tab` to `chrome://newtab` hides `TAB_PICKER`
  // (`false`).
  content::WebContentsTester::For(eligible_tab->GetContents())
      ->NavigateAndCommit(GURL("chrome://newtab"));
  EXPECT_THAT(aim_tab_picker_states, testing::ElementsAre(true, false));
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(panel_tab_picker_states, testing::ElementsAre(true, false));
#endif

  // `OnWebContentsReplaced` with an eligible WebContents re-injects
  // `TAB_PICKER` (`true`).
  content::WebContents* old_contents = eligible_tab->GetContents();
  std::unique_ptr<content::WebContents> replacement_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  content::WebContents* replacement_ptr = replacement_contents.get();
  sessions::SessionTabHelper::CreateForWebContents(replacement_ptr,
                                                   base::NullCallback());
  content::WebContentsTester::For(replacement_ptr)
      ->NavigateAndCommit(GURL("https://example.com/replaced"));
  web_contents_.push_back(std::move(replacement_contents));
  ON_CALL(*static_cast<tabs::MockTabInterface*>(eligible_tab), GetContents())
      .WillByDefault(Return(replacement_ptr));
  for (auto& observer : tab_list_observers_) {
    observer.OnWebContentsReplaced(*tab_list_, eligible_tab, old_contents,
                                   replacement_ptr);
  }
  EXPECT_THAT(aim_tab_picker_states, testing::ElementsAre(true, false, true));
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(panel_tab_picker_states, testing::ElementsAre(true, false, true));
#endif

  // `OnTabRemoved` hides `TAB_PICKER` (`false`).
  open_tabs.pop_back();
  for (auto& observer : tab_list_observers_) {
    observer.OnTabRemoved(*tab_list_, eligible_tab, TabRemovedReason::kDeleted);
  }
  EXPECT_THAT(aim_tab_picker_states,
              testing::ElementsAre(true, false, true, false));
  EXPECT_TRUE(non_aim_tab_picker_states.empty());
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(panel_tab_picker_states,
              testing::ElementsAre(true, false, true, false));
  webui::SetBrowserWindowInterface(panel_contents.get(), nullptr);
#endif
}

namespace {

bool g_provider_test_is_eligible = false;
bool g_provider_test_conditional_on_meta_tags = false;

bool ProviderTestIsPageContextEligible(
    const std::string& /*host*/,
    const std::string& /*path*/,
    const std::vector<optimization_guide::FrameMetadata>& /*metadata*/) {
  return g_provider_test_is_eligible;
}

bool ProviderTestIsPageContextEligibleWithAccount(
    const std::string& /*host*/,
    const std::string& /*path*/,
    const std::string& /*account*/,
    const std::vector<optimization_guide::FrameMetadata>& /*metadata*/) {
  return g_provider_test_is_eligible;
}

bool ProviderTestShouldReextractPageContext(
    const std::string& /*host*/,
    const std::string& /*path*/,
    const std::vector<std::string>& /*updated_meta_tags*/) {
  return false;
}

optimization_guide::PageEligibilityResult ProviderTestCheckPageEligibility(
    const std::vector<optimization_guide::FrameUrl>& /*frames*/) {
  if (g_provider_test_conditional_on_meta_tags) {
    static constexpr std::string_view kMetaTagNames[] = {"sensitivity"};
    return optimization_guide::PageEligibilityResult{
        .status = optimization_guide::PageEligibility::kConditionalOnMetaTags,
        .meta_tag_names_affecting_eligibility = {
            .data = kMetaTagNames, .size = std::size(kMetaTagNames)}};
  }
  return optimization_guide::PageEligibilityResult{
      .status = g_provider_test_is_eligible
                    ? optimization_guide::PageEligibility::kEligible
                    : optimization_guide::PageEligibility::kIneligible,
      .meta_tag_names_affecting_eligibility = {.data = nullptr, .size = 0}};
}

constexpr optimization_guide::PageContextEligibilityAPI kProviderTestApi = {
    .IsPageContextEligible = &ProviderTestIsPageContextEligible,
    .IsPageContextEligibleWithAccount =
        &ProviderTestIsPageContextEligibleWithAccount,
    .ShouldReextractPageContext = &ProviderTestShouldReextractPageContext,
    .GetMetaTagNamesAffectingEligibility = nullptr,
    .CheckPageEligibility = &ProviderTestCheckPageEligibility,
};

}  // namespace

TEST_F(ActiveTaskContextProviderImplTest,
       UpdateTabPickerVisibilityAndExtensionFramesOnEligibilityChanges) {
  g_provider_test_is_eligible = false;
  g_provider_test_conditional_on_meta_tags = false;
  optimization_guide::PageContextEligibility test_eligibility(
      &kProviderTestApi);
  optimization_guide::PageContextEligibility::SetForTesting(&test_eligibility);

  EXPECT_CALL(*contextual_tasks_panel_controller_,
              GetSessionHandleForActiveTabOrPanel())
      .WillRepeatedly(Return(std::make_pair(std::nullopt, nullptr)));

  tabs::TabInterface* aim_tab = CreateMockTab();
  content::WebContentsTester::For(aim_tab->GetContents())
      ->NavigateAndCommit(GURL("https://www.google.com/search?udm=50"));

  tabs::TabInterface* target_tab = CreateMockTab();
  ON_CALL(*static_cast<tabs::MockTabInterface*>(target_tab), GetProfile())
      .WillByDefault(Return(profile_.get()));
  content::WebContentsTester::For(target_tab->GetContents())
      ->NavigateAndCommit(GURL("https://restricted.example.com/1"));

  // Construct `PageContextEligibilityHelper` before `GetAsync()` runs so the
  // tab initially has `kUnknown` status when added to `tab_list_`.
  auto eligibility_helper =
      std::make_unique<tabs::PageContextEligibilityHelper>(*target_tab);
  std::vector<tabs::TabInterface*> open_tabs = {aim_tab, target_tab};
  std::vector<bool> aim_tab_picker_states;
  int extension_frame_updates = 0;
  const int handler_tag = 0;
  ContextualTasksWebContentsUserData* aim_tab_user_data = nullptr;
  base::ScopedClosureRunner cleanup(base::BindLambdaForTesting([&]() {
    if (aim_tab_user_data) {
      aim_tab_user_data->UnregisterExtensionFrame(&handler_tag);
      aim_tab_user_data->SetSearchMessageDispatcherForTesting(
          base::NullCallback());
    }
    testing::Mock::VerifyAndClearExpectations(tab_list_.get());
    eligibility_helper.reset();
    g_provider_test_conditional_on_meta_tags = false;
    optimization_guide::PageContextEligibility::SetForTesting(nullptr);
  }));

  ASSERT_EQ(eligibility_helper->IsPageContextEligible(),
            optimization_guide::PageContextEligibilityStatus::kUnknown);

  ON_CALL(*tab_list_, GetAllTabs())
      .WillByDefault(testing::ReturnPointee(&open_tabs));
  ON_CALL(*tab_list_, GetTabCount()).WillByDefault([&]() {
    return static_cast<int>(open_tabs.size());
  });
  ON_CALL(*tab_list_, GetTab(_)).WillByDefault([&](int index) {
    return open_tabs[index];
  });
  for (auto& observer : tab_list_observers_) {
    observer.OnTabAdded(*tab_list_, aim_tab, 0);
    observer.OnTabAdded(*tab_list_, target_tab, 1);
  }

  aim_tab_user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          aim_tab->GetContents());
  aim_tab_user_data->SetSearchMessageDispatcherForTesting(
      base::BindLambdaForTesting([&](const lens::ClientToSearchMessage& msg) {
        if (msg.has_inject_chrome_input() &&
            msg.inject_chrome_input().input_type() ==
                lens::ClientToSearchMessage::InjectChromeInput::TAB_PICKER) {
          aim_tab_picker_states.push_back(
              msg.inject_chrome_input().is_active());
        }
      }));

  aim_tab_user_data->RegisterExtensionFrame(&handler_tag);
  aim_tab_user_data->UpdateExtensionFrameBound(
      &handler_tag, /*is_page_bound=*/true, base::DoNothing(),
      base::BindLambdaForTesting([&]() { ++extension_frame_updates; }));

  // `target_tab` has never resolved, so `OnHandshakeComplete()` doesn't inject
  // `TAB_PICKER`.
  aim_tab_user_data->OnHandshakeComplete();
  EXPECT_TRUE(aim_tab_picker_states.empty());

  // Resolving to `kNotEligible` keeps the tab out of the picker, so neither
  // `TAB_PICKER` nor bound extension frames are updated.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return eligibility_helper->IsPageContextEligible() ==
           optimization_guide::PageContextEligibilityStatus::kNotEligible;
  }));
  EXPECT_TRUE(aim_tab_picker_states.empty());
  EXPECT_EQ(extension_frame_updates, 0);

  // Navigating to an eligible page shows `TAB_PICKER` (`true`) and notifies
  // bound extension frames once the new page resolves to `kEligible`.
  g_provider_test_is_eligible = true;
  const GURL eligible_url("https://example.com/eligible");
  content::WebContentsTester::For(target_tab->GetContents())
      ->NavigateAndCommit(eligible_url);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return eligibility_helper->IsPageContextEligible() ==
               optimization_guide::PageContextEligibilityStatus::kEligible &&
           extension_frame_updates == 1;
  }));
  EXPECT_THAT(aim_tab_picker_states, testing::ElementsAre(true));

  // Reloading keeps the last known `kEligible` result through transient
  // `kUnknown` states, so `TAB_PICKER` doesn't flash on either a synchronous
  // URL-only reload or a conditional `<meta>`-tag page awaiting metadata.
  content::WebContentsTester::For(target_tab->GetContents())
      ->NavigateAndCommit(eligible_url);
  EXPECT_EQ(eligibility_helper->IsPageContextEligible(),
            optimization_guide::PageContextEligibilityStatus::kEligible);
  EXPECT_THAT(aim_tab_picker_states, testing::ElementsAre(true));
  EXPECT_EQ(extension_frame_updates, 1);

  g_provider_test_conditional_on_meta_tags = true;
  content::WebContentsTester::For(target_tab->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/conditional"));
  EXPECT_EQ(eligibility_helper->IsPageContextEligible(),
            optimization_guide::PageContextEligibilityStatus::kUnknown);
  EXPECT_EQ(eligibility_helper->GetLastKnownPageContextEligibility(),
            optimization_guide::PageContextEligibilityStatus::kEligible);
  EXPECT_THAT(aim_tab_picker_states, testing::ElementsAre(true));
  EXPECT_EQ(extension_frame_updates, 1);

  // Navigating to an ineligible page hides `TAB_PICKER` (`false`) and notifies
  // bound extension frames once the new page resolves to `kNotEligible`.
  g_provider_test_conditional_on_meta_tags = false;
  g_provider_test_is_eligible = false;
  content::WebContentsTester::For(target_tab->GetContents())
      ->NavigateAndCommit(GURL("https://restricted.example.com/2"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return eligibility_helper->IsPageContextEligible() ==
               optimization_guide::PageContextEligibilityStatus::kNotEligible &&
           extension_frame_updates == 2;
  }));
  EXPECT_THAT(aim_tab_picker_states, testing::ElementsAre(true, false));
}

// Verifies that side-panel-owned local tab underlines are only emitted while
// the Contextual Tasks side panel is open (so replacing it with another side
// panel such as Gemini hides them immediately) and are restored when the
// Contextual Tasks side panel re-opens, without affecting tab-owned local
// underlines (e.g. NTP realbox / omnibox popup).
TEST_F(ActiveTaskContextProviderImplTest,
       SidePanelLocalTabUnderlinesHideWhenPanelReplacedAndRestoreOnReopen) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  std::set<tabs::TabHandle> last_underlines;
  ON_CALL(observer_, OnContextTabsChanged(_))
      .WillByDefault([&](const std::set<tabs::TabHandle>& tabs) {
        last_underlines = tabs;
      });

  tabs::TabInterface* tab1 = CreateMockTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  tabs::TabInterface* tab3 = CreateMockTab();
  content::WebContentsTester::For(tab1->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/1"));
  content::WebContentsTester::For(tab2->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/2"));
  content::WebContentsTester::For(tab3->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/3"));

  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);

  ON_CALL(*tab_list_, GetTabCount()).WillByDefault(Return(3));
  ON_CALL(*tab_list_, GetTab(0)).WillByDefault(Return(tab1));
  ON_CALL(*tab_list_, GetTab(1)).WillByDefault(Return(tab2));
  ON_CALL(*tab_list_, GetTab(2)).WillByDefault(Return(tab3));
  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(tab1));

  ON_CALL(*contextual_tasks_panel_controller_,
          GetSessionHandleForActiveTabOrPanel())
      .WillByDefault(Return(std::make_pair(std::nullopt, nullptr)));
  ON_CALL(*contextual_tasks_panel_controller_, GetActiveWebContents())
      .WillByDefault(Return(panel_contents.get()));
  ON_CALL(*contextual_tasks_panel_controller_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  for (auto& observer : tab_list_observers_) {
    observer.OnActiveTabChanged(*tab_list_, tab1);
  }

  // Passing a null `source_web_contents` is a no-op.
  provider_->AddLocalTabUnderline(tab1->GetHandle(),
                                  /*source_web_contents=*/nullptr);
  EXPECT_TRUE(last_underlines.empty());

  // Attach `tab1` and `tab2` from the open Contextual Tasks side panel.
  provider_->AddLocalTabUnderline(tab1->GetHandle(), panel_contents.get());
  provider_->AddLocalTabUnderline(tab2->GetHandle(), panel_contents.get());
  EXPECT_EQ(last_underlines,
            (std::set<tabs::TabHandle>{tab1->GetHandle(), tab2->GetHandle()}));

  // Removing a tab-owned underline (e.g. from NTP realbox or omnibox) must NOT
  // drop the side panel's underline for `tab1`.
  provider_->RemoveLocalTabUnderline(tab1->GetHandle(), tab3->GetContents());
  EXPECT_EQ(last_underlines,
            (std::set<tabs::TabHandle>{tab1->GetHandle(), tab2->GetHandle()}));

  // Switching to an unattached tab (`tab3`) and navigating `tab3` to a non-AIM
  // page must NOT erase the cached side-panel local underlines for `{tab1,
  // tab2}`.
  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(tab3));
  for (auto& observer : tab_list_observers_) {
    observer.OnActiveTabChanged(*tab_list_, tab3);
  }
  content::WebContentsTester::For(tab3->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/3-other"));
  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(tab1));
  for (auto& observer : tab_list_observers_) {
    observer.OnActiveTabChanged(*tab_list_, tab1);
  }
  EXPECT_EQ(last_underlines,
            (std::set<tabs::TabHandle>{tab1->GetHandle(), tab2->GetHandle()}));

  // Simulate replacing the Contextual Tasks side panel with Gemini (the cached
  // `panel_contents` remains alive, while `IsPanelOpenForContextualTask()`
  // becomes `false`). Side-panel underlines must stop being emitted.
  ON_CALL(*contextual_tasks_panel_controller_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
  provider_->RefreshContext();
  EXPECT_TRUE(last_underlines.empty());

  // Tab-owned local underlines (e.g. NTP realbox / omnibox popup on `tab3`)
  // still work while the side panel is closed.
  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(tab3));
  provider_->AddLocalTabUnderline(tab3->GetHandle(), tab3->GetContents());
  EXPECT_EQ(last_underlines, (std::set<tabs::TabHandle>{tab3->GetHandle()}));
  provider_->RemoveLocalTabUnderline(tab3->GetHandle(), tab3->GetContents());
  EXPECT_TRUE(last_underlines.empty());

  // Re-opening the Contextual Tasks side panel on `tab1` restores its cached
  // side-panel local underlines `{tab1, tab2}`.
  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(tab1));
  ON_CALL(*contextual_tasks_panel_controller_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  provider_->RefreshContext();
  EXPECT_EQ(last_underlines,
            (std::set<tabs::TabHandle>{tab1->GetHandle(), tab2->GetHandle()}));

  ON_CALL(*contextual_tasks_panel_controller_, GetActiveWebContents())
      .WillByDefault(Return(nullptr));
  panel_contents.reset();
}

// Verifies per-panel WebContents isolation and cleanup on explicit removal,
// tab navigation/closure, and panel WebContents destruction.
TEST_F(ActiveTaskContextProviderImplTest,
       SidePanelLocalTabUnderlinesIsolatedPerPanelAndCleanedUp) {
  std::set<tabs::TabHandle> last_underlines;
  ON_CALL(observer_, OnContextTabsChanged(_))
      .WillByDefault([&](const std::set<tabs::TabHandle>& tabs) {
        last_underlines = tabs;
      });

  tabs::TabInterface* tab1 = CreateMockTab();
  tabs::TabInterface* tab2 = CreateMockTab();
  tabs::TabInterface* tab3 = CreateMockTab();
  content::WebContentsTester::For(tab1->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/1"));
  content::WebContentsTester::For(tab2->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/2"));
  content::WebContentsTester::For(tab3->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/3"));

  std::unique_ptr<content::WebContents> panel1 =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  std::unique_ptr<content::WebContents> panel2 =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);

  ON_CALL(*tab_list_, GetTabCount()).WillByDefault(Return(3));
  ON_CALL(*tab_list_, GetTab(0)).WillByDefault(Return(tab1));
  ON_CALL(*tab_list_, GetTab(1)).WillByDefault(Return(tab2));
  ON_CALL(*tab_list_, GetTab(2)).WillByDefault(Return(tab3));
  ON_CALL(*tab_list_, GetActiveTab()).WillByDefault(Return(tab1));
  ON_CALL(*contextual_tasks_panel_controller_,
          GetSessionHandleForActiveTabOrPanel())
      .WillByDefault(Return(std::make_pair(std::nullopt, nullptr)));
  ON_CALL(*contextual_tasks_panel_controller_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  ON_CALL(*contextual_tasks_panel_controller_, GetPanelWebContentsList())
      .WillByDefault(Return(
          std::vector<content::WebContents*>{panel1.get(), panel2.get()}));
  ON_CALL(*contextual_tasks_panel_controller_, GetActiveWebContents())
      .WillByDefault(Return(panel1.get()));

  provider_->AddLocalTabUnderline(tab1->GetHandle(), panel1.get());
  provider_->AddLocalTabUnderline(tab2->GetHandle(), panel1.get());
  provider_->AddLocalTabUnderline(tab3->GetHandle(), panel2.get());
  EXPECT_EQ(last_underlines,
            (std::set<tabs::TabHandle>{tab1->GetHandle(), tab2->GetHandle()}));

  // Switching the active panel WebContents to `panel2` emits only `panel2`'s
  // underlines.
  ON_CALL(*contextual_tasks_panel_controller_, GetActiveWebContents())
      .WillByDefault(Return(panel2.get()));
  provider_->RefreshContext();
  EXPECT_EQ(last_underlines, (std::set<tabs::TabHandle>{tab3->GetHandle()}));

  // Navigating `tab2` away removes `tab2` from `panel1`'s underlines.
  ON_CALL(*contextual_tasks_panel_controller_, GetActiveWebContents())
      .WillByDefault(Return(panel1.get()));
  content::WebContentsTester::For(tab2->GetContents())
      ->NavigateAndCommit(GURL("https://example.com/2-navigated"));
  EXPECT_EQ(last_underlines, (std::set<tabs::TabHandle>{tab1->GetHandle()}));

  // Explicit removal from `panel2` does not remove `tab1` from `panel1`.
  provider_->RemoveLocalTabUnderline(tab1->GetHandle(), panel2.get());
  EXPECT_EQ(last_underlines, (std::set<tabs::TabHandle>{tab1->GetHandle()}));

  // Destroying `panel1` cleans up its underlines and notifies observers.
  ON_CALL(*contextual_tasks_panel_controller_, GetPanelWebContentsList())
      .WillByDefault(Return(std::vector<content::WebContents*>{}));
  ON_CALL(*contextual_tasks_panel_controller_, GetActiveWebContents())
      .WillByDefault(Return(nullptr));
  panel1.reset();
  EXPECT_TRUE(last_underlines.empty());

  panel2.reset();
}

}  // namespace contextual_tasks

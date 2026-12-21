// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/contextual_search/desktop_query_contextualizer_delegate.h"

#include <memory>
#include <optional>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/lens/contextual_input.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/web_contents_tester.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_side_panel_coordinator.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_panel_host.h"
#include "chrome/browser/ui/actions/chrome_actions.h"  // nogncheck
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "ui/actions/action_id.h"  // nogncheck
#include "ui/actions/actions.h"    // nogncheck
#endif                             // !BUILDFLAG(IS_ANDROID)

namespace contextual_tasks {
namespace {

using ::testing::_;
using ::testing::Const;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;

class MockContextualTasksContextService
    : public ContextualTasksContextService {
 public:
  explicit MockContextualTasksContextService(Profile* profile)
      : ContextualTasksContextService(profile) {}
  MOCK_METHOD(void,
              GetRelevantTabsForConversationThread,
              (const TabSelectionOptions&,
               const ConversationThread&,
               const std::vector<GURL>&,
               base::OnceCallback<
                   void(std::vector<base::WeakPtr<content::WebContents>>)>),
              (override));
};

#if !BUILDFLAG(IS_ANDROID)
class MockActiveTaskContextProvider : public ActiveTaskContextProvider {
 public:
  MOCK_METHOD(void, AddObserver, (Observer* observer), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer* observer), (override));
  MOCK_METHOD(void, RefreshContext, (), (override));
  MOCK_METHOD(void,
              SetContextualTasksPanelController,
              (ContextualTasksPanelController*),
              (override));
  MOCK_METHOD(void,
              AddLocalTabUnderline,
              (tabs::TabHandle, content::WebContents*),
              (override));
  MOCK_METHOD(void,
              RemoveLocalTabUnderline,
              (tabs::TabHandle, content::WebContents*),
              (override));
  MOCK_METHOD(void, ClearAllLocalTabUnderlines, (), (override));
};
#endif  // !BUILDFLAG(IS_ANDROID)

class StubTabContextualizationController
    : public lens::TabContextualizationController {
 public:
  StubTabContextualizationController(tabs::TabInterface* tab, GURL page_url)
      : lens::TabContextualizationController(tab),
        page_url_(std::move(page_url)) {}

  void GetPageContext(GetPageContextCallback callback) override {
    ++calls_;
    auto data = std::make_unique<lens::ContextualInputData>();
    data->page_url = page_url_;
    std::move(callback).Run(std::move(data));
  }

  int calls() const { return calls_; }

 private:
  GURL page_url_;
  int calls_ = 0;
};

void AttachSessionTabHelper(content::WebContents* contents) {
  sessions::SessionTabHelper::CreateForWebContents(
      contents,
      base::BindRepeating(
          [](content::WebContents*) -> sessions::SessionTabHelperDelegate* {
            return nullptr;
          }));
}

// Bundles a test WebContents, MockTabInterface, SessionTabHelper, and optional
// StubTabContextualizationController in safe destruction order.
struct ScopedTestTab {
  ScopedTestTab(Profile* owner_profile,
                const GURL& url,
                bool attach_controller = true,
                std::optional<Profile*> reported_profile = std::nullopt)
      : contents(
            content::WebContentsTester::CreateTestWebContents(owner_profile,
                                                              nullptr)) {
    AttachSessionTabHelper(contents.get());
    content::WebContentsTester::For(contents.get())->NavigateAndCommit(url);
    Profile* tab_profile = reported_profile.value_or(owner_profile);
    ON_CALL(tab, GetProfile()).WillByDefault(Return(tab_profile));
    ON_CALL(tab, GetContents()).WillByDefault(Return(contents.get()));
    if (attach_controller) {
      ctrl.emplace(&tab, url);
    }
  }

  void RegisterContentsLookup() {
    tabs::TabLookupFromWebContents::CreateForWebContents(contents.get(), &tab);
  }

  int32_t id() const { return tab.GetHandle().raw_value(); }

  tabs::MockTabInterface tab;
  std::unique_ptr<content::WebContents> contents;
  std::optional<StubTabContextualizationController> ctrl;
};

class DesktopQueryContextualizerDelegateTest
    : public ChromeRenderViewHostTestHarness {
 public:
  TestingProfile::TestingFactories GetTestingFactories() const override {
    // `ContextualTasksSidePanelCoordinator` queries the identity manager's
    // cookie jar on construction, which triggers a Gaia /ListAccounts fetch.
    // Route it through a `TestURLLoaderFactory` so it never hits the network
    // (and, on ChromeOS, never requires an initialized `ash::NetworkHandler`).
    return {TestingProfile::TestingFactory{
        ChromeSigninClientFactory::GetInstance(),
        base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                            &test_url_loader_factory_)}};
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

#if !BUILDFLAG(IS_ANDROID)
    InitializeActionIdStringMapping();
#endif

    ContextualSearchServiceFactory::GetInstance()->SetTestingFactory(
        profile(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return nullptr;
            }));
    ContextualTasksServiceFactory::GetInstance()->SetTestingFactory(
        profile(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return nullptr;
            }));
    ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
        profile(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return nullptr;
            }));

    browser_window_ = std::make_unique<NiceMock<MockBrowserWindowInterface>>();
    browser_window_weak_ptr_factory_ =
        std::make_unique<base::WeakPtrFactory<BrowserWindowInterface>>(
            browser_window_.get());
    ON_CALL(*browser_window_, GetWeakPtr())
        .WillByDefault(
            Return(browser_window_weak_ptr_factory_->GetWeakPtr()));
    ON_CALL(*browser_window_, GetProfile()).WillByDefault(Return(profile()));
    ON_CALL(Const(*browser_window_), GetProfile())
        .WillByDefault(Return(profile()));

    ON_CALL(*browser_window_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(unowned_user_data_host_));
    ON_CALL(Const(*browser_window_), GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(unowned_user_data_host_));

    tab_list_ = std::make_unique<NiceMock<MockTabListInterface>>();
    tab_list_registration_ =
        std::make_unique<ui::ScopedUnownedUserData<TabListInterface>>(
            unowned_user_data_host_, *tab_list_);
    ON_CALL(*tab_list_, GetActiveTab())
        .WillByDefault(Return(&mock_active_tab_));

    mock_service_ =
        std::make_unique<NiceMock<MockContextualTasksContextService>>(
            profile());

#if !BUILDFLAG(IS_ANDROID)
    std::unique_ptr<ContextualTasksPanelHost> mock_panel_host =
        std::make_unique<NiceMock<MockContextualTasksPanelHost>>();
    mock_panel_host_ =
        static_cast<MockContextualTasksPanelHost*>(mock_panel_host.get());
    ON_CALL(*mock_panel_host_, IsPanelInitialized())
        .WillByDefault(Return(true));

    coordinator_ = std::make_unique<ContextualTasksSidePanelCoordinator>(
        browser_window_.get(), std::move(mock_panel_host),
        &mock_active_task_context_provider_, nullptr);

    ON_CALL(*browser_window_, GetFeatures())
        .WillByDefault(ReturnRef(browser_window_features_));
    ON_CALL(Const(*browser_window_), GetFeatures())
        .WillByDefault(ReturnRef(browser_window_features_));
    ON_CALL(*browser_window_, GetActiveTabInterface())
        .WillByDefault(Return(&mock_active_tab_));
#endif  // !BUILDFLAG(IS_ANDROID)

    web_contents_active_ = CreateTestWebContents();
    web_contents_other_ = CreateTestWebContents();

    tabs::TabLookupFromWebContents::CreateForWebContents(
        web_contents_active_.get(), &mock_active_tab_);
    tabs::TabLookupFromWebContents::CreateForWebContents(
        web_contents_other_.get(), &mock_other_tab_);

    ON_CALL(mock_active_tab_, GetContents())
        .WillByDefault(Return(web_contents_active_.get()));
    ON_CALL(mock_active_tab_, GetProfile()).WillByDefault(Return(profile()));

    ON_CALL(mock_other_tab_, GetContents())
        .WillByDefault(Return(web_contents_other_.get()));
    ON_CALL(mock_other_tab_, GetProfile()).WillByDefault(Return(profile()));

    delegate_ = MakeDelegate(mock_service_.get(), profile());
  }

  void TearDown() override {
    delegate_.reset();
#if !BUILDFLAG(IS_ANDROID)
    mock_panel_host_ = nullptr;
    coordinator_.reset();
#endif  // !BUILDFLAG(IS_ANDROID)
    tab_list_registration_.reset();
    tab_list_.reset();
    web_contents_active_.reset();
    web_contents_other_.reset();
    mock_service_.reset();
    browser_window_weak_ptr_factory_.reset();
    browser_window_.reset();
#if !BUILDFLAG(IS_ANDROID)
    actions::ActionIdMap::ResetMapsForTesting();
#endif
    ChromeRenderViewHostTestHarness::TearDown();
  }

  std::unique_ptr<DesktopQueryContextualizerDelegate> MakeDelegate(
      ContextualTasksContextService* service,
      Profile* delegate_profile,
      std::optional<BrowserWindowInterface*> window_override = std::nullopt) {
    auto get_window =
        window_override.has_value()
            ? base::BindRepeating(
                  [](BrowserWindowInterface* win) { return win; },
                  *window_override)
            : base::BindRepeating(
                  &DesktopQueryContextualizerDelegateTest::browser_window,
                  base::Unretained(this));
    return std::make_unique<DesktopQueryContextualizerDelegate>(
        delegate_profile,
        base::BindRepeating(
            []() -> contextual_search::ContextualSearchSessionHandle* {
              return nullptr;
            }),
        base::BindRepeating([]() -> std::optional<lens::ImageEncodingOptions> {
          return std::nullopt;
        }),
        service, std::move(get_window));
  }

  BrowserWindowInterface* browser_window() { return browser_window_.get(); }

 protected:
  ui::UnownedUserDataHost unowned_user_data_host_;
  std::unique_ptr<NiceMock<MockBrowserWindowInterface>> browser_window_;
  std::unique_ptr<base::WeakPtrFactory<BrowserWindowInterface>>
      browser_window_weak_ptr_factory_;
  std::unique_ptr<NiceMock<MockTabListInterface>> tab_list_;
  std::unique_ptr<ui::ScopedUnownedUserData<TabListInterface>>
      tab_list_registration_;
  std::unique_ptr<MockContextualTasksContextService> mock_service_;
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowFeatures browser_window_features_;
  NiceMock<MockActiveTaskContextProvider> mock_active_task_context_provider_;
  raw_ptr<MockContextualTasksPanelHost> mock_panel_host_ = nullptr;
  std::unique_ptr<ContextualTasksSidePanelCoordinator> coordinator_;
#endif  // !BUILDFLAG(IS_ANDROID)

  tabs::MockTabInterface mock_active_tab_;
  tabs::MockTabInterface mock_other_tab_;
  std::unique_ptr<content::WebContents> web_contents_active_;
  std::unique_ptr<content::WebContents> web_contents_other_;

  std::unique_ptr<DesktopQueryContextualizerDelegate> delegate_;
  mutable network::TestURLLoaderFactory test_url_loader_factory_;
};

TEST_F(DesktopQueryContextualizerDelegateTest,
       GetRelevantTabs_PanelClosed_ReturnsOnlyServiceTabs) {
#if !BUILDFLAG(IS_ANDROID)
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(false));
#endif  // !BUILDFLAG(IS_ANDROID)

  EXPECT_CALL(*mock_service_, GetRelevantTabsForConversationThread(_, _, _, _))
      .WillOnce(
          [this](const TabSelectionOptions&, const ConversationThread&,
                 const std::vector<GURL>&,
                 base::OnceCallback<void(
                     std::vector<base::WeakPtr<content::WebContents>>)> cb) {
            std::move(cb).Run({web_contents_other_->GetWeakPtr()});
          });

  std::vector<QueryContextualizer::TabId> returned_tabs;
  delegate_->GetRelevantTabsForQuery(
      "test query", {},
      base::BindLambdaForTesting(
          [&](std::vector<QueryContextualizer::TabId> tab_ids) {
            returned_tabs = std::move(tab_ids);
          }));

  EXPECT_THAT(returned_tabs,
              ElementsAre(mock_other_tab_.GetHandle().raw_value()));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(DesktopQueryContextualizerDelegateTest,
       GetRelevantTabs_PanelOpen_ActiveTabMissing_AppendsActiveTab) {
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  EXPECT_CALL(*mock_service_, GetRelevantTabsForConversationThread(_, _, _, _))
      .WillOnce(
          [this](const TabSelectionOptions&, const ConversationThread&,
                 const std::vector<GURL>&,
                 base::OnceCallback<void(
                     std::vector<base::WeakPtr<content::WebContents>>)> cb) {
            std::move(cb).Run({web_contents_other_->GetWeakPtr()});
          });

  std::vector<QueryContextualizer::TabId> returned_tabs;
  delegate_->GetRelevantTabsForQuery(
      "test query", {},
      base::BindLambdaForTesting(
          [&](std::vector<QueryContextualizer::TabId> tab_ids) {
            returned_tabs = std::move(tab_ids);
          }));

  EXPECT_THAT(returned_tabs,
              ElementsAre(mock_other_tab_.GetHandle().raw_value(),
                          mock_active_tab_.GetHandle().raw_value()));
}

TEST_F(DesktopQueryContextualizerDelegateTest,
       GetRelevantTabs_PanelOpen_ActiveTabPresent_DoesNotDuplicateActiveTab) {
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));

  EXPECT_CALL(*mock_service_, GetRelevantTabsForConversationThread(_, _, _, _))
      .WillOnce(
          [this](const TabSelectionOptions&, const ConversationThread&,
                 const std::vector<GURL>&,
                 base::OnceCallback<void(
                     std::vector<base::WeakPtr<content::WebContents>>)> cb) {
            std::move(cb).Run({web_contents_active_->GetWeakPtr()});
          });

  std::vector<QueryContextualizer::TabId> returned_tabs;
  delegate_->GetRelevantTabsForQuery(
      "test query", {},
      base::BindLambdaForTesting(
          [&](std::vector<QueryContextualizer::TabId> tab_ids) {
            returned_tabs = std::move(tab_ids);
          }));

  EXPECT_THAT(returned_tabs,
              ElementsAre(mock_active_tab_.GetHandle().raw_value()));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(DesktopQueryContextualizerDelegateTest,
       GetRelevantTabs_FiltersForeignTabsAndHandlesNullServiceOrWindow) {
  Profile* incognito_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  TestingProfile other_profile;

  ScopedTestTab incognito_tab(incognito_profile,
                              GURL("https://incognito.example.com"));
  incognito_tab.RegisterContentsLookup();
  ScopedTestTab other_tab(&other_profile, GURL("https://other.example.com"));
  other_tab.RegisterContentsLookup();
  ScopedTestTab null_profile_tab(profile(),
                                 GURL("https://null-profile.example.com"),
                                 /*attach_controller=*/false,
                                 /*reported_profile=*/nullptr);
  null_profile_tab.RegisterContentsLookup();

  std::unique_ptr<content::WebContents> untabbed_contents =
      CreateTestWebContents();
  std::unique_ptr<content::WebContents> destroyed_contents =
      CreateTestWebContents();
  base::WeakPtr<content::WebContents> dead_weak =
      destroyed_contents->GetWeakPtr();
  destroyed_contents.reset();

#if !BUILDFLAG(IS_ANDROID)
  // Even with the panel open, a foreign active tab must not be appended.
  ON_CALL(*mock_panel_host_, IsPanelOpenForContextualTask())
      .WillByDefault(Return(true));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&incognito_tab.tab));
#endif  // !BUILDFLAG(IS_ANDROID)

  EXPECT_CALL(*mock_service_, GetRelevantTabsForConversationThread(_, _, _, _))
      .WillOnce([&](const TabSelectionOptions&, const ConversationThread&,
                    const std::vector<GURL>&,
                    base::OnceCallback<void(
                        std::vector<base::WeakPtr<content::WebContents>>)> cb) {
        std::move(cb).Run({web_contents_other_->GetWeakPtr(),
                           incognito_tab.contents->GetWeakPtr(),
                           other_tab.contents->GetWeakPtr(),
                           null_profile_tab.contents->GetWeakPtr(),
                           untabbed_contents->GetWeakPtr(), dead_weak});
      });

  std::vector<QueryContextualizer::TabId> returned_tabs;
  delegate_->GetRelevantTabsForQuery(
      "test query", {},
      base::BindLambdaForTesting(
          [&](std::vector<QueryContextualizer::TabId> tab_ids) {
            returned_tabs = std::move(tab_ids);
          }));
  EXPECT_THAT(returned_tabs,
              ElementsAre(mock_other_tab_.GetHandle().raw_value()));

  // Null service, null window, null delegate profile, or mismatched window
  // profile must fail closed synchronously without invoking `mock_service_`.
  EXPECT_CALL(*mock_service_, GetRelevantTabsForConversationThread(_, _, _, _))
      .Times(0);

  auto expect_empty = [](DesktopQueryContextualizerDelegate& d) {
    bool called = false;
    std::vector<QueryContextualizer::TabId> tabs = {123};
    d.GetRelevantTabsForQuery(
        "q", {},
        base::BindLambdaForTesting(
            [&](std::vector<QueryContextualizer::TabId> tab_ids) {
              called = true;
              tabs = std::move(tab_ids);
            }));
    EXPECT_TRUE(called);
    EXPECT_THAT(tabs, IsEmpty());
  };

  auto null_service_delegate = MakeDelegate(/*service=*/nullptr, profile());
  expect_empty(*null_service_delegate);

  auto null_window_delegate =
      MakeDelegate(mock_service_.get(), profile(), /*window_override=*/nullptr);
  expect_empty(*null_window_delegate);

  auto null_profile_delegate =
      MakeDelegate(mock_service_.get(), /*delegate_profile=*/nullptr);
  expect_empty(*null_profile_delegate);

  // `browser_window_` belongs to `profile()`, so an OTR delegate rejects it.
  auto mismatched_window_delegate =
      MakeDelegate(mock_service_.get(), incognito_profile);
  expect_empty(*mismatched_window_delegate);

  // Destroying the delegate while an async tab-selection callback is in flight
  // resolves cleanly to `{}` via WeakPtr invalidation.
  base::OnceCallback<void(std::vector<base::WeakPtr<content::WebContents>>)>
      in_flight_cb;
  EXPECT_CALL(*mock_service_, GetRelevantTabsForConversationThread(_, _, _, _))
      .WillOnce([&](const TabSelectionOptions&, const ConversationThread&,
                    const std::vector<GURL>&,
                    base::OnceCallback<void(
                        std::vector<base::WeakPtr<content::WebContents>>)> cb) {
        in_flight_cb = std::move(cb);
      });
  auto ephemeral_delegate = MakeDelegate(mock_service_.get(), profile());
  bool late_called = false;
  std::vector<QueryContextualizer::TabId> late_tabs = {456};
  ephemeral_delegate->GetRelevantTabsForQuery(
      "q", {},
      base::BindLambdaForTesting(
          [&](std::vector<QueryContextualizer::TabId> tab_ids) {
            late_called = true;
            late_tabs = std::move(tab_ids);
          }));
  ephemeral_delegate.reset();
  ASSERT_TRUE(in_flight_cb);
  std::move(in_flight_cb).Run({web_contents_other_->GetWeakPtr()});
  EXPECT_TRUE(late_called);
  EXPECT_THAT(late_tabs, IsEmpty());
}

TEST_F(DesktopQueryContextualizerDelegateTest,
       GetPageContextAndSessionId_RejectMismatchedAndIncognitoTabs) {
  AttachSessionTabHelper(web_contents_active_.get());
  const GURL kSameUrl("https://same.example.com");
  content::WebContentsTester::For(web_contents_active_.get())
      ->NavigateAndCommit(kSameUrl);
  StubTabContextualizationController active_ctrl(&mock_active_tab_, kSameUrl);

  Profile* incognito_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ScopedTestTab incognito_tab(incognito_profile,
                              GURL("https://incognito.example.com"));

  TestingProfile other_profile;
  ScopedTestTab other_tab(&other_profile, GURL("https://other.example.com"));

  const int32_t active_id = mock_active_tab_.GetHandle().raw_value();
  EXPECT_EQ(delegate_->GetTabSessionId(active_id),
            sessions::SessionTabHelper::IdForTab(web_contents_active_.get()));
  EXPECT_TRUE(delegate_->GetTabSessionId(active_id).is_valid());

  std::unique_ptr<lens::ContextualInputData> active_data;
  delegate_->GetPageContext(
      active_id, base::BindLambdaForTesting(
                     [&](std::unique_ptr<lens::ContextualInputData> data) {
                       active_data = std::move(data);
                     }));
  ASSERT_NE(active_data, nullptr);
  EXPECT_EQ(active_data->page_url, kSameUrl);
  EXPECT_EQ(active_ctrl.calls(), 1);

  for (int32_t rejected_id :
       {incognito_tab.id(), other_tab.id(), tabs::TabHandle::NullValue}) {
    EXPECT_FALSE(delegate_->GetTabSessionId(rejected_id).is_valid());
    bool called = false;
    std::unique_ptr<lens::ContextualInputData> rejected_data =
        std::make_unique<lens::ContextualInputData>();
    delegate_->GetPageContext(
        rejected_id, base::BindLambdaForTesting(
                         [&](std::unique_ptr<lens::ContextualInputData> data) {
                           called = true;
                           rejected_data = std::move(data);
                         }));
    EXPECT_TRUE(called);
    EXPECT_EQ(rejected_data, nullptr);
  }
  EXPECT_EQ(incognito_tab.ctrl->calls(), 0);
  EXPECT_EQ(other_tab.ctrl->calls(), 0);
}

TEST_F(DesktopQueryContextualizerDelegateTest,
       SameProfileTabWithNullContentsOrMissingController_FailsSafely) {
  // Same-profile tab with no TabContextualizationController attached.
  content::WebContentsTester::For(web_contents_other_.get())
      ->NavigateAndCommit(GURL("https://no-ctrl.example.com"));
  const int32_t no_ctrl_id = mock_other_tab_.GetHandle().raw_value();
  EXPECT_TRUE(delegate_->IsTabValid(no_ctrl_id));
  EXPECT_EQ(delegate_->GetTabUrl(no_ctrl_id),
            GURL("https://no-ctrl.example.com"));
  bool called = false;
  std::unique_ptr<lens::ContextualInputData> received =
      std::make_unique<lens::ContextualInputData>();
  delegate_->GetPageContext(
      no_ctrl_id, base::BindLambdaForTesting(
                      [&](std::unique_ptr<lens::ContextualInputData> data) {
                        called = true;
                        received = std::move(data);
                      }));
  EXPECT_TRUE(called);
  EXPECT_EQ(received, nullptr);

  // Same-profile unloaded tab (`GetContents() == nullptr`): URL and SessionID
  // fail safely without dereferencing null WebContents.
  tabs::MockTabInterface unloaded_tab;
  ON_CALL(unloaded_tab, GetProfile()).WillByDefault(Return(profile()));
  ON_CALL(unloaded_tab, GetContents()).WillByDefault(Return(nullptr));
  const int32_t unloaded_id = unloaded_tab.GetHandle().raw_value();
  EXPECT_TRUE(delegate_->IsTabValid(unloaded_id));
  EXPECT_EQ(delegate_->GetTabUrl(unloaded_id), GURL());
  EXPECT_FALSE(delegate_->GetTabSessionId(unloaded_id).is_valid());
}

TEST_F(DesktopQueryContextualizerDelegateTest,
       OffTheRecordAndNullProfileDelegates_EnforceExactProfileIdentity) {
  AttachSessionTabHelper(web_contents_active_.get());
  StubTabContextualizationController regular_ctrl(
      &mock_active_tab_, GURL("https://regular.example.com"));

  Profile* primary_otr =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  const GURL kPrimaryOtrUrl("https://primary-otr.example.com");
  ScopedTestTab primary_otr_tab(primary_otr, kPrimaryOtrUrl);

  Profile* sibling_otr = profile()->GetOffTheRecordProfile(
      Profile::OTRProfileID::CreateUniqueForTesting(),
      /*create_if_needed=*/true);
  ScopedTestTab sibling_otr_tab(sibling_otr,
                                GURL("https://sibling-otr.example.com"));

  ScopedTestTab null_profile_tab(profile(), GURL("https://null.example.com"),
                                 /*attach_controller=*/true,
                                 /*reported_profile=*/nullptr);

  int32_t closed_tab_id = tabs::TabHandle::NullValue;
  {
    tabs::MockTabInterface transient_tab;
    ON_CALL(transient_tab, GetProfile()).WillByDefault(Return(primary_otr));
    closed_tab_id = transient_tab.GetHandle().raw_value();
  }

  auto otr_delegate = MakeDelegate(mock_service_.get(), primary_otr);
  const int32_t primary_otr_id = primary_otr_tab.id();
  EXPECT_TRUE(otr_delegate->IsTabValid(primary_otr_id));
  EXPECT_EQ(otr_delegate->GetTabUrl(primary_otr_id), kPrimaryOtrUrl);
  EXPECT_TRUE(otr_delegate->GetTabSessionId(primary_otr_id).is_valid());

  std::unique_ptr<lens::ContextualInputData> otr_data;
  otr_delegate->GetPageContext(
      primary_otr_id, base::BindLambdaForTesting(
                          [&](std::unique_ptr<lens::ContextualInputData> data) {
                            otr_data = std::move(data);
                          }));
  ASSERT_NE(otr_data, nullptr);
  EXPECT_EQ(otr_data->page_url, kPrimaryOtrUrl);
  EXPECT_EQ(primary_otr_tab.ctrl->calls(), 1);

  for (int32_t rejected_id :
       {mock_active_tab_.GetHandle().raw_value(), sibling_otr_tab.id(),
        null_profile_tab.id(), closed_tab_id, tabs::TabHandle::NullValue}) {
    EXPECT_FALSE(otr_delegate->IsTabValid(rejected_id));
    EXPECT_EQ(otr_delegate->GetTabUrl(rejected_id), GURL());
    EXPECT_FALSE(otr_delegate->GetTabSessionId(rejected_id).is_valid());
    bool called = false;
    std::unique_ptr<lens::ContextualInputData> rejected =
        std::make_unique<lens::ContextualInputData>();
    otr_delegate->GetPageContext(
        rejected_id, base::BindLambdaForTesting(
                         [&](std::unique_ptr<lens::ContextualInputData> data) {
                           called = true;
                           rejected = std::move(data);
                         }));
    EXPECT_TRUE(called);
    EXPECT_EQ(rejected, nullptr);
  }
  EXPECT_EQ(regular_ctrl.calls(), 0);
  EXPECT_EQ(sibling_otr_tab.ctrl->calls(), 0);
  EXPECT_EQ(null_profile_tab.ctrl->calls(), 0);

  auto null_delegate =
      MakeDelegate(mock_service_.get(), /*delegate_profile=*/nullptr);
  for (int32_t rejected_id : {mock_active_tab_.GetHandle().raw_value(),
                              primary_otr_id, null_profile_tab.id()}) {
    EXPECT_FALSE(null_delegate->IsTabValid(rejected_id));
    EXPECT_EQ(null_delegate->GetTabUrl(rejected_id), GURL());
    EXPECT_FALSE(null_delegate->GetTabSessionId(rejected_id).is_valid());
    std::unique_ptr<lens::ContextualInputData> received =
        std::make_unique<lens::ContextualInputData>();
    null_delegate->GetPageContext(
        rejected_id, base::BindLambdaForTesting(
                         [&](std::unique_ptr<lens::ContextualInputData> data) {
                           received = std::move(data);
                         }));
    EXPECT_EQ(received, nullptr);
  }
  EXPECT_EQ(primary_otr_tab.ctrl->calls(), 1);
}

TEST_F(DesktopQueryContextualizerDelegateTest, GetTab_RejectsOtherProfile) {
  const QueryContextualizer::TabId tab_id =
      mock_other_tab_.GetHandle().raw_value();
  ON_CALL(mock_other_tab_, GetProfile())
      .WillByDefault(Return(static_cast<Profile*>(profile())));
  EXPECT_TRUE(delegate_->IsTabValid(tab_id));

  ON_CALL(mock_other_tab_, GetProfile())
      .WillByDefault(
          Return(profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true)));
  EXPECT_FALSE(delegate_->IsTabValid(tab_id));
  EXPECT_EQ(delegate_->GetTabUrl(tab_id), GURL());
  EXPECT_FALSE(delegate_->GetTabSessionId(tab_id).is_valid());
}

}  // namespace
}  // namespace contextual_tasks

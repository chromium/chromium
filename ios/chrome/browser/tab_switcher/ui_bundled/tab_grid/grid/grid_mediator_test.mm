// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_mediator_test.h"

#import <algorithm>
#import <optional>

#import "base/test/ios/wait_util.h"
#import "components/commerce/core/mock_account_checker.h"
#import "components/commerce/core/mock_shopping_service.h"
#import "components/saved_tab_groups/test_support/fake_tab_group_sync_service.h"
#import "components/saved_tab_groups/test_support/mock_tab_group_sync_service.h"
#import "components/unified_consent/pref_names.h"
#import "ios/chrome/browser/commerce/model/shopping_service_factory.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/main/model/browser_web_state_list_delegate.h"
#import "ios/chrome/browser/saved_tab_groups/model/ios_tab_group_sync_delegate.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_local_update_observer.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_service.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_service_factory.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/sessions/model/fake_tab_restore_service.h"
#import "ios/chrome/browser/sessions/model/ios_chrome_tab_restore_service_factory.h"
#import "ios/chrome/browser/sessions/model/session_restoration_service_factory.h"
#import "ios/chrome/browser/sessions/model/test_session_restoration_service.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/snapshots/model/snapshot_browser_agent.h"
#import "ios/chrome/browser/sync/model/mock_sync_service_utils.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/tab_insertion/model/tab_insertion_browser_agent.h"
#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/coordinator/base_grid_mediator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/test/fake_tab_grid_toolbars_mediator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/test/fake_tab_collection_consumer.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios_factory.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_delegate.h"
#import "ios/chrome/browser/url_loading/model/scene_url_loading_service.h"
#import "ios/chrome/browser/url_loading/model/test_scene_url_loading_service.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/browser/web_state_list/model/web_usage_enabler/web_usage_enabler_browser_agent.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "third_party/ocmock/OCMock/OCMock.h"

using base::test::ios::WaitUntilConditionOrTimeout;

namespace {

// Timeout for waiting for the TabCollectionConsumer updates.
constexpr base::TimeDelta kWaitForTabCollectionConsumerUpdateTimeout =
    base::Seconds(1);

// Name of the directory where snapshots are saved.
const char kIdentifier[] = "Identifier";

// List all ContentWorlds. Necessary because calling SetWebFramesManager(...)
// with a kAllContentWorlds is not enough with FakeWebState.
constexpr web::ContentWorld kContentWorlds[] = {
    web::ContentWorld::kAllContentWorlds,
    web::ContentWorld::kPageContentWorld,
    web::ContentWorld::kIsolatedWorld,
};

// Returns a `FakeTabGroupSyncService`.
std::unique_ptr<KeyedService> CreateFakeTabGroupSyncService(
    ProfileIOS& profile) {
  std::unique_ptr<tab_groups::TabGroupSyncService> tab_group_sync_service =
      std::make_unique<tab_groups::FakeTabGroupSyncService>();

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile);
  std::unique_ptr<tab_groups::TabGroupLocalUpdateObserver>
      local_update_observer =
          std::make_unique<tab_groups::TabGroupLocalUpdateObserver>(
              browser_list, tab_group_sync_service.get(),
              SessionRestorationServiceFactory::GetForProfile(profile));

  std::unique_ptr<tab_groups::IOSTabGroupSyncDelegate> delegate =
      std::make_unique<tab_groups::IOSTabGroupSyncDelegate>(
          browser_list, tab_group_sync_service.get(),
          std::move(local_update_observer));

  tab_group_sync_service->SetTabGroupSyncDelegate(std::move(delegate));

  return std::move(tab_group_sync_service);
}

}  // namespace

GridMediatorTestClass::GridMediatorTestClass() {
  InitializeFeatureFlags();
}

GridMediatorTestClass::~GridMediatorTestClass() = default;

void GridMediatorTestClass::SetUp() {
  PlatformTest::SetUp();

  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(IOSChromeTabRestoreServiceFactory::GetInstance(),
                            FakeTabRestoreService::GetTestingFactory());
  builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                            base::BindOnce(&CreateMockSyncService));
  builder.AddTestingFactory(AuthenticationServiceFactory::GetInstance(),
                            AuthenticationServiceFactory::GetDefaultFactory());
  builder.AddTestingFactory(ios::HistoryServiceFactory::GetInstance(),
                            ios::HistoryServiceFactory::GetDefaultFactory());
  builder.AddTestingFactory(SessionRestorationServiceFactory::GetInstance(),
                            TestSessionRestorationService::GetTestingFactory());
  builder.AddTestingFactory(
      tab_groups::TabGroupSyncServiceFactory::GetInstance(),
      base::BindOnce(&CreateFakeTabGroupSyncService));
  builder.AddTestingFactory(TipsManagerIOSFactory::GetInstance(),
                            TipsManagerIOSFactory::GetDefaultFactory());
  builder.AddTestingFactory(
      commerce::ShoppingServiceFactory::GetInstance(),
      base::BindOnce(&commerce::MockShoppingService::Build));
  profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
  tab_group_sync_service_ = static_cast<tab_groups::FakeTabGroupSyncService*>(
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile_));
  tab_group_service_ = TabGroupServiceFactory::GetForProfile(profile_);
  // Price Drops are only available to signed in MSBB users in US en-us.
  shopping_service_ = static_cast<commerce::MockShoppingService*>(
      commerce::ShoppingServiceFactory::GetForProfile(profile_));
  account_checker_ = std::make_unique<commerce::MockAccountChecker>();
  account_checker_->SetCountry("us");
  account_checker_->SetLocale("en-us");
  shopping_service_->SetAccountChecker(account_checker_.get());
  shopping_service_->SetResponseForGetProductInfoForUrl(std::nullopt);
  profile_->GetPrefs()->SetBoolean(
      unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, true);
  id<SystemIdentity> identity = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentityManager* system_identity_manager =
      FakeSystemIdentityManager::FromSystemIdentityManager(
          GetApplicationContext()->GetSystemIdentityManager());
  system_identity_manager->AddIdentity(identity);
  auth_service_ = AuthenticationServiceFactory::GetForProfile(profile_);
  auth_service_->SignIn(identity, signin_metrics::AccessPoint::kStartPage);
  scene_state_ = [[SceneState alloc] init];
  browser_ = std::make_unique<TestBrowser>(
      profile_, scene_state_,
      std::make_unique<BrowserWebStateListDelegate>(profile_));
  other_browser_ = std::make_unique<TestBrowser>(
      profile_, nil, std::make_unique<BrowserWebStateListDelegate>(profile_));
  scene_loader_ = std::make_unique<TestSceneUrlLoadingService>();
  scene_loader_->current_browser_ = browser_.get();
  url_loading_delegate_ = [[FakeURLLoadingDelegate alloc] init];

  WebUsageEnablerBrowserAgent::CreateForBrowser(browser_.get());
  SnapshotBrowserAgent::CreateForBrowser(browser_.get());
  SnapshotBrowserAgent::FromBrowser(browser_.get())->SetSessionID(kIdentifier);

  // Create loaders, insertion and notifier agents.
  UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
  UrlLoadingBrowserAgent::CreateForBrowser(browser_.get());
  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  loader_ = UrlLoadingBrowserAgent::FromBrowser(browser_.get());
  loader_->SetSceneService(scene_loader_.get());
  loader_->SetDelegate(url_loading_delegate_);

  SessionRestorationServiceFactory::GetForProfile(profile_)->SetSessionID(
      browser_.get(), kIdentifier);
  browser_list_ = BrowserListFactory::GetForProfile(profile_);
  browser_list_->AddBrowser(browser_.get());
  browser_list_->AddBrowser(other_browser_.get());

  // Insert some web states.
  std::vector<std::string> urls{"https://foo/bar", "https://car/tar",
                                "https://hello/world"};
  std::vector<web::WebStateID> identifiers;
  for (int i = 0; i < 3; i++) {
    auto web_state = CreateFakeWebStateWithURL(GURL(urls[i]));
    web::WebStateID identifier = web_state.get()->GetUniqueIdentifier();
    // Tab IDs should be unique.
    ASSERT_FALSE(std::ranges::contains(identifiers, identifier));
    identifiers.push_back(identifier);
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state), WebStateList::InsertionParams::AtIndex(i));
  }
  original_identifiers_ = identifiers;
  browser_->GetWebStateList()->ActivateWebStateAt(1);
  original_selected_identifier_ =
      browser_->GetWebStateList()->GetWebStateAt(1)->GetUniqueIdentifier();
  consumer_ = [[FakeTabCollectionConsumer alloc] init];
  fake_toolbars_mediator_ = [[FakeTabGridToolbarsMediator alloc] init];
}

std::unique_ptr<web::FakeWebState>
GridMediatorTestClass::CreateFakeWebStateWithURL(const GURL& url) {
  auto web_state = std::make_unique<web::FakeWebState>();
  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  navigation_manager->AddItem(url, ui::PAGE_TRANSITION_LINK);
  navigation_manager->SetLastCommittedItem(
      navigation_manager->GetItemAtIndex(0));
  web_state->SetNavigationManager(std::move(navigation_manager));
  for (const web::ContentWorld content_world : kContentWorlds) {
    web_state->SetWebFramesManager(
        content_world, std::make_unique<web::FakeWebFramesManager>());
  }
  web_state->SetBrowserState(profile_);
  web_state->SetNavigationItemCount(1);
  web_state->SetCurrentURL(url);
  return web_state;
}

void GridMediatorTestClass::TearDown() {
  SessionRestorationServiceFactory::GetForProfile(profile_)->Disconnect(
      browser_.get());
  shopping_service_->SetAccountChecker(nullptr);
  shopping_service_ = nullptr;
  account_checker_.reset();
  PlatformTest::TearDown();
}

bool GridMediatorTestClass::WaitForConsumerUpdates(size_t expected_count) {
  return WaitUntilConditionOrTimeout(
      kWaitForTabCollectionConsumerUpdateTimeout, ^{
        base::RunLoop().RunUntilIdle();
        return expected_count == consumer_.items.size();
      });
}

void GridMediatorTestClass::InitializeFeatureFlags() {}

// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/popup_menu/overflow_menu/coordinator/overflow_menu_mediator.h"

#import <Foundation/Foundation.h>

#import "base/files/scoped_temp_dir.h"
#import "base/ios/block_types.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/default_clock.h"
#import "components/bookmarks/browser/bookmark_model.h"
#import "components/bookmarks/browser/bookmark_utils.h"
#import "components/bookmarks/common/bookmark_pref_names.h"
#import "components/bookmarks/test/bookmark_test_helpers.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/image_fetcher/core/image_fetcher_service.h"
#import "components/image_fetcher/core/mock_image_fetcher.h"
#import "components/image_fetcher/core/request_metadata.h"
#import "components/language/ios/browser/ios_language_detection_tab_helper.h"
#import "components/language/ios/browser/language_detection_java_script_feature.h"
#import "components/language_detection/core/language_detection_model.h"
#import "components/lens/lens_overlay_permission_utils.h"
#import "components/password_manager/core/browser/password_manager_test_utils.h"
#import "components/password_manager/core/browser/password_store/mock_password_store_interface.h"
#import "components/policy/core/common/mock_configuration_policy_provider.h"
#import "components/pref_registry/pref_registry_syncable.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/pref_service.h"
#import "components/reading_list/core/fake_reading_list_model_storage.h"
#import "components/reading_list/core/reading_list_model.h"
#import "components/reading_list/core/reading_list_model_impl.h"
#import "components/send_tab_to_self/features.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/subscription_eligibility/subscription_eligibility_prefs.h"
#import "components/subscription_eligibility/subscription_eligibility_service.h"
#import "components/supervised_user/test_support/supervised_user_signin_test_utils.h"
#import "components/sync/service/sync_service.h"
#import "components/sync/service/sync_user_settings.h"
#import "components/sync/test/mock_sync_service.h"
#import "components/sync/test/test_sync_service.h"
#import "components/sync_preferences/pref_service_mock_factory.h"
#import "components/sync_preferences/pref_service_syncable.h"
#import "components/translate/core/browser/translate_pref_names.h"
#import "components/translate/core/browser/translate_prefs.h"
#import "components/translate/core/language_detection/language_detection_model.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_model_factory.h"
#import "ios/chrome/browser/default_browser/model/features.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service_factory.h"
#import "ios/chrome/browser/home_customization/model/user_uploaded_image_manager_factory.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_availability.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/java_script_alert_dialog_overlay.h"
#import "ios/chrome/browser/overlays/model/test/fake_overlay_presentation_context.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/policy/model/cloud/user_policy_constants.h"
#import "ios/chrome/browser/policy/model/enterprise_policy_test_helper.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/coordinator/overflow_menu_orderer.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/public/features.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/public/overflow_menu_constants.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/ui/ui_swift.h"
#import "ios/chrome/browser/popup_menu/public/popup_menu_constants.h"
#import "ios/chrome/browser/promos_manager/model/mock_promos_manager.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_tab_helper.h"
#import "ios/chrome/browser/reading_list/model/reading_list_model_factory.h"
#import "ios/chrome/browser/reading_list/model/reading_list_test_utils.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/popup_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/signin_test_util.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/chrome/browser/signin/model/system_identity_manager.h"
#import "ios/chrome/browser/snapshots/model/snapshot_source_tab_helper.h"
#import "ios/chrome/browser/subscription_eligibility/model/subscription_eligibility_service_factory.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/test/toolbar_test_navigation_manager.h"
#import "ios/chrome/browser/web/model/font_size/font_size_java_script_feature.h"
#import "ios/chrome/browser/web/model/font_size/font_size_tab_helper.h"
#import "ios/chrome/browser/web/model/web_navigation_browser_agent.h"
#import "ios/chrome/browser/web_distiller/model/distiller_service_factory.h"
#import "ios/chrome/browser/whats_new/coordinator/whats_new_util.h"
#import "ios/chrome/browser/whats_new/public/constants.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/public/provider/chrome/browser/user_feedback/user_feedback_api.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "ui/gfx/image/image.h"
#import "url/gurl.h"

using sync_preferences::PrefServiceMockFactory;
using sync_preferences::PrefServiceSyncable;
using testing::_;
using testing::Return;
using user_prefs::PrefRegistrySyncable;

@interface OverflowMenuMediator (Testing)
- (void)startAskGemini;
@end

// Test view controller that records trait change registrations and
// unregistrations while forwarding to UIKit.
@interface TraitTrackingViewController : UIViewController
@property(nonatomic, readonly)
    NSMutableArray<id<UITraitChangeRegistration>>* activeRegistrations;
@property(nonatomic, assign) NSInteger registerCount;
@property(nonatomic, assign) NSInteger unregisterCount;
@end

@implementation TraitTrackingViewController

- (instancetype)init {
  self = [super init];
  if (self) {
    _activeRegistrations = [[NSMutableArray alloc] init];
  }
  return self;
}

- (id<UITraitChangeRegistration>)registerForTraitChanges:
                                     (NSArray<UITrait>*)traits
                                              withTarget:(id)target
                                                  action:(SEL)action {
  id<UITraitChangeRegistration> registration =
      [super registerForTraitChanges:traits withTarget:target action:action];
  [_activeRegistrations addObject:registration];
  _registerCount++;
  return registration;
}

- (void)unregisterForTraitChanges:(id<UITraitChangeRegistration>)registration {
  [super unregisterForTraitChanges:registration];
  [_activeRegistrations removeObject:registration];
  _unregisterCount++;
}

@end

namespace {

const int kNumberOfWebStates = 3;

// Sync Service error that is eligble to be indicated as an Identity error when
// Sync is turned OFF.
constexpr syncer::SyncService::UserActionableError
    kEligibleIdentityErrorWhenSyncOff =
        syncer::SyncService::UserActionableError::kNeedsPassphrase;

// Sync Service error that is ineligble to be indicated as an Identity error
// when Sync is turned OFF.
constexpr syncer::SyncService::UserActionableError
    kIneligibleIdentityErrorWhenSyncOff =
        syncer::SyncService::UserActionableError::kNeedsClientUpgrade;

void CleanupNSUserDefaults() {
  [[NSUserDefaults standardUserDefaults]
      removeObjectForKey:kWhatsNewM116UsageEntryKey];
}

}  // namespace

class OverflowMenuMediatorTest : public PlatformTest {
 public:
  OverflowMenuMediatorTest()
      : language_detection_model_(
            std::make_unique<language_detection::LanguageDetectionModel>()) {
    pref_service_.registry()->RegisterBooleanPref(
        translate::prefs::kOfferTranslateEnabled, true);
  }

  void SetUp() override {
    PlatformTest::SetUp();

    // TODO(crbug.com/40260996): Removed this once the other test suites
    // properly clean up their NSUserDefaults on teardown.
    CleanupNSUserDefaults();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(ios::BookmarkModelFactory::GetInstance(),
                              ios::BookmarkModelFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IOSChromeProfilePasswordStoreFactory::GetInstance(),
        base::BindOnce(&password_manager::BuildPasswordStoreInterface<
                       password_manager::MockPasswordStoreInterface>));
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));

    personal_profile_ =
        profile_manager_.AddProfileWithBuilder(std::move(builder));

    web::test::OverrideJavaScriptFeatures(
        personal_profile_,
        {language::LanguageDetectionJavaScriptFeature::GetInstance()});

    // Set up the TestBrowser.
    scene_state_ = [[SceneState alloc] init];
    browser_ = std::make_unique<TestBrowser>(personal_profile_);

    // Set up the WebStateList.
    auto navigation_manager = std::make_unique<ToolbarTestNavigationManager>();

    navigation_item_ = web::NavigationItem::Create();
    GURL url = GURL("http://chromium.org");
    navigation_item_->SetURL(url);
    navigation_item_->SetUserAgentType(web::UserAgentType::MOBILE);
    navigation_manager->SetVisibleItem(navigation_item_.get());
    navigation_manager->SetLastCommittedItem(navigation_item_.get());

    std::unique_ptr<web::FakeWebState> test_web_state =
        std::make_unique<web::FakeWebState>();
    test_web_state->SetNavigationManager(std::move(navigation_manager));
    test_web_state->SetLoading(true);
    test_web_state->SetBrowserState(personal_profile_);
    web_state_ = test_web_state.get();

    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    auto main_frame = web::FakeWebFrame::CreateMainWebFrame(
        /*security_origin=*/url);
    main_frame->set_browser_state(personal_profile_);
    frames_manager->AddWebFrame(std::move(main_frame));
    web::ContentWorld content_world =
        language::LanguageDetectionJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld();
    web_state_->SetWebFramesManager(content_world, std::move(frames_manager));

    browser_->GetWebStateList()->InsertWebState(
        std::move(test_web_state), WebStateList::InsertionParams::AtIndex(0));
    for (int i = 1; i < kNumberOfWebStates; i++) {
      InsertNewWebState(i);
    }

    // Set up the OverlayPresenter.
    overlay_presenter_ = OverlayPresenter::FromBrowser(
        browser_.get(), OverlayModality::kWebContentArea);
    overlay_presenter_->SetPresentationContext(&presentation_context_);

    baseViewController_ = [[UIViewController alloc] init];

    model_ = [[OverflowMenuModel alloc] initWithDestinations:@[]
                                                actionGroups:@[]];

    CreateProfilePrefs();
    CreateLocalStatePrefs();
  }

  void TearDown() override {
    // Explicitly disconnect the mediator so there won't be any WebStateList
    // observers when browser_ gets destroyed.
    [mediator_ disconnect];
    [orderer_ disconnect];
    mediator_ = nil;
    orderer_ = nil;
    model_ = nil;
    baseViewController_ = nil;
    overlay_presenter_->SetPresentationContext(nullptr);
    overlay_presenter_ = nullptr;
    web_state_ = nullptr;
    navigation_item_.reset();
    reading_list_model_.reset();
    bookmark_model_ = nullptr;
    browser_.reset();
    scene_state_ = nil;
    personal_profile_ = nullptr;

    CleanupNSUserDefaults();

    PlatformTest::TearDown();
  }

 protected:
  OverflowMenuMediator* CreateMediator(BOOL incognito) {
    orderer_ = [[OverflowMenuOrderer alloc] initWithIsIncognito:incognito];
    orderer_.model = model_;
    orderer_.localStatePrefs = localStatePrefs_.get();

    mediator_ = [[OverflowMenuMediator alloc] init];
    mediator_.incognito = incognito;
    mediator_.menuOrderer = orderer_;
    mediator_.sceneState = scene_state_;
    mediator_.baseViewController = baseViewController_;
    mediator_.localStatePrefs = localStatePrefs_.get();
    mediator_.profilePrefs = profilePrefs_.get();
    mediator_.identityAvatarProvider =
        GetApplicationContext()->GetIdentityAvatarProvider();
    SetUpReadingList();
    return mediator_;
  }

  OverflowMenuMediator* CreateMediatorWithBrowserPolicyConnector(
      BOOL incognito,
      BrowserPolicyConnectorIOS* browser_policy_connector) {
    CreateMediator(incognito);
    mediator_.browserPolicyConnector = browser_policy_connector;
    return mediator_;
  }

  void CreateProfilePrefs() {
    profilePrefs_ = std::make_unique<TestingPrefServiceSimple>();
    profilePrefs_->registry()->RegisterBooleanPref(
        bookmarks::prefs::kEditBookmarksEnabled,
        /*default_value=*/true);
    profilePrefs_->registry()->RegisterIntegerPref(
        lens::prefs::kLensOverlaySettings,
        static_cast<int>(
            lens::prefs::LensOverlaySettingsPolicyValue::kEnabled));
  }

  void CreateLocalStatePrefs() {
    localStatePrefs_ = std::make_unique<TestingPrefServiceSimple>();
    localStatePrefs_->registry()->RegisterListPref(
        prefs::kOverflowMenuNewDestinations, PrefRegistry::LOSSY_PREF);
    localStatePrefs_->registry()->RegisterDictionaryPref(
        prefs::kOverflowMenuDestinationUsageHistory, PrefRegistry::LOSSY_PREF);
    localStatePrefs_->registry()->RegisterListPref(
        prefs::kOverflowMenuDestinationsOrder);
    localStatePrefs_->registry()->RegisterDictionaryPref(
        prefs::kOverflowMenuActionsOrder);
    localStatePrefs_->registry()->RegisterBooleanPref(
        prefs::kOverflowMenuDestinationUsageHistoryEnabled, true);
    localStatePrefs_->registry()->RegisterListPref(
        prefs::kOverflowMenuHiddenDestinations);
    localStatePrefs_->registry()->RegisterDictionaryPref(
        prefs::kOverflowMenuDestinationBadgeData);
  }

  void SetUpBookmarks() {
    bookmark_model_ =
        ios::BookmarkModelFactory::GetForProfile(personal_profile_);
    DCHECK(bookmark_model_);
    bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model_);
    mediator_.bookmarkModel = bookmark_model_;
  }

  void SetUpReadingList() {
    auto storage = std::make_unique<FakeReadingListModelStorage>();
    base::WeakPtr<FakeReadingListModelStorage> storage_ptr =
        storage->AsWeakPtr();
    reading_list_model_ = std::make_unique<ReadingListModelImpl>(
        std::move(storage), syncer::StorageType::kUnspecified,
        syncer::WipeModelUponSyncDisabledBehavior::kNever,
        base::DefaultClock::GetInstance());
    storage_ptr->TriggerLoadCompletion();
    ASSERT_TRUE(
        base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(5), ^{
          return reading_list_model_->loaded();
        }));
    mediator_.readingListModel = reading_list_model_.get();
  }

  void SetUpReadingMode(bool active) {
    ReaderModeTabHelper* tab_helper =
        ReaderModeTabHelper::FromWebState(web_state_);
    if (!tab_helper) {
      ReaderModeTabHelper::CreateForWebState(
          web_state_,
          DistillerServiceFactory::GetForProfile(personal_profile_));
      SnapshotSourceTabHelper::CreateForWebState(web_state_);
      tab_helper = ReaderModeTabHelper::FromWebState(web_state_);
    }
    if (active) {
      tab_helper->ActivateReader(ReaderModeAccessPoint::kToolsMenu);
    } else {
      tab_helper->DeactivateReader();
    }
  }

  void InsertNewWebState(int index) {
    auto web_state = std::make_unique<web::FakeWebState>();
    GURL url("http://test/" + base::NumberToString(index));
    web_state->SetCurrentURL(url);

    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    auto main_frame = web::FakeWebFrame::CreateMainWebFrame(
        /*security_origin=*/url);
    main_frame->set_browser_state(personal_profile_);
    frames_manager->AddWebFrame(std::move(main_frame));
    web::ContentWorld content_world =
        language::LanguageDetectionJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld();
    web_state->SetWebFramesManager(content_world, std::move(frames_manager));

    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state), WebStateList::InsertionParams::AtIndex(index));
  }

  void SetUpActiveWebState() {
    // OverflowMenuMediator expects an language::IOSLanguageDetectionTabHelper
    // for the currently active WebState.
    language::IOSLanguageDetectionTabHelper::CreateForWebState(
        browser_->GetWebStateList()->GetWebStateAt(0),
        /*url_language_histogram=*/nullptr, &language_detection_model_,
        &pref_service_);

    browser_->GetWebStateList()->ActivateWebStateAt(0);
  }

  // Checks that the overflowMenuModel is receiving a number of destination
  // items corresponding to `destination_items` and the action group number
  // corresponding to `action_items` content.
  void CheckMediatorSetItems(NSUInteger destination_items,
                             NSArray<NSNumber*>* action_items) {
    SetUpActiveWebState();
    mediator_.webStateList = browser_->GetWebStateList();
    OverflowMenuModel* model = mediator_.model;

    EXPECT_EQ(destination_items, model.destinations.count);
    EXPECT_EQ(action_items.count, model.actionGroups.count);

    for (NSUInteger index = 0; index < action_items.count; index++) {
      NSNumber* expected_count = action_items[index];
      EXPECT_EQ(expected_count.unsignedIntValue,
                model.actionGroups[index].actions.count);
    }
  }

  bool HasItem(NSString* accessibility_identifier, BOOL enabled) {
    for (OverflowMenuDestination* destination in mediator_.model.destinations) {
      if (destination.accessibilityIdentifier == accessibility_identifier) {
        return YES;
      }
    }
    for (OverflowMenuActionGroup* group in mediator_.model.actionGroups) {
      for (OverflowMenuAction* action in group.actions) {
        if (action.accessibilityIdentifier == accessibility_identifier) {
          return action.enabled == enabled;
        }
      }
    }
    return NO;
  }

  bool HasEnterpriseInfoItem() {
    for (OverflowMenuActionGroup* group in mediator_.model.actionGroups) {
      if (group.footer.accessibilityIdentifier == kTextMenuEnterpriseInfo) {
        return YES;
      }
    }
    return NO;
  }

  bool HasFamilyLinkInfoItem() {
    for (OverflowMenuActionGroup* group in mediator_.model.actionGroups) {
      if (group.footer.accessibilityIdentifier == kTextMenuFamilyLinkInfo) {
        return YES;
      }
    }
    return NO;
  }

  OverflowMenuFooter* GetFooter(NSString* accessibility_identifier) {
    for (OverflowMenuActionGroup* group in mediator_.model.actionGroups) {
      if ([group.footer.accessibilityIdentifier
              isEqualToString:accessibility_identifier]) {
        return group.footer;
      }
    }
    return nil;
  }

  OverflowMenuDestination* GetDestination(NSString* accessibility_identifier) {
    OverflowMenuDestination* found_destination = nil;
    for (OverflowMenuDestination* destination in mediator_.model.destinations) {
      if (destination.accessibilityIdentifier == accessibility_identifier) {
        EXPECT_EQ(nil, found_destination)
            << "there shouldn't be more than one destination with the \""
            << accessibility_identifier << "\" accessibility identifier";
        found_destination = destination;
      }
    }

    return found_destination;
  }

  // Returns the mediator’s action with the given `accessibility_identifier`, or
  // `nil` if none is found. Expects at most one matching action across all
  // action groups.
  OverflowMenuAction* GetAction(NSString* accessibility_identifier) {
    OverflowMenuAction* found_action = nil;
    for (OverflowMenuActionGroup* group in mediator_.model.actionGroups) {
      for (OverflowMenuAction* action in group.actions) {
        if ([action.accessibilityIdentifier
                isEqualToString:accessibility_identifier]) {
          EXPECT_EQ(nil, found_action)
              << "there shouldn't be more than one action with the \""
              << accessibility_identifier << "\" accessibility identifier";
          found_action = action;
        }
      }
    }
    return found_action;
  }

  signin::IdentityManager* identity_manager() {
    return IdentityManagerFactory::GetForProfile(personal_profile_);
  }

  FakeSystemIdentityManager* fake_system_identity_manager() {
    return FakeSystemIdentityManager::FromSystemIdentityManager(
        GetApplicationContext()->GetSystemIdentityManager());
  }

  void SignInPrimaryAccountWithSupervisionStatus(bool is_supervised) {
    const FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    fake_system_identity_manager()->AddIdentityWithUnknownCapabilities(
        identity);
    AuthenticationServiceFactory::GetForProfile(personal_profile_)
        ->SignIn(identity, signin_metrics::AccessPoint::kStartPage);
    CoreAccountInfo core_account_info =
        identity_manager()->GetPrimaryAccountInfo(
            signin::ConsentLevel::kSignin);
    AccountInfo account =
        identity_manager()->FindExtendedAccountInfo(core_account_info);
    supervised_user::UpdateSupervisionStatusForAccount(
        account, identity_manager(), is_supervised);
  }

  web::WebTaskEnvironment task_env_;
  // Set a local state for the test ApplicationContext that is scoped to the
  // test (cleaned up on teardown). This is needed for certains factories that
  // gets the local state from the ApplicationContext directly, e.g. the
  // AuthenticationServiceFactory. Valid local state prefs for testing the
  // mediator are usually hosted in `localStatePrefs_`.
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> personal_profile_ = nullptr;
  SceneState* scene_state_ = nil;
  std::unique_ptr<Browser> browser_;
  raw_ptr<OverlayPresenter> overlay_presenter_ = nullptr;

  FakeOverlayPresentationContext presentation_context_;
  OverflowMenuModel* model_ = nil;
  OverflowMenuMediator* mediator_ = nil;
  OverflowMenuOrderer* orderer_ = nil;
  raw_ptr<bookmarks::BookmarkModel> bookmark_model_ = nullptr;
  std::unique_ptr<ReadingListModel> reading_list_model_;
  std::unique_ptr<TestingPrefServiceSimple> profilePrefs_;
  std::unique_ptr<TestingPrefServiceSimple> localStatePrefs_;
  raw_ptr<web::FakeWebState> web_state_ = nullptr;
  std::unique_ptr<web::NavigationItem> navigation_item_;
  UIViewController* baseViewController_ = nil;
  translate::LanguageDetectionModel language_detection_model_;
  TestingPrefServiceSimple pref_service_;
  feature_engagement::test::MockTracker tracker_;
  syncer::MockSyncService sync_service_;
};

// Tests that the feature engagement tracker get notified when the mediator is
// disconnected and the tracker wants the notification badge displayed.
TEST_F(OverflowMenuMediatorTest, TestFeatureEngagementDisconnect) {
  CreateMediator(/*incognito=*/NO);
  EXPECT_CALL(tracker_, ShouldTriggerHelpUI(testing::_))
      .WillRepeatedly(Return(true));
  mediator_.engagementTracker = &tracker_;

  // Force model update.
  mediator_.model = model_;

  // There may be one or more Tools Menu items that use engagement trackers.
  EXPECT_CALL(tracker_, Dismissed(testing::_)).Times(testing::AtLeast(1));
}

// Tests that the mediator is returning the right number of items and sections
// for the Tools Menu type.
TEST_F(OverflowMenuMediatorTest, TestMenuItemsCount) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(send_tab_to_self::kIOSTabReminders);

  CreateMediator(/*incognito=*/NO);
  mediator_.model = model_;

  NSUInteger number_of_action_items = 8;

  if (send_tab_to_self::AreIOSTabRemindersEnabled() && !mediator_.incognito) {
    number_of_action_items++;
  }
  // New Tab, New Incognito Tab.
  NSUInteger number_of_tab_actions = 2;
  BOOL showReloadStopAction;
  if (IsChromeNextIaEnabled()) {
    showReloadStopAction = !CanShowTabStrip(mediator_.baseViewController);
  } else {
    // Stop/Reload only shows in split toolbar mode.
    showReloadStopAction = IsSplitToolbarMode(mediator_.baseViewController);
  }
  if (showReloadStopAction) {
    number_of_tab_actions++;
  }
  if (scene_state_.multipleScenesAvailable) {
    // New Window option is added in this case.
    number_of_tab_actions++;
  }

  NSUInteger number_of_help_items = 2;

  if (ios::provider::IsUserFeedbackSupported()) {
    number_of_help_items++;
  }

  // Checks that Tools Menu has the right number of items in each section.
  CheckMediatorSetItems(9, @[
    @(number_of_tab_actions),
    // Other actions, depending on configuration.
    @(number_of_action_items),
    // Customization button
    @(1),
    // Feedback/help actions.
    @(number_of_help_items),
  ]);
}

// Tests that the New Window action is shown only when multiple scenes are
// available, and updates dynamically when availability changes.
TEST_F(OverflowMenuMediatorTest, TestNewWindowActionAvailability) {
  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();
  mediator_.model = model_;

  EXPECT_FALSE(HasItem(kToolsMenuNewWindowId, /*enabled=*/YES));

  scene_state_.multipleScenesAvailable = YES;
  EXPECT_TRUE(HasItem(kToolsMenuNewWindowId, /*enabled=*/YES));

  scene_state_.multipleScenesAvailable = NO;
  EXPECT_FALSE(HasItem(kToolsMenuNewWindowId, /*enabled=*/YES));
}

// Tests that the Report an Issue item is hidden when the capability is false.
TEST_F(OverflowMenuMediatorTest, FeedbackItemHiddenWhenCapabilityFalse) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      kFeedbackEntryPointsRequireCanSubmitFeedbackCapability);

  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  fake_system_identity_manager()->AddIdentityWithUnknownCapabilities(identity);
  AuthenticationServiceFactory::GetForProfile(personal_profile_)
      ->SignIn(identity, signin_metrics::AccessPoint::kStartPage);

  CoreAccountInfo core_account_info =
      identity_manager()->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_manager()->FindExtendedAccountInfo(core_account_info);

  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_can_submit_feedback(false);

  signin::UpdateAccountInfoForAccount(identity_manager(), account_info);

  CreateMediator(/*incognito=*/NO);
  mediator_.identityManager = identity_manager();
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  bool found = false;
  for (OverflowMenuActionGroup* group in model_.actionGroups) {
    for (OverflowMenuAction* action in group.actions) {
      if (action.accessibilityIdentifier == kToolsMenuReportAnIssueId) {
        found = true;
      }
    }
  }
  EXPECT_FALSE(found);
}

// Tests that the Report an Issue item is shown when the capability is true.
TEST_F(OverflowMenuMediatorTest, TestFeedbackItemShownWhenCapabilityTrue) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      kFeedbackEntryPointsRequireCanSubmitFeedbackCapability);

  const FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  fake_system_identity_manager()->AddIdentityWithUnknownCapabilities(identity);
  AuthenticationServiceFactory::GetForProfile(personal_profile_)
      ->SignIn(identity, signin_metrics::AccessPoint::kStartPage);

  CoreAccountInfo core_account_info =
      identity_manager()->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_manager()->FindExtendedAccountInfo(core_account_info);

  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_can_submit_feedback(true);

  signin::UpdateAccountInfoForAccount(identity_manager(), account_info);

  CreateMediator(/*incognito=*/NO);
  mediator_.identityManager = identity_manager();
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  bool found = false;
  for (OverflowMenuActionGroup* group in model_.actionGroups) {
    for (OverflowMenuAction* action in group.actions) {
      if (action.accessibilityIdentifier == kToolsMenuReportAnIssueId) {
        found = true;
      }
    }
  }
  EXPECT_TRUE(found);
}

// Tests that the Report an Issue item is shown when the user is signed out
// but has an identity with the capability set to true.
TEST_F(OverflowMenuMediatorTest,
       TestFeedbackItemShownWhenSignedOutAndCapabilityTrue) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      kFeedbackEntryPointsRequireCanSubmitFeedbackCapability);

  const FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  fake_system_identity_manager()->AddIdentityWithUnknownCapabilities(identity);
  fake_system_identity_manager()
      ->GetPendingCapabilitiesMutator(identity)
      ->set_can_submit_feedback(true);

  CreateMediator(/*incognito=*/NO);
  mediator_.identityManager = identity_manager();
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  bool found = false;
  for (OverflowMenuActionGroup* group in model_.actionGroups) {
    for (OverflowMenuAction* action in group.actions) {
      if (action.accessibilityIdentifier == kToolsMenuReportAnIssueId) {
        found = true;
      }
    }
  }
  EXPECT_TRUE(found);
}

// Tests that the items returned by the mediator are correctly enabled on a
// WebPage.
TEST_F(OverflowMenuMediatorTest, TestItemsStatusOnWebPage) {
  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  web::FakeNavigationContext context;
  web_state_->OnNavigationFinished(&context);

  EXPECT_TRUE(HasItem(kToolsMenuNewTabId, /*enabled=*/YES));
  EXPECT_TRUE(HasItem(kToolsMenuSiteInformation, /*enabled=*/YES));
}

// Tests that Site Information is not offered while the first navigation of the
// tab is pending, as Page Info describes the committed page.
TEST_F(OverflowMenuMediatorTest, TestSiteInformationHiddenBeforeFirstCommit) {
  static_cast<web::FakeNavigationManager*>(web_state_->GetNavigationManager())
      ->SetLastCommittedItem(nullptr);
  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  web::FakeNavigationContext context;
  web_state_->OnNavigationFinished(&context);

  EXPECT_TRUE(HasItem(kToolsMenuNewTabId, /*enabled=*/YES));
  EXPECT_FALSE(HasItem(kToolsMenuSiteInformation, /*enabled=*/YES));
}

// Tests that Site Information is not offered while navigating away from the
// NTP, as Page Info would describe the committed NTP.
TEST_F(OverflowMenuMediatorTest, TestSiteInformationHiddenLeavingNTP) {
  auto* navigation_manager = static_cast<web::FakeNavigationManager*>(
      web_state_->GetNavigationManager());
  navigation_item_->SetURL(GURL("chrome://newtab/"));
  std::unique_ptr<web::NavigationItem> pending_item =
      web::NavigationItem::Create();
  pending_item->SetURL(GURL("https://chromium.test"));
  navigation_manager->SetVisibleItem(pending_item.get());
  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  web::FakeNavigationContext context;
  web_state_->OnNavigationFinished(&context);

  EXPECT_FALSE(HasItem(kToolsMenuSiteInformation, /*enabled=*/YES));

  // `pending_item` is destroyed before the navigation manager.
  navigation_manager->SetVisibleItem(navigation_item_.get());
}

// Tests that the "Set Reminder" action is visible in regular mode.
TEST_F(OverflowMenuMediatorTest, SetReminderIsVisibleInRegularMode) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(send_tab_to_self::kIOSTabReminders);

  const GURL kUrl("https://chromium.test");
  web_state_->SetCurrentURL(kUrl);
  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  EXPECT_TRUE(HasItem(kToolsMenuSetTabReminder, /*enabled=*/YES));
}

// Tests that the "Set Reminder" action is hidden in incognito mode.
TEST_F(OverflowMenuMediatorTest, SetReminderIsHiddenInIncognitoMode) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(send_tab_to_self::kIOSTabReminders);

  const GURL kUrl("https://chromium.test");
  web_state_->SetCurrentURL(kUrl);
  CreateMediator(/*incognito=*/YES);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  EXPECT_FALSE(HasItem(kToolsMenuSetTabReminder, /*enabled=*/YES));
}

// Tests that the items returned by the mediator are correctly enabled on the
// NTP.
TEST_F(OverflowMenuMediatorTest, TestItemsStatusOnNTP) {
  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  navigation_item_->SetURL(GURL("chrome://newtab"));
  web::FakeNavigationContext context;
  web_state_->OnNavigationFinished(&context);

  EXPECT_TRUE(HasItem(kToolsMenuNewTabId, /*enabled=*/YES));
  EXPECT_FALSE(HasItem(kToolsMenuSiteInformation, /*enabled=*/YES));
}

// Tests that the "Add to Reading List" button is disabled while overlay UI is
// displayed in OverlayModality::kWebContentArea.
TEST_F(OverflowMenuMediatorTest, TestReadLaterDisabled) {
  const GURL kUrl("https://chromium.test");
  web_state_->SetCurrentURL(kUrl);
  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();
  mediator_.webContentAreaOverlayPresenter = OverlayPresenter::FromBrowser(
      browser_.get(), OverlayModality::kWebContentArea);

  // Force model update.
  mediator_.model = model_;

  ASSERT_TRUE(HasItem(kToolsMenuReadLater, /*enabled=*/YES));

  // Present a JavaScript alert over the WebState and verify that the page is no
  // longer shareable.
  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_, OverlayModality::kWebContentArea);
  queue->AddRequest(
      OverlayRequest::CreateWithConfig<JavaScriptAlertDialogRequest>(
          web_state_, kUrl, url::Origin::Create(kUrl), @"message"));
  EXPECT_TRUE(HasItem(kToolsMenuReadLater, /*enabled=*/NO));

  // Cancel the request and verify that the "Add to Reading List" button is
  // enabled.
  queue->CancelAllRequests();
  EXPECT_TRUE(HasItem(kToolsMenuReadLater, /*enabled=*/YES));
}

// Tests that the "Text Zoom..." button is disabled on non-HTML pages.
TEST_F(OverflowMenuMediatorTest, TestTextZoomDisabled) {
  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();

  // FontSizeTabHelper requires a web frames manager.
  web_state_->SetWebFramesManager(
      FontSizeJavaScriptFeature::GetInstance()->GetSupportedContentWorld(),
      std::make_unique<web::FakeWebFramesManager>());
  FontSizeTabHelper::CreateForWebState(
      browser_->GetWebStateList()->GetWebStateAt(0));

  // Force model update.
  mediator_.model = model_;

  EXPECT_TRUE(HasItem(kToolsMenuTextZoom, /*enabled=*/YES));

  web_state_->SetContentIsHTML(false);
  // Fake a navigationFinished to force the popup menu items to update.
  web::FakeNavigationContext context;
  web_state_->OnNavigationFinished(&context);
  EXPECT_TRUE(HasItem(kToolsMenuTextZoom, /*enabled=*/NO));
}

// Tests that the "Managed by..." item is hidden when none of the policies is
// set.
TEST_F(OverflowMenuMediatorTest, TestEnterpriseInfoHidden) {
  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();

  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  ASSERT_FALSE(HasEnterpriseInfoItem());
}
// Tests that the "Managed by..." item is shown for user level policies when the
// browser is signed in with a managed account.
TEST_F(OverflowMenuMediatorTest, TestEnterpriseInfoShownForUserLevelPolicies) {
  // Add managed account to sign in with.
  FakeSystemIdentity* fake_system_identity =
      [FakeSystemIdentity fakeManagedIdentity];
  TestProfileIOS* managed_profile =
      AddManagedProfileWithBuilder(profile_manager_, fake_system_identity);
  AuthenticationService* authentication_service =
      AuthenticationServiceFactory::GetForProfile(managed_profile);
  EXPECT_TRUE(authentication_service->HasPrimaryIdentityManaged());

  CreateMediator(/*incognito=*/NO);
  // Set the objects needed to detect the signed in managed account.
  mediator_.authenticationService = authentication_service;

  // Force model update.
  mediator_.model = model_;

  ASSERT_TRUE(HasEnterpriseInfoItem());
}

// Tests that the "Managed by..." item is shown for machine level policies
// (e.g. from MDM or CBCM).
TEST_F(OverflowMenuMediatorTest,
       TestEnterpriseInfoShownForMachineLevelPolicies) {
  // Set a policy.
  base::ScopedTempDir state_directory;
  ASSERT_TRUE(state_directory.CreateUniqueTempDir());

  std::unique_ptr<EnterprisePolicyTestHelper> enterprise_policy_helper =
      std::make_unique<EnterprisePolicyTestHelper>(state_directory.GetPath());
  BrowserPolicyConnectorIOS* connector =
      enterprise_policy_helper->GetBrowserPolicyConnector();

  policy::PolicyMap map;
  map.Set("test-policy", policy::POLICY_LEVEL_MANDATORY,
          policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_PLATFORM,
          base::Value("hello"), nullptr);
  enterprise_policy_helper->GetPolicyProvider()->UpdateChromePolicy(map);

  CreateMediatorWithBrowserPolicyConnector(
      /*incognito=*/NO, connector);

  SetUpActiveWebState();

  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  ASSERT_TRUE(HasEnterpriseInfoItem());
}

// Tests that the Family Link item is hidden for non-supervised users.
TEST_F(OverflowMenuMediatorTest, TestFamilyLinkInfoHidden) {
  // Sign in unsupervised user.
  SignInPrimaryAccountWithSupervisionStatus(/*is_supervised=*/false);

  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();

  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  ASSERT_FALSE(HasFamilyLinkInfoItem());
}

// Tests that the Family Link item is shown for supervised users.
TEST_F(OverflowMenuMediatorTest, TestFamilyLinkInfoShown) {
  // Sign in supervised user.
  SignInPrimaryAccountWithSupervisionStatus(/*is_supervised=*/true);

  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();

  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  ASSERT_TRUE(HasFamilyLinkInfoItem());
}

// Tests that the identity button is not shown when user is signed out.
TEST_F(OverflowMenuMediatorTest, TestIdentityButtonHiddenWhenSignedOut) {
  // Setup the mediator.
  CreateMediator(/*incognito=*/NO);
  mediator_.authenticationService =
      AuthenticationServiceFactory::GetForProfile(personal_profile_);
  mediator_.model = model_;

  // Check the identity item is not there.
  EXPECT_FALSE(HasItem(kToolsMenuIdentityId, /*enabled=*/YES));
}

// Tests that the identity button is shown in its own group when user is signed
// in.
TEST_F(OverflowMenuMediatorTest, TestIdentityButtonVisibleWhenSignedIn) {
  // Sign in user.
  const FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  fake_system_identity_manager()->AddIdentity(identity);
  AuthenticationServiceFactory::GetForProfile(personal_profile_)
      ->SignIn(identity, signin_metrics::AccessPoint::kStartPage);

  // Check the identity group.
  CreateMediator(/*incognito=*/NO);
  mediator_.authenticationService =
      AuthenticationServiceFactory::GetForProfile(personal_profile_);
  mediator_.model = model_;

  // Check the identity group.
  EXPECT_TRUE(HasItem(kToolsMenuIdentityId, /*enabled=*/YES));
  EXPECT_EQ(5u, mediator_.model.actionGroups.count);
  OverflowMenuActionGroup* identity_group = mediator_.model.actionGroups[0];
  EXPECT_NSEQ(kIdentityGroupName, identity_group.groupName);
  EXPECT_EQ(1u, identity_group.actions.count);

  // Check the identity action button.
  OverflowMenuAction* identity_action = identity_group.actions[0];
  EXPECT_NSEQ(kToolsMenuIdentityId, identity_action.accessibilityIdentifier);
  NSString* expectedName = identity.userFullName;
  EXPECT_NSEQ(expectedName, identity_action.name);
  NSString* expectedSubtitle = identity.userEmail;
  EXPECT_NSEQ(expectedSubtitle, identity_action.subtitle);
}

// Tests that the identity button is hidden in incognito mode even when signed
// in.
TEST_F(OverflowMenuMediatorTest, TestIdentityButtonHiddenInIncognitoMode) {
  // Sign in user.
  const FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  fake_system_identity_manager()->AddIdentity(identity);
  AuthenticationServiceFactory::GetForProfile(personal_profile_)
      ->SignIn(identity, signin_metrics::AccessPoint::kStartPage);

  // Create mediator in incognito mode.
  CreateMediator(/*incognito=*/YES);
  mediator_.authenticationService =
      AuthenticationServiceFactory::GetForProfile(personal_profile_);
  mediator_.model = model_;

  // Check the identity item and action are not present.
  EXPECT_FALSE(HasItem(kToolsMenuIdentityId, /*enabled=*/YES));
  EXPECT_EQ(
      nil, [mediator_ actionForActionType:overflow_menu::ActionType::Identity]);
}

// Tests that the identity button is hidden when sign-in is disabled, even when
// the user is signed in.
TEST_F(OverflowMenuMediatorTest, TestIdentityButtonHiddenWhenSigninDisabled) {
  // Sign in user.
  const FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  fake_system_identity_manager()->AddIdentity(identity);
  AuthenticationServiceFactory::GetForProfile(personal_profile_)
      ->SignIn(identity, signin_metrics::AccessPoint::kStartPage);

  // Disable sign-in.
  GetApplicationContext()->GetLocalState()->SetBoolean(
      prefs::kSigninAllowedOnDevice, false);

  // Setup the mediator.
  CreateMediator(/*incognito=*/NO);
  mediator_.authenticationService =
      AuthenticationServiceFactory::GetForProfile(personal_profile_);
  mediator_.model = model_;

  // Check the identity item is not present.
  EXPECT_FALSE(HasItem(kToolsMenuIdentityId, /*enabled=*/YES));
}

// Tests that 1) the tools menu has an enabled 'Add to Bookmarks' button when
// the current URL is not in bookmarks 2) the bookmark button changes to an
// enabled 'Edit bookmark' button when navigating to a bookmarked URL, 3) the
// bookmark button changes to 'Add to Bookmarks' when the bookmark is removed.
TEST_F(OverflowMenuMediatorTest, TestBookmarksToolsMenuButtons) {
  const GURL nonBookmarkedURL("https://nonbookmarked.url");
  const GURL bookmarkedURL("https://bookmarked.url");

  web_state_->SetCurrentURL(nonBookmarkedURL);
  SetUpActiveWebState();

  CreateMediator(/*incognito=*/NO);
  SetUpBookmarks();
  bookmark_model_->AddURL(bookmark_model_->mobile_node(), 0,
                          base::SysNSStringToUTF16(@"Test bookmark"),
                          bookmarkedURL);
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  EXPECT_TRUE(HasItem(kToolsMenuAddToBookmarks, /*enabled=*/YES));

  // Navigate to bookmarked url
  web_state_->SetCurrentURL(bookmarkedURL);
  web::FakeNavigationContext context;
  web_state_->OnNavigationFinished(&context);

  EXPECT_FALSE(HasItem(kToolsMenuAddToBookmarks, /*enabled=*/YES));
  EXPECT_TRUE(HasItem(kToolsMenuEditBookmark, /*enabled=*/YES));

  ios::BookmarkModelFactory::GetForProfile(personal_profile_)
      ->RemoveAllUserBookmarks(FROM_HERE);
  EXPECT_TRUE(HasItem(kToolsMenuAddToBookmarks, /*enabled=*/YES));
  EXPECT_FALSE(HasItem(kToolsMenuEditBookmark, /*enabled=*/YES));
}

// Tests that 1) the tools menu has an enabled 'Add to Bookmarks' button when
// the current URL is not in bookmarks, 2) the bookmark button changes to an
// enabled 'Edit bookmark' button when navigating to a URL bookmarked in account
// storage (`account_mobile_node()`), and 3) the bookmark button changes back to
// 'Add to Bookmarks' when the account bookmark is removed.
TEST_F(OverflowMenuMediatorTest, TestBookmarksToolsMenuButtonsAccountStorage) {
  const GURL nonBookmarkedURL("https://nonbookmarked.url");
  const GURL bookmarkedURL("https://bookmarked.url");

  web_state_->SetCurrentURL(nonBookmarkedURL);
  SetUpActiveWebState();

  CreateMediator(/*incognito=*/NO);
  SetUpBookmarks();
  bookmark_model_->CreateAccountPermanentFolders();
  bookmark_model_->AddURL(bookmark_model_->account_mobile_node(), 0,
                          base::SysNSStringToUTF16(@"Test account bookmark"),
                          bookmarkedURL);
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  EXPECT_TRUE(HasItem(kToolsMenuAddToBookmarks, /*enabled=*/YES));
  EXPECT_FALSE(HasItem(kToolsMenuEditBookmark, /*enabled=*/YES));

  // Navigate to bookmarked url.
  web_state_->SetCurrentURL(bookmarkedURL);
  web::FakeNavigationContext context;
  web_state_->OnNavigationFinished(&context);

  EXPECT_FALSE(HasItem(kToolsMenuAddToBookmarks, /*enabled=*/YES));
  EXPECT_TRUE(HasItem(kToolsMenuEditBookmark, /*enabled=*/YES));

  bookmark_model_->RemoveAllUserBookmarks(FROM_HERE);
  EXPECT_TRUE(HasItem(kToolsMenuAddToBookmarks, /*enabled=*/YES));
  EXPECT_FALSE(HasItem(kToolsMenuEditBookmark, /*enabled=*/YES));
}

// Tests that when a URL is bookmarked in both local storage (`mobile_node()`)
// and account storage (`account_mobile_node()`), removing the local bookmark
// keeps 'Edit bookmark' enabled until the account bookmark is also removed.
TEST_F(OverflowMenuMediatorTest, TestBookmarksToolsMenuButtonsBothStorages) {
  const GURL bookmarkedURL("https://bookmarked.url");

  web_state_->SetCurrentURL(bookmarkedURL);
  SetUpActiveWebState();

  CreateMediator(/*incognito=*/NO);
  SetUpBookmarks();
  bookmark_model_->CreateAccountPermanentFolders();
  const bookmarks::BookmarkNode* localNode = bookmark_model_->AddURL(
      bookmark_model_->mobile_node(), 0,
      base::SysNSStringToUTF16(@"Test local bookmark"), bookmarkedURL);
  bookmark_model_->AddURL(bookmark_model_->account_mobile_node(), 0,
                          base::SysNSStringToUTF16(@"Test account bookmark"),
                          bookmarkedURL);
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  EXPECT_FALSE(HasItem(kToolsMenuAddToBookmarks, /*enabled=*/YES));
  EXPECT_TRUE(HasItem(kToolsMenuEditBookmark, /*enabled=*/YES));

  // Removing only the local bookmark should keep 'Edit bookmark' enabled
  // because the URL is still bookmarked in account storage.
  bookmark_model_->Remove(
      localNode, bookmarks::metrics::BookmarkEditSource::kOther, FROM_HERE);
  EXPECT_FALSE(HasItem(kToolsMenuAddToBookmarks, /*enabled=*/YES));
  EXPECT_TRUE(HasItem(kToolsMenuEditBookmark, /*enabled=*/YES));

  // Removing account permanent folders removes the remaining bookmark and
  // switches the button back to 'Add to Bookmarks'.
  bookmark_model_->RemoveAccountPermanentFolders();
  EXPECT_TRUE(HasItem(kToolsMenuAddToBookmarks, /*enabled=*/YES));
  EXPECT_FALSE(HasItem(kToolsMenuEditBookmark, /*enabled=*/YES));
}

// Tests that the bookmark button is disabled when EditBookmarksEnabled pref is
// changed to false.
TEST_F(OverflowMenuMediatorTest, TestDisableBookmarksButton) {
  const GURL url("https://chromium.test");
  web_state_->SetCurrentURL(url);
  SetUpActiveWebState();

  CreateMediator(/*incognito=*/NO);
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  EXPECT_TRUE(HasItem(kToolsMenuAddToBookmarks, /*enabled=*/YES));

  profilePrefs_->SetBoolean(bookmarks::prefs::kEditBookmarksEnabled, false);
  EXPECT_TRUE(HasItem(kToolsMenuAddToBookmarks, /*enabled=*/NO));
}

// Tests that WhatsNew destination was added to the OverflowMenuModel when
// What's New is enabled.
TEST_F(OverflowMenuMediatorTest, TestWhatsNewEnabled) {
  const GURL kUrl("https://chromium.test");
  web_state_->SetCurrentURL(kUrl);
  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();
  mediator_.webContentAreaOverlayPresenter = OverlayPresenter::FromBrowser(
      browser_.get(), OverlayModality::kWebContentArea);

  // Force model update.
  mediator_.model = model_;

  EXPECT_TRUE(HasItem(kToolsMenuWhatsNewId, /*enabled=*/YES));
}

// This tests that crbug.com/1404673 does not regress. It isn't perfect, as
// that bug was never reproduced, but it tests part of the issue.
TEST_F(OverflowMenuMediatorTest, TestOpenWhatsNewDoesntCrashWithNoTracker) {
  // Create Mediator and DO NOT set the Tracker on it.
  CreateMediator(/*incognito=*/NO);

  // Force model update.
  mediator_.model = model_;

  // Find the What's New destination.
  OverflowMenuDestination* whatsNewDestination;
  for (OverflowMenuDestination* destination in mediator_.model.destinations) {
    if (destination.accessibilityIdentifier == kToolsMenuWhatsNewId) {
      whatsNewDestination = destination;
      break;
    }
  }

  EXPECT_NSNE(nil, whatsNewDestination);

  // Call What's New Destination's handler, which should not crash.
  whatsNewDestination.handler();
}

// Tests that the Settings destination is badged with an error dot and
// positioned at at most overflow_menu::kNewDestinationsInsertionIndex when
// there is an eligible identity error that can be resolved from the Settings
// menu.
TEST_F(OverflowMenuMediatorTest, TestEligibleIdentityErrorWhenSyncOff) {
  CreateMediator(/*incognito=*/NO);

  // Inject eligible identity error in Sync Service.
  ON_CALL(sync_service_, GetUserActionableError())
      .WillByDefault(Return(kEligibleIdentityErrorWhenSyncOff));
  mediator_.syncService = &sync_service_;
  mediator_.model = model_;

  // Verify that the Settings destination is put at
  // the overflow_menu::kNewDestinationsInsertionIndex position and that it has
  // the error badge to indicate the error.
  OverflowMenuDestination* promotedDestination =
      mediator_.model
          .destinations[overflow_menu::kNewDestinationsInsertionIndex];
  EXPECT_NSEQ(kToolsMenuSettingsId,
              promotedDestination.accessibilityIdentifier);
  EXPECT_EQ(BadgeTypeError, promotedDestination.badge);
}

// Tests that there is no error badge displayed on the Settings destination when
// there is no eligible identity error. Sync is OFF.
TEST_F(OverflowMenuMediatorTest, TestNoEligibleIdentityErrorWhenSyncOff) {
  CreateMediator(/*incognito=*/NO);

  ON_CALL(sync_service_, GetUserActionableError())
      .WillByDefault(Return(kIneligibleIdentityErrorWhenSyncOff));
  mediator_.syncService = &sync_service_;
  mediator_.model = model_;

  // Verify that the Settings destination it still there and does not have the
  // error badge.
  OverflowMenuDestination* settingsDestination =
      GetDestination(kToolsMenuSettingsId);
  ASSERT_NE(nil, settingsDestination);
  EXPECT_EQ(BadgeTypeNone, settingsDestination.badge);
}

// Verifies that the Level Up walkthrough target item (Settings destination)
// exists in OverflowMenuMediator.
TEST_F(OverflowMenuMediatorTest, HasSettingsLevelUpDestination) {
  CreateMediator(/*incognito=*/NO);
  mediator_.model = model_;
  EXPECT_NE(GetDestination(kToolsMenuSettingsId), nil);
}

// Tests that there is an error badge on the Settings destination when there is
// an account error that will be indicated in the Settings menu. The account is
// signed.
TEST_F(OverflowMenuMediatorTest, TestSyncError) {
  CreateMediator(/*incognito=*/NO);

  // Inject Sync error in Sync Service.
  ON_CALL(sync_service_, GetUserActionableError())
      .WillByDefault(
          Return(syncer::SyncService::UserActionableError::kNeedsPassphrase));
  mediator_.syncService = &sync_service_;
  mediator_.model = model_;

  // Verify that the Settings destination is put at the front of the
  // destinations and that it has the red dot badge to indicate the error.
  OverflowMenuDestination* promotedDestination =
      mediator_.model
          .destinations[overflow_menu::kNewDestinationsInsertionIndex];
  EXPECT_NSEQ(kToolsMenuSettingsId,
              promotedDestination.accessibilityIdentifier);
  EXPECT_EQ(BadgeTypeError, promotedDestination.badge);
}

// Tests that there is an error badge on the Passwords destination when the
// Trusted Vault key for preferred data types is missing. The account is signed.
TEST_F(OverflowMenuMediatorTest,
       TestTrustedVaultKeyMissingForPreferredDataTypes) {
  CreateMediator(/*incognito=*/NO);

  // Mock IsTrustedVaultKeyRequiredForPreferredDataTypes to return true.
  ON_CALL(*(sync_service_.GetMockUserSettings()),
          IsTrustedVaultKeyRequiredForPreferredDataTypes())
      .WillByDefault(Return(true));
  mediator_.syncService = &sync_service_;
  mediator_.model = model_;

  // Verify that the Passwords destination has the red dot badge to indicate the
  // error.
  OverflowMenuDestination* passwordsDestination =
      GetDestination(kToolsMenuPasswordsId);
  ASSERT_NE(nil, passwordsDestination);
  EXPECT_EQ(BadgeTypeError, passwordsDestination.badge);
}

// Tests that there is no error badge on the Passwords destination when the
// Trusted Vault key for preferred data types is not missing. The account is
// signed.
TEST_F(OverflowMenuMediatorTest,
       TestNoErrorBadgeWhenTrustedVaultKeyIsNotMissingForPreferredDataTypes) {
  CreateMediator(/*incognito=*/NO);

  // Mock IsTrustedVaultKeyRequiredForPreferredDataTypes to return false.
  ON_CALL(*(sync_service_.GetMockUserSettings()),
          IsTrustedVaultKeyRequiredForPreferredDataTypes())
      .WillByDefault(Return(false));
  mediator_.syncService = &sync_service_;
  mediator_.model = model_;

  // Verify that the Passwords destination does not have the error badge.
  OverflowMenuDestination* passwordsDestination =
      GetDestination(kToolsMenuPasswordsId);
  ASSERT_NE(nil, passwordsDestination);
  EXPECT_EQ(BadgeTypeNone, passwordsDestination.badge);
}

// Tests that there is no error cue (red dot) displayed on the Settings
// destination when there is no identity error.
TEST_F(OverflowMenuMediatorTest, TestNoIdentityError) {
  CreateMediator(/*incognito=*/NO);

  ON_CALL(sync_service_, GetUserActionableError())
      .WillByDefault(Return(syncer::SyncService::UserActionableError::kNone));
  mediator_.syncService = &sync_service_;
  mediator_.model = model_;

  // Verify that the Settings destination it still there and does not have the
  // error badge.
  OverflowMenuDestination* settingsDestination =
      GetDestination(kToolsMenuSettingsId);
  ASSERT_NE(nil, settingsDestination);
  EXPECT_EQ(BadgeTypeNone, settingsDestination.badge);
}

// Tests that the Settings destination that has an error cue has predence over
// the promoted What's New destination.
TEST_F(OverflowMenuMediatorTest, TestIdentityErrorWithWhatsNewPromo) {
  const GURL kUrl("https://chromium.test");
  web_state_->SetCurrentURL(kUrl);
  CreateMediator(/*incognito=*/NO);
  // Show the new label badge for What's New.
  ON_CALL(tracker_, ShouldTriggerHelpUI(testing::Ref(
                        feature_engagement::kIPHWhatsNewUpdatedFeature)))
      .WillByDefault(testing::Return(true));
  mediator_.engagementTracker = &tracker_;
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();
  mediator_.webContentAreaOverlayPresenter = OverlayPresenter::FromBrowser(
      browser_.get(), OverlayModality::kWebContentArea);

  ON_CALL(sync_service_, GetUserActionableError())
      .WillByDefault(
          Return(syncer::SyncService::UserActionableError::kNeedsPassphrase));
  mediator_.syncService = &sync_service_;

  mediator_.model = model_;

  // Verify that the Settings destination is put at the front of the
  // destinations and that What's New is put at the second place.
  EXPECT_NSEQ(kToolsMenuSettingsId,
              mediator_.model
                  .destinations[overflow_menu::kNewDestinationsInsertionIndex]
                  .accessibilityIdentifier);
  EXPECT_NSEQ(
      kToolsMenuWhatsNewId,
      mediator_.model
          .destinations[overflow_menu::kNewDestinationsInsertionIndex + 1]
          .accessibilityIdentifier);
}

// Tests that there is blue dot displayed on the Settings destination when there
// is no identity error.
TEST_F(OverflowMenuMediatorTest, TestSettingsBlueDotBadge) {
  CreateMediator(/*incognito=*/NO);

  ON_CALL(sync_service_, GetUserActionableError())
      .WillByDefault(Return(syncer::SyncService::UserActionableError::kNone));
  mediator_.syncService = &sync_service_;
  mediator_.hasSettingsBlueDot = YES;
  mediator_.model = model_;

  // Verify that the Settings destination is there and has the promo badge.
  OverflowMenuDestination* promotedDestination =
      mediator_.model
          .destinations[overflow_menu::kNewDestinationsInsertionIndex];
  EXPECT_NSEQ(kToolsMenuSettingsId,
              promotedDestination.accessibilityIdentifier);
  EXPECT_EQ(BadgeTypePromo, promotedDestination.badge);
}

// Tests that the destinations are still promoted when there is no usage
// history ranking.
TEST_F(OverflowMenuMediatorTest,
       TestPromotedDestinationsWhenNoHistoryUsageRanking) {
  CreateMediator(/*incognito=*/NO);
  // Show the new label badge for What's New.
  ON_CALL(tracker_, ShouldTriggerHelpUI(testing::Ref(
                        feature_engagement::kIPHWhatsNewUpdatedFeature)))
      .WillByDefault(testing::Return(true));
  mediator_.engagementTracker = &tracker_;
  ON_CALL(sync_service_, GetUserActionableError())
      .WillByDefault(
          Return(syncer::SyncService::UserActionableError::kNeedsPassphrase));
  mediator_.syncService = &sync_service_;
  mediator_.model = model_;

  // Verify the destinations to be promoted are put in the right rank and have
  // the right badge.
  EXPECT_NSEQ(kToolsMenuSettingsId,
              mediator_.model
                  .destinations[overflow_menu::kNewDestinationsInsertionIndex]
                  .accessibilityIdentifier);
  EXPECT_EQ(BadgeTypeError,
            mediator_.model
                .destinations[overflow_menu::kNewDestinationsInsertionIndex]
                .badge);
  EXPECT_NSEQ(
      kToolsMenuWhatsNewId,
      mediator_.model
          .destinations[overflow_menu::kNewDestinationsInsertionIndex + 1]
          .accessibilityIdentifier);
  EXPECT_EQ(BadgeTypeNew,
            mediator_.model
                .destinations[overflow_menu::kNewDestinationsInsertionIndex + 1]
                .badge);
  EXPECT_EQ(8U, [mediator_.model.destinations count]);
}

// Tests that the actions have the correct longpress items set.
TEST_F(OverflowMenuMediatorTest, ActionLongpressItems) {
  CreateMediator(/*incognito=*/NO);

  mediator_.model = model_;

  // The 1st action group should contain modifiable actions with 2 longpress
  // items. All other action groups should contain un-modifiable actions with no
  // longpress items.
  for (NSUInteger index = 0; index < mediator_.model.actionGroups.count;
       index++) {
    OverflowMenuActionGroup* actionGroup = mediator_.model.actionGroups[index];
    for (OverflowMenuAction* action in actionGroup.actions) {
      if (index == 1) {
        EXPECT_EQ(action.longPressItems.count, 2ul);
      } else {
        EXPECT_EQ(action.longPressItems.count, 0ul);
      }
    }
  }
}

// Tests that the destinations have the correct longpress items set.
TEST_F(OverflowMenuMediatorTest, DestinationLongpressItems) {
  CreateMediator(/*incognito=*/NO);

  mediator_.model = model_;

  // The 1st action group should contain modifiable actions with 2 longpress
  // items. Settings and Site Info are exceptions, as they are not hideable, so
  // they shold only have one longpress item
  for (OverflowMenuDestination* destination in mediator_.model.destinations) {
    overflow_menu::Destination destinationType =
        static_cast<overflow_menu::Destination>(destination.destination);
    if (destinationType == overflow_menu::Destination::Settings ||
        destinationType == overflow_menu::Destination::SiteInfo) {
      EXPECT_EQ(destination.longPressItems.count, 1ul);
      continue;
    }
    EXPECT_EQ(destination.longPressItems.count, 2ul);
  }
}

// Tests that when a destination becomes hidden during customization, the
// corresponding action gains a subtitle and a highlight.
TEST_F(OverflowMenuMediatorTest, DestinationHideShowsActionSubtitle) {
  CreateMediator(/*incognito=*/NO);

  mediator_.model = model_;

  // Start customization sessions.
  DestinationCustomizationModel* destinationModel =
      orderer_.destinationCustomizationModel;
  ActionCustomizationModel* actionModel = orderer_.actionCustomizationModel;

  // Find destination in customization model.
  OverflowMenuDestination* bookmarksDestination;
  for (OverflowMenuDestination* destination in destinationModel
           .shownDestinations) {
    if (destination.accessibilityIdentifier == kToolsMenuBookmarksId) {
      bookmarksDestination = destination;
      break;
    }
  }
  bookmarksDestination.shown = NO;

  // Find corresponding action.
  OverflowMenuAction* addToBookmarksAction;
  for (OverflowMenuAction* action in actionModel.shownActions) {
    if (action.accessibilityIdentifier == kToolsMenuAddToBookmarks) {
      addToBookmarksAction = action;
      break;
    }
  }

  // Make sure that the corresponding action has a subtitle.
  EXPECT_NE(addToBookmarksAction, nil);
  EXPECT_TRUE(addToBookmarksAction.highlighted);
  EXPECT_NE(addToBookmarksAction.subtitle, nil);
}

// Tests that when the the right metric is recorder when the Password Manager
// item is tapped.
TEST_F(OverflowMenuMediatorTest, OpenPasswordsMetricLogged) {
  CreateMediator(/*incognito=*/NO);

  mediator_.model = model_;

  // Find the Password Manager destination.
  OverflowMenuDestination* passwordsDestination;
  for (OverflowMenuDestination* destination in mediator_.model.destinations) {
    if (destination.accessibilityIdentifier == kToolsMenuPasswordsId) {
      passwordsDestination = destination;
      break;
    }
  }
  EXPECT_NSNE(nil, passwordsDestination);

  base::HistogramTester histogram_tester;

  // Verify that bucker count is zero.
  histogram_tester.ExpectBucketCount(
      "PasswordManager.ManagePasswordsReferrer",
      password_manager::ManagePasswordsReferrer::kChromeMenuItem, 0);

  // Call Password Manager destination's handler.
  passwordsDestination.handler();

  // Bucket count should now be one.
  histogram_tester.ExpectBucketCount(
      "PasswordManager.ManagePasswordsReferrer",
      password_manager::ManagePasswordsReferrer::kChromeMenuItem, 1);
}

// Tests that items are disabled in RM
TEST_F(OverflowMenuMediatorTest, TestReadingModeMenu) {
  const GURL kUrl("https://chromium.test");
  web_state_->SetCurrentURL(kUrl);
  // Enable FontSize entry
  web_state_->SetWebFramesManager(
      FontSizeJavaScriptFeature::GetInstance()->GetSupportedContentWorld(),
      std::make_unique<web::FakeWebFramesManager>());
  FontSizeTabHelper::CreateForWebState(
      browser_->GetWebStateList()->GetWebStateAt(0));

  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  SetUpReadingMode(/*active*/ true);
  mediator_.webStateList = browser_->GetWebStateList();
  mediator_.webContentAreaOverlayPresenter = OverlayPresenter::FromBrowser(
      browser_.get(), OverlayModality::kWebContentArea);

  // Force model update.
  mediator_.model = model_;
  ASSERT_TRUE(HasItem(kToolsMenuReadLater, /*enabled=*/YES));
  ASSERT_TRUE(HasItem(kToolsMenuTextZoom, /*enabled=*/YES));
  ASSERT_TRUE(HasItem(kToolsMenuRequestDesktopId, /*enabled=*/YES));
  ASSERT_TRUE(HasItem(kToolsMenuAddToBookmarks, /*enabled=*/YES));
  ASSERT_TRUE(HasItem(kToolsMenuReadingListId, /*enabled=*/YES));

  // Fake a navigationFinished to force the popup menu items to update.
  // This will clear RM and reenable the item.
  web::FakeNavigationContext context;
  web_state_->OnNavigationFinished(&context);
  web_state_->SetCurrentURL(kUrl);
  ASSERT_TRUE(HasItem(kToolsMenuReadLater, /*enabled=*/YES));
  ASSERT_TRUE(HasItem(kToolsMenuTextZoom, /*enabled=*/YES));
  ASSERT_TRUE(HasItem(kToolsMenuRequestDesktopId, /*enabled=*/YES));
  ASSERT_TRUE(HasItem(kToolsMenuAddToBookmarks, /*enabled=*/YES));
  ASSERT_TRUE(HasItem(kToolsMenuReadingListId, /*enabled=*/YES));
}

// Tests that the Customize Home Page item is shown on the NTP when the
// kOverflowMenuHomeCustomizationEntrypoint feature is enabled.
TEST_F(OverflowMenuMediatorTest, TestCustomizeHomePageShownOnNTP) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kChromeNextIa, kOverflowMenuNTPRefactor,
                            kOverflowMenuHomeCustomizationEntrypoint},
      /*disabled_features=*/{});

  navigation_item_->SetURL(GURL("chrome://newtab"));

  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  EXPECT_TRUE(HasItem(kToolsMenuCustomizeHomePageId, /*enabled=*/YES));
}

// Tests that the Customize Home Page item has a preview image.
TEST_F(OverflowMenuMediatorTest, TestCustomizeHomePageHasPreviewImage) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kChromeNextIa, kOverflowMenuNTPRefactor,
                            kOverflowMenuHomeCustomizationEntrypoint},
      /*disabled_features=*/{});

  navigation_item_->SetURL(GURL("chrome://newtab"));

  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();
  mediator_.backgroundCustomizationService =
      HomeBackgroundCustomizationServiceFactory::GetForProfile(
          personal_profile_);

  // Force model update.
  mediator_.model = model_;

  OverflowMenuAction* customizeAction = nil;
  for (OverflowMenuActionGroup* group in mediator_.model.actionGroups) {
    for (OverflowMenuAction* action in group.actions) {
      if ([action.accessibilityIdentifier
              isEqualToString:kToolsMenuCustomizeHomePageId]) {
        customizeAction = action;
        break;
      }
    }
  }

  ASSERT_NE(nil, customizeAction);
  EXPECT_NE(nil, customizeAction.previewImage);
  EXPECT_NE(nil, customizeAction.fallbackPreviewImage);
}

// Tests that the Customize Home Page item has a fallback preview image when the
// custom background has a value but cache is empty.
TEST_F(OverflowMenuMediatorTest,
       TestCustomizeHomePageHasPreviewImageWithCustomBackgroundFallback) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kChromeNextIa, kOverflowMenuNTPRefactor,
                            kOverflowMenuHomeCustomizationEntrypoint},
      /*disabled_features=*/{});

  navigation_item_->SetURL(GURL("chrome://newtab"));

  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();

  HomeBackgroundCustomizationService* backgroundCustomizationService =
      HomeBackgroundCustomizationServiceFactory::GetForProfile(
          personal_profile_);
  backgroundCustomizationService->SetCurrentBackground(
      GURL("https://example.com/bg.jpg"), GURL("https://example.com/thumb.jpg"),
      "attribution1", "attribution2", GURL("https://example.com/action"),
      "collection");

  mediator_.backgroundCustomizationService = backgroundCustomizationService;
  mediator_.userUploadedImageManager =
      UserUploadedImageManagerFactory::GetForProfile(personal_profile_);
  image_fetcher::MockImageFetcher mockImageFetcher;
  EXPECT_CALL(mockImageFetcher, FetchImageAndData_(_, _, _, _))
      .Times(testing::AtLeast(1))
      .WillRepeatedly(
          [](const GURL& image_url,
             image_fetcher::ImageDataFetcherCallback* image_data_callback,
             image_fetcher::ImageFetcherCallback* image_callback,
             image_fetcher::ImageFetcherParams params) {
            std::move(*image_callback)
                .Run(gfx::Image(), image_fetcher::RequestMetadata());
          });
  mediator_.imageFetcher = &mockImageFetcher;

  // Force model update.
  mediator_.model = model_;

  OverflowMenuAction* customizeAction = nil;
  for (OverflowMenuActionGroup* group in mediator_.model.actionGroups) {
    for (OverflowMenuAction* action in group.actions) {
      if ([action.accessibilityIdentifier
              isEqualToString:kToolsMenuCustomizeHomePageId]) {
        customizeAction = action;
        break;
      }
    }
  }

  ASSERT_NE(nil, customizeAction);
  EXPECT_EQ(nil, customizeAction.previewImage);
}

// Tests that the Customize Home Page item is NOT shown on a regular web page
// even when the kOverflowMenuHomeCustomizationEntrypoint feature is enabled.
TEST_F(OverflowMenuMediatorTest, TestCustomizeHomePageNotShownOnWebPage) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kChromeNextIa, kOverflowMenuNTPRefactor,
                            kOverflowMenuHomeCustomizationEntrypoint},
      /*disabled_features=*/{});

  navigation_item_->SetURL(GURL("https://chromium.org"));

  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  EXPECT_FALSE(HasItem(kToolsMenuCustomizeHomePageId, /*enabled=*/YES));
}

// Tests that the Customize Home Page item is NOT shown on an incognito NTP.
TEST_F(OverflowMenuMediatorTest, TestCustomizeHomePageNotShownInIncognito) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kChromeNextIa, kOverflowMenuNTPRefactor,
                            kOverflowMenuHomeCustomizationEntrypoint},
      /*disabled_features=*/{});

  navigation_item_->SetURL(GURL("chrome://newtab"));

  CreateMediator(/*incognito=*/YES);
  SetUpActiveWebState();
  mediator_.webStateList = browser_->GetWebStateList();

  // Force model update.
  mediator_.model = model_;

  EXPECT_FALSE(HasItem(kToolsMenuCustomizeHomePageId, /*enabled=*/YES));
}

// Tests that startAskGemini triggers the generalized Gemini entry flow command.
TEST_F(OverflowMenuMediatorTest,
       TestStartAskGeminiTriggersGeneralizedEntryFlow) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu, kGeneralizedGeminiEntryFlow},
      /*disabled_features=*/{});

  CreateMediator(/*incognito=*/NO);
  id mockGeminiHandler = OCMProtocolMock(@protocol(GeminiCommands));
  id mockPopupMenuHandler = OCMProtocolMock(@protocol(PopupMenuCommands));
  mediator_.geminiHandler = mockGeminiHandler;
  mediator_.popupMenuHandler = mockPopupMenuHandler;

  OCMExpect([mockPopupMenuHandler
      dismissPopupMenuAnimated:YES
                    completion:[OCMArg checkWithBlock:^BOOL(
                                           ProceduralBlock completion) {
                      if (completion) {
                        completion();
                      }
                      return YES;
                    }]]);
  OCMExpect([mockGeminiHandler
      startGeminiEntryFlowWithStartupState:[OCMArg checkWithBlock:^BOOL(
                                                       GeminiStartupState*
                                                           state) {
        return state.entryPoint == gemini::EntryPoint::OverflowMenu;
      }]
                        baseViewController:baseViewController_
                  showSnackbarOnCompletion:YES
                                completion:nil]);

  [mediator_ startAskGemini];

  [mockPopupMenuHandler verify];
  [mockGeminiHandler verify];
}

// Test that the identity action displays the AI tier ring and Google
// membership accessibility label when the user is signed in, eligible for AI
// subscription, and has no account error, and updates when the tier or sync
// error state changes.
TEST_F(OverflowMenuMediatorTest,
       TestIdentityActionShowsAITierRingWhenEligibleAndNoError) {
  base::test::ScopedFeatureList scoped_feature_list(
      {kAiSubscriptionAvatarRingFollowupIOS, kAiSubscriptionAvatarRingIOS});

  personal_profile_->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);
  SignInPrimaryAccountWithSupervisionStatus(/*is_supervised=*/false);

  syncer::TestSyncService* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(personal_profile_));
  sync_service->SetSignedIn(signin::ConsentLevel::kSignin);

  CreateMediator(/*incognito=*/NO);
  mediator_.syncService = sync_service;
  mediator_.authenticationService =
      AuthenticationServiceFactory::GetForProfile(personal_profile_);
  mediator_.subscriptionEligibilityService =
      SubscriptionEligibilityServiceFactory::GetForProfile(personal_profile_);
  mediator_.model = model_;

  OverflowMenuAction* identity_action = GetAction(kToolsMenuIdentityId);
  ASSERT_NE(nil, identity_action);
  EXPECT_TRUE(identity_action.showsAITierRing);
  const FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  NSString* expected_label = l10n_util::GetNSStringF(
      IDS_IOS_ACCOUNT_TABLE_VIEW_ITEM_WITH_NAME_AND_EMAIL_GOOGLE_MEMBERSHIP,
      base::SysNSStringToUTF16(identity.userFullName),
      base::SysNSStringToUTF16(identity.userEmail));
  EXPECT_NSEQ(expected_label, identity_action.customAccessibilityLabel);

  // Updating the AI subscription tier to 0 should remove the ring and custom
  // accessibility label.
  personal_profile_->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 0);
  EXPECT_FALSE(identity_action.showsAITierRing);
  EXPECT_NSEQ(nil, identity_action.customAccessibilityLabel);

  // Updating the AI subscription tier back to 1 should restore the ring and
  // custom accessibility label.
  personal_profile_->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);
  EXPECT_TRUE(identity_action.showsAITierRing);
  EXPECT_NSEQ(expected_label, identity_action.customAccessibilityLabel);

  // Introducing a sync error should remove the ring and custom accessibility
  // label.
  sync_service->SetPersistentAuthError();
  sync_service->FireStateChanged();
  EXPECT_FALSE(identity_action.showsAITierRing);
  EXPECT_NSEQ(nil, identity_action.customAccessibilityLabel);

  // Resolving the sync error should restore the ring and custom accessibility
  // label.
  sync_service->ClearAuthError();
  sync_service->FireStateChanged();
  EXPECT_TRUE(identity_action.showsAITierRing);
  EXPECT_NSEQ(expected_label, identity_action.customAccessibilityLabel);
}

// Tests that `ShouldTriggerHelpUI()` for `kIPHBadgedReaderModeFeature` is not
// called when Reader mode is disabled for the current page (such as a non-HTML
// page).
TEST_F(OverflowMenuMediatorTest,
       TestBadgedReaderModeNotTriggeredWhenReaderModeDisabled) {
  // Simulate the current page not being an HTML page.
  web_state_->SetCurrentURL(GURL("https://chromium.test"));
  web_state_->SetContentIsHTML(false);

  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  SetUpReadingMode(/*active=*/false);
  mediator_.webStateList = browser_->GetWebStateList();
  // Expect the Reader mode IPH to never be queried.
  EXPECT_CALL(tracker_, ShouldTriggerHelpUI(_)).WillRepeatedly(Return(false));
  EXPECT_CALL(tracker_, ShouldTriggerHelpUI(testing::Ref(
                            feature_engagement::kIPHBadgedReaderModeFeature)))
      .Times(0);
  mediator_.engagementTracker = &tracker_;

  // Simulate the overflow menu being opened, which populates the model.
  mediator_.model = model_;

  OverflowMenuAction* reader_mode_action = GetAction(kToolsMenuReaderMode);
  ASSERT_NE(nil, reader_mode_action);
  EXPECT_FALSE(reader_mode_action.enabled);
  EXPECT_FALSE(reader_mode_action.displayNewLabelIcon);
}

// Tests that the Reader mode action displays the "New" badge and calls
// `Dismissed()` for `kIPHBadgedReaderModeFeature` when Reader mode is enabled
// for the current page and `ShouldTriggerHelpUI()` returns `true`.
TEST_F(OverflowMenuMediatorTest,
       TestBadgedReaderModeTriggeredAndDismissedWhenReaderModeEnabled) {
  // Simulate the current page being an HTML page.
  web_state_->SetCurrentURL(GURL("https://chromium.test"));
  web_state_->SetContentIsHTML(true);

  CreateMediator(/*incognito=*/NO);
  SetUpActiveWebState();
  SetUpReadingMode(/*active=*/false);
  mediator_.webStateList = browser_->GetWebStateList();
  // Expect the Reader mode IPH to be triggered once and then dismissed.
  EXPECT_CALL(tracker_, ShouldTriggerHelpUI(_)).WillRepeatedly(Return(false));
  EXPECT_CALL(tracker_, ShouldTriggerHelpUI(testing::Ref(
                            feature_engagement::kIPHBadgedReaderModeFeature)))
      .WillOnce(Return(true));
  EXPECT_CALL(
      tracker_,
      Dismissed(testing::Ref(feature_engagement::kIPHBadgedReaderModeFeature)))
      .Times(1);
  mediator_.engagementTracker = &tracker_;

  // Simulate the overflow menu being opened, which populates the model.
  mediator_.model = model_;

  OverflowMenuAction* reader_mode_action = GetAction(kToolsMenuReaderMode);
  ASSERT_NE(nil, reader_mode_action);
  EXPECT_TRUE(reader_mode_action.enabled);
  EXPECT_TRUE(reader_mode_action.displayNewLabelIcon);
}

// Tests that reload and stop actions in the overflow menu are disabled while
// the active tab is `kActorControlled`, and update live across
// `kUserControlled` and `kInactive` transitions while the menu remains open.
TEST_F(OverflowMenuMediatorTest, TestReloadAndStopDisabledWhenActorControlled) {
  SetUpActiveWebState();
  WebNavigationBrowserAgent::CreateForBrowser(browser_.get());
  ActorTabHelper::CreateForWebState(web_state_);
  ActorTabHelper* actor_tab_helper = ActorTabHelper::FromWebState(web_state_);
  ASSERT_NE(nullptr, actor_tab_helper);

  // Force compact width so the reload/stop action appears in the overflow menu.
  baseViewController_.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassCompact;
  baseViewController_.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;

  web_state_->SetLoading(false);
  CreateMediator(/*incognito=*/NO);
  mediator_.webStateList = browser_->GetWebStateList();
  mediator_.navigationAgent =
      WebNavigationBrowserAgent::FromBrowser(browser_.get());
  mediator_.model = model_;

  OverflowMenuAction* reload_action = GetAction(kToolsMenuReload);
  ASSERT_NE(nil, reload_action);
  EXPECT_TRUE(reload_action.enabled);

  // Entering `kActorControlled` disables the reload action live.
  actor_tab_helper->SetControlState(actor::ActorControlState::kActorControlled);
  EXPECT_FALSE(reload_action.enabled);

  // Starting a page load while `kActorControlled` shows a disabled stop action.
  web_state_->SetLoading(true);
  OverflowMenuAction* stop_action = GetAction(kToolsMenuStop);
  ASSERT_NE(nil, stop_action);
  EXPECT_FALSE(stop_action.enabled);

  // Pausing (`kUserControlled`) re-enables the stop action live.
  actor_tab_helper->SetControlState(actor::ActorControlState::kUserControlled);
  EXPECT_TRUE(stop_action.enabled);

  // Finishing load while `kUserControlled` shows an enabled reload action.
  web_state_->SetLoading(false);
  reload_action = GetAction(kToolsMenuReload);
  ASSERT_NE(nil, reload_action);
  EXPECT_TRUE(reload_action.enabled);

  // Resuming actuation disables reload again, and `kInactive` restores it.
  actor_tab_helper->SetControlState(actor::ActorControlState::kActorControlled);
  EXPECT_FALSE(reload_action.enabled);

  actor_tab_helper->SetControlState(actor::ActorControlState::kInactive);
  EXPECT_TRUE(reload_action.enabled);
}

// Tests that the Enterprise managed footer does not retain the mediator and
// its handler is a no-op both after `-disconnect` and after deallocation.
TEST_F(OverflowMenuMediatorTest, TestEnterpriseFooterDisconnectAndDealloc) {
  FakeSystemIdentity* fake_system_identity =
      [FakeSystemIdentity fakeManagedIdentity];
  TestProfileIOS* managed_profile =
      AddManagedProfileWithBuilder(profile_manager_, fake_system_identity);
  AuthenticationService* authentication_service =
      AuthenticationServiceFactory::GetForProfile(managed_profile);
  ASSERT_TRUE(authentication_service->HasPrimaryIdentityManaged());

  id mock_scene_handler = OCMStrictProtocolMock(@protocol(SceneCommands));
  id mock_popup_menu_handler =
      OCMStrictProtocolMock(@protocol(PopupMenuCommands));

  __weak OverflowMenuMediator* weak_mediator = nil;
  OverflowMenuFooter* footer = nil;
  @autoreleasepool {
    CreateMediator(/*incognito=*/NO);
    weak_mediator = mediator_;
    mediator_.authenticationService = authentication_service;
    mediator_.sceneHandler = mock_scene_handler;
    mediator_.popupMenuHandler = mock_popup_menu_handler;
    mediator_.model = model_;

    footer = GetFooter(kTextMenuEnterpriseInfo);
    ASSERT_NE(nil, footer);

    [mediator_ disconnect];
    footer.handler();
    mediator_ = nil;
  }
  EXPECT_EQ(nil, weak_mediator);

  footer.handler();
  [mock_scene_handler verify];
  [mock_popup_menu_handler verify];
}

// Tests that the Family Link managed footer does not retain the mediator and
// its handler is a no-op both after `-disconnect` and after deallocation.
TEST_F(OverflowMenuMediatorTest, TestFamilyLinkFooterDisconnectAndDealloc) {
  SignInPrimaryAccountWithSupervisionStatus(/*is_supervised=*/true);
  SetUpActiveWebState();

  id mock_scene_handler = OCMStrictProtocolMock(@protocol(SceneCommands));
  id mock_popup_menu_handler =
      OCMStrictProtocolMock(@protocol(PopupMenuCommands));

  __weak OverflowMenuMediator* weak_mediator = nil;
  OverflowMenuFooter* footer = nil;
  @autoreleasepool {
    CreateMediator(/*incognito=*/NO);
    weak_mediator = mediator_;
    mediator_.webStateList = browser_->GetWebStateList();
    mediator_.sceneHandler = mock_scene_handler;
    mediator_.popupMenuHandler = mock_popup_menu_handler;
    mediator_.model = model_;

    footer = GetFooter(kTextMenuFamilyLinkInfo);
    ASSERT_NE(nil, footer);

    [mediator_ disconnect];
    footer.handler();
    mediator_ = nil;
  }
  EXPECT_EQ(nil, weak_mediator);

  footer.handler();
  [mock_scene_handler verify];
  [mock_popup_menu_handler verify];
}

// Tests that invoking the Reload action handler after `-disconnect` is a no-op
// and does not crash.
TEST_F(OverflowMenuMediatorTest, TestReloadHandlerAfterDisconnectDoesNotCrash) {
  SetUpActiveWebState();
  WebNavigationBrowserAgent::CreateForBrowser(browser_.get());

  // Force compact width so the reload action appears in the overflow menu.
  baseViewController_.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassCompact;
  baseViewController_.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;

  web_state_->SetLoading(false);
  CreateMediator(/*incognito=*/NO);
  id mock_popup_menu_handler =
      OCMStrictProtocolMock(@protocol(PopupMenuCommands));
  mediator_.popupMenuHandler = mock_popup_menu_handler;
  mediator_.webStateList = browser_->GetWebStateList();
  mediator_.navigationAgent =
      WebNavigationBrowserAgent::FromBrowser(browser_.get());
  mediator_.model = model_;

  OverflowMenuAction* reload_action = GetAction(kToolsMenuReload);
  ASSERT_NE(nil, reload_action);

  [mediator_ disconnect];

  reload_action.handler();
  [mock_popup_menu_handler verify];
}

// Tests that trait change registrations are unregistered on
// `baseViewController` reassignment and `-disconnect`, and that `-disconnect`
// clears C++ service pointers while preserving `baseViewController` and command
// handlers read after `-dismissMenu`.
TEST_F(OverflowMenuMediatorTest, TestDisconnectCleanup) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kChromeNextIa, kOverflowMenuNTPRefactor,
                            kOverflowMenuHomeCustomizationEntrypoint},
      /*disabled_features=*/{});

  TraitTrackingViewController* first_vc =
      [[TraitTrackingViewController alloc] init];
  TraitTrackingViewController* second_vc =
      [[TraitTrackingViewController alloc] init];
  image_fetcher::MockImageFetcher mock_image_fetcher;
  id mock_scene_handler = OCMProtocolMock(@protocol(SceneCommands));

  CreateMediator(/*incognito=*/NO);
  mediator_.backgroundCustomizationService =
      HomeBackgroundCustomizationServiceFactory::GetForProfile(
          personal_profile_);
  mediator_.userUploadedImageManager =
      UserUploadedImageManagerFactory::GetForProfile(personal_profile_);
  mediator_.imageFetcher = &mock_image_fetcher;
  mediator_.sceneHandler = mock_scene_handler;

  ASSERT_NE(nullptr, mediator_.backgroundCustomizationService);
  ASSERT_NE(nullptr, mediator_.userUploadedImageManager);
  ASSERT_NE(nullptr, mediator_.imageFetcher);
  ASSERT_NE(nullptr, mediator_.identityAvatarProvider);

  mediator_.baseViewController = first_vc;
  EXPECT_EQ(1, first_vc.registerCount);
  EXPECT_EQ(1u, first_vc.activeRegistrations.count);

  mediator_.baseViewController = second_vc;
  EXPECT_EQ(1, first_vc.unregisterCount);
  EXPECT_EQ(0u, first_vc.activeRegistrations.count);
  EXPECT_EQ(1, second_vc.registerCount);
  EXPECT_EQ(1u, second_vc.activeRegistrations.count);

  [mediator_ disconnect];
  EXPECT_EQ(1, second_vc.unregisterCount);
  EXPECT_EQ(0u, second_vc.activeRegistrations.count);
  EXPECT_EQ(nullptr, mediator_.backgroundCustomizationService);
  EXPECT_EQ(nullptr, mediator_.userUploadedImageManager);
  EXPECT_EQ(nullptr, mediator_.imageFetcher);
  EXPECT_EQ(nullptr, mediator_.identityAvatarProvider);
  EXPECT_EQ(second_vc, mediator_.baseViewController);
  EXPECT_EQ(mock_scene_handler, mediator_.sceneHandler);

  // Calling `-disconnect` again does not unregister twice.
  [mediator_ disconnect];
  EXPECT_EQ(1, second_vc.unregisterCount);
}

// Tests that only the destination default browser promo is shown when the
// destination promo type is enabled, and that the promo is dismissed once.
TEST_F(OverflowMenuMediatorTest, DefaultBrowserPromoShowsOnlyDestination) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kDefaultBrowserPromoOverflowMenu,
      {{kDefaultBrowserPromoOverflowMenuTypeParam, "0"}});
  ClearDefaultBrowserPromoData();
  EXPECT_CALL(tracker_, ShouldTriggerHelpUI(_)).WillRepeatedly(Return(true));
  EXPECT_CALL(tracker_, Dismissed(_)).Times(testing::AnyNumber());
  EXPECT_CALL(
      tracker_,
      Dismissed(testing::Ref(
          feature_engagement::
              kIPHiOSPromoOverflowMenuDestinationDefaultBrowserFeature)))
      .Times(1);

  CreateMediator(/*incognito=*/NO);
  mediator_.engagementTracker = &tracker_;
  mediator_.model = model_;

  EXPECT_NE(nil, GetDestination(kToolsMenuDefaultBrowserId));
  EXPECT_EQ(nil, GetAction(kToolsMenuDefaultBrowserId));

  // Disconnects while `kDefaultBrowserPromoOverflowMenu` is still enabled, as
  // dismissing the promo requires the feature.
  [mediator_ disconnect];
}

// Tests that only the shortcut default browser promo is shown when the
// shortcuts promo type is enabled, and that the promo is dismissed once.
TEST_F(OverflowMenuMediatorTest, DefaultBrowserPromoShowsOnlyShortcut) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kDefaultBrowserPromoOverflowMenu,
      {{kDefaultBrowserPromoOverflowMenuTypeParam, "1"}});
  ClearDefaultBrowserPromoData();
  EXPECT_CALL(tracker_, ShouldTriggerHelpUI(_)).WillRepeatedly(Return(true));
  EXPECT_CALL(tracker_, Dismissed(_)).Times(testing::AnyNumber());
  EXPECT_CALL(tracker_,
              Dismissed(testing::Ref(
                  feature_engagement::
                      kIPHiOSPromoOverflowMenuShortcutsDefaultBrowserFeature)))
      .Times(1);

  CreateMediator(/*incognito=*/NO);
  mediator_.engagementTracker = &tracker_;
  mediator_.model = model_;

  EXPECT_NE(nil, GetAction(kToolsMenuDefaultBrowserId));
  EXPECT_EQ(nil, GetDestination(kToolsMenuDefaultBrowserId));

  // Disconnects while `kDefaultBrowserPromoOverflowMenu` is still enabled, as
  // dismissing the promo requires the feature.
  [mediator_ disconnect];
}

// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/home_customization/coordinator/home_customization_coordinator.h"

#import <PhotosUI/PhotosUI.h>

#import "base/apple/foundation_util.h"
#import "base/functional/callback_helpers.h"
#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/segmentation_platform/embedder/home_modules/tips_manager/signal_constants.h"
#import "components/sync/base/features.h"
#import "components/sync/test/fake_sync_change_processor.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_visibility_browser_agent.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/home_customization/coordinator/home_customization_background_photo_picker_coordinator.h"
#import "ios/chrome/browser/home_customization/coordinator/home_customization_coordinator+Testing.h"
#import "ios/chrome/browser/home_customization/coordinator/home_customization_delegate.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service_factory.h"
#import "ios/chrome/browser/home_customization/model/home_customization_seed_colors.h"
#import "ios/chrome/browser/home_customization/model/theme_syncable_service_ios.h"
#import "ios/chrome/browser/home_customization/ui/home_customization_background_photo_framing_view_controller.h"
#import "ios/chrome/browser/home_customization/ui/home_customization_background_picker_presentation_delegate.h"
#import "ios/chrome/browser/home_customization/ui/home_customization_main_view_controller.h"
#import "ios/chrome/browser/home_customization/utils/home_customization_constants.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_feature.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios_factory.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_variations_service.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "ui/gfx/image/image.h"
#import "ui/gfx/image/image_unittest_util.h"

// Tests for the Home Customization coordinator.
class HomeCustomizationCoordinatorUnitTest : public PlatformTest {
 public:
  void SetUp() override {
    scoped_feature_list_.InitAndEnableFeature(syncer::kSyncThemesIos);
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<
                testing::NiceMock<feature_engagement::test::MockTracker>>));
    builder.AddTestingFactory(TipsManagerIOSFactory::GetInstance(),
                              TipsManagerIOSFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    DiscoverFeedVisibilityBrowserAgent::CreateForBrowser(browser_.get());
    base_view_controller_ = [[UIViewController alloc] init];

    mock_snackbar_commands_handler_ =
        OCMStrictProtocolMock(@protocol(SnackbarCommands));
    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:mock_snackbar_commands_handler_
                             forProtocol:@protocol(SnackbarCommands)];

    coordinator_ = [[HomeCustomizationCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()];
  }

  void TearDown() override {
    EXPECT_OCMOCK_VERIFY((id)mock_snackbar_commands_handler_);
    PlatformTest::TearDown();
  }

  // Presents a full-screen `PHPickerViewController` on `base_view_controller_`
  // hosted in `scoped_window` and waits until presentation finishes.
  PHPickerViewController* PresentPhotoPicker(ScopedKeyWindow& scoped_window) {
    scoped_window.Get().rootViewController = base_view_controller_;
    [scoped_window.Get() makeKeyAndVisible];

    PHPickerViewController* picker = [[PHPickerViewController alloc]
        initWithConfiguration:[[PHPickerConfiguration alloc] init]];
    picker.modalPresentationStyle = UIModalPresentationFullScreen;
    __block bool presented = false;
    [base_view_controller_ presentViewController:picker
                                        animated:NO
                                      completion:^{
                                        presented = true;
                                      }];
    EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^{
          return presented;
        }));
    EXPECT_EQ(base_view_controller_.presentedViewController, picker);
    return picker;
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::IOThreadType::REAL_THREAD};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  HomeCustomizationCoordinator* coordinator_;
  id<SnackbarCommands> mock_snackbar_commands_handler_;
  UIViewController* base_view_controller_;
};

// Tests that the coordinator is successfully started and presents the right
// page, then stopped when it's dismissed.
TEST_F(HomeCustomizationCoordinatorUnitTest, TestPresentMenuPage) {
  // Test that the VCs and mediator are nil, indicating that the coordinator has
  // not been started.
  EXPECT_EQ(nil, coordinator_.mainViewController);
  EXPECT_EQ(nil, coordinator_.magicStackViewController);
  EXPECT_EQ(nil, coordinator_.mediator);

  // Present the menu at the main page and check that its VC and mediator exist,
  // but not the Magic Stack page VC.
  [coordinator_ start];
  [coordinator_ presentCustomizationMenuPage:CustomizationMenuPage::kMain];
  EXPECT_NE(nil, coordinator_.mainViewController);
  EXPECT_EQ(nil, coordinator_.magicStackViewController);
  EXPECT_NE(nil, coordinator_.mediator);

  // Open the Magic Stack pagee and check that its VC now exists.
  [coordinator_
      presentCustomizationMenuPage:CustomizationMenuPage::kMagicStack];
  EXPECT_NE(nil, coordinator_.magicStackViewController);

  // Stop the coordinator and check that the VCs and mediator have been set back
  // to nil.
  OCMExpect([mock_snackbar_commands_handler_ dismissAllSnackbars]);
  [coordinator_ stop];
  EXPECT_EQ(nil, coordinator_.mainViewController);
  EXPECT_EQ(nil, coordinator_.magicStackViewController);
  EXPECT_EQ(nil, coordinator_.mediator);
}

// Tests that scheduling the 'photo not synced across devices' snackbar
// correctly updates the property.
TEST_F(HomeCustomizationCoordinatorUnitTest,
       TestSchedulePhotoNotSyncedSnackbar) {
  [coordinator_ start];

  HomeBackgroundCustomizationService* backgroundService =
      HomeBackgroundCustomizationServiceFactory::GetForProfile(profile_.get());
  auto processor = std::make_unique<syncer::FakeSyncChangeProcessor>();
  backgroundService->GetThemeSyncableService()->MergeDataAndStartSyncing(
      syncer::THEMES_IOS, syncer::SyncDataList(), std::move(processor));

  // The property should default to NO.
  EXPECT_FALSE(coordinator_.shouldShowPhotoNotSyncedSnackbarOnDismiss);

  // Call the delegate method to schedule the snackbar.
  id<HomeCustomizationBackgroundPickerPresentationDelegate> delegate =
      (id<HomeCustomizationBackgroundPickerPresentationDelegate>)coordinator_;
  [delegate schedulePhotoNotSyncedSnackbarOnDismiss];

  // The property should now be YES.
  EXPECT_TRUE(coordinator_.shouldShowPhotoNotSyncedSnackbarOnDismiss);

  OCMExpect([mock_snackbar_commands_handler_ dismissAllSnackbars]);
  [coordinator_ stop];
}

// Test that presenting the main customization menu page when the ephemeral
// theme feature is enabled notifies the Feature Engagement Tracker.
TEST_F(HomeCustomizationCoordinatorUnitTest,
       TestPresentMenuPageNotifiesEphemeralThemePromoUsedWhenEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kNewTabPageEphemeralTheme);

  auto* mock_tracker = static_cast<feature_engagement::test::MockTracker*>(
      feature_engagement::TrackerFactory::GetForProfile(profile_.get()));
  ASSERT_TRUE(mock_tracker);

  EXPECT_CALL(
      *mock_tracker,
      NotifyUsedEvent(testing::Ref(
          feature_engagement::kIPHiOSPromoBackgroundCustomizationFeature)))
      .Times(1);
  EXPECT_CALL(*mock_tracker,
              NotifyUsedEvent(testing::Ref(
                  feature_engagement::kIPHiOSPromoEphemeralThemeFeature)))
      .Times(1);

  [coordinator_ start];
  [coordinator_ presentCustomizationMenuPage:CustomizationMenuPage::kMain];

  OCMExpect([mock_snackbar_commands_handler_ dismissAllSnackbars]);
  [coordinator_ stop];
}

// Tests that stopping the coordinator after selecting a background notifies
// `TipsManagerIOS` with `kNTPBackgroundSelected`.
TEST_F(HomeCustomizationCoordinatorUnitTest,
       TestStopNotifiesTipsManagerWhenBackgroundSelected) {
  [coordinator_ start];
  TipsManagerIOS* tips_manager =
      TipsManagerIOSFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(tips_manager);
  EXPECT_FALSE(tips_manager->WasSignalFired(
      segmentation_platform::tips_manager::signals::kNTPBackgroundSelected));
  HomeBackgroundCustomizationService* background_service =
      HomeBackgroundCustomizationServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(background_service);
  background_service->SetBackgroundColor(
      kSeedColors[0].color,
      sync_pb::UserColorTheme_BrowserColorVariant_TONAL_SPOT);
  OCMExpect([mock_snackbar_commands_handler_ dismissAllSnackbars]);
  [coordinator_ stop];
  EXPECT_TRUE(tips_manager->WasSignalFired(
      segmentation_platform::tips_manager::signals::kNTPBackgroundSelected));
}

// Tests that stopping the coordinator without selecting a background does not
// notify `TipsManagerIOS`.
TEST_F(HomeCustomizationCoordinatorUnitTest,
       TestStopDoesNotNotifyTipsManagerWithoutBackgroundChange) {
  [coordinator_ start];
  TipsManagerIOS* tips_manager =
      TipsManagerIOSFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(tips_manager);
  OCMExpect([mock_snackbar_commands_handler_ dismissAllSnackbars]);
  [coordinator_ stop];
  EXPECT_FALSE(tips_manager->WasSignalFired(
      segmentation_platform::tips_manager::signals::kNTPBackgroundSelected));
}

// Tests that presenting and finishing or canceling the photo picker notifies
// the delegate to dismiss the customization menu.
TEST_F(HomeCustomizationCoordinatorUnitTest, TestPresentPhotoPicker) {
  id mock_delegate =
      OCMStrictProtocolMock(@protocol(HomeCustomizationDelegate));
  coordinator_.delegate = mock_delegate;
  [coordinator_ start];
  [coordinator_ presentPhotoPicker];
  id<HomeCustomizationBackgroundPhotoPickerCoordinatorDelegate>
      photo_picker_delegate = static_cast<
          id<HomeCustomizationBackgroundPhotoPickerCoordinatorDelegate>>(
          coordinator_);
  OCMExpect([mock_delegate dismissCustomizationMenu]);
  [photo_picker_delegate photoPickerCoordinatorDidFinish:nil];
  EXPECT_OCMOCK_VERIFY(mock_delegate);
  [coordinator_ presentPhotoPicker];
  OCMExpect([mock_delegate dismissCustomizationMenu]);
  [photo_picker_delegate photoPickerCoordinatorDidCancel:nil];
  EXPECT_OCMOCK_VERIFY(mock_delegate);
  OCMExpect([mock_snackbar_commands_handler_ dismissAllSnackbars]);
  [coordinator_ stop];
}

// Tests that stopping the coordinator reports promo dismissal to the Promos
// Manager when the menu was opened for user education.
TEST_F(HomeCustomizationCoordinatorUnitTest,
       StopReportsPromoDismissalWhenOpenedForUserEducation) {
  PromosManager* profile_promos_manager =
      PromosManagerFactory::GetForProfile(profile_.get());
  profile_promos_manager->ForcedPromoWillBeDisplayed(
      promos_manager::Promo::HomeBackgroundCustomization);

  coordinator_.openedForUserEducation = YES;
  [coordinator_ start];

  OCMExpect([mock_snackbar_commands_handler_ dismissAllSnackbars]);
  [coordinator_ stop];

  EXPECT_FALSE(profile_promos_manager->CurrentPromo().has_value());
}

// Tests that stopping the coordinator does not report promo dismissal when the
// menu was not opened for user education, so that the Home customization promo
// displayed in another window stays the current promo.
TEST_F(HomeCustomizationCoordinatorUnitTest,
       StopDoesNotReportPromoDismissalWhenNotOpenedForUserEducation) {
  PromosManager* profile_promos_manager =
      PromosManagerFactory::GetForProfile(profile_.get());
  profile_promos_manager->ForcedPromoWillBeDisplayed(
      promos_manager::Promo::HomeBackgroundCustomization);

  coordinator_.openedForUserEducation = NO;
  [coordinator_ start];

  OCMExpect([mock_snackbar_commands_handler_ dismissAllSnackbars]);
  [coordinator_ stop];

  EXPECT_EQ(promos_manager::Promo::HomeBackgroundCustomization,
            profile_promos_manager->CurrentPromo());
}

// Tests that stopping `HomeCustomizationCoordinator` while the photo picker is
// dismissing after a photo was picked doesn't present
// `HomeCustomizationImageFramingViewController`, which would otherwise load
// without a logo provider and crash (b/585428350).
TEST_F(HomeCustomizationCoordinatorUnitTest,
       TestPhotoFramingNotPresentedAfterCoordinatorStopDuringPickerDismissal) {
  ScopedKeyWindow scoped_window;
  scoped_window.Get().rootViewController = base_view_controller_;
  [scoped_window.Get() makeKeyAndVisible];

  [coordinator_ start];
  [coordinator_ presentPhotoPicker];
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^{
        return [base_view_controller_.presentedViewController
                   isKindOfClass:[PHPickerViewController class]] &&
               !base_view_controller_.transitionCoordinator;
      }));
  PHPickerViewController* picker =
      base::apple::ObjCCastStrict<PHPickerViewController>(
          base_view_controller_.presentedViewController);

  UIImage* test_image = gfx::test::CreateImage(10, 10).ToUIImage();
  ASSERT_TRUE(test_image);

  // Stub `loadObjectOfClass:` to call back immediately, so image loading
  // finishes while the picker is still dismissing. `invokeBlockWithArgs:`
  // calls the block without extracting it from an `NSInvocation`, which can
  // over-release it under ARC. `[NSNull null]` stands in for a nil `NSError`.
  id mock_item_provider = OCMClassMock([NSItemProvider class]);
  OCMStub([mock_item_provider
      loadObjectOfClass:[UIImage class]
      completionHandler:([OCMArg invokeBlockWithArgs:test_image, [NSNull null],
                                                     nil])]);
  id mock_result = OCMClassMock([PHPickerResult class]);
  OCMStub([mock_result itemProvider]).andReturn(mock_item_provider);

  // Picks the photo through the picker's delegate, as iOS does. The pool drains
  // references autoreleased by this call, as the app's run loop would, so the
  // photo picker coordinator can be released when its owner stops.
  __weak id<PHPickerViewControllerDelegate> weak_photo_picker_coordinator;
  @autoreleasepool {
    weak_photo_picker_coordinator = picker.delegate;
    [picker.delegate picker:picker didFinishPicking:@[ mock_result ]];
  }
  ASSERT_NE(nil, base_view_controller_.transitionCoordinator);

  // `picker:didFinishPicking:` posted the loaded image to the main thread.
  // Tasks there run in posting order, so once this quit task runs, the image
  // callback has run while the picker is still dismissing.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  ASSERT_NE(nil, base_view_controller_.transitionCoordinator);

  // Stop and release `HomeCustomizationCoordinator` before the dismissal
  // finishes, as when an external URL is opened. This also stops and releases
  // its photo picker coordinator.
  OCMExpect([mock_snackbar_commands_handler_ dismissAllSnackbars]);
  __weak HomeCustomizationCoordinator* weak_coordinator = coordinator_;
  @autoreleasepool {
    [coordinator_ stop];
    coordinator_ = nil;
  }
  ASSERT_EQ(nil, weak_coordinator);
  ASSERT_EQ(nil, weak_photo_picker_coordinator);

  // Wait for UIKit's dismissal transition to finish and verify no framing view
  // controller was presented.
  __block bool transitions_completed = false;
  ExecuteWhenTransitionsComplete(
      ^{
        transitions_completed = true;
      },
      base_view_controller_);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true, ^{
        return transitions_completed;
      }));
  EXPECT_EQ(nil, base_view_controller_.presentedViewController);
}

// Tests that when an image is selected from the photo picker, the framing view
// controller is presented after picker dismissal finishes and is dismissed when
// the coordinator is stopped.
TEST_F(HomeCustomizationCoordinatorUnitTest,
       TestPhotoFramingPresentedAfterPickerDismissal) {
  ScopedKeyWindow scoped_window;
  PHPickerViewController* picker = PresentPhotoPicker(scoped_window);

  HomeCustomizationBackgroundPhotoPickerCoordinator* photo_picker_coordinator =
      [[HomeCustomizationBackgroundPhotoPickerCoordinator alloc]
          initWithBaseViewController:base_view_controller_
                             browser:browser_.get()];

  UIImage* test_image = gfx::test::CreateImage(10, 10).ToUIImage();
  ASSERT_TRUE(test_image);

  NSItemProvider* item_provider =
      [[NSItemProvider alloc] initWithObject:test_image];
  id mock_result = OCMClassMock([PHPickerResult class]);
  OCMStub([mock_result itemProvider]).andReturn(item_provider);

  [photo_picker_coordinator picker:picker didFinishPicking:@[ mock_result ]];
  ASSERT_NE(nil, base_view_controller_.transitionCoordinator);
  EXPECT_EQ(base_view_controller_.presentedViewController, picker);

  // Wait for the picker dismissal to finish and the framing view controller to
  // start presenting.
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true, ^{
        return [base_view_controller_.presentedViewController
            isKindOfClass:[HomeCustomizationImageFramingViewController class]];
      }));

  // Stopping the coordinator once framing presentation has started dismisses
  // the framing view controller cleanly.
  [photo_picker_coordinator stop];
  photo_picker_coordinator = nil;
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true, ^{
        return base_view_controller_.presentedViewController == nil;
      }));
}

// Tests that the expanded sheet detent continues to resolve to the main view
// controller's content height after the coordinator is stopped and deallocated,
// preventing UIKit from re-dimming the background during dismissal.
TEST_F(HomeCustomizationCoordinatorUnitTest,
       ExpandedDetentResolvesAfterCoordinatorDeallocation) {
  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetBrowserState(profile_.get());
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  ScopedKeyWindow scoped_key_window;
  UIWindow* window = scoped_key_window.Get();
  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  window.rootViewController = base_view_controller_;
  base::ScopedClosureRunner window_cleanup(base::BindOnce(^{
    window.rootViewController = nil;
  }));

  UINavigationController* navigation_controller = nil;
  UISheetPresentationControllerDetent* expanded_detent = nil;
  __weak HomeCustomizationCoordinator* weak_coordinator = coordinator_;

  @autoreleasepool {
    [coordinator_ start];
    [coordinator_ presentCustomizationMenuPage:CustomizationMenuPage::kMain];

    navigation_controller =
        coordinator_.mainViewController.navigationController;
    ASSERT_NE(nil, navigation_controller);

    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^{
          return !navigation_controller.isBeingPresented;
        }));

    for (UISheetPresentationControllerDetent* detent in navigation_controller
             .sheetPresentationController.detents) {
      if ([detent.identifier
              isEqualToString:kBottomSheetExpandedDetentIdentifier]) {
        expanded_detent = detent;
        break;
      }
    }
    ASSERT_NE(nil, expanded_detent);

    OCMExpect([mock_snackbar_commands_handler_ dismissAllSnackbars]);
    [coordinator_ stop];
    coordinator_ = nil;
  }

  // Confirm the coordinator was actually deallocated while the presented
  // navigation controller remains alive for the dismissal transition.
  EXPECT_EQ(nil, weak_coordinator);

  HomeCustomizationMainViewController* main_view_controller =
      base::apple::ObjCCastStrict<HomeCustomizationMainViewController>(
          navigation_controller.topViewController);
  const CGFloat expanded_height = kBottomSheetDetentHeight + 100.0;
  id mock_main_view_controller = OCMPartialMock(main_view_controller);
  OCMStub([mock_main_view_controller viewContentHeight])
      .andReturn(expanded_height);
  id mock_context = OCMProtocolMock(
      @protocol(UISheetPresentationControllerDetentResolutionContext));

  EXPECT_DOUBLE_EQ(expanded_height,
                   [expanded_detent resolvedValueInContext:mock_context]);

  [mock_main_view_controller stopMocking];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^{
        return base_view_controller_.presentedViewController == nil;
      }));
}

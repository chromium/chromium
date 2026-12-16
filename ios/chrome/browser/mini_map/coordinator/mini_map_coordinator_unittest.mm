// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/mini_map/coordinator/mini_map_coordinator.h"

#import "base/ios/block_types.h"
#import "base/ios/ios_util.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "components/search_engines/default_search_manager.h"
#import "components/search_engines/template_url_service.h"
#import "components/test/ios/test_utils.h"
#import "ios/chrome/browser/mini_map/coordinator/mini_map_mediator.h"
#import "ios/chrome/browser/mini_map/coordinator/mini_map_mediator_delegate.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/mini_map_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/providers/mini_map/test_mini_map.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/common/features.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/mojom/window_open_disposition.mojom-shared.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"

typedef void (^BlockWithViewController)(UIViewController*);

// Expose mediator to test coordinator.
@interface MiniMapCoordinator (Testing) <MiniMapMediatorDelegate>
// Override the mediator property
@property(nonatomic, strong) MiniMapMediator* mediator;
@end

// A Mini map factory tat return a mock version of the controller
@interface TestMiniMapControllerFactory : NSObject <MiniMapControllerFactory>

// The controller the factory will return.
@property(nonatomic, weak) id<MiniMapController> controller;
@end

@implementation TestMiniMapControllerFactory

- (id<MiniMapController>)createMiniMapController {
  return _controller;
}

- (BOOL)canHandleURL:(NSURL*)url {
  return YES;
}

@end

// Tests the MiniMapCoordinator logic and its links to the MiniMapController.
class MiniMapCoordinatorTest : public PlatformTest {
 protected:
  MiniMapCoordinatorTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    mock_scene_handler_ = OCMStrictProtocolMock(@protocol(SceneCommands));
    mock_application_settings_command_handler_ =
        OCMStrictProtocolMock(@protocol(SettingsCommands));
    mock_mini_map_command_handler_ =
        OCMStrictProtocolMock(@protocol(MiniMapCommands));
    mock_snackbar_command_handler_ =
        OCMStrictProtocolMock(@protocol(SnackbarCommands));

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:mock_scene_handler_
                             forProtocol:@protocol(SceneCommands)];
    [dispatcher
        startDispatchingToTarget:mock_application_settings_command_handler_
                     forProtocol:@protocol(SettingsCommands)];
    [dispatcher startDispatchingToTarget:mock_mini_map_command_handler_
                             forProtocol:@protocol(MiniMapCommands)];
    [dispatcher startDispatchingToTarget:mock_snackbar_command_handler_
                             forProtocol:@protocol(SnackbarCommands)];

    root_view_controller_ = [[UIViewController alloc] init];
    scoped_window_.Get().rootViewController = root_view_controller_;

    factory_ = [[TestMiniMapControllerFactory alloc] init];
    ios::provider::test::SetMiniMapControllerFactory(factory_);
  }

  void TearDown() override {
    [coordinator_ stop];
    EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
    EXPECT_OCMOCK_VERIFY(mock_application_settings_command_handler_);
    EXPECT_OCMOCK_VERIFY(mock_mini_map_command_handler_);
    EXPECT_OCMOCK_VERIFY(mock_snackbar_command_handler_);
    ios::provider::test::SetMiniMapControllerFactory(nil);
    PlatformTest::TearDown();
  }

  void SetupCoordinator(BOOL iph, MiniMapMode type) {
    NSString* text = @"Address";
    coordinator_ = [[MiniMapCoordinator alloc]
        initWithBaseViewController:root_view_controller_
                           browser:browser_.get()
                              text:text
                               URL:nil
                           withIPH:iph
                              mode:type];
    [coordinator_ start];
  }

 protected:
  web::WebTaskEnvironment environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  id<MiniMapMediatorDelegate> delegate_;
  std::unique_ptr<Browser> browser_;
  MiniMapCoordinator* coordinator_;
  TestMiniMapControllerFactory* factory_;
  id mock_scene_handler_;
  id mock_application_settings_command_handler_;
  id mock_mini_map_command_handler_;
  id mock_snackbar_command_handler_;
  ScopedKeyWindow scoped_window_;
  UIViewController* root_view_controller_ = nil;
};

// Tests that consent screen is not triggered, but IPH is configured.
TEST_F(MiniMapCoordinatorTest, TestIPH) {
  profile_->GetPrefs()->SetBoolean(prefs::kDetectAddressesAccepted, false);
  profile_->GetPrefs()->SetBoolean(prefs::kDetectAddressesEnabled, true);
  id mini_map_controller = OCMStrictProtocolMock(@protocol(MiniMapController));
  factory_.controller = mini_map_controller;

  OCMExpect([mini_map_controller configureAddress:[OCMArg any]]);
  OCMExpect([mini_map_controller configureCompletion:[OCMArg any]]);
  OCMExpect(
      [mini_map_controller configureCompletionWithSearchQuery:[OCMArg any]]);
  OCMExpect([mini_map_controller configureFooterWithTitle:[OCMArg any]
                                       leadingButtonTitle:[OCMArg any]
                                      trailingButtonTitle:[OCMArg any]
                                      leadingButtonAction:[OCMArg any]
                                     trailingButtonAction:[OCMArg any]]);

  OCMExpect([mini_map_controller configureDisclaimerWithTitle:[OCMArg any]
                                                     subtitle:[OCMArg any]
                                                actionHandler:[OCMArg any]]);

  OCMExpect([mini_map_controller
      presentMapsNativePreviewWithPresentingViewController:[OCMArg any]]);

  SetupCoordinator(YES, MiniMapMode::kMap);
  environment_.RunUntilIdle();
  EXPECT_TRUE(
      profile_->GetPrefs()->GetBoolean(prefs::kDetectAddressesAccepted));
  EXPECT_OCMOCK_VERIFY(mini_map_controller);
}

// Tests IPH is not displayed on second trigger
TEST_F(MiniMapCoordinatorTest, TestIPHSecondLaunch) {
  profile_->GetPrefs()->SetBoolean(prefs::kDetectAddressesAccepted, true);
  profile_->GetPrefs()->SetBoolean(prefs::kDetectAddressesEnabled, true);
  id mini_map_controller = OCMStrictProtocolMock(@protocol(MiniMapController));
  factory_.controller = mini_map_controller;
  OCMExpect([mini_map_controller configureAddress:[OCMArg any]]);
  OCMExpect([mini_map_controller configureCompletion:[OCMArg any]]);
  OCMExpect(
      [mini_map_controller configureCompletionWithSearchQuery:[OCMArg any]]);
  OCMExpect([mini_map_controller configureFooterWithTitle:[OCMArg any]
                                       leadingButtonTitle:[OCMArg any]
                                      trailingButtonTitle:[OCMArg any]
                                      leadingButtonAction:[OCMArg any]
                                     trailingButtonAction:[OCMArg any]]);

  OCMExpect([mini_map_controller
      presentMapsNativePreviewWithPresentingViewController:[OCMArg any]]);
  SetupCoordinator(YES, MiniMapMode::kMap);
  EXPECT_OCMOCK_VERIFY(mini_map_controller);
}

// Tests that correct metrics are logged on dismiss.
TEST_F(MiniMapCoordinatorTest, TestDismissMap) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kDetectAddressesAccepted, false);
  profile_->GetPrefs()->SetBoolean(prefs::kDetectAddressesEnabled, true);
  id mini_map_controller = OCMStrictProtocolMock(@protocol(MiniMapController));
  factory_.controller = mini_map_controller;

  __block MiniMapControllerCompletionWithURL completion_block;

  OCMExpect([mini_map_controller configureAddress:[OCMArg any]]);
  OCMExpect([mini_map_controller
      configureCompletion:AssignValueToVariable(completion_block)]);
  OCMExpect(
      [mini_map_controller configureCompletionWithSearchQuery:[OCMArg any]]);
  OCMExpect([mini_map_controller configureFooterWithTitle:[OCMArg any]
                                       leadingButtonTitle:[OCMArg any]
                                      trailingButtonTitle:[OCMArg any]
                                      leadingButtonAction:[OCMArg any]
                                     trailingButtonAction:[OCMArg any]]);

  OCMExpect([mini_map_controller
      presentMapsNativePreviewWithPresentingViewController:[OCMArg any]]);
  SetupCoordinator(NO, MiniMapMode::kMap);

  OCMExpect([mock_mini_map_command_handler_ hideMiniMap]);
  ASSERT_NE(nil, completion_block);
  completion_block(nil);
  // Expect normal outcome.
  histogram_tester.ExpectTotalCount("IOS.MiniMap.Link.Outcome", 0);
  histogram_tester.ExpectBucketCount("IOS.MiniMap.Outcome", 0, 1);
  EXPECT_OCMOCK_VERIFY(mini_map_controller);
}

// Tests that correct metrics are logged on dismiss.
TEST_F(MiniMapCoordinatorTest, TestLinkDismissMap) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kDetectAddressesAccepted, false);
  profile_->GetPrefs()->SetBoolean(prefs::kDetectAddressesEnabled, true);
  id mini_map_controller = OCMStrictProtocolMock(@protocol(MiniMapController));
  factory_.controller = mini_map_controller;

  __block MiniMapControllerCompletionWithURL completion_block;

  OCMExpect([mini_map_controller configureAddress:[OCMArg any]]);
  OCMExpect([mini_map_controller
      configureCompletion:AssignValueToVariable(completion_block)]);
  OCMExpect(
      [mini_map_controller configureCompletionWithSearchQuery:[OCMArg any]]);
  OCMExpect([mini_map_controller configureFooterWithTitle:[OCMArg any]
                                       leadingButtonTitle:[OCMArg any]
                                      trailingButtonTitle:[OCMArg any]
                                      leadingButtonAction:[OCMArg any]
                                     trailingButtonAction:[OCMArg any]]);

  OCMExpect([mini_map_controller
      presentMapsNativePreviewWithPresentingViewController:[OCMArg any]]);
  SetupCoordinator(NO, MiniMapMode::kMap);

  OCMExpect([mock_mini_map_command_handler_ hideMiniMap]);
  ASSERT_NE(nil, completion_block);
  completion_block(nil);
  // Expect normal outcome.
  histogram_tester.ExpectBucketCount("IOS.MiniMap.Outcome", 0, 1);
  EXPECT_OCMOCK_VERIFY(mini_map_controller);
}

// Tests that URL is opened if requested on dismiss.
TEST_F(MiniMapCoordinatorTest, TestOpenURL) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kDetectAddressesAccepted, false);
  profile_->GetPrefs()->SetBoolean(prefs::kDetectAddressesEnabled, true);
  id mini_map_controller = OCMStrictProtocolMock(@protocol(MiniMapController));
  factory_.controller = mini_map_controller;

  __block MiniMapControllerCompletionWithURL completion_block;

  OCMExpect([mini_map_controller configureAddress:[OCMArg any]]);
  OCMExpect([mini_map_controller
      configureCompletion:AssignValueToVariable(completion_block)]);
  OCMExpect(
      [mini_map_controller configureCompletionWithSearchQuery:[OCMArg any]]);
  OCMExpect([mini_map_controller configureFooterWithTitle:[OCMArg any]
                                       leadingButtonTitle:[OCMArg any]
                                      trailingButtonTitle:[OCMArg any]
                                      leadingButtonAction:[OCMArg any]
                                     trailingButtonAction:[OCMArg any]]);

  OCMExpect([mini_map_controller
      presentMapsNativePreviewWithPresentingViewController:[OCMArg any]]);
  SetupCoordinator(NO, MiniMapMode::kMap);
  OCMExpect([mock_mini_map_command_handler_ hideMiniMap]);
  OCMExpect([mock_scene_handler_ openURLInNewTab:[OCMArg any]]);

  ASSERT_NE(nil, completion_block);
  completion_block([NSURL URLWithString:@"https://www.example.org"]);
  // Expect url outcome.
  histogram_tester.ExpectBucketCount("IOS.MiniMap.Outcome", 1, 1);
  EXPECT_OCMOCK_VERIFY(mini_map_controller);
}

// Tests that the query is opened if requested on dismiss.
TEST_F(MiniMapCoordinatorTest, TestOpenQuery) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kDetectAddressesAccepted, false);
  profile_->GetPrefs()->SetBoolean(prefs::kDetectAddressesEnabled, true);
  id mini_map_controller = OCMStrictProtocolMock(@protocol(MiniMapController));
  factory_.controller = mini_map_controller;

  __block MiniMapControllerCompletionWithString completion_block;

  OCMExpect([mini_map_controller configureAddress:[OCMArg any]]);
  OCMExpect([mini_map_controller configureCompletion:[OCMArg any]]);
  OCMExpect([mini_map_controller
      configureCompletionWithSearchQuery:AssignValueToVariable(
                                             completion_block)]);
  OCMExpect([mini_map_controller configureFooterWithTitle:[OCMArg any]
                                       leadingButtonTitle:[OCMArg any]
                                      trailingButtonTitle:[OCMArg any]
                                      leadingButtonAction:[OCMArg any]
                                     trailingButtonAction:[OCMArg any]]);

  OCMExpect([mini_map_controller
      presentMapsNativePreviewWithPresentingViewController:[OCMArg any]]);
  SetupCoordinator(NO, MiniMapMode::kMap);
  OCMExpect([mock_mini_map_command_handler_ hideMiniMap]);
  __block OpenNewTabCommand* open_tab_command;
  OCMExpect([mock_scene_handler_
      openURLInNewTab:AssignValueToVariable(open_tab_command)]);

  ASSERT_NE(nil, completion_block);
  completion_block(@"Query test");
  // Expect query outcome.
  histogram_tester.ExpectBucketCount("IOS.MiniMap.Outcome", 4 /*kOpenedQuery*/,
                                     1);
  histogram_tester.ExpectTotalCount("IOS.MiniMap.Link.Outcome", 0);
  EXPECT_OCMOCK_VERIFY(mini_map_controller);

  GURL expected_url =
      ios::TemplateURLServiceFactory::GetForProfile(profile_.get())
          ->GenerateSearchURLForDefaultSearchProvider(u"Query test");
  ASSERT_TRUE(expected_url.is_valid());
  ASSERT_NE(nil, open_tab_command);
  EXPECT_EQ(expected_url, open_tab_command.URL);
  EXPECT_FALSE(open_tab_command.inIncognito);
  EXPECT_TRUE(open_tab_command.fromChrome);
}

// Tests that the query is opened in Incognito if requested on dismiss in an
// Incognito browser.
TEST_F(MiniMapCoordinatorTest, TestOpenQueryIncognito) {
  browser_ = std::make_unique<TestBrowser>(profile_->GetOffTheRecordProfile());
  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  [dispatcher startDispatchingToTarget:mock_scene_handler_
                           forProtocol:@protocol(SceneCommands)];
  [dispatcher startDispatchingToTarget:mock_mini_map_command_handler_
                           forProtocol:@protocol(MiniMapCommands)];

  id mini_map_controller = OCMStrictProtocolMock(@protocol(MiniMapController));
  factory_.controller = mini_map_controller;

  __block MiniMapControllerCompletionWithString completion_block;
  OCMExpect([mini_map_controller configureAddress:[OCMArg any]]);
  OCMExpect([mini_map_controller configureCompletion:[OCMArg any]]);
  OCMExpect([mini_map_controller
      configureCompletionWithSearchQuery:AssignValueToVariable(
                                             completion_block)]);
  OCMExpect([mini_map_controller configureFooterWithTitle:[OCMArg any]
                                       leadingButtonTitle:[OCMArg any]
                                      trailingButtonTitle:[OCMArg any]
                                      leadingButtonAction:[OCMArg any]
                                     trailingButtonAction:[OCMArg any]]);
  OCMExpect([mini_map_controller
      presentMapsNativePreviewWithPresentingViewController:[OCMArg any]]);
  SetupCoordinator(NO, MiniMapMode::kMap);
  EXPECT_OCMOCK_VERIFY(mini_map_controller);

  OCMExpect([mock_mini_map_command_handler_ hideMiniMap]);
  __block OpenNewTabCommand* open_tab_command;
  OCMExpect([mock_scene_handler_
      openURLInNewTab:AssignValueToVariable(open_tab_command)]);
  ASSERT_NE(nil, completion_block);
  completion_block(@"Query test");

  ASSERT_NE(nil, open_tab_command);
  EXPECT_TRUE(open_tab_command.URL.is_valid());
  EXPECT_TRUE(open_tab_command.inIncognito);
}

// Tests the footer buttons.
TEST_F(MiniMapCoordinatorTest, TestFooterButtons) {
  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kDetectAddressesAccepted, false);
  profile_->GetPrefs()->SetBoolean(prefs::kDetectAddressesEnabled, true);
  id mini_map_controller = OCMStrictProtocolMock(@protocol(MiniMapController));
  factory_.controller = mini_map_controller;

  __block BlockWithViewController left_button_block;
  __block BlockWithViewController right_button_block;
  __block MiniMapControllerCompletionWithURL completion_block;

  OCMExpect([mini_map_controller configureAddress:[OCMArg any]]);
  OCMExpect([mini_map_controller
      configureCompletion:AssignValueToVariable(completion_block)]);
  OCMExpect(
      [mini_map_controller configureCompletionWithSearchQuery:[OCMArg any]]);
  OCMExpect([mini_map_controller
      configureFooterWithTitle:[OCMArg any]
            leadingButtonTitle:[OCMArg any]
           trailingButtonTitle:[OCMArg any]
           leadingButtonAction:AssignValueToVariable(left_button_block)
          trailingButtonAction:AssignValueToVariable(right_button_block)]);

  OCMExpect([mini_map_controller
      presentMapsNativePreviewWithPresentingViewController:[OCMArg any]]);
  SetupCoordinator(NO, MiniMapMode::kMap);

  OCMExpect([mock_snackbar_command_handler_
      showSnackbarWithMessage:[OCMArg any]
                   buttonText:[OCMArg any]
                messageAction:[OCMArg any]
             completionAction:[OCMArg any]]);

  histogram_tester.ExpectBucketCount("IOS.MiniMap.Outcome", 5, 0);
  left_button_block(nil);
  histogram_tester.ExpectBucketCount("IOS.MiniMap.Outcome", 5, 1);
  EXPECT_FALSE(
      profile_->GetPrefs()->GetBoolean(prefs::kDetectAddressesEnabled));

  OCMExpect([mock_scene_handler_
      showReportAnIssueFromViewController:[OCMArg any]
                                   sender:UserFeedbackSender::MiniMap]);
  histogram_tester.ExpectBucketCount("IOS.MiniMap.Outcome", 2, 0);
  right_button_block(nil);
  histogram_tester.ExpectBucketCount("IOS.MiniMap.Outcome", 2, 1);

  OCMExpect([mock_mini_map_command_handler_ hideMiniMap]);

  ASSERT_NE(nil, completion_block);
  completion_block(nil);
  // Expect normal outcome.
  histogram_tester.ExpectBucketCount("IOS.MiniMap.Outcome", 0, 1);
  EXPECT_OCMOCK_VERIFY(mini_map_controller);
}

// Tests that Native Preview is presented when initialized with a URL.
TEST_F(MiniMapCoordinatorTest, TestPresentNativePreview) {
  id mini_map_controller = OCMStrictProtocolMock(@protocol(MiniMapController));
  factory_.controller = mini_map_controller;

  NSURL* url = [NSURL URLWithString:@"https://maps.google.com/maps/foo"];

  coordinator_ = [[MiniMapCoordinator alloc]
      initWithBaseViewController:root_view_controller_
                         browser:browser_.get()
                            text:nil
                             URL:url
                         withIPH:NO
                            mode:MiniMapMode::kMap];
  OCMExpect([mini_map_controller configureURL:url]);
  OCMExpect([mini_map_controller configureIncognito:NO]);
  OCMExpect([mini_map_controller configureCompletion:[OCMArg any]]);
  OCMExpect(
      [mini_map_controller configureCompletionWithSearchQuery:[OCMArg any]]);
  OCMExpect([mini_map_controller configureFailureCompletion:[OCMArg any]]);
  OCMExpect([mini_map_controller configureFooterWithTitle:[OCMArg any]
                                       leadingButtonTitle:[OCMArg any]
                                      trailingButtonTitle:[OCMArg any]
                                      leadingButtonAction:[OCMArg any]
                                     trailingButtonAction:[OCMArg any]]);

  OCMExpect([mini_map_controller
      presentMapsNativePreviewWithPresentingViewController:[OCMArg any]]);

  [coordinator_ start];

  EXPECT_OCMOCK_VERIFY(mini_map_controller);
}

// Tests that Native Preview is presented when initialized with a URL in
// Incognito mode.
TEST_F(MiniMapCoordinatorTest, TestPresentNativePreviewIncognito) {
  id mini_map_controller = OCMStrictProtocolMock(@protocol(MiniMapController));
  factory_.controller = mini_map_controller;

  NSURL* url = [NSURL URLWithString:@"https://maps.google.com/maps/foo"];

  browser_ = std::make_unique<TestBrowser>(profile_->GetOffTheRecordProfile());
  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  [dispatcher startDispatchingToTarget:mock_scene_handler_
                           forProtocol:@protocol(SceneCommands)];
  [dispatcher
      startDispatchingToTarget:mock_application_settings_command_handler_
                   forProtocol:@protocol(SettingsCommands)];
  [dispatcher startDispatchingToTarget:mock_mini_map_command_handler_
                           forProtocol:@protocol(MiniMapCommands)];
  [dispatcher startDispatchingToTarget:mock_snackbar_command_handler_
                           forProtocol:@protocol(SnackbarCommands)];

  coordinator_ = [[MiniMapCoordinator alloc]
      initWithBaseViewController:root_view_controller_
                         browser:browser_.get()
                            text:nil
                             URL:url
                         withIPH:NO
                            mode:MiniMapMode::kMap];
  OCMExpect([mini_map_controller configureURL:url]);
  OCMExpect([mini_map_controller configureIncognito:YES]);
  OCMExpect([mini_map_controller configureCompletion:[OCMArg any]]);
  OCMExpect(
      [mini_map_controller configureCompletionWithSearchQuery:[OCMArg any]]);
  OCMExpect([mini_map_controller configureFailureCompletion:[OCMArg any]]);
  OCMExpect([mini_map_controller configureFooterWithTitle:[OCMArg any]
                                       leadingButtonTitle:[OCMArg any]
                                      trailingButtonTitle:[OCMArg any]
                                      leadingButtonAction:[OCMArg any]
                                     trailingButtonAction:[OCMArg any]]);

  OCMExpect([mini_map_controller
      presentMapsNativePreviewWithPresentingViewController:[OCMArg any]]);

  [coordinator_ start];

  EXPECT_OCMOCK_VERIFY(mini_map_controller);
}

// Tests the footer buttons for Native Preview (URL flow).
TEST_F(MiniMapCoordinatorTest, TestNativePreviewFooterButtons) {
  id mini_map_controller = OCMStrictProtocolMock(@protocol(MiniMapController));
  factory_.controller = mini_map_controller;

  __block BlockWithViewController left_button_block;
  __block BlockWithViewController right_button_block;

  NSURL* url = [NSURL URLWithString:@"https://maps.google.com/maps/foo"];

  coordinator_ = [[MiniMapCoordinator alloc]
      initWithBaseViewController:root_view_controller_
                         browser:browser_.get()
                            text:nil
                             URL:url
                         withIPH:NO
                            mode:MiniMapMode::kMap];

  OCMExpect([mini_map_controller configureURL:url]);
  OCMExpect([mini_map_controller configureIncognito:NO]);
  OCMExpect([mini_map_controller configureCompletion:[OCMArg any]]);
  OCMExpect(
      [mini_map_controller configureCompletionWithSearchQuery:[OCMArg any]]);
  OCMExpect([mini_map_controller configureFailureCompletion:[OCMArg any]]);

  // Verify that the NEW strings are passed for the URL flow
  OCMExpect([mini_map_controller
      configureFooterWithTitle:l10n_util::GetNSString(
                                   IDS_IOS_MINI_MAP_URL_FOOTER_STRING)
            leadingButtonTitle:l10n_util::GetNSString(
                                   IDS_IOS_MINI_MAP_DISABLE_PREVIEW_STRING)
           trailingButtonTitle:l10n_util::GetNSString(
                                   IDS_IOS_OPTIONS_REPORT_AN_ISSUE)
           leadingButtonAction:AssignValueToVariable(left_button_block)
          trailingButtonAction:AssignValueToVariable(right_button_block)]);

  OCMExpect([mini_map_controller
      presentMapsNativePreviewWithPresentingViewController:[OCMArg any]]);

  [coordinator_ start];

  EXPECT_OCMOCK_VERIFY(mini_map_controller);

  // Verify that the left button action shows the snackbar
  OCMExpect([mock_snackbar_command_handler_
      showSnackbarWithMessage:
          l10n_util::GetNSString(
              IDS_IOS_MINI_MAP_DISABLE_PREVIEW_CONFIRMATION_STRING)
                   buttonText:[OCMArg any]
                messageAction:[OCMArg any]
             completionAction:[OCMArg any]]);

  // Set preference to true initially
  profile_->GetPrefs()->SetBoolean(prefs::kIosMiniMapShowNativeMap, true);

  // Trigger the block
  left_button_block(nil);

  // Verify that the correct preference was disabled!
  EXPECT_FALSE(
      profile_->GetPrefs()->GetBoolean(prefs::kIosMiniMapShowNativeMap));
}

// Tests that when Native Preview fails asynchronously after presentation,
// `MiniMapCoordinator` opens the fallback URL in the WebState.
TEST_F(MiniMapCoordinatorTest, TestNativePreviewFailureFallbackToURL) {
  base::HistogramTester histogram_tester;
  id mini_map_controller = OCMStrictProtocolMock(@protocol(MiniMapController));
  factory_.controller = mini_map_controller;

  class RecordingFakeWebState : public web::FakeWebState {
   public:
    void OpenURL(const web::WebState::OpenURLParams& params) override {
      last_open_url_params_ =
          std::make_unique<web::WebState::OpenURLParams>(params);
    }
    web::WebState::OpenURLParams* last_open_url_params() {
      return last_open_url_params_.get();
    }

   private:
    std::unique_ptr<web::WebState::OpenURLParams> last_open_url_params_;
  };

  auto web_state = std::make_unique<RecordingFakeWebState>();
  RecordingFakeWebState* web_state_ptr = web_state.get();
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  NSURL* url =
      [NSURL URLWithString:
                 @"https://maps.google.com/maps/foo?utm_campaign=as-npt-bling"];

  __block ProceduralBlock failure_completion_block;

  coordinator_ = [[MiniMapCoordinator alloc]
      initWithBaseViewController:root_view_controller_
                         browser:browser_.get()
                            text:nil
                             URL:url
                         withIPH:NO
                            mode:MiniMapMode::kMap];
  OCMExpect([mini_map_controller configureURL:url]);
  OCMExpect([mini_map_controller configureIncognito:NO]);
  OCMExpect([mini_map_controller configureCompletion:[OCMArg any]]);
  OCMExpect(
      [mini_map_controller configureCompletionWithSearchQuery:[OCMArg any]]);
  OCMExpect([mini_map_controller
      configureFailureCompletion:AssignValueToVariable(
                                     failure_completion_block)]);
  OCMExpect([mini_map_controller configureFooterWithTitle:[OCMArg any]
                                       leadingButtonTitle:[OCMArg any]
                                      trailingButtonTitle:[OCMArg any]
                                      leadingButtonAction:[OCMArg any]
                                     trailingButtonAction:[OCMArg any]]);

  OCMExpect([mini_map_controller
      presentMapsNativePreviewWithPresentingViewController:[OCMArg any]]);

  [coordinator_ start];
  EXPECT_OCMOCK_VERIFY(mini_map_controller);

  ASSERT_NE(nil, failure_completion_block);
  OCMExpect([mock_mini_map_command_handler_ hideMiniMap]);
  failure_completion_block();

  histogram_tester.ExpectBucketCount("IOS.MiniMap.Link.Outcome",
                                     7 /*kFallbackToURL*/, 1);
  web::WebState::OpenURLParams* params = web_state_ptr->last_open_url_params();
  ASSERT_TRUE(params);
  EXPECT_EQ(params->url.spec(),
            "https://maps.google.com/maps/foo?utm_campaign=as-npt-bling");
  EXPECT_EQ(params->disposition, ui::mojom::WindowOpenDisposition::kCurrentTab);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(params->transition,
                                           ui::PAGE_TRANSITION_LINK));
  EXPECT_FALSE(params->is_renderer_initiated);
}

// Tests that when a query is requested on dismiss and there is no default
// search engine, `MiniMapCoordinator` ends the workflow without opening a tab
// or recording a search.
TEST_F(MiniMapCoordinatorTest, TestOpenQueryWithoutDefaultSearchEngine) {
  base::HistogramTester histogram_tester;
  TemplateURLService* template_url_service =
      ios::TemplateURLServiceFactory::GetForProfile(profile_.get());
  template_url_service->ApplyDefaultSearchChangeForTesting(
      nullptr, DefaultSearchManager::FROM_POLICY);
  ASSERT_FALSE(template_url_service->GetDefaultSearchProvider());

  id mini_map_controller = OCMStrictProtocolMock(@protocol(MiniMapController));
  factory_.controller = mini_map_controller;

  __block MiniMapControllerCompletionWithString completion_block;
  OCMExpect([mini_map_controller configureAddress:[OCMArg any]]);
  OCMExpect([mini_map_controller configureCompletion:[OCMArg any]]);
  OCMExpect([mini_map_controller
      configureCompletionWithSearchQuery:AssignValueToVariable(
                                             completion_block)]);
  OCMExpect([mini_map_controller configureFooterWithTitle:[OCMArg any]
                                       leadingButtonTitle:[OCMArg any]
                                      trailingButtonTitle:[OCMArg any]
                                      leadingButtonAction:[OCMArg any]
                                     trailingButtonAction:[OCMArg any]]);
  OCMExpect([mini_map_controller
      presentMapsNativePreviewWithPresentingViewController:[OCMArg any]]);
  SetupCoordinator(NO, MiniMapMode::kMap);
  EXPECT_OCMOCK_VERIFY(mini_map_controller);

  // `mock_scene_handler_` is a strict mock, so `openURLInNewTab:` being called
  // would fail the test.
  OCMExpect([mock_mini_map_command_handler_ hideMiniMap]);
  ASSERT_NE(nil, completion_block);
  completion_block(@"Query test");

  histogram_tester.ExpectUniqueSample("IOS.MiniMap.Outcome",
                                      8 /*kQueryWithoutSearchEngine*/, 1);
  histogram_tester.ExpectTotalCount("IOS.MiniMap.Link.Outcome", 0);
}

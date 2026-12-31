// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"

#import <memory>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/menu/public/menu_action_type.h"
#import "ios/chrome/browser/menu/public/menu_histograms.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service_factory.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_commands.h"
#import "ios/chrome/browser/shared/public/commands/qr_scanner_commands.h"
#import "ios/chrome/browser/shared/public/commands/save_to_photos_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/voice_search_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/window_activities/model/window_activity_helpers.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/ui/context_menu_params.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "ui/base/test/ios/ui_image_test_utils.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {
const MenuScenarioHistogram kTestMenuScenario =
    kMenuScenarioHistogramHistoryEntry;
constexpr char kTestCopyURL[] = "https://example.com/";
}  // namespace

// Test fixture for the BrowserActionFactory.
class BrowserActionFactoryTest : public PlatformTest {
 protected:
  BrowserActionFactoryTest() : test_title_(@"SomeTitle") {}

  void SetUp() override {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(PasteboardServiceFactory::GetInstance(),
                              fake_pasteboard_.GetTestingFactory());
    profile_ = std::move(builder).Build();

    test_browser_ = std::make_unique<TestBrowser>(profile_.get());

    mock_scene_handler_ = OCMStrictProtocolMock(@protocol(SceneCommands));
    [test_browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_handler_
                     forProtocol:@protocol(SceneCommands)];

    mock_settings_commands_handler_ =
        OCMStrictProtocolMock(@protocol(SettingsCommands));
    [test_browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_settings_commands_handler_
                     forProtocol:@protocol(SettingsCommands)];

    mock_browser_coordinator_commands_handler_ =
        OCMStrictProtocolMock(@protocol(BrowserCoordinatorCommands));
    [test_browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_browser_coordinator_commands_handler_
                     forProtocol:@protocol(BrowserCoordinatorCommands)];

    mock_qr_scanner_commands_handler_ =
        OCMStrictProtocolMock(@protocol(QRScannerCommands));
    [test_browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_qr_scanner_commands_handler_
                     forProtocol:@protocol(QRScannerCommands)];

    mock_save_to_photos_commands_handler_ =
        OCMStrictProtocolMock(@protocol(SaveToPhotosCommands));
    [test_browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_save_to_photos_commands_handler_
                     forProtocol:@protocol(SaveToPhotosCommands)];

    mock_gemini_handler_ = OCMProtocolMock(@protocol(GeminiCommands));
    [test_browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_gemini_handler_
                     forProtocol:@protocol(GeminiCommands)];

    mock_voice_search_handler_ =
        OCMStrictProtocolMock(@protocol(VoiceSearchCommands));
    [test_browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_voice_search_handler_
                     forProtocol:@protocol(VoiceSearchCommands)];
  }

  base::test::ScopedFeatureList feature_list_;
  web::WebTaskEnvironment task_environment_;
  base::HistogramTester histogram_tester_;
  NSString* test_title_;
  FakePasteboard fake_pasteboard_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> test_browser_;
  id mock_scene_handler_;
  id mock_settings_commands_handler_;
  id mock_browser_coordinator_commands_handler_;
  id mock_qr_scanner_commands_handler_;
  id mock_save_to_photos_commands_handler_;
  id mock_gemini_handler_;
  id mock_voice_search_handler_;
};

// Tests that the Open in New Tab actions have the right titles and images.
TEST_F(BrowserActionFactoryTest, OpenInNewTabAction_URL) {
  GURL testURL = GURL("https://example.com");

  // Using an action factory with a browser should return expected action.
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolNewTabAction, kSymbolActionPointSize);
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_OPENLINKNEWTAB);

  UIAction* actionWithURL = [factory actionToOpenInNewTabWithURL:testURL
                                                      completion:nil];
  EXPECT_NSEQ(expectedTitle, actionWithURL.title);
  EXPECT_EQ(expectedImage, actionWithURL.image);

  UIAction* actionWithBlock = [factory actionToOpenInNewTabWithBlock:nil];
  EXPECT_NSEQ(expectedTitle, actionWithBlock.title);
  EXPECT_EQ(expectedImage, actionWithBlock.image);
}

// Tests that the Open in New Incognito Tab actions have the right titles
// and images.
TEST_F(BrowserActionFactoryTest, OpenInNewIncognitoTabAction_URL) {
  GURL testURL = GURL("https://example.com");

  // Using an action factory with a browser should return expected action.
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolIncognito, kSymbolActionPointSize);
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_OPEN_IN_INCOGNITO_ACTION_TITLE);

  UIAction* actionWithURL =
      [factory actionToOpenInNewIncognitoTabWithURL:testURL completion:nil];
  EXPECT_NSEQ(expectedTitle, actionWithURL.title);
  EXPECT_EQ(expectedImage, actionWithURL.image);

  UIAction* actionWithBlock =
      [factory actionToOpenInNewIncognitoTabWithBlock:nil];
  EXPECT_NSEQ(expectedTitle, actionWithBlock.title);
  EXPECT_EQ(expectedImage, actionWithBlock.image);
}

@interface UIWindowSceneActivationAction (Testing)
@property(nonatomic, readonly)
    UIWindowSceneActivationActionConfigurationProvider _configurationProvider;
@end

// Test that the Open in New Window action is a UIWindowSceneActivationAction
// with the right title, image, and activation configuration.
TEST_F(BrowserActionFactoryTest, OpenInNewWindowAction) {
  GURL testURL = GURL("https://example.com");

  // Using an action factory with a browser should return expected action.
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolNewWindowAction, kSymbolActionPointSize);
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_OPENINNEWWINDOW);

  // Test URL variant.
  UIWindowSceneActivationAction* action =
      base::apple::ObjCCast<UIWindowSceneActivationAction>([factory
          actionToOpenInNewWindowWithURL:testURL
                          activityOrigin:WindowActivityToolsOrigin]);

  ASSERT_TRUE(action);
  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
  ASSERT_TRUE(action._configurationProvider);

  UIWindowSceneActivationConfiguration* config =
      action._configurationProvider(action);
  ASSERT_TRUE(config);
  EXPECT_EQ(OriginOfActivity(config.userActivity), WindowActivityToolsOrigin);
  EXPECT_EQ(LoadParamsFromActivity(config.userActivity).web_params.url,
            testURL);
  EXPECT_EQ(GetProfileNameFromActivity(config.userActivity),
            profile_->GetProfileName());
  EXPECT_EQ(GetMenuScenarioFromActivity(config.userActivity),
            kTestMenuScenario);

  // Test user activity variant.
  action = base::apple::ObjCCast<UIWindowSceneActivationAction>([factory
      actionToOpenInNewWindowWithActivity:ActivityToLoadURL(
                                              WindowActivityToolsOrigin,
                                              testURL)
                               completion:nil]);

  ASSERT_TRUE(action);
  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
  ASSERT_TRUE(action._configurationProvider);

  config = action._configurationProvider(action);
  ASSERT_TRUE(config);
  EXPECT_EQ(OriginOfActivity(config.userActivity), WindowActivityToolsOrigin);
  EXPECT_EQ(LoadParamsFromActivity(config.userActivity).web_params.url,
            testURL);
  EXPECT_EQ(GetProfileNameFromActivity(config.userActivity),
            profile_->GetProfileName());
  EXPECT_EQ(GetMenuScenarioFromActivity(config.userActivity),
            kTestMenuScenario);

  // Test URL variant with completion.
  __block bool completion_called = false;
  action = base::apple::ObjCCast<UIWindowSceneActivationAction>([factory
      actionToOpenInNewWindowWithURL:testURL
                      activityOrigin:WindowActivityToolsOrigin
                          completion:^{
                            completion_called = true;
                          }]);

  ASSERT_TRUE(action);
  UIWindowSceneActivationActionConfigurationProvider configuration_provider =
      action._configurationProvider;
  ASSERT_TRUE(configuration_provider);
  EXPECT_FALSE(completion_called);
  config = configuration_provider(action);
  EXPECT_TRUE(config);
  EXPECT_TRUE(completion_called);

  // Test that completion is not called after the browser is destroyed.
  completion_called = false;
  test_browser_.reset();
  config = configuration_provider(action);
  EXPECT_FALSE(config);
  EXPECT_FALSE(completion_called);
}

// Tests that the open image action has the right title and image.
TEST_F(BrowserActionFactoryTest, OpenImageAction) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  GURL testURL = GURL("https://example.com/logo.png");

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolOpenImageAction, kSymbolActionPointSize);
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_OPENIMAGE);

  UIAction* action = [factory actionOpenImageWithURL:testURL
                                          completion:^{
                                          }];

  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
}

// Tests that the open image in new tab action has the right title and image.
TEST_F(BrowserActionFactoryTest, OpenImageInNewTabAction) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  GURL testURL = GURL("https://example.com/logo.png");
  UrlLoadParams testParams = UrlLoadParams::InNewTab(testURL);

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolPhotoBadgePlus, kSymbolActionPointSize);
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_OPENIMAGENEWTAB);

  UIAction* action =
      [factory actionOpenImageInNewTabWithUrlLoadParams:testParams
                                             completion:^{
                                             }];

  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
}

// Tests that the hide preview action has the right title and image.
TEST_F(BrowserActionFactoryTest, OpenNewTabAction) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolNewTabAction, kSymbolActionPointSize);
  NSString* expectedTitle = l10n_util::GetNSString(IDS_IOS_TOOLS_MENU_NEW_TAB);

  UIAction* action = [factory actionToOpenNewTab];

  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
  EXPECT_EQ(0U, action.attributes);

  profile_->GetTestingPrefService()->SetManagedPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      std::make_unique<base::Value>(
          static_cast<int>(IncognitoModePrefs::kForced)));

  UIAction* managed_action = [factory actionToOpenNewTab];
  EXPECT_EQ(UIMenuElementAttributesDisabled, managed_action.attributes);
}

// Tests that the action has the right title and image.
TEST_F(BrowserActionFactoryTest, OpenNewIncognitoTabAction) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolIncognito, kSymbolActionPointSize);
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_TOOLS_MENU_NEW_INCOGNITO_TAB);

  UIAction* action = [factory actionToOpenNewIncognitoTab];

  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
  EXPECT_EQ(0U, action.attributes);

  profile_->GetTestingPrefService()->SetManagedPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      std::make_unique<base::Value>(
          static_cast<int>(IncognitoModePrefs::kDisabled)));

  UIAction* managed_action = [factory actionToOpenNewIncognitoTab];
  EXPECT_EQ(UIMenuElementAttributesDisabled, managed_action.attributes);
}

// Tests that the action has the right title and image.
TEST_F(BrowserActionFactoryTest, CloseCurrentTabAction) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolXMark, kSymbolActionPointSize);
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_TOOLS_MENU_CLOSE_TAB);

  UIAction* action = [factory actionToCloseCurrentTab];

  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
  EXPECT_EQ(UIMenuElementAttributesDestructive, action.attributes);
}

// Tests that the action has the right title and image.
TEST_F(BrowserActionFactoryTest, ShowQRScannerAction) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolQRCodeFinderAction, kSymbolActionPointSize);
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_TOOLS_MENU_QR_SCANNER);

  UIAction* action = [factory actionToShowQRScanner];

  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
}

// Tests that the action has the right title and image.
TEST_F(BrowserActionFactoryTest, StartVoiceSearchAction) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolMicrophone, kSymbolActionPointSize);
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_TOOLS_MENU_VOICE_SEARCH);

  UIAction* action = [factory actionToStartVoiceSearch];

  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
}

// Tests that the action has the right title, image and attributes.
TEST_F(BrowserActionFactoryTest, StartNewSearchAction) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolSearch, kSymbolActionPointSize);
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_TOOLS_MENU_NEW_SEARCH);

  UIAction* action = [factory actionToStartNewSearch];

  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
  EXPECT_EQ(0U, action.attributes);

  profile_->GetTestingPrefService()->SetManagedPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      std::make_unique<base::Value>(
          static_cast<int>(IncognitoModePrefs::kForced)));

  UIAction* managed_action = [factory actionToStartNewSearch];
  EXPECT_EQ(UIMenuElementAttributesDisabled, managed_action.attributes);
}

// Tests that the action has the right title, image and attributes.
TEST_F(BrowserActionFactoryTest, NewIncognitoSearchAction) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolIncognito, kSymbolActionPointSize);
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_TOOLS_MENU_NEW_INCOGNITO_SEARCH);

  UIAction* action = [factory actionToStartNewIncognitoSearch];

  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
  EXPECT_EQ(0U, action.attributes);

  profile_->GetTestingPrefService()->SetManagedPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      std::make_unique<base::Value>(
          static_cast<int>(IncognitoModePrefs::kDisabled)));

  UIAction* managed_action = [factory actionToStartNewIncognitoSearch];
  EXPECT_EQ(UIMenuElementAttributesDisabled, managed_action.attributes);
}

// Tests that the action has the right title and image.
TEST_F(BrowserActionFactoryTest, SearchCopiedImageAction) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolClipboardAction, kSymbolActionPointSize);
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_TOOLS_MENU_SEARCH_COPIED_IMAGE);

  UIAction* action = [factory actionToSearchCopiedImage];

  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
}

// Tests that the action has the right title and image.
TEST_F(BrowserActionFactoryTest, SearchCopiedURLAction) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolClipboardAction, kSymbolActionPointSize);
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_TOOLS_MENU_VISIT_COPIED_LINK);

  UIAction* action = [factory actionToSearchCopiedURL];

  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
}

// Tests that the action has the right title and image.
TEST_F(BrowserActionFactoryTest, SearchCopiedTextAction) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

  UIImage* expectedImage =
      SymbolWithPointSize(SymbolClipboardAction, kSymbolActionPointSize);
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_TOOLS_MENU_SEARCH_COPIED_TEXT);

  UIAction* action = [factory actionToSearchCopiedText];

  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
}

// Tests that the action has the right title and image.
TEST_F(BrowserActionFactoryTest, SaveImageInGooglePhotosAction) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];

#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
  UIImage* expectedImage =
      SymbolWithPointSize(SymbolGooglePhotos, kSymbolActionPointSize);
#else
  UIImage* expectedImage =
      SymbolWithPointSize(SymbolSaveImageAction, kSymbolActionPointSize);
#endif
  NSString* expectedTitle =
      l10n_util::GetNSString(IDS_IOS_TOOLS_MENU_SAVE_IMAGE_TO_PHOTOS);

  GURL fakeImageURL("https://example.com/image.png");
  web::Referrer fakeImageReferrer;
  std::unique_ptr<web::WebState> fakeWebState =
      std::make_unique<web::FakeWebState>();
  web::ContextMenuParams fakeParams;
  fakeParams.frame_id = "fake_frame_id";
  fakeParams.frame_security_origin =
      url::Origin::Create(GURL("http://chromium.test/"));

  UIAction* action =
      [factory actionToSaveToPhotosWithImageURL:fakeImageURL
                                       referrer:fakeImageReferrer
                                       webState:fakeWebState.get()
                                         params:fakeParams
                                          block:nil];

  EXPECT_NSEQ(expectedTitle, action.title);
  EXPECT_EQ(expectedImage, action.image);
}

// Tests that the copy URL action has the right title and image.
TEST_F(BrowserActionFactoryTest, CopyURLAction) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];
  UIImage* expected_image =
      SymbolWithPointSize(SymbolLinkAction, kSymbolActionPointSize);
  NSString* expected_title =
      l10n_util::GetNSString(IDS_IOS_COPY_LINK_ACTION_TITLE);

  CrURL* test_url = [[CrURL alloc] initWithGURL:GURL(kTestCopyURL)];
  UIAction* action = [factory actionToCopyURL:test_url];
  ASSERT_TRUE(action);

  EXPECT_NSEQ(expected_title, action.title);
  EXPECT_EQ(expected_image, action.image);
}

// Tests that executing the copy URL action in a regular browser writes the URL
// to the regular `PasteboardService` and records the action histogram.
TEST_F(BrowserActionFactoryTest,
       CopyURLActionWritesToRegularPasteboardService) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];
  CrURL* test_url = [[CrURL alloc] initWithGURL:GURL(kTestCopyURL)];
  UIAction* action = [factory actionToCopyURL:test_url];
  ASSERT_TRUE(action);

  [action performWithSender:nil target:nil];

  EXPECT_EQ(1u, fake_pasteboard_.write_count());
  ASSERT_TRUE(fake_pasteboard_.last_is_off_the_record().has_value());
  EXPECT_FALSE(*fake_pasteboard_.last_is_off_the_record());
  EXPECT_EQ(GURL(kTestCopyURL), fake_pasteboard_.StoredURL());
  histogram_tester_.ExpectUniqueSample(
      GetActionsHistogramName(kTestMenuScenario), MenuActionType::CopyURL, 1);
}

// Tests that executing the copy URL action in an incognito browser writes the
// URL to the off-the-record `PasteboardService` and records the action
// histogram.
TEST_F(BrowserActionFactoryTest,
       CopyURLActionWritesToIncognitoPasteboardService) {
  TestProfileIOS* incognito_profile =
      profile_->CreateOffTheRecordProfileWithTestingFactories(
          {TestProfileIOS::TestingFactory{
              PasteboardServiceFactory::GetInstance(),
              fake_pasteboard_.GetTestingFactory()}});
  TestBrowser incognito_browser(incognito_profile);
  id<GeminiCommands> mock_incognito_gemini_handler =
      OCMProtocolMock(@protocol(GeminiCommands));
  [incognito_browser.GetCommandDispatcher()
      startDispatchingToTarget:mock_incognito_gemini_handler
                   forProtocol:@protocol(GeminiCommands)];
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:&incognito_browser
                                           scenario:kTestMenuScenario];
  CrURL* test_url = [[CrURL alloc] initWithGURL:GURL(kTestCopyURL)];
  UIAction* action = [factory actionToCopyURL:test_url];
  ASSERT_TRUE(action);

  [action performWithSender:nil target:nil];

  EXPECT_EQ(1u, fake_pasteboard_.write_count());
  ASSERT_TRUE(fake_pasteboard_.last_is_off_the_record().has_value());
  EXPECT_TRUE(*fake_pasteboard_.last_is_off_the_record());
  EXPECT_EQ(GURL(kTestCopyURL), fake_pasteboard_.StoredURL());
  histogram_tester_.ExpectUniqueSample(
      GetActionsHistogramName(kTestMenuScenario), MenuActionType::CopyURL, 1);
}

// Tests that executing the copy URL action does not write after the browser is
// destroyed.
TEST_F(BrowserActionFactoryTest, CopyURLActionIgnoredAfterBrowserDestroyed) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];
  CrURL* test_url = [[CrURL alloc] initWithGURL:GURL(kTestCopyURL)];
  UIAction* action = [factory actionToCopyURL:test_url];
  ASSERT_TRUE(action);

  test_browser_.reset();
  [action performWithSender:nil target:nil];

  EXPECT_FALSE(fake_pasteboard_.last_is_off_the_record().has_value());
  EXPECT_EQ(0u, fake_pasteboard_.write_count());
}

// Tests that executing the copy URL action with a `nil` or invalid URL returns
// a valid action whose execution does not write to the pasteboard.
TEST_F(BrowserActionFactoryTest, CopyURLActionIgnoresNilAndInvalidURL) {
  BrowserActionFactory* factory =
      [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                           scenario:kTestMenuScenario];
  UIAction* nil_url_action = [factory actionToCopyURL:nil];
  ASSERT_TRUE(nil_url_action);
  UIAction* invalid_url_action =
      [factory actionToCopyURL:[[CrURL alloc] initWithGURL:GURL()]];
  ASSERT_TRUE(invalid_url_action);

  [nil_url_action performWithSender:nil target:nil];
  [invalid_url_action performWithSender:nil target:nil];

  EXPECT_EQ(0u, fake_pasteboard_.write_count());
}

// Tests that executing the copy URL action still writes to the pasteboard
// after the temporary `BrowserActionFactory` has been deallocated.
TEST_F(BrowserActionFactoryTest, CopyURLActionWorksAfterFactoryDeallocated) {
  UIAction* action = nil;
  @autoreleasepool {
    BrowserActionFactory* factory =
        [[BrowserActionFactory alloc] initWithBrowser:test_browser_.get()
                                             scenario:kTestMenuScenario];
    CrURL* test_url = [[CrURL alloc] initWithGURL:GURL(kTestCopyURL)];
    action = [factory actionToCopyURL:test_url];
  }
  ASSERT_TRUE(action);

  [action performWithSender:nil target:nil];

  EXPECT_EQ(1u, fake_pasteboard_.write_count());
  EXPECT_EQ(GURL(kTestCopyURL), fake_pasteboard_.StoredURL());
}

// Tests that `UIAction`s created by `BrowserActionFactory` do not strongly
// retain the browser's `CommandDispatcher` after the browser is destroyed.
TEST_F(BrowserActionFactoryTest, ActionsDoNotRetainCommandDispatcher) {
  __weak CommandDispatcher* weak_dispatcher = nil;
  id mock_lens_handler = OCMStrictProtocolMock(@protocol(LensCommands));
  NSArray<UIAction*>* actions = nil;
  // Create a local `TestBrowser` inside the pool so `GetCommandDispatcher()`
  // calls in `SetUp()` do not keep it alive in the outer autorelease pool.
  @autoreleasepool {
    auto browser = std::make_unique<TestBrowser>(profile_.get());
    CommandDispatcher* dispatcher = browser->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:mock_scene_handler_
                             forProtocol:@protocol(SceneCommands)];
    [dispatcher startDispatchingToTarget:mock_qr_scanner_commands_handler_
                             forProtocol:@protocol(QRScannerCommands)];
    [dispatcher startDispatchingToTarget:mock_lens_handler
                             forProtocol:@protocol(LensCommands)];
    [dispatcher startDispatchingToTarget:mock_voice_search_handler_
                             forProtocol:@protocol(VoiceSearchCommands)];
    weak_dispatcher = dispatcher;
    BrowserActionFactory* factory =
        [[BrowserActionFactory alloc] initWithBrowser:browser.get()
                                             scenario:kTestMenuScenario];
    actions = @[
      [factory actionToOpenNewTab],
      [factory actionToOpenNewIncognitoTab],
      [factory actionToShowQRScanner],
      [factory actionToSearchWithLensWithEntryPoint:LensEntrypoint::PlusButton],
      [factory actionToStartVoiceSearch],
      [factory actionToStartNewSearch],
      [factory actionToStartNewIncognitoSearch],
      [factory actionToOpenAIMenu],
    ];
    browser.reset();
  }

  ASSERT_GT(actions.count, 0u);
  EXPECT_EQ(nil, weak_dispatcher);

  // Executing the retained actions after browser destruction is a no-op and
  // does not invoke any of the strict mock handlers.
  for (UIAction* action in actions) {
    [action performWithSender:nil target:nil];
  }
}

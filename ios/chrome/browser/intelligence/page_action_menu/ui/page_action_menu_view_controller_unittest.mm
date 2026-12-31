// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_view_controller.h"

#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/web_distiller/core/mojom/distilled_page_prefs.mojom.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_content_entry_point.h"
#import "ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_feature.h"
#import "ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_mutator.h"
#import "ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_view_controller_delegate.h"
#import "ios/chrome/browser/intelligence/page_action_menu/utils/ai_hub_constants.h"
#import "ios/chrome/browser/intelligence/page_action_menu/utils/ai_hub_metrics.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/lens_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/page_action_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_commands.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_options_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"

// Category to expose private methods for testing.
// This allows the test to directly call action handlers that are normally
// triggered by UI events (taps).
@interface PageActionMenuViewController (Testing)
- (void)handleGeminiTapped:(UIButton*)button;
- (void)handleLensEntryPointTapped:(UIButton*)button;
- (void)handleReaderModeTapped:(UIButton*)button;
- (void)handleReaderModeOptionsTapped:(UIButton*)button;
- (void)didSelectPermissionSetting:(PageActionMenuPermissionSetting)setting
                        forFeature:(PageActionMenuFeatureType)featureType;
- (void)dismissPageActionMenu;
- (void)updateFooterContent;
@end

using chrome_test_util::FindViewById;
using chrome_test_util::FindViewsWithPredicate;
using chrome_test_util::IsSameDynamicColor;

namespace {

// Test view dimensions used to lay out the menu in unit tests.
constexpr CGFloat kTestViewWidth = 390;
constexpr CGFloat kTestViewHeight = 844;

// Returns visible horizontal separator views inside `root`.
NSArray<UIView*>* FindHorizontalDividers(UIView* root) {
  UIColor* separator_color = [UIColor colorNamed:kSeparatorColor];
  return FindViewsWithPredicate(root, ^BOOL(UIView* view) {
    return [view isMemberOfClass:[UIView class]] && !view.hidden &&
           CGRectGetWidth(view.bounds) > CGRectGetHeight(view.bounds) &&
           IsSameDynamicColor(view.backgroundColor, separator_color);
  });
}

}  // namespace

// Test fixture for PageActionMenuViewController.
class PageActionMenuViewControllerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    // Set up a test profile and browser.
    TestProfileIOS::Builder builder;
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    // Create mocks for all dependencies injected into the view controller.
    mock_mutator_ = OCMProtocolMock(@protocol(PageActionMenuMutator));
    mock_delegate_ =
        OCMProtocolMock(@protocol(PageActionMenuViewControllerDelegate));
    mock_page_action_menu_handler_ =
        OCMProtocolMock(@protocol(PageActionMenuCommands));
    mock_lens_overlay_handler_ =
        OCMProtocolMock(@protocol(LensOverlayCommands));
    mock_reader_mode_handler_ = OCMProtocolMock(@protocol(ReaderModeCommands));
    mock_reader_mode_options_handler_ =
        OCMProtocolMock(@protocol(ReaderModeOptionsCommands));

    // Initialize the view controller and inject mocks.
    CreateViewController();

    // Stub mutator methods with defaults to avoid fragile tests.
    StubMutatorWithDefaults();
  }

  void TearDown() override {
    view_controller_ = nil;
    mock_mutator_ = nil;
    mock_delegate_ = nil;
    mock_page_action_menu_handler_ = nil;
    mock_lens_overlay_handler_ = nil;
    mock_reader_mode_handler_ = nil;
    mock_reader_mode_options_handler_ = nil;
    browser_.reset();
    profile_.reset();
    PlatformTest::TearDown();
  }

  void CreateViewController() {
    view_controller_ = [[PageActionMenuViewController alloc] init];
    view_controller_.mutator = mock_mutator_;
    view_controller_.delegate = mock_delegate_;
    view_controller_.pageActionMenuHandler = mock_page_action_menu_handler_;
    view_controller_.lensOverlayHandler = mock_lens_overlay_handler_;
    view_controller_.readerModeHandler = mock_reader_mode_handler_;
    view_controller_.readerModeOptionsHandler =
        mock_reader_mode_options_handler_;
  }

  void StubMutatorWithDefaults(bool show_entry_points = true) {
    OCMStub([mock_mutator_ shouldShowFeatureEntryPoints])
        .andReturn(show_entry_points ? YES : NO);

    PageActionMenuContentEntryPoint* enabledEntryPoint =
        [[PageActionMenuContentEntryPoint alloc] initWithEnabled:YES];
    OCMStub([mock_mutator_ lensEntryPointForTraitCollection:[OCMArg any]])
        .andReturn(enabledEntryPoint);
    OCMStub([mock_mutator_ readerModeEntryPoint]).andReturn(enabledEntryPoint);
  }

  // Rebuilds and lays out `view_controller_` with a retained mutator stubbed
  // for the given active sections and entry-point visibility.
  void LayoutMenu(bool reader_mode_active,
                  NSArray<PageActionMenuFeature*>* active_features,
                  bool show_entry_points) {
    mock_mutator_ = OCMProtocolMock(@protocol(PageActionMenuMutator));
    StubMutatorWithDefaults(show_entry_points);
    OCMStub([mock_mutator_ isReaderModeActive])
        .andReturn(reader_mode_active ? YES : NO);
    OCMStub([mock_mutator_ activeFeatures]).andReturn(active_features);
    CreateViewController();
    view_controller_.view.frame =
        CGRectMake(0, 0, kTestViewWidth, kTestViewHeight);
    [view_controller_.view layoutIfNeeded];
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  PageActionMenuViewController* view_controller_;

  id mock_mutator_;
  id mock_delegate_;
  id mock_page_action_menu_handler_;
  id mock_lens_overlay_handler_;
  id mock_reader_mode_handler_;
  id mock_reader_mode_options_handler_;
};

// Tests that the view controller correctly stores its injected dependencies.
TEST_F(PageActionMenuViewControllerTest, Initialization) {
  EXPECT_NE(view_controller_, nil);
  EXPECT_EQ(view_controller_.mutator, mock_mutator_);
  EXPECT_EQ(view_controller_.delegate, mock_delegate_);
  EXPECT_EQ(view_controller_.pageActionMenuHandler,
            mock_page_action_menu_handler_);
  EXPECT_EQ(view_controller_.lensOverlayHandler, mock_lens_overlay_handler_);
  EXPECT_EQ(view_controller_.readerModeHandler, mock_reader_mode_handler_);
  EXPECT_EQ(view_controller_.readerModeOptionsHandler,
            mock_reader_mode_options_handler_);
}

// Tests that the view loads successfully.
TEST_F(PageActionMenuViewControllerTest, ViewDidLoad) {
  [view_controller_ loadViewIfNeeded];
  EXPECT_NE(view_controller_.view, nil);
}

// Tests that the Gemini button is enabled and fully opaque when Gemini is
// available for the current page.
TEST_F(PageActionMenuViewControllerTest,
       PageLoadStatusChanged_GeminiAvailable) {
  PageActionMenuContentEntryPoint* entryPoint =
      [[PageActionMenuContentEntryPoint alloc] initWithEnabled:YES];
  OCMStub([mock_mutator_ geminiEntryPoint]).andReturn(entryPoint);
  OCMStub([mock_mutator_ shouldShowFeatureEntryPoints]).andReturn(YES);

  [view_controller_ loadViewIfNeeded];

  // Access the private button via accessibility identifier.
  UIButton* geminiButton = FindViewById<UIButton>(
      view_controller_.view, kAIHubAskGeminiButtonAccessibilityIdentifier);
  EXPECT_NE(geminiButton, nil);

  [view_controller_ pageLoadStatusChanged];

  EXPECT_TRUE(geminiButton.enabled);
  EXPECT_TRUE(geminiButton.userInteractionEnabled);
  EXPECT_NEAR(geminiButton.alpha, 1.0, 0.001);
}

// Tests that the Gemini button is disabled and semi-transparent when Gemini is
// not available for the current page.
TEST_F(PageActionMenuViewControllerTest,
       PageLoadStatusChanged_GeminiNotAvailable) {
  PageActionMenuContentEntryPoint* entryPoint =
      [[PageActionMenuContentEntryPoint alloc] initWithEnabled:NO];
  OCMStub([mock_mutator_ geminiEntryPoint]).andReturn(entryPoint);
  OCMStub([mock_mutator_ shouldShowFeatureEntryPoints]).andReturn(YES);

  [view_controller_ loadViewIfNeeded];

  UIButton* geminiButton = FindViewById<UIButton>(
      view_controller_.view, kAIHubAskGeminiButtonAccessibilityIdentifier);
  EXPECT_NE(geminiButton, nil);

  [view_controller_ pageLoadStatusChanged];

  EXPECT_FALSE(geminiButton.enabled);
  EXPECT_FALSE(geminiButton.userInteractionEnabled);
  EXPECT_NEAR(geminiButton.alpha, 0.5, 0.001);
}

// Tests that setting the selected font family updates the Reader Mode options
// button subtitle with the correct localized string.
TEST_F(PageActionMenuViewControllerTest, SetSelectedFontFamily) {
  OCMStub([mock_mutator_ isReaderModeActive]).andReturn(YES);
  [view_controller_ loadViewIfNeeded];

  [view_controller_
      setSelectedFontFamily:web_distiller::mojom::FontFamily::kSerif];
  NSString* expectedSubstring = l10n_util::GetNSString(
      IDS_IOS_READER_MODE_OPTIONS_FONT_FAMILY_SERIF_LABEL);

  UILabel* subtitleLabel =
      [view_controller_ valueForKey:@"readerModeOptionsButtonSubtitleLabel"];
  EXPECT_TRUE([subtitleLabel.text containsString:expectedSubstring]);

  [view_controller_
      setSelectedFontFamily:web_distiller::mojom::FontFamily::kSansSerif];
  expectedSubstring = l10n_util::GetNSString(
      IDS_IOS_READER_MODE_OPTIONS_FONT_FAMILY_SANS_SERIF_LABEL);
  EXPECT_TRUE([subtitleLabel.text containsString:expectedSubstring]);
  EXPECT_NE(subtitleLabel.superview, nil);
}

// Tests that tapping the dismiss button triggers the command to dismiss the
// page action menu.
TEST_F(PageActionMenuViewControllerTest, DismissButtonTapped) {
  [view_controller_ loadViewIfNeeded];
  OCMExpect(
      [mock_page_action_menu_handler_ dismissPageActionMenuWithCompletion:nil]);
  [view_controller_ dismissPageActionMenu];

  EXPECT_OCMOCK_VERIFY(mock_page_action_menu_handler_);
}

// Tests that tapping the Reader Mode options button calls the handler.
TEST_F(PageActionMenuViewControllerTest, ReaderModeOptionsButtonTapped) {
  OCMStub([mock_mutator_ isReaderModeActive]).andReturn(YES);
  [view_controller_ loadViewIfNeeded];

  OCMExpect([mock_reader_mode_options_handler_ showReaderModeOptions]);
  [view_controller_ handleReaderModeOptionsTapped:nil];

  EXPECT_OCMOCK_VERIFY(mock_reader_mode_options_handler_);
}

// Tests that tapping the button to hide Reader Mode dismisses the menu and
// calls the Reader Mode handler to hide it.
TEST_F(PageActionMenuViewControllerTest, HideReaderModeButtonTapped) {
  OCMStub([mock_mutator_ isReaderModeActive]).andReturn(YES);
  OCMStub([mock_mutator_ shouldShowFeatureEntryPoints]).andReturn(NO);
  [view_controller_ loadViewIfNeeded];

  // Expect the menu to be dismissed first, and then call the completion block.
  OCMExpect([mock_page_action_menu_handler_
                dismissPageActionMenuWithCompletion:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        void* raw_completion = nullptr;
        [invocation getArgument:&raw_completion atIndex:2];
        void (^completion)(void) = (__bridge void (^)(void))raw_completion;
        if (completion) {
          completion();
        }
      });
  OCMExpect([mock_reader_mode_handler_ hideReaderMode]);

  [view_controller_ handleReaderModeTapped:nil];

  EXPECT_OCMOCK_VERIFY(mock_page_action_menu_handler_);
  EXPECT_OCMOCK_VERIFY(mock_reader_mode_handler_);
}

// Tests that tapping the button to show Reader Mode dismisses the menu and
// calls the Reader Mode handler to show it from the AI Hub access point.
TEST_F(PageActionMenuViewControllerTest, ShowReaderModeButtonTapped) {
  OCMStub([mock_mutator_ isReaderModeActive]).andReturn(NO);
  PageActionMenuContentEntryPoint* entryPoint =
      [[PageActionMenuContentEntryPoint alloc] initWithEnabled:YES];
  OCMStub([mock_mutator_ readerModeEntryPoint]).andReturn(entryPoint);
  OCMStub([mock_mutator_ shouldShowFeatureEntryPoints]).andReturn(YES);
  [view_controller_ loadViewIfNeeded];

  OCMExpect([mock_page_action_menu_handler_
                dismissPageActionMenuWithCompletion:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        void* raw_completion = nullptr;
        [invocation getArgument:&raw_completion atIndex:2];
        void (^completion)(void) = (__bridge void (^)(void))raw_completion;
        if (completion) {
          completion();
        }
      });
  OCMExpect([mock_reader_mode_handler_
      showReaderModeFromAccessPoint:ReaderModeAccessPoint::kAIHub]);

  [view_controller_ handleReaderModeTapped:nil];

  EXPECT_OCMOCK_VERIFY(mock_page_action_menu_handler_);
  EXPECT_OCMOCK_VERIFY(mock_reader_mode_handler_);
}

// Tests that tapping the Lens button dismisses the menu and calls the Lens
// handler to create and show the Lens UI.
TEST_F(PageActionMenuViewControllerTest, LensButtonTapped) {
  PageActionMenuContentEntryPoint* entryPoint =
      [[PageActionMenuContentEntryPoint alloc] initWithEnabled:YES];
  OCMStub([mock_mutator_ lensEntryPointForTraitCollection:[OCMArg any]])
      .andReturn(entryPoint);
  OCMStub([mock_mutator_ shouldShowFeatureEntryPoints]).andReturn(YES);
  [view_controller_ loadViewIfNeeded];

  OCMExpect([mock_page_action_menu_handler_
                dismissPageActionMenuWithCompletion:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        void* raw_completion = nullptr;
        [invocation getArgument:&raw_completion atIndex:2];
        void (^completion)(void) = (__bridge void (^)(void))raw_completion;
        if (completion) {
          completion();
        }
      });
  OCMExpect([mock_lens_overlay_handler_
      createAndShowLensUI:YES
               entrypoint:LensOverlayEntrypoint::kAIHub
               completion:nil]);

  UIButton* lensButton = FindViewById<UIButton>(
      view_controller_.view, kAIHubLensButtonAccessibilityIdentifier);
  [view_controller_ handleLensEntryPointTapped:lensButton];

  EXPECT_OCMOCK_VERIFY(mock_page_action_menu_handler_);
  EXPECT_OCMOCK_VERIFY(mock_lens_overlay_handler_);
}

// Tests that tapping the Gemini button notifies the delegate to handle Gemini
// tap.
TEST_F(PageActionMenuViewControllerTest, GeminiButtonTapped) {
  PageActionMenuContentEntryPoint* entryPoint =
      [[PageActionMenuContentEntryPoint alloc] initWithEnabled:YES];
  OCMStub([mock_mutator_ geminiEntryPoint]).andReturn(entryPoint);
  OCMStub([mock_mutator_ shouldShowFeatureEntryPoints]).andReturn(YES);
  [view_controller_ loadViewIfNeeded];

  OCMExpect([mock_delegate_ viewControllerDidTapGemini:view_controller_]);

  UIButton* geminiButton = FindViewById<UIButton>(
      view_controller_.view, kAIHubAskGeminiButtonAccessibilityIdentifier);
  [view_controller_ handleGeminiTapped:geminiButton];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that loading the view with ineligibility reasons logs impressions.
TEST_F(PageActionMenuViewControllerTest, FooterRowShownMetric) {
  base::HistogramTester histogram_tester;
  ContentEntryPointUnavailabilityItem* item =
      [ContentEntryPointUnavailabilityItem geminiEnterprise];
  OCMStub([mock_mutator_ unavailabilityItemsForTraitCollection:[OCMArg any]])
      .andReturn(@[ item ]);

  [view_controller_ loadViewIfNeeded];
  [view_controller_ updateFooterContent];
  EXPECT_GT(histogram_tester.GetBucketCount(
                "IOS.PageActionMenu.Footer.RowShown",
                IOSPageActionMenuFooterReason::kGeminiEnterprise),
            0);
}

// Tests that loading the view without ineligibility reasons doesn't log
// impressions.
TEST_F(PageActionMenuViewControllerTest, FooterRowNotShownMetric) {
  base::HistogramTester histogram_tester;
  OCMStub([mock_mutator_ unavailabilityItemsForTraitCollection:[OCMArg any]])
      .andReturn(@[]);

  [view_controller_ loadViewIfNeeded];
  [view_controller_ updateFooterContent];
  histogram_tester.ExpectTotalCount("IOS.PageActionMenu.Footer.RowShown", 0);
}

// Tests that selecting a permission setting in the dropdown updates the mutator
// and refreshes the dropdown title and disclaimer label.
TEST_F(PageActionMenuViewControllerTest,
       PermissionDropdownSelectionUpdatesMutatorAndUI) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kPageActionMenu, kDomainLevelSitePermissions},
                                {});

  PageActionMenuFeature* cameraFeature = [[PageActionMenuFeature alloc]
      initWithFeatureType:PageActionMenuCameraPermission
                    title:@"Camera"
                     icon:[[UIImage alloc] init]
               actionType:PageActionMenuDropdownAction];
  cameraFeature.permissionSetting = PageActionMenuPermissionSetting::kAllowOnce;

  OCMStub([mock_mutator_ activeFeatures]).andReturn(@[ cameraFeature ]);
  OCMStub([mock_mutator_ currentSiteDomain]).andReturn(@"example.com");

  [view_controller_ loadViewIfNeeded];

  NSDictionary<NSNumber*, UIButton*>* dropdowns =
      [view_controller_ valueForKey:@"permissionDropdowns"];
  UIButton* dropdownButton = dropdowns[@(PageActionMenuCameraPermission)];
  ASSERT_TRUE(dropdownButton);

  NSString* allowedTitle =
      l10n_util::GetNSString(IDS_IOS_PERMISSIONS_SETTING_ALLOWED);
  NSString* allowedOnceTitle =
      l10n_util::GetNSString(IDS_IOS_PERMISSIONS_SETTING_ALLOWED_ONCE);
  NSString* notAllowedTitle =
      l10n_util::GetNSString(IDS_IOS_PERMISSIONS_SETTING_NOT_ALLOWED);

  EXPECT_NSEQ(dropdownButton.accessibilityValue, allowedOnceTitle);
  // All three settings are offered, with "Allowed once" in the middle.
  NSArray<NSString*>* expectedInitialTitles =
      @[ allowedTitle, allowedOnceTitle, notAllowedTitle ];
  EXPECT_NSEQ([dropdownButton.menu.children valueForKey:@"title"],
              expectedInitialTitles);

  NSDictionary<NSNumber*, UILabel*>* disclaimers =
      [view_controller_ valueForKey:@"permissionDisclaimers"];
  UILabel* disclaimerLabel = disclaimers[@(PageActionMenuCameraPermission)];
  ASSERT_TRUE(disclaimerLabel);
  EXPECT_TRUE([disclaimerLabel.text
      containsString:l10n_util::GetNSStringF(
                         IDS_IOS_AI_HUB_PERMISSION_SITE_EXPLANATION,
                         u"example.com")]);

  OCMExpect([mock_mutator_
      updatePermissionSetting:PageActionMenuPermissionSetting::kAlwaysAllow
                   forFeature:PageActionMenuCameraPermission]);

  [view_controller_
      didSelectPermissionSetting:PageActionMenuPermissionSetting::kAlwaysAllow
                      forFeature:PageActionMenuCameraPermission];

  EXPECT_OCMOCK_VERIFY(mock_mutator_);

  EXPECT_NSEQ(dropdownButton.accessibilityValue, allowedTitle);
  // "Allowed once" is still offered after switching away from it.
  EXPECT_NSEQ([dropdownButton.menu.children valueForKey:@"title"],
              expectedInitialTitles);
  EXPECT_TRUE([disclaimerLabel.text
      containsString:
          l10n_util::GetNSStringF(
              IDS_IOS_AI_HUB_CAMERA_PERMISSION_ALWAYS_ALLOWED_EXPLANATION,
              u"example.com")]);
}

// Tests that permissionStateChanged updates existing permission dropdowns in
// place when the underlying permission state changes.
TEST_F(PageActionMenuViewControllerTest, PermissionStateChangedUpdatesUI) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kPageActionMenu, kDomainLevelSitePermissions},
                                {});

  PageActionMenuFeature* cameraFeature = [[PageActionMenuFeature alloc]
      initWithFeatureType:PageActionMenuCameraPermission
                    title:@"Camera"
                     icon:[[UIImage alloc] init]
               actionType:PageActionMenuDropdownAction];
  cameraFeature.permissionSetting = PageActionMenuPermissionSetting::kAllowOnce;

  OCMStub([mock_mutator_ activeFeatures]).andReturn(@[ cameraFeature ]);
  OCMStub([mock_mutator_ currentSiteDomain]).andReturn(@"example.com");

  [view_controller_ loadViewIfNeeded];

  NSDictionary<NSNumber*, UIButton*>* dropdowns =
      [view_controller_ valueForKey:@"permissionDropdowns"];
  UIButton* dropdownButton = dropdowns[@(PageActionMenuCameraPermission)];
  ASSERT_TRUE(dropdownButton);

  cameraFeature.permissionSetting =
      PageActionMenuPermissionSetting::kNeverAllow;
  [view_controller_ permissionStateChanged];

  NSString* expectedSettingTitle =
      l10n_util::GetNSString(IDS_IOS_PERMISSIONS_SETTING_NOT_ALLOWED);
  EXPECT_NSEQ(dropdownButton.accessibilityValue, expectedSettingTitle);
}

// Tests that a single horizontal divider is shown when at least one active
// section appears above visible entry-point buttons, and omitted otherwise.
TEST_F(PageActionMenuViewControllerTest,
       ShowsHorizontalDividerAboveEntryPointsOnlyWithActiveSection) {
  PageActionMenuFeature* translate_feature = [[PageActionMenuFeature alloc]
      initWithFeatureType:PageActionMenuTranslate
                    title:@"Translate"
                     icon:[[UIImage alloc] init]
               actionType:PageActionMenuSettingsAction];

  LayoutMenu(/*reader_mode_active=*/true, @[], /*show_entry_points=*/true);
  EXPECT_EQ(FindHorizontalDividers(view_controller_.view).count, 1u);

  LayoutMenu(/*reader_mode_active=*/true, @[ translate_feature ],
             /*show_entry_points=*/true);
  EXPECT_EQ(FindHorizontalDividers(view_controller_.view).count, 1u);

  LayoutMenu(/*reader_mode_active=*/false, @[ translate_feature ],
             /*show_entry_points=*/true);
  EXPECT_EQ(FindHorizontalDividers(view_controller_.view).count, 1u);

  LayoutMenu(/*reader_mode_active=*/true, @[], /*show_entry_points=*/false);
  EXPECT_EQ(FindHorizontalDividers(view_controller_.view).count, 0u);

  LayoutMenu(/*reader_mode_active=*/false, @[ translate_feature ],
             /*show_entry_points=*/false);
  EXPECT_EQ(FindHorizontalDividers(view_controller_.view).count, 0u);

  LayoutMenu(/*reader_mode_active=*/false, @[], /*show_entry_points=*/true);
  EXPECT_EQ(FindHorizontalDividers(view_controller_.view).count, 0u);
}

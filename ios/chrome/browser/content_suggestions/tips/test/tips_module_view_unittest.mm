// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/tips/ui/tips_module_view.h"

#import <Foundation/Foundation.h>

#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "components/segmentation_platform/embedder/home_modules/tips_manager/constants.h"
#import "components/segmentation_platform/public/features.h"
#import "ios/chrome/browser/content_suggestions/tips/ui/tips_module_config.h"
#import "ios/chrome/browser/content_suggestions/ui/cells/icon_detail_view.h"
#import "ios/chrome/browser/content_suggestions/ui/cells/icon_view.h"
#import "ios/chrome/browser/content_suggestions/ui/cells/icon_view_configuration.h"
#import "ios/chrome/browser/shared/ui/buildflags.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"

using chrome_test_util::ExpectUniqueSubview;
using l10n_util::GetNSString;
using segmentation_platform::TipIdentifier;

// Tests the `TipsModuleView` and subviews.
class TipsModuleViewTest : public PlatformTest {
 public:
  TipsModuleViewTest() {
    _superview = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 200, 200)];

    _window = [[UIWindow alloc]
        initWithWindowScene:chrome_test_util::GetAnyWindowScene()];

    [_window addSubview:_superview];

    UIView.animationsEnabled = NO;
  }

  // Expects a subview with the given `accessibility_id` to either exist or
  // or not.
  void ExpectSubview(NSString* accessibility_id, bool exists) {
    UIView* subview =
        chrome_test_util::FindViewById(_superview, accessibility_id);

    if (exists) {
      EXPECT_NE(subview, nil);
    } else {
      EXPECT_EQ(subview, nil);
    }
  }

 protected:
  base::test::SingleThreadTaskEnvironment _task_environment;
  UIWindow* _window;
  UIView* _superview;
};

// Tests that the module can be initialized, create subviews, and that the
// correct module state is displayed.
TEST_F(TipsModuleViewTest, DisplaysModuleWithDefaultState) {
  TipsModuleConfig* config = [[TipsModuleConfig alloc]
      initWithTipIdentifier:TipIdentifier::kLensTranslate];

  TipsModuleView* view = [[TipsModuleView alloc] initWithConfig:config];

  [_superview addSubview:view];

  // It should initially display one item, i.e. the hero-cell default layout
  // item.
  ExpectUniqueSubview<IconDetailView>(_superview);

  ExpectSubview(@"kTipsModuleViewID", true);
  ExpectSubview(@"kLensTranslateAccessibilityID", true);
  ExpectSubview(@"kLensShopAccessibilityID", false);
}

// Tests that the module displays the correct accessibility identifier for
// each tip type.
TEST_F(TipsModuleViewTest, DisplaysCorrectAccessibilityIdentifier) {
  std::vector<TipIdentifier> tips = {
      TipIdentifier::kLensSearch,           TipIdentifier::kLensShop,
      TipIdentifier::kLensTranslate,        TipIdentifier::kAddressBarPosition,
      TipIdentifier::kSavePasswords,        TipIdentifier::kAutofillPasswords,
      TipIdentifier::kEnhancedSafeBrowsing, TipIdentifier::kGemini,
  };

  std::vector<NSString*> identifiers = {
      @"kLensSearchAccessibilityID",
      @"kLensShopAccessibilityID",
      @"kLensTranslateAccessibilityID",
      @"kAddressBarPositionAccessibilityID",
      @"kSavePasswordsAccessibilityID",
      @"kAutofillPasswordsAccessibilityID",
      @"kEnhancedSafeBrowsingAccessibilityID",
      @"kGeminiTipAccessibilityID",
  };

  ASSERT_EQ(tips.size(), identifiers.size());

  for (size_t i = 0; i < tips.size(); ++i) {
    TipsModuleConfig* config =
        [[TipsModuleConfig alloc] initWithTipIdentifier:tips[i]];

    TipsModuleView* view = [[TipsModuleView alloc] initWithConfig:config];

    [_superview addSubview:view];

    ExpectSubview(identifiers[i], true);
  }
}

// Tests that the module displays the correct number of subviews for each tip
// type.
TEST_F(TipsModuleViewTest, DisplaysCorrectNumberOfSubviews) {
  // Currently, all tips display one item, i.e. the hero-cell default layout
  // item. If a new tip is added with more than one item, this test should be
  // updated.
  std::vector<TipIdentifier> tips = {
      TipIdentifier::kLensSearch,           TipIdentifier::kLensShop,
      TipIdentifier::kLensTranslate,        TipIdentifier::kAddressBarPosition,
      TipIdentifier::kSavePasswords,        TipIdentifier::kAutofillPasswords,
      TipIdentifier::kEnhancedSafeBrowsing, TipIdentifier::kGemini,
  };

  for (TipIdentifier tip : tips) {
    TipsModuleConfig* config =
        [[TipsModuleConfig alloc] initWithTipIdentifier:tip];

    TipsModuleView* view = [[TipsModuleView alloc] initWithConfig:config];

    [_superview addSubview:view];

    ExpectUniqueSubview<IconDetailView>(_superview);
    ExpectUniqueSubview<IconView>(_superview);
    ExpectUniqueSubview<TipsModuleView>(_superview);

    [view removeFromSuperview];
  }
}

// Tests that the Gemini tip displays the expected title, accessibility
// identifier, icon configuration, and default subheader copy for each
// `subheader_variant` value when the user has not opted in.
TEST_F(TipsModuleViewTest, DisplaysGeminiTipWithDefaultSubheaderVariants) {
  struct TestCase {
    const char* variant_param;
    int expected_description_id;
  };
  constexpr TestCase kTestCases[] = {
      {"0", IDS_IOS_MAGIC_STACK_TIP_GEMINI_DESCRIPTION_CUJS},
      {"1", IDS_IOS_MAGIC_STACK_TIP_GEMINI_DESCRIPTION_TAB_SHARING},
      {"2", IDS_IOS_MAGIC_STACK_TIP_GEMINI_DESCRIPTION_MULTI_TAB},
  };

  NSString* expected_title = GetNSString(IDS_IOS_MAGIC_STACK_TIP_GEMINI_TITLE);
  for (const TestCase& test_case : kTestCases) {
    SCOPED_TRACE(test_case.variant_param);
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        segmentation_platform::features::kMagicStackGeminiTipIos,
        {{segmentation_platform::features::
              kMagicStackGeminiTipIosSubheaderVariantParam,
          test_case.variant_param}});

    TipsModuleConfig* config =
        [[TipsModuleConfig alloc] initWithTipIdentifier:TipIdentifier::kGemini];
    config.isGeminiOptedIn = NO;

    NSString* expected_description =
        GetNSString(test_case.expected_description_id);
    EXPECT_NSEQ(expected_title, config.titleText);
    EXPECT_NSEQ(expected_description, config.descriptionText);
    EXPECT_NSEQ(@"kGeminiTipAccessibilityID", config.accessibilityIdentifier);
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
    EXPECT_EQ(IconViewSourceType::kImage, config.iconSource);
    EXPECT_NSEQ(@"gemini_tip", config.iconName);
    EXPECT_EQ(56, config.iconWidth);
    EXPECT_EQ(nil, config.symbolBackgroundColor);
#else
    EXPECT_EQ(IconViewSourceType::kSymbol, config.iconSource);
    EXPECT_EQ(SymbolGeminiNonBrandedLogo, config.symbol);
#endif  // BUILDFLAG(IOS_USE_BRANDED_ASSETS)

    TipsModuleView* view = [[TipsModuleView alloc] initWithConfig:config];
    [_superview addSubview:view];

    UIView* detail_view = chrome_test_util::FindViewById(
        _superview, @"kGeminiTipAccessibilityID");
    ASSERT_NE(detail_view, nil);
    NSString* expected_label = [NSString
        stringWithFormat:@"%@, %@", expected_title, expected_description];
    EXPECT_NSEQ(expected_label, detail_view.accessibilityLabel);

    [view removeFromSuperview];
  }
}

// Tests that the Gemini tip always displays the Alt Tab Sharing subheader copy
// when `isGeminiOptedIn` is YES regardless of `subheader_variant`.
TEST_F(TipsModuleViewTest,
       DisplaysGeminiTipWithOptedInSubheaderForAllVariants) {
  constexpr const char* kVariants[] = {"0", "1", "2"};
  NSString* expected_title = GetNSString(IDS_IOS_MAGIC_STACK_TIP_GEMINI_TITLE);
  NSString* expected_description =
      GetNSString(IDS_IOS_MAGIC_STACK_TIP_GEMINI_DESCRIPTION_TAB_SHARING);

  for (const char* variant : kVariants) {
    SCOPED_TRACE(variant);
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        segmentation_platform::features::kMagicStackGeminiTipIos,
        {{segmentation_platform::features::
              kMagicStackGeminiTipIosSubheaderVariantParam,
          variant}});

    TipsModuleConfig* config =
        [[TipsModuleConfig alloc] initWithTipIdentifier:TipIdentifier::kGemini];
    config.isGeminiOptedIn = YES;

    EXPECT_NSEQ(expected_title, config.titleText);
    EXPECT_NSEQ(expected_description, config.descriptionText);

    TipsModuleView* view = [[TipsModuleView alloc] initWithConfig:config];
    [_superview addSubview:view];

    UIView* detail_view = chrome_test_util::FindViewById(
        _superview, @"kGeminiTipAccessibilityID");
    ASSERT_NE(detail_view, nil);
    NSString* expected_label = [NSString
        stringWithFormat:@"%@, %@", expected_title, expected_description];
    EXPECT_NSEQ(expected_label, detail_view.accessibilityLabel);

    [view removeFromSuperview];
  }
}

// Tests that `-copyWithZone:` preserves `isGeminiOptedIn` and its resulting
// description text.
TEST_F(TipsModuleViewTest, CopiesGeminiOptedInState) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      segmentation_platform::features::kMagicStackGeminiTipIos,
      {{segmentation_platform::features::
            kMagicStackGeminiTipIosSubheaderVariantParam,
        "2"}});

  TipsModuleConfig* default_config =
      [[TipsModuleConfig alloc] initWithTipIdentifier:TipIdentifier::kGemini];
  default_config.isGeminiOptedIn = NO;
  TipsModuleConfig* default_copy = [default_config copy];
  EXPECT_FALSE(default_copy.isGeminiOptedIn);
  EXPECT_NSEQ(GetNSString(IDS_IOS_MAGIC_STACK_TIP_GEMINI_DESCRIPTION_MULTI_TAB),
              default_copy.descriptionText);

  TipsModuleConfig* opted_in_config =
      [[TipsModuleConfig alloc] initWithTipIdentifier:TipIdentifier::kGemini];
  opted_in_config.isGeminiOptedIn = YES;
  TipsModuleConfig* opted_in_copy = [opted_in_config copy];
  EXPECT_TRUE(opted_in_copy.isGeminiOptedIn);
  EXPECT_NSEQ(
      GetNSString(IDS_IOS_MAGIC_STACK_TIP_GEMINI_DESCRIPTION_TAB_SHARING),
      opted_in_copy.descriptionText);
}

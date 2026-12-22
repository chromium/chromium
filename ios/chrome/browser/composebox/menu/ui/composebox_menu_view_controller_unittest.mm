// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/menu/ui/composebox_menu_view_controller.h"

#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "base/test/scoped_feature_list.h"
#import "base/unguessable_token.h"
#import "components/omnibox/common/omnibox_features.h"
#import "ios/chrome/browser/composebox/menu/coordinator/composebox_menu_shared_tab.h"
#import "ios/chrome/browser/composebox/menu/ui/composebox_menu_attachment_cell.h"
#import "ios/chrome/browser/composebox/menu/ui/composebox_menu_header_view.h"
#import "ios/chrome/browser/composebox/menu/ui/composebox_menu_item.h"
#import "ios/chrome/browser/composebox/menu/ui/composebox_menu_item_type.h"
#import "ios/chrome/browser/composebox/menu/ui/composebox_menu_list_cell.h"
#import "ios/chrome/browser/composebox/menu/ui/composebox_menu_page_view_controller.h"
#import "ios/chrome/browser/composebox/public/composebox_attachment_option.h"
#import "ios/chrome/browser/composebox/shared/ui/composebox_ui_constants.h"
#import "ios/chrome/browser/composebox/ui/composebox_favicons_accordion_view.h"
#import "ios/chrome/browser/composebox/ui/composebox_model_item.h"
#import "ios/chrome/browser/composebox/ui/composebox_ui_config.h"
#import "ios/chrome/browser/composebox/ui/composebox_ui_input_state.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

// iPhone 16 screen width in points.
const CGFloat kIPhoneScreenWidth = 393.0f;
// iPhone SE screen width in points.
const CGFloat kIPhoneSEScreenWidth = 375.0f;
// Standard test view height.
const CGFloat kTestViewHeight = 600.0f;

using ComposeboxMenuViewControllerTest = PlatformTest;

UICollectionView* CollectionViewForMenu(ComposeboxMenuViewController* menu) {
  return [(ComposeboxMenuPageViewController*)
              menu.topViewController collectionView];
}

// Helper to create a dummy UIImage for testing.
UIImage* CreateTestImage() {
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(10, 10)];
  return [renderer imageWithActions:^(UIGraphicsImageRendererContext* context) {
    UIRectFill(CGRectMake(0, 0, 10, 10));
  }];
}

// Returns whether `view` has a `UILargeContentViewerInteraction`.
BOOL HasLargeContentViewerInteraction(UIView* view) {
  for (id<UIInteraction> interaction in view.interactions) {
    if ([interaction isKindOfClass:[UILargeContentViewerInteraction class]]) {
      return YES;
    }
  }
  return NO;
}

// Tests that the Shared Tabs cell is configured without a leading image, with
// the comma-joined domain subtitle, and with a trailing favicons accordion view
// alongside the disclosure indicator.
TEST_F(ComposeboxMenuViewControllerTest, TestSharedTabsCellConfiguration) {
  ComposeboxMenuViewController* viewController =
      [[ComposeboxMenuViewController alloc] init];
  viewController.view.frame =
      CGRectMake(0, 0, kIPhoneScreenWidth, kTestViewHeight);

  ComposeboxUIInputState* inputState = [[ComposeboxUIInputState alloc] init];
  inputState.uiConfig = [ComposeboxUIConfig localFallbackUIConfig];
  inputState.allowedAttachments = {
      ComposeboxAttachmentOption::kCurrentTab,
      ComposeboxAttachmentOption::kTab,
  };
  inputState.sharedTabs = @[
    [[ComposeboxMenuSharedTab alloc]
                initWithURL:GURL("https://www.alltrails.com/parks")
                      title:@"AllTrails"
        inputItemIdentifier:base::UnguessableToken::Create()
                    favicon:CreateTestImage()],
    [[ComposeboxMenuSharedTab alloc]
                initWithURL:GURL("https://www.nps.gov/yose")
                      title:@"NPS"
        inputItemIdentifier:base::UnguessableToken::Create()
                    favicon:nil],
  ];

  [viewController setUIInputState:inputState];
  [viewController.view layoutIfNeeded];
  [CollectionViewForMenu(viewController) layoutIfNeeded];

  UICollectionView* collectionView = CollectionViewForMenu(viewController);
  ASSERT_NE(collectionView, nil);
  ASSERT_EQ(collectionView.numberOfSections, 2);
  ASSERT_EQ([collectionView numberOfItemsInSection:1], 1);

  NSIndexPath* sharedTabsIndexPath = [NSIndexPath indexPathForItem:0
                                                         inSection:1];
  UICollectionViewCell* rawCell =
      [collectionView cellForItemAtIndexPath:sharedTabsIndexPath];
  ASSERT_TRUE([rawCell isKindOfClass:[ComposeboxMenuListCell class]]);
  ComposeboxMenuListCell* cell = static_cast<ComposeboxMenuListCell*>(rawCell);

  ASSERT_TRUE([cell.contentConfiguration
      isKindOfClass:[UIListContentConfiguration class]]);
  UIListContentConfiguration* contentConfig =
      static_cast<UIListContentConfiguration*>(cell.contentConfiguration);
  EXPECT_EQ(contentConfig.image, nil);
  EXPECT_NSEQ(contentConfig.text,
              l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_MENU_SHARED_TABS));
  EXPECT_NSEQ(contentConfig.secondaryText, @"alltrails.com, nps.gov");
  EXPECT_EQ(contentConfig.secondaryTextProperties.numberOfLines, 0);

  ASSERT_EQ(cell.accessories.count, 2u);
  EXPECT_TRUE([cell.accessories[0]
      isKindOfClass:[UICellAccessoryDisclosureIndicator class]]);
  ASSERT_TRUE(
      [cell.accessories[1] isKindOfClass:[UICellAccessoryCustomView class]]);
  UICellAccessoryCustomView* customAccessory =
      static_cast<UICellAccessoryCustomView*>(cell.accessories[1]);
  EXPECT_EQ(customAccessory.placement, UICellAccessoryPlacementTrailing);
  EXPECT_EQ(customAccessory.reservedLayoutWidth, 0.0);
  ASSERT_TRUE([customAccessory.customView
      isKindOfClass:[ComposeboxFaviconsAccordionView class]]);
  ComposeboxFaviconsAccordionView* faviconsView =
      static_cast<ComposeboxFaviconsAccordionView*>(customAccessory.customView);
  EXPECT_EQ(faviconsView.arrangedSubviews.count, 2u);
}

// Tests that section header views allow multi-line titles.
TEST_F(ComposeboxMenuViewControllerTest, TestSectionHeaderViewMultiLine) {
  ComposeboxMenuHeaderView* headerView =
      [[ComposeboxMenuHeaderView alloc] initWithFrame:CGRectZero];
  EXPECT_EQ(headerView.label.numberOfLines, 0);
}

// Tests that when 5 attachment items are present, each button is wider than or
// equal to the 60 pt minimum width, and all buttons fit across the screen
// without requiring horizontal scrolling.
TEST_F(ComposeboxMenuViewControllerTest,
       TestFiveAttachmentItemsFitWithoutScrolling) {
  ComposeboxMenuViewController* viewController =
      [[ComposeboxMenuViewController alloc] init];
  viewController.view.frame =
      CGRectMake(0, 0, kIPhoneScreenWidth, kTestViewHeight);

  ComposeboxUIInputState* inputState = [[ComposeboxUIInputState alloc] init];
  inputState.uiConfig = [ComposeboxUIConfig localFallbackUIConfig];
  inputState.allowedAttachments = {
      ComposeboxAttachmentOption::kCurrentTab,
      ComposeboxAttachmentOption::kTab,
      ComposeboxAttachmentOption::kCamera,
      ComposeboxAttachmentOption::kGallery,
      ComposeboxAttachmentOption::kFile,
  };

  [viewController setUIInputState:inputState];
  [viewController.view layoutIfNeeded];

  UICollectionView* collectionView = CollectionViewForMenu(viewController);
  ASSERT_NE(collectionView, nil);
  ASSERT_GE(collectionView.numberOfSections, 1);
  EXPECT_EQ([collectionView numberOfItemsInSection:0], 5);

  NSIndexPath* firstIndexPath = [NSIndexPath indexPathForItem:0 inSection:0];
  UICollectionViewLayoutAttributes* attributes =
      [collectionView layoutAttributesForItemAtIndexPath:firstIndexPath];
  ASSERT_NE(attributes, nil);

  // On 393 pt screen (available width 361 pt), (361 - 24) / 5 = 67.4 pt, which
  // pixel-aligns to ~67.33 pt on @3x screens.
  EXPECT_GE(attributes.frame.size.width, 60.0f);
  EXPECT_NEAR(attributes.frame.size.width, 67.4f, 0.5f);
}

// Tests that when 6 attachment items are present (e.g. with Drive enabled),
// each button is clamped to the 60 pt minimum width instead of shrinking to
// 55 pt, and the total content width exceeds the available container width to
// enable horizontal scrolling.
TEST_F(ComposeboxMenuViewControllerTest,
       TestSixAttachmentItemsEnforceMinimumWidth) {
  base::test::ScopedFeatureList scopedFeatureList;
  scopedFeatureList.InitAndEnableFeature(
      omnibox::kComposeboxDriveContextMenuOption);

  ComposeboxMenuViewController* viewController =
      [[ComposeboxMenuViewController alloc] init];
  viewController.view.frame =
      CGRectMake(0, 0, kIPhoneScreenWidth, kTestViewHeight);

  ComposeboxUIInputState* inputState = [[ComposeboxUIInputState alloc] init];
  inputState.uiConfig = [ComposeboxUIConfig localFallbackUIConfig];
  inputState.allowedAttachments = {
      ComposeboxAttachmentOption::kCurrentTab,
      ComposeboxAttachmentOption::kTab,
      ComposeboxAttachmentOption::kCamera,
      ComposeboxAttachmentOption::kGallery,
      ComposeboxAttachmentOption::kFile,
      ComposeboxAttachmentOption::kDrive,
  };

  [viewController setUIInputState:inputState];
  [viewController.view layoutIfNeeded];

  UICollectionView* collectionView = CollectionViewForMenu(viewController);
  ASSERT_NE(collectionView, nil);
  ASSERT_GE(collectionView.numberOfSections, 1);
  EXPECT_EQ([collectionView numberOfItemsInSection:0], 6);

  NSIndexPath* firstIndexPath = [NSIndexPath indexPathForItem:0 inSection:0];
  UICollectionViewLayoutAttributes* firstAttributes =
      [collectionView layoutAttributesForItemAtIndexPath:firstIndexPath];
  ASSERT_NE(firstAttributes, nil);

  // Natural item width would be (361 - 30) / 6 = 55 pt, but must be clamped to
  // 60 pt.
  EXPECT_EQ(firstAttributes.frame.size.width, 60.0f);

  NSIndexPath* lastIndexPath = [NSIndexPath indexPathForItem:5 inSection:0];
  UICollectionViewLayoutAttributes* lastAttributes =
      [collectionView layoutAttributesForItemAtIndexPath:lastIndexPath];
  ASSERT_NE(lastAttributes, nil);
  EXPECT_EQ(lastAttributes.frame.size.width, 60.0f);

  // Total content width for 6 items is 6 * 60 + 5 * 6 = 390 pt, which exceeds
  // the 361 pt available width (393 - 32 padding).
  CGFloat totalContentWidth = CGRectGetMaxX(lastAttributes.frame) -
                              CGRectGetMinX(firstAttributes.frame);
  EXPECT_GT(totalContentWidth, 361.0f);
}

// Tests that on smaller screens like iPhone SE (375 pt width), 6 items still
// maintain the 60 pt minimum width.
TEST_F(ComposeboxMenuViewControllerTest,
       TestSixAttachmentItemsOnSmallScreensEnforceMinimumWidth) {
  base::test::ScopedFeatureList scopedFeatureList;
  scopedFeatureList.InitAndEnableFeature(
      omnibox::kComposeboxDriveContextMenuOption);

  ComposeboxMenuViewController* viewController =
      [[ComposeboxMenuViewController alloc] init];
  viewController.view.frame =
      CGRectMake(0, 0, kIPhoneSEScreenWidth, kTestViewHeight);

  ComposeboxUIInputState* inputState = [[ComposeboxUIInputState alloc] init];
  inputState.uiConfig = [ComposeboxUIConfig localFallbackUIConfig];
  inputState.allowedAttachments = {
      ComposeboxAttachmentOption::kCurrentTab,
      ComposeboxAttachmentOption::kTab,
      ComposeboxAttachmentOption::kCamera,
      ComposeboxAttachmentOption::kGallery,
      ComposeboxAttachmentOption::kFile,
      ComposeboxAttachmentOption::kDrive,
  };

  [viewController setUIInputState:inputState];
  [viewController.view layoutIfNeeded];

  UICollectionView* collectionView = CollectionViewForMenu(viewController);
  ASSERT_NE(collectionView, nil);
  ASSERT_GE(collectionView.numberOfSections, 1);
  EXPECT_EQ([collectionView numberOfItemsInSection:0], 6);

  NSIndexPath* firstIndexPath = [NSIndexPath indexPathForItem:0 inSection:0];
  UICollectionViewLayoutAttributes* firstAttributes =
      [collectionView layoutAttributesForItemAtIndexPath:firstIndexPath];
  ASSERT_NE(firstAttributes, nil);

  // On iPhone SE (available width 343 pt), natural width would be
  // (343 - 30) / 6 = 52 pt, but must be clamped to 60 pt.
  EXPECT_EQ(firstAttributes.frame.size.width, 60.0f);
}

// Tests that model menu items are identified by their model, so that models
// sharing a label are distinct items.
TEST_F(ComposeboxMenuViewControllerTest, TestModelMenuItemIdentity) {
  ComposeboxModelItem* thinking = [[ComposeboxModelItem alloc]
      initWithModelMode:omnibox::ModelMode::MODEL_MODE_GEMINI_PRO
                  title:@"Thinking"
                   icon:nil
               selected:NO
               disabled:NO];
  ComposeboxModelItem* thinkingNoGenUI = [[ComposeboxModelItem alloc]
      initWithModelMode:omnibox::ModelMode::MODEL_MODE_GEMINI_PRO_NO_GEN_UI
                  title:@"Thinking"
                   icon:nil
               selected:NO
               disabled:NO];

  ComposeboxMenuItem* thinkingItem =
      [[ComposeboxMenuItem alloc] initWithModelItem:thinking];
  ComposeboxMenuItem* thinkingNoGenUIItem =
      [[ComposeboxMenuItem alloc] initWithModelItem:thinkingNoGenUI];

  EXPECT_EQ(thinkingItem.type, ComposeboxMenuItemType::kModel);
  EXPECT_EQ(thinkingItem.modelItem, thinking);
  EXPECT_NSEQ(thinkingItem.title, @"Thinking");
  EXPECT_NSNE(thinkingItem, thinkingNoGenUIItem);
  EXPECT_NSEQ(thinkingItem, [thinkingItem copy]);
}

// Tests that Drive has the expected accessibility identifier.
TEST_F(ComposeboxMenuViewControllerTest, TestDriveAccessibilityIdentifier) {
  EXPECT_NSEQ(AccessibilityIdentifierForMenuItemType(
                  ComposeboxMenuItemType::kAttachmentDrive),
              kComposeboxAttachDriveActionAccessibilityIdentifier);
}

// Tests that each attachment cell configures `UILargeContentViewer` with its
// title and SF Symbol.
TEST_F(ComposeboxMenuViewControllerTest,
       TestAttachmentCellsLargeContentViewer) {
  base::test::ScopedFeatureList scopedFeatureList;
  scopedFeatureList.InitAndEnableFeature(
      omnibox::kComposeboxDriveContextMenuOption);

  ComposeboxMenuViewController* viewController =
      [[ComposeboxMenuViewController alloc] init];
  viewController.view.frame =
      CGRectMake(0, 0, kIPhoneScreenWidth, kTestViewHeight);

  ComposeboxUIInputState* inputState = [[ComposeboxUIInputState alloc] init];
  inputState.uiConfig = [ComposeboxUIConfig localFallbackUIConfig];
  inputState.currentTabFavicon = CreateTestImage();
  inputState.allowedAttachments = {
      ComposeboxAttachmentOption::kCurrentTab,
      ComposeboxAttachmentOption::kTab,
      ComposeboxAttachmentOption::kCamera,
      ComposeboxAttachmentOption::kGallery,
      ComposeboxAttachmentOption::kFile,
      ComposeboxAttachmentOption::kDrive,
  };

  [viewController setUIInputState:inputState];
  [viewController.view layoutIfNeeded];
  [CollectionViewForMenu(viewController) layoutIfNeeded];

  UICollectionView* collectionView = CollectionViewForMenu(viewController);
  ASSERT_NE(collectionView, nil);
  ASSERT_GE(collectionView.numberOfSections, 1);
  ASSERT_EQ([collectionView numberOfItemsInSection:0], 6);

  for (NSInteger itemIndex = 0; itemIndex < 6; ++itemIndex) {
    SCOPED_TRACE(testing::Message() << "itemIndex=" << itemIndex);
    NSIndexPath* indexPath = [NSIndexPath indexPathForItem:itemIndex
                                                 inSection:0];
    UICollectionViewCell* rawCell =
        [collectionView cellForItemAtIndexPath:indexPath];
    ComposeboxMenuAttachmentCell* cell =
        base::apple::ObjCCastStrict<ComposeboxMenuAttachmentCell>(rawCell);
    ASSERT_NE(cell, nil);

    // Each attachment card must configure UILargeContentViewer with its title
    // and SF Symbol (never a bitmap favicon).
    EXPECT_TRUE(cell.showsLargeContentViewer);
    EXPECT_TRUE(cell.scalesLargeContentImage);
    EXPECT_TRUE(HasLargeContentViewerInteraction(cell));
    EXPECT_GT(cell.largeContentTitle.length, 0u);
    EXPECT_NSEQ(cell.largeContentTitle, cell.accessibilityLabel);
    ASSERT_NE(cell.largeContentImage, nil);
    EXPECT_TRUE(cell.largeContentImage.isSymbolImage);
    EXPECT_NE(cell.largeContentImage, inputState.currentTabFavicon);
  }
}

// Tests that preparing an attachment cell for reuse clears its Large Content
// Viewer properties.
TEST_F(ComposeboxMenuViewControllerTest,
       TestAttachmentCellPrepareForReuseClearsLargeContent) {
  ComposeboxMenuAttachmentCell* cell =
      [[ComposeboxMenuAttachmentCell alloc] initWithFrame:CGRectZero];
  ComposeboxMenuItem* item = [[ComposeboxMenuItem alloc]
      initWithTitle:@"Gallery"
              image:CreateTestImage()
               type:ComposeboxMenuItemType::kAttachmentGallery
           disabled:NO];
  [cell configureWithItem:item];
  ASSERT_NSEQ(cell.largeContentTitle, @"Gallery");
  ASSERT_NE(cell.largeContentImage, nil);

  [cell prepareForReuse];

  EXPECT_EQ(cell.largeContentTitle, nil);
  EXPECT_EQ(cell.largeContentImage, nil);
}

// Tests that the Shared Tabs cell keeps the "Shared tabs" accessibility label
// and exposes the shared tab count in `accessibilityValue`.
TEST_F(ComposeboxMenuViewControllerTest,
       SharedTabsCellExposesTabCountInAccessibilityValue) {
  ComposeboxMenuViewController* view_controller =
      [[ComposeboxMenuViewController alloc] init];
  view_controller.view.frame =
      CGRectMake(0, 0, kIPhoneScreenWidth, kTestViewHeight);

  ComposeboxUIInputState* input_state = [[ComposeboxUIInputState alloc] init];
  input_state.uiConfig = [ComposeboxUIConfig localFallbackUIConfig];
  input_state.sharedTabs = @[
    [[ComposeboxMenuSharedTab alloc]
                initWithURL:GURL("https://first.example.org")
                      title:@"First Tab"
        inputItemIdentifier:base::UnguessableToken::Create()
                    favicon:nil],
    [[ComposeboxMenuSharedTab alloc]
                initWithURL:GURL("https://second.example.org")
                      title:@"Second Tab"
        inputItemIdentifier:base::UnguessableToken::Create()
                    favicon:nil],
    [[ComposeboxMenuSharedTab alloc]
                initWithURL:GURL("https://third.example.org")
                      title:@"Third Tab"
        inputItemIdentifier:base::UnguessableToken::Create()
                    favicon:nil],
  ];

  [view_controller setUIInputState:input_state];
  [view_controller.view layoutIfNeeded];
  UICollectionView* collection_view = CollectionViewForMenu(view_controller);
  ASSERT_TRUE(collection_view);
  [collection_view layoutIfNeeded];

  ASSERT_EQ(collection_view.numberOfSections, 1);
  ASSERT_EQ([collection_view numberOfItemsInSection:0], 1);
  ComposeboxMenuListCell* cell =
      base::apple::ObjCCast<ComposeboxMenuListCell>([collection_view
          cellForItemAtIndexPath:[NSIndexPath indexPathForItem:0 inSection:0]]);
  ASSERT_TRUE(cell);
  EXPECT_TRUE(cell.isAccessibilityElement);
  EXPECT_NSEQ(cell.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_MENU_SHARED_TABS));
  EXPECT_NSEQ(cell.accessibilityValue, @"3");
}

// Tests that updating the shared tabs list updates the Shared Tabs cell's
// `accessibilityValue`.
TEST_F(ComposeboxMenuViewControllerTest,
       SharedTabsCellUpdatesAccessibilityValueWhenTabCountChanges) {
  ComposeboxMenuViewController* view_controller =
      [[ComposeboxMenuViewController alloc] init];
  view_controller.view.frame =
      CGRectMake(0, 0, kIPhoneScreenWidth, kTestViewHeight);

  ComposeboxMenuSharedTab* first_tab = [[ComposeboxMenuSharedTab alloc]
              initWithURL:GURL("https://first.example.org")
                    title:@"First Tab"
      inputItemIdentifier:base::UnguessableToken::Create()
                  favicon:nil];
  ComposeboxMenuSharedTab* second_tab = [[ComposeboxMenuSharedTab alloc]
              initWithURL:GURL("https://second.example.org")
                    title:@"Second Tab"
      inputItemIdentifier:base::UnguessableToken::Create()
                  favicon:nil];

  ComposeboxUIInputState* input_state = [[ComposeboxUIInputState alloc] init];
  input_state.uiConfig = [ComposeboxUIConfig localFallbackUIConfig];
  input_state.sharedTabs = @[ first_tab, second_tab ];

  [view_controller setUIInputState:input_state];
  [view_controller.view layoutIfNeeded];
  UICollectionView* collection_view = CollectionViewForMenu(view_controller);
  ASSERT_TRUE(collection_view);
  [collection_view layoutIfNeeded];
  ComposeboxMenuListCell* initial_cell =
      base::apple::ObjCCast<ComposeboxMenuListCell>([collection_view
          cellForItemAtIndexPath:[NSIndexPath indexPathForItem:0 inSection:0]]);
  ASSERT_TRUE(initial_cell);
  ASSERT_NSEQ(initial_cell.accessibilityValue, @"2");

  input_state.sharedTabs = @[ first_tab ];
  [view_controller setUIInputState:input_state];
  [collection_view layoutIfNeeded];

  ComposeboxMenuListCell* updated_cell =
      base::apple::ObjCCast<ComposeboxMenuListCell>([collection_view
          cellForItemAtIndexPath:[NSIndexPath indexPathForItem:0 inSection:0]]);
  ASSERT_TRUE(updated_cell);
  EXPECT_NSEQ(updated_cell.accessibilityValue, @"1");
}

// Tests that reconfiguring the menu from Shared Tabs to a non-shared-tabs list
// item clears `accessibilityValue` on `ComposeboxMenuListCell`.
TEST_F(ComposeboxMenuViewControllerTest,
       ReconfiguredListCellClearsSharedTabsAccessibilityValue) {
  ComposeboxMenuViewController* view_controller =
      [[ComposeboxMenuViewController alloc] init];
  view_controller.view.frame =
      CGRectMake(0, 0, kIPhoneScreenWidth, kTestViewHeight);

  ComposeboxUIInputState* input_state = [[ComposeboxUIInputState alloc] init];
  input_state.uiConfig = [ComposeboxUIConfig localFallbackUIConfig];
  input_state.sharedTabs = @[ [[ComposeboxMenuSharedTab alloc]
              initWithURL:GURL("https://first.example.org")
                    title:@"First Tab"
      inputItemIdentifier:base::UnguessableToken::Create()
                  favicon:nil] ];

  [view_controller setUIInputState:input_state];
  [view_controller.view layoutIfNeeded];
  UICollectionView* collection_view = CollectionViewForMenu(view_controller);
  ASSERT_TRUE(collection_view);
  [collection_view layoutIfNeeded];
  ComposeboxMenuListCell* shared_tabs_cell =
      base::apple::ObjCCast<ComposeboxMenuListCell>([collection_view
          cellForItemAtIndexPath:[NSIndexPath indexPathForItem:0 inSection:0]]);
  ASSERT_TRUE(shared_tabs_cell);
  ASSERT_NSEQ(shared_tabs_cell.accessibilityValue, @"1");

  input_state.sharedTabs = @[];
  [view_controller setUIInputState:input_state];
  [collection_view layoutIfNeeded];

  input_state.allowedTools = {ComposeboxMode::kImageGeneration};
  [view_controller setUIInputState:input_state];
  [collection_view layoutIfNeeded];

  ComposeboxMenuListCell* tool_cell =
      base::apple::ObjCCast<ComposeboxMenuListCell>([collection_view
          cellForItemAtIndexPath:[NSIndexPath indexPathForItem:0 inSection:0]]);
  ASSERT_TRUE(tool_cell);
  EXPECT_EQ(tool_cell.accessibilityValue, nil);
}

// Tests that reusing a `ComposeboxMenuListCell` for a tool item without a
// subtitle clears the previous item's `accessibilityHint`.
TEST_F(ComposeboxMenuViewControllerTest,
       ReconfiguredListCellClearsToolSubtitleAccessibilityHint) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kPlusButtonMenuStringUpdates);

  ComposeboxMenuViewController* view_controller =
      [[ComposeboxMenuViewController alloc] init];
  view_controller.view.frame =
      CGRectMake(0, 0, kIPhoneScreenWidth, kTestViewHeight);
  ComposeboxUIInputState* input_state = [[ComposeboxUIInputState alloc] init];
  input_state.uiConfig = [ComposeboxUIConfig localFallbackUIConfig];
  input_state.allowedTools = {ComposeboxMode::kAIM};

  [view_controller setUIInputState:input_state];
  [view_controller.view layoutIfNeeded];
  UICollectionView* collection_view = CollectionViewForMenu(view_controller);
  ASSERT_TRUE(collection_view);
  [collection_view layoutIfNeeded];
  ComposeboxMenuListCell* initial_cell =
      base::apple::ObjCCast<ComposeboxMenuListCell>([collection_view
          cellForItemAtIndexPath:[NSIndexPath indexPathForItem:0 inSection:0]]);
  ASSERT_TRUE(initial_cell);
  ASSERT_NSEQ(initial_cell.accessibilityHint,
              l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_MENU_SUBITITLE_AIM));

  input_state.allowedTools = {};
  [view_controller setUIInputState:input_state];
  [collection_view layoutIfNeeded];

  input_state.allowedTools = {ComposeboxMode::kDeepSearch};
  [view_controller setUIInputState:input_state];
  [collection_view layoutIfNeeded];

  ComposeboxMenuListCell* reused_cell =
      base::apple::ObjCCast<ComposeboxMenuListCell>([collection_view
          cellForItemAtIndexPath:[NSIndexPath indexPathForItem:0 inSection:0]]);
  ASSERT_EQ(reused_cell, initial_cell);
  EXPECT_EQ(reused_cell.accessibilityHint, nil);
}

// Tests that reading `preferredContentSize` before the top menu page's view is
// loaded returns `CGSizeZero` without loading the page's view.
TEST_F(ComposeboxMenuViewControllerTest,
       PreferredContentSizeBeforeViewLoadReturnsZeroWithoutLoadingView) {
  ComposeboxMenuViewController* view_controller =
      [[ComposeboxMenuViewController alloc] init];
  UIViewController* top_view_controller = view_controller.topViewController;
  ASSERT_NE(top_view_controller, nil);
  ASSERT_FALSE(top_view_controller.isViewLoaded);

  CGSize size = view_controller.preferredContentSize;

  EXPECT_FALSE(top_view_controller.isViewLoaded);
  EXPECT_TRUE(CGSizeEqualToSize(size, CGSizeZero));
}

// Tests that reading `preferredContentSize` while attached to a window with
// dirty layout does not synchronously trigger a layout pass on the view
// controller's root view (regression test for re-entrant
// `UISheetPresentationController` layout crashes).
TEST_F(ComposeboxMenuViewControllerTest,
       PreferredContentSizeDoesNotTriggerSynchronousLayout) {
  ScopedKeyWindow scoped_key_window;
  ComposeboxMenuViewController* view_controller =
      [[ComposeboxMenuViewController alloc] init];
  ComposeboxUIInputState* input_state = [[ComposeboxUIInputState alloc] init];
  input_state.uiConfig = [ComposeboxUIConfig localFallbackUIConfig];
  input_state.allowedTools = {ComposeboxMode::kAIM};
  [view_controller setUIInputState:input_state];
  [scoped_key_window.Get() setRootViewController:view_controller];
  [scoped_key_window.Get() layoutIfNeeded];
  ASSERT_NE(view_controller.view.window, nil);
  [view_controller.view setNeedsLayout];
  ASSERT_TRUE([view_controller.view.layer needsLayout]);

  CGSize size = view_controller.preferredContentSize;

  EXPECT_TRUE([view_controller.view.layer needsLayout]);
  EXPECT_GT(size.height, 0.0f);
}

// Tests that updating `setUIInputState:` updates `preferredContentSize` height
// after layout completes.
TEST_F(ComposeboxMenuViewControllerTest,
       PreferredContentSizeReflectsUpdatedInputStateHeightAfterLayout) {
  ComposeboxMenuViewController* view_controller =
      [[ComposeboxMenuViewController alloc] init];
  view_controller.view.frame =
      CGRectMake(0, 0, kIPhoneScreenWidth, kTestViewHeight);
  ComposeboxUIInputState* input_state = [[ComposeboxUIInputState alloc] init];
  input_state.uiConfig = [ComposeboxUIConfig localFallbackUIConfig];
  input_state.allowedTools = {ComposeboxMode::kAIM};
  [view_controller setUIInputState:input_state];
  [view_controller.view layoutIfNeeded];
  CGFloat initial_height = view_controller.preferredContentSize.height;
  ASSERT_GT(initial_height, 0.0f);

  input_state.allowedTools = {
      ComposeboxMode::kAIM,
      ComposeboxMode::kImageGeneration,
      ComposeboxMode::kDeepSearch,
      ComposeboxMode::kCanvas,
  };
  [view_controller setUIInputState:input_state];
  [view_controller.view layoutIfNeeded];

  EXPECT_GT(view_controller.preferredContentSize.height, initial_height);
}

}  // namespace

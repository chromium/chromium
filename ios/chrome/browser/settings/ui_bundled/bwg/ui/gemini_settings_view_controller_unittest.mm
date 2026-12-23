// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/bwg/ui/gemini_settings_view_controller.h"

#import "base/apple/foundation_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_settings_mutator.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/model/gemini_dynamic_settings_item.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/model/gemini_settings_action.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/model/gemini_settings_action_type.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/model/gemini_settings_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/model/gemini_settings_context.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/model/gemini_settings_metadata.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/utils/gemini_settings_metrics.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_multi_detail_text_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_switch_item.h"
#import "ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller_test.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_model.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_utils.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// Accessibility identifier for the Camera permission switch row.
NSString* const kCameraCellId = @"CameraCellId";
// Accessibility identifier for the Auto Browse row.
NSString* const kAutoBrowseCellId = @"AutoBrowseCellId";

class GeminiSettingsViewControllerTest
    : public LegacyChromeTableViewControllerTest {
 protected:
  LegacyChromeTableViewController* InstantiateController() override {
    GeminiSettingsViewController* viewController =
        [[GeminiSettingsViewController alloc]
            initWithStyle:ChromeTableViewStyle()];
    viewController.mutator = mutator_;
    return viewController;
  }

  void SetUp() override {
    LegacyChromeTableViewControllerTest::SetUp();
    mutator_ = OCMProtocolMock(@protocol(GeminiSettingsMutator));
  }

  GeminiSettingsViewController* GeminiController() {
    return base::apple::ObjCCastStrict<GeminiSettingsViewController>(
        controller());
  }

  // Returns the index path of the item matching `accessibility_id`, or `nil`
  // if no item matches.
  NSIndexPath* IndexPathForAccessibilityId(NSString* accessibility_id) {
    TableViewModel* model = controller().tableViewModel;
    for (NSInteger section = 0; section < [model numberOfSections]; ++section) {
      NSInteger item_count = [model numberOfItemsInSection:section];
      for (NSInteger row = 0; row < item_count; ++row) {
        NSIndexPath* indexPath = [NSIndexPath indexPathForRow:row
                                                    inSection:section];
        TableViewItem* item = [model itemAtIndexPath:indexPath];
        if ([item.accessibilityIdentifier isEqualToString:accessibility_id]) {
          return indexPath;
        }
      }
    }
    return nil;
  }

  id mutator_ = nil;
};

// Tests that the Camera row is rendered as an inline `TableViewSwitchItem` when
// Image Remix is available and updates the camera permission preference and
// user action metrics when toggled.
TEST_F(GeminiSettingsViewControllerTest, CameraPermissionSwitchToggle) {
  base::UserActionTester user_action_tester;
  OCMStub([mutator_ isImageRemixAvailable]).andReturn(YES);

  CreateController();
  [GeminiController() setCameraPermissionEnabled:YES];
  CheckController();

  NSIndexPath* cameraIndexPath = IndexPathForAccessibilityId(kCameraCellId);
  ASSERT_TRUE(cameraIndexPath);
  TableViewSwitchItem* cameraSwitchItem =
      base::apple::ObjCCast<TableViewSwitchItem>(
          [controller().tableViewModel itemAtIndexPath:cameraIndexPath]);
  ASSERT_TRUE(cameraSwitchItem);
  EXPECT_TRUE(cameraSwitchItem.isOn);

  UITableViewCell* cell = [controller() tableView:controller().tableView
                            cellForRowAtIndexPath:cameraIndexPath];
  UISwitch* switchView = chrome_test_util::FindViewByClass<UISwitch>(cell);
  ASSERT_TRUE(switchView);
  EXPECT_TRUE(switchView.isOn);

  OCMExpect([mutator_ setCameraPermissionPref:NO]);
  switchView.on = NO;
  [switchView sendActionsForControlEvents:UIControlEventValueChanged];

  EXPECT_OCMOCK_VERIFY(mutator_);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(
                "MobileGeminiCameraSettingsGeminiCameraPermissionToggledOff"));
}

// Tests that `setCameraPermissionEnabled:` reconfigures the Camera switch item
// after the view is loaded.
TEST_F(GeminiSettingsViewControllerTest,
       SetCameraPermissionEnabledReconfiguresSwitch) {
  OCMStub([mutator_ isImageRemixAvailable]).andReturn(YES);

  CreateController();
  [GeminiController() setCameraPermissionEnabled:YES];
  CheckController();

  NSIndexPath* cameraIndexPath = IndexPathForAccessibilityId(kCameraCellId);
  ASSERT_TRUE(cameraIndexPath);
  TableViewSwitchItem* cameraSwitchItem =
      base::apple::ObjCCast<TableViewSwitchItem>(
          [controller().tableViewModel itemAtIndexPath:cameraIndexPath]);
  ASSERT_TRUE(cameraSwitchItem);
  EXPECT_TRUE(cameraSwitchItem.isOn);

  [GeminiController() setCameraPermissionEnabled:NO];
  EXPECT_FALSE(cameraSwitchItem.isOn);
}

// Tests that the Camera section is omitted when Image Remix is unavailable and
// `setCameraPermissionEnabled:` is a safe no-op after the view is loaded.
TEST_F(GeminiSettingsViewControllerTest,
       CameraSectionOmittedWhenImageRemixUnavailable) {
  OCMStub([mutator_ isImageRemixAvailable]).andReturn(NO);

  CreateController();
  CheckController();

  EXPECT_FALSE(IndexPathForAccessibilityId(kCameraCellId));

  [GeminiController() setCameraPermissionEnabled:YES];
  EXPECT_FALSE(IndexPathForAccessibilityId(kCameraCellId));
}

// Tests that the Auto Browse row is shown when `IsGeminiActorEnabled()` is
// true and updates its On/Off trailing detail text via `setAutoBrowseEnabled:`.
TEST_F(GeminiSettingsViewControllerTest, AutoBrowseRowUpdatesTrailingDetail) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kPageActionMenu, kActorTools, kGeminiActor}, {});
  if (!IsGeminiActorEnabled()) {
    GTEST_SKIP() << "Gemini Actor is unsupported on this form factor.";
  }

  CreateController();
  [GeminiController() setAutoBrowseEnabled:YES];
  CheckController();

  NSIndexPath* autoBrowseIndexPath =
      IndexPathForAccessibilityId(kAutoBrowseCellId);
  ASSERT_TRUE(autoBrowseIndexPath);
  TableViewMultiDetailTextItem* autoBrowseItem =
      base::apple::ObjCCast<TableViewMultiDetailTextItem>(
          [controller().tableViewModel itemAtIndexPath:autoBrowseIndexPath]);
  ASSERT_TRUE(autoBrowseItem);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_SETTING_ON),
              autoBrowseItem.trailingDetailText);

  [GeminiController() setAutoBrowseEnabled:NO];
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_SETTING_OFF),
              autoBrowseItem.trailingDetailText);
}

// Tests that the Auto Browse row is omitted when `kGeminiActor` is disabled and
// `setAutoBrowseEnabled:` is a safe no-op.
TEST_F(GeminiSettingsViewControllerTest,
       AutoBrowseRowOmittedWhenGeminiActorDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({}, {kGeminiActor});

  CreateController();
  CheckController();

  EXPECT_FALSE(IndexPathForAccessibilityId(kAutoBrowseCellId));

  [GeminiController() setAutoBrowseEnabled:YES];
  EXPECT_FALSE(IndexPathForAccessibilityId(kAutoBrowseCellId));
}

// Tests that selecting the Auto Browse row notifies the presentation delegate.
TEST_F(GeminiSettingsViewControllerTest,
       AutoBrowseRowSelectionNotifiesPresentationDelegate) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kPageActionMenu, kActorTools, kGeminiActor}, {});
  if (!IsGeminiActorEnabled()) {
    GTEST_SKIP() << "Gemini Actor is unsupported on this form factor.";
  }

  CreateController();
  id presentation_delegate = OCMStrictProtocolMock(
      @protocol(GeminiSettingsViewControllerPresentationDelegate));
  GeminiController().presentationDelegate = presentation_delegate;
  CheckController();

  NSIndexPath* auto_browse_index_path =
      IndexPathForAccessibilityId(kAutoBrowseCellId);
  ASSERT_TRUE(auto_browse_index_path);

  OCMExpect([presentation_delegate
      geminiSettingsViewControllerDidSelectAutoBrowse:GeminiController()]);
  [GeminiController() tableView:controller().tableView
      performPrimaryActionForRowAtIndexPath:auto_browse_index_path];

  EXPECT_OCMOCK_VERIFY(presentation_delegate);
}

// Tests that a Manage Plan dynamic item uses a disclosure indicator, invokes
// its handler with the settings view controller when selected, and records
// shown/used metrics.
TEST_F(GeminiSettingsViewControllerTest,
       ManagePlanDynamicItemInvokesHandlerAndRecordsMetrics) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  CreateController();
  __block UIViewController* received_view_controller = nil;
  GeminiSettingsMetadata* metadata = [[GeminiSettingsMetadata alloc]
      initWithTitle:@"Manage your Google AI plan"
           subtitle:@"Choose the right Google AI plan based on your Gemini "
                    @"usage."
            context:GeminiSettingsContextManagePlan];
  GeminiSettingsAction* action = [[GeminiSettingsAction alloc]
        initWithType:GeminiSettingsActionTypeHandler
                 URL:nil
      viewController:nil
             handler:^(UIViewController* presentingViewController) {
               received_view_controller = presentingViewController;
             }];
  ASSERT_TRUE(action);
  GeminiDynamicSettingsItem* item =
      [[GeminiDynamicSettingsItem alloc] initWithType:kItemTypeEnumZero + 100
                                             metadata:metadata
                                               action:action];

  [GeminiController() updateDynamicSettingsItems:@[ item ]];
  histogram_tester.ExpectUniqueSample(
      "IOS.Gemini.DynamicSettings.ItemShown",
      static_cast<int>(IOSGeminiSettingsItem::kManagePlan), 1);

  NSIndexPath* index_path =
      IndexPathForAccessibilityId(kGeminiSettingsManagePlanIdentifier);
  ASSERT_TRUE(index_path);
  GeminiDynamicSettingsItem* rendered_item =
      base::apple::ObjCCast<GeminiDynamicSettingsItem>(
          [controller().tableViewModel itemAtIndexPath:index_path]);
  ASSERT_TRUE(rendered_item);
  EXPECT_EQ(UITableViewCellAccessoryDisclosureIndicator,
            rendered_item.accessoryType);

  [GeminiController() tableView:controller().tableView
      performPrimaryActionForRowAtIndexPath:index_path];

  EXPECT_EQ(GeminiController(), received_view_controller);
  histogram_tester.ExpectUniqueSample(
      "IOS.Gemini.DynamicSettings.ItemUsed",
      static_cast<int>(IOSGeminiSettingsItem::kManagePlan), 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "Settings.GeminiSettings.GeminiManagePlan"));
}

}  // namespace

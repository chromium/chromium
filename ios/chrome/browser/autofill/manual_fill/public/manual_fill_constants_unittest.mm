// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_constants.h"

#import <UIKit/UIKit.h>

#import "components/autofill/core/browser/data_model/autofill_ai/entity_type_names.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

// Test view controller allowing `presentingViewController` to be stubbed
// without requiring a live window presentation.
@interface TestManualFillViewController : UIViewController
@property(nonatomic, strong) UIViewController* stubbedPresentingViewController;
@end

@implementation TestManualFillViewController

- (UIViewController*)presentingViewController {
  if (self.stubbedPresentingViewController) {
    return self.stubbedPresentingViewController;
  }
  return self.parentViewController.presentingViewController;
}

@end

using ManualFillConstantsTest = PlatformTest;

// Tests that `shouldUsePopover:` does not query `modalPresentationStyle` on an
// unpresented view controller and falls back to its size class.
TEST_F(ManualFillConstantsTest,
       ShouldUsePopoverSkipsModalPresentationStyleWhenUnpresented) {
  UIViewController* view_controller = [[UIViewController alloc] init];
  id partial_mock = OCMPartialMock(view_controller);
  OCMReject([partial_mock modalPresentationStyle]);

  view_controller.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassCompact;
  view_controller.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;
  EXPECT_FALSE([ManualFillUtil shouldUsePopover:partial_mock]);

  view_controller.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassRegular;
  view_controller.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;
  EXPECT_TRUE([ManualFillUtil shouldUsePopover:partial_mock]);

  EXPECT_OCMOCK_VERIFY(partial_mock);
  [partial_mock stopMocking];
}

// Tests that `shouldUsePopover:` returns `NO` in compact width when
// `modalPresentationStyle` is `UIModalPresentationPopover` but the view
// controller is not presented.
TEST_F(ManualFillConstantsTest,
       ShouldUsePopoverIgnoresUnpresentedPopoverModalStyle) {
  TestManualFillViewController* view_controller =
      [[TestManualFillViewController alloc] init];
  view_controller.modalPresentationStyle = UIModalPresentationPopover;
  view_controller.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassCompact;
  view_controller.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;

  EXPECT_FALSE([ManualFillUtil shouldUsePopover:view_controller]);
}

// Tests that `shouldUsePopover:` returns `YES` for a presented popover view
// controller and its child view controller even when UIKit overrides the
// popover's `horizontalSizeClass` to compact.
TEST_F(ManualFillConstantsTest,
       ShouldUsePopoverReturnsYesForPresentedPopoverAndChild) {
  UIViewController* presenter = [[UIViewController alloc] init];
  TestManualFillViewController* parent =
      [[TestManualFillViewController alloc] init];
  parent.modalPresentationStyle = UIModalPresentationPopover;
  parent.stubbedPresentingViewController = presenter;
  parent.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  parent.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;

  TestManualFillViewController* child =
      [[TestManualFillViewController alloc] init];
  child.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  child.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
  [parent addChildViewController:child];
  [child didMoveToParentViewController:parent];

  EXPECT_TRUE([ManualFillUtil shouldUsePopover:parent]);
  EXPECT_TRUE([ManualFillUtil shouldUsePopover:child]);
}

// Tests that `shouldUsePopover:` falls back to size class when a presented view
// controller does not use `UIModalPresentationPopover`.
TEST_F(ManualFillConstantsTest,
       ShouldUsePopoverFallsBackToSizeClassForNonPopoverPresentation) {
  UIViewController* presenter = [[UIViewController alloc] init];
  TestManualFillViewController* view_controller =
      [[TestManualFillViewController alloc] init];
  view_controller.modalPresentationStyle = UIModalPresentationPageSheet;
  view_controller.stubbedPresentingViewController = presenter;

  view_controller.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassCompact;
  view_controller.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;
  EXPECT_FALSE([ManualFillUtil shouldUsePopover:view_controller]);

  view_controller.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassRegular;
  view_controller.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;
  EXPECT_TRUE([ManualFillUtil shouldUsePopover:view_controller]);
}

// Tests that `manualFillDataTypeFromEntityTypeName:` maps each Autofill AI
// entity type to its expected manual fallback category.
TEST_F(ManualFillConstantsTest,
       ManualFillDataTypeFromEntityTypeNameMapsAllAutofillAiCategories) {
  struct EntityCategoryTestCase {
    const char* name;
    autofill::EntityTypeName entity_type_name;
    manual_fill::ManualFillDataType expected_data_type;
  };
  constexpr EntityCategoryTestCase kTestCases[] = {
      {.name = "DriversLicense",
       .entity_type_name = autofill::EntityTypeName::kDriversLicense,
       .expected_data_type = manual_fill::ManualFillDataType::kIdentityDocs},
      {.name = "NationalIdCard",
       .entity_type_name = autofill::EntityTypeName::kNationalIdCard,
       .expected_data_type = manual_fill::ManualFillDataType::kIdentityDocs},
      {.name = "Passport",
       .entity_type_name = autofill::EntityTypeName::kPassport,
       .expected_data_type = manual_fill::ManualFillDataType::kIdentityDocs},
      {.name = "FlightReservation",
       .entity_type_name = autofill::EntityTypeName::kFlightReservation,
       .expected_data_type = manual_fill::ManualFillDataType::kTravel},
      {.name = "KnownTravelerNumber",
       .entity_type_name = autofill::EntityTypeName::kKnownTravelerNumber,
       .expected_data_type = manual_fill::ManualFillDataType::kTravel},
      {.name = "RedressNumber",
       .entity_type_name = autofill::EntityTypeName::kRedressNumber,
       .expected_data_type = manual_fill::ManualFillDataType::kTravel},
      {.name = "Vehicle",
       .entity_type_name = autofill::EntityTypeName::kVehicle,
       .expected_data_type = manual_fill::ManualFillDataType::kTravel},
      {.name = "Order",
       .entity_type_name = autofill::EntityTypeName::kOrder,
       .expected_data_type = manual_fill::ManualFillDataType::kShopping},
      {.name = "Shipment",
       .entity_type_name = autofill::EntityTypeName::kShipment,
       .expected_data_type = manual_fill::ManualFillDataType::kShopping},
  };

  for (const EntityCategoryTestCase& test_case : kTestCases) {
    SCOPED_TRACE(test_case.name);
    EXPECT_EQ(
        [ManualFillUtil
            manualFillDataTypeFromEntityTypeName:test_case.entity_type_name],
        test_case.expected_data_type);
  }
}

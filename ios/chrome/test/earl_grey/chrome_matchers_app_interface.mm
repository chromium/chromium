// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/test/earl_grey/chrome_matchers_app_interface.h"

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/ios/ios_util.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "components/safe_browsing/core/common/features.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/cells/signin_promo_view_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_constants.h"
#import "ios/chrome/browser/bookmarks/public/bookmarks_ui_constants.h"
#import "ios/chrome/browser/content_suggestions/public/content_suggestions_constants.h"
#import "ios/chrome/browser/content_suggestions/public/ntp_home_constants.h"
#import "ios/chrome/browser/download/ui/download_manager_constants.h"
#import "ios/chrome/browser/history/ui_bundled/history_ui_constants.h"
#import "ios/chrome/browser/incognito_interstitial/ui_bundled/incognito_interstitial_constants.h"
#import "ios/chrome/browser/location_bar/ui_bundled/location_bar_constants.h"
#import "ios/chrome/browser/location_bar/ui_bundled/location_bar_steady_view.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_constants.h"
#import "ios/chrome/browser/omnibox/public/omnibox_constants.h"
#import "ios/chrome/browser/omnibox/public/omnibox_popup_accessibility_identifier_constants.h"
#import "ios/chrome/browser/omnibox/public/omnibox_ui_features.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_text_field_ios.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_text_view_ios.h"
#import "ios/chrome/browser/popup_menu/public/popup_menu_constants.h"
#import "ios/chrome/browser/recent_tabs/public/recent_tabs_constants.h"
#import "ios/chrome/browser/settings/autofill/autofill_and_passwords/public/autofill_and_passwords_constants.h"
#import "ios/chrome/browser/settings/autofill/payments/ui/autofill_add_credit_card_view_controller.h"
#import "ios/chrome/browser/settings/clear_browsing_data/public/quick_delete_constants.h"
#import "ios/chrome/browser/settings/google_services/public/google_services_settings_constants.h"
#import "ios/chrome/browser/settings/manage_accounts/public/manage_accounts_table_view_controller_constants.h"
#import "ios/chrome/browser/settings/password/public/passwords_table_view_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/autofill/autofill_credit_card_table_view_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/autofill/autofill_profile_table_view_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/autofill/autofill_settings_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/notifications/notifications_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/notifications/tracking_price/tracking_price_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_settings/password_settings_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/privacy/privacy_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/privacy/privacy_table_view_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/safety_check/ui_swift.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_navigation_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_navigation_controller_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_root_table_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_table_view_controller_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/tabs/tabs_settings_constants.h"
#import "ios/chrome/browser/share_kit/model/test_constants.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_constants.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_switch_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_url_item.h"
#import "ios/chrome/browser/shared/ui/table_view/content_configuration/switch_content_view.h"
#import "ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_view.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/browser/tab_switcher/tab_strip/ui/swift_constants_for_objective_c.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/inactive_tabs/inactive_tabs_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_groups_constants.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/buttons_constants.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/primary_toolbar_view.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_constants.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/common/ui/button_stack/button_stack_constants.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/confirmation_alert/constants.h"
#import "ios/chrome/common/ui/promo_style/constants.h"
#import "ios/chrome/common/ui/util/ui_util.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/tab_test_util.h"
#import "ios/chrome/test/app/window_test_util.h"
#import "ios/testing/earl_grey/earl_grey_app.h"
#import "ios/web/public/test/earl_grey/web_view_matchers.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/test/ios/ui_image_test_utils.h"

namespace {

// Returns a matcher for the sufficiently visible button with `identifier` in
// the vertical sidebar. In the iPhone Duo folded layout, the sidebar hosts the
// toolbar buttons (with the Next IA toolbar identifiers, in both IAs) instead
// of the toolbars, the App Bar and the NTP header.
id<GREYMatcher> VerticalSidebarButton(NSString* identifier) {
  return grey_allOf(
      grey_accessibilityID(identifier),
      grey_ancestor(grey_accessibilityID(kVerticalSidebarIdentifier)),
      grey_sufficientlyVisible(), nil);
}

// Returns a matcher for a navigation button that lives in the toolbar in
// Regular x Regular size classes, in the vertical sidebar on Duo folded, and in
// the App Bar otherwise when the 5-button App Bar layout is enabled.
id<GREYMatcher> FiveButtonAppBarOrToolbarButtonMatcher(
    NSString* toolbar_id,
    NSString* app_bar_id,
    NSString* description_text) {
  id<GREYMatcher> vertical_sidebar_button = VerticalSidebarButton(toolbar_id);
  GREYMatchesBlock matches = ^BOOL(id element) {
    UIView* view = base::apple::ObjCCast<UIView>(element);
    if (!view || !view.window) {
      return NO;
    }
    NSString* view_id = view.accessibilityIdentifier;
    if (IsRegularXRegularSizeClass(view)) {
      if (![view_id isEqualToString:toolbar_id]) {
        return NO;
      }
    } else if (![view_id isEqualToString:app_bar_id]) {
      return [vertical_sidebar_button matches:element];
    }
    return [grey_sufficientlyVisible() matches:element];
  };
  GREYDescribeToBlock describe = ^void(id<GREYDescription> description) {
    [description appendText:description_text];
  };
  return [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                              descriptionBlock:describe];
}

// Identifier the for cell at given `index` in the tab grid.
NSString* IdentifierForGridCellAtIndex(unsigned int index) {
  return [NSString stringWithFormat:@"%@%u", kGridCellIdentifierPrefix, index];
}

// Identifier for the group cell at given `index` in the tab grid.
NSString* IdentifierForGridGroupCellAtIndex(unsigned int index) {
  return [NSString
      stringWithFormat:@"%@%u", kGroupGridCellIdentifierPrefix, index];
}

// Identifier the for cell at given `index` in the tab strip.
NSString* IdentifierForStripCellAtIndex(unsigned int index) {
  return [NSString stringWithFormat:@"%@%u",
                                    TabStripCollectionViewConstants
                                        .tabStripTabCellPrefixIdentifier,
                                    index];
}

// Identifier for the group cell at given `index` in the tab strip.
NSString* IdentifierForStripGroupCellAtIndex(unsigned int index) {
  return [NSString stringWithFormat:@"%@%u",
                                    TabStripCollectionViewConstants
                                        .tabStripGroupCellPrefixIdentifier,
                                    index];
}

// Identifier for the notification cell at the given `index` in the tab groups
// panel.
NSString* IdentifierForTabGroupsPanelNotificationCellAtIndex(
    unsigned int index) {
  return [NSString
      stringWithFormat:@"%@%u", kTabGroupsPanelNotificationCellIdentifierPrefix,
                       index];
}

// Identifier for the tab group cell at the given `index` in the tab groups
// panel.
NSString* IdentifierForTabGroupsPanelCellAtIndex(unsigned int index) {
  return [NSString
      stringWithFormat:@"%@%u", kTabGroupsPanelCellIdentifierPrefix, index];
}

// Identifier for theRecentActivityLogCell at the given index in the recent
// activity.
NSString* IdentifierForRecentActivityLogCellAtIndex(unsigned int index) {
  return [NSString
      stringWithFormat:@"%@%u", kRecentActivityLogCellIdentifierPrefix, index];
}

bool IsIPad() {
  return ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET;
}

id<GREYMatcher> TableViewSwitchIsToggledOn(BOOL is_toggled_on) {
  GREYMatchesBlock matches = ^BOOL(id element) {
    UITableViewCell* cell =
        base::apple::ObjCCastStrict<UITableViewCell>(element);
    TableViewCellContentView* content_view =
        base::apple::ObjCCastStrict<TableViewCellContentView>(cell.contentView);
    SwitchContentView* switch_content_view =
        base::apple::ObjCCastStrict<SwitchContentView>(
            [content_view trailingContentViewForTesting]);

    UISwitch* switch_view = [switch_content_view switchForTesting];
    return (switch_view.on && is_toggled_on) ||
           (!switch_view.on && !is_toggled_on);
  };
  GREYDescribeToBlock describe = ^void(id<GREYDescription> description) {
    NSString* name =
        [NSString stringWithFormat:@"tableViewSwitchToggledState(%@)",
                                   is_toggled_on ? @"ON" : @"OFF"];
    [description appendText:name];
  };
  return [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                              descriptionBlock:describe];
}

id<GREYMatcher> TableViewSwitchIsEnabled(BOOL is_enabled) {
  GREYMatchesBlock matches = ^BOOL(id element) {
    UITableViewCell* cell =
        base::apple::ObjCCastStrict<UITableViewCell>(element);
    TableViewCellContentView* content_view =
        base::apple::ObjCCastStrict<TableViewCellContentView>(cell.contentView);
    SwitchContentView* switch_content_view =
        base::apple::ObjCCastStrict<SwitchContentView>(
            [content_view trailingContentViewForTesting]);

    UISwitch* switch_view = [switch_content_view switchForTesting];

    return (switch_view.enabled && is_enabled) ||
           (!switch_view.enabled && !is_enabled);
  };
  GREYDescribeToBlock describe = ^void(id<GREYDescription> description) {
    NSString* name =
        [NSString stringWithFormat:@"tableViewSwitchEnabledState(%@)",
                                   is_enabled ? @"YES" : @"NO"];
    [description appendText:name];
  };
  return [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                              descriptionBlock:describe];
}

// Returns the subview of `parentView` corresponding to the
// ContentSuggestionsViewController. Returns nil if it is not in its subviews.
UIView* SubviewWithAccessibilityIdentifier(NSString* accessibility_id,
                                           UIView* parent_view) {
  if (parent_view.accessibilityIdentifier == accessibility_id) {
    return parent_view;
  }
  for (UIView* view in parent_view.subviews) {
    UIView* result_view =
        SubviewWithAccessibilityIdentifier(accessibility_id, view);
    if (result_view) {
      return result_view;
    }
  }
  return nil;
}

UIWindow* WindowWithAccessibilityIdentifier(NSString* accessibility_id) {
  for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
    UIWindowScene* windowScene =
        base::apple::ObjCCastStrict<UIWindowScene>(scene);
    for (UIWindow* window in windowScene.windows) {
      if ([window.accessibilityIdentifier isEqualToString:accessibility_id]) {
        return window;
      }
    }
  }

  return nil;
}

}  // namespace

@implementation ChromeMatchersAppInterface

+ (id<GREYMatcher>)windowWithNumber:(int)windowNumber {
  return grey_allOf(
      grey_accessibilityID([NSString stringWithFormat:@"%d", windowNumber]),
      grey_kindOfClass([UIWindow class]), nil);
}

+ (id<GREYMatcher>)blockerWindowWithNumber:(int)windowNumber {
  return grey_allOf(grey_accessibilityID([NSString
                        stringWithFormat:@"blocker-%d", windowNumber]),
                    grey_kindOfClass([UIWindow class]), nil);
}

+ (id<GREYMatcher>)buttonWithAccessibilityLabel:(NSString*)label {
  return grey_allOf(grey_accessibilityLabel(label),
                    grey_accessibilityTrait(UIAccessibilityTraitButton), nil);
}

+ (id<GREYMatcher>)buttonWithAccessibilityLabelID:(int)messageID {
  return [ChromeMatchersAppInterface
      buttonWithAccessibilityLabel:l10n_util::GetNSStringWithFixup(messageID)];
}

+ (id<GREYMatcher>)buttonWithAccessibilityLabelID:(int)messageID
                                  numberForPlural:(int)number {
  return [ChromeMatchersAppInterface
      buttonWithAccessibilityLabel:l10n_util::GetPluralNSStringF(messageID,
                                                                 number)];
}

+ (id<GREYMatcher>)buttonWithForegroundColor:(NSString*)colorName {
  GREYMatchesBlock matches = ^BOOL(id element) {
    if (![element isKindOfClass:UIButton.class]) {
      return NO;
    }
    UIButton* button = base::apple::ObjCCastStrict<UIButton>(element);
    return CGColorEqualToColor(
        [UIColor colorNamed:colorName].CGColor,
        button.configuration.baseForegroundColor.CGColor);
  };

  NSString* descriptionString =
      [NSString stringWithFormat:@"Foreground color %@", colorName];

  GREYDescribeToBlock describe = ^(id<GREYDescription> description) {
    [description appendText:descriptionString];
  };

  id<GREYMatcher> foregroundColorMatcher =
      [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                           descriptionBlock:describe];
  return grey_allOf(grey_accessibilityTrait(UIAccessibilityTraitButton),
                    foregroundColorMatcher, nil);
}

+ (id<GREYMatcher>)buttonWithPrimaryColor {
  return grey_allOf([self buttonWithForegroundColor:kSolidButtonTextColor],
                    [self buttonWithBackgroundColorNamed:kBlueColor], nil);
}

+ (id<GREYMatcher>)buttonWithSecondaryColor {
  if (@available(iOS 26, *)) {
    return grey_allOf([self buttonWithForegroundColor:kSolidBlackColor],
                      [self buttonWithBackgroundColor:UIColor.clearColor], nil);
  }
  return grey_allOf([self buttonWithForegroundColor:kBlueColor], nil);
}

+ (id<GREYMatcher>)buttonWithEqualWeightColor {
  return grey_allOf([self buttonWithForegroundColor:kBlueColor],
                    [self buttonWithBackgroundColorNamed:kBlueHaloColor], nil);
}

+ (id<GREYMatcher>)buttonWithBackgroundColorNamed:(NSString*)colorName {
  return [self buttonWithBackgroundColor:[UIColor colorNamed:colorName]];
}

+ (id<GREYMatcher>)buttonWithBackgroundColor:(UIColor*)color {
  GREYMatchesBlock matches = ^BOOL(id element) {
    if (![element isKindOfClass:UIButton.class]) {
      return NO;
    }
    UIButton* button = base::apple::ObjCCastStrict<UIButton>(element);

    // tintColor is only used on iOS 26.0.
    if (base::ios::IsRunningOnOrLater(26, 0, 0) &&
        !base::ios::IsRunningOnOrLater(26, 1, 0)) {
      return CGColorEqualToColor(color.CGColor, button.tintColor.CGColor);
    }
    return CGColorEqualToColor(
        color.CGColor, button.configuration.background.backgroundColor.CGColor);
  };

  NSString* descriptionString =
      [NSString stringWithFormat:@"Background color %@", color];

  GREYDescribeToBlock describe = ^(id<GREYDescription> description) {
    [description appendText:descriptionString];
  };

  id<GREYMatcher> backgroundColorMatcher =
      [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                           descriptionBlock:describe];
  return grey_allOf(grey_accessibilityTrait(UIAccessibilityTraitButton),
                    backgroundColorMatcher, nil);
}

+ (id<GREYMatcher>)contextMenuItemWithAccessibilityLabel:(NSString*)label {
  return grey_allOf(
      grey_accessibilityLabel(label),
      grey_accessibilityTrait(UIAccessibilityTraitButton),
      grey_ancestor(grey_kindOfClassName(@"_UIContextMenuContainerView")), nil);
}

+ (id<GREYMatcher>)contextMenuItemWithAccessibilityLabelID:(int)messageID {
  return [ChromeMatchersAppInterface
      contextMenuItemWithAccessibilityLabel:l10n_util::GetNSStringWithFixup(
                                                messageID)];
}

+ (id<GREYMatcher>)actionSheetItemWithAccessibilityLabel:(NSString*)label {
  return grey_allOf(
      [ChromeMatchersAppInterface buttonWithAccessibilityLabel:label],
      grey_ancestor(grey_kindOfClassName(
          @"_UIInterfaceActionCustomViewRepresentationView")),
      grey_minimumVisiblePercent(0.5), nil);
}

+ (id<GREYMatcher>)actionSheetItemWithAccessibilityLabelID:(int)messageID {
  return grey_allOf(
      [ChromeMatchersAppInterface buttonWithAccessibilityLabelID:(messageID)],
      grey_ancestor(grey_kindOfClassName(
          @"_UIInterfaceActionCustomViewRepresentationView")),
      grey_minimumVisiblePercent(0.5), nil);
}

+ (id<GREYMatcher>)alertItemWithAccessibilityLabelId:(int)messageID {
  return grey_allOf(
      [ChromeMatchersAppInterface buttonWithAccessibilityLabelID:(messageID)],
      grey_ancestor(grey_kindOfClassName(
          @"_UIInterfaceActionCustomViewRepresentationView")),
      grey_minimumVisiblePercent(0.5), nil);
}

+ (id<GREYMatcher>)imageViewWithImageNamed:(NSString*)imageName {
  UIImage* expectedImage = [UIImage imageNamed:imageName];
  GREYMatchesBlock matches = ^BOOL(UIImageView* imageView) {
    return ui::test::uiimage_utils::UIImagesAreEqual(expectedImage,
                                                     imageView.image);
  };
  NSString* descriptionString =
      [NSString stringWithFormat:@"Images matching image named %@", imageName];
  GREYDescribeToBlock describe = ^(id<GREYDescription> description) {
    [description appendText:descriptionString];
  };
  id<GREYMatcher> imageMatcher =
      [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                           descriptionBlock:describe];
  return imageMatcher;
}

+ (id<GREYMatcher>)imageViewWithSymbol:(Symbol)symbol
                             pointSize:(CGFloat)pointSize {
  UIImage* expectedImage = SymbolTemplateWithPointSize(symbol, pointSize);
  GREYMatchesBlock matches = ^BOOL(UIImageView* imageView) {
    return ui::test::uiimage_utils::UIImagesAreEqual(expectedImage,
                                                     imageView.image);
  };
  NSString* descriptionString =
      [NSString stringWithFormat:@"Images matching symbol enum %d of size %f",
                                 static_cast<int>(symbol), pointSize];
  GREYDescribeToBlock describe = ^(id<GREYDescription> description) {
    [description appendText:descriptionString];
  };
  id<GREYMatcher> imageMatcher =
      [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                           descriptionBlock:describe];
  return imageMatcher;
}

+ (id<GREYMatcher>)imageViewWithImage:(UIImage*)image {
  GREYMatchesBlock matches = ^BOOL(UIImageView* imageView) {
    return ui::test::uiimage_utils::UIImagesAreEqual(image, imageView.image);
  };
  NSString* descriptionString =
      [NSString stringWithFormat:@"Images matching image %@", image];
  GREYDescribeToBlock describe = ^(id<GREYDescription> description) {
    [description appendText:descriptionString];
  };
  id<GREYMatcher> imageMatcher =
      [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                           descriptionBlock:describe];
  return imageMatcher;
}

+ (id<GREYMatcher>)buttonWithImage:(int)imageID {
  UIImage* expectedImage = NativeImage(imageID);
  GREYMatchesBlock matches = ^BOOL(UIButton* button) {
    return ui::test::uiimage_utils::UIImagesAreEqual(expectedImage,
                                                     [button currentImage]);
  };
  NSString* descriptionString =
      [NSString stringWithFormat:@"Images matching %i", imageID];
  GREYDescribeToBlock describe = ^(id<GREYDescription> description) {
    [description appendText:descriptionString];
  };
  id<GREYMatcher> imageMatcher =
      [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                           descriptionBlock:describe];
  return grey_allOf(grey_accessibilityTrait(UIAccessibilityTraitButton),
                    imageMatcher, nil);
}

+ (id<GREYMatcher>)staticTextWithAccessibilityLabelID:(int)messageID {
  return [ChromeMatchersAppInterface
      staticTextWithAccessibilityLabel:(l10n_util::GetNSStringWithFixup(
                                           messageID))];
}

+ (id<GREYMatcher>)staticTextWithAccessibilityLabel:(NSString*)label {
  return grey_allOf(grey_accessibilityLabel(label),
                    grey_accessibilityTrait(UIAccessibilityTraitStaticText),
                    nil);
}

+ (id<GREYMatcher>)headerWithAccessibilityLabelID:(int)messageID {
  return [ChromeMatchersAppInterface
      headerWithAccessibilityLabel:(l10n_util::GetNSStringWithFixup(
                                       messageID))];
}

+ (id<GREYMatcher>)headerWithAccessibilityLabel:(NSString*)label {
  return grey_allOf(grey_accessibilityLabel(label),
                    grey_accessibilityTrait(UIAccessibilityTraitHeader),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)navigationBarTitleWithAccessibilityLabelID:(int)labelID {
  return grey_allOf(
      grey_accessibilityID(l10n_util::GetNSStringWithFixup(labelID)),
      grey_kindOfClass([UINavigationBar class]), nil);
}

+ (id<GREYMatcher>)textFieldForCellWithLabelID:(int)messageID {
  return grey_allOf(grey_accessibilityID([l10n_util::GetNSStringWithFixup(
                        messageID) stringByAppendingString:@"_textField"]),
                    grey_kindOfClass([UITextField class]), nil);
}

+ (id<GREYMatcher>)iconViewForCellWithLabelID:(int)messageID
                                     iconType:(NSString*)iconType {
  return grey_allOf(grey_accessibilityID([l10n_util::GetNSStringWithFixup(
                        messageID) stringByAppendingString:iconType]),
                    grey_kindOfClass([UIImageView class]), nil);
}

+ (id<GREYMatcher>)primaryToolbar {
  if (IsChromeNextIaEnabled()) {
    return grey_accessibilityID(kPrimaryToolbarViewIdentifier);
  }
  return grey_kindOfClassName(@"PrimaryToolbarView");
}

+ (id<GREYMatcher>)secondaryToolbar {
  if (IsChromeNextIaEnabled()) {
    return grey_accessibilityID(kSecondaryToolbarViewIdentifier);
  }
  return grey_kindOfClassName(@"SecondaryToolbarView");
}

+ (id<GREYMatcher>)cancelButton {
  return
      [ChromeMatchersAppInterface buttonWithAccessibilityLabelID:(IDS_CANCEL)];
}

+ (id<GREYMatcher>)actionSheetCancelButton {
  return [ChromeMatchersAppInterface
      actionSheetItemWithAccessibilityLabelID:IDS_CANCEL];
}

+ (id<GREYMatcher>)closeButton {
  if (@available(iOS 26, *)) {
    return grey_allOf(
        grey_anyOf(
            [ChromeMatchersAppInterface
                buttonWithAccessibilityLabelID:(IDS_CLOSE)],
            [ChromeMatchersAppInterface buttonWithAccessibilityLabel:@"close"],
            nil),
        grey_userInteractionEnabled(), nil);
  }
  return
      [ChromeMatchersAppInterface buttonWithAccessibilityLabelID:(IDS_CLOSE)];
}

+ (id<GREYMatcher>)navigationBarCancelButton {
  NSMutableArray<id<GREYMatcher>>* ancestors = [NSMutableArray
      arrayWithObject:grey_ancestor(grey_kindOfClass([UINavigationBar class]))];
  Class floatingBarClass = NSClassFromString(@"_UIFloatingBarContainerView");
  if (floatingBarClass) {
    [ancestors addObject:grey_ancestor(grey_kindOfClass(floatingBarClass))];
  }

  return grey_allOf(
      grey_anyOfMatchers(ancestors), [self cancelButton],
      grey_userInteractionEnabled(),
      grey_not(grey_accessibilityTrait(UIAccessibilityTraitNotEnabled)), nil);
}

+ (id<GREYMatcher>)saveButton {
  return [ChromeMatchersAppInterface buttonWithAccessibilityLabelID:(IDS_SAVE)];
}

+ (id<GREYMatcher>)navigationBarSaveButton {
  NSMutableArray<id<GREYMatcher>>* ancestors = [NSMutableArray
      arrayWithObject:grey_ancestor(grey_kindOfClass([UINavigationBar class]))];
  Class floatingBarClass = NSClassFromString(@"_UIFloatingBarContainerView");
  if (floatingBarClass) {
    [ancestors addObject:grey_ancestor(grey_kindOfClass(floatingBarClass))];
  }

  return grey_allOf(
      grey_anyOfMatchers(ancestors), [self saveButton],
      grey_userInteractionEnabled(),
      grey_not(grey_accessibilityTrait(UIAccessibilityTraitNotEnabled)), nil);
}

+ (id<GREYMatcher>)closeTabMenuButton {
  return grey_allOf(
      [ChromeMatchersAppInterface contextMenuItemWithAccessibilityLabelID:
                                      (IDS_IOS_CONTENT_CONTEXT_CLOSETAB)],
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)forwardButton {
  if (IsChromeNextIaEnabled()) {
    if (IsFiveButtonAppBarLayoutEnabled()) {
      return FiveButtonAppBarOrToolbarButtonMatcher(
          kToolbarForwardButtonIdentifier, kAppBarForwardButtonIdentifier,
          @"forwardButton");
    }
    return grey_allOf(grey_accessibilityID(kToolbarForwardButtonIdentifier),
                      grey_sufficientlyVisible(), nil);
  }
  return [ChromeMatchersAppInterface
      buttonWithAccessibilityLabelID:(IDS_ACCNAME_FORWARD)];
}

+ (id<GREYMatcher>)backButton {
  if (IsChromeNextIaEnabled()) {
    if (IsFiveButtonAppBarLayoutEnabled()) {
      return FiveButtonAppBarOrToolbarButtonMatcher(
          kToolbarBackButtonIdentifier, kAppBarBackButtonIdentifier,
          @"backButton");
    }
    return grey_allOf(grey_accessibilityID(kToolbarBackButtonIdentifier),
                      grey_sufficientlyVisible(), nil);
  }
  return [ChromeMatchersAppInterface
      buttonWithAccessibilityLabelID:(IDS_ACCNAME_BACK)];
}

+ (id<GREYMatcher>)reloadButton {
  if (IsChromeNextIaEnabled()) {
    return grey_anyOf(
        grey_allOf(grey_accessibilityID(kToolbarReloadButtonIdentifier),
                   grey_sufficientlyVisible(), nil),
        grey_allOf(grey_accessibilityID(kToolsMenuReload),
                   grey_sufficientlyVisible(), nil),
        nil);
  }
  return [ChromeMatchersAppInterface
      buttonWithAccessibilityLabelID:(IDS_IOS_ACCNAME_RELOAD)];
}

+ (id<GREYMatcher>)stopButton {
  if (IsChromeNextIaEnabled()) {
    return grey_anyOf(
        grey_allOf(grey_accessibilityID(kToolbarStopButtonIdentifier),
                   grey_sufficientlyVisible(), nil),
        grey_allOf(grey_accessibilityID(kToolsMenuStop),
                   grey_sufficientlyVisible(), nil),
        nil);
  }
  return [ChromeMatchersAppInterface
      buttonWithAccessibilityLabelID:(IDS_IOS_ACCNAME_STOP)];
}

+ (id<GREYMatcher>)searchBarClearTextButton {
  return [self buttonWithAccessibilityLabel:@"Clear text"];
}

+ (id<GREYMatcher>)omnibox {
  return grey_allOf(
      grey_anyOf(grey_kindOfClass([OmniboxTextFieldIOS class]),
                 grey_kindOfClass([OmniboxTextViewIOS class]), nil),
      grey_userInteractionEnabled(), nil);
}

+ (id<GREYMatcher>)omniboxAtBottom {
  return grey_allOf([ChromeMatchersAppInterface defocusedLocationView],
                    grey_ancestor([self secondaryToolbar]),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)omniboxOnTop {
  return grey_allOf([ChromeMatchersAppInterface defocusedLocationView],
                    grey_ancestor([self primaryToolbar]),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)defocusedLocationView {
  return grey_allOf(grey_kindOfClassName(@"LocationBarSteadyView"),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)pageSecurityInfoButton {
  return grey_accessibilityLabel(@"Page Security Info");
}

+ (id<GREYMatcher>)pageSecurityInfoIndicator {
  return grey_allOf(grey_accessibilityLabel(@"Page security info"),
                    grey_ancestor([self defocusedLocationView]), nil);
}

+ (id<GREYMatcher>)omniboxText:(NSString*)text {
  GREYElementMatcherBlock* matcher = [GREYElementMatcherBlock
      matcherWithMatchesBlock:^BOOL(id element) {
        id<OmniboxTextInput> omnibox =
            base::apple::ObjCCast<OmniboxTextFieldIOS>(element)
                ?: base::apple::ObjCCast<OmniboxTextViewIOS>(element);
        return [omnibox.text isEqualToString:text];
      }
      descriptionBlock:^void(id<GREYDescription> description) {
        [description
            appendText:[NSString stringWithFormat:@"Omnibox contains text '%@'",
                                                  text]];
      }];
  return matcher;
}

+ (id<GREYMatcher>)omniboxContainingText:(NSString*)text {
  GREYElementMatcherBlock* matcher = [GREYElementMatcherBlock
      matcherWithMatchesBlock:^BOOL(id element) {
        id<OmniboxTextInput> omnibox =
            base::apple::ObjCCast<OmniboxTextFieldIOS>(element)
                ?: base::apple::ObjCCast<OmniboxTextViewIOS>(element);
        return [omnibox.text containsString:text];
      }
      descriptionBlock:^void(id<GREYDescription> description) {
        [description
            appendText:[NSString stringWithFormat:@"Omnibox contains text '%@'",
                                                  text]];
      }];
  return matcher;
}

+ (id<GREYMatcher>)omniboxContainingAutocompleteText:(NSString*)text {
  if (!text) {
    text = @"";
  }

  GREYElementMatcherBlock* matcher = [GREYElementMatcherBlock
      matcherWithMatchesBlock:^BOOL(id element) {
        id<OmniboxTextInput> omnibox =
            base::apple::ObjCCast<OmniboxTextFieldIOS>(element)
                ?: base::apple::ObjCCast<OmniboxTextViewIOS>(element);

        NSArray* textComponents =
            [omnibox.textValueForTesting componentsSeparatedByString:@"||||"];

        return textComponents.count >= 2 &&
               [textComponents[1] isEqualToString:text];
      }
      descriptionBlock:^void(id<GREYDescription> description) {
        [description
            appendText:[NSString stringWithFormat:
                                     @"Omnibox contains autocomplete text '%@'",
                                     text]];
      }];
  return matcher;
}

+ (id<GREYMatcher>)locationViewContainingText:(NSString*)text {
  GREYElementMatcherBlock* matcher = [GREYElementMatcherBlock
      matcherWithMatchesBlock:^BOOL(LocationBarSteadyView* element) {
        return [element.locationLabel.text containsString:text];
      }
      descriptionBlock:^void(id<GREYDescription> description) {
        [description
            appendText:[NSString
                           stringWithFormat:
                               @"LocationBarSteadyView contains text '%@'",
                               text]];
      }];
  return matcher;
}

+ (id<GREYMatcher>)locationViewEmpty {
  GREYElementMatcherBlock* matcher = [GREYElementMatcherBlock
      matcherWithMatchesBlock:^BOOL(LocationBarSteadyView* element) {
        return element.locationLabel.text.length == 0;
      }
      descriptionBlock:^void(id<GREYDescription> description) {
        [description appendText:@"LocationBarSteadyView is empty"];
      }];
  return matcher;
}

+ (id<GREYMatcher>)toolsMenuButton {
  if (IsChromeNextIaEnabled()) {
    return grey_allOf(
        grey_anyOf(grey_accessibilityID(kToolbarToolsMenuButtonIdentifier),
                   grey_accessibilityID(kNTPToolsMenuButtonIdentifier), nil),
        grey_sufficientlyVisible(), nil);
  }
  return grey_anyOf(
      grey_allOf(grey_accessibilityID(kLegacyToolbarToolsMenuButtonIdentifier),
                 grey_sufficientlyVisible(), nil),
      VerticalSidebarButton(kToolbarToolsMenuButtonIdentifier), nil);
}

+ (id<GREYMatcher>)toolsMenuNTPButton {
  CHECK(IsChromeNextIaEnabled());
  // In the iPhone Duo folded layout, the NTP header hides its tools menu button
  // and the vertical sidebar has the only one.
  return grey_anyOf(
      grey_allOf(grey_accessibilityID(kNTPToolsMenuButtonIdentifier),
                 grey_accessibilityTrait(UIAccessibilityTraitButton),
                 grey_sufficientlyVisible(), nil),
      VerticalSidebarButton(kToolbarToolsMenuButtonIdentifier), nil);
}

+ (id<GREYMatcher>)openNewTabButton {
  if (IsChromeNextIaEnabled()) {
    id<GREYMatcher> appBarNewTabButton =
        grey_allOf(grey_accessibilityID(kAppBarNewTabButtonIdentifier),
                   grey_sufficientlyVisible(), nil);
    id<GREYMatcher> tabStripNewTabButton =
        grey_accessibilityID(@"TabStripNewTabButtonAccessibilityIdentifier");
    return grey_anyOf(appBarNewTabButton, tabStripNewTabButton,
                      VerticalSidebarButton(kToolbarOpenNewTabButtonIdentifier),
                      nil);
  }
  return grey_allOf(
      [ChromeMatchersAppInterface
          buttonWithAccessibilityLabelID:(IDS_IOS_TOOLBAR_OPEN_NEW_TAB)],
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)shareButton {
  return grey_allOf(
      [ChromeMatchersAppInterface
          contextMenuItemWithAccessibilityLabelID:(IDS_IOS_TOOLS_MENU_SHARE)],
      grey_not([self tabShareButton]), grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabShareButton {
  return grey_allOf(
      grey_anyOf(grey_accessibilityID(kLegacyToolbarShareButtonIdentifier),
                 grey_accessibilityID(kToolbarShareButtonIdentifier),
                 grey_accessibilityID(kOmniboxShareButtonIdentifier), nil),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)overflowMenuShareButton {
  return grey_allOf(grey_accessibilityID(kToolsMenuShareId),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)showTabsButton {
  id<GREYMatcher> verticalSidebarTabGridButton =
      VerticalSidebarButton(kToolbarTabGridButtonIdentifier);
  GREYMatchesBlock matches = ^BOOL(id element) {
    UIView* view = base::apple::ObjCCast<UIView>(element);
    if (!view) {
      return NO;
    }
    UIWindow* window = view.window;
    if (!window) {
      return NO;
    }
    if ([verticalSidebarTabGridButton matches:element]) {
      return YES;
    }
    NSString* accessibilityIdentifier = kToolbarStackButtonIdentifier;
    if (IsChromeNextIaEnabled()) {
      UITraitCollection* traitCollection = window.traitCollection;
      BOOL isRegularXRegular = traitCollection.verticalSizeClass ==
                                   UIUserInterfaceSizeClassRegular &&
                               traitCollection.horizontalSizeClass ==
                                   UIUserInterfaceSizeClassRegular;

      if (isRegularXRegular) {
        accessibilityIdentifier = kToolbarTabGridButtonIdentifier;
      } else {
        accessibilityIdentifier = kAppBarTabGridButtonIdentifier;
      }
    }
    id<GREYMatcher> showTabsMatcher =
        grey_allOf(grey_accessibilityID(accessibilityIdentifier),
                   grey_sufficientlyVisible(), nil);
    return [showTabsMatcher matches:element];
  };
  GREYDescribeToBlock describe = ^void(id<GREYDescription> description) {
    [description appendText:@"showTabsButton"];
  };

  return [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                              descriptionBlock:describe];
}

+ (id<GREYMatcher>)blueDotOnShowTabsButton {
  return grey_allOf(grey_accessibilityID(kToolbarButtonBlueDotViewID),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)addToReadingListButton {
  return grey_allOf([ChromeMatchersAppInterface
                        contextMenuItemWithAccessibilityLabelID:
                            (IDS_IOS_CONTENT_CONTEXT_ADDTOREADINGLIST)],
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)addToBookmarksButton {
  return grey_allOf(
      [ChromeMatchersAppInterface contextMenuItemWithAccessibilityLabelID:
                                      (IDS_IOS_CONTENT_CONTEXT_ADDTOBOOKMARKS)],
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tableViewSwitchCell:(NSString*)accessibilityIdentifier
                           isToggledOn:(BOOL)isToggledOn {
  return [ChromeMatchersAppInterface tableViewSwitchCell:accessibilityIdentifier
                                             isToggledOn:isToggledOn
                                               isEnabled:YES];
}

+ (id<GREYMatcher>)tableViewSwitchCell:(NSString*)accessibilityIdentifier
                           isToggledOn:(BOOL)isToggledOn
                             isEnabled:(BOOL)isEnabled {
  return grey_allOf(grey_accessibilityID(accessibilityIdentifier),
                    TableViewSwitchIsToggledOn(isToggledOn),
                    TableViewSwitchIsEnabled(isEnabled),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)syncSwitchCell:(NSString*)accessibilityLabel
                      isToggledOn:(BOOL)isToggledOn {
  return grey_allOf(
      grey_accessibilityLabel(accessibilityLabel),
      grey_accessibilityValue(
          isToggledOn ? l10n_util::GetNSString(IDS_IOS_SETTING_ON)
                      : l10n_util::GetNSString(IDS_IOS_SETTING_OFF)),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)openLinkInNewTabButton {
  return
      [ChromeMatchersAppInterface contextMenuItemWithAccessibilityLabelID:
                                      (IDS_IOS_CONTENT_CONTEXT_OPENLINKNEWTAB)];
}

+ (id<GREYMatcher>)openLinkInIncognitoButton {
  int stringId = IDS_IOS_OPEN_IN_INCOGNITO_ACTION_TITLE;
  return [ChromeMatchersAppInterface
      contextMenuItemWithAccessibilityLabelID:(stringId)];
}

+ (id<GREYMatcher>)openLinkInNewWindowButton {
  return
      [ChromeMatchersAppInterface contextMenuItemWithAccessibilityLabelID:
                                      IDS_IOS_CONTENT_CONTEXT_OPENINNEWWINDOW];
}

+ (id<GREYMatcher>)navigationBarCloseButton {
  if (@available(iOS 26, *)) {
    return grey_allOf([self closeButton], grey_sufficientlyVisible(), nil);
  }
  return grey_allOf(grey_accessibilityLabel(@"Close"),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)navigationBarDoneButton {
  return grey_allOf(
      [ChromeMatchersAppInterface
          buttonWithAccessibilityLabelID:(IDS_IOS_NAVIGATION_BAR_DONE_BUTTON)],
      grey_userInteractionEnabled(), grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)navigationBarEditButton {
  return grey_allOf(
      [ChromeMatchersAppInterface
          buttonWithAccessibilityLabelID:(IDS_IOS_NAVIGATION_BAR_EDIT_BUTTON)],
      grey_userInteractionEnabled(),
      grey_not(grey_accessibilityTrait(UIAccessibilityTraitNotEnabled)), nil);
}

+ (id<GREYMatcher>)bookmarksNavigationBarDoneButton {
  return grey_accessibilityID(kBookmarksHomeNavigationBarDoneButtonIdentifier);
}

+ (id<GREYMatcher>)bookmarksNavigationBarBackButton {
  if (@available(iOS 26, *)) {
    return grey_allOf(grey_accessibilityID(@"BackButton"),
                      grey_kindOfClassName(@"_UIButtonBarButton"),
                      grey_sufficientlyVisible(), nil);
  } else {
    UINavigationBar* navBar = base::apple::ObjCCastStrict<UINavigationBar>(
        SubviewWithAccessibilityIdentifier(kBookmarkNavigationBarIdentifier,
                                           GetAnyKeyWindow()));
    return grey_allOf(
        grey_buttonTitle(navBar.backItem.title),
        grey_not([ChromeMatchersAppInterface navigationBarCloseButton]),
        grey_ancestor(grey_kindOfClass([UINavigationBar class])), nil);
  }
}

+ (id<GREYMatcher>)managedProfileCreationNavigationBarBackButton {
  UINavigationBar* navBar = base::apple::ObjCCastStrict<UINavigationBar>(
      SubviewWithAccessibilityIdentifier(
          kManagedProfileCreationNavigationBarAccessibilityIdentifier,
          GetAnyKeyWindow()));
  NSString* buttonTitle = navBar.backItem.title;
  return grey_allOf(
      grey_anyOf(grey_accessibilityLabel(buttonTitle),
                 grey_accessibilityLabel(@"Back"), grey_buttonTitle(@"Back"),
                 grey_descendant(grey_buttonTitle(buttonTitle)), nil),
      grey_accessibilityID(@"BackButton"),
      grey_kindOfClassName(@"_UIButtonBarButton"),
      grey_accessibilityID(@"BackButton"),
      grey_ancestor(grey_kindOfClass([UINavigationBar class])), nil);
}

+ (id<GREYMatcher>)addAccountButton {
  return grey_accessibilityID(kSettingsAccountsTableViewAddAccountCellId);
}

+ (id<GREYMatcher>)signOutAccountsButton {
  return grey_accessibilityID(kSettingsAccountsTableViewSignoutCellId);
}

+ (id<GREYMatcher>)clearBrowsingDataCell {
  return [ChromeMatchersAppInterface
      buttonWithAccessibilityLabelID:(IDS_IOS_CLEAR_BROWSING_DATA_TITLE)];
}

+ (id<GREYMatcher>)clearBrowsingDataButton {
  return grey_allOf(grey_accessibilityLabel(l10n_util::GetNSString(
                        IDS_IOS_DELETE_BROWSING_DATA_BUTTON)),
                    grey_accessibilityTrait(UIAccessibilityTraitButton),
                    grey_userInteractionEnabled(), nil);
}

+ (id<GREYMatcher>)clearBrowsingDataView {
  return grey_allOf(
      grey_accessibilityID(kConfirmationAlertTitleAccessibilityIdentifier),
      grey_accessibilityLabel(
          l10n_util::GetNSString(IDS_IOS_CLEAR_BROWSING_DATA_TITLE)),
      nil);
}

+ (id<GREYMatcher>)settingsDoneButton {
  NSMutableArray<id<GREYMatcher>>* ancestors = [NSMutableArray
      arrayWithObject:grey_ancestor(
                          [ChromeMatchersAppInterface settingsNavigationBar])];
  Class floatingBarClass = NSClassFromString(@"_UIFloatingBarContainerView");
  if (floatingBarClass) {
    [ancestors addObject:grey_ancestor(grey_kindOfClass(floatingBarClass))];
  }

  return grey_allOf(grey_anyOfMatchers(ancestors),
                    grey_accessibilityID(kSettingsDoneButtonId),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)autofillCreditCardEditTableView {
  return grey_accessibilityID(kAutofillCreditCardEditTableViewId);
}

+ (id<GREYMatcher>)addressesAndMoreButton {
  return grey_accessibilityID(kAutofillAndPasswordsContactInfoCellId);
}

+ (id<GREYMatcher>)paymentMethodsButton {
  return grey_accessibilityID(kAutofillAndPasswordsPaymentMethodsCellId);
}

+ (id<GREYMatcher>)languagesButton {
  return grey_accessibilityID(kSettingsLanguagesCellId);
}

+ (id<GREYMatcher>)addCreditCardView {
  return grey_accessibilityID(kAddCreditCardViewID);
}

+ (id<GREYMatcher>)autofillCreditCardTableView {
  return grey_accessibilityID(kAutofillCreditCardTableViewId);
}

+ (id<GREYMatcher>)addCreditCardButton {
  return grey_accessibilityID(kSettingsAddCreditCardButtonID);
}

+ (id<GREYMatcher>)addCreditCardCancelButton {
  return grey_accessibilityID(kSettingsAddCreditCardCancelButtonID);
}

+ (id<GREYMatcher>)toolsMenuView {
  return grey_accessibilityID(kPopupMenuToolsMenuTableViewId);
}

+ (id<GREYMatcher>)omniboxPopupRow {
  return grey_kindOfClassName(@"UITableViewCell");
}

+ (id<GREYMatcher>)omniboxPopupRowWithString:(NSString*)string {
  id<GREYMatcher> textMatcher = grey_descendant(
      [ChromeMatchersAppInterface staticTextWithAccessibilityLabel:string]);
  id<GREYMatcher> popupRow =
      grey_allOf([ChromeMatchersAppInterface omniboxPopupRow], textMatcher,
                 grey_notNil(), nil);
  return popupRow;
}

+ (id<GREYMatcher>)omniboxPopupRowVisibleWithString:(NSString*)string {
  return grey_allOf(
      [ChromeMatchersAppInterface omniboxPopupRowWithString:string],
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)omniboxPopupList {
  return grey_accessibilityID(kOmniboxPopupTableViewAccessibilityIdentifier);
}

+ (id<GREYMatcher>)OKButton {
  return [ChromeMatchersAppInterface buttonWithAccessibilityLabelID:(IDS_OK)];
}

+ (id<GREYMatcher>)primarySignInButton {
  return grey_allOf(grey_accessibilityID(kSigninPromoPrimaryButtonId),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)secondarySignInButton {
  return grey_allOf(grey_accessibilityID(kSigninPromoSecondaryButtonId),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)identityChooserScrim {
  return [ChromeMatchersAppInterface
      buttonWithAccessibilityLabelID:(IDS_IOS_TOOLBAR_CLOSE_MENU)];
}

+ (id<GREYMatcher>)fakeFakeAddAccountScreenCancelButton {
  return grey_allOf(grey_buttonTitle(@"Cancel"), grey_sufficientlyVisible(),
                    nil);
}

#pragma mark - Incognito Interstitial

+ (id<GREYMatcher>)settingsAccountButton {
  return grey_accessibilityID(kSettingsAccountCellId);
}

+ (id<GREYMatcher>)settingsAccountsCollectionView {
  return grey_accessibilityID(kSettingsLegacyAccountsTableViewId);
}

+ (id<GREYMatcher>)settingsSafetyCheckTableView {
  return grey_accessibilityID(
      SafetyCheckTableViewController.accessibilityIdentifier);
}

+ (id<GREYMatcher>)settingsPrivacyTableView {
  return grey_accessibilityID(kPrivacyTableViewId);
}

+ (id<GREYMatcher>)settingsPrivacySafeBrowsingTableView {
  return grey_accessibilityID(kPrivacySafeBrowsingTableViewId);
}

+ (id<GREYMatcher>)settingsNotificationsTableView {
  return grey_accessibilityID(kNotificationsBannerTableViewId);
}

+ (id<GREYMatcher>)settingsInactiveTabsTableView {
  return grey_accessibilityID(kInactiveTabsSettingsTableViewId);
}

+ (id<GREYMatcher>)settingsTabsTableView {
  return grey_accessibilityID(kTabsSettingsTableViewId);
}

+ (id<GREYMatcher>)settingsTrackingPriceTableView {
  return grey_accessibilityID(kTrackingPriceTableViewId);
}

+ (id<GREYMatcher>)contentSettingsButton {
  return [ChromeMatchersAppInterface
      buttonWithAccessibilityLabelID:(IDS_IOS_CONTENT_SETTINGS_TITLE)];
}

+ (id<GREYMatcher>)googleServicesSettingsButton {
  return grey_allOf(grey_kindOfClass([UITableViewCell class]),
                    grey_accessibilityID(kSettingsGoogleServicesCellId),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)inactiveTabsSettingsButton {
  return [ChromeMatchersAppInterface
      buttonWithAccessibilityLabelID:(IDS_IOS_OPTIONS_MOVE_INACTIVE_TABS)];
}

+ (id<GREYMatcher>)tabsSettingsButton {
  return [ChromeMatchersAppInterface
      buttonWithAccessibilityLabelID:
          (IDS_IOS_TABS_AND_TAB_GROUPS_MANAGEMENT_SETTINGS)];
}

+ (id<GREYMatcher>)googleServicesSettingsView {
  return grey_accessibilityID(kGoogleServicesSettingsViewIdentifier);
}

+ (id<GREYMatcher>)settingsNavigationBar {
  return grey_allOf(
      grey_kindOfClass([UINavigationBar class]),
      grey_accessibilityID(
          password_manager::kSettingsNavigationBarAccessibilityID),
      nil);
}

+ (id<GREYMatcher>)settingsMenuBackButton:(NSString*)buttonTitle {
  if (!buttonTitle.length) {
    buttonTitle = @"Back";
  }

  NSMutableArray<id<GREYMatcher>>* ancestors = [NSMutableArray
      arrayWithObject:grey_ancestor(grey_kindOfClass([UINavigationBar class]))];
  Class floatingBarClass = NSClassFromString(@"_UIFloatingBarContainerView");
  if (floatingBarClass) {
    [ancestors addObject:grey_ancestor(grey_kindOfClass(floatingBarClass))];
  }

  return grey_allOf(
      grey_anyOf(grey_accessibilityID(@"BackButton"),
                 grey_accessibilityLabel(buttonTitle),
                 grey_accessibilityLabel(@"Back"), grey_buttonTitle(@"Back"),
                 grey_descendant(grey_buttonTitle(buttonTitle)),
                 grey_descendant(grey_accessibilityLabel(@"Back")),
                 grey_descendant(grey_accessibilityLabel(buttonTitle)), nil),
      grey_kindOfClassName(@"_UIButtonBarButton"),
      grey_anyOfMatchers(ancestors), grey_interactable(), nil);
}

+ (id<GREYMatcher>)settingsMenuBackButton {
  UINavigationBar* navBar = base::apple::ObjCCastStrict<UINavigationBar>(
      SubviewWithAccessibilityIdentifier(
          password_manager::kSettingsNavigationBarAccessibilityID,
          GetAnyKeyWindow()));
  return
      [ChromeMatchersAppInterface settingsMenuBackButton:navBar.backItem.title];
}

+ (id<GREYMatcher>)settingsMenuBackButtonInWindowWithNumber:(int)windowNumber {
  UINavigationBar* navBar = base::apple::ObjCCastStrict<UINavigationBar>(
      SubviewWithAccessibilityIdentifier(
          password_manager::kSettingsNavigationBarAccessibilityID,
          WindowWithAccessibilityIdentifier(
              [NSString stringWithFormat:@"%d", windowNumber])));
  return
      [ChromeMatchersAppInterface settingsMenuBackButton:navBar.backItem.title];
}

+ (id<GREYMatcher>)settingsMenuPrivacyButton {
  return [ChromeMatchersAppInterface
      buttonWithAccessibilityLabelID:(IDS_IOS_SETTINGS_PRIVACY_TITLE)];
}

+ (id<GREYMatcher>)settingsMenuNotificationsButton {
  return [ChromeMatchersAppInterface
      buttonWithAccessibilityLabelID:(IDS_IOS_NOTIFICATIONS_TITLE)];
}

+ (id<GREYMatcher>)settingsMenuPasswordsButton {
  return grey_accessibilityID(kAutofillAndPasswordsPasswordsCellId);
}

+ (id<GREYMatcher>)settingsMenuSafetyCheckButton {
  return grey_accessibilityID(kSettingsSafetyCheckCellId);
}

+ (id<GREYMatcher>)voiceSearchButton {
  return grey_allOf(grey_accessibilityID(kSettingsVoiceSearchCellId),
                    grey_accessibilityTrait(UIAccessibilityTraitButton), nil);
}

+ (id<GREYMatcher>)settingsCollectionView {
  return grey_allOf(grey_accessibilityID(kSettingsTableViewId),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)browsingDataButtonMatcher {
  return grey_accessibilityID(kQuickDeleteBrowsingDataButtonIdentifier);
}

+ (id<GREYMatcher>)browsingDataDoneButtonMatcher {
  return grey_accessibilityID(kQuickDeleteBrowsingDataDoneButtonIdentifier);
}

+ (id<GREYMatcher>)clearBrowsingHistoryButton {
  // Needs to use grey_sufficientlyVisible() to make the difference between a
  // cell used by the tableview and a invisible recycled cell.
  return grey_allOf(
      grey_accessibilityID(kQuickDeleteBrowsingDataHistoryIdentifier),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)historyTableView {
  return grey_accessibilityID(kHistoryTableViewIdentifier);
}

+ (id<GREYMatcher>)clearCookiesButton {
  // Needs to use grey_sufficientlyVisible() to make the difference between a
  // cell used by the tableview and a invisible recycled cell.
  return grey_allOf(
      grey_accessibilityID(kQuickDeleteBrowsingDataSiteDataIdentifier),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)clearCacheButton {
  // Needs to use grey_sufficientlyVisible() to make the difference between a
  // cell used by the tableview and a invisible recycled cell.
  return grey_allOf(
      grey_accessibilityID(kQuickDeleteBrowsingDataCacheIdentifier),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)clearAutofillButton {
  // Needs to use grey_sufficientlyVisible() to make the difference between a
  // cell used by the tableview and a invisible recycled cell.
  return grey_allOf(
      grey_accessibilityID(kQuickDeleteBrowsingDataAutofillIdentifier),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)contentSuggestionCollectionView {
  return grey_accessibilityID(kContentSuggestionsCollectionIdentifier);
}

+ (id<GREYMatcher>)ntpCollectionView {
  return grey_accessibilityID(kNTPCollectionViewIdentifier);
}

+ (id<GREYMatcher>)ntpIncognitoView {
  return grey_accessibilityID(kNTPIncognitoViewIdentifier);
}

+ (id<GREYMatcher>)ntpFeedMenuEnableButton {
  return grey_allOf(
      [ChromeMatchersAppInterface buttonWithAccessibilityLabelID:
                                      IDS_IOS_DISCOVER_FEED_MENU_TURN_ON_ITEM],
      grey_interactable(), nil);
}

+ (id<GREYMatcher>)ntpFeedMenuDisableButton {
  return grey_allOf(
      [ChromeMatchersAppInterface buttonWithAccessibilityLabelID:
                                      IDS_IOS_DISCOVER_FEED_MENU_TURN_OFF_ITEM],
      grey_interactable(), nil);
}

+ (id<GREYMatcher>)openNewWindowMenuButton {
  return grey_accessibilityID(kToolsMenuNewWindowId);
}

+ (id<GREYMatcher>)searchBar {
  // Match using the accessibility trait for a search field.
  return grey_allOf(grey_accessibilityTrait(UIAccessibilityTraitSearchField),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)copyActivityButton {
  id<GREYMatcher> copyStaticText = [ChromeMatchersAppInterface
      staticTextWithAccessibilityLabel:l10n_util::GetNSString(
                                           IDS_IOS_SHARE_MENU_COPY)];
  return grey_allOf(
      copyStaticText,
      grey_ancestor(grey_kindOfClassName(@"UIActivityActionGroupCell")), nil);
}

+ (id<GREYMatcher>)copyLinkButton {
  int stringId = IDS_IOS_COPY_LINK_ACTION_TITLE;
  return [ChromeMatchersAppInterface
      contextMenuItemWithAccessibilityLabelID:stringId];
}

+ (id<GREYMatcher>)editButton {
  int stringId = IDS_IOS_EDIT_ACTION_TITLE;
  return [ChromeMatchersAppInterface
      contextMenuItemWithAccessibilityLabelID:stringId];
}

+ (id<GREYMatcher>)moveButton {
  return [ChromeMatchersAppInterface contextMenuItemWithAccessibilityLabelID:
                                         IDS_IOS_BOOKMARK_CONTEXT_MENU_MOVE];
}

+ (id<GREYMatcher>)readingListMarkAsReadButton {
  return
      [ChromeMatchersAppInterface contextMenuItemWithAccessibilityLabelID:
                                      IDS_IOS_READING_LIST_MARK_AS_READ_ACTION];
}

+ (id<GREYMatcher>)readingListMarkAsUnreadButton {
  return [ChromeMatchersAppInterface
      contextMenuItemWithAccessibilityLabelID:
          IDS_IOS_READING_LIST_MARK_AS_UNREAD_ACTION];
}

+ (id<GREYMatcher>)deleteButton {
  return [ChromeMatchersAppInterface
      contextMenuItemWithAccessibilityLabelID:IDS_IOS_DELETE_ACTION_TITLE];
}

+ (id<GREYMatcher>)swipeActionDeleteButton {
  NSString* buttonClass;
  if (iOS26_OR_ABOVE()) {
    buttonClass = @"_UISwipeActionDynamicButton";
  } else {
    buttonClass = @"UISwipeActionStandardButton";
  }
  return grey_allOf(
      [ChromeMatchersAppInterface
          buttonWithAccessibilityLabelID:IDS_IOS_DELETE_ACTION_TITLE],
      grey_accessibilityTrait(UIAccessibilityTraitButton),
      grey_kindOfClassName(buttonClass), grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)contextMenuCopyButton {
  return [ChromeMatchersAppInterface
      contextMenuItemWithAccessibilityLabelID:(IDS_IOS_CONTENT_CONTEXT_COPY)];
}

+ (id<GREYMatcher>)NTPOmnibox {
  if (IsIPad()) {
    return [self defocusedLocationView];
  } else {
    return grey_accessibilityID(kNTPFakeOmniboxAccessibilityButton);
  }
}

+ (id<GREYMatcher>)fakeOmnibox {
  return grey_accessibilityID(ntp_home::FakeOmniboxAccessibilityID());
}

+ (id<GREYMatcher>)snackbarViewMatcher {
  return grey_accessibilityID(kSnackbarAccessibilityId);
}

+ (id<GREYMatcher>)discoverHeaderLabel {
  return grey_accessibilityID(ntp_home::DiscoverHeaderTitleAccessibilityID());
}

+ (id<GREYMatcher>)ntpLogo {
  return grey_accessibilityID(ntp_home::NTPLogoAccessibilityID());
}

+ (id<GREYMatcher>)webViewMatcher {
  return web::WebViewInWebState(chrome_test_util::GetCurrentWebState());
}

+ (id<GREYMatcher>)webStateScrollViewMatcher {
  return web::WebViewScrollView(chrome_test_util::GetCurrentWebState());
}

+ (id<GREYMatcher>)webStateScrollViewMatcherInWindowWithNumber:
    (int)windowNumber {
  return web::WebViewScrollView(
      chrome_test_util::GetCurrentWebStateForWindowWithNumber(windowNumber));
}

+ (id<GREYMatcher>)historyClearBrowsingDataButton {
  return grey_accessibilityID(kHistoryToolbarClearBrowsingButtonIdentifier);
}

+ (id<GREYMatcher>)openInButton {
  return grey_allOf(
      grey_accessibilityID(kDownloadManagerOpenInAccessibilityIdentifier),
      grey_interactable(), nil);
}

+ (id<GREYMatcher>)openPDFButton {
  return grey_allOf(
      grey_accessibilityID(kDownloadManagerOpenAccessibilityIdentifier),
      grey_interactable(), nil);
}

+ (id<GREYMatcher>)tabGridCellAtIndex:(unsigned int)index {
  return grey_allOf(grey_accessibilityID(IdentifierForGridCellAtIndex(index)),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridGroupCellAtIndex:(unsigned int)index {
  return grey_allOf(
      grey_accessibilityID(IdentifierForGridGroupCellAtIndex(index)),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridGroupCellWithName:(NSString*)groupName
                                      count:(NSInteger)count {
  return grey_allOf(
      grey_accessibilityLabel(l10n_util::GetNSStringF(
          IDS_IOS_TAB_GROUP_CELL_ACCESSIBILITY_TITLE,
          base::SysNSStringToUTF16(groupName), base::NumberToString16(count))),
      grey_kindOfClassName(@"GroupGridCell"), grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabStripCellAtIndex:(unsigned int)index {
  return grey_allOf(grey_accessibilityID(IdentifierForStripCellAtIndex(index)),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabStripGroupCellAtIndex:(unsigned int)index {
  return grey_allOf(
      grey_accessibilityID(IdentifierForStripGroupCellAtIndex(index)),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)blueDotOnTabStripCellAtIndex:(unsigned int)index {
  return grey_allOf(
      grey_accessibilityID(
          TabStripTabItemConstants.blueDotAccessibilityIdentifier),
      grey_ancestor(grey_accessibilityID(IdentifierForStripCellAtIndex(index))),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)notificationDotOnTabStripGroupCellAtIndex:
    (unsigned int)index {
  return grey_allOf(
      grey_accessibilityID(
          TabStripGroupItemConstants.notificationDotAccessibilityIdentifier),
      grey_ancestor(
          grey_accessibilityID(IdentifierForStripGroupCellAtIndex(index))),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGroupsPanelNotificationCellAtIndex:(unsigned int)index {
  return grey_allOf(
      grey_accessibilityID(
          IdentifierForTabGroupsPanelNotificationCellAtIndex(index)),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGroupsPanelCellAtIndex:(unsigned int)index {
  return grey_allOf(
      grey_accessibilityID(IdentifierForTabGroupsPanelCellAtIndex(index)),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGroupsPanelCellWithName:(NSString*)groupName
                                        count:(NSInteger)count
                                       shared:(BOOL)shared {
  NSString* numberOfTabsString =
      l10n_util::GetPluralNSStringF(IDS_IOS_TAB_GROUP_TABS_NUMBER, count);
  int messageID =
      shared ? IDS_IOS_TAB_GROUPS_PANEL_CELL_SHARED_ACCESSIBILITY_LABEL_FORMAT
             : IDS_IOS_TAB_GROUPS_PANEL_CELL_ACCESSIBILITY_LABEL_FORMAT;
  return grey_allOf(grey_accessibilityLabel(l10n_util::GetNSStringF(
                        messageID, base::SysNSStringToUTF16(groupName),
                        base::SysNSStringToUTF16(numberOfTabsString),
                        base::SysNSStringToUTF16(@"Created just now"))),
                    grey_kindOfClassName(@"TabGroupsPanelCell"),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGroupRecentActivityCellAtIndex:(unsigned int)index {
  return grey_allOf(
      grey_accessibilityID(IdentifierForRecentActivityLogCellAtIndex(index)),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGroupActivityLabelOnGroupCellAtIndex:(unsigned int)index {
  return grey_allOf(grey_accessibilityID(kTabCellActivityLabelIdentifier),
                    grey_ancestor(grey_accessibilityID(
                        IdentifierForGridGroupCellAtIndex(index))),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGroupActivityLabelOnGridCellAtIndex:(unsigned int)index {
  return grey_allOf(
      grey_accessibilityID(kTabCellActivityLabelIdentifier),
      grey_ancestor(grey_accessibilityID(IdentifierForGridCellAtIndex(index))),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridDoneButton {
  GREYMatchesBlock matches = ^BOOL(id element) {
    UIView* view = base::apple::ObjCCast<UIView>(element);
    if (!view) {
      return NO;
    }
    UIWindow* window = view.window;
    if (!window) {
      return NO;
    }

    if (IsChromeNextIaEnabled()) {
      UITraitCollection* traitCollection = window.traitCollection;
      BOOL isRegularXRegular = traitCollection.verticalSizeClass ==
                                   UIUserInterfaceSizeClassRegular &&
                               traitCollection.horizontalSizeClass ==
                                   UIUserInterfaceSizeClassRegular;

      // The iPhone Duo folded layout has no App Bar: like in Regular x Regular,
      // the tab grid shows its own "Done" button.
      if (isRegularXRegular || IsDuoFoldedLayout(traitCollection)) {
        id<GREYMatcher> tabGridDoneMatcher = grey_allOf(
            grey_accessibilityID(kTabGridExitTabGridButtonIdentifier),
            grey_sufficientlyVisible(), nil);
        return [tabGridDoneMatcher matches:element];
      }
      return [[ChromeMatchersAppInterface showTabsButton] matches:element];
    } else {
      id<GREYMatcher> doneButtonMatcher =
          grey_allOf(grey_accessibilityID(kTabGridExitTabGridButtonIdentifier),
                     grey_sufficientlyVisible(), nil);
      return [doneButtonMatcher matches:element];
    }
  };

  GREYDescribeToBlock describe = ^void(id<GREYDescription> description) {
    [description appendText:@"tabGridDoneButton"];
  };

  return [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                              descriptionBlock:describe];
}

+ (id<GREYMatcher>)tabGridSelectShowHistoryCell {
  return grey_allOf(grey_accessibilityID(
                        kRecentTabsShowFullHistoryCellAccessibilityIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridRegularTabsEmptyStateView {
  return grey_allOf(
      grey_accessibilityID(kTabGridRegularTabsEmptyStateIdentifier),
      grey_minimumVisiblePercent(0.7), nil);
}

+ (id<GREYMatcher>)tabGridNewTabButton {
  return grey_allOf(
      [self buttonWithAccessibilityLabelID:IDS_IOS_TAB_GRID_CREATE_NEW_TAB],
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridNewIncognitoTabButton {
  return grey_allOf([self buttonWithAccessibilityLabelID:
                              IDS_IOS_TAB_GRID_CREATE_NEW_INCOGNITO_TAB],
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridOpenTabsPanelButton {
  return grey_accessibilityID(kTabGridRegularTabsPageButtonIdentifier);
}

+ (id<GREYMatcher>)tabGridIncognitoTabsPanelButton {
  return grey_accessibilityID(kTabGridIncognitoTabsPageButtonIdentifier);
}

+ (id<GREYMatcher>)tabGridOtherDevicesPanelButton {
  return grey_accessibilityID(kTabGridRemoteTabsPageButtonIdentifier);
}

+ (id<GREYMatcher>)tabGroupSnackBar:(NSInteger)tabGroupCount {
  NSString* messageLabel =
      base::SysUTF16ToNSString(l10n_util::GetPluralStringFUTF16(
          IDS_IOS_TAB_GROUP_SNACKBAR_LABEL, tabGroupCount));
  return grey_allOf([ChromeMatchersAppInterface snackbarViewMatcher],
                    grey_descendant(grey_text(messageLabel)), nil);
}

+ (id<GREYMatcher>)tabGroupSnackBarAction {
  return grey_allOf(grey_accessibilityID(kSnackbarButtonAccessibilityId),
                    grey_buttonTitle(l10n_util::GetNSString(
                        IDS_IOS_TAB_GROUP_SNACKBAR_ACTION)),
                    nil);
}

+ (id<GREYMatcher>)tabGridTabGroupsPanelButton {
  return grey_accessibilityID(kTabGridTabGroupsPageButtonIdentifier);
}

+ (id<GREYMatcher>)tabGridNormalModePageControl {
  return grey_allOf(
      grey_kindOfClassName(@"UIControl"),
      grey_descendant(
          [ChromeMatchersAppInterface tabGridIncognitoTabsPanelButton]),
      grey_descendant([ChromeMatchersAppInterface tabGridOpenTabsPanelButton]),
      grey_descendant([ChromeMatchersAppInterface tabGridTabGroupsPanelButton]),
      grey_ancestor(grey_kindOfClassName(@"UIToolbar")),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridInactiveTabsButton {
  return grey_allOf(
      grey_accessibilityID(kInactiveTabsButtonAccessibilityIdentifier),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridBackground {
  return grey_accessibilityID(kGridBackgroundIdentifier);
}

+ (id<GREYMatcher>)regularTabGrid {
  return grey_accessibilityID(kRegularTabGridIdentifier);
}

+ (id<GREYMatcher>)incognitoTabGrid {
  return grey_accessibilityID(kIncognitoTabGridIdentifier);
}

+ (id<GREYMatcher>)inactiveTabGrid {
  return grey_accessibilityID(kInactiveTabGridIdentifier);
}

+ (id<GREYMatcher>)tabGridCloseButtonForCellAtIndex:(unsigned int)index {
  return grey_allOf(
      grey_ancestor(grey_accessibilityID(IdentifierForGridCellAtIndex(index))),
      grey_accessibilityID(kGridCellCloseButtonIdentifier),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridCloseButtonForGroupCellAtIndex:(unsigned int)index {
  return grey_allOf(grey_ancestor(grey_accessibilityID(
                        IdentifierForGridGroupCellAtIndex(index))),
                    grey_accessibilityID(kGridCellCloseButtonIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)settingsPasswordMatcher {
  return grey_accessibilityID(kPasswordsSettingsTableViewId);
}

+ (id<GREYMatcher>)settingsPasswordSearchMatcher {
  return grey_accessibilityID(kPasswordsSearchBarID);
}

+ (id<GREYMatcher>)settingsProfileMatcher {
  return grey_accessibilityID(kAutofillProfileTableViewID);
}

+ (id<GREYMatcher>)settingsCreditCardMatcher {
  return grey_accessibilityID(kAutofillCreditCardTableViewId);
}

+ (id<GREYMatcher>)autofillSuggestionViewMatcher {
  return grey_accessibilityID(kFormSuggestionLabelAccessibilityIdentifier);
}

+ (id<GREYMatcher>)settingsBottomToolbarDeleteButton {
  return grey_accessibilityID(kSettingsToolbarDeleteButtonId);
}

+ (id<GREYMatcher>)settingsSearchEngineButton {
  return grey_accessibilityID(kSettingsSearchEngineCellId);
}

+ (id<GREYMatcher>)settingsAddressBarButton {
  return grey_accessibilityID(kSettingsAddressBarCellId);
}

+ (id<GREYMatcher>)settingsGeminiInChromeButton {
  return grey_accessibilityID(kSettingsBWGSettingsCellId);
}

+ (id<GREYMatcher>)contentViewSmallerThanScrollView {
  GREYMatchesBlock matches = ^BOOL(UIView* view) {
    UIScrollView* scrollView = base::apple::ObjCCast<UIScrollView>(view);
    return scrollView &&
           scrollView.contentSize.height < scrollView.bounds.size.height;
  };
  GREYDescribeToBlock describe = ^void(id<GREYDescription> description) {
    [description
        appendText:@"Not a scroll view or the scroll view content is bigger "
                   @"than the scroll view bounds"];
  };
  return [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                              descriptionBlock:describe];
}

+ (id<GREYMatcher>)settingsToolbarAddButton {
  return grey_accessibilityID(kSettingsToolbarAddButtonId);
}

+ (id<GREYMatcher>)cellCanBeSwipedToDismissed {
  GREYMatchesBlock matches = ^BOOL(id element) {
    if (![element isKindOfClass:UITableViewCell.class]) {
      return NO;
    }

    UITableViewCell* cell =
        base::apple::ObjCCastStrict<UITableViewCell>(element);

    // Try to find the TableView containing the cell.
    UIView* potential_table_view = [cell superview];
    while (![potential_table_view isKindOfClass:UITableView.class] &&
           potential_table_view.superview) {
      potential_table_view = potential_table_view.superview;
    }

    if (![potential_table_view isKindOfClass:UITableView.class]) {
      return NO;
    }

    UITableView* table_view =
        base::apple::ObjCCastStrict<UITableView>(potential_table_view);

    NSIndexPath* index_path = [table_view indexPathForCell:cell];

    return [table_view.dataSource tableView:table_view
                      canEditRowAtIndexPath:index_path];
  };
  GREYDescribeToBlock describe = ^void(id<GREYDescription> description) {
    [description appendText:@"cellCanBeSwipedToDismissed"];
  };
  return [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                              descriptionBlock:describe];
}

+ (id<GREYMatcher>)passwordsTableViewMatcher {
  return grey_accessibilityID(kPasswordsTableViewID);
}

+ (id<GREYMatcher>)defaultBrowserSettingsTableViewMatcher {
  return grey_accessibilityID(kDefaultBrowserSettingsTableViewId);
}

+ (id<GREYMatcher>)safetyCheckTableViewMatcher {
  return grey_accessibilityID(
      SafetyCheckTableViewController.accessibilityIdentifier);
}

+ (id<GREYMatcher>)autofillAndPasswordsTableViewMatcher {
  return grey_accessibilityID(kAutofillAndPasswordsTableViewIdentifier);
}

+ (id<GREYMatcher>)toolbarButtonWithID:(NSString*)buttonID {
  if (!iOS26_OR_ABOVE()) {
    return grey_allOf(grey_accessibilityID(buttonID),
                      grey_ancestor(grey_kindOfClassName(@"UIToolbar")), nil);
  }

  return grey_allOf(grey_accessibilityID(buttonID),
                    grey_anyOf(grey_kindOfClassName(@"_UIButtonBarButton"),
                               grey_kindOfClassName(@"UIButton"), nil),
                    nil);
}

#pragma mark - Overflow Menu Destinations

+ (id<GREYMatcher>)bookmarksDestinationButton {
  return grey_accessibilityID(kToolsMenuBookmarksId);
}

+ (id<GREYMatcher>)downloadsDestinationButton {
  return grey_accessibilityID(kToolsMenuDownloadsId);
}

+ (id<GREYMatcher>)historyDestinationButton {
  return grey_accessibilityID(kToolsMenuHistoryId);
}

+ (id<GREYMatcher>)passwordsDestinationButton {
  return grey_accessibilityID(kToolsMenuPasswordsId);
}

+ (id<GREYMatcher>)priceNotificationsDestinationButton {
  return grey_anyOf(
      grey_accessibilityID(kToolsMenuPriceNotifications),
      grey_accessibilityID([NSString
          stringWithFormat:@"%@-newBadge", kToolsMenuPriceNotifications]),
      nullptr);
}

+ (id<GREYMatcher>)readingListDestinationButton {
  return grey_accessibilityID(kToolsMenuReadingListId);
}

+ (id<GREYMatcher>)recentTabsDestinationButton {
  return grey_accessibilityID(kToolsMenuOtherDevicesId);
}

+ (id<GREYMatcher>)settingsDestinationButton {
  // The settings button could have a dot or something on it, changing its ID to
  // "kToolsMenuSettingsId - Dot" or something else. The matcher needs to be
  // adapted to match both.
  GREYMatchesBlock matches = ^BOOL(id element) {
    return [[element accessibilityIdentifier] hasPrefix:kToolsMenuSettingsId];
  };
  GREYDescribeToBlock describe = ^void(id<GREYDescription> description) {
    [description appendText:[NSString stringWithFormat:@"starts with('%@')",
                                                       kToolsMenuSettingsId]];
  };
  return [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                              descriptionBlock:describe];
}

+ (id<GREYMatcher>)siteInfoDestinationButton {
  return grey_accessibilityID(kToolsMenuSiteInformation);
}

+ (id<GREYMatcher>)translateDestinationButton {
  return grey_accessibilityID(kToolsMenuTranslateId);
}

+ (id<GREYMatcher>)whatsNewDestinationButton {
  return grey_accessibilityID(kToolsMenuWhatsNewId);
}

#pragma mark - Overflow Menu Actions

+ (id<GREYMatcher>)settingsActionButton {
  return grey_accessibilityID(kToolsMenuSettingsActionId);
}

#pragma mark - Incognito Interstitial

+ (id<GREYMatcher>)incognitoInterstitial {
  return grey_accessibilityID(kIncognitoInterstitialAccessibilityIdentifier);
}

+ (id<GREYMatcher>)incognitoInterstitialLabelForURL:(NSString*)url {
  return grey_allOf(grey_accessibilityID(
                        kIncognitoInterstitialURLLabelAccessibilityIdentifier),
                    grey_accessibilityLabel(url), nullptr);
}

+ (id<GREYMatcher>)incognitoInterstitialOpenInChromeIncognitoButton {
  return grey_allOf(
      [ChromeMatchersAppInterface buttonStackPrimaryButton],
      grey_accessibilityLabel(l10n_util::GetNSString(
          IDS_IOS_INCOGNITO_INTERSTITIAL_OPEN_IN_CHROME_INCOGNITO)),
      nullptr);
}

+ (id<GREYMatcher>)incognitoInterstitialOpenInChromeButton {
  return grey_allOf([ChromeMatchersAppInterface buttonStackSecondaryButton],
                    grey_accessibilityLabel(l10n_util::GetNSString(
                        IDS_IOS_INCOGNITO_INTERSTITIAL_OPEN_IN_CHROME)),
                    nullptr);
}

+ (id<GREYMatcher>)incognitoInterstitialCancelButton {
  return grey_accessibilityID(
      kIncognitoInterstitialCancelButtonAccessibilityIdentifier);
}

#pragma mark - Manual Fallback

+ (id<GREYMatcher>)activityViewHeaderWithURLHost:(NSString*)host
                                           title:(NSString*)pageTitle {
  // The title of the activity view starts as the URL, then asynchronously
  // changes to the page title. Sometimes, the activity view fails to update
  // the text to the page title, causing test flake. Allow matcher to pass
  // with either value for the activity view title.

  GREYMatchesBlock matches = ^BOOL(id element) {
    NSString* label = [element accessibilityLabel];
    NSLog(@"label is %@ %d %d", label, [label containsString:host],
          [label containsString:pageTitle]);
    return [label containsString:host] || [label containsString:pageTitle];
  };
  GREYDescribeToBlock describe = ^void(id<GREYDescription> description) {
    [description
        appendText:[NSString stringWithFormat:
                                 @"accessibilityLabel containing %@ or %@",
                                 host, pageTitle]];
  };

  return grey_allOf(
      grey_kindOfClassName(@"LPLinkView"),
      [[GREYElementMatcherBlock alloc] initWithMatchesBlock:matches
                                           descriptionBlock:describe],
      nil);
}

+ (id<GREYMatcher>)useSuggestedPasswordMatcher {
  return grey_allOf(
      [self
          buttonWithAccessibilityLabelID:IDS_IOS_USE_SUGGESTED_STRONG_PASSWORD],
      grey_interactable(), nullptr);
}

#pragma mark - Tab Grid Overflow Menu

+ (id<GREYMatcher>)tabGridOverflowMenuButton {
  return grey_allOf(grey_accessibilityID(kTabGridOverflowMenuButtonIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridOverflowMenuCloseAllButton {
  int ID = IDS_IOS_CONTENT_CONTEXT_CLOSEALLTABSANDGROUPS;
  return grey_allOf(
      [ChromeMatchersAppInterface contextMenuItemWithAccessibilityLabelID:ID],
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridOverflowMenuSelectTabsButton {
  return grey_allOf(
      [ChromeMatchersAppInterface contextMenuItemWithAccessibilityLabelID:
                                      (IDS_IOS_CONTENT_CONTEXT_SELECTTABS)],
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridEditAddToButton {
  return grey_allOf(grey_accessibilityID(kTabGridEditAddToButtonIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridEditCloseTabsButton {
  return grey_allOf(grey_accessibilityID(kTabGridEditCloseTabsButtonIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridEditSelectAllButton {
  return grey_allOf(grey_accessibilityID(kTabGridEditSelectAllButtonIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridEditShareButton {
  return grey_allOf(grey_accessibilityID(kTabGridEditShareButtonIdentifier),
                    grey_sufficientlyVisible(), nil);
}

#pragma mark - Tab Grid Search Mode

+ (id<GREYMatcher>)tabGridSearchTabsButton {
  return grey_allOf(grey_accessibilityID(kTabGridSearchButtonIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridSearchBar {
  return grey_allOf(grey_accessibilityID(kTabGridSearchBarIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridSearchCancelButton {
  return grey_allOf(grey_accessibilityID(kTabGridCancelButtonIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGridSearchModeToolbar {
  return grey_allOf(
      grey_kindOfClassName(@"UIToolbar"),
      grey_descendant([ChromeMatchersAppInterface tabGridSearchBar]),
      grey_descendant([ChromeMatchersAppInterface tabGridSearchCancelButton]),
      grey_sufficientlyVisible(), nil);
}

#pragma mark - Create Tab Group View

+ (id<GREYMatcher>)tabGroupCreationView {
  return grey_allOf(grey_accessibilityID(kCreateTabGroupViewIdentifier),
                    grey_notNil(), nil);
}

+ (id<GREYMatcher>)createTabGroupTextField {
  return grey_allOf(grey_accessibilityID(kCreateTabGroupTextFieldIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)createTabGroupTextFieldClearButton {
  return grey_allOf(
      grey_accessibilityID(kCreateTabGroupTextFieldClearButtonIdentifier),
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)createTabGroupCreateButton {
  return grey_allOf(grey_accessibilityID(kCreateTabGroupCreateButtonIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)createTabGroupCancelButton {
  return grey_allOf(grey_accessibilityID(kCreateTabGroupCancelButtonIdentifier),
                    grey_sufficientlyVisible(), nil);
}

#pragma mark - Tab Group View

+ (id<GREYMatcher>)tabGroupView {
  return grey_allOf(grey_accessibilityID(kTabGroupViewIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGroupViewTitle:(NSString*)title {
  return grey_allOf(grey_accessibilityID(kTabGroupViewTitleIdentifier),
                    grey_accessibilityLabel(title), nil);
}

+ (id<GREYMatcher>)tabGroupOverflowMenuButton {
  return grey_allOf(grey_accessibilityID(kTabGroupOverflowMenuButtonIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)closeTabGroupButton {
  return grey_allOf(grey_accessibilityID(kTabGroupCloseButtonIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGroupActivitySummaryCell {
  return grey_allOf(grey_accessibilityID(kActivitySummaryGridCellIdentifier),
                    grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)tabGroupActivitySummaryCellCloseButton {
  return grey_allOf(
      grey_accessibilityID(kActivitySummaryGridCellCloseButtonIdentifier),
      grey_sufficientlyVisible(), nil);
}

#pragma mark - Tab Groups Context Menus

+ (id<GREYMatcher>)addTabToNewGroupButton {
  return grey_allOf(
      [ChromeMatchersAppInterface
          contextMenuItemWithAccessibilityLabel:
              l10n_util::GetPluralNSStringF(
                  IDS_IOS_CONTENT_CONTEXT_ADDTABTONEWTABGROUP, 1)],
      grey_sufficientlyVisible(), nil);
}

+ (id<GREYMatcher>)addTabToGroupSubMenuButton {
  return [ChromeMatchersAppInterface
      contextMenuItemWithAccessibilityLabelID:
          IDS_IOS_CONTENT_CONTEXT_ADDTABTONEWTABGROUP_SUBMENU];
}

+ (id<GREYMatcher>)renameGroupButton {
  return [ChromeMatchersAppInterface contextMenuItemWithAccessibilityLabelID:
                                         IDS_IOS_CONTENT_CONTEXT_EDITGROUP];
}

+ (id<GREYMatcher>)ungroupButton {
  return [ChromeMatchersAppInterface
      contextMenuItemWithAccessibilityLabelID:IDS_IOS_CONTENT_CONTEXT_UNGROUP];
}

+ (id<GREYMatcher>)ungroupConfirmationButton {
  return [ChromeMatchersAppInterface
      actionSheetItemWithAccessibilityLabelID:IDS_IOS_CONTENT_CONTEXT_UNGROUP];
}

+ (id<GREYMatcher>)deleteGroupButton {
  return [ChromeMatchersAppInterface contextMenuItemWithAccessibilityLabelID:
                                         IDS_IOS_CONTENT_CONTEXT_DELETEGROUP];
}

+ (id<GREYMatcher>)deleteGroupConfirmationButton {
  return [ChromeMatchersAppInterface actionSheetItemWithAccessibilityLabelID:
                                         IDS_IOS_CONTENT_CONTEXT_DELETEGROUP];
}

+ (id<GREYMatcher>)closeGroupButton {
  return [ChromeMatchersAppInterface contextMenuItemWithAccessibilityLabelID:
                                         IDS_IOS_CONTENT_CONTEXT_CLOSEGROUP];
}

+ (id<GREYMatcher>)shareGroupButton {
  return
      [ChromeMatchersAppInterface contextMenuItemWithAccessibilityLabelID:
                                      IDS_IOS_CONTENT_CONTEXT_SHARELOCALGROUP];
}

+ (id<GREYMatcher>)manageGroupButton {
  return [ChromeMatchersAppInterface
      contextMenuItemWithAccessibilityLabelID:
          IDS_IOS_CONTENT_CONTEXT_MANAGESHAREDGROUP];
}

+ (id<GREYMatcher>)recentActivityButton {
  return
      [ChromeMatchersAppInterface contextMenuItemWithAccessibilityLabelID:
                                      IDS_IOS_CONTENT_CONTEXT_RECENTACTIVITY];
}

+ (id<GREYMatcher>)leaveSharedGroupButton {
  return
      [ChromeMatchersAppInterface contextMenuItemWithAccessibilityLabelID:
                                      IDS_IOS_CONTENT_CONTEXT_LEAVESHAREDGROUP];
}

+ (id<GREYMatcher>)leaveSharedGroupConfirmationButton {
  return
      [ChromeMatchersAppInterface actionSheetItemWithAccessibilityLabelID:
                                      IDS_IOS_CONTENT_CONTEXT_LEAVESHAREDGROUP];
}

+ (id<GREYMatcher>)deleteSharedGroupButton {
  return [ChromeMatchersAppInterface
      contextMenuItemWithAccessibilityLabelID:
          IDS_IOS_CONTENT_CONTEXT_DELETESHAREDGROUP];
}

+ (id<GREYMatcher>)deleteSharedConfirmationButton {
  return [ChromeMatchersAppInterface
      actionSheetItemWithAccessibilityLabelID:
          IDS_IOS_CONTENT_CONTEXT_DELETESHAREDGROUP];
}

+ (id<GREYMatcher>)keepSharedConfirmationButton {
  return
      [ChromeMatchersAppInterface actionSheetItemWithAccessibilityLabelID:
                                      IDS_IOS_CONTENT_CONTEXT_KEEPSHAREDGROUP];
}

+ (id<GREYMatcher>)fakeShareFlowView {
  return grey_accessibilityID(kFakeShareFlowIdentifier);
}

+ (id<GREYMatcher>)fakeManageFlowView {
  return grey_accessibilityID(kFakeManageFlowIdentifier);
}

+ (id<GREYMatcher>)fakeJoinFlowView {
  return grey_accessibilityID(kFakeJoinFlowIdentifier);
}

#pragma mark - Tab Groups Panel

+ (id<GREYMatcher>)tabGroupsPanel {
  return grey_allOf(grey_accessibilityID(kTabGroupsPanelIdentifier),
                    grey_sufficientlyVisible(), nil);
}

#pragma mark - Button Stack

+ (id<GREYMatcher>)buttonStackPrimaryButton {
  return grey_accessibilityID(kButtonStackPrimaryActionAccessibilityIdentifier);
}

+ (id<GREYMatcher>)buttonStackSecondaryButton {
  return grey_accessibilityID(
      kButtonStackSecondaryActionAccessibilityIdentifier);
}

+ (id<GREYMatcher>)buttonStackTertiaryButton {
  return grey_accessibilityID(
      kButtonStackTertiaryActionAccessibilityIdentifier);
}

+ (id<GREYMatcher>)buttonStackCheckmarkSymbol {
  return grey_accessibilityID(
      kButtonStackCheckmarkSymbolAccessibilityIdentifier);
}

@end

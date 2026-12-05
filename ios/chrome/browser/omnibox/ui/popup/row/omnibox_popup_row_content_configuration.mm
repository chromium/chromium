// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/ui/popup/row/omnibox_popup_row_content_configuration.h"

#import "base/check.h"
#import "base/ios/ios_util.h"
#import "base/strings/sys_string_conversions.h"
#import "components/omnibox/common/omnibox_features.h"
#import "ios/chrome/browser/omnibox/model/suggestions/autocomplete_suggestion.h"
#import "ios/chrome/browser/omnibox/public/omnibox_popup_accessibility_identifier_constants.h"
#import "ios/chrome/browser/omnibox/public/omnibox_ui_features.h"
#import "ios/chrome/browser/omnibox/ui/popup/row/omnibox_popup_row_content_view.h"
#import "ios/chrome/browser/omnibox/ui/popup/row/omnibox_popup_row_delegate.h"
#import "ios/chrome/browser/omnibox/ui/popup/row/omnibox_popup_row_util.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/rtl_geometry.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/pointer_interaction_util.h"
#import "ios/chrome/common/ui/util/ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {
/// Maximum number of lines displayed for search suggestions.
const NSInteger kWrappingSuggestNumberOfLines = 2;

}  // namespace

NSString* const OmniboxPopupRowCellReuseIdentifier = @"OmniboxPopupRowCell";
const CGFloat kOmniboxPopupCellMinimumHeight = 58;

/// Redefines "Content View interface" as readwrite.
@interface OmniboxPopupRowContentConfiguration ()

// Background.
@property(nonatomic, assign, readwrite) BOOL isBackgroundHighlighted;

// Leading Icon.
@property(nonatomic, strong, readwrite) id<OmniboxIcon> leadingIcon;
@property(nonatomic, assign, readwrite) BOOL leadingIconHighlighted;

// Primary text.
@property(nonatomic, strong, readwrite) NSAttributedString* primaryText;
@property(nonatomic, assign, readwrite) NSInteger primaryTextNumberOfLines;

// Secondary Text.
@property(nonatomic, strong, readwrite) NSAttributedString* secondaryText;
@property(nonatomic, assign, readwrite) NSInteger secondaryTextNumberOfLines;
@property(nonatomic, assign, readwrite) BOOL secondaryTextFading;
@property(nonatomic, assign, readwrite) BOOL secondaryTextDisplayAsURL;

// Trailing Icon type.
@property(nonatomic, readwrite) TrailingIconType trailingIconType;

// Margins.
@property(nonatomic, assign, readwrite)
    NSDirectionalEdgeInsets directionalLayoutMargin;
@property(nonatomic, assign, readwrite) BOOL isPopoutOmnibox;

@end

@implementation OmniboxPopupRowContentConfiguration

/// Layout this cell with the given data before displaying.
+ (instancetype)cellConfiguration {
  return [[OmniboxPopupRowContentConfiguration alloc] init];
}

+ (NSAttributedString*)highlightedAttributedStringWithString:
    (NSAttributedString*)string {
  if (!string.length) {
    return nil;
  }
  NSMutableAttributedString* mutableString =
      [[NSMutableAttributedString alloc] initWithAttributedString:string];
  [mutableString addAttribute:NSForegroundColorAttributeName
                        value:[UIColor whiteColor]
                        range:NSMakeRange(0, string.length)];
  return mutableString;
}

- (void)setSuggestion:(id<AutocompleteSuggestion>)suggestion {
  _suggestion = suggestion;

  // Leading Icon.
  _leadingIcon = _suggestion.icon;

  // Primary Text.
  _primaryText = _suggestion.text;
  if (_suggestion.isWrapping) {
    _primaryTextNumberOfLines = kWrappingSuggestNumberOfLines;
  } else {
    _primaryTextNumberOfLines = 1;
  }

  // Secondary Text.
  _secondaryText = _suggestion.detailText;
  const BOOL allowsMultilineSecondary = _suggestion.wrapSecondaryText;
  _secondaryTextNumberOfLines =
      allowsMultilineSecondary ? _suggestion.numberOfLines : 1;
  _secondaryTextFading = !allowsMultilineSecondary;
  _secondaryTextDisplayAsURL = _suggestion.isURL;

  // Trailing Button.
  self.trailingIconType = TrailingIconType::kNone;
  NSString* trailingButtonActionName = nil;
  if (_suggestion.isTabMatch) {
    self.trailingIconType = TrailingIconType::kOpenExistingTab;
    trailingButtonActionName =
        l10n_util::GetNSString(IDS_IOS_OMNIBOX_POPUP_SWITCH_TO_OPEN_TAB);
  } else {
    switch (_suggestion.actionIcon) {
      case omnibox::SuggestTemplateInfo::NAVIGATION_ARROW:
        // The arrow is only an indicator and has no action of its own.
        self.trailingIconType = TrailingIconType::kNavigationArrow;
        break;
      case omnibox::SuggestTemplateInfo::DOT:
        // The dot is only an indicator and has no action of its own.
        self.trailingIconType = TrailingIconType::kDot;
        break;
      default:
        if (_suggestion.isAppendable) {
          self.trailingIconType = TrailingIconType::kRefineQuery;
          trailingButtonActionName =
              l10n_util::GetNSString(IDS_IOS_OMNIBOX_POPUP_APPEND);
        }
        break;
    }
  }

  // Accessibility actions.
  NSMutableArray<UIAccessibilityCustomAction*>* customActions =
      [[NSMutableArray alloc] init];
  if (trailingButtonActionName) {
    [customActions addObject:[[UIAccessibilityCustomAction alloc]
                                 initWithName:trailingButtonActionName
                                       target:self
                                     selector:@selector(trailingButtonTapped)]];
  }
  self.accessibilityCustomActions = customActions;
}

#pragma mark - UIContentConfiguration

- (id)copyWithZone:(NSZone*)zone {
  __typeof__(self) configuration = [[self.class alloc] init];
  configuration.suggestion = self.suggestion;
  configuration.delegate = self.delegate;
  configuration.indexPath = self.indexPath;
  configuration.showSeparator = self.showSeparator;
  configuration.semanticContentAttribute = self.semanticContentAttribute;
  configuration.faviconRetriever = self.faviconRetriever;
  configuration.imageRetriever = self.imageRetriever;
  configuration.refineQueryArrowDirectionDown =
      self.refineQueryArrowDirectionDown;

  // Setting `suggestion` already sets some properties in "Content View
  // interface". Update the properties that can change with
  // `updatedConfigurationForState`.
  configuration.isBackgroundHighlighted = self.isBackgroundHighlighted;
  configuration.leadingIconHighlighted = self.leadingIconHighlighted;
  configuration.primaryText = self.primaryText;
  configuration.secondaryText = self.secondaryText;
  configuration.directionalLayoutMargin = self.directionalLayoutMargin;
  configuration.isPopoutOmnibox = self.isPopoutOmnibox;
  configuration.trailingIconType = self.trailingIconType;
  configuration.presentationContext = _presentationContext;
  return configuration;
}

- (UIView<UIContentView>*)makeContentView {
  return [[OmniboxPopupRowContentView alloc] initWithConfiguration:self];
}

/// Updates the configuration for different state of the view. This contains
/// everything that can change in the configuration's lifetime.
- (instancetype)updatedConfigurationForState:(id<UIConfigurationState>)state {
  if (![state isKindOfClass:[UIViewConfigurationState class]]) {
    return self;
  }
  OmniboxPopupRowContentConfiguration* configuration = [self copy];

  UIViewConfigurationState* viewState = state;
  // Highlight.
  const BOOL allowHighlight = viewState.highlighted || viewState.selected;
  configuration.isBackgroundHighlighted = allowHighlight;
  configuration.leadingIconHighlighted = allowHighlight;
  configuration.primaryText =
      allowHighlight
          ? [self.class highlightedAttributedStringWithString:_suggestion.text]
          : _suggestion.text;
  configuration.secondaryText =
      allowHighlight
          ? [self.class highlightedAttributedStringWithString:_suggestion
                                                                  .detailText]
          : _suggestion.detailText;

  // Update margins for popout omnibox. Popout omnibox is only available on
  // regular size class.
  configuration.isPopoutOmnibox =
      ShouldApplyOmniboxPopoutLayout(state.traitCollection);

  return configuration;
}

#pragma mark - Private

/// Handles tap on the trailing button.
- (void)trailingButtonTapped {
  CHECK(_indexPath);
  [self.delegate omniboxPopupRowWithConfiguration:self
                  didTapTrailingButtonAtIndexPath:_indexPath];
}

@end

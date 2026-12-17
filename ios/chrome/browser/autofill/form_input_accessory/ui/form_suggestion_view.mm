// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_suggestion_view.h"

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/i18n/rtl.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/strings/strcat.h"
#import "components/autofill/core/browser/filling/filling_product.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_mutator.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_suggestion_label.h"
#import "ios/chrome/browser/autofill/model/features.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_client.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_constants.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/rtl_geometry.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/elements/form_input_accessory_view.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

using autofill::FillingProduct;
using autofill::SuggestionType;
using base::UmaHistogramSparse;

namespace {

// Vertical margin between suggestions and the edge of the suggestion content
// frame.
constexpr CGFloat kSuggestionVerticalMargin = 6;

// Horizontal margin around suggestions (i.e. between suggestions, and between
// the end suggestions and the suggestion content frame).
constexpr CGFloat kSuggestionHorizontalMargin = 6;

// Horizontal space between suggestions.
constexpr CGFloat kSpacing = 4;

// Horizontal margin at the end of the last suggestion.
constexpr CGFloat kSuggestionEndHorizontalMargin = 10;

// Initial spacing between suggestion chips at the beginning of the scroll hint
// animation.
constexpr CGFloat kScrollHintInitialSpacing = 50;

// The amount of time (in seconds) the scroll hint animation takes.
constexpr CGFloat kScrollHintDuration = 0.5;

// Leading horizontal offset.
constexpr CGFloat kLeadingOffset = 16;

// Top and bottom padding when using liquid glass.
constexpr CGFloat kLiquidGlassVerticalPadding = 10;

// Width of the suggestion separator when using liquid glass.
constexpr CGFloat kLiquidGlassSeparatorWidth = 1.0;

// Logs the right histogram when a suggestion from the keyboard accessory is
// selected. `suggestion_type` is the type of the selected suggestion and
// `index` is the position of the selected position among the available
// suggestions.
void LogSelectedSuggestionIndexMetric(SuggestionType suggestion_type,
                                      NSInteger index) {
  FillingProduct filling_product =
      GetFillingProductFromSuggestionType(suggestion_type);
  UmaHistogramSparse(base::StrCat({"Autofill.UserAcceptedSuggestionAtIndex.",
                                   FillingProductToString(filling_product),
                                   ".KeyboardAccessory"}),
                     index);
}

// Returns the display description for a suggestion. If `username` is not nil,
// it is appended to the description for duplicate webauthn credentials.
NSString* DisplayDescriptionForSuggestion(FormSuggestion* suggestion,
                                          BOOL showRPId,
                                          NSString* username) {
  if (suggestion.type == autofill::SuggestionType::kWebauthnCredential) {
    NSString* passkeyLabel =
        l10n_util::GetNSString(IDS_IOS_PASSKEY_SUGGESTION_LABEL);
    if (username.length > 0) {
      if (showRPId) {
        return [NSString stringWithFormat:@"%@ • %@ • %@", passkeyLabel,
                                          username, suggestion.minorValue];
      }
      return [NSString stringWithFormat:@"%@ • %@", passkeyLabel, username];
    }
    if (showRPId) {
      return [NSString
          stringWithFormat:@"%@ • %@", passkeyLabel, suggestion.minorValue];
    }
    return passkeyLabel;
  }
  return suggestion.displayDescription;
}

}  // namespace

@interface FormSuggestionView () <FormSuggestionLabelDelegate>

// The FormSuggestions that are displayed by this view.
@property(nonatomic) NSArray<FormSuggestion*>* suggestions;

// The stack view with the suggestions.
@property(nonatomic) UIStackView* stackView;

// The view containing accessory buttons at the trailing end,
// after the form suggestion view.
@property(nonatomic, weak) UIView* accessoryTrailingView;

// The activity indicator shown when the view is loading.
@property(nonatomic, weak) UIActivityIndicatorView* activityIndicatorView;

// The precomputed display descriptions for suggestions.
@property(nonatomic, strong)
    NSMapTable<FormSuggestion*, NSString*>* displayDescriptions;

@end

@implementation FormSuggestionView {
  // Whether the size of the accessory is compact.
  BOOL _isCompact;
}

#pragma mark - Public

- (instancetype)init {
  if ((self = [super init])) {
    _isCompact = YES;
  }
  return self;
}

- (void)setSuggestions:(NSArray<FormSuggestion*>*)suggestions {
  if (_suggestions != suggestions) {
    _suggestions = [suggestions copy];
    [self precomputeDisplayDescriptions];
  }
}

- (void)precomputeDisplayDescriptions {
  self.displayDescriptions = [NSMapTable strongToStrongObjectsMapTable];
  if (!self.suggestions.count) {
    return;
  }

  NSMutableDictionary<NSString*, NSNumber*>* descriptionCounts =
      [self precomputeDefaultDescriptions];
  for (FormSuggestion* suggestion in self.suggestions) {
    if ([self hasDuplicateDescription:suggestion
                    descriptionCounts:descriptionCounts]) {
      [self setDisplayDescriptionForSuggestion:suggestion appendUsername:YES];
    }
  }
}

- (void)updateSuggestions:(NSArray<FormSuggestion*>*)suggestions
           showScrollHint:(BOOL)showScrollHint
    accessoryTrailingView:(UIView*)accessoryTrailingView
               completion:(void (^)(BOOL finished))completion {
  if ([self.suggestions isEqualToArray:suggestions] && !suggestions.count) {
    if (completion) {
      completion(NO);
    }
    return;
  }
  self.suggestions = suggestions;

  if (!self.stackView) {
    if (completion) {
      completion(NO);
    }
    return;
  }

  self.contentInset = UIEdgeInsetsZero;
  self.accessoryTrailingView = accessoryTrailingView;
  [self removeArrangedSubviews];
  [self createAndInsertArrangedSubviews];
  [self setContentOffset:CGPointZero];
  if (showScrollHint) {
    [self scrollHint:completion];
  } else if (completion) {
    completion(NO);
  }
}

- (void)setIsCompact:(BOOL)isCompact {
  if (_isCompact == isCompact) {
    return;
  }

  _isCompact = isCompact;
  self.stackView.layoutMargins = [self adjustedLayoutMargins];
  for (UIView* view in self.stackView.arrangedSubviews) {
    if ([view isKindOfClass:[FormSuggestionLabel class]]) {
      FormSuggestionLabel* label =
          base::apple::ObjCCastStrict<FormSuggestionLabel>(view);
      [label setIsCompact:isCompact];
    }
  }
  if (self.window) {
    [self layoutIfNeeded];
  }
}

- (void)setIsContextMenuEnabled:(BOOL)isContextMenuEnabled {
  if (_isContextMenuEnabled == isContextMenuEnabled) {
    return;
  }

  _isContextMenuEnabled = isContextMenuEnabled;
  [self removeArrangedSubviews];
  [self createAndInsertArrangedSubviews];
}

- (void)resetContentInsetAndDelegateAnimated:(BOOL)animated {
  self.delegate = nil;
  __weak __typeof(self) weakSelf = self;
  [UIView animateWithDuration:animated ? 0.2 : 0.0
                   animations:^{
                     weakSelf.contentInset = UIEdgeInsetsZero;
                   }];
}

- (void)setActivityIndicatorEnabled:(BOOL)enabled {
  if (enabled) {
    [self.activityIndicatorView startAnimating];
    self.userInteractionEnabled = NO;
    self.stackView.alpha = 0.5;
  } else {
    [self.activityIndicatorView stopAnimating];
    self.userInteractionEnabled = YES;
    self.stackView.alpha = 1.0;
  }
}

#pragma mark - UIView

- (void)willMoveToSuperview:(UIView*)newSuperview {
  // Create and add subviews the first time this moves to a superview.
  if (newSuperview && self.subviews.count == 0) {
    [self setupSubviews];
  }
  [super willMoveToSuperview:newSuperview];
}

#pragma mark - FormSuggestionLabelDelegate

- (void)didTapFormSuggestionLabel:(FormSuggestionLabel*)formSuggestionLabel {
  NSUInteger index = formSuggestionLabel.suggestionIndex;
  if ([self.mutator shouldIgnoreCompletedTapOnSuggestionAtIndex:index
                                          wasIgnoredAtTouchDown:NO]) {
    return;
  }
  FormSuggestion* suggestion = formSuggestionLabel.suggestion;
  LogSelectedSuggestionIndexMetric(suggestion.type, index);
  base::RecordAction(base::UserMetricsAction(
      suggestion.type == SuggestionType::kBackupPasswordEntry
          ? "KeyboardAccessory_SuggestionAccepted_BackupPassword"
          : "KeyboardAccessory_SuggestionAccepted"));
  [self.formSuggestionViewDelegate formSuggestionView:self
                                  didAcceptSuggestion:suggestion
                                              atIndex:index];
}

- (BOOL)shouldIgnoreTapOnFormSuggestionLabel:
    (FormSuggestionLabel*)formSuggestionLabel {
  return [self.mutator
      shouldIgnoreTapOnSuggestionAtIndex:formSuggestionLabel.suggestionIndex];
}

- (void)didIgnoreTapOnFormSuggestionLabel:
    (FormSuggestionLabel*)formSuggestionLabel {
  [self.mutator shouldIgnoreCompletedTapOnSuggestionAtIndex:formSuggestionLabel
                                                                .suggestionIndex
                                      wasIgnoredAtTouchDown:YES];
}

- (NSString*)displayDescriptionForSuggestion:(FormSuggestion*)suggestion {
  return [self.displayDescriptions objectForKey:suggestion];
}

- (void)openSettingsForSuggestion:(FormSuggestion*)suggestion {
  [self.formSuggestionViewDelegate openSettingsForSuggestion:suggestion];
}

- (void)openEditForSuggestion:(FormSuggestion*)suggestion {
  [self.formSuggestionViewDelegate openEditForSuggestion:suggestion];
}

- (void)openSourcesForSuggestion:(FormSuggestion*)suggestion {
  [self.formSuggestionViewDelegate openSourcesForSuggestion:suggestion];
}

- (void)suppressPersonalContextSuggestion:(FormSuggestion*)suggestion {
  [self.formSuggestionViewDelegate
      suppressPersonalContextSuggestion:suggestion];
}

- (BOOL)hasSourcesForSuggestion:(FormSuggestion*)suggestion {
  return [self.formSuggestionViewDelegate hasSourcesForSuggestion:suggestion];
}

- (BOOL)canSuppressPersonalContextSuggestion:(FormSuggestion*)suggestion {
  return [self.formSuggestionViewDelegate
      canSuppressPersonalContextSuggestion:suggestion];
}

- (BOOL)isPersonalContextSuggestion:(FormSuggestion*)suggestion {
  return
      [self.formSuggestionViewDelegate isPersonalContextSuggestion:suggestion];
}

#pragma mark - Helper methods

// Creates and adds subviews.
- (void)setupSubviews {
  self.showsVerticalScrollIndicator = NO;
  self.showsHorizontalScrollIndicator = NO;
  self.canCancelContentTouches = YES;
  if (IsFormInputAccessoryIgnoreEarlyTapsEnabled()) {
    // Deliver `touchesBegan:` immediately so the early-tap guard measures
    // physical touch-down instead of UIScrollView's ~150ms touch delay.
    self.delaysContentTouches = NO;
  }
  self.alwaysBounceHorizontal = YES;

  UIStackView* stackView = [[UIStackView alloc] initWithArrangedSubviews:@[]];
  stackView.axis = UILayoutConstraintAxisHorizontal;
  stackView.layoutMarginsRelativeArrangement = YES;
  stackView.layoutMargins = [self adjustedLayoutMargins];
  stackView.spacing = kSpacing;
  stackView.translatesAutoresizingMaskIntoConstraints = NO;
  [self addSubview:stackView];
  if (IsLiquidGlassEffectEnabled()) {
    AddSameConstraintsToSides(stackView, self,
                              LayoutSides::kTop | LayoutSides::kHorizontal);
  } else {
    AddSameConstraints(stackView, self);
  }
  NSLayoutConstraint* heightConstraint =
      [stackView.heightAnchor constraintEqualToAnchor:self.heightAnchor];
  heightConstraint.priority = UILayoutPriorityDefaultHigh;
  heightConstraint.active = YES;

  // Rotate the UIScrollView and its UIStackView subview 180 degrees so that the
  // first suggestion actually shows up first.
  if (base::i18n::IsRTL()) {
    self.transform = CGAffineTransformMakeRotation(M_PI);
    stackView.transform = CGAffineTransformMakeRotation(M_PI);
  }
  self.stackView = stackView;
  [self createAndInsertArrangedSubviews];

  self.accessibilityIdentifier = kFormSuggestionsViewAccessibilityIdentifier;

  UIActivityIndicatorView* activityIndicatorView =
      [[UIActivityIndicatorView alloc]
          initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleMedium];
  activityIndicatorView.translatesAutoresizingMaskIntoConstraints = NO;
  activityIndicatorView.hidesWhenStopped = YES;
  [self addSubview:activityIndicatorView];
  self.activityIndicatorView = activityIndicatorView;

  [NSLayoutConstraint activateConstraints:@[
    [activityIndicatorView.centerXAnchor
        constraintEqualToAnchor:self.frameLayoutGuide.centerXAnchor],
    [activityIndicatorView.centerYAnchor
        constraintEqualToAnchor:self.frameLayoutGuide.centerYAnchor],
  ]];
}

// Creates a tiny vertical separator.
- (UIView*)createSeparatorView {
  UIView* wrapperContainer = [[UIView alloc] init];
  wrapperContainer.translatesAutoresizingMaskIntoConstraints = NO;
  UIView* separator = [[UIView alloc] init];
  separator.backgroundColor = [UIColor colorNamed:kSeparatorColor];
  separator.translatesAutoresizingMaskIntoConstraints = NO;
  [wrapperContainer addSubview:separator];
  [NSLayoutConstraint activateConstraints:@[
    [separator.widthAnchor
        constraintEqualToConstant:kLiquidGlassSeparatorWidth],
    [separator.bottomAnchor
        constraintEqualToAnchor:wrapperContainer.bottomAnchor
                       constant:-kLiquidGlassVerticalPadding],
    [separator.topAnchor constraintEqualToAnchor:wrapperContainer.topAnchor
                                        constant:kLiquidGlassVerticalPadding],
  ]];
  return wrapperContainer;
}

// Adds a FormSuggestionLabel to this FormSuggestionView's stack view.
- (void)addFormSuggestionLabel:(FormSuggestionLabel*)label
                       atIndex:(NSUInteger)idx {
  if (IsLiquidGlassEffectEnabled()) {
    if (idx > 0) {
      [self.stackView addArrangedSubview:[self createSeparatorView]];
    }

    // This constraint is added to ensure that the keyboard accessory's
    // suggestion label maintains its height when a hardware keyboard is
    // connected and the keyboard accessory is located at the bottom of the
    // screen. Without this constraint, the label's height is reduced and looks
    // squeezed.
    [label.heightAnchor
        constraintEqualToConstant:kLargeKeyboardAccessoryHeight -
                                  (2 * kSuggestionVerticalMargin)]
        .active = YES;
  }

  [self.stackView addArrangedSubview:label];
}

// Creates a FormSuggestionLabel for each suggestion and adds them to this
// FormSuggestionView's stack view, along with the trailing view, if any.
- (void)createAndInsertArrangedSubviews {
  auto setupBlock = ^(FormSuggestion* suggestion, NSUInteger idx, BOOL* stop) {
    FormSuggestionLabel* label = [[FormSuggestionLabel alloc]
           initWithSuggestion:suggestion
                        index:idx
          numberOfSuggestions:[self.suggestions count]
        accessoryTrailingView:self.accessoryTrailingView
         isContextMenuEnabled:self.isContextMenuEnabled
                    isCompact:self->_isCompact
                     delegate:self];
    [self addFormSuggestionLabel:label atIndex:idx];
    if (idx == 0 &&
        suggestion.featureForIPH != SuggestionFeatureForIPH::kUnknown) {
      // Track the first element.
      [self.layoutGuideCenter referenceView:label
                                  underName:kAutofillFirstSuggestionGuide];
    }
  };
  [self.suggestions enumerateObjectsUsingBlock:setupBlock];
  if (self.trailingView) {
    [self.stackView addArrangedSubview:self.trailingView];
  }
}

// Removes all arranged subviews from `stackView`.
- (void)removeArrangedSubviews {
  if (!self.stackView) {
    return;
  }

  for (UIView* view in [self.stackView.arrangedSubviews copy]) {
    [self.stackView removeArrangedSubview:view];
    [view removeFromSuperview];
  }
}

// Performs the scroll hint. This is triggered when the keyboard accessory
// initially receives suggestions.
- (void)scrollHint:(void (^)(BOOL finished))completion {
  if (!self.stackView.arrangedSubviews.count) {
    if (completion) {
      completion(NO);
    }
    return;
  }

  // Check if the view is in the current hierarchy before performing layouts.
  if (self.stackView.window) {
    // Because [self.stackView addArrangedSubview:] is called from
    // createAndInsertArrangedSubviews just before this function is called, it
    // is possible that a temporary condition (like a zero-height constraint
    // resolving) may cause the UIStackView to internally decide to remove an
    // arranged subview from its arrangedSubviews array. Because we use fast
    // enumeration (for(... in ...)) of self.stackView.arrangedSubviews below,
    // we have to make a snapshot of the subviews to avoid issues. The
    // documentation mentions that: "You cannot mutate a collection during fast
    // enumeration, even if the collection is mutable. If you attempt to add or
    // remove a collected object from within the loop, you’ll generate a runtime
    // exception." See:
    // https://developer.apple.com/library/archive/documentation/Cocoa/Conceptual/ProgrammingWithObjectiveC/FoundationTypesandCollections/FoundationTypesandCollections.html#//apple_ref/doc/uid/TP40011210-CH7-SW30
    NSArray<UIView*>* subviewsSnapshot = [self.stackView.arrangedSubviews copy];

    // Make sure all subview layouts are done before computing frame offsets.
    for (UIView* view in subviewsSnapshot) {
      [view layoutIfNeeded];
    }
  }

  // This creates an animation where suggestions fly in from the right.
  [self spaceSubviews:kScrollHintInitialSpacing alpha:0];
  __weak __typeof(self) weakSelf = self;
  [UIView animateWithDuration:kScrollHintDuration
                   animations:^{
                     [weakSelf spaceSubviews:-kScrollHintInitialSpacing
                                       alpha:1];
                   }
                   completion:completion];
}

// Inserts spacing between suggestion views and sets their transparency.
- (void)spaceSubviews:(CGFloat)spacing alpha:(CGFloat)alpha {
  CGFloat offset = spacing;
  for (UIView* view in self.stackView.arrangedSubviews) {
    CGRect frame = view.frame;
    frame.origin.x += offset;
    view.frame = frame;
    view.alpha = alpha;
    offset += spacing;
  }
}

// Adjust origin based on whether the keyboard accessory is in compact mode.
- (UIEdgeInsets)adjustedLayoutMargins {
  // Because of the way the scroll view is transformed for RTL, the insets don't
  // need to be directed.
  return UIEdgeInsetsMake(
      kSuggestionVerticalMargin,
      kSuggestionHorizontalMargin + (_isCompact ? 0.0 : kLeadingOffset),
      kSuggestionVerticalMargin, kSuggestionEndHorizontalMargin);
}

// Returns YES if the suggestion label with the given RP ID should show its RP
// ID.
- (BOOL)shouldShowRPId:(NSString*)rpId {
  return [self.formSuggestionViewDelegate formSuggestionView:self
                                              shouldShowRPId:rpId];
}

// Returns a key to identify duplicate suggestions by suggestion value and
// description.
- (NSString*)duplicateKeyForSuggestion:(FormSuggestion*)suggestion {
  NSString* description = [self.displayDescriptions objectForKey:suggestion];
  return [NSString stringWithFormat:@"%@|%@", suggestion.value, description];
}

// Returns YES if the suggestion has a duplicate description.
- (BOOL)hasDuplicateDescription:(FormSuggestion*)suggestion
              descriptionCounts:
                  (NSDictionary<NSString*, NSNumber*>*)descriptionCounts {
  if (suggestion.type != autofill::SuggestionType::kWebauthnCredential) {
    return NO;
  }
  NSString* duplicateKey = [self duplicateKeyForSuggestion:suggestion];
  NSNumber* count = descriptionCounts[duplicateKey];
  return count && count.intValue > 1;
}

// Precomputes and sets the display description for `suggestion`. Fetches the
// username from the delegate when `appendUsername` is YES.
- (void)setDisplayDescriptionForSuggestion:(FormSuggestion*)suggestion
                            appendUsername:(BOOL)appendUsername {
  NSString* username = nil;
  if (appendUsername) {
    username = [self.formSuggestionViewDelegate formSuggestionView:self
                                             usernameForSuggestion:suggestion];
  }
  BOOL showRPId = [self shouldShowRPId:suggestion.minorValue];
  NSString* description =
      DisplayDescriptionForSuggestion(suggestion, showRPId, username);
  [self.displayDescriptions setObject:description forKey:suggestion];
}

// Precomputes default descriptions for suggestions.
// Returns duplicate counts.
- (NSMutableDictionary<NSString*, NSNumber*>*)precomputeDefaultDescriptions {
  NSMutableDictionary<NSString*, NSNumber*>* descriptionCounts =
      [NSMutableDictionary dictionary];
  for (FormSuggestion* suggestion in self.suggestions) {
    [self setDisplayDescriptionForSuggestion:suggestion appendUsername:NO];

    if (suggestion.type == autofill::SuggestionType::kWebauthnCredential) {
      NSString* duplicateKey = [self duplicateKeyForSuggestion:suggestion];
      NSNumber* count = descriptionCounts[duplicateKey];
      descriptionCounts[duplicateKey] = @(count ? count.intValue + 1 : 1);
    }
  }
  return descriptionCounts;
}

#pragma mark - Setters

- (void)setTrailingView:(UIView*)subview {
  if (_trailingView.superview) {
    [_stackView removeArrangedSubview:_trailingView];
    [_trailingView removeFromSuperview];
  }
  _trailingView = subview;
  if (_stackView) {
    [_stackView addArrangedSubview:_trailingView];
  }
}

@end

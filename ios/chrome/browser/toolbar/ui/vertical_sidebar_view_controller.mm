// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/ui/vertical_sidebar_view_controller.h"

#import "base/check.h"
#import "base/notreached.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/elements/vertical_sidebar_button_style.h"
#import "ios/chrome/browser/shared/ui/elements/vertical_sidebar_view.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_actions.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_factory.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_visibility.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_tab_grid_badge_button.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/grit/ios_strings.h"
#import "third_party/skia/include/core/SkColor.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "ui/gfx/color_utils.h"

namespace {

// Returns the style for content shown on `color`: unspecified for `nil` or for
// a dynamic, non-opaque (`alpha < 1`), or non-RGB color, otherwise dark for a
// dark color and light for a light one.
UIUserInterfaceStyle UserInterfaceStyleForBackgroundColor(UIColor* color) {
  if (!color) {
    return UIUserInterfaceStyleUnspecified;
  }
  UIColor* light_color = [color
      resolvedColorWithTraitCollection:
          [UITraitCollection
              traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleLight]];
  UIColor* dark_color = [color
      resolvedColorWithTraitCollection:
          [UITraitCollection
              traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleDark]];
  if (![light_color isEqual:dark_color]) {
    return UIUserInterfaceStyleUnspecified;
  }
  CGFloat red = 0;
  CGFloat green = 0;
  CGFloat blue = 0;
  CGFloat alpha = 0;
  if (![light_color getRed:&red green:&green blue:&blue alpha:&alpha] ||
      alpha < 1) {
    return UIUserInterfaceStyleUnspecified;
  }
  // `WKWebView.underPageBackgroundColor` can be wide-gamut (e.g. Display P3),
  // so `getRed:green:blue:alpha:` may return extended sRGB components outside
  // [0, 1]. `SkColor4f::toSkColor()` clamps safely to [0, 255].
  const SkColor sk_color =
      SkColor4f{static_cast<float>(red), static_cast<float>(green),
                static_cast<float>(blue), static_cast<float>(alpha)}
          .toSkColor();
  return color_utils::IsDark(sk_color) ? UIUserInterfaceStyleDark
                                       : UIUserInterfaceStyleLight;
}

}  // namespace

@implementation VerticalSidebarViewController {
  ToolbarButtonFactory* _buttonFactory;
  // Weak, so that the buttons stop acting once their owner releases them, even
  // if the sidebar is still on screen.
  __weak ToolbarButtonActions* _actions;
  LayoutGuideCenter* _layoutGuideCenter;
  ToolbarButton* _backButton;
  ToolbarButton* _forwardButton;
  ToolbarButton* _newTabButton;
  // TODO(crbug.com/585252907): Highlight it during the Guided Tour's NTP step.
  // The toolbar coordinators' `-highlightViewInStep:` highlights their own tab
  // grid button, which is hidden while the sidebar is shown.
  ToolbarTabGridBadgeButton* _tabGridButton;
  // The assistant button, once the view is loaded.
  ToolbarButton* _assistantButton;
  // The assistant button's state, received before the view is loaded too.
  BOOL _assistantButtonVisible;
  BOOL _assistantButtonEnabled;
  BOOL _assistantButtonInvoked;
  // The background color of the content under the column, used to pick a
  // readable light or dark style for the pills.
  UIColor* _contentBackgroundColor;
  // Whether the active tab is controlled by the actor.
  BOOL _actorControlled;
  // Recognizer of the taps on the disabled navigation buttons while the active
  // tab is actor-controlled.
  UIGestureRecognizer* _disabledNavigationTapRecognizer;
}

@dynamic view;

- (instancetype)initWithButtonFactory:(ToolbarButtonFactory*)buttonFactory
                              actions:(ToolbarButtonActions*)actions
                    layoutGuideCenter:(LayoutGuideCenter*)layoutGuideCenter {
  self = [super initWithNibName:nil bundle:nil];
  if (self) {
    _buttonFactory = buttonFactory;
    _actions = actions;
    _layoutGuideCenter = layoutGuideCenter;
  }
  return self;
}

#pragma mark - Properties

- (void)setActive:(BOOL)active {
  if (_active == active) {
    return;
  }
  _active = active;
  [self loadViewIfNeeded];
  [self updateLayoutGuides];
}

#pragma mark - UIViewController

- (void)loadView {
  const BOOL pageColorEnabled = IsDuoVerticalSidebarPageColorEnabled();
  // The browser content spans the column under the sidebar. With the clear
  // column, only the pills take touches so the content underneath receives the
  // rest; with the opaque bar, the column takes touches except along its outer
  // edge so edge swipes still start from the screen edge.
  VerticalSidebarView* view = [[VerticalSidebarView alloc]
      initWithFrame:CGRectZero
          touchMode:pageColorEnabled
                        ? VerticalSidebarTouchMode::kPillsOnly
                        : VerticalSidebarTouchMode::kAllButOuterEdge];
  view.accessibilityIdentifier = kVerticalSidebarIdentifier;
  self.view = view;
  if (pageColorEnabled) {
    view.backgroundColor = UIColor.clearColor;
    view.separatorHidden = YES;
    [self applyContentBackgroundColor];
  } else {
    view.backgroundColor = [UIColor colorNamed:kBackgroundColor];
    view.separatorHidden = NO;
  }

  _backButton = [_buttonFactory makeBackButton];
  [self setUpButton:_backButton ofType:ToolbarButtonTypeBack];
  _forwardButton = [_buttonFactory makeForwardButton];
  [self setUpButton:_forwardButton ofType:ToolbarButtonTypeForward];
  _newTabButton = [_buttonFactory makeNewTabButton];
  [self setUpButton:_newTabButton ofType:ToolbarButtonTypeNewTab];
  _tabGridButton = [_buttonFactory makeTabGridButton];
  _tabGridButton.tabCountFontSize = kVerticalSidebarTabCountFontSize;
  [self setUpButton:_tabGridButton ofType:ToolbarButtonTypeTabGrid];
  _assistantButton = [_buttonFactory makeAssistantButton];
  [self setUpButton:_assistantButton ofType:ToolbarButtonTypeAssistant];
  _assistantButton.enabled = _assistantButtonEnabled;
  _assistantButton.showsActiveHighlight = _assistantButtonInvoked;
  _assistantButton.accessibilityLabel = l10n_util::GetNSString(
      _assistantButtonInvoked ? IDS_IOS_APP_BAR_CLOSE_GEMINI
                              : IDS_IOS_APP_BAR_ASK_GEMINI);
  [self updateGroups];

  // As in the toolbar, taps on the navigation buttons disabled by the actor
  // tell why they're disabled.
  if (IsActorEnabled()) {
    _disabledNavigationTapRecognizer =
        [_actions disabledNavigationTapRecognizerForButtons:@[
          _backButton, _forwardButton
        ]];
    _disabledNavigationTapRecognizer.enabled = _actorControlled;
    [view addGestureRecognizer:_disabledNavigationTapRecognizer];
  }
}

#pragma mark - ToolbarButtonsConsumer

- (void)setCanGoBack:(BOOL)canGoBack {
  _backButton.enabled = canGoBack;
}

- (void)setCanGoForward:(BOOL)canGoForward {
  // The sidebar always shows its forward button, enabled or not.
  _forwardButton.enabled = canGoForward;
}

- (void)setCanReload:(BOOL)canReload {
  // The sidebar has no reload button.
}

- (void)setCanStop:(BOOL)canStop {
  // The sidebar has no stop button.
}

- (void)setShareEnabled:(BOOL)enabled {
  // The sidebar has no share button: the toolbar has it.
}

- (void)setNewTabEnabled:(BOOL)enabled {
  _newTabButton.enabled = enabled;
}

- (void)setNTPVisible:(BOOL)ntpVisible
            isLoading:(BOOL)isLoading
      loadingProgress:(double)progress {
  // The sidebar has no progress bar, and the mediator records the NTP
  // metrics.
}

- (void)setMenu:(UIMenu*)menu forButtonType:(ToolbarButtonType)buttonType {
  switch (buttonType) {
    case ToolbarButtonTypeBack:
      _backButton.menu = menu;
      return;
    case ToolbarButtonTypeForward:
      _forwardButton.menu = menu;
      return;
    case ToolbarButtonTypeTabGrid:
      NOTREACHED() << "The tab grid menu is given to ToolbarButtonActions";
    case ToolbarButtonTypeNewTab:
      _newTabButton.menu = menu;
      return;
    case ToolbarButtonTypeReload:
    case ToolbarButtonTypeStop:
    case ToolbarButtonTypeShare:
    case ToolbarButtonTypeAssistant:
    case ToolbarButtonTypeTools:
      // Not in the sidebar, or without a menu.
      return;
  }
}

- (void)updateTabCount:(NSUInteger)tabCount {
  _tabGridButton.tabCount = tabCount;
}

- (void)setInTabGroup:(BOOL)inTabGroup {
  _tabGridButton.inTabGroup = inTabGroup;
}

- (void)setAssistantButtonVisible:(BOOL)visible
                          enabled:(BOOL)enabled
                          invoked:(BOOL)invoked {
  _assistantButtonEnabled = enabled;
  _assistantButton.enabled = enabled;
  if (_assistantButtonInvoked != invoked) {
    _assistantButtonInvoked = invoked;
    _assistantButton.showsActiveHighlight = invoked;
    _assistantButton.accessibilityLabel = l10n_util::GetNSString(
        invoked ? IDS_IOS_APP_BAR_CLOSE_GEMINI : IDS_IOS_APP_BAR_ASK_GEMINI);
  }
  // The mediator sends this on every update of the active tab, while the
  // visibility rarely changes (e.g. on sign-in).
  if (_assistantButtonVisible == visible) {
    return;
  }
  _assistantButtonVisible = visible;
  if (!self.viewLoaded) {
    return;
  }
  [self updateGroups];
  [self updateLayoutGuides];
}

- (void)setActorControlled:(BOOL)actorControlled {
  _actorControlled = actorControlled;
  _disabledNavigationTapRecognizer.enabled = actorControlled;
}

#pragma mark - ContentBackgroundColorConsumer

- (void)setContentBackgroundColor:(UIColor*)color {
  CHECK(IsDuoVerticalSidebarPageColorEnabled(), base::NotFatalUntil::M165);
  if (!IsDuoVerticalSidebarPageColorEnabled()) {
    return;
  }
  if (_contentBackgroundColor == color ||
      [_contentBackgroundColor isEqual:color]) {
    return;
  }
  _contentBackgroundColor = color;
  if (self.viewLoaded) {
    [self applyContentBackgroundColor];
  }
}

#pragma mark - Private

// Sets the style of the pills and glyphs so they stay readable over the
// content showing through the clear column.
- (void)applyContentBackgroundColor {
  CHECK(IsDuoVerticalSidebarPageColorEnabled());
  self.overrideUserInterfaceStyle =
      UserInterfaceStyleForBackgroundColor(_contentBackgroundColor);
}

// Wires `button`, the sidebar's button of `type`, to the actions, and makes it
// look and show as the sidebar needs.
- (void)setUpButton:(ToolbarButton*)button ofType:(ToolbarButtonType)type {
  [_actions configureButton:button ofType:type];
  // The buttons look like the system vertical bar's, not the toolbar's.
  button.symbolColor = VerticalSidebarSymbolColor();
  button.disabledSymbolColor = VerticalSidebarDisabledSymbolColor();
  // The sidebar's interactive glass pill shows the press feedback.
  button.pressFeedbackDisabled = YES;
  // The sidebar shows every button, whatever the size class or state (e.g. a
  // disabled forward button). `kAlways` leaves `hidden` as the factory's mask
  // set it, so show the button first.
  button.hidden = NO;
  button.visibilityMask = ToolbarButtonVisibility::kAlways;
  // The pills are the buttons' background. The old design's buttons have no
  // background, but would add a shadow on a style change.
  button.shadowAndBackgroundRemoved = YES;
}

// Whether the assistant button is in the sidebar.
- (BOOL)isAssistantButtonShown {
  return _assistantButton && _assistantButtonVisible;
}

// Sets the pills, grouped like the system vertical bar: navigation on top, and
// the assistant button (only while it's visible, so that it leaves no gap) and
// the tabs at the bottom. The tools menu stays in the toolbar.
- (void)updateGroups {
  NSArray<UIView*>* tabsGroup =
      [self isAssistantButtonShown]
          ? @[ _assistantButton, _newTabButton, _tabGridButton ]
          : @[ _newTabButton, _tabGridButton ];
  [self.view setTopGroups:@[ @[ _backButton, _forwardButton ] ]
             bottomGroups:@[ tabsGroup ]];
}

// Gives the named layout guides to the shown buttons while the sidebar is
// active, or releases the ones they have otherwise.
- (void)updateLayoutGuides {
  NSDictionary<GuideName*, UIView*>* buttonsByGuide = @{
    kBackButtonGuide : _backButton,
    kForwardButtonGuide : _forwardButton,
    kTabSwitcherGuide : _tabGridButton,
    kAppBarAssistantButtonGuide : _assistantButton,
  };
  for (GuideName* guide in buttonsByGuide) {
    UIView* button = buttonsByGuide[guide];
    BOOL shown = button != _assistantButton || [self isAssistantButtonShown];
    if (self.active && shown) {
      [_layoutGuideCenter referenceView:button underName:guide];
    } else if ([_layoutGuideCenter referencedViewUnderName:guide] == button) {
      [_layoutGuideCenter referenceView:nil underName:guide];
    }
  }
}

@end

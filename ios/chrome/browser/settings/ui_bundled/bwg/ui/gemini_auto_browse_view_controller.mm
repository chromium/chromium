// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/bwg/ui/gemini_auto_browse_view_controller.h"

#import <array>
#import <string_view>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/check_op.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_settings_mutator.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/utils/gemini_settings_metrics.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/legacy_table_view_cell.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_icon_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_link_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_switch_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_text_header_footer_item.h"
#import "ios/chrome/common/string_util.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/table_view/table_view_cells_constants.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/common/ui/util/text_view_util.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "url/gurl.h"

namespace {

// Section identifiers in the Gemini Auto Browse settings table view.
enum SectionIdentifier {
  kSectionIdentifierAutoBrowse = kSectionIdentifierEnumZero,
  kSectionIdentifierWhenOn,
  kSectionIdentifierThingsToConsider,
};

// Item types in the Gemini Auto Browse settings table view.
enum ItemType {
  kItemTypeAutoBrowseSwitch = kItemTypeEnumZero,
  kItemTypeAutoBrowseFooter,
  kItemTypeWhenOnHeader,
  kItemTypeWhenOnTasks,
  kItemTypeWhenOnSteps,
  kItemTypeThingsToConsiderHeader,
  kItemTypeConsiderSharing,
  kItemTypeConsiderSafety,
};

// Table identifier.
NSString* const kGeminiAutoBrowseViewTableIdentifier =
    @"GeminiAutoBrowseViewTableIdentifier";

// Row identifiers.
NSString* const kAutoBrowseSwitchCellId = @"AutoBrowseSwitchCellId";

// Horizontal spacing between the leading icon and the link text view.
constexpr CGFloat kIconTextSpacing = 12.0;

// Declarative model for a row in an informative section.
struct InfoRowModel {
  ItemType item_type;
  int string_id;
  Symbol symbol;
  std::array<std::string_view, 2> link_urls = {};
};

// Declarative model for an informative section.
struct InfoSectionModel {
  SectionIdentifier section_id;
  ItemType header_item_type;
  int header_string_id;
  std::array<InfoRowModel, 2> rows;
};

constexpr auto kInfoSections = std::to_array<InfoSectionModel>({
    {kSectionIdentifierWhenOn,
     kItemTypeWhenOnHeader,
     IDS_IOS_GEMINI_AUTO_BROWSE_WHEN_ON_HEADER,
     {{
         {kItemTypeWhenOnTasks,
          IDS_IOS_GEMINI_AUTO_BROWSE_WHEN_ON_TASKS_DESCRIPTION,
          SymbolCursorArrowRays},
         {kItemTypeWhenOnSteps,
          IDS_IOS_GEMINI_AUTO_BROWSE_WHEN_ON_STEPS_DESCRIPTION,
          SymbolCheckmarkCircle},
     }}},
    {kSectionIdentifierThingsToConsider,
     kItemTypeThingsToConsiderHeader,
     IDS_IOS_GEMINI_AUTO_BROWSE_THINGS_TO_CONSIDER_HEADER,
     {{
         {kItemTypeConsiderSharing,
          IDS_IOS_GEMINI_AUTO_BROWSE_CONSIDER_SHARING_DESCRIPTION,
          SymbolPhoneSparkle},
         {kItemTypeConsiderSafety,
          IDS_IOS_GEMINI_AUTO_BROWSE_CONSIDER_SAFETY_DESCRIPTION,
          SymbolShield,
          {kGoogleGenerativeAIUsePolicyURL,
           kGeminiUnexpectedResultsHelpCenterURL}},
     }}},
});

}  // namespace

@class AutoBrowseIconLinkCell;

// Delegate notified when an inline link inside `AutoBrowseIconLinkCell` is
// tapped.
@protocol AutoBrowseIconLinkCellDelegate <NSObject>
- (void)autoBrowseIconLinkCell:(AutoBrowseIconLinkCell*)cell
             didRequestOpenURL:(CrURL*)URL;
@end

// Cell displaying a leading icon alongside a non-editable text view with one or
// more clickable inline links.
@interface AutoBrowseIconLinkCell : LegacyTableViewCell <UITextViewDelegate>

@property(nonatomic, readonly, strong) UIImageView* iconImageView;
@property(nonatomic, readonly, strong) UITextView* textView;
@property(nonatomic, weak) id<AutoBrowseIconLinkCellDelegate> delegate;

@end

@implementation AutoBrowseIconLinkCell

- (instancetype)initWithStyle:(UITableViewCellStyle)style
              reuseIdentifier:(NSString*)reuseIdentifier {
  self = [super initWithStyle:style reuseIdentifier:reuseIdentifier];
  if (self) {
    self.selectionStyle = UITableViewCellSelectionStyleNone;

    _iconImageView = [[UIImageView alloc] init];
    _iconImageView.translatesAutoresizingMaskIntoConstraints = NO;
    _iconImageView.contentMode = UIViewContentModeCenter;
    _iconImageView.tintColor = [UIColor colorNamed:kTextPrimaryColor];
    [_iconImageView setContentHuggingPriority:UILayoutPriorityRequired
                                      forAxis:UILayoutConstraintAxisHorizontal];
    [_iconImageView
        setContentCompressionResistancePriority:UILayoutPriorityRequired
                                        forAxis:
                                            UILayoutConstraintAxisHorizontal];

    _textView = CreateUITextViewWithTextKit1();
    _textView.scrollEnabled = NO;
    _textView.editable = NO;
    _textView.adjustsFontForContentSizeCategory = YES;
    _textView.delegate = self;
    _textView.translatesAutoresizingMaskIntoConstraints = NO;
    _textView.textContainerInset = UIEdgeInsetsZero;
    _textView.textContainer.lineFragmentPadding = 0;
    _textView.backgroundColor = UIColor.clearColor;
    _textView.linkTextAttributes =
        @{NSForegroundColorAttributeName : [UIColor colorNamed:kBlueColor]};

    [self.contentView addSubview:_iconImageView];
    [self.contentView addSubview:_textView];

    AddSquareConstraints(_iconImageView, kTableViewIconImageSize);
    AddSameCenterYConstraint(_iconImageView, self.contentView);
    [NSLayoutConstraint activateConstraints:@[
      [_iconImageView.leadingAnchor
          constraintEqualToAnchor:self.contentView.leadingAnchor
                         constant:kTableViewHorizontalSpacing],
      [_iconImageView.topAnchor
          constraintGreaterThanOrEqualToAnchor:self.contentView.topAnchor
                                      constant:kTableViewVerticalSpacing],
      [_iconImageView.bottomAnchor
          constraintLessThanOrEqualToAnchor:self.contentView.bottomAnchor
                                   constant:-kTableViewVerticalSpacing],

      [_textView.leadingAnchor
          constraintEqualToAnchor:_iconImageView.trailingAnchor
                         constant:kIconTextSpacing],
      [_textView.trailingAnchor
          constraintEqualToAnchor:self.contentView.trailingAnchor
                         constant:-kTableViewHorizontalSpacing],
      [_textView.topAnchor constraintEqualToAnchor:self.contentView.topAnchor
                                          constant:kTableViewVerticalSpacing],
      [_textView.bottomAnchor
          constraintEqualToAnchor:self.contentView.bottomAnchor
                         constant:-kTableViewVerticalSpacing],
    ]];
  }
  return self;
}

- (void)prepareForReuse {
  [super prepareForReuse];
  self.delegate = nil;
}

#pragma mark - UITextViewDelegate

- (void)textViewDidChangeSelection:(UITextView*)textView {
  // Always force the `selectedTextRange` to `nil` to prevent users from
  // selecting text. Setting the `selectable` property to `NO` disables link
  // taps, so selection is cleared here instead.
  textView.selectedTextRange = nil;
}

- (UIAction*)textView:(UITextView*)textView
    primaryActionForTextItem:(UITextItem*)textItem
               defaultAction:(UIAction*)defaultAction {
  CHECK_EQ(_textView, textView);
  NSURL* URL = textItem.link;
  if (!URL) {
    return defaultAction;
  }
  CrURL* crURL = [[CrURL alloc] initWithNSURL:URL];
  __weak __typeof(self) weakSelf = self;
  return [UIAction actionWithHandler:^(UIAction* action) {
    [weakSelf.delegate autoBrowseIconLinkCell:weakSelf didRequestOpenURL:crURL];
  }];
}

@end

// Table view item configuring an `AutoBrowseIconLinkCell` with a leading icon
// and an attributed string containing clickable links.
@interface AutoBrowseIconLinkItem : TableViewItem

@property(nonatomic, strong) UIImage* iconImage;
@property(nonatomic, copy) NSString* text;
@property(nonatomic, assign) std::vector<GURL> linkURLs;
@property(nonatomic, weak) id<AutoBrowseIconLinkCellDelegate> delegate;

@end

@implementation AutoBrowseIconLinkItem

- (instancetype)initWithType:(NSInteger)type {
  self = [super initWithType:type];
  if (self) {
    self.cellClass = [AutoBrowseIconLinkCell class];
  }
  return self;
}

- (void)configureCell:(LegacyTableViewCell*)tableCell {
  [super configureCell:tableCell];
  AutoBrowseIconLinkCell* cell =
      base::apple::ObjCCastStrict<AutoBrowseIconLinkCell>(tableCell);
  cell.iconImageView.image = self.iconImage;
  cell.delegate = self.delegate;

  NSDictionary* textAttributes = @{
    NSFontAttributeName :
        [UIFont preferredFontForTextStyle:UIFontTextStyleFootnote],
    NSForegroundColorAttributeName : [UIColor colorNamed:kTextSecondaryColor],
  };
  NSMutableArray<NSDictionary*>* linksAttributes =
      [[NSMutableArray alloc] initWithCapacity:self.linkURLs.size()];
  for (const GURL& url : self.linkURLs) {
    CrURL* crURL = [[CrURL alloc] initWithGURL:url];
    if (crURL && crURL.gurl.is_valid()) {
      [linksAttributes addObject:@{NSLinkAttributeName : crURL.nsurl}];
    } else {
      [linksAttributes addObject:@{}];
    }
  }
  cell.textView.attributedText = AttributedStringFromStringWithLinks(
      self.text, textAttributes, linksAttributes);
}

@end

@interface GeminiAutoBrowseViewController () <
    AutoBrowseIconLinkCellDelegate,
    TableViewLinkHeaderFooterItemDelegate>
@end

@implementation GeminiAutoBrowseViewController {
  // Switch item for toggling Auto Browse.
  TableViewSwitchItem* _autoBrowseSwitchItem;
  // Gemini Auto Browse preference value.
  BOOL _autoBrowseEnabled;
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.tableView.accessibilityIdentifier = kGeminiAutoBrowseViewTableIdentifier;
  self.title =
      l10n_util::GetNSString(IDS_IOS_GEMINI_SETTINGS_AUTO_BROWSE_TITLE);
  [self loadModel];
}

- (void)didMoveToParentViewController:(UIViewController*)parent {
  [super didMoveToParentViewController:parent];
  if (!parent) {
    [self.presentationDelegate geminiAutoBrowseViewControllerWasRemoved:self];
  }
}

- (void)loadModel {
  [super loadModel];
  TableViewModel* model = self.tableViewModel;

  // 1. Auto Browse Section (Toggle + Footer).
  [model addSectionWithIdentifier:kSectionIdentifierAutoBrowse];

  _autoBrowseSwitchItem =
      [[TableViewSwitchItem alloc] initWithType:kItemTypeAutoBrowseSwitch];
  _autoBrowseSwitchItem.text =
      l10n_util::GetNSString(IDS_IOS_GEMINI_SETTINGS_AUTO_BROWSE_TOGGLE_TITLE);
  _autoBrowseSwitchItem.on = _autoBrowseEnabled;
  _autoBrowseSwitchItem.accessibilityIdentifier = kAutoBrowseSwitchCellId;
  _autoBrowseSwitchItem.target = self;
  _autoBrowseSwitchItem.selector = @selector(autoBrowseSwitchToggled:);
  [model addItem:_autoBrowseSwitchItem
      toSectionWithIdentifier:kSectionIdentifierAutoBrowse];

  TableViewLinkHeaderFooterItem* autoBrowseFooterItem =
      [[TableViewLinkHeaderFooterItem alloc]
          initWithType:kItemTypeAutoBrowseFooter];
  autoBrowseFooterItem.text =
      l10n_util::GetNSString(IDS_IOS_GEMINI_SETTINGS_AUTO_BROWSE_FOOTER_TEXT);
  autoBrowseFooterItem.urls =
      @[ [[CrURL alloc] initWithGURL:GURL(kGeminiAutoBrowseHelpCenterURL)] ];
  [model setFooter:autoBrowseFooterItem
      forSectionWithIdentifier:kSectionIdentifierAutoBrowse];

  // 2. Informative Sections ("When on" and "Things to consider").
  for (const InfoSectionModel& section : kInfoSections) {
    [model addSectionWithIdentifier:section.section_id];

    TableViewTextHeaderFooterItem* header =
        [[TableViewTextHeaderFooterItem alloc]
            initWithType:section.header_item_type];
    header.text = l10n_util::GetNSString(section.header_string_id);
    [model setHeader:header forSectionWithIdentifier:section.section_id];

    for (const InfoRowModel& row : section.rows) {
      UIImage* iconImage =
          SymbolWithPointSize(row.symbol, kSettingsRootSymbolImagePointSize);
      std::vector<GURL> urls;
      for (std::string_view url : row.link_urls) {
        if (!url.empty()) {
          urls.emplace_back(url);
        }
      }
      if (urls.empty()) {
        TableViewDetailIconItem* detailItem =
            [[TableViewDetailIconItem alloc] initWithType:row.item_type];
        detailItem.text = l10n_util::GetNSString(row.string_id);
        detailItem.textNumberOfLines = 0;
        detailItem.textFont =
            [UIFont preferredFontForTextStyle:UIFontTextStyleFootnote];
        detailItem.textColor = [UIColor colorNamed:kTextSecondaryColor];
        detailItem.selectionStyle = UITableViewCellSelectionStyleNone;
        detailItem.iconImage = iconImage;
        detailItem.iconTintColor = [UIColor colorNamed:kTextPrimaryColor];
        [model addItem:detailItem toSectionWithIdentifier:section.section_id];
      } else {
        AutoBrowseIconLinkItem* linkItem =
            [[AutoBrowseIconLinkItem alloc] initWithType:row.item_type];
        linkItem.iconImage = iconImage;
        linkItem.text = l10n_util::GetNSString(row.string_id);
        linkItem.linkURLs = std::move(urls);
        linkItem.delegate = self;
        [model addItem:linkItem toSectionWithIdentifier:section.section_id];
      }
    }
  }
}

#pragma mark - GeminiAutoBrowseConsumer

- (void)setAutoBrowseEnabled:(BOOL)enabled {
  _autoBrowseEnabled = enabled;
  if ([self isViewLoaded]) {
    _autoBrowseSwitchItem.on = _autoBrowseEnabled;
    [self reconfigureCellsForItems:@[ _autoBrowseSwitchItem ]];
  }
}

#pragma mark - UITableViewDelegate

- (UIView*)tableView:(UITableView*)tableView
    viewForFooterInSection:(NSInteger)section {
  UIView* footerView = [super tableView:tableView
                 viewForFooterInSection:section];
  TableViewLinkHeaderFooterView* footer =
      base::apple::ObjCCast<TableViewLinkHeaderFooterView>(footerView);
  footer.delegate = self;
  return footerView;
}

#pragma mark - TableViewLinkHeaderFooterItemDelegate

- (void)view:(TableViewLinkHeaderFooterView*)view didTapLinkURL:(CrURL*)URL {
  RecordGeminiAutoBrowseSettingsLearnMoreTapped();
  [self.mutator openNewTabWithURL:URL.gurl];
}

#pragma mark - AutoBrowseIconLinkCellDelegate

- (void)autoBrowseIconLinkCell:(AutoBrowseIconLinkCell*)cell
             didRequestOpenURL:(CrURL*)URL {
  if (URL.gurl == GURL(kGoogleGenerativeAIUsePolicyURL)) {
    RecordGeminiAutoBrowseSettingsSafelyLinkTapped();
  } else if (URL.gurl == GURL(kGeminiUnexpectedResultsHelpCenterURL)) {
    RecordGeminiAutoBrowseSettingsUnexpectedResultsLinkTapped();
  }
  [self.mutator openNewTabWithURL:URL.gurl];
}

#pragma mark - Private

// Called from the Auto Browse switch's `UIControlEventValueChanged`. Updates
// the underlying Auto Browse pref.
- (void)autoBrowseSwitchToggled:(UISwitch*)switchView {
  RecordGeminiAutoBrowseSettingsToggled(switchView.isOn);
  [self.mutator setAutoBrowsePref:switchView.isOn];
}

#pragma mark - SettingsControllerProtocol

- (void)reportDismissalUserAction {
  RecordGeminiAutoBrowseSettingsClose();
}

- (void)reportBackUserAction {
  RecordGeminiAutoBrowseSettingsBack();
}

@end

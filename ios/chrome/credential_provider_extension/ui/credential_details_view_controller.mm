// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/credential_provider_extension/ui/credential_details_view_controller.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "base/apple/foundation_util.h"
#import "ios/chrome/common/constants.h"
#import "ios/chrome/common/credential_provider/credential.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/elements/highlight_button.h"
#import "ios/chrome/credential_provider_extension/generated_localized_strings.h"
#import "ios/chrome/credential_provider_extension/metrics_util.h"
#import "ios/chrome/credential_provider_extension/ui/feature_flags.h"
#import "ios/chrome/credential_provider_extension/ui/password_note_cell.h"
#import "ios/chrome/credential_provider_extension/ui/tooltip_view.h"
#import "ios/chrome/credential_provider_extension/ui/ui_util.h"

namespace {

NSString* const kCellIdentifier = @"cdvcCell";

NSString* const kMaskedPassword = @"••••••••";

typedef NS_ENUM(NSInteger, RowIdentifier) {
  RowIdentifierURL,
  RowIdentifierUsername,
  RowIdentifierPassword,
  RowIdentifierNote,
  NumRows,
  RowIdentifierUserDisplayName,
  RowIdentifierCreationDate,
};

}  // namespace

@interface CredentialDetailsViewController () <TooltipViewDelegate,
                                               UITableViewDataSource>

// Current credential.
@property(nonatomic, strong) id<Credential> credential;

// Current clear password or nil (while locked).
@property(nonatomic, copy) NSString* clearPassword;

@end

@implementation CredentialDetailsViewController

@synthesize delegate;

- (instancetype)initForTextToInsert:(BOOL)forTextToInsert {
  self = [super initWithStyle:UITableViewStyleInsetGrouped];
  if (self) {
    _forTextToInsert = forTextToInsert;
  }
  return self;
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  UIColor* backgroundColor =
      [UIColor colorNamed:kGroupedPrimaryBackgroundColor];
  self.view.backgroundColor = backgroundColor;
  UINavigationBarAppearance* appearance =
      [[UINavigationBarAppearance alloc] init];
  [appearance configureWithDefaultBackground];
  appearance.backgroundColor = backgroundColor;
  self.navigationItem.standardAppearance = appearance;
  self.navigationItem.scrollEdgeAppearance = appearance;
  self.navigationItem.rightBarButtonItem = self.forTextToInsert
                                               ? [self navigationCancelButton]
                                               : [self navigationEnterButton];
  self.tableView.tableFooterView = [[UIView alloc] initWithFrame:CGRectZero];

  NSNotificationCenter* defaultCenter = [NSNotificationCenter defaultCenter];
  [defaultCenter addObserver:self
                    selector:@selector(hidePassword)
                        name:UIApplicationWillResignActiveNotification
                      object:nil];
  [defaultCenter addObserver:self
                    selector:@selector(hidePassword)
                        name:NSExtensionHostWillResignActiveNotification
                      object:nil];
  [defaultCenter addObserver:self
                    selector:@selector(hidePassword)
                        name:UIApplicationDidEnterBackgroundNotification
                      object:nil];
  [defaultCenter addObserver:self
                    selector:@selector(hidePassword)
                        name:NSExtensionHostDidEnterBackgroundNotification
                      object:nil];
}

- (void)viewWillDisappear:(BOOL)animated {
  [super viewWillDisappear:animated];
  [self hidePassword];
}

#pragma mark - CredentialDetailsConsumer

- (void)presentCredential:(id<Credential>)credential {
  self.credential = credential;
  self.clearPassword = nil;
  self.title = credential.serviceName;
  [self.tableView reloadData];
}

#pragma mark - UITableViewDataSource

- (NSInteger)tableView:(UITableView*)tableView
    numberOfRowsInSection:(NSInteger)section {
  return RowIdentifier::NumRows;
}

- (UITableViewCell*)tableView:(UITableView*)tableView
        cellForRowAtIndexPath:(NSIndexPath*)indexPath {
  BOOL forTextToInsert = self.forTextToInsert;
  id<Credential> credential = self.credential;
  RowIdentifier rowIdentifier = [self rowIdentifier:indexPath.row];
  if (rowIdentifier == RowIdentifier::RowIdentifierNote) {
    PasswordNoteCell* cell =
        [tableView dequeueReusableCellWithIdentifier:PasswordNoteCell.reuseID];
    if (!cell) {
      cell = [[PasswordNoteCell alloc] initWithStyle:UITableViewCellStyleValue1
                                     reuseIdentifier:PasswordNoteCell.reuseID];
    }
    [cell configureCell];
    NSString* note = credential.note;
    UITextView* textView = cell.textView;
    textView.text = note;
    textView.editable = NO;
    // Disable text view interaction in text-to-insert mode so tapping the note
    // row triggers table view selection instead of text selection.
    textView.userInteractionEnabled = !forTextToInsert;
    if (forTextToInsert && note.length > 0) {
      cell.isAccessibilityElement = YES;
      cell.accessibilityLabel = cell.textLabel.text;
      cell.accessibilityValue = note;
      cell.accessibilityTraits |= UIAccessibilityTraitButton;
      cell.selectionStyle = UITableViewCellSelectionStyleDefault;
    } else {
      cell.isAccessibilityElement = NO;
      cell.accessibilityLabel = nil;
      cell.accessibilityValue = nil;
      cell.accessibilityTraits &= ~UIAccessibilityTraitButton;
      cell.selectionStyle = UITableViewCellSelectionStyleNone;
    }
    return cell;
  }

  UITableViewCell* cell =
      [tableView dequeueReusableCellWithIdentifier:kCellIdentifier];
  if (!cell) {
    cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleValue1
                                  reuseIdentifier:kCellIdentifier];
  }

  cell.textLabel.textColor = [UIColor colorNamed:kTextPrimaryColor];
  cell.detailTextLabel.textColor = [UIColor colorNamed:kTextSecondaryColor];

  BOOL isInsertableRow = NO;
  switch (rowIdentifier) {
    case RowIdentifier::RowIdentifierURL: {
      NSString* serviceIdentifier = credential.serviceIdentifier;
      cell.accessoryView = nil;
      cell.textLabel.text = CredentialProviderDetailsUrlString();
      cell.detailTextLabel.text = serviceIdentifier;
      isInsertableRow = serviceIdentifier.length > 0;
      break;
    }
    case RowIdentifier::RowIdentifierUsername: {
      NSString* username = credential.username;
      cell.accessoryView = nil;
      cell.textLabel.text = CredentialProviderDetailsUsernameString();
      cell.detailTextLabel.text = username;
      isInsertableRow = username.length > 0;
      break;
    }
    case RowIdentifier::RowIdentifierPassword:
      // Hide the reveal accessory in text-to-insert mode to avoid accidental
      // plaintext password insertion from mis-tapping the small icon.
      cell.accessoryView = forTextToInsert ? nil : [self passwordIconButton];
      cell.textLabel.text = CredentialProviderDetailsPasswordString();
      cell.detailTextLabel.text = [self password];
      isInsertableRow = credential.password.length > 0;
      break;
    case RowIdentifier::RowIdentifierNote:
      break;
    case RowIdentifier::RowIdentifierUserDisplayName: {
      NSString* userDisplayName = credential.userDisplayName;
      cell.accessoryView = nil;
      cell.textLabel.text = CredentialProviderDetailsUserDisplayNameString();
      cell.detailTextLabel.text = userDisplayName;
      isInsertableRow = userDisplayName.length > 0;
      break;
    }
    case RowIdentifier::RowIdentifierCreationDate:
      cell.accessoryView = nil;
      cell.textLabel.text = CredentialProviderDetailsShowCreationDateString();
      cell.detailTextLabel.text = [self creationDate];
      break;
    default:
      break;
  }

  if (!forTextToInsert || isInsertableRow) {
    cell.accessibilityTraits |= UIAccessibilityTraitButton;
    cell.selectionStyle = UITableViewCellSelectionStyleDefault;
  } else {
    cell.accessibilityTraits &= ~UIAccessibilityTraitButton;
    cell.selectionStyle = UITableViewCellSelectionStyleNone;
  }

  return cell;
}

#pragma mark - UITableViewDelegate

- (void)tableView:(UITableView*)tableView
    didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
  if (self.forTextToInsert) {
    [tableView deselectRowAtIndexPath:indexPath animated:YES];
    [self insertTextForRowIdentifier:[self rowIdentifier:indexPath.row]];
    return;
  }

  // Callout menu don't show up in the extension in iOS13, even
  // though you can find it in the View Hierarchy. Using custom one.
  UITableViewCell* cell = [tableView cellForRowAtIndexPath:indexPath];

  switch ([self rowIdentifier:indexPath.row]) {
    case RowIdentifier::RowIdentifierURL:
      [self showTooltip:CredentialProviderDetailsCopyString()
             atBottomOf:cell
                 action:@selector(copyURL)];
      break;
    case RowIdentifier::RowIdentifierUsername:
      [self showTooltip:CredentialProviderDetailsCopyString()
             atBottomOf:cell
                 action:@selector(copyUsername)];
      break;
    case RowIdentifier::RowIdentifierPassword:
      if (self.clearPassword) {
        [self showTooltip:CredentialProviderDetailsCopyString()
               atBottomOf:cell
                   action:@selector(copyPassword)];
      } else {
        [self showTooltip:CredentialProviderDetailsShowPasswordString()
               atBottomOf:cell
                   action:@selector(showPassword)];
      }
      break;
    case RowIdentifier::RowIdentifierUserDisplayName:
      [self showTooltip:CredentialProviderDetailsCopyString()
             atBottomOf:cell
                 action:@selector(copyUserDisplayName)];
      break;
    case RowIdentifier::RowIdentifierCreationDate:
      [self showTooltip:CredentialProviderDetailsCopyString()
             atBottomOf:cell
                 action:@selector(copyCreationDate)];
      break;
    default:
      break;
  }
}

#pragma mark - TooltipViewDelegate

- (void)tooltipViewWillDismiss:(TooltipView*)tooltipView {
  NSIndexPath* selectedIndexPath = self.tableView.indexPathForSelectedRow;
  [self.tableView deselectRowAtIndexPath:selectedIndexPath animated:YES];
}

#pragma mark - Private

// Returns the identifier for the provided row.
// Returns "RowIdentifier::NumRows" if the provided row is invalid.
- (RowIdentifier)rowIdentifier:(NSInteger)row {
  switch (row) {
    case 0:
      return RowIdentifier::RowIdentifierURL;
    case 1:
      return RowIdentifier::RowIdentifierUsername;
    case 2:
      return self.credential.isPasskey
                 ? RowIdentifier::RowIdentifierUserDisplayName
                 : RowIdentifier::RowIdentifierPassword;
    case 3:
      return self.credential.isPasskey
                 ? RowIdentifier::RowIdentifierCreationDate
                 : RowIdentifier::RowIdentifierNote;
    default:
      return RowIdentifier::NumRows;
  }
}

// Notifies the delegate to insert the text associated with `rowIdentifier`.
- (void)insertTextForRowIdentifier:(RowIdentifier)rowIdentifier {
  id<Credential> credential = self.credential;
  switch (rowIdentifier) {
    case RowIdentifier::RowIdentifierURL: {
      NSString* serviceIdentifier = credential.serviceIdentifier;
      if (serviceIdentifier.length > 0) {
        [self.delegate userSelectedTextToInsert:serviceIdentifier];
      }
      break;
    }
    case RowIdentifier::RowIdentifierUsername: {
      NSString* username = credential.username;
      if (username.length > 0) {
        [self.delegate userSelectedTextToInsert:username];
      }
      break;
    }
    case RowIdentifier::RowIdentifierPassword:
      if (credential.password.length > 0) {
        [self.delegate userSelectedPasswordToInsertForCredential:credential];
      }
      break;
    case RowIdentifier::RowIdentifierNote: {
      NSString* note = credential.note;
      if (note.length > 0) {
        [self.delegate userSelectedTextToInsert:note];
      }
      break;
    }
    case RowIdentifier::RowIdentifierUserDisplayName: {
      NSString* userDisplayName = credential.userDisplayName;
      if (userDisplayName.length > 0) {
        [self.delegate userSelectedTextToInsert:userDisplayName];
      }
      break;
    }
    case RowIdentifier::RowIdentifierCreationDate:
    case RowIdentifier::NumRows:
      break;
  }
}

// Copy credential URL to clipboard.
- (void)copyURL {
  UIPasteboard* generalPasteboard = [UIPasteboard generalPasteboard];
  generalPasteboard.string = self.credential.serviceIdentifier;
}

// Copy credential Username to clipboard.
- (void)copyUsername {
  UIPasteboard* generalPasteboard = [UIPasteboard generalPasteboard];
  generalPasteboard.string = self.credential.username;
}

// Copy credential User Display Name to clipboard.
- (void)copyUserDisplayName {
  UIPasteboard* generalPasteboard = [UIPasteboard generalPasteboard];
  generalPasteboard.string = self.credential.userDisplayName;
}

// Copy creation date to clipboard.
- (void)copyCreationDate {
  UIPasteboard* generalPasteboard = [UIPasteboard generalPasteboard];
  generalPasteboard.string = [self creationDate];
}

// Copy password to clipboard.
- (void)copyPassword {
  NSDictionary* item = @{UTTypePlainText.identifier : self.clearPassword};
  NSDate* expirationDate =
      [NSDate dateWithTimeIntervalSinceNow:kSecurePasteboardExpiration];
  NSDictionary* options = @{
    UIPasteboardOptionExpirationDate : expirationDate,
    UIPasteboardOptionLocalOnly : @YES,
  };
  [[UIPasteboard generalPasteboard] setItems:@[ item ] options:options];
}

// Initiate process to show password unobfuscated.
- (void)showPassword {
  [self passwordIconButtonTapped:nil event:nil];
}

// Alert the delegate that the user wants to enter this password.
- (void)enterPassword {
  [self.delegate userSelectedCredential:self.credential];
}

// Alerts the delegate that the user cancelled the request.
- (void)cancelRequest:(id)sender {
  [self.delegate navigationCancelButtonWasPressed:sender];
}

// Creates a cancel button for the navigation item.
- (UIBarButtonItem*)navigationCancelButton {
  UIBarButtonItem* cancelButton = [[UIBarButtonItem alloc]
      initWithBarButtonSystemItem:UIBarButtonSystemItemCancel
                           target:self
                           action:@selector(cancelRequest:)];
  cancelButton.tintColor = [UIColor colorNamed:kBlueColor];
  return cancelButton;
}

// Creates an enter button for the navigation item
- (UIBarButtonItem*)navigationEnterButton {
  NSString* title = CredentialProviderUseString();
  UIBarButtonItem* enterButton =
      [[UIBarButtonItem alloc] initWithTitle:title
                                       style:UIBarButtonItemStyleDone
                                      target:self
                                      action:@selector(enterPassword)];
  enterButton.tintColor = [UIColor colorNamed:kBlueColor];
  return enterButton;
}

// Returns the string to display as passkey creation date.
- (NSString*)creationDate {
  NSString* formattedDate =
      [self formattedDateForPasskeyCreationDate:self.credential.creationDate];
  NSString* baseLocalizedString = CredentialProviderDetailsCreationDateString();

  return
      [baseLocalizedString stringByReplacingOccurrencesOfString:@"$1"
                                                     withString:formattedDate];
}

// Formats and returns the passkey creation date to be displayed in the UI.
- (NSString*)formattedDateForPasskeyCreationDate:(NSDate*)creationDate {
  return [NSDateFormatter localizedStringFromDate:creationDate
                                        dateStyle:NSDateFormatterMediumStyle
                                        timeStyle:NSDateFormatterNoStyle];
}

// Returns the string to display as password.
- (NSString*)password {
  return self.clearPassword ? self.clearPassword : kMaskedPassword;
}

// Creates a button to be displayed as accessory of the password row item.
- (UIView*)passwordIconButton {
  UIImage* image = GetPasswordVisibilityIcon(self.clearPassword);

  HighlightButton* button = [HighlightButton buttonWithType:UIButtonTypeCustom];
  button.frame = CGRectMake(0.0, 0.0, image.size.width, image.size.height);
  [button setBackgroundImage:image forState:UIControlStateNormal];
  [button setTintColor:[UIColor colorNamed:kBlueColor]];
  [button addTarget:self
                action:@selector(passwordIconButtonTapped:event:)
      forControlEvents:UIControlEventTouchUpInside];

  button.pointerInteractionEnabled = YES;
  button.pointerStyleProvider = ^UIPointerStyle*(
      UIButton* theButton, __unused UIPointerEffect* proposedEffect,
      __unused UIPointerShape* proposedShape) {
    UITargetedPreview* preview =
        [[UITargetedPreview alloc] initWithView:theButton];
    UIPointerHighlightEffect* effect =
        [UIPointerHighlightEffect effectWithPreview:preview];
    UIPointerShape* shape =
        [UIPointerShape shapeWithRoundedRect:theButton.frame
                                cornerRadius:theButton.frame.size.width / 2];
    return [UIPointerStyle styleWithEffect:effect shape:shape];
  };

  return button;
}

// Called when show/hide password icon is tapped.
- (void)passwordIconButtonTapped:(id)sender event:(id)event {
  // Only password reveal / hide is an accessory, so no need to check
  // indexPath.
  if (self.clearPassword) {
    self.clearPassword = nil;
    [self updatePasswordRow];
    return;
  }
  id<Credential> credential = self.credential;
  if (!credential.password.length) {
    return;
  }
  __weak __typeof__(self) weakSelf = self;
  [self.delegate unlockPasswordForCredential:credential
                           completionHandler:^(NSString* password) {
                             [weakSelf handleUnlockedPassword:password
                                                forCredential:credential];
                           }];
}

// Reveals `password` if this controller is still visible for `credential`.
- (void)handleUnlockedPassword:(NSString*)password
                 forCredential:(id<Credential>)credential {
  if (self.credential != credential || !self.view.window) {
    return;
  }
  self.clearPassword = password;
  [self updatePasswordRow];
}

// Hides the password and toggles the "Show/Hide" button.
- (void)hidePassword {
  if (!self.clearPassword) {
    return;
  }
  self.clearPassword = nil;
  [self updatePasswordRow];
}

// Updates the password row.
- (void)updatePasswordRow {
  NSIndexPath* indexPath =
      [NSIndexPath indexPathForRow:RowIdentifier::RowIdentifierPassword
                         inSection:0];
  [self.tableView reloadRowsAtIndexPaths:@[ indexPath ]
                        withRowAnimation:UITableViewRowAnimationAutomatic];
}

- (void)showTooltip:(NSString*)message
         atBottomOf:(UITableViewCell*)cell
             action:(SEL)action {
  TooltipView* tooltip = [[TooltipView alloc] initWithKeyWindow:self.view
                                                         target:self
                                                         action:action];
  tooltip.delegate = self;
  [tooltip showMessage:message atBottomOf:cell];
  UIAccessibilityPostNotification(UIAccessibilityScreenChangedNotification,
                                  tooltip);
}

@end

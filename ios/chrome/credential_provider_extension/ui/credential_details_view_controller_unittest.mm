// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/credential_provider_extension/ui/credential_details_view_controller.h"

#import "base/apple/foundation_util.h"
#import "ios/chrome/common/credential_provider/archivable_credential.h"
#import "ios/chrome/common/credential_provider/archivable_credential_test_util.h"
#import "ios/chrome/credential_provider_extension/generated_localized_strings.h"
#import "ios/chrome/credential_provider_extension/ui/credential_details_consumer.h"
#import "ios/chrome/credential_provider_extension/ui/credential_details_view_controller+Testing.h"
#import "ios/chrome/credential_provider_extension/ui/password_note_cell.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

// Fake delegate recording `CredentialDetailsConsumerDelegate` callbacks.
@interface FakeCredentialDetailsConsumerDelegate
    : NSObject <CredentialDetailsConsumerDelegate>

@property(nonatomic, assign) BOOL cancelPressed;
@property(nonatomic, copy) NSString* selectedText;
@property(nonatomic, strong) id<Credential> selectedPasswordCredential;

@end

@implementation FakeCredentialDetailsConsumerDelegate

#pragma mark - CredentialDetailsConsumerDelegate

- (void)navigationCancelButtonWasPressed:(UIButton*)button {
  self.cancelPressed = YES;
}

- (void)userSelectedCredential:(id<Credential>)credential {
  // No-op.
}

- (void)unlockPasswordForCredential:(id<Credential>)credential
                  completionHandler:(void (^)(NSString*))completionHandler {
  completionHandler(credential.password);
}

- (void)userSelectedTextToInsert:(NSString*)text {
  self.selectedText = text;
}

- (void)userSelectedPasswordToInsertForCredential:(id<Credential>)credential {
  self.selectedPasswordCredential = credential;
}

@end

namespace {

// Checks that de text and detail text of the given `cell` are as expected.
void CheckCell(UITableViewCell* cell,
               NSString* expected_text,
               NSString* expected_detail_text) {
  EXPECT_NSEQ(cell.textLabel.text, expected_text);
  EXPECT_NSEQ(cell.detailTextLabel.text, expected_detail_text);
}

// Returns a formatted representation of a timestamp.
NSString* FormatTimestamp(int64_t timestamp) {
  return [NSDateFormatter
      localizedStringFromDate:[NSDate dateWithTimeIntervalSince1970:timestamp]
                    dateStyle:NSDateFormatterMediumStyle
                    timeStyle:NSDateFormatterNoStyle];
}

}  // namespace

class CredentialDetailsViewControllerTest : public PlatformTest {
 public:
  void SetUp() override {}

  // Sets `controller_` if needed and returns it.
  CredentialDetailsViewController* controller() {
    if (controller_) {
      return controller_;
    }

    return CreateControllerForTextToInsert(NO);
  }

  // Creates `controller_` configured for text-to-insert mode when
  // `for_text_to_insert` is `YES`.
  CredentialDetailsViewController* CreateControllerForTextToInsert(
      BOOL for_text_to_insert) {
    controller_ = [[CredentialDetailsViewController alloc]
        initForTextToInsert:for_text_to_insert];
    return controller_;
  }

  // Returns the table view cell found at the given `section` and `row`.
  UITableViewCell* GetTableViewCell(int section, int row) {
    NSIndexPath* index_path = [NSIndexPath indexPathForRow:row
                                                 inSection:section];
    UITableViewCell* cell =
        [controller().tableView.dataSource tableView:controller().tableView
                               cellForRowAtIndexPath:index_path];
    return cell;
  }

 private:
  CredentialDetailsViewController* controller_;
};

// Tests that a passkey is displayed properly.
TEST_F(CredentialDetailsViewControllerTest, TestPasskeyPresentation) {
  id<Credential> credential = TestPasskeyCredential();
  [controller() presentCredential:credential];

  // Check that the table view has the expected number of sections and rows.
  UITableView* table_view = controller().tableView;
  EXPECT_EQ([table_view numberOfSections], 1);
  EXPECT_EQ([table_view numberOfRowsInSection:0], 4);

  // Check that the content of every table view cell is as expected.
  CheckCell(GetTableViewCell(0, 0), CredentialProviderDetailsUrlString(),
            credential.serviceIdentifier);
  CheckCell(GetTableViewCell(0, 1), CredentialProviderDetailsUsernameString(),
            credential.username);
  CheckCell(GetTableViewCell(0, 2),
            CredentialProviderDetailsUserDisplayNameString(),
            credential.userDisplayName);

  CheckCell(
      GetTableViewCell(0, 3), CredentialProviderDetailsShowCreationDateString(),
      [CredentialProviderDetailsCreationDateString()
          stringByReplacingOccurrencesOfString:@"$1"
                                    withString:FormatTimestamp(
                                                   kDefaultLastUsedTime)]);
}

// Tests that converting the passkey creation time to a formatted date gives the
// expected result.
TEST_F(CredentialDetailsViewControllerTest,
       TestFormattedDateForPasskeyCreationTime) {
  id<Credential> credential = TestPasskeyCredential();
  EXPECT_NSEQ([controller()
                  formattedDateForPasskeyCreationDate:credential.creationDate],
              FormatTimestamp(kDefaultLastUsedTime));
}

// Tests that selecting URL, username, password, and note rows in
// `forTextToInsert` mode invokes the appropriate text-to-insert delegate
// methods, disables note text view interaction, and replaces the right bar
// button with Cancel.
TEST_F(CredentialDetailsViewControllerTest, TextToInsertModeSelectsFields) {
  FakeCredentialDetailsConsumerDelegate* delegate =
      [[FakeCredentialDetailsConsumerDelegate alloc] init];
  CreateControllerForTextToInsert(YES);
  controller().delegate = delegate;
  [controller() loadViewIfNeeded];

  ArchivableCredential* credential =
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:nil
                                           password:@"s3cr3t!"
                                               rank:1
                                   recordIdentifier:@"record-1"
                                  serviceIdentifier:@"https://example.com/"
                                        serviceName:@"example.com"
                           registryControlledDomain:@"example.com"
                                           username:@"alice"
                                               note:@"security answer"
                                       lastUsedTime:0];
  [controller() presentCredential:credential];

  // Right bar button should be Cancel (not "Use").
  UIBarButtonItem* right_button =
      controller().navigationItem.rightBarButtonItem;
  ASSERT_TRUE(right_button);
  EXPECT_NSNE(right_button.title, CredentialProviderUseString());
  EXPECT_TRUE([[UIApplication sharedApplication] sendAction:right_button.action
                                                         to:right_button.target
                                                       from:right_button
                                                   forEvent:nil]);
  EXPECT_TRUE(delegate.cancelPressed);

  // Password row should not display the reveal accessory in text-to-insert
  // mode.
  UITableViewCell* password_cell = GetTableViewCell(0, 2);
  EXPECT_EQ(password_cell.accessoryView, nil);

  // Note cell should disable text view interaction and expose button
  // accessibility so tapping or VoiceOver activation selects the row.
  PasswordNoteCell* note_cell =
      base::apple::ObjCCast<PasswordNoteCell>(GetTableViewCell(0, 3));
  ASSERT_TRUE(note_cell);
  EXPECT_FALSE(note_cell.textView.userInteractionEnabled);
  EXPECT_TRUE(note_cell.isAccessibilityElement);
  EXPECT_NSEQ(note_cell.accessibilityLabel, CredentialProviderNoteString());
  EXPECT_NSEQ(note_cell.accessibilityValue, @"security answer");
  EXPECT_TRUE((note_cell.accessibilityTraits & UIAccessibilityTraitButton) !=
              0u);

  // Tap URL row.
  [controller() tableView:controller().tableView
      didSelectRowAtIndexPath:[NSIndexPath indexPathForRow:0 inSection:0]];
  EXPECT_NSEQ(delegate.selectedText, @"https://example.com/");

  // Tap username row.
  [controller() tableView:controller().tableView
      didSelectRowAtIndexPath:[NSIndexPath indexPathForRow:1 inSection:0]];
  EXPECT_NSEQ(delegate.selectedText, @"alice");

  // Tap password row.
  [controller() tableView:controller().tableView
      didSelectRowAtIndexPath:[NSIndexPath indexPathForRow:2 inSection:0]];
  EXPECT_EQ(delegate.selectedPasswordCredential, credential);

  // Tap note row.
  [controller() tableView:controller().tableView
      didSelectRowAtIndexPath:[NSIndexPath indexPathForRow:3 inSection:0]];
  EXPECT_NSEQ(delegate.selectedText, @"security answer");
}

// Tests that tapping empty username, password, or note rows in
// `forTextToInsert` mode does not emit empty text or trigger password
// reauthentication, and strips button accessibility traits.
TEST_F(CredentialDetailsViewControllerTest,
       TextToInsertModeIgnoresEmptyFields) {
  FakeCredentialDetailsConsumerDelegate* delegate =
      [[FakeCredentialDetailsConsumerDelegate alloc] init];
  CreateControllerForTextToInsert(YES);
  controller().delegate = delegate;
  [controller() loadViewIfNeeded];

  ArchivableCredential* credential =
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:nil
                                           password:@""
                                               rank:1
                                   recordIdentifier:@"record-2"
                                  serviceIdentifier:@"https://example.com/"
                                        serviceName:@"example.com"
                           registryControlledDomain:@"example.com"
                                           username:@""
                                               note:@""
                                       lastUsedTime:0];
  [controller() presentCredential:credential];

  UITableViewCell* username_cell = GetTableViewCell(0, 1);
  EXPECT_EQ(username_cell.accessibilityTraits & UIAccessibilityTraitButton, 0u);
  UITableViewCell* password_cell = GetTableViewCell(0, 2);
  EXPECT_EQ(password_cell.accessibilityTraits & UIAccessibilityTraitButton, 0u);
  PasswordNoteCell* note_cell =
      base::apple::ObjCCast<PasswordNoteCell>(GetTableViewCell(0, 3));
  ASSERT_TRUE(note_cell);
  EXPECT_FALSE(note_cell.isAccessibilityElement);
  EXPECT_EQ(note_cell.accessibilityTraits & UIAccessibilityTraitButton, 0u);

  [controller() tableView:controller().tableView
      didSelectRowAtIndexPath:[NSIndexPath indexPathForRow:1 inSection:0]];
  EXPECT_NSEQ(delegate.selectedText, nil);

  [controller() tableView:controller().tableView
      didSelectRowAtIndexPath:[NSIndexPath indexPathForRow:2 inSection:0]];
  EXPECT_EQ(delegate.selectedPasswordCredential, nil);

  [controller() tableView:controller().tableView
      didSelectRowAtIndexPath:[NSIndexPath indexPathForRow:3 inSection:0]];
  EXPECT_NSEQ(delegate.selectedText, nil);
}

// Tests that normal mode (`forTextToInsert == NO`) keeps the "Use" right bar
// button and an interactive note text view.
TEST_F(CredentialDetailsViewControllerTest,
       NormalModeKeepsUseButtonAndInteractiveNoteCell) {
  FakeCredentialDetailsConsumerDelegate* delegate =
      [[FakeCredentialDetailsConsumerDelegate alloc] init];
  controller().delegate = delegate;
  [controller() loadViewIfNeeded];

  ArchivableCredential* credential =
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:nil
                                           password:@"s3cr3t!"
                                               rank:1
                                   recordIdentifier:@"record-3"
                                  serviceIdentifier:@"https://example.com/"
                                        serviceName:@"example.com"
                           registryControlledDomain:@"example.com"
                                           username:@"alice"
                                               note:@"security answer"
                                       lastUsedTime:0];
  [controller() presentCredential:credential];

  EXPECT_NSEQ(controller().navigationItem.rightBarButtonItem.title,
              CredentialProviderUseString());
  UITableViewCell* password_cell = GetTableViewCell(0, 2);
  EXPECT_NE(password_cell.accessoryView, nil);
  PasswordNoteCell* note_cell =
      base::apple::ObjCCast<PasswordNoteCell>(GetTableViewCell(0, 3));
  ASSERT_TRUE(note_cell);
  EXPECT_TRUE(note_cell.textView.userInteractionEnabled);
  EXPECT_FALSE(note_cell.isAccessibilityElement);
  EXPECT_EQ(note_cell.accessibilityTraits & UIAccessibilityTraitButton, 0u);
}

// Tests that a revealed password is re-masked when the extension host resigns
// active state so cleartext is not captured in system snapshots.
TEST_F(CredentialDetailsViewControllerTest,
       RevealedPasswordHidesOnExtensionWillResignActive) {
  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 500, 500)];
  window.rootViewController = controller();
  [window makeKeyAndVisible];

  FakeCredentialDetailsConsumerDelegate* delegate =
      [[FakeCredentialDetailsConsumerDelegate alloc] init];
  controller().delegate = delegate;
  [controller() loadViewIfNeeded];

  ArchivableCredential* credential =
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:nil
                                           password:@"s3cr3t!"
                                               rank:1
                                   recordIdentifier:@"record-4"
                                  serviceIdentifier:@"https://example.com/"
                                        serviceName:@"example.com"
                           registryControlledDomain:@"example.com"
                                           username:@"alice"
                                               note:nil
                                       lastUsedTime:0];
  [controller() presentCredential:credential];

  UITableViewCell* password_cell = GetTableViewCell(0, 2);
  UIButton* reveal_button =
      base::apple::ObjCCast<UIButton>(password_cell.accessoryView);
  ASSERT_TRUE(reveal_button);
  [reveal_button sendActionsForControlEvents:UIControlEventTouchUpInside];
  EXPECT_NSEQ(GetTableViewCell(0, 2).detailTextLabel.text, @"s3cr3t!");

  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSExtensionHostWillResignActiveNotification
                    object:nil];
  EXPECT_NSEQ(GetTableViewCell(0, 2).detailTextLabel.text, @"••••••••");

  window.rootViewController = nil;
  window.hidden = YES;
}

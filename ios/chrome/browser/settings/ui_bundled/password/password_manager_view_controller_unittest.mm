// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/password/password_manager_view_controller.h"

#import <UIKit/UIKit.h>

#import <array>
#import <initializer_list>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/functional/function_ref.h"
#import "base/ios/ios_util.h"
#import "base/location.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/bind.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "components/affiliations/core/browser/affiliation_utils.h"
#import "components/affiliations/core/browser/fake_affiliation_service.h"
#import "components/application_locale_storage/application_locale_storage.h"
#import "components/google/core/common/google_util.h"
#import "components/keyed_service/core/service_access_type.h"
#import "components/password_manager/core/browser/leak_detection/mock_bulk_leak_check_service.h"
#import "components/password_manager/core/browser/password_form.h"
#import "components/password_manager/core/browser/password_manager_constants.h"
#import "components/password_manager/core/browser/password_manager_test_utils.h"
#import "components/password_manager/core/browser/password_store/password_form_converters.h"
#import "components/password_manager/core/browser/password_store/stored_credential.h"
#import "components/password_manager/core/browser/password_store/test_password_store.h"
#import "components/password_manager/core/browser/ui/affiliated_group.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/password_manager/core/browser/ui/saved_passwords_presenter.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/affiliations/model/ios_chrome_affiliation_service_factory.h"
#import "ios/chrome/browser/favicon/model/favicon_loader.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_bulk_leak_check_service_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_password_check_manager.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_password_check_manager_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/password_check_observer_bridge.h"
#import "ios/chrome/browser/settings/password/public/password_manager_ui_features.h"
#import "ios/chrome/browser/settings/password/public/passwords_table_view_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/cells/inline_promo_cell.h"
#import "ios/chrome/browser/settings/ui_bundled/cells/inline_promo_item.h"
#import "ios/chrome/browser/settings/ui_bundled/cells/settings_check_item.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_manager_view_controller+Testing.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_manager_view_controller_items.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_manager_view_controller_presentation_delegate.h"
#import "ios/chrome/browser/settings/ui_bundled/password/passwords_consumer.h"
#import "ios/chrome/browser/settings/ui_bundled/password/passwords_mediator.h"
#import "ios/chrome/browser/settings/ui_bundled/password/passwords_settings_commands.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_navigation_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_root_table_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_root_table_view_controller.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/ui/image/image_names.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_text_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_text_item.h"
#import "ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller_test.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_model.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller_constants.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/table_view/table_view_cells_constants.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "url/gurl.h"

namespace {

using ::password_manager::InsecureType;
using ::password_manager::MockBulkLeakCheckService;
using ::password_manager::PasswordForm;
using ::password_manager::TestPasswordStore;

// Invokes `button`'s target-action through `UIApplication`.
bool SendBarButtonAction(UIBarButtonItem* button) {
  return [UIApplication.sharedApplication sendAction:button.action
                                                  to:button.target
                                                from:button
                                            forEvent:nil];
}

// Verifies the empty-state navigation bar and bottom toolbar chrome.
void ExpectEmptyStateChrome(PasswordManagerViewController* controller) {
  UINavigationItem* navigation_item = controller.navigationItem;
  EXPECT_FALSE(navigation_item.leftItemsSupplementBackButton);
  EXPECT_EQ(navigation_item.leftBarButtonItem, nil);
  EXPECT_NSEQ(navigation_item.rightBarButtonItem.accessibilityIdentifier,
              kSettingsDoneButtonId);
  NSArray<UIBarButtonItem*>* toolbar_items = controller.toolbarItems;
  ASSERT_EQ(toolbar_items.count, 3u);
  EXPECT_NSEQ(toolbar_items[0].accessibilityIdentifier,
              kSettingsToolbarSettingsButtonId);
  EXPECT_EQ(toolbar_items[1].action, nullptr);
  EXPECT_NSEQ(toolbar_items[2].accessibilityIdentifier,
              kSettingsToolbarAddButtonId);
}

// Verifies the non-empty, non-editing navigation bar and bottom toolbar chrome
// when `kIOSPasswordManagerSortAndFilter` is enabled.
void ExpectSortAndFilterChrome(PasswordManagerViewController* controller,
                               bool allows_add_password = true,
                               bool expect_sort_button = true) {
  UINavigationItem* navigation_item = controller.navigationItem;
  EXPECT_TRUE(navigation_item.leftItemsSupplementBackButton);
  UIBarButtonItem* settings_button = navigation_item.leftBarButtonItem;
  ASSERT_NE(settings_button, nil);
  EXPECT_NSEQ(settings_button.accessibilityIdentifier,
              kSettingsToolbarSettingsButtonId);
  EXPECT_NSEQ(settings_button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_PASSWORD_SETTINGS));
  EXPECT_NSEQ(settings_button.image,
              SymbolWithConfiguration(SymbolSettings, nil));
  EXPECT_NSEQ(settings_button.title, nil);
  EXPECT_NSEQ(navigation_item.rightBarButtonItem.accessibilityIdentifier,
              kSettingsDoneButtonId);
  NSArray<UIBarButtonItem*>* toolbar_items = controller.toolbarItems;
  ASSERT_EQ(toolbar_items.count, 2u + (allows_add_password ? 2u : 0u) +
                                     (expect_sort_button ? 1u : 0u));
  UIBarButtonItem* edit_button = toolbar_items[0];
  EXPECT_NSEQ(edit_button.accessibilityIdentifier,
              kSettingsToolbarEditButtonId);
  EXPECT_NSEQ(edit_button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_NAVIGATION_BAR_EDIT_BUTTON));
  EXPECT_NSEQ(edit_button.image, SymbolWithConfiguration(SymbolPencil, nil));
  EXPECT_NSEQ(edit_button.title, nil);
  EXPECT_TRUE(edit_button.enabled);
  EXPECT_EQ(toolbar_items[1].action, nullptr);
  if (allows_add_password) {
    UIBarButtonItem* add_password_button = toolbar_items[2];
    EXPECT_NSEQ(add_password_button.accessibilityIdentifier,
                kAddPasswordButtonID);
    EXPECT_NSEQ(add_password_button.title,
                l10n_util::GetNSString(IDS_IOS_ADD_PASSWORD));
    EXPECT_EQ(toolbar_items[3].action, nullptr);
  }
  if (expect_sort_button) {
    UIBarButtonItem* sort_button = toolbar_items.lastObject;
    EXPECT_NSEQ(sort_button.accessibilityIdentifier,
                kPasswordsToolbarSortButtonIdentifier);
    EXPECT_NSEQ(
        sort_button.accessibilityLabel,
        l10n_util::GetNSString(IDS_IOS_PASSWORD_MANAGER_SORT_BY_MENU_TITLE));
    EXPECT_NSEQ(sort_button.image, SymbolWithConfiguration(SymbolSort, nil));
    EXPECT_EQ(sort_button.preferredMenuElementOrder,
              UIContextMenuConfigurationElementOrderFixed);
  }
}

// Creates an `AffiliatedGroup` with one credential for `domain`.
password_manager::AffiliatedGroup CreateAffiliatedGroupForDomain(
    std::string_view domain) {
  const std::string origin = "https://" + std::string(domain) + "/";
  PasswordForm form;
  form.url = GURL(origin);
  form.signon_realm = origin;
  form.username_value = u"test@egmail.com";
  form.in_store = PasswordForm::Store::kProfileStore;
  return password_manager::AffiliatedGroup(
      {password_manager::CredentialUIEntry(form)},
      affiliations::FacetBrandingInfo{.name = std::string(domain)});
}

// Verifies `SectionIdentifierSavedPasswords` rows match `expected_titles`.
void ExpectSavedPasswordTitles(
    PasswordManagerViewController* controller,
    std::initializer_list<NSString*> expected_titles) {
  TableViewModel* model = controller.tableViewModel;
  ASSERT_TRUE(
      [model hasSectionForSectionIdentifier:SectionIdentifierSavedPasswords]);
  NSArray<TableViewItem*>* items =
      [model itemsInSectionWithIdentifier:SectionIdentifierSavedPasswords];
  ASSERT_EQ(items.count, expected_titles.size());
  NSUInteger index = 0u;
  for (NSString* title : expected_titles) {
    auto* item = base::apple::ObjCCastStrict<AffiliatedGroupTableViewItem>(
        items[index++]);
    EXPECT_NSEQ(item.title, title);
  }
}

// Verifies `sort_button.menu` lists the expected sort options with only
// `selected_title_id` checked.
void ExpectSelectedSortMenuAction(UIBarButtonItem* sort_button,
                                  int selected_title_id) {
  constexpr auto kExpectedTitleIds = std::to_array<int>({
      IDS_IOS_PASSWORD_MANAGER_SORT_BY_NAME_ASCENDING,
      IDS_IOS_PASSWORD_MANAGER_SORT_BY_NAME_DESCENDING,
  });
  UIMenu* sort_menu = sort_button.menu;
  ASSERT_NE(sort_menu, nil);
  EXPECT_NSEQ(
      sort_menu.title,
      l10n_util::GetNSString(IDS_IOS_PASSWORD_MANAGER_SORT_BY_MENU_TITLE));
  EXPECT_EQ(sort_menu.options, UIMenuOptionsSingleSelection);
  NSArray<UIMenuElement*>* children = sort_menu.children;
  ASSERT_EQ(children.count, kExpectedTitleIds.size());
  NSUInteger index = 0u;
  int selected_count = 0;
  for (int title_id : kExpectedTitleIds) {
    auto* action = base::apple::ObjCCastStrict<UIAction>(children[index++]);
    EXPECT_NSEQ(action.title, l10n_util::GetNSString(title_id));
    const bool is_selected = (title_id == selected_title_id);
    EXPECT_EQ(action.state,
              is_selected ? UIMenuElementStateOn : UIMenuElementStateOff);
    selected_count += is_selected ? 1 : 0;
  }
  EXPECT_EQ(selected_count, 1);
}

// Use this test suite for tests that verify behaviors of
// PasswordManagerViewController before loading the passwords for the first time
// has finished. All other tests should go in PasswordManagerViewControllerTest.
class PasswordManagerViewControllerTest
    : public LegacyChromeTableViewControllerTest {
 protected:
  PasswordManagerViewControllerTest() = default;
  explicit PasswordManagerViewControllerTest(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : scoped_feature_list_(enabled_features, disabled_features) {}

  void SetUp() override {
    LegacyChromeTableViewControllerTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IOSChromeProfilePasswordStoreFactory::GetInstance(),
        base::BindOnce(
            &password_manager::BuildPasswordStore<TestPasswordStore>));
    builder.AddTestingFactory(
        IOSChromeBulkLeakCheckServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<MockBulkLeakCheckService>));
    builder.AddTestingFactory(
        IOSChromeAffiliationServiceFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<affiliations::FakeAffiliationService>));
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));

    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    CreateController();

    ProfileIOS* profile = browser_->GetProfile();
    mediator_ = [[PasswordsMediator alloc]
        initWithPasswordCheckManager:IOSChromePasswordCheckManagerFactory::
                                         GetForProfile(profile)
                       faviconLoader:IOSChromeFaviconLoaderFactory::
                                         GetForProfile(profile)
                         syncService:SyncServiceFactory::GetForProfile(profile)
                         prefService:profile->GetPrefs()
                   applicationLocale:GetApplicationContext()
                                         ->GetApplicationLocaleStorage()
                                         ->GetTag()
                                         .tag_string()];

    // Inject some fake passwords to pass the loading state.
    PasswordManagerViewController* passwords_controller =
        GetPasswordManagerViewController();
    passwords_controller.delegate = mediator_;
    mediator_.consumer = passwords_controller;

    passwords_settings_commands_strict_mock_ =
        OCMStrictProtocolMock(@protocol(PasswordsSettingsCommands));
    passwords_controller.handler = passwords_settings_commands_strict_mock_;

    password_manager_view_controller_presentation_delegate_mock_ =
        OCMStrictProtocolMock(
            @protocol(PasswordManagerViewControllerPresentationDelegate));
    passwords_controller.presentationDelegate =
        password_manager_view_controller_presentation_delegate_mock_;
    OCMStub([password_manager_view_controller_presentation_delegate_mock_
        showLevelUpWalkthroughIPH]);

    // Show the Password Manager widget promo.
    passwords_controller.shouldShowPasswordManagerWidgetPromo = YES;

    WaitForPasswordsLoadingCompletion();
  }

  void TearDown() override {
    DismissPresentedViewControllerIfNeeded();
    [mediator_ disconnect];
    LegacyChromeTableViewControllerTest::TearDown();
  }

  // Presents `navigation_controller` from `scoped_window_`'s root view
  // controller and waits for the presentation to complete.
  void PresentNavigationController(
      UINavigationController* navigation_controller) {
    root_view_controller_ = scoped_window_.Get().rootViewController;
    __block bool presentation_finished = false;
    [root_view_controller_ presentViewController:navigation_controller
                                        animated:NO
                                      completion:^{
                                        presentation_finished = true;
                                      }];
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^bool {
          return presentation_finished;
        }));
  }

  // Dismisses any view controller currently presented on
  // `root_view_controller_` and waits for dismissal to complete.
  void DismissPresentedViewControllerIfNeeded() {
    if (!root_view_controller_.presentedViewController) {
      return;
    }
    __block bool dismissal_finished = false;
    [root_view_controller_ dismissViewControllerAnimated:NO
                                              completion:^{
                                                dismissal_finished = true;
                                              }];
    EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^bool {
          return dismissal_finished;
        }));
  }

  // Adds a saved credential, presents the controller in active search, runs
  // `remove_credential`, and verifies empty-state search teardown and chrome.
  void VerifyEmptySearchTeardown(
      base::FunctionRef<void(UISearchController*)> remove_credential) {
    AddSavedForm1();
    PasswordManagerViewController* passwords_controller =
        GetPasswordManagerViewController();
    UINavigationController* navigation_controller =
        [[UINavigationController alloc]
            initWithRootViewController:passwords_controller];
    ASSERT_NO_FATAL_FAILURE(PresentNavigationController(navigation_controller));
    UINavigationItem* navigation_item = passwords_controller.navigationItem;
    ASSERT_NO_FATAL_FAILURE(ActivateSearchController());
    UISearchController* search_controller = navigation_item.searchController;

    remove_credential(search_controller);
    ASSERT_FALSE(HasFatalFailure());

    UITableView* table_view = passwords_controller.tableView;
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
        ^bool {
          return navigation_item.searchController == nil &&
                 !search_controller.beingDismissed && table_view.scrollEnabled;
        }));
    EXPECT_FALSE(table_view.editing);
    EXPECT_FALSE(search_controller.active);
    EXPECT_EQ(passwords_controller.presentedViewController, nil);
    EXPECT_FALSE(table_view.accessibilityElementsHidden);
    TableViewModel* table_view_model = passwords_controller.tableViewModel;
    EXPECT_FALSE([table_view_model
        hasSectionForSectionIdentifier:SectionIdentifierSavedPasswords]);
    EXPECT_TRUE(GetAllLoginsSync(&GetTestStore()).empty());
    EXPECT_FALSE([table_view_model
        hasSectionForSectionIdentifier:SectionIdentifierPasswordCheck]);
    EXPECT_EQ(root_view_controller_.presentedViewController,
              navigation_controller);
    EXPECT_FALSE(navigation_controller.beingDismissed);
    ASSERT_NO_FATAL_FAILURE(ExpectEmptyStateChrome(passwords_controller));
  }

  // Activates `GetPasswordManagerViewController()`'s `UISearchController` and
  // waits until UIKit finishes presenting it and
  // `-willPresentSearchController:` removes `SectionIdentifierPasswordCheck`.
  void ActivateSearchController() {
    PasswordManagerViewController* passwords_controller =
        GetPasswordManagerViewController();
    UISearchController* search_controller =
        passwords_controller.navigationItem.searchController;
    ASSERT_NE(search_controller, nil);
    ASSERT_TRUE([passwords_controller.tableViewModel
        hasSectionForSectionIdentifier:SectionIdentifierPasswordCheck]);
    search_controller.active = YES;
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
        ^bool {
          return search_controller.active &&
                 !search_controller.beingPresented &&
                 ![passwords_controller.tableViewModel
                     hasSectionForSectionIdentifier:
                         SectionIdentifierPasswordCheck];
        }));
  }

  // Waits until UIKit finishes dismissing `search_controller` from
  // `GetPasswordManagerViewController()`.
  void WaitForSearchControllerDismissal(UISearchController* search_controller) {
    PasswordManagerViewController* passwords_controller =
        GetPasswordManagerViewController();
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
        ^bool {
          return !search_controller.beingDismissed &&
                 passwords_controller.presentedViewController == nil;
        }));
  }

  int GetSectionIndex(PasswordSectionIdentifier section) {
    return [GetPasswordManagerViewController().tableViewModel
        sectionForSectionIdentifier:section];
  }

  TestPasswordStore& GetTestStore() {
    return *static_cast<TestPasswordStore*>(
        IOSChromeProfilePasswordStoreFactory::GetForProfile(
            browser_->GetProfile(), ServiceAccessType::EXPLICIT_ACCESS)
            .get());
  }

  MockBulkLeakCheckService& GetMockPasswordCheckService() {
    return *static_cast<MockBulkLeakCheckService*>(
        IOSChromeBulkLeakCheckServiceFactory::GetForProfile(
            browser_->GetProfile()));
  }

  LegacyChromeTableViewController* InstantiateController() override {
    return [[PasswordManagerViewController alloc]
        initWithShouldOpenInSearchMode:NO];
  }

  PasswordManagerViewController* GetPasswordManagerViewController() {
    return static_cast<PasswordManagerViewController*>(controller());
  }

  PasswordManagerViewController* CreateControllerForPasswordSearch() {
    PasswordManagerViewController* passwords_controller =
        [[PasswordManagerViewController alloc]
            initWithShouldOpenInSearchMode:YES];
    passwords_controller.delegate = mediator_;
    mediator_.consumer = passwords_controller;
    passwords_controller.handler = passwords_settings_commands_strict_mock_;
    passwords_controller.shouldShowPasswordManagerWidgetPromo = YES;

    // Wait for passwords loading completion.
    EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^bool {
          return [passwords_controller didReceivePasswords];
        }));

    return passwords_controller;
  }

  void ChangePasswordCheckState(PasswordCheckUIState state) {
    PasswordManagerViewController* passwords_controller =
        GetPasswordManagerViewController();
    NSInteger insecure_count = 0;
    for (const auto& signon_realm_forms : GetAllLoginsSync(&GetTestStore())) {
      insecure_count += std::ranges::count_if(
          signon_realm_forms.second, [](const PasswordForm& form) {
            return !form.password_issues.empty();
          });
    }

    [passwords_controller setPasswordCheckUIState:state
                           insecurePasswordsCount:insecure_count];
  }

  // Adds a credential to PasswordManagerViewController.
  void AddStoredCredential(password_manager::StoredCredential cred) {
    cred.in_store = password_manager::PasswordForm::Store::kProfileStore;
    GetTestStore().AddLogin(std::move(cred));
    RunUntilIdle();
  }

  // Creates a credential.
  password_manager::StoredCredential CreateCredential(
      std::u16string username_value) {
    password_manager::StoredCredential cred;
    cred.url = GURL("http://www.example.com/accounts/LoginAuth");
    cred.action = GURL("http://www.example.com/accounts/Login");
    cred.username_element = u"Email";
    cred.username_value = username_value;
    cred.password_element = u"Passwd";
    cred.password_value = password_manager::PasswordString(u"test");
    cred.submit_element = u"signIn";
    cred.signon_realm = "http://www.example.com/";
    cred.scheme = password_manager::PasswordForm::Scheme::kHtml;
    cred.blocked_by_user = false;
    return cred;
  }

  // Created and adds a saved password form.
  void AddSavedForm1(std::u16string username_value = u"test@egmail.com") {
    auto cred = CreateCredential(username_value);
    AddStoredCredential(std::move(cred));
  }

  // Creates and adds a saved password form.
  void AddSavedForm2() {
    password_manager::StoredCredential cred;
    cred.url = GURL("http://www.example2.com/accounts/LoginAuth");
    cred.action = GURL("http://www.example2.com/accounts/Login");
    cred.username_element = u"Email";
    cred.username_value = u"test@egmail.com";
    cred.password_element = u"Passwd";
    cred.password_value = password_manager::PasswordString(u"test");
    cred.submit_element = u"signIn";
    cred.signon_realm = "http://www.example2.com/";
    cred.scheme = password_manager::PasswordForm::Scheme::kHtml;
    cred.blocked_by_user = false;
    AddStoredCredential(std::move(cred));
  }

  // Creates and adds a saved password form for `origin`.
  void AddSavedFormWithOrigin(std::string_view origin) {
    password_manager::StoredCredential credential =
        CreateCredential(u"test@egmail.com");
    credential.url = GURL(origin);
    credential.action = GURL(origin);
    credential.signon_realm = std::string(origin);
    AddStoredCredential(std::move(credential));
  }

  // Creates and adds a blocked site form to never offer to save
  // user's password to those sites.
  void AddBlockedForm1() {
    password_manager::StoredCredential cred;
    cred.url = GURL("http://www.secret.com/login");
    cred.signon_realm = "http://www.secret.com/";
    cred.scheme = password_manager::PasswordForm::Scheme::kHtml;
    cred.blocked_by_user = true;
    AddStoredCredential(std::move(cred));
  }

  // Creates and adds another blocked site form to never offer to save
  // user's password to those sites.
  void AddBlockedForm2() {
    password_manager::StoredCredential cred;
    cred.url = GURL("http://www.secret2.com/login");
    cred.signon_realm = "http://www.secret2.com/";
    cred.scheme = password_manager::PasswordForm::Scheme::kHtml;
    cred.blocked_by_user = true;
    AddStoredCredential(std::move(cred));
  }

  // Creates and adds a saved insecure password form.
  void AddSavedInsecureForm(
      InsecureType insecure_type,
      bool is_muted = false,
      std::u16string username_value = u"test@egmail.com") {
    auto cred = CreateCredential(username_value);
    cred.password_issues = {
        {insecure_type,
         password_manager::InsecurityMetadata(
             base::Time::Now(), password_manager::IsMuted(is_muted),
             password_manager::TriggerBackendNotification(false))}};
    AddStoredCredential(std::move(cred));
  }

  // Deletes the item at (row, section) and wait util idle.
  void deleteItemAndWait(int section, int row) {
    [GetPasswordManagerViewController()
        deleteItems:@[ [NSIndexPath indexPathForRow:row inSection:section] ]];
    RunUntilIdle();
  }

  void CheckDetailItemTextWithPluralIds(int expected_text_id,
                                        int expected_detail_text_id,
                                        int count,
                                        int section,
                                        int item) {
    SettingsCheckItem* cell =
        static_cast<SettingsCheckItem*>(GetTableViewItem(section, item));
    EXPECT_NSEQ(l10n_util::GetNSString(expected_text_id), [cell text]);
    EXPECT_NSEQ(base::SysUTF16ToNSString(l10n_util::GetPluralStringFUTF16(
                    expected_detail_text_id, count)),
                [cell detailText]);
  }

  void CheckDetailItemTextWithPlaceholder(int expected_text_id,
                                          int expected_detail_text_id,
                                          std::u16string placeholder,
                                          int section,
                                          int item) {
    SettingsCheckItem* cell =
        static_cast<SettingsCheckItem*>(GetTableViewItem(section, item));
    EXPECT_NSEQ(l10n_util::GetNSString(expected_text_id), [cell text]);
    EXPECT_NSEQ(l10n_util::GetNSStringF(expected_detail_text_id, placeholder),
                [cell detailText]);
  }

  // Enables/Disables the edit mode based on `editing`.
  void SetEditing(bool editing) {
    [GetPasswordManagerViewController() setEditing:editing animated:NO];
  }

  // Blocks the test until passwords have been set for the first time and the
  // loading spinner was removed from the View Controller.
  void WaitForPasswordsLoadingCompletion() {
    EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^bool {
          return [GetPasswordManagerViewController() didReceivePasswords];
        }));
  }

  // Selects a cell in the table view.
  void SelectCell(NSInteger item, NSInteger sectionIndex) {
    PasswordManagerViewController* passwords_controller =
        GetPasswordManagerViewController();
    [passwords_controller
                      tableView:passwords_controller.tableView
        didSelectRowAtIndexPath:[NSIndexPath indexPathForItem:item
                                                    inSection:sectionIndex]];
  }

  void RunUntilIdle() { task_environment_.RunUntilIdle(); }

  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  PasswordsMediator* mediator_;
  ScopedKeyWindow scoped_window_;
  UIViewController* root_view_controller_ = nil;
  id passwords_settings_commands_strict_mock_;
  id password_manager_view_controller_presentation_delegate_mock_;
};

// Tests default case has no saved sites and no blocked sites.
TEST_F(PasswordManagerViewControllerTest, TestInitialization) {
  CheckController();
  EXPECT_EQ(0, NumberOfSections());  // Empty state.
}

// Tests adding one item in saved password section.
TEST_F(PasswordManagerViewControllerTest, AddSavedPasswords) {
  AddSavedForm1();

  EXPECT_EQ(5, NumberOfSections());
  EXPECT_EQ(1, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));
}

// Tests adding one item in blocked password section.
TEST_F(PasswordManagerViewControllerTest, AddBlockedPasswords) {
  AddBlockedForm1();

  EXPECT_EQ(5, NumberOfSections());
  EXPECT_EQ(1,
            NumberOfItemsInSection(GetSectionIndex(SectionIdentifierBlocked)));
}

// Tests adding one item in saved password section, and two items in blocked
// password section.
TEST_F(PasswordManagerViewControllerTest, AddSavedAndBlocked) {
  AddSavedForm1();
  AddBlockedForm1();
  AddBlockedForm2();

  // There should be two sections added.
  EXPECT_EQ(6, NumberOfSections());

  // There should be 1 row in saved password section.
  EXPECT_EQ(1, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));
  // There should be 2 rows in blocked password section.
  EXPECT_EQ(2,
            NumberOfItemsInSection(GetSectionIndex(SectionIdentifierBlocked)));
}

// Tests the order in which the saved passwords are displayed.
TEST_F(PasswordManagerViewControllerTest, TestSavedPasswordsOrder) {
  AddSavedForm2();

  CheckURLCellTitleAndDetailText(
      @"example2.com", @"", GetSectionIndex(SectionIdentifierSavedPasswords),
      0);

  AddSavedForm1();
  CheckURLCellTitleAndDetailText(
      @"example.com", @"", GetSectionIndex(SectionIdentifierSavedPasswords), 0);
  CheckURLCellTitleAndDetailText(
      @"example2.com", @"", GetSectionIndex(SectionIdentifierSavedPasswords),
      1);
}

// Tests the order in which the blocked passwords are displayed.
TEST_F(PasswordManagerViewControllerTest, TestBlockedPasswordsOrder) {
  AddBlockedForm2();
  CheckURLCellTitle(@"secret2.com", GetSectionIndex(SectionIdentifierBlocked),
                    /* item= */ 0);

  AddBlockedForm1();
  CheckURLCellTitle(@"secret.com", GetSectionIndex(SectionIdentifierBlocked),
                    /* item= */ 0);
  CheckURLCellTitle(@"secret2.com", GetSectionIndex(SectionIdentifierBlocked),
                    /* item= */ 1);
}

// Tests displaying passwords in the saved passwords section when there are
// duplicates in the password store.
TEST_F(PasswordManagerViewControllerTest, AddSavedDuplicates) {
  AddSavedForm1();
  AddSavedForm1();

  EXPECT_EQ(5, NumberOfSections());
  EXPECT_EQ(1, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));
}

// Tests displaying passwords in the blocked passwords section when there
// are duplicates in the password store.
TEST_F(PasswordManagerViewControllerTest, AddBlockedDuplicates) {
  AddBlockedForm1();
  AddBlockedForm1();

  EXPECT_EQ(5, NumberOfSections());
  EXPECT_EQ(1,
            NumberOfItemsInSection(GetSectionIndex(SectionIdentifierBlocked)));
}

// Tests deleting items from saved passwords (as affiliated groups) and blocked
// passwords sections.
TEST_F(PasswordManagerViewControllerTest,
       DeleteAffiliatedGroupsAndBlockedPasswords) {
  AddSavedForm1();
  AddSavedForm1(u"test2@egmail.com");
  AddSavedForm2();

  AddBlockedForm1();
  AddBlockedForm2();

  // 2 affiliated groups in the Saved Passwords section and 2 blocked passwords
  // in the Blocked section.
  EXPECT_EQ(2, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));
  EXPECT_EQ(2,
            NumberOfItemsInSection(GetSectionIndex(SectionIdentifierBlocked)));

  // Expect password delete dialog and delete first affiliated group in Saved
  // Passwords section.
  OCMExpect([passwords_settings_commands_strict_mock_
                showPasswordDeleteDialogWithOrigins:@[ @"example.com" ]
                                         completion:[OCMArg isNotNil]])
      .andDo(^(NSInvocation* invocation) {
        [GetPasswordManagerViewController() deleteItemAtIndexPathsForTesting:@[
          [NSIndexPath
              indexPathForRow:0
                    inSection:GetSectionIndex(SectionIdentifierSavedPasswords)]
        ]];
      });
  deleteItemAndWait(GetSectionIndex(SectionIdentifierSavedPasswords), 0);
  EXPECT_OCMOCK_VERIFY(passwords_settings_commands_strict_mock_);

  // Should only have 1 affiliated group left in this section.
  EXPECT_EQ(1, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));
  // Blocked section unaffected.
  EXPECT_EQ(2,
            NumberOfItemsInSection(GetSectionIndex(SectionIdentifierBlocked)));

  // Delete item in blocked passwords section.
  deleteItemAndWait(GetSectionIndex(SectionIdentifierBlocked), 0);
  EXPECT_EQ(1,
            NumberOfItemsInSection(GetSectionIndex(SectionIdentifierBlocked)));
  // Saved Passwords section unaffected.
  EXPECT_EQ(1, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));

  // There should be no password sections remaining and no search bar.
}

// Tests that the password manager is updated when passwords change while in
// search mode.
TEST_F(PasswordManagerViewControllerTest, TestChangePasswordsWhileSearching) {
  root_view_controller_ = scoped_window_.Get().rootViewController;

  PasswordManagerViewController* passwords_controller =
      GetPasswordManagerViewController();

  // Add a saved password so the empty state isn't shown.
  AddSavedForm1();

  // Present the view controller.
  __block bool presentation_finished = NO;
  UINavigationController* navigation_controller =
      [[UINavigationController alloc]
          initWithRootViewController:passwords_controller];
  [root_view_controller_ presentViewController:navigation_controller
                                      animated:NO
                                    completion:^{
                                      presentation_finished = YES;
                                    }];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return presentation_finished;
      }));

  EXPECT_EQ(5, NumberOfSections());
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierAddPasswordButton]);
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierPasswordCheck]);
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierSavedPasswords]);
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierManageAccountHeader]);

  passwords_controller.navigationItem.searchController.active = YES;

  // Add a password update.
  AddSavedForm2();

  EXPECT_EQ(1, NumberOfSections());
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierSavedPasswords]);
  EXPECT_EQ(2, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));

  passwords_controller.navigationItem.searchController.active = NO;

  // Sections are restored after search is over.
  EXPECT_EQ(5, NumberOfSections());
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierAddPasswordButton]);
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierPasswordCheck]);
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierSavedPasswords]);
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierManageAccountHeader]);

  // Dismiss the view controller and wait for the dismissal to finish.
  __block bool dismissal_finished = NO;
  [root_view_controller_ dismissViewControllerAnimated:NO
                                            completion:^{
                                              dismissal_finished = YES;
                                            }];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return dismissal_finished;
      }));
}

// Tests that dismissing the Search Controller multiple times without presenting
// it again doesn't cause a crash.
TEST_F(PasswordManagerViewControllerTest,
       TestDismissingSearchControllerMultipleTimesDoesntCrash) {
  root_view_controller_ = [[UIViewController alloc] init];
  scoped_window_.Get().rootViewController = root_view_controller_;

  PasswordManagerViewController* passwords_controller =
      GetPasswordManagerViewController();

  // Present the view controller.
  __block bool presentation_finished = NO;
  UINavigationController* navigation_controller =
      [[UINavigationController alloc]
          initWithRootViewController:passwords_controller];
  [root_view_controller_ presentViewController:navigation_controller
                                      animated:NO
                                    completion:^{
                                      presentation_finished = YES;
                                    }];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return presentation_finished;
      }));

  // Present and dismiss the search controller twice to validate that the
  // PasswordController doesn't try to update itself after the second dismissal
  // which would cause a crash.
  passwords_controller.navigationItem.searchController.active = YES;

  passwords_controller.navigationItem.searchController.active = NO;
  passwords_controller.navigationItem.searchController.active = NO;

  // Dismiss the view controller and wait for the dismissal to finish.
  __block bool dismissal_finished = NO;
  [root_view_controller_ dismissViewControllerAnimated:NO
                                            completion:^{
                                              dismissal_finished = YES;
                                            }];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return dismissal_finished;
      }));
}

// Tests that opening the PasswordManagerViewController in search mode shows the
// expected content.
TEST_F(PasswordManagerViewControllerTest, TestOpenInSearchMode) {
  root_view_controller_ = [[UIViewController alloc] init];
  scoped_window_.Get().rootViewController = root_view_controller_;

  PasswordManagerViewController* passwords_controller =
      CreateControllerForPasswordSearch();

  // Add a saved password so the empty state isn't shown.
  AddSavedForm1();

  // Present the view controller.
  __block bool presentation_finished = NO;
  UINavigationController* navigation_controller =
      [[UINavigationController alloc]
          initWithRootViewController:passwords_controller];
  [root_view_controller_ presentViewController:navigation_controller
                                      animated:NO
                                    completion:^{
                                      presentation_finished = YES;
                                    }];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return presentation_finished;
      }));

  // Verify that the search controller is active and that the content of table
  // view model is as expected in search mode.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return passwords_controller.navigationItem.searchController.active;
  }));
  EXPECT_EQ(1, [[passwords_controller tableViewModel] numberOfSections]);
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierSavedPasswords]);
  int savedPasswordsSectionIdentifier = [passwords_controller.tableViewModel
      sectionForSectionIdentifier:SectionIdentifierSavedPasswords];
  EXPECT_EQ(1, [[passwords_controller tableViewModel]
                   numberOfItemsInSection:savedPasswordsSectionIdentifier]);

  passwords_controller.navigationItem.searchController.active = NO;

  // Verify that the content of table view model is as expected after leaving
  // search mode.
  EXPECT_EQ(5, [[passwords_controller tableViewModel] numberOfSections]);
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierAddPasswordButton]);
  EXPECT_EQ(
      1,
      [passwords_controller.tableViewModel
          numberOfItemsInSection:[passwords_controller.tableViewModel
                                     sectionForSectionIdentifier:
                                         SectionIdentifierAddPasswordButton]]);
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierPasswordCheck]);
  EXPECT_EQ(
      2, [passwords_controller.tableViewModel
             numberOfItemsInSection:[passwords_controller.tableViewModel
                                        sectionForSectionIdentifier:
                                            SectionIdentifierPasswordCheck]]);
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierSavedPasswords]);
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierManageAccountHeader]);

  // Dismiss the view controller and wait for the dismissal to finish.
  __block bool dismissal_finished = NO;
  [root_view_controller_ dismissViewControllerAnimated:NO
                                            completion:^{
                                              dismissal_finished = YES;
                                            }];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return dismissal_finished;
      }));
}

// Tests that the "Check Now" button is greyed out in edit mode.
TEST_F(PasswordManagerViewControllerTest,
       TestCheckPasswordButtonDisabledEditMode) {
  PasswordManagerViewController* passwords_controller =
      GetPasswordManagerViewController();
  AddSavedForm1();

  // Switch to default state so that the button is present.
  ChangePasswordCheckState(PasswordCheckStateDefault);

  TableViewDetailTextItem* checkPasswordButton =
      GetTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1);
  CheckTextCellTextWithId(IDS_IOS_CHECK_PASSWORDS_NOW_BUTTON,
                          GetSectionIndex(SectionIdentifierPasswordCheck), 1);

  [passwords_controller setEditing:YES animated:NO];

  EXPECT_NSEQ([UIColor colorNamed:kTextSecondaryColor],
              checkPasswordButton.textColor);
  EXPECT_TRUE(checkPasswordButton.accessibilityTraits &
              UIAccessibilityTraitNotEnabled);

  [passwords_controller setEditing:NO animated:NO];
  EXPECT_NSEQ([UIColor colorNamed:kBlueColor], checkPasswordButton.textColor);
  EXPECT_FALSE(checkPasswordButton.accessibilityTraits &
               UIAccessibilityTraitNotEnabled);
}

// Tests filtering of items.
TEST_F(PasswordManagerViewControllerTest, FilterItems) {
  AddSavedForm1();
  AddSavedForm2();
  AddBlockedForm1();
  AddBlockedForm2();

  EXPECT_EQ(6, NumberOfSections());

  PasswordManagerViewController* passwords_controller =
      GetPasswordManagerViewController();
  UISearchBar* bar =
      passwords_controller.navigationItem.searchController.searchBar;

  // Force the initial data to be rendered into view first, before doing any
  // new filtering (avoids mismatch when reloadSections is called).
  [passwords_controller searchBar:bar textDidChange:@""];

  // Search item in save passwords section.
  [passwords_controller searchBar:bar textDidChange:@"example.com"];
  // Only one item in saved passwords should remain.
  EXPECT_EQ(1, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));
  EXPECT_EQ(0,
            NumberOfItemsInSection(GetSectionIndex(SectionIdentifierBlocked)));
  CheckURLCellTitleAndDetailText(
      @"example.com", @"", GetSectionIndex(SectionIdentifierSavedPasswords), 0);

  [passwords_controller searchBar:bar textDidChange:@"secret"];
  // Only two blocked items should remain.
  EXPECT_EQ(0, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));
  EXPECT_EQ(2,
            NumberOfItemsInSection(GetSectionIndex(SectionIdentifierBlocked)));
  CheckURLCellTitle(@"secret.com", GetSectionIndex(SectionIdentifierBlocked),
                    /* item= */ 0);
  CheckURLCellTitle(@"secret2.com", GetSectionIndex(SectionIdentifierBlocked),
                    /* item= */ 1);

  [passwords_controller searchBar:bar textDidChange:@""];
  // All items should be back.
  EXPECT_EQ(2, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));
  EXPECT_EQ(2,
            NumberOfItemsInSection(GetSectionIndex(SectionIdentifierBlocked)));
}

// Tests filtering of items when group with multiple password entries is
// present.
TEST_F(PasswordManagerViewControllerTest, FilterGroupsOfPasswords) {
  GURL mUrl = GURL("http://www.m.me");
  GURL facebookUrl = GURL("http://www.facebook.com");
  {
    auto cred = CreateCredential(u"username1");
    cred.url = mUrl;
    cred.action = facebookUrl;
    cred.signon_realm = "http://www.facebook.com";
    AddStoredCredential(std::move(cred));
  }
  {
    auto cred = CreateCredential(u"username2");
    cred.url = facebookUrl;
    cred.action = facebookUrl;
    cred.signon_realm = "http://www.facebook.com";
    AddStoredCredential(std::move(cred));
  }

  EXPECT_EQ(5, NumberOfSections());

  PasswordManagerViewController* passwords_controller =
      GetPasswordManagerViewController();
  UISearchBar* bar =
      passwords_controller.navigationItem.searchController.searchBar;

  // Force the initial data to be rendered into view first, before doing any
  // new filtering (avoids mismatch when reloadSections is called).
  [passwords_controller searchBar:bar textDidChange:@""];
  // Password entries are groups as one item.
  EXPECT_EQ(1, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));

  // Search using on of the urls of the group.
  [passwords_controller searchBar:bar textDidChange:@"facebook.com"];
  // Password entries are groups as one item.
  EXPECT_EQ(1, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));
}

// Test verifies disabled state of password check cell.
TEST_F(PasswordManagerViewControllerTest, PasswordCheckStateDisabled) {
  AddSavedForm1();

  ChangePasswordCheckState(PasswordCheckStateDisabled);

  // Check button should be shown.
  EXPECT_TRUE(
      HasTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1));
  CheckTextCellTextWithId(IDS_IOS_CHECK_PASSWORDS_NOW_BUTTON,
                          GetSectionIndex(SectionIdentifierPasswordCheck), 1);
  CheckDetailItemTextWithIds(
      IDS_IOS_PASSWORD_CHECKUP, IDS_IOS_PASSWORD_CHECKUP_DESCRIPTION,
      GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  SettingsCheckItem* checkPassword =
      GetTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  EXPECT_FALSE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_FALSE(checkPassword.trailingImage);
  EXPECT_FALSE(checkPassword.accessoryType);

  TableViewTextItem* checkNowButton =
      GetTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1);
  EXPECT_FALSE(checkNowButton.enabled);

  SetEditing(true);
  EXPECT_FALSE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_FALSE(checkPassword.trailingImage);
  EXPECT_FALSE(checkPassword.accessoryType);
  SetEditing(false);

  SelectCell(/*item=*/0,
             /*sectionIndex=*/GetSectionIndex(SectionIdentifierPasswordCheck));
}

// Test verifies default state of password check cell.
TEST_F(PasswordManagerViewControllerTest, PasswordCheckStateDefault) {
  AddSavedForm1();

  ChangePasswordCheckState(PasswordCheckStateDefault);

  // Check button should be shown.
  EXPECT_TRUE(
      HasTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1));
  CheckTextCellTextWithId(IDS_IOS_CHECK_PASSWORDS_NOW_BUTTON,
                          GetSectionIndex(SectionIdentifierPasswordCheck), 1);
  CheckDetailItemTextWithIds(
      IDS_IOS_PASSWORD_CHECKUP, IDS_IOS_PASSWORD_CHECKUP_DESCRIPTION,
      GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  SettingsCheckItem* checkPassword =
      GetTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  EXPECT_TRUE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_FALSE(checkPassword.trailingImage);
  EXPECT_FALSE(checkPassword.accessoryType);

  TableViewTextItem* checkNowButton =
      GetTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1);
  EXPECT_TRUE(checkNowButton.enabled);

  SetEditing(true);
  EXPECT_FALSE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_FALSE(checkPassword.trailingImage);
  EXPECT_FALSE(checkPassword.accessoryType);
  SetEditing(false);

  SelectCell(/*item=*/0,
             /*sectionIndex=*/GetSectionIndex(SectionIdentifierPasswordCheck));
}

// Test verifies safe state of password check cell.
TEST_F(PasswordManagerViewControllerTest, PasswordCheckStateSafe) {
  AddSavedForm1();

  ChangePasswordCheckState(PasswordCheckStateSafe);

  // Check button should be hidden.
  EXPECT_FALSE(
      HasTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1));

  SettingsCheckItem* checkPassword =
      GetTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_PASSWORD_CHECKUP),
              [checkPassword text]);
  EXPECT_NSEQ([GetPasswordManagerViewController()
                      .delegate formattedElapsedTimeSinceLastCheck],
              [checkPassword detailText]);
  EXPECT_TRUE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_TRUE(checkPassword.trailingImage);
  EXPECT_TRUE([checkPassword.trailingImageTintColor
      isEqual:[UIColor colorNamed:kGreen500Color]]);
  EXPECT_TRUE(checkPassword.accessoryType);

  SetEditing(true);
  EXPECT_FALSE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_TRUE(checkPassword.trailingImage);
  EXPECT_TRUE(checkPassword.accessoryType);
  SetEditing(false);

  OCMExpect([passwords_settings_commands_strict_mock_ showPasswordCheckup]);
  SelectCell(/*item=*/0,
             /*sectionIndex=*/GetSectionIndex(SectionIdentifierPasswordCheck));
  EXPECT_OCMOCK_VERIFY(passwords_settings_commands_strict_mock_);
}

// Test verifies compromised state of password check cell.
TEST_F(PasswordManagerViewControllerTest,
       PasswordCheckStateUnmutedCompromisedPasswords) {
  AddSavedInsecureForm(InsecureType::kLeaked);
  ChangePasswordCheckState(PasswordCheckStateUnmutedCompromisedPasswords);

  // Check button should be hidden.
  EXPECT_FALSE(
      HasTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1));

  CheckDetailItemTextWithPluralIds(
      IDS_IOS_PASSWORD_CHECKUP, IDS_IOS_PASSWORD_CHECKUP_COMPROMISED_COUNT, 1,
      GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  SettingsCheckItem* checkPassword =
      GetTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  EXPECT_TRUE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_TRUE(checkPassword.trailingImage);
  EXPECT_TRUE([checkPassword.trailingImageTintColor
      isEqual:[UIColor colorNamed:kRed500Color]]);
  EXPECT_TRUE(checkPassword.accessoryType);

  SetEditing(true);
  EXPECT_FALSE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_TRUE(checkPassword.trailingImage);
  EXPECT_TRUE(checkPassword.accessoryType);
  SetEditing(false);

  OCMExpect([passwords_settings_commands_strict_mock_ showPasswordCheckup]);
  SelectCell(/*item=*/0,
             /*sectionIndex=*/GetSectionIndex(SectionIdentifierPasswordCheck));
  EXPECT_OCMOCK_VERIFY(passwords_settings_commands_strict_mock_);
}

// Test verifies reused state of password check cell.
TEST_F(PasswordManagerViewControllerTest, PasswordCheckStateReusedPasswords) {
  AddSavedInsecureForm(InsecureType::kReused);
  AddSavedInsecureForm(InsecureType::kReused, /*is_muted=*/false,
                       /*username_value=*/u"test1@egmail.com");
  ChangePasswordCheckState(PasswordCheckStateReusedPasswords);

  // Check button should be hidden.
  EXPECT_FALSE(
      HasTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1));

  CheckDetailItemTextWithPlaceholder(
      IDS_IOS_PASSWORD_CHECKUP, IDS_IOS_PASSWORD_CHECKUP_REUSED_COUNT,
      base::NumberToString16(2),
      GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  SettingsCheckItem* checkPassword =
      GetTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  EXPECT_TRUE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_TRUE(checkPassword.trailingImage);
  EXPECT_TRUE([checkPassword.trailingImageTintColor
      isEqual:[UIColor colorNamed:kYellow500Color]]);
  EXPECT_TRUE(checkPassword.accessoryType);

  SetEditing(true);
  EXPECT_FALSE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_TRUE(checkPassword.trailingImage);
  EXPECT_TRUE(checkPassword.accessoryType);
  SetEditing(false);

  OCMExpect([passwords_settings_commands_strict_mock_ showPasswordCheckup]);
  SelectCell(/*item=*/0,
             /*sectionIndex=*/GetSectionIndex(SectionIdentifierPasswordCheck));
  EXPECT_OCMOCK_VERIFY(passwords_settings_commands_strict_mock_);
}

// Test verifies weak state of password check cell.
TEST_F(PasswordManagerViewControllerTest, PasswordCheckStateWeakPasswords) {
  AddSavedInsecureForm(InsecureType::kWeak);
  ChangePasswordCheckState(PasswordCheckStateWeakPasswords);

  // Check button should be hidden.
  EXPECT_FALSE(
      HasTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1));

  CheckDetailItemTextWithPluralIds(
      IDS_IOS_PASSWORD_CHECKUP, IDS_IOS_PASSWORD_CHECKUP_WEAK_COUNT, 1,
      GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  SettingsCheckItem* checkPassword =
      GetTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  EXPECT_TRUE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_TRUE(checkPassword.trailingImage);
  EXPECT_TRUE([checkPassword.trailingImageTintColor
      isEqual:[UIColor colorNamed:kYellow500Color]]);
  EXPECT_TRUE(checkPassword.accessoryType);

  SetEditing(true);
  EXPECT_FALSE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_TRUE(checkPassword.trailingImage);
  EXPECT_TRUE(checkPassword.accessoryType);
  SetEditing(false);

  OCMExpect([passwords_settings_commands_strict_mock_ showPasswordCheckup]);
  SelectCell(/*item=*/0,
             /*sectionIndex=*/GetSectionIndex(SectionIdentifierPasswordCheck));
  EXPECT_OCMOCK_VERIFY(passwords_settings_commands_strict_mock_);
}

// Test verifies dismissed state of password check cell.
TEST_F(PasswordManagerViewControllerTest,
       PasswordCheckStateDismissedPasswords) {
  AddSavedInsecureForm(InsecureType::kLeaked, /*is_muted=*/true);
  ChangePasswordCheckState(PasswordCheckStateDismissedWarnings);

  // Check button should be hidden.
  EXPECT_FALSE(
      HasTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1));

  CheckDetailItemTextWithPluralIds(
      IDS_IOS_PASSWORD_CHECKUP, IDS_IOS_PASSWORD_CHECKUP_DISMISSED_COUNT, 1,
      GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  SettingsCheckItem* checkPassword =
      GetTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  EXPECT_TRUE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_TRUE(checkPassword.trailingImage);
  EXPECT_TRUE([checkPassword.trailingImageTintColor
      isEqual:[UIColor colorNamed:kYellow500Color]]);
  EXPECT_TRUE(checkPassword.accessoryType);

  SetEditing(true);
  EXPECT_FALSE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_TRUE(checkPassword.trailingImage);
  EXPECT_TRUE(checkPassword.accessoryType);
  SetEditing(false);

  OCMExpect([passwords_settings_commands_strict_mock_ showPasswordCheckup]);
  SelectCell(/*item=*/0,
             /*sectionIndex=*/GetSectionIndex(SectionIdentifierPasswordCheck));
  EXPECT_OCMOCK_VERIFY(passwords_settings_commands_strict_mock_);
}

// Test verifies running state of password check cell.
TEST_F(PasswordManagerViewControllerTest, PasswordCheckStateRunning) {
  AddSavedForm1();
  ChangePasswordCheckState(PasswordCheckStateRunning);

  // Check button should be hidden.
  EXPECT_FALSE(
      HasTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1));

  CheckDetailItemTextWithPluralIds(
      IDS_IOS_PASSWORD_CHECKUP_ONGOING,
      IDS_IOS_PASSWORD_CHECKUP_SITES_AND_APPS_COUNT, 1,
      GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  SettingsCheckItem* checkPassword =
      GetTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  EXPECT_TRUE(checkPassword.enabled);
  EXPECT_FALSE(checkPassword.indicatorHidden);
  EXPECT_FALSE(checkPassword.trailingImage);
  EXPECT_FALSE(checkPassword.accessoryType);

  SetEditing(true);
  EXPECT_FALSE(checkPassword.enabled);
  EXPECT_FALSE(checkPassword.indicatorHidden);
  EXPECT_FALSE(checkPassword.trailingImage);
  EXPECT_FALSE(checkPassword.accessoryType);
  SetEditing(false);

  SelectCell(/*item=*/0,
             /*sectionIndex=*/GetSectionIndex(SectionIdentifierPasswordCheck));
}

// Test verifies error state of password check cell.
TEST_F(PasswordManagerViewControllerTest, PasswordCheckStateError) {
  AddSavedForm1();

  ChangePasswordCheckState(PasswordCheckStateError);

  // Check button should be shown.
  EXPECT_TRUE(
      HasTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1));
  CheckTextCellTextWithId(IDS_IOS_CHECK_PASSWORDS_NOW_BUTTON,
                          GetSectionIndex(SectionIdentifierPasswordCheck), 1);
  CheckDetailItemTextWithIds(
      IDS_IOS_PASSWORD_CHECKUP, IDS_IOS_PASSWORD_CHECKUP_ERROR,
      GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  SettingsCheckItem* checkPassword =
      GetTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 0);
  EXPECT_TRUE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_FALSE(checkPassword.trailingImage);
  EXPECT_FALSE(checkPassword.infoButtonHidden);
  EXPECT_FALSE(checkPassword.accessoryType);

  TableViewTextItem* checkNowButton =
      GetTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1);
  EXPECT_TRUE(checkNowButton.enabled);

  SetEditing(true);
  EXPECT_FALSE(checkPassword.enabled);
  EXPECT_TRUE(checkPassword.indicatorHidden);
  EXPECT_FALSE(checkPassword.trailingImage);
  EXPECT_FALSE(checkPassword.infoButtonHidden);
  EXPECT_FALSE(checkPassword.accessoryType);
  SetEditing(false);

  SelectCell(/*item=*/0,
             /*sectionIndex=*/GetSectionIndex(SectionIdentifierPasswordCheck));
}

// Test verifies that the "Check Now" button is unavailable when the user is
// signed out.
TEST_F(PasswordManagerViewControllerTest, PasswordCheckStateSignedOutError) {
  AddSavedForm1();

  ChangePasswordCheckState(PasswordCheckStateSignedOut);

  // Check button should be shown.
  EXPECT_TRUE(
      HasTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1));
  TableViewTextItem* checkNowButton =
      GetTableViewItem(GetSectionIndex(SectionIdentifierPasswordCheck), 1);
  EXPECT_FALSE(checkNowButton.enabled);
}

// Test verifies tapping start triggers correct function in service.
TEST_F(PasswordManagerViewControllerTest, StartPasswordCheck) {
  AddSavedForm1();
  RunUntilIdle();

  // Switch to default state so that the button is present.
  ChangePasswordCheckState(PasswordCheckStateDefault);

  EXPECT_CALL(GetMockPasswordCheckService(), CheckUsernamePasswordPairs);

  SelectCell(/*item=*/1,
             /*sectionIndex=*/GetSectionIndex(SectionIdentifierPasswordCheck));
}

// Test verifies changes to the password store are reflected on UI.
TEST_F(PasswordManagerViewControllerTest, PasswordStoreListener) {
  AddSavedForm1();
  EXPECT_EQ(1, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));
  AddSavedForm2();
  EXPECT_EQ(2, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));

  password_manager::StoredCredential password =
      password_manager::FromPasswordForm(GetAllLoginsSync(&GetTestStore())
                                             .at("http://www.example.com/")
                                             .at(0));
  GetTestStore().RemoveLogin(FROM_HERE, password);
  RunUntilIdle();
  EXPECT_EQ(1, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));
}

// Test verifies the content of the widget promo cell.
TEST_F(PasswordManagerViewControllerTest, WidgetPromo) {
  AddSavedForm1();

  GetPasswordManagerViewController().shouldShowPasswordManagerWidgetPromo = YES;
  [GetPasswordManagerViewController() reloadData];

  EXPECT_EQ(1, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierSavedPasswords)));

  InlinePromoItem* item = static_cast<InlinePromoItem*>(
      GetTableViewItem(GetSectionIndex(SectionIdentifierWidgetPromo), 0));

  EXPECT_NSEQ(item.promoImage, [UIImage imageNamed:WidgetPromoImageName()]);
  EXPECT_NSEQ(item.promoText, l10n_util::GetNSString(
                                  IDS_IOS_PASSWORD_MANAGER_WIDGET_PROMO_TEXT));
  EXPECT_NSEQ(item.moreInfoButtonTitle,
              l10n_util::GetNSString(
                  IDS_IOS_PASSWORD_MANAGER_WIDGET_PROMO_BUTTON_TITLE));
  EXPECT_TRUE(item.shouldShowCloseButton);
  EXPECT_FALSE(GetPasswordManagerViewController().editing);
  EXPECT_TRUE(item.enabled);

  SetEditing(true);
  EXPECT_FALSE(item.enabled);
  EXPECT_NSEQ(item.promoImage,
              [UIImage imageNamed:WidgetPromoDisabledImageName()]);
  SetEditing(false);
}

// Test verifies the content of the Trusted Vault widget promo cell.
TEST_F(PasswordManagerViewControllerTest, TrustedVaultWidgetPromo) {
  base::HistogramTester histogram_tester;
  AddSavedForm1();

  // Make Password Manager show the promo:
  [GetPasswordManagerViewController() setUserEmail:u"test@egmail.com"];
  GetPasswordManagerViewController().shouldShowTrustedVaultWidgetPromo = YES;
  [GetPasswordManagerViewController() reloadData];

  EXPECT_EQ(1, NumberOfItemsInSection(
                   GetSectionIndex(SectionIdentifierTrustedVaultWidgetPromo)));

  // Bucket count should be one.
  histogram_tester.ExpectBucketCount(
      kPasswordManagerPromoWithTrustedVaultKeyRetrievalActionHistogram,
      PasswordManagerPromoWithTrustedVaultKeyRetrievalAction::kDisplayed, 1);

  InlinePromoItem* item = static_cast<InlinePromoItem*>(GetTableViewItem(
      GetSectionIndex(SectionIdentifierTrustedVaultWidgetPromo), 0));

  EXPECT_NSEQ(
      item.promoImage,
      [UIImage imageNamed:kPasswordManagerTrustedVaultWidgetPromoImage]);
  EXPECT_NSEQ(
      item.promoText,
      l10n_util::GetNSStringF(
          IDS_IOS_IDENTITY_ERROR_INFOBAR_KEEP_USING_PASSWORDS_MESSAGE_WITH_EMAIL,
          u"test@egmail.com"));
  EXPECT_NSEQ(item.moreInfoButtonTitle,
              l10n_util::GetNSString(
                  IDS_IOS_IDENTITY_ERROR_INFOBAR_VERIFY_ITS_YOU_TITLE));
  EXPECT_FALSE(item.shouldShowCloseButton);
  EXPECT_FALSE(GetPasswordManagerViewController().editing);
  EXPECT_TRUE(item.enabled);

  SetEditing(true);
  EXPECT_FALSE(item.enabled);
  EXPECT_NSEQ(
      item.promoImage,
      [UIImage
          imageNamed:kPasswordManagerTrustedVaultWidgetPromoDisabledImage]);
  SetEditing(false);
}

// Test verifies that the Trusted Vault widget promo impression is being
// recorded only once.
TEST_F(PasswordManagerViewControllerTest,
       TrustedVaultWidgetPromoIpressionRecordedOnlyOnce) {
  base::HistogramTester histogram_tester;
  AddSavedForm1();

  // Make Password Manager show the promo:
  GetPasswordManagerViewController().shouldShowTrustedVaultWidgetPromo = YES;
  [GetPasswordManagerViewController() reloadData];
  [GetPasswordManagerViewController() reloadData];

  // Bucket count should be one.
  histogram_tester.ExpectBucketCount(
      kPasswordManagerPromoWithTrustedVaultKeyRetrievalActionHistogram,
      PasswordManagerPromoWithTrustedVaultKeyRetrievalAction::kDisplayed, 1);
}

// Tests that `showTrustedVaultReauthForFetchKeysFromViewController` is being
// called when tapping the trusted vault widget promo's button.
TEST_F(PasswordManagerViewControllerTest,
       TrustedVaultWidgetPromoTappingButton) {
  base::HistogramTester histogram_tester;
  AddSavedForm1();

  // Make Password Manager show the promo:
  GetPasswordManagerViewController().shouldShowTrustedVaultWidgetPromo = YES;
  [GetPasswordManagerViewController() reloadData];

  NSIndexPath* index_path = [NSIndexPath
      indexPathForRow:0
            inSection:GetSectionIndex(
                          SectionIdentifierTrustedVaultWidgetPromo)];
  InlinePromoCell* cell = base::apple::ObjCCastStrict<InlinePromoCell>(
      [GetPasswordManagerViewController() tableView:controller().tableView
                              cellForRowAtIndexPath:index_path]);

  OCMExpect([password_manager_view_controller_presentation_delegate_mock_
      performReauthenticationForRetrievingTrustedVaultKey]);

  // Simulate tap on the promo's button.
  [cell.moreInfoButton sendActionsForControlEvents:UIControlEventTouchUpInside];

  EXPECT_OCMOCK_VERIFY(
      password_manager_view_controller_presentation_delegate_mock_);

  // Bucket count should be one.
  histogram_tester.ExpectBucketCount(
      kPasswordManagerPromoWithTrustedVaultKeyRetrievalActionHistogram,
      PasswordManagerPromoWithTrustedVaultKeyRetrievalAction::kActedUpon, 1);
}

TEST_F(PasswordManagerViewControllerTest,
       TestTrustedVaultPromoIsNotPresentedWhileSearching) {
  root_view_controller_ = [[UIViewController alloc] init];
  scoped_window_.Get().rootViewController = root_view_controller_;

  PasswordManagerViewController* passwords_controller =
      GetPasswordManagerViewController();

  [passwords_controller setUserEmail:u"test@egmail.com"];
  passwords_controller.shouldShowTrustedVaultWidgetPromo = YES;

  // Add a saved password so the empty state isn't shown.
  AddSavedForm1();

  // Present the view controller.
  __block bool presentation_finished = NO;
  UINavigationController* navigation_controller =
      [[UINavigationController alloc]
          initWithRootViewController:passwords_controller];
  [root_view_controller_ presentViewController:navigation_controller
                                      animated:NO
                                    completion:^{
                                      presentation_finished = YES;
                                    }];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return presentation_finished;
      }));

  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierTrustedVaultWidgetPromo]);

  passwords_controller.navigationItem.searchController.active = YES;

  EXPECT_FALSE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierTrustedVaultWidgetPromo]);

  passwords_controller.navigationItem.searchController.active = NO;

  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierTrustedVaultWidgetPromo]);

  // Dismiss the view controller and wait for the dismissal to finish.
  __block bool dismissal_finished = NO;
  [root_view_controller_ dismissViewControllerAnimated:NO
                                            completion:^{
                                              dismissal_finished = YES;
                                            }];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return dismissal_finished;
      }));
}

// Tests that the content of the ManageAccountHeader is being updated when
// `setSavingPasswordsToAccount` changes.
TEST_F(PasswordManagerViewControllerTest, ManageAccountHeaderIsBeingUpdated) {
  AddSavedForm1();

  [GetPasswordManagerViewController() setSavingPasswordsToAccount:NO];

  TableViewModel* model = GetPasswordManagerViewController().tableViewModel;
  TableViewLinkHeaderFooterItem* header =
      base::apple::ObjCCastStrict<TableViewLinkHeaderFooterItem>([model
          headerForSectionWithIdentifier:SectionIdentifierManageAccountHeader]);

  EXPECT_NSEQ(
      l10n_util::GetNSString(IDS_IOS_PASSWORD_MANAGER_HEADER_NOT_SYNCING),
      header.text);
  EXPECT_NSEQ(@[], header.urls);

  [GetPasswordManagerViewController() setSavingPasswordsToAccount:YES];

  // The header should be updated without reloading the whole table, which
  // would recreate the `TableViewModel`.
  EXPECT_EQ(model, GetPasswordManagerViewController().tableViewModel);
  EXPECT_NSEQ(l10n_util::GetNSString(
                  IDS_IOS_SAVE_PASSWORDS_PASSKEYS_MANAGE_ACCOUNT_HEADER),
              header.text);
  EXPECT_EQ(1U, [header.urls count]);
  CrURL* expectedHeaderUrl = [[CrURL alloc]
      initWithGURL:google_util::AppendGoogleLocaleParam(
                       GURL(password_manager::kPasswordManagerHelpCenteriOSURL),
                       GetApplicationContext()
                           ->GetApplicationLocaleStorage()
                           ->GetTag())];
  EXPECT_NSEQ(header.urls[0].nsurl, expectedHeaderUrl.nsurl);
}

// Tests that deleting the last saved credential via bulk edit mode during
// active search deactivates and detaches `UISearchController` cleanly and
// re-enables the search bar when credentials are later re-added.
TEST_F(PasswordManagerViewControllerTest,
       DeleteLastCredentialDuringSearchDeactivatesSearchController) {
  PasswordManagerViewController* passwords_controller =
      GetPasswordManagerViewController();
  UISearchController* search_controller = nil;
  UISearchBar* search_bar = nil;
  ASSERT_NO_FATAL_FAILURE(VerifyEmptySearchTeardown(
      [&](UISearchController* active_search_controller) {
        search_controller = active_search_controller;
        search_bar = search_controller.searchBar;
        UIBarButtonItem* edit_button = nil;
        for (UIBarButtonItem* item in passwords_controller.toolbarItems) {
          if ([item.accessibilityIdentifier
                  isEqualToString:kSettingsToolbarEditButtonId]) {
            edit_button = item;
            break;
          }
        }
        ASSERT_NE(edit_button, nil);
        ASSERT_TRUE(SendBarButtonAction(edit_button));
        ASSERT_TRUE(passwords_controller.tableView.editing);
        EXPECT_FALSE(search_bar.userInteractionEnabled);
        EXPECT_DOUBLE_EQ(search_bar.alpha,
                         kTableViewNavigationAlphaForDisabledSearchBar);
        [passwords_controller deleteItemAtIndexPathsForTesting:@[
          [NSIndexPath
              indexPathForRow:0
                    inSection:GetSectionIndex(SectionIdentifierSavedPasswords)]
        ]];
      }));

  // Re-adding a credential reattaches `search_controller` with its search bar
  // interactive and at full alpha.
  AddSavedForm1();
  EXPECT_EQ(passwords_controller.navigationItem.searchController,
            search_controller);
  EXPECT_TRUE(search_bar.userInteractionEnabled);
  EXPECT_DOUBLE_EQ(search_bar.alpha, 1.0);
}

// Tests that externally removing the last saved credential during active search
// clears `searchTerm` and `searchBar.text`, tears down `UISearchController`,
// and shows re-added credentials unfiltered.
TEST_F(PasswordManagerViewControllerTest,
       ExternalRemovalOfLastCredentialDuringSearchDeactivatesSearchController) {
  PasswordManagerViewController* passwords_controller =
      GetPasswordManagerViewController();
  UISearchController* search_controller = nil;
  UISearchBar* search_bar = nil;
  ASSERT_NO_FATAL_FAILURE(VerifyEmptySearchTeardown(
      [&](UISearchController* active_search_controller) {
        search_controller = active_search_controller;
        search_bar = search_controller.searchBar;
        search_bar.text = @"nonexistent";
        [passwords_controller searchBar:search_bar
                          textDidChange:@"nonexistent"];
        const TestPasswordStore::PasswordMap logins =
            GetAllLoginsSync(&GetTestStore());
        ASSERT_TRUE(logins.contains("http://www.example.com/"));
        GetTestStore().RemoveLogin(
            FROM_HERE, password_manager::FromPasswordForm(
                           logins.at("http://www.example.com/").at(0)));
      }));

  EXPECT_EQ(search_bar.text.length, 0u);

  // Re-adding a credential shows it unfiltered and reattaches
  // `search_controller`, confirming `searchTerm` was cleared.
  AddSavedForm1();
  EXPECT_EQ(passwords_controller.navigationItem.searchController,
            search_controller);
  TableViewModel* table_view_model = passwords_controller.tableViewModel;
  EXPECT_TRUE([table_view_model
      hasSectionForSectionIdentifier:SectionIdentifierPasswordCheck]);
  ASSERT_TRUE([table_view_model
      hasSectionForSectionIdentifier:SectionIdentifierSavedPasswords]);
  EXPECT_EQ(
      NumberOfItemsInSection(GetSectionIndex(SectionIdentifierSavedPasswords)),
      1);
}

// Test fixture disabling `kIOSPasswordManagerSortAndFilter` before controller
// initialization.
class PasswordManagerViewControllerSortAndFilterDisabledTest
    : public PasswordManagerViewControllerTest {
 protected:
  PasswordManagerViewControllerSortAndFilterDisabledTest()
      : PasswordManagerViewControllerTest(
            /*enabled_features=*/{},
            /*disabled_features=*/{password_manager::features::
                                       kIOSPasswordManagerSortAndFilter}) {}
};

// Tests that disabling `kIOSPasswordManagerSortAndFilter` preserves the legacy
// navigation bar, bottom toolbar, and in-table "Add password…" section.
TEST_F(PasswordManagerViewControllerSortAndFilterDisabledTest,
       FlagDisabledPreservesLegacyChrome) {
  PasswordManagerViewController* passwords_controller =
      GetPasswordManagerViewController();
  UINavigationController* navigation_controller =
      [[UINavigationController alloc]
          initWithRootViewController:passwords_controller];
  ASSERT_EQ(navigation_controller.topViewController, passwords_controller);

  AddSavedForm1();

  UINavigationItem* navigation_item = passwords_controller.navigationItem;
  EXPECT_FALSE(navigation_item.leftItemsSupplementBackButton);
  EXPECT_EQ(navigation_item.leftBarButtonItem, nil);
  EXPECT_NSEQ(navigation_item.rightBarButtonItem.accessibilityIdentifier,
              kSettingsDoneButtonId);
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierAddPasswordButton]);

  NSArray<UIBarButtonItem*>* toolbar_items = passwords_controller.toolbarItems;
  ASSERT_EQ(toolbar_items.count, 3u);
  EXPECT_NSEQ(toolbar_items[0].accessibilityIdentifier,
              kSettingsToolbarSettingsButtonId);
  EXPECT_EQ(toolbar_items[1].action, nullptr);
  UIBarButtonItem* select_button = toolbar_items[2];
  EXPECT_NSEQ(select_button.accessibilityIdentifier,
              kSettingsToolbarEditButtonId);
  EXPECT_NSEQ(select_button.title,
              l10n_util::GetNSString(IDS_IOS_SETTINGS_TOOLBAR_SELECT));
  EXPECT_EQ(select_button.image, nil);

  // Toggling `setAllowsAddPassword:` reloads the table model to hide and
  // restore the in-table "Add password…" section.
  [passwords_controller setAllowsAddPassword:NO];
  EXPECT_FALSE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierAddPasswordButton]);
  [passwords_controller setAllowsAddPassword:YES];
  EXPECT_TRUE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierAddPasswordButton]);

  // Delivered groups preserve their pass-through order without sorting.
  [passwords_controller
      setAffiliatedGroups:{CreateAffiliatedGroupForDomain("charlie.com"),
                           CreateAffiliatedGroupForDomain("alpha.com")}
             blockedSites:{}];
  ASSERT_NO_FATAL_FAILURE(ExpectSavedPasswordTitles(
      passwords_controller, {@"charlie.com", @"alpha.com"}));
}

// Test fixture enabling `kIOSPasswordManagerSortAndFilter` before controller
// initialization.
class PasswordManagerViewControllerSortAndFilterTest
    : public PasswordManagerViewControllerTest {
 protected:
  PasswordManagerViewControllerSortAndFilterTest()
      : PasswordManagerViewControllerTest(
            /*enabled_features=*/{
                password_manager::features::kIOSPasswordManagerSortAndFilter}) {
  }

  void TearDown() override {
    navigation_controller_ = nil;
    PasswordManagerViewControllerTest::TearDown();
  }

  // Embeds `GetPasswordManagerViewController()` in a `UINavigationController`.
  void EmbedInNavigationController() {
    navigation_controller_ = [[UINavigationController alloc]
        initWithRootViewController:GetPasswordManagerViewController()];
    ASSERT_EQ(navigation_controller_.topViewController,
              GetPasswordManagerViewController());
  }

  // Selects the sort menu option matching `title_id` on `sort_button`.
  void SelectSortMenuOption(UIBarButtonItem* sort_button, int title_id) {
    [GetPasswordManagerViewController().tableView layoutIfNeeded];
    NSString* expected_title = l10n_util::GetNSString(title_id);
    for (UIMenuElement* element in sort_button.menu.children) {
      auto* action = base::apple::ObjCCastStrict<UIAction>(element);
      if ([action.title isEqualToString:expected_title]) {
        [action performWithSender:nil target:nil];
        return;
      }
    }
    FAIL() << "Sort menu action not found for title ID " << title_id;
  }

 private:
  UINavigationController* navigation_controller_;
};

// Tests navigation bar and bottom toolbar chrome across empty, blocked-only,
// and saved-password states when `kIOSPasswordManagerSortAndFilter` is enabled.
TEST_F(PasswordManagerViewControllerSortAndFilterTest,
       NavigationBarAndToolbarChrome) {
  PasswordManagerViewController* passwords_controller =
      GetPasswordManagerViewController();
  UINavigationController* navigation_controller =
      [[UINavigationController alloc]
          initWithRootViewController:passwords_controller];
  ASSERT_EQ(navigation_controller.topViewController, passwords_controller);

  // Initial empty state keeps the legacy "Settings" and "Add" toolbar.
  ASSERT_NO_FATAL_FAILURE(ExpectEmptyStateChrome(passwords_controller));

  // Blocked-sites-only transitions into the navigation-bar "Settings" and
  // bottom-toolbar "Edit" / "Add password…" layout and omits the in-table
  // add-password section.
  AddBlockedForm1();
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(
      passwords_controller, /*allows_add_password=*/true,
      /*expect_sort_button=*/false));
  EXPECT_FALSE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierAddPasswordButton]);

  // Removing the last blocked login resets back to the empty-state chrome.
  UINavigationItem* navigation_item = passwords_controller.navigationItem;
  const TestPasswordStore::PasswordMap logins =
      GetAllLoginsSync(&GetTestStore());
  ASSERT_TRUE(logins.contains("http://www.secret.com/"));
  password_manager::StoredCredential blocked_login =
      password_manager::FromPasswordForm(
          logins.at("http://www.secret.com/").at(0));
  GetTestStore().RemoveLogin(FROM_HERE, blocked_login);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return navigation_item.leftBarButtonItem == nil &&
           passwords_controller.toolbarItems.count == 3u;
  }));
  ASSERT_NO_FATAL_FAILURE(ExpectEmptyStateChrome(passwords_controller));

  // Saved passwords show the updated chrome and wire the settings gear and
  // "Add password…" actions.
  AddSavedForm1();
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(passwords_controller));
  EXPECT_FALSE([passwords_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierAddPasswordButton]);

  OCMExpect([password_manager_view_controller_presentation_delegate_mock_
      showPasswordSettingsSubmenu]);
  EXPECT_TRUE(SendBarButtonAction(navigation_item.leftBarButtonItem));
  EXPECT_OCMOCK_VERIFY(
      password_manager_view_controller_presentation_delegate_mock_);

  OCMExpect([passwords_settings_commands_strict_mock_ showAddPasswordSheet]);
  EXPECT_TRUE(SendBarButtonAction(passwords_controller.toolbarItems[2]));
  EXPECT_OCMOCK_VERIFY(passwords_settings_commands_strict_mock_);
}

// Tests normal edit mode, search edit mode, and deleting the last credential
// back to empty state when `kIOSPasswordManagerSortAndFilter` is enabled.
TEST_F(PasswordManagerViewControllerSortAndFilterTest,
       EditModeAndEmptyStateChrome) {
  PasswordManagerViewController* passwords_controller =
      GetPasswordManagerViewController();
  UINavigationController* navigation_controller =
      [[UINavigationController alloc]
          initWithRootViewController:passwords_controller];
  // Present in the test window so `-showScrim` has a table superview when
  // simulating search presentation.
  ASSERT_NO_FATAL_FAILURE(PresentNavigationController(navigation_controller));
  ASSERT_EQ(navigation_controller.topViewController, passwords_controller);

  AddSavedForm1();
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(passwords_controller));

  UINavigationItem* navigation_item = passwords_controller.navigationItem;
  UITableView* table_view = passwords_controller.tableView;
  TableViewModel* table_view_model = passwords_controller.tableViewModel;
  UISearchController* search_controller = navigation_item.searchController;
  ASSERT_NE(search_controller, nil);
  UISearchBar* search_bar = search_controller.searchBar;

  // Tapping the bottom-toolbar "Edit" pencil button enters edit mode.
  EXPECT_TRUE(SendBarButtonAction(passwords_controller.toolbarItems[0]));
  EXPECT_TRUE(table_view.editing);
  EXPECT_FALSE(search_bar.userInteractionEnabled);
  EXPECT_FALSE(passwords_controller.deleteButton.enabled);
  EXPECT_FALSE(navigation_item.leftItemsSupplementBackButton);
  EXPECT_EQ(navigation_item.leftBarButtonItem, nil);
  NSArray<UIBarButtonItem*>* toolbar_items = passwords_controller.toolbarItems;
  ASSERT_EQ(toolbar_items.count, 3u);
  EXPECT_EQ(toolbar_items[0].action, nullptr);
  EXPECT_NSEQ(toolbar_items[1].accessibilityIdentifier,
              kSettingsToolbarDeleteButtonId);
  EXPECT_EQ(toolbar_items[2].action, nullptr);

  UIBarButtonItem* done_button = navigation_item.rightBarButtonItem;
  ASSERT_NE(done_button, nil);
  EXPECT_NSEQ(done_button.accessibilityIdentifier,
              kSettingsToolbarEditDoneButtonId);
  EXPECT_TRUE(SendBarButtonAction(done_button));
  EXPECT_FALSE(table_view.editing);
  EXPECT_TRUE(search_bar.userInteractionEnabled);
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(passwords_controller));

  // Entering edit mode during search shows "Delete" and "Done" in the toolbar,
  // and exiting restores the search and non-search states.
  [passwords_controller willPresentSearchController:search_controller];
  ASSERT_FALSE([table_view_model
      hasSectionForSectionIdentifier:SectionIdentifierPasswordCheck]);
  SetEditing(true);
  EXPECT_FALSE(navigation_item.leftItemsSupplementBackButton);
  EXPECT_EQ(navigation_item.leftBarButtonItem, nil);
  toolbar_items = passwords_controller.toolbarItems;
  ASSERT_EQ(toolbar_items.count, 3u);
  EXPECT_NSEQ(toolbar_items[0].accessibilityIdentifier,
              kSettingsToolbarDeleteButtonId);
  EXPECT_EQ(toolbar_items[1].action, nullptr);
  EXPECT_NSEQ(toolbar_items[2].accessibilityIdentifier,
              kSettingsToolbarEditDoneButtonId);

  SetEditing(false);
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(passwords_controller));

  [passwords_controller willDismissSearchController:search_controller];
  EXPECT_TRUE([table_view_model
      hasSectionForSectionIdentifier:SectionIdentifierPasswordCheck]);
  EXPECT_FALSE([table_view_model
      hasSectionForSectionIdentifier:SectionIdentifierAddPasswordButton]);

  // Deleting the last credential while `_tableIsInSearchMode` is still `YES`
  // exits edit mode and restores empty-state chrome ahead of search/flag
  // branches.
  [passwords_controller willPresentSearchController:search_controller];
  SetEditing(true);
  ASSERT_TRUE(table_view.editing);
  [passwords_controller deleteItemAtIndexPathsForTesting:@[
    [NSIndexPath
        indexPathForRow:0
              inSection:GetSectionIndex(SectionIdentifierSavedPasswords)]
  ]];
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return !table_view.editing &&
               navigation_item.leftBarButtonItem == nil &&
               passwords_controller.toolbarItems.count == 3u &&
               ![passwords_controller.tableViewModel
                   hasSectionForSectionIdentifier:
                       SectionIdentifierSavedPasswords];
      }));
  EXPECT_TRUE(GetAllLoginsSync(&GetTestStore()).empty());
  EXPECT_FALSE(table_view.editing);
  ASSERT_NO_FATAL_FAILURE(ExpectEmptyStateChrome(passwords_controller));
}

// Tests `setAllowsAddPassword:` in normal browsing, during edit mode, and
// before initial password loading completes.
TEST_F(PasswordManagerViewControllerSortAndFilterTest,
       AllowsAddPasswordToolbarAndInitialLoadBehavior) {
  PasswordManagerViewController* passwords_controller =
      GetPasswordManagerViewController();
  UINavigationController* navigation_controller =
      [[UINavigationController alloc]
          initWithRootViewController:passwords_controller];
  ASSERT_EQ(navigation_controller.topViewController, passwords_controller);

  AddSavedForm1();

  // Toggling `setAllowsAddPassword:` after initial load updates the toolbar
  // immediately.
  [passwords_controller setAllowsAddPassword:NO];
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(
      passwords_controller, /*allows_add_password=*/false));

  [passwords_controller setAllowsAddPassword:YES];
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(passwords_controller));

  // Calling `setAllowsAddPassword:NO` while editing preserves the "Delete"
  // toolbar and applies once edit mode ends.
  SetEditing(true);
  [passwords_controller setAllowsAddPassword:NO];
  NSArray<UIBarButtonItem*>* toolbar_items = passwords_controller.toolbarItems;
  ASSERT_EQ(toolbar_items.count, 3u);
  EXPECT_NSEQ(toolbar_items[1].accessibilityIdentifier,
              kSettingsToolbarDeleteButtonId);
  EXPECT_EQ(passwords_controller.navigationItem.leftBarButtonItem, nil);

  SetEditing(false);
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(
      passwords_controller, /*allows_add_password=*/false));

  // Before initial password loading completes (including after credentials
  // arrive while the loading spinner is still hiding), toggling
  // `setAllowsAddPassword:` keeps the empty/loading chrome; once loading
  // completes, the toolbar reflects `_allowsAddPassword`.
  PasswordManagerViewController* loading_controller =
      [[PasswordManagerViewController alloc] initWithShouldOpenInSearchMode:NO];
  UINavigationController* loading_navigation_controller =
      [[UINavigationController alloc]
          initWithRootViewController:loading_controller];
  ASSERT_EQ(loading_navigation_controller.topViewController,
            loading_controller);
  [loading_controller loadViewIfNeeded];
  ASSERT_FALSE([loading_controller didReceivePasswords]);
  ASSERT_NO_FATAL_FAILURE(ExpectEmptyStateChrome(loading_controller));

  PasswordForm blocked_form;
  blocked_form.url = GURL("http://www.secret.com/login");
  blocked_form.signon_realm = "http://www.secret.com/";
  blocked_form.blocked_by_user = true;
  [loading_controller
      setAffiliatedGroups:{}
             blockedSites:{password_manager::CredentialUIEntry(blocked_form)}];
  ASSERT_FALSE([loading_controller didReceivePasswords]);

  [loading_controller setAllowsAddPassword:YES];
  [loading_controller setAllowsAddPassword:NO];
  ASSERT_NO_FATAL_FAILURE(ExpectEmptyStateChrome(loading_controller));

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return [loading_controller didReceivePasswords];
      }));
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(
      loading_controller, /*allows_add_password=*/false,
      /*expect_sort_button=*/false));
  EXPECT_FALSE([loading_controller.tableViewModel
      hasSectionForSectionIdentifier:SectionIdentifierAddPasswordButton]);
}

// Tests that triggering "Add password…" in the bottom toolbar during active
// search deactivates search before requesting the add password sheet, and does
// not present the sheet if edit mode is entered before search finishes
// dismissing.
TEST_F(PasswordManagerViewControllerSortAndFilterTest,
       AddPasswordDuringActiveSearchDismissesSearch) {
  PasswordManagerViewController* passwords_controller =
      GetPasswordManagerViewController();
  AddSavedForm1();

  UINavigationController* navigation_controller =
      [[UINavigationController alloc]
          initWithRootViewController:passwords_controller];
  ASSERT_NO_FATAL_FAILURE(PresentNavigationController(navigation_controller));

  ASSERT_NO_FATAL_FAILURE(ActivateSearchController());
  UISearchController* search_controller =
      passwords_controller.navigationItem.searchController;
  NSArray<UIBarButtonItem*>* toolbar_items = passwords_controller.toolbarItems;
  ASSERT_EQ(toolbar_items.count, 5u);
  UIBarButtonItem* add_password_button = toolbar_items[2];
  ASSERT_NSEQ(add_password_button.accessibilityIdentifier,
              kAddPasswordButtonID);

  OCMExpect([passwords_settings_commands_strict_mock_ showAddPasswordSheet]);
  // Triggering the button twice while search is dismissing must only present
  // the add password sheet once (strict mock fails on 0 or 2 calls).
  EXPECT_TRUE(SendBarButtonAction(add_password_button));
  ASSERT_TRUE(search_controller.beingDismissed);
  EXPECT_TRUE(SendBarButtonAction(add_password_button));

  ASSERT_NO_FATAL_FAILURE(WaitForSearchControllerDismissal(search_controller));
  EXPECT_OCMOCK_VERIFY(passwords_settings_commands_strict_mock_);
  EXPECT_FALSE(search_controller.active);
  TableViewModel* table_view_model = passwords_controller.tableViewModel;
  EXPECT_TRUE([table_view_model
      hasSectionForSectionIdentifier:SectionIdentifierPasswordCheck]);
  EXPECT_FALSE([table_view_model
      hasSectionForSectionIdentifier:SectionIdentifierAddPasswordButton]);

  // Entering edit mode before search finishes dismissing must suppress the
  // deferred `showAddPasswordSheet` call (strict mock fails if invoked) and
  // leave subsequent "Add password…" taps working once edit mode ends.
  ASSERT_NO_FATAL_FAILURE(ActivateSearchController());
  EXPECT_TRUE(SendBarButtonAction(add_password_button));
  ASSERT_TRUE(search_controller.beingDismissed);
  SetEditing(true);
  ASSERT_NO_FATAL_FAILURE(WaitForSearchControllerDismissal(search_controller));
  EXPECT_FALSE(search_controller.active);
  EXPECT_TRUE(passwords_controller.tableView.editing);
  EXPECT_OCMOCK_VERIFY(passwords_settings_commands_strict_mock_);

  SetEditing(false);
  OCMExpect([passwords_settings_commands_strict_mock_ showAddPasswordSheet]);
  EXPECT_TRUE(SendBarButtonAction(add_password_button));
  EXPECT_OCMOCK_VERIFY(passwords_settings_commands_strict_mock_);
}

// Tests Name (A - Z) / (Z - A) sorting, menu state, blocked-site stability,
// re-selection early return, and preserving order across store updates.
TEST_F(PasswordManagerViewControllerSortAndFilterTest,
       SortsSavedPasswordsByNameAndPreservesOrderOnStoreUpdate) {
  PasswordManagerViewController* controller =
      GetPasswordManagerViewController();
  ASSERT_NO_FATAL_FAILURE(EmbedInNavigationController());
  AddSavedFormWithOrigin("https://charlie.com/");
  AddSavedFormWithOrigin("https://alpha.com/");
  AddBlockedForm1();
  AddBlockedForm2();

  const int saved_section = GetSectionIndex(SectionIdentifierSavedPasswords);
  const int blocked_section = GetSectionIndex(SectionIdentifierBlocked);
  ASSERT_NO_FATAL_FAILURE(
      ExpectSavedPasswordTitles(controller, {@"alpha.com", @"charlie.com"}));
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(controller));
  UIBarButtonItem* sort_button = controller.toolbarItems[4];
  ASSERT_NO_FATAL_FAILURE(ExpectSelectedSortMenuAction(
      sort_button, IDS_IOS_PASSWORD_MANAGER_SORT_BY_NAME_ASCENDING));

  ASSERT_NO_FATAL_FAILURE(SelectSortMenuOption(
      sort_button, IDS_IOS_PASSWORD_MANAGER_SORT_BY_NAME_DESCENDING));
  UIMenu* descending_menu = sort_button.menu;
  ASSERT_NO_FATAL_FAILURE(ExpectSelectedSortMenuAction(
      sort_button, IDS_IOS_PASSWORD_MANAGER_SORT_BY_NAME_DESCENDING));
  ASSERT_NO_FATAL_FAILURE(
      ExpectSavedPasswordTitles(controller, {@"charlie.com", @"alpha.com"}));
  ASSERT_EQ(NumberOfItemsInSection(blocked_section), 2);
  CheckURLCellTitle(@"secret.com", blocked_section, 0);
  CheckURLCellTitle(@"secret2.com", blocked_section, 1);
  // Re-selecting the active option early-returns without rebuilding the menu.
  TableViewItem* charlie_item = GetTableViewItem(saved_section, 0);
  ASSERT_NO_FATAL_FAILURE(SelectSortMenuOption(
      sort_button, IDS_IOS_PASSWORD_MANAGER_SORT_BY_NAME_DESCENDING));
  EXPECT_EQ(sort_button.menu, descending_menu);
  EXPECT_EQ(GetTableViewItem(saved_section, 0), charlie_item);
  // Store updates preserve "Name (Z - A)"; toggling back restores A - Z.
  AddSavedFormWithOrigin("https://bravo.com/");
  ASSERT_NO_FATAL_FAILURE(ExpectSavedPasswordTitles(
      controller, {@"charlie.com", @"bravo.com", @"alpha.com"}));
  ASSERT_NO_FATAL_FAILURE(SelectSortMenuOption(
      sort_button, IDS_IOS_PASSWORD_MANAGER_SORT_BY_NAME_ASCENDING));
  ASSERT_NO_FATAL_FAILURE(ExpectSelectedSortMenuAction(
      sort_button, IDS_IOS_PASSWORD_MANAGER_SORT_BY_NAME_ASCENDING));
  ASSERT_NO_FATAL_FAILURE(ExpectSavedPasswordTitles(
      controller, {@"alpha.com", @"bravo.com", @"charlie.com"}));
}

// Tests sorting during search and hiding/restoring the sort button.
TEST_F(PasswordManagerViewControllerSortAndFilterTest,
       SortsFilteredSavedPasswordsDuringActiveSearch) {
  PasswordManagerViewController* controller =
      GetPasswordManagerViewController();
  ASSERT_NO_FATAL_FAILURE(EmbedInNavigationController());
  AddSavedFormWithOrigin("https://app-alpha.com/");
  AddSavedFormWithOrigin("https://app-charlie.com/");
  AddSavedFormWithOrigin("https://bravo.com/");
  AddBlockedForm1();
  [controller.tableView layoutIfNeeded];
  UISearchBar* search_bar =
      controller.navigationItem.searchController.searchBar;
  [controller searchBar:search_bar textDidChange:@"app-"];
  ASSERT_NO_FATAL_FAILURE(ExpectSavedPasswordTitles(
      controller, {@"app-alpha.com", @"app-charlie.com"}));
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(controller));
  ASSERT_NO_FATAL_FAILURE(
      SelectSortMenuOption(controller.toolbarItems[4],
                           IDS_IOS_PASSWORD_MANAGER_SORT_BY_NAME_DESCENDING));
  ASSERT_NO_FATAL_FAILURE(ExpectSavedPasswordTitles(
      controller, {@"app-charlie.com", @"app-alpha.com"}));
  [controller searchBar:search_bar textDidChange:@"secret"];
  ASSERT_NO_FATAL_FAILURE(ExpectSavedPasswordTitles(controller, {}));
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(
      controller, /*allows_add_password=*/true, /*expect_sort_button=*/false));
  [controller searchBar:search_bar textDidChange:@""];
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(controller));
  ASSERT_NO_FATAL_FAILURE(ExpectSavedPasswordTitles(
      controller, {@"bravo.com", @"app-charlie.com", @"app-alpha.com"}));
}

// Tests deleting the sole saved password hides the sort button until re-added.
TEST_F(PasswordManagerViewControllerSortAndFilterTest,
       DeletingSoleSavedPasswordWithBlockedSiteHidesSortButton) {
  PasswordManagerViewController* controller =
      GetPasswordManagerViewController();
  ASSERT_NO_FATAL_FAILURE(EmbedInNavigationController());
  AddSavedFormWithOrigin("https://alpha.com/");
  AddBlockedForm1();
  [controller.tableView layoutIfNeeded];
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(controller));
  const int saved_section = GetSectionIndex(SectionIdentifierSavedPasswords);
  SetEditing(true);
  [controller deleteItemAtIndexPathsForTesting:@[
    [NSIndexPath indexPathForRow:0 inSection:saved_section]
  ]];
  password_manager::SavedPasswordsPresenter* presenter =
      IOSChromePasswordCheckManagerFactory::GetForProfile(
          browser_->GetProfile())
          ->GetSavedPasswordsPresenter();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return presenter->GetAffiliatedGroups().empty(); }));
  EXPECT_FALSE(
      GetAllLoginsSync(&GetTestStore()).contains("https://alpha.com/"));
  SetEditing(false);
  TableViewModel* model = controller.tableViewModel;
  EXPECT_FALSE(
      [model hasSectionForSectionIdentifier:SectionIdentifierSavedPasswords]);
  EXPECT_TRUE([model hasSectionForSectionIdentifier:SectionIdentifierBlocked]);
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(
      controller, /*allows_add_password=*/true, /*expect_sort_button=*/false));
  AddSavedFormWithOrigin("https://bravo.com/");
  ASSERT_NO_FATAL_FAILURE(ExpectSortAndFilterChrome(controller));
}

// Tests initial delivery (`!didReceivePasswords`) sorts ascending with button.
TEST_F(PasswordManagerViewControllerSortAndFilterTest,
       SortsInitialPasswordsOnFirstDelivery) {
  PasswordManagerViewController* controller =
      [[PasswordManagerViewController alloc] initWithShouldOpenInSearchMode:NO];
  UINavigationController* navigation_controller =
      [[UINavigationController alloc] initWithRootViewController:controller];
  ASSERT_EQ(navigation_controller.topViewController, controller);
  [controller loadViewIfNeeded];
  ASSERT_FALSE([controller didReceivePasswords]);
  [controller
      setAffiliatedGroups:{CreateAffiliatedGroupForDomain("charlie.com"),
                           CreateAffiliatedGroupForDomain("alpha.com")}
             blockedSites:{}];
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return [controller didReceivePasswords];
      }));
  ASSERT_NO_FATAL_FAILURE(
      ExpectSavedPasswordTitles(controller, {@"alpha.com", @"charlie.com"}));
  ASSERT_NO_FATAL_FAILURE(
      ExpectSortAndFilterChrome(controller, /*allows_add_password=*/false));
}

}  // namespace

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safari_data_import/coordinator/safari_data_import_import_mediator.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <string_view>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/functional/bind.h"
#import "base/test/ios/wait_util.h"
#import "components/affiliations/core/browser/fake_affiliation_service.h"
#import "components/autofill/core/browser/data_manager/personal_data_manager.h"
#import "components/keyed_service/core/service_access_type.h"
#import "components/password_manager/core/browser/password_manager_test_utils.h"
#import "components/password_manager/core/browser/password_store/test_password_store.h"
#import "components/password_manager/core/browser/ui/saved_passwords_presenter.h"
#import "ios/chrome/browser/affiliations/model/ios_chrome_affiliation_service_factory.h"
#import "ios/chrome/browser/autofill/model/personal_data_manager_factory.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_model_factory.h"
#import "ios/chrome/browser/data_import/ui/data_import_import_stage_transition_handler.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/reading_list/model/reading_list_model_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/webdata_services/model/web_data_service_factory.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/testing/scoped_block_swizzler.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

// Fake stage transition handler recording the resets requested by the mediator.
@interface FakeSafariDataImportStageTransitionHandler
    : NSObject <DataImportImportStageTransitionHandler>

// Number of times a reset to the initial import stage was requested.
@property(nonatomic, assign) NSUInteger resetCount;

// Reason given for the last reset. Only meaningful if `resetCount` is not 0.
@property(nonatomic, assign) DataImportResetReason lastResetReason;

@end

@implementation FakeSafariDataImportStageTransitionHandler

- (void)transitionToNextImportStage {
}

- (void)resetToInitialImportStage:(DataImportResetReason)reason {
  self.resetCount++;
  self.lastResetReason = reason;
}

@end

// Test fixture for `SafariDataImportImportMediator`.
class SafariDataImportImportMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());

    // The files used by the tests are not security-scoped. Report that access
    // to them is granted, as it is for a file selected in the file picker.
    url_access_swizzler_ = std::make_unique<ScopedBlockSwizzler>(
        [NSURL class], @selector(startAccessingSecurityScopedResource),
        ^BOOL(NSURL* url) {
          return YES;
        });

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IOSChromeAffiliationServiceFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<affiliations::FakeAffiliationService>));
    builder.AddTestingFactory(
        IOSChromeProfilePasswordStoreFactory::GetInstance(),
        base::BindOnce(&password_manager::BuildPasswordStore<
                       password_manager::TestPasswordStore>));
    builder.AddTestingFactory(ios::BookmarkModelFactory::GetInstance(),
                              ios::BookmarkModelFactory::GetDefaultFactory());
    builder.AddTestingFactory(ios::HistoryServiceFactory::GetInstance(),
                              ios::HistoryServiceFactory::GetDefaultFactory());
    // The `PersonalDataManager` owning the payments data manager needs the
    // `WebDataService`, which a `TestProfileIOS` does not create by default.
    builder.AddTestingFactory(ios::WebDataServiceFactory::GetInstance(),
                              ios::WebDataServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IOSChromeFaviconLoaderFactory::GetInstance(),
        IOSChromeFaviconLoaderFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();

    ProfileIOS* profile = profile_.get();
    auto saved_passwords_presenter =
        std::make_unique<password_manager::SavedPasswordsPresenter>(
            IOSChromeAffiliationServiceFactory::GetForProfile(profile),
            IOSChromeProfilePasswordStoreFactory::GetForProfile(
                profile, ServiceAccessType::EXPLICIT_ACCESS),
            /*account_store=*/nullptr);
    handler_ = [[FakeSafariDataImportStageTransitionHandler alloc] init];
    mediator_ = [[SafariDataImportImportMediator alloc]
        initWithSavedPasswordsPresenter:std::move(saved_passwords_presenter)
                    paymentsDataManager:&autofill::PersonalDataManagerFactory::
                                             GetForProfile(profile)
                                                 ->payments_data_manager()
                         historyService:ios::HistoryServiceFactory::
                                            GetForProfile(profile)
                          bookmarkModel:ios::BookmarkModelFactory::
                                            GetForProfile(profile)
                       readingListModel:ReadingListModelFactory::GetForProfile(
                                            profile)
                            syncService:nullptr
                            prefService:profile->GetPrefs()
                             localState:GetApplicationContext()->GetLocalState()
                          faviconLoader:IOSChromeFaviconLoaderFactory::
                                            GetForProfile(profile)];
    mediator_.importStageTransitionHandler = handler_;
  }

  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    PlatformTest::TearDown();
  }

  // Returns a new file picker. Each one stands for a separate presentation of
  // the file picker to the user.
  UIDocumentPickerViewController* CreateFilePicker() {
    return OCMClassMock([UIDocumentPickerViewController class]);
  }

  // Creates a file named `name` that is not a valid archive of Safari data, and
  // returns its URL.
  NSURL* CreateInvalidArchive(std::string_view name) {
    base::FilePath path = temp_dir_.GetPath().AppendASCII(name);
    EXPECT_TRUE(base::WriteFile(path, "not an archive"));
    return base::apple::FilePathToNSURL(path);
  }

  // Waits until `count` resets to the initial import stage were requested.
  // Returns whether that happened before timing out. The message loop runs
  // while waiting, as the importer reports its outcome through posted tasks.
  [[nodiscard]] bool WaitForResetCount(NSUInteger count) {
    FakeSafariDataImportStageTransitionHandler* handler = handler_;
    return base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForActionTimeout, /*run_message_loop=*/true, ^{
          return handler.resetCount == count;
        });
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<ScopedBlockSwizzler> url_access_swizzler_;
  std::unique_ptr<TestProfileIOS> profile_;
  FakeSafariDataImportStageTransitionHandler* handler_;
  SafariDataImportImportMediator* mediator_;
};

// Tests that a cancellation reported by a file picker in which a file was
// already selected is ignored, as that file is being imported.
TEST_F(SafariDataImportImportMediatorTest,
       CancellationAfterSelectionIsIgnored) {
  UIDocumentPickerViewController* file_picker = CreateFilePicker();
  [mediator_ documentPicker:file_picker
      didPickDocumentsAtURLs:@[ CreateInvalidArchive("archive.zip") ]];
  ASSERT_NSEQ(mediator_.filename, @"archive.zip");

  [mediator_ documentPickerWasCancelled:file_picker];

  EXPECT_EQ(handler_.resetCount, 0u);
  EXPECT_NSEQ(mediator_.filename, @"archive.zip");
}

// Tests that a selection reported by a file picker that was already cancelled
// is ignored, as the import stage was reset.
TEST_F(SafariDataImportImportMediatorTest,
       SelectionAfterCancellationIsIgnored) {
  UIDocumentPickerViewController* file_picker = CreateFilePicker();
  [mediator_ documentPickerWasCancelled:file_picker];
  ASSERT_EQ(handler_.resetCount, 1u);
  EXPECT_EQ(handler_.lastResetReason, DataImportResetReason::kUserInitiated);

  [mediator_ documentPicker:file_picker
      didPickDocumentsAtURLs:@[ CreateInvalidArchive("archive.zip") ]];

  EXPECT_EQ(mediator_.filename, nil);
  EXPECT_EQ(handler_.resetCount, 1u);
}

// Tests that a file picker whose outcome was handled stays ignored once another
// file picker is used, so that it cannot reset the import of the file selected
// in the newer one.
TEST_F(SafariDataImportImportMediatorTest, EarlierFilePickerStaysIgnored) {
  UIDocumentPickerViewController* first_file_picker = CreateFilePicker();
  UIDocumentPickerViewController* second_file_picker = CreateFilePicker();
  [mediator_ documentPickerWasCancelled:first_file_picker];
  [mediator_ documentPicker:second_file_picker
      didPickDocumentsAtURLs:@[ CreateInvalidArchive("archive.zip") ]];
  ASSERT_EQ(handler_.resetCount, 1u);
  ASSERT_NSEQ(mediator_.filename, @"archive.zip");

  [mediator_ documentPickerWasCancelled:first_file_picker];
  [mediator_ documentPickerWasCancelled:second_file_picker];

  EXPECT_EQ(handler_.resetCount, 1u);
  EXPECT_NSEQ(mediator_.filename, @"archive.zip");
}

// Tests that every invalid file selected by the user resets the import stage,
// so that the user is not left waiting on a file that cannot be imported.
TEST_F(SafariDataImportImportMediatorTest, EachInvalidFileResetsImportStage) {
  [mediator_ documentPicker:CreateFilePicker()
      didPickDocumentsAtURLs:@[ CreateInvalidArchive("first_archive.zip") ]];
  ASSERT_TRUE(WaitForResetCount(1));
  EXPECT_EQ(handler_.lastResetReason, DataImportResetReason::kNoImportableData);

  [mediator_ documentPicker:CreateFilePicker()
      didPickDocumentsAtURLs:@[ CreateInvalidArchive("second_archive.zip") ]];
  EXPECT_TRUE(WaitForResetCount(2));
  EXPECT_EQ(handler_.lastResetReason, DataImportResetReason::kNoImportableData);
}

// Tests that outcomes reported by a file picker after the mediator is
// disconnected are ignored.
TEST_F(SafariDataImportImportMediatorTest, OutcomeAfterDisconnectIsIgnored) {
  [mediator_ disconnect];

  [mediator_ documentPicker:CreateFilePicker()
      didPickDocumentsAtURLs:@[ CreateInvalidArchive("archive.zip") ]];
  [mediator_ documentPickerWasCancelled:CreateFilePicker()];

  EXPECT_EQ(mediator_.filename, nil);
  EXPECT_EQ(handler_.resetCount, 0u);
}

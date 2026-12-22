// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_mediator.h"

#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "components/image_fetcher/core/cached_image_fetcher.h"
#import "components/image_fetcher/core/image_data_fetcher.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/signin/public/identity_manager/primary_account_mutator.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/drive/model/drive_list.h"
#import "ios/chrome/browser/drive/model/drive_service_factory.h"
#import "ios/chrome/browser/drive/model/test_drive_file_downloader.h"
#import "ios/chrome/browser/drive/model/test_drive_list.h"
#import "ios/chrome/browser/drive/model/test_drive_service.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_collection.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_image_fetcher.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_mediator_delegate.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_metrics_helper.h"
#import "ios/chrome/browser/drive_file_picker/ui/drive_file_picker_constants.h"
#import "ios/chrome/browser/drive_file_picker/ui/drive_file_picker_consumer.h"
#import "ios/chrome/browser/drive_file_picker/ui/drive_file_picker_item.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/drive_file_picker_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/web/model/choose_file/choose_file_tab_helper.h"
#import "ios/chrome/browser/web/model/choose_file/fake_choose_file_controller.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#import "services/network/test/test_url_loader_factory.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

// Fake icon URL to test fetching icons.
constexpr char kFakeIconURL[] = "http://www.example.com/image";

// Mock image fetcher for DriveFilePickerMediatorTest.
class MockDriveFilePickerImageFetcher : public DriveFilePickerImageFetcher {
 public:
  MockDriveFilePickerImageFetcher() : DriveFilePickerImageFetcher(nullptr) {}
  ~MockDriveFilePickerImageFetcher() override = default;

  MOCK_METHOD(void,
              FetchImage,
              (DriveItem item, DriveFilePickerImageFetcherCallback callback),
              (override));
  MOCK_METHOD(BOOL, IsFetchInProgress, (const DriveItem& item), (override));
};

}  // namespace

// Fake delegate for `DriveFilePickerMediator`.
@interface FakeDriveFilePickerMediatorDelegate
    : NSObject <DriveFilePickerMediatorDelegate>

@property(nonatomic, copy) NSString* titleOfBrowsedCollection;
@property(nonatomic, assign) DriveFilePickerCollectionType collectionType;
@property(nonatomic, copy) NSString* folderIdentifier;
@property(nonatomic, assign) DriveFilePickerOptions options;

@property(nonatomic, assign) BOOL fileSelectionSubmitted;
@property(nonatomic, assign) NSUInteger attachmentLimitReachedCount;
@property(nonatomic, assign) BOOL allowDismiss;
@property(nonatomic, assign) NSUInteger allowDismissCallCount;

@end

@implementation FakeDriveFilePickerMediatorDelegate

- (void)browseDriveCollectionWithMediator:
            (DriveFilePickerMediator*)driveFilePickerMediator
                               collection:
                                   (std::unique_ptr<DriveFilePickerCollection>)
                                       collection
                                  options:(DriveFilePickerOptions)options {
  self.titleOfBrowsedCollection = collection->GetTitle();
  self.collectionType = collection->GetType();
  self.folderIdentifier = collection->GetFolderIdentifier();
  self.options = options;
}

- (void)mediatorDidStopFileSelection:(DriveFilePickerMediator*)mediator {
  self.fileSelectionSubmitted = YES;
}

- (void)browseToParentWithMediator:(DriveFilePickerMediator*)mediator {
}

- (void)browseDriveCollectionWithMediator:
            (DriveFilePickerMediator*)driveFilePickerMediator
                         didUpdateOptions:(DriveFilePickerOptions)options {
}

- (void)mediatorDidTapAddAccount:(DriveFilePickerMediator*)mediator {
}

- (void)mediator:(DriveFilePickerMediator*)mediator
    didAllowDismiss:(BOOL)allowDismiss {
  self.allowDismiss = allowDismiss;
  self.allowDismissCallCount++;
}

- (void)mediator:(DriveFilePickerMediator*)mediator
    didPickDriveItems:(const std::vector<DriveItem>&)driveItems {
}

- (void)mediatorDidReachAttachmentLimit:(DriveFilePickerMediator*)mediator {
  self.attachmentLimitReachedCount++;
}

@end

// Fake drive file picker commands for `DriveFilePickerMediator`.
@interface FakeComposeboxMenuDriveFilePickerCommands
    : NSObject <DriveFilePickerCommands>
@property(nonatomic, assign) BOOL hideDriveFilePickerCalled;
@end

@implementation FakeComposeboxMenuDriveFilePickerCommands
- (void)showDriveFilePicker {
}
- (void)hideDriveFilePickerAnimated:(BOOL)animated {
  self.hideDriveFilePickerCalled = YES;
}
- (void)setDriveFilePickerSelectedIdentity:(id<SystemIdentity>)identity {
}
- (void)
    showDriveFilePickerWithResponseHandler:
        (id<DriveFilePickerResponseCommands>)responseHandler
                        baseViewController:(UIViewController*)baseViewController
                        maxAttachmentCount:(NSUInteger)maxAttachmentCount
                         snackbarPresenter:
                             (ComposeboxSnackbarPresenter*)snackbarPresenter {
}
@end

// Fake consumer for `DriveFilePickerMediator`.
@interface FakeDriveFilePickerConsumer : NSObject <DriveFilePickerConsumer>

@property(nonatomic, assign) DriveFileDownloadStatus downloadStatus;
@property(nonatomic, assign) DriveFilePickerSortingCriterion sortingCriterion;
@property(nonatomic, assign) DriveFilePickerSortingDirection sortingDirection;
@property(nonatomic, strong) NSArray<DriveFilePickerItem*>* primaryItems;
@property(nonatomic, strong) NSArray<DriveFilePickerItem*>* secondaryItems;
@property(nonatomic, strong) NSSet<NSString*>* enabledItems;
@property(nonatomic, assign) BOOL allFilesEnabled;
@property(nonatomic, assign) DriveFilePickerFilter filter;
@property(nonatomic, assign) BOOL setFetchedIconCalled;
@property(nonatomic, strong) UIImage* lastFetchedIcon;
@property(nonatomic, strong) NSSet<NSString*>* lastFetchedIconItems;

@end

@implementation FakeDriveFilePickerConsumer

- (instancetype)init {
  self = [super init];
  if (self) {
    _primaryItems = [NSMutableArray array];
    _secondaryItems = [NSMutableArray array];
  }
  return self;
}

- (void)setSelectedUserIdentityEmail:(NSString*)selectedUserIdentityEmail {
}

- (void)setTitle:(NSString*)title {
}

- (void)setRootTitle {
}

- (void)setBackground:(DriveFilePickerBackground)background {
}

- (void)populatePrimaryItems:(NSArray<DriveFilePickerItem*>*)primaryItems
              secondaryItems:(NSArray<DriveFilePickerItem*>*)secondaryItems
                      append:(BOOL)append
            showSearchHeader:(BOOL)showSearchHeader
           nextPageAvailable:(BOOL)nextPageAvailable
                    animated:(BOOL)animated {
  if (append) {
    self.primaryItems =
        [self.primaryItems arrayByAddingObjectsFromArray:primaryItems];
    self.secondaryItems =
        [self.secondaryItems arrayByAddingObjectsFromArray:secondaryItems];
  } else {
    self.primaryItems = primaryItems;
    self.secondaryItems = secondaryItems;
  }
}

- (void)setNextPageAvailable:(BOOL)nextPageAvailable {
}

- (void)setEmailsMenu:(UIMenu*)emailsMenu {
}

- (void)setFetchedIcon:(UIImage*)iconImage
              forItems:(NSSet<NSString*>*)itemIdentifiers
           isThumbnail:(BOOL)isThumbnail {
  self.setFetchedIconCalled = YES;
  self.lastFetchedIcon = iconImage;
  self.lastFetchedIconItems = itemIdentifiers;
}

- (void)setDownloadStatus:(DriveFileDownloadStatus)downloadStatus {
  _downloadStatus = downloadStatus;
}

- (void)setEnabledItems:(NSSet<NSString*>*)identifiers {
  _enabledItems = identifiers;
}

- (void)setAllFilesEnabled:(BOOL)allFilesEnabled {
  _allFilesEnabled = allFilesEnabled;
}

- (void)setFilter:(DriveFilePickerFilter)filter {
  _filter = filter;
}

- (void)setFilterMenuEnabled:(BOOL)enabled {
}

- (void)setSortingCriterion:(DriveFilePickerSortingCriterion)criterion
                  direction:(DriveFilePickerSortingDirection)direction {
  self.sortingCriterion = criterion;
  self.sortingDirection = direction;
}

- (void)setSortingMenuEnabled:(BOOL)enabled {
}

- (void)setSelectedItemIdentifiers:(NSSet<NSString*>*)selectedIdentifiers {
}

- (void)reconfigureItemsWithIdentifiers:(NSArray<NSString*>*)identifiers {
}

- (void)setSearchBarFocused:(BOOL)focused searchText:(NSString*)searchText {
}

- (void)setCancelButtonVisible:(BOOL)visible {
}

- (void)setShouldFetchIcon:(BOOL)shouldFetchIcon
                  forItems:(NSSet<NSString*>*)itemIdentifiers {
}

- (void)showDownloadFailureAlertForFileName:(NSString*)fileName
                                 retryBlock:(ProceduralBlock)retryBlock
                                cancelBlock:(ProceduralBlock)cancelBlock {
}

- (void)setAllowsMultipleSelection:(BOOL)allowsMultipleSelection {
}

- (void)setAccountButtonHidden:(BOOL)hidden {
}

@end

// Test fixture for testing DriveFilePickerMediator class.
class DriveFilePickerMediatorTest : public PlatformTest {
 public:
  DriveFilePickerMediatorTest()
      : shared_factory_(test_url_loader_factory_.GetSafeWeakWrapper()) {}

 protected:
  void SetUp() final {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    auth_service_ = AuthenticationServiceFactory::GetForProfile(profile_.get());
    drive_service_ = drive::DriveServiceFactory::GetForProfile(profile_.get());
    _identityManager = IdentityManagerFactory::GetForProfile(profile_.get());
    _accountManagerService =
        ChromeAccountManagerServiceFactory::GetForProfile(profile_.get());
    auto image_fetcher = std::make_unique<MockDriveFilePickerImageFetcher>();
    image_fetcher_ = image_fetcher.get();
    owned_image_fetcher_ = std::move(image_fetcher);
    images_pending_ = [NSMutableSet set];
    image_cache_ = [[NSCache alloc] init];
    web_state_ = std::make_unique<web::FakeWebState>();
    ChooseFileTabHelper::CreateForWebState(web_state_.get());
    StartChoosingFiles();
    // Start file selection in `web_state_`.
    choose_file_tab_helper_ =
        ChooseFileTabHelper::FromWebState(web_state_.get());
    auto controller = std::make_unique<FakeChooseFileController>(
        ChooseFileEvent::Builder()
            .SetAllowMultipleFiles(false)
            .SetHasSelectedFile(false)
            .SetWebState(web_state_.get())
            .Build());
    choose_file_tab_helper_->StartChoosingFiles(std::move(controller));
    fake_delegate_ = [[FakeDriveFilePickerMediatorDelegate alloc] init];
    fake_consumer_ = [[FakeDriveFilePickerConsumer alloc] init];
    fake_drive_file_picker_handler_ =
        [[FakeComposeboxMenuDriveFilePickerCommands alloc] init];
    std::unique_ptr<TestDriveList> drive_list =
        std::make_unique<TestDriveList>([FakeSystemIdentity fakeIdentity1]);
    drive_list_ = drive_list.get();
    GetTestDriveService()->SetDriveList(std::move(drive_list));
    std::unique_ptr<TestDriveFileDownloader> file_downloader =
        std::make_unique<TestDriveFileDownloader>(
            [FakeSystemIdentity fakeIdentity1]);
    file_downloader_ = file_downloader.get();
    GetTestDriveService()->SetFileDownloader(std::move(file_downloader));
    metrics_helper_ = [[DriveFilePickerMetricsHelper alloc] init];
  }

  // Initializes `mediator_`.
  void InitializeMediator(DriveFilePickerCollectionType collectionType) {
    id<SystemIdentity> identity = [FakeSystemIdentity fakeIdentity1];
    signin::MakePrimaryAccountAvailable(
        _identityManager, base::SysNSStringToUTF8(identity.userEmail),
        signin::ConsentLevel::kSignin);
    std::unique_ptr<DriveFilePickerCollection> collection;
    switch (collectionType) {
      case DriveFilePickerCollectionType::kRoot:
        collection = DriveFilePickerCollection::GetRoot(identity);
        break;
      case DriveFilePickerCollectionType::kFolder:
        collection = DriveFilePickerCollection::GetRoot(identity)->GetFolder(
            @"title", @"id");
        break;
      case DriveFilePickerCollectionType::kSharedDrives:
        collection =
            DriveFilePickerCollection::GetRoot(identity)->GetSharedDrives();
        break;
      case DriveFilePickerCollectionType::kStarred:
        collection = DriveFilePickerCollection::GetRoot(identity)->GetStarred();
        break;
      case DriveFilePickerCollectionType::kRecent:
        collection = DriveFilePickerCollection::GetRoot(identity)->GetRecent();
        break;
      case DriveFilePickerCollectionType::kSharedWithMe:
        collection =
            DriveFilePickerCollection::GetRoot(identity)->GetSharedWithMe();
        break;
    }
    mediator_ = [[DriveFilePickerMediator alloc]
             initWithWebState:web_state_.get()
                      options:DriveFilePickerOptions::Default()
                       isRoot:YES
                forComposebox:NO
              identityManager:_identityManager
        authenticationService:auth_service_];
    mediator_.delegate = fake_delegate_;
    mediator_.driveService = drive_service_;
    mediator_.accountManagerService = _accountManagerService;
    mediator_.driveFilePickerHandler = fake_drive_file_picker_handler_;
    [mediator_ setCollection:std::move(collection)];
    mediator_.imageFetcher = image_fetcher_;
    mediator_.metricsHelper = metrics_helper_;
    mediator_.consumer = fake_consumer_;
    if (drive_list_->IsExecutingQuery()) {
      drive_list_->SetListItemsCompletionQuitClosure(
          task_environment_.QuitClosure());
      task_environment_.RunUntilQuit();
    }
  }

  // Starts file selection in the WebState.
  void StartChoosingFiles() {
    ChooseFileTabHelper* tab_helper =
        ChooseFileTabHelper::FromWebState(web_state_.get());
    auto controller = std::make_unique<FakeChooseFileController>(
        ChooseFileEvent::Builder()
            .SetAllowMultipleFiles(false)
            .SetHasSelectedFile(false)
            .SetWebState(web_state_.get())
            .Build());
    tab_helper->StartChoosingFiles(std::move(controller));
  }

  // Returns the testing Drive service.
  drive::TestDriveService* GetTestDriveService() {
    return static_cast<drive::TestDriveService*>(
        drive::DriveServiceFactory::GetForProfile(profile_.get()));
  }

  void TearDown() final {
    choose_file_tab_helper_ = nullptr;
    drive_service_ = nullptr;
    _identityManager = nullptr;
    _accountManagerService = nullptr;
    auth_service_ = nullptr;
    drive_list_ = nullptr;
    file_downloader_ = nullptr;
    image_fetcher_ = nullptr;
    [mediator_ disconnect];
    mediator_ = nil;
    browser_ = nullptr;
    PlatformTest::TearDown();
  }

  using TaskEnvironment = web::WebTaskEnvironment;
  TaskEnvironment task_environment_{TaskEnvironment::MainThreadType::IO,
                                    TaskEnvironment::TimeSource::MOCK_TIME};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  NSMutableSet<NSString*>* images_pending_;
  NSCache<NSString*, UIImage*>* image_cache_;
  DriveFilePickerMediator* mediator_;
  std::unique_ptr<web::FakeWebState> web_state_;
  raw_ptr<ChooseFileTabHelper> choose_file_tab_helper_;
  raw_ptr<drive::DriveService> drive_service_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<signin::IdentityManager> _identityManager;
  raw_ptr<ChromeAccountManagerService> _accountManagerService;
  raw_ptr<AuthenticationService> auth_service_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory> shared_factory_;
  raw_ptr<MockDriveFilePickerImageFetcher> image_fetcher_ = nullptr;
  std::unique_ptr<DriveFilePickerImageFetcher> owned_image_fetcher_;
  FakeDriveFilePickerMediatorDelegate* fake_delegate_;
  FakeDriveFilePickerConsumer* fake_consumer_;
  FakeComposeboxMenuDriveFilePickerCommands* fake_drive_file_picker_handler_;
  raw_ptr<TestDriveList> drive_list_;
  raw_ptr<TestDriveFileDownloader> file_downloader_;
  DriveFilePickerMetricsHelper* metrics_helper_;
};

// Tests that disconnecting the root mediator stops the file selection.
TEST_F(DriveFilePickerMediatorTest, StopsChoosingFiles) {
  InitializeMediator(DriveFilePickerCollectionType::kRoot);
  EXPECT_TRUE(choose_file_tab_helper_->IsChoosingFiles());
  // Disconnect the mediator.
  drive_list_ = nullptr;
  file_downloader_ = nullptr;
  [mediator_ disconnect];
  mediator_ = nil;
  EXPECT_FALSE(choose_file_tab_helper_->IsChoosingFiles());
}

// Tests that becoming active re-notifies the delegate that dismissal is
// allowed when no files are selected.
TEST_F(DriveFilePickerMediatorTest, SetActiveNotifiesAllowDismiss) {
  InitializeMediator(DriveFilePickerCollectionType::kRoot);
  fake_delegate_.allowDismiss = NO;
  fake_delegate_.allowDismissCallCount = 0;

  [mediator_ setActive:YES];
  EXPECT_TRUE(fake_delegate_.allowDismiss);
  EXPECT_EQ(1u, fake_delegate_.allowDismissCallCount);

  fake_delegate_.allowDismiss = NO;
  [mediator_ setActive:NO];
  EXPECT_EQ(1u, fake_delegate_.allowDismissCallCount);

  [mediator_ setActive:YES];
  EXPECT_TRUE(fake_delegate_.allowDismiss);
  EXPECT_EQ(2u, fake_delegate_.allowDismissCallCount);
}

// Tests that selecting a collection Drive item browses this collection.
TEST_F(DriveFilePickerMediatorTest, SelectCollectionItemBrowsesCollection) {
  InitializeMediator(DriveFilePickerCollectionType::kRoot);
  // The "My Drive" item opens the "My Drive" collection.
  DriveFilePickerItem* myDriveFilePickerItem =
      [DriveFilePickerItem myDriveItem];
  [mediator_ selectOrDeselectDriveItem:myDriveFilePickerItem.identifier];
  EXPECT_EQ(DriveFilePickerCollectionType::kFolder,
            fake_delegate_.collectionType);
  EXPECT_NSEQ(@"root", fake_delegate_.folderIdentifier);
  // The "Starred" item opens the "Starred" collection.
  DriveFilePickerItem* starredItemIdentifier =
      [DriveFilePickerItem starredItem];
  [mediator_ selectOrDeselectDriveItem:starredItemIdentifier.identifier];
  EXPECT_EQ(DriveFilePickerCollectionType::kStarred,
            fake_delegate_.collectionType);
  EXPECT_NSEQ(nil, fake_delegate_.folderIdentifier);
  // The "Recent" item opens the "Recent" collection.
  DriveFilePickerItem* recentItemIdentifier = [DriveFilePickerItem recentItem];
  [mediator_ selectOrDeselectDriveItem:recentItemIdentifier.identifier];
  EXPECT_EQ(DriveFilePickerCollectionType::kRecent,
            fake_delegate_.collectionType);
  EXPECT_NSEQ(nil, fake_delegate_.folderIdentifier);
  // The "Shared with me" item opens the "Shared with me" collection.
  DriveFilePickerItem* sharedWithMeItemIdentifier =
      [DriveFilePickerItem sharedWithMeItem];
  [mediator_ selectOrDeselectDriveItem:sharedWithMeItemIdentifier.identifier];
  EXPECT_EQ(DriveFilePickerCollectionType::kSharedWithMe,
            fake_delegate_.collectionType);
  EXPECT_NSEQ(nil, fake_delegate_.folderIdentifier);

  // Items in a given folder have 'folder_identifier' equal to that folder's
  // identifier.
  // Set up Drive list to return a folder to browse into.
  DriveItem folder_to_browse;
  folder_to_browse.is_folder = true;
  folder_to_browse.can_download = false;
  folder_to_browse.identifier = @"fake_folder_identifier";
  folder_to_browse.name = @"Fake Folder";
  DriveListResult fake_result;
  fake_result.items = {folder_to_browse};
  drive_list_->SetDriveListResult(fake_result);
  // Fetch items.
  drive_list_->SetListItemsCompletionQuitClosure(
      task_environment_.QuitClosure());
  // Simulating starting a search so items are fetched.
  [mediator_ setSearchBarFocused:YES];
  task_environment_.RunUntilQuit();
  // Test items have been forwarded to the consumer.
  EXPECT_NE(nil, fake_consumer_.primaryItems);
  EXPECT_EQ(1U, fake_consumer_.primaryItems.count);
  EXPECT_NSEQ(folder_to_browse.identifier,
              fake_consumer_.primaryItems[0].identifier);
  // Select the folder.
  [mediator_ selectOrDeselectDriveItem:folder_to_browse.identifier];
  EXPECT_EQ(DriveFilePickerCollectionType::kFolder,
            fake_delegate_.collectionType);
  EXPECT_NSEQ(folder_to_browse.identifier, fake_delegate_.folderIdentifier);
}

// Tests that leaving search at root cancels any pending query and does not
// forward stale items to the consumer or trigger a crash.
TEST_F(DriveFilePickerMediatorTest, LeavingSearchAtRootCancelsQuery) {
  InitializeMediator(DriveFilePickerCollectionType::kRoot);

  DriveItem drive_item;
  drive_item.identifier = @"item_id";
  drive_item.name = @"item_name";
  drive_item.is_folder = NO;
  drive_item.can_download = YES;
  DriveListResult fake_result;
  fake_result.items = {drive_item};
  drive_list_->SetDriveListResult(fake_result);

  // Focus search bar to initiate search query at root.
  [mediator_ setSearchBarFocused:YES];
  EXPECT_TRUE(drive_list_->IsExecutingQuery());

  // Immediately dismiss search before query returns.
  [mediator_ setSearchBarFocused:NO];
  EXPECT_FALSE(drive_list_->IsExecutingQuery());

  // Fast forward mock time to allow any posted callbacks to execute.
  task_environment_.FastForwardBy(base::Days(1));

  // Ensure consumer has root collection items rather than Drive items.
  EXPECT_NE(nil, fake_consumer_.primaryItems);
  for (DriveFilePickerItem* item in fake_consumer_.primaryItems) {
    EXPECT_NE(DriveItemType::kFile, item.type);
  }
}

// Tests that setting the sorting criteria and direction updates the consumer
// and fetches new items, unless they have not changed.
TEST_F(DriveFilePickerMediatorTest, SelectSortingCriteria) {
  base::HistogramTester histogram_tester;
  InitializeMediator(DriveFilePickerCollectionType::kFolder);
  // Setting to the same criteria and direction should not fetch new items.
  [mediator_ setSortingCriterion:DriveFilePickerSortingCriterion::kName
                       direction:DriveFilePickerSortingDirection::kAscending];
  EXPECT_EQ(DriveFilePickerSortingCriterion::kName,
            fake_consumer_.sortingCriterion);
  EXPECT_EQ(DriveFilePickerSortingDirection::kAscending,
            fake_consumer_.sortingDirection);
  EXPECT_FALSE(drive_list_->IsExecutingQuery());
  [mediator_
      setSortingCriterion:DriveFilePickerSortingCriterion::kModificationTime
                direction:DriveFilePickerSortingDirection::kDescending];

  // The expected bucket is `kModifiedTimeDescending` which corresponds to 5th
  // bucket of `IOS.FilePicker.Drive.Sorting` histogram.
  histogram_tester.ExpectBucketCount("IOS.FilePicker.Drive.Sorting", 5, 1);
  histogram_tester.ExpectTotalCount("IOS.FilePicker.Drive.Sorting", 1);
  // Changing either criteria or direction should update consumer and fetch
  // new items.
  EXPECT_EQ(DriveFilePickerSortingCriterion::kModificationTime,
            fake_consumer_.sortingCriterion);
  EXPECT_EQ(DriveFilePickerSortingDirection::kDescending,
            fake_consumer_.sortingDirection);
  EXPECT_TRUE(drive_list_->IsExecutingQuery());
}

// Tests that selecting a file and submitting the selection works as expected.
TEST_F(DriveFilePickerMediatorTest, SubmitFileSelection) {
  base::HistogramTester histogram_tester;
  InitializeMediator(DriveFilePickerCollectionType::kFolder);
  // Set up Drive list to return a downloadable file.
  DriveItem file_to_select;
  file_to_select.is_folder = false;
  file_to_select.can_download = true;
  file_to_select.identifier = [[NSUUID UUID] UUIDString];
  file_to_select.name = @"Fake File";
  DriveListResult fake_result;
  fake_result.items = {file_to_select};
  drive_list_->SetDriveListResult(fake_result);

  // Fetch items.
  drive_list_->SetListItemsCompletionQuitClosure(
      task_environment_.QuitClosure());
  [mediator_ loadFirstPage];
  task_environment_.RunUntilQuit();
  EXPECT_NE(nil, fake_consumer_.primaryItems);
  EXPECT_EQ(1U, fake_consumer_.primaryItems.count);
  EXPECT_NSEQ(file_to_select.identifier,
              fake_consumer_.primaryItems[0].identifier);

  // Download the file.
  file_downloader_->SetDownloadFileCompletionQuitClosure(
      task_environment_.QuitClosure());
  EXPECT_EQ(DriveFileDownloadStatus::kNotStarted,
            fake_consumer_.downloadStatus);
  [mediator_
      selectOrDeselectDriveItem:fake_consumer_.primaryItems[0].identifier];
  EXPECT_EQ(DriveFileDownloadStatus::kInProgress,
            fake_consumer_.downloadStatus);
  task_environment_.RunUntilQuit();
  EXPECT_EQ(DriveFileDownloadStatus::kSuccess, fake_consumer_.downloadStatus);
  EXPECT_FALSE(fake_delegate_.fileSelectionSubmitted);
  [mediator_ submitFileSelection];
  EXPECT_TRUE(fake_delegate_.fileSelectionSubmitted);
  [metrics_helper_ reportOutcomeMetrics];

  // The expected bucket is `kSubmittedFromMyDrive` which corresponds to 8th
  // bucket `IOS.FilePicker.Drive.Outcome` histogram.
  histogram_tester.ExpectBucketCount("IOS.FilePicker.Drive.Outcome", 8, 1);
  histogram_tester.ExpectTotalCount("IOS.FilePicker.Drive.Outcome", 1);
}

// Tests that using the mutator interface to fetch an icon invokes the image
// fetcher.
TEST_F(DriveFilePickerMediatorTest, FetchIcon) {
  InitializeMediator(DriveFilePickerCollectionType::kFolder);
  // Set up Drive list to return a folder with an icon link.
  DriveItem folder;
  folder.is_folder = true;
  folder.identifier = [[NSUUID UUID] UUIDString];
  folder.name = @"Fake Folder";
  folder.icon_link = @(kFakeIconURL);
  DriveListResult fake_result;
  fake_result.items = {folder};
  drive_list_->SetDriveListResult(fake_result);

  // Fetch items.
  drive_list_->SetListItemsCompletionQuitClosure(
      task_environment_.QuitClosure());
  [mediator_ loadFirstPage];
  task_environment_.RunUntilQuit();

  // Fetch an icon for the folder, test that the image fetcher was invoked.
  EXPECT_CALL(*image_fetcher_, IsFetchInProgress(testing::_))
      .WillRepeatedly(testing::Return(NO));
  EXPECT_CALL(*image_fetcher_, FetchImage(testing::_, testing::_));

  [mediator_ fetchIconForDriveItem:folder.identifier];
}

// Tests that when an icon is successfully fetched, the mediator passes the
// non-nil image to the consumer.
TEST_F(DriveFilePickerMediatorTest, FetchIconSuccess) {
  InitializeMediator(DriveFilePickerCollectionType::kFolder);
  // Set up Drive list to return a folder with an icon link.
  DriveItem folder;
  folder.is_folder = true;
  folder.identifier = [[NSUUID UUID] UUIDString];
  folder.name = @"Fake Folder";
  folder.icon_link = @(kFakeIconURL);
  DriveListResult fake_result;
  fake_result.items = {folder};
  drive_list_->SetDriveListResult(fake_result);

  // Fetch items.
  drive_list_->SetListItemsCompletionQuitClosure(
      task_environment_.QuitClosure());
  [mediator_ loadFirstPage];
  task_environment_.RunUntilQuit();

  // Configure image fetcher mock to invoke callback with a non-nil image.
  UIImage* test_image = [[UIImage alloc] init];
  EXPECT_CALL(*image_fetcher_, IsFetchInProgress(testing::_))
      .WillRepeatedly(testing::Return(NO));
  EXPECT_CALL(*image_fetcher_, FetchImage(testing::_, testing::_))
      .WillOnce([test_image](DriveItem item,
                             DriveFilePickerImageFetcherCallback callback) {
        std::move(callback).Run(std::move(item), test_image);
      });

  [mediator_ fetchIconForDriveItem:folder.identifier];

  // Verify setFetchedIcon was called on the consumer with the non-nil image.
  EXPECT_TRUE(fake_consumer_.setFetchedIconCalled);
  EXPECT_NSEQ(test_image, fake_consumer_.lastFetchedIcon);
  EXPECT_TRUE(
      [fake_consumer_.lastFetchedIconItems containsObject:folder.identifier]);
}

// Tests that when fetching an icon fails (e.g. nil fetchedIcon), the mediator
// does not pass a nil image to the consumer.
TEST_F(DriveFilePickerMediatorTest, FetchIconFailure) {
  InitializeMediator(DriveFilePickerCollectionType::kFolder);
  // Set up Drive list to return a folder with an icon link.
  DriveItem folder;
  folder.is_folder = true;
  folder.identifier = [[NSUUID UUID] UUIDString];
  folder.name = @"Fake Folder";
  folder.icon_link = @(kFakeIconURL);
  DriveListResult fake_result;
  fake_result.items = {folder};
  drive_list_->SetDriveListResult(fake_result);

  // Fetch items.
  drive_list_->SetListItemsCompletionQuitClosure(
      task_environment_.QuitClosure());
  [mediator_ loadFirstPage];
  task_environment_.RunUntilQuit();

  // Configure image fetcher mock to invoke callback with nil (fetch failure).
  EXPECT_CALL(*image_fetcher_, IsFetchInProgress(testing::_))
      .WillRepeatedly(testing::Return(NO));
  EXPECT_CALL(*image_fetcher_, FetchImage(testing::_, testing::_))
      .WillOnce(
          [](DriveItem item, DriveFilePickerImageFetcherCallback callback) {
            std::move(callback).Run(std::move(item), nil);
          });

  [mediator_ fetchIconForDriveItem:folder.identifier];

  // Verify setFetchedIcon was not called on the consumer.
  EXPECT_FALSE(fake_consumer_.setFetchedIconCalled);
}

// Tests that setting the filter updates the consumer and fetches new items,
// unless setting the an already applied filter.
TEST_F(DriveFilePickerMediatorTest, SelectFilter) {
  base::HistogramTester histogram_tester;
  InitializeMediator(DriveFilePickerCollectionType::kFolder);
  // Setting to the same filter not fetch new items.
  [mediator_ setFilter:DriveFilePickerFilter::kShowAllFiles];
  EXPECT_EQ(DriveFilePickerSortingCriterion::kName,
            fake_consumer_.sortingCriterion);
  EXPECT_EQ(DriveFilePickerFilter::kShowAllFiles, fake_consumer_.filter);
  EXPECT_FALSE(drive_list_->IsExecutingQuery());
  [mediator_ setFilter:DriveFilePickerFilter::kOnlyShowPDFs];

  // The expected bucket is `kPDFs` which corresponds to 4th  bucket of
  // `IOS.FilePicker.Drive.Filter` histogram.
  histogram_tester.ExpectBucketCount("IOS.FilePicker.Drive.Filter", 4, 1);
  histogram_tester.ExpectTotalCount("IOS.FilePicker.Drive.Filter", 1);

  // Changing the filter should update the consumer and fetch new items.
  EXPECT_EQ(DriveFilePickerFilter::kOnlyShowPDFs, fake_consumer_.filter);
  EXPECT_TRUE(drive_list_->IsExecutingQuery());
}

// Tests that signing out closes the file picker.
TEST_F(DriveFilePickerMediatorTest, SignoutClosesFilePicker) {
  InitializeMediator(DriveFilePickerCollectionType::kFolder);
  EXPECT_FALSE(fake_drive_file_picker_handler_.hideDriveFilePickerCalled);

  // Sign out.
  signin::ClearPrimaryAccount(_identityManager);

  EXPECT_TRUE(fake_drive_file_picker_handler_.hideDriveFilePickerCalled);
}

// Tests that disabling sign-in closes the file picker.
TEST_F(DriveFilePickerMediatorTest, SigninDisabledClosesFilePicker) {
  InitializeMediator(DriveFilePickerCollectionType::kFolder);
  EXPECT_FALSE(fake_drive_file_picker_handler_.hideDriveFilePickerCalled);

  // Disable sign-in.
  GetApplicationContext()->GetLocalState()->SetBoolean(
      prefs::kSigninAllowedOnDevice, false);
  EXPECT_TRUE(fake_drive_file_picker_handler_.hideDriveFilePickerCalled);
}

// Tests that when presented for Composebox, attachment limit is enforced and
// disabled state is communicated.
TEST_F(DriveFilePickerMediatorTest, ComposeboxSelectionLimitEnforced) {
  id<SystemIdentity> identity = [FakeSystemIdentity fakeIdentity1];
  signin::MakePrimaryAccountAvailable(
      _identityManager, base::SysNSStringToUTF8(identity.userEmail),
      signin::ConsentLevel::kSignin);
  std::unique_ptr<DriveFilePickerCollection> collection =
      DriveFilePickerCollection::GetRoot(identity)->GetFolder(@"title", @"id");

  mediator_ = [[DriveFilePickerMediator alloc]
           initWithWebState:web_state_.get()
                    options:DriveFilePickerOptions::Default()
                     isRoot:NO
              forComposebox:YES
            identityManager:_identityManager
      authenticationService:auth_service_];
  mediator_.delegate = fake_delegate_;
  mediator_.driveService = drive_service_;
  mediator_.accountManagerService = _accountManagerService;
  mediator_.driveFilePickerHandler = fake_drive_file_picker_handler_;
  [mediator_ setCollection:std::move(collection)];
  mediator_.imageFetcher = image_fetcher_;
  mediator_.consumer = fake_consumer_;
  mediator_.maxAttachmentCount = 2;

  DriveItem file1;
  file1.identifier = @"file_1";
  file1.can_download = YES;
  file1.mime_type = @"image/png";

  DriveItem file2;
  file2.identifier = @"file_2";
  file2.can_download = YES;
  file2.mime_type = @"image/png";

  DriveItem file3;
  file3.identifier = @"file_3";
  file3.can_download = YES;
  file3.mime_type = @"image/png";

  DriveItem folder;
  folder.identifier = @"folder_1";
  folder.is_folder = YES;

  DriveListResult fake_result;
  fake_result.items = {file1, file2, file3, folder};
  drive_list_->SetDriveListResult(fake_result);
  drive_list_->SetListItemsCompletionQuitClosure(
      task_environment_.QuitClosure());
  [mediator_ loadFirstPage];
  task_environment_.RunUntilQuit();

  // Select file 1.
  [mediator_ selectOrDeselectDriveItem:file1.identifier];
  EXPECT_EQ(0u, fake_delegate_.attachmentLimitReachedCount);

  // Select file 2. Limit (2) is reached.
  [mediator_ selectOrDeselectDriveItem:file2.identifier];
  EXPECT_EQ(1u, fake_delegate_.attachmentLimitReachedCount);
  EXPECT_FALSE(fake_consumer_.allFilesEnabled);
  EXPECT_TRUE([fake_consumer_.enabledItems containsObject:file1.identifier]);
  EXPECT_TRUE([fake_consumer_.enabledItems containsObject:file2.identifier]);
  EXPECT_TRUE([fake_consumer_.enabledItems containsObject:folder.identifier]);
  EXPECT_FALSE([fake_consumer_.enabledItems containsObject:file3.identifier]);

  // Attempting to select file 3 is blocked and notifies delegate.
  [mediator_ selectOrDeselectDriveItem:file3.identifier];
  EXPECT_EQ(2u, fake_delegate_.attachmentLimitReachedCount);

  // Tapping a disabled item directly notifies delegate.
  [mediator_ didTapDisabledDriveItem:file3.identifier];
  EXPECT_EQ(3u, fake_delegate_.attachmentLimitReachedCount);

  // Deselecting file 2 opens up capacity again.
  [mediator_ selectOrDeselectDriveItem:file2.identifier];
  EXPECT_TRUE(fake_consumer_.allFilesEnabled);
  EXPECT_TRUE([fake_consumer_.enabledItems containsObject:file3.identifier]);
}

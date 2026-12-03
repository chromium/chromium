// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safari_data_import/coordinator/safari_data_import_import_mediator.h"

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/functional/callback_helpers.h"
#import "base/ios/block_types.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/bind_post_task.h"
#import "base/task/sequenced_task_runner.h"
#import "components/application_locale_storage/application_locale_storage.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/sync/service/sync_service.h"
#import "components/user_data_importer/ios/ios_bookmark_parser.h"
#import "components/user_data_importer/utility/safari_data_importer.h"
#import "ios/chrome/browser/data_import/public/credential_import_item.h"
#import "ios/chrome/browser/data_import/public/credential_import_item_favicon_data_source.h"
#import "ios/chrome/browser/data_import/public/import_data_item.h"
#import "ios/chrome/browser/data_import/public/import_data_item_consumer.h"
#import "ios/chrome/browser/data_import/public/password_import_item.h"
#import "ios/chrome/browser/data_import/ui/data_import_import_stage_transition_handler.h"
#import "ios/chrome/browser/favicon/model/favicon_loader.h"
#import "ios/chrome/browser/ntp/model/set_up_list_item_type.h"
#import "ios/chrome/browser/ntp/model/set_up_list_prefs.h"
#import "ios/chrome/browser/safari_data_import/model/ios_safari_data_import_client.h"
#import "ios/chrome/browser/safari_data_import/public/safari_data_import_stage.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/ui/util/url_with_title.h"
#import "ios/chrome/common/ui/favicon/favicon_attributes.h"
#import "ui/gfx/favicon_size.h"
#import "url/gurl.h"

@interface SafariDataImportImportMediator () <
    CredentialImportItemFaviconDataSource>

@end

@implementation SafariDataImportImportMediator {
  /// The importer instance and the client.
  std::unique_ptr<user_data_importer::SafariDataImporter> _importer;
  std::unique_ptr<IOSSafariDataImportClient> _importClient;
  /// If `YES`, the import client is configured; otherwise it needs to be
  /// configured.
  BOOL _importClientReady;
  /// Favicon loader for password items.
  raw_ptr<FaviconLoader> _faviconLoader;
  /// The `SavedPasswordsPresenter` instance being used by the imported. Needs
  /// to be kept alive in the duration of the importer.
  std::unique_ptr<password_manager::SavedPasswordsPresenter>
      _savedPasswordsPresenter;
  /// Whether the mediator is disconnected.
  BOOL _disconnected;
  /// The URL of the file being imported, which requires security-scoped access.
  NSURL* _currentSecurityScopedURL;
  /// The file pickers whose outcome was already handled. A picker runs out of
  /// process and may report more than one outcome for a single presentation
  /// (e.g. a selection followed by a cancellation); only the first one counts.
  /// They are held weakly so that a dismissed picker is not kept alive.
  NSHashTable<UIDocumentPickerViewController*>* _handledFilePickers;
  // Local State prefs.
  raw_ptr<PrefService> _localState;
}

- (instancetype)
    initWithSavedPasswordsPresenter:
        (std::unique_ptr<password_manager::SavedPasswordsPresenter>)
            savedPasswordsPresenter
                paymentsDataManager:
                    (autofill::PaymentsDataManager*)paymentsDataManager
                     historyService:(history::HistoryService*)historyService
                      bookmarkModel:(bookmarks::BookmarkModel*)bookmarkModel
                   readingListModel:(ReadingListModel*)readingListModel
                        syncService:(syncer::SyncService*)syncService
                        prefService:(PrefService*)prefService
                         localState:(PrefService*)localState
                      faviconLoader:(FaviconLoader*)faviconLoader {
  self = [super init];
  if (self) {
    CHECK(faviconLoader);
    if (syncService) {
      std::string email = syncService->GetAccountInfo().email;
      if (!email.empty()) {
        _email = [NSString stringWithUTF8String:email.c_str()];
      }
    }
    _importClient = std::make_unique<IOSSafariDataImportClient>();
    _savedPasswordsPresenter = std::move(savedPasswordsPresenter);
    _savedPasswordsPresenter->Init();
    std::unique_ptr<user_data_importer::IOSBookmarkParser> bookmarkParser =
        std::make_unique<user_data_importer::IOSBookmarkParser>();
    _localState = localState;
    _importer = std::make_unique<user_data_importer::SafariDataImporter>(
        _importClient.get(), _savedPasswordsPresenter.get(),
        paymentsDataManager, historyService, bookmarkModel, readingListModel,
        syncService, prefService, std::move(bookmarkParser),
        GetApplicationContext()->GetApplicationLocaleStorage()->GetTag());
    _faviconLoader = faviconLoader;
    _handledFilePickers = [NSHashTable weakObjectsHashTable];
  }
  return self;
}

- (void)dealloc {
  CHECK(_disconnected);
}

- (void)reset {
  if (_currentSecurityScopedURL) {
    [_currentSecurityScopedURL stopAccessingSecurityScopedResource];
    _currentSecurityScopedURL = nil;
  }
}

- (NSString*)filename {
  return _currentSecurityScopedURL.lastPathComponent;
}

- (NSArray<PasswordImportItem*>*)conflictingPasswords {
  return
      [self passwordItemsWithFaviconDataSource:_importClient
                                                   ->GetConflictingPasswords()];
}

- (NSArray<PasswordImportItem*>*)invalidPasswords {
  return [self
      passwordItemsWithFaviconDataSource:_importClient->GetInvalidPasswords()];
}

- (NSError*)deleteFile {
  NSError* error = nil;
  [[NSFileManager defaultManager] removeItemAtURL:_currentSecurityScopedURL
                                            error:&error];
  [self reset];
  return error;
}

- (void)markSetUpListItemAsComplete {
  set_up_list_prefs::MarkItemComplete(_localState,
                                      SetUpListItemType::kSafariImport);
}

- (void)disconnect {
  [self reset];
  _importer.reset();
  _savedPasswordsPresenter.reset();
  _importClient.reset();
  _localState = nil;
  _disconnected = YES;
}

#pragma mark - CredentialImportItemFaviconDataSource

- (BOOL)credentialImportItem:(CredentialImportItem*)item
    loadFaviconAttributesWithUIHandler:(ProceduralBlock)handler {
  // Make sure `handler` is run on the original sequence.
  base::RepeatingClosure faviconLoadClosure =
      base::BindPostTask(base::SequencedTaskRunner::GetCurrentDefault(),
                         base::BindRepeating(handler));
  ProceduralBlock faviconLoadCompletion =
      base::CallbackToBlock(faviconLoadClosure);
  auto faviconLoadedBlock = ^(FaviconAttributes* attributes, bool cached) {
    item.faviconAttributes = attributes;
    faviconLoadCompletion();
  };
  if (item.url) {
    _faviconLoader->FaviconForPageUrlOrHost(item.url.URL, gfx::kFaviconSize,
                                            faviconLoadedBlock);
  } else {
    /// If the URL does not exist, return the monogram for the username.
    CHECK(item.username.length > 0);
    NSString* monogram =
        [[item.username substringToIndex:1] localizedUppercaseString];
    faviconLoadedBlock(
        [FaviconAttributes
            attributesWithMonogram:monogram
                         textColor:
                             [UIColor colorWithWhite:
                                          kFallbackIconDefaultTextColorGrayscale
                                               alpha:1]
                   backgroundColor:UIColor.clearColor
            defaultBackgroundColor:YES],
        /*cached*/ true);
  }
  return YES;
}

#pragma mark - PasswordConflictMutator

- (void)continueToImportPasswords:(NSArray<NSNumber*>*)passwordIdentifiers
                         passkeys:(NSArray<NSNumber*>*)passkeyIdentifiers {
  CHECK_EQ(passkeyIdentifiers.count, 0u);
  std::vector<int> selected_password_ids;
  for (NSNumber* identifier in passwordIdentifiers) {
    selected_password_ids.push_back([identifier intValue]);
  }
  [self.importStageTransitionHandler transitionToNextImportStage];
  _importer->CompleteImport(selected_password_ids);
}

#pragma mark - UIDocumentPickerDelegate

- (void)documentPicker:(UIDocumentPickerViewController*)controller
    didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
  if (![self acceptOutcomeOfFilePicker:controller]) {
    return;
  }
  /// Early exit. Workaround for file picker latencies.
  if (_currentSecurityScopedURL) {
    return;
  }
  NSURL* securityScopedURL = urls.firstObject;
  if (![securityScopedURL startAccessingSecurityScopedResource]) {
    [self.importStageTransitionHandler
        resetToInitialImportStage:DataImportResetReason::kNoImportableData];
    return;
  }
  _currentSecurityScopedURL = securityScopedURL;
  [self setUpImportClient];
  _importer->PrepareImport(
      base::apple::NSURLToFilePath(_currentSecurityScopedURL));
}

- (void)documentPickerWasCancelled:(UIDocumentPickerViewController*)controller {
  if (![self acceptOutcomeOfFilePicker:controller]) {
    return;
  }
  [self.importStageTransitionHandler
      resetToInitialImportStage:DataImportResetReason::kUserInitiated];
}

#pragma mark - Private

/// Accepts the outcome reported by `filePicker` if it is the first one for
/// that picker and the mediator is still connected. Returns whether the
/// outcome was accepted and should be handled. A later outcome would otherwise
/// reset the import stage while the selected file is being imported, or start
/// an import that the UI no longer expects.
- (BOOL)acceptOutcomeOfFilePicker:(UIDocumentPickerViewController*)filePicker {
  if (_disconnected || [_handledFilePickers containsObject:filePicker]) {
    return NO;
  }
  [_handledFilePickers addObject:filePicker];
  return YES;
}

/// Registers protocols and callbacks to the import client. Only after this
/// method has been called will the import client work as expected.
- (void)setUpImportClient {
  if (_importClientReady) {
    return;
  }
  _importClient->SetImportDataItemConsumer(self.itemConsumer);
  __weak SafariDataImportImportMediator* weakSelf = self;
  _importClient->RegisterCallbackOnImportFailure(base::BindRepeating(^{
    [weakSelf handleImportFailure];
  }));
  _importClientReady = YES;
}

/// Resets the mediator and the import stage after the selected file turned out
/// to contain no importable data.
- (void)handleImportFailure {
  [self reset];
  [self.importStageTransitionHandler
      resetToInitialImportStage:DataImportResetReason::kNoImportableData];
}

/// Attach favicon loader to each element in `passwords`.
- (NSArray<PasswordImportItem*>*)passwordItemsWithFaviconDataSource:
    (NSArray<PasswordImportItem*>*)passwords {
  NSArray<PasswordImportItem*>* newPasswords =
      [NSArray arrayWithArray:passwords];
  for (PasswordImportItem* password in newPasswords) {
    password.faviconDataSource = self;
  }
  return newPasswords;
}

@end

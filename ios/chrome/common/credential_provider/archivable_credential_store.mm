// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/credential_provider/archivable_credential_store.h"

#import <ostream>

#import "base/apple/backup_util.h"
#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/files/file_path.h"
#import "base/logging.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"

// Persistence backend for `ArchivableCredentialStore` that coordinates file
// reads and atomic writes independently of the store instance lifetime.
@interface ArchivableCredentialStoragePersistence
    : NSObject <CredentialStoragePersistence>

// Initializes the persistence backend using `fileURL` on disk.
- (instancetype)initWithFileURL:(NSURL*)fileURL NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@end

@implementation ArchivableCredentialStoragePersistence {
  // File URL where archived credentials are read from and atomically written
  // to; always a non-`nil` file URL when created by
  // `ArchivableCredentialStore`.
  NSURL* _fileURL;
  // File coordinator serializing cross-process reads and writes to `_fileURL`;
  // always non-`nil` after initialization.
  NSFileCoordinator* _fileCoordinator;
}

#pragma mark - Public

- (instancetype)initWithFileURL:(NSURL*)fileURL {
  self = [super init];
  if (self) {
    _fileURL = fileURL;
    _fileCoordinator = [[NSFileCoordinator alloc] initWithFilePresenter:nil];
  }
  return self;
}

#pragma mark - CredentialStoragePersistence

- (NSMutableDictionary<NSString*, ArchivableCredential*>*)loadStorage {
  __block NSMutableDictionary<NSString*, ArchivableCredential*>*
      resultDictionary = nil;
  NSError* error = nil;

  [_fileCoordinator
      coordinateReadingItemAtURL:_fileURL
                         options:NSFileCoordinatorReadingWithoutChanges
                           error:&error
                      byAccessor:^(NSURL* newURL) {
                        resultDictionary =
                            [ArchivableCredentialStoragePersistence
                                loadStorageAtURL:newURL];
                      }];

  // File system errors do happen and are out of our control, so errors are
  // handled gracefully without crashing here.
  DLOG_IF(WARNING, error) << base::SysNSStringToUTF8(error.description);

  return resultDictionary;
}

- (NSError*)saveArchivedData:(NSData*)archivedData {
  NSError* coordinatorError = nil;
  __block NSError* writeError = nil;

  // Make sure the file URL's directory exists.
  // Note that even though we're creating a directory, not deleting it, the
  // NSFileCoordinatorWritingForDeleting option can be used to guard directory
  // structure changes.
  [_fileCoordinator
      coordinateWritingItemAtURL:_fileURL.URLByDeletingLastPathComponent
                         options:NSFileCoordinatorWritingForDeleting
                           error:&coordinatorError
                      byAccessor:^(NSURL* newDirectoryURL) {
                        [ArchivableCredentialStoragePersistence
                            createDirectoryIfNecessary:newDirectoryURL
                                                 error:&writeError];
                      }];

  NSError* effectiveError = coordinatorError ? coordinatorError : writeError;
  if (effectiveError) {
    return effectiveError;
  }

  // Write the archived data to the provided file URL. This may create a new
  // file or replace an existing file.
  [_fileCoordinator
      coordinateWritingItemAtURL:_fileURL
                         options:NSFileCoordinatorWritingForReplacing
                           error:&coordinatorError
                      byAccessor:^(NSURL* newURL) {
                        [ArchivableCredentialStoragePersistence
                            writeArchivedData:archivedData
                                        toURL:newURL
                                        error:&writeError];
                      }];

  return coordinatorError ? coordinatorError : writeError;
}

#pragma mark - Private

// Loads the storage at the given file URL. This is called inside a coordinated
// `coordinateReadingItemAtURL:` block.
+ (NSMutableDictionary<NSString*, ArchivableCredential*>*)loadStorageAtURL:
    (NSURL*)fileURL {
  NSError* error = nil;
  NSData* data = [NSData dataWithContentsOfURL:fileURL options:0 error:&error];
  if (!data) {
    if (error && error.code == NSFileReadNoSuchFileError) {
      // File has not been created, return a fresh mutable set.
      return [[NSMutableDictionary alloc] init];
    }

    DUMP_WILL_BE_NOTREACHED() << error.localizedDescription;
    // There was an error accessing the file, so return nil to retry loading the
    // file on the next storage access.
    return nil;
  }
  // On error, the file may contain bad data, so return an empty dictionary to
  // avoid trying to unarchive the same bad data again.
  return [MemoryCredentialStore unarchiveStorageFromData:data];
}

// Writes `archivedData` atomically to `fileURL` and excludes it from backups.
+ (void)writeArchivedData:(NSData*)archivedData
                    toURL:(NSURL*)fileURL
                    error:(NSError**)outError {
  NSError* error = nil;
  if (![archivedData writeToURL:fileURL
                        options:NSDataWritingAtomic
                          error:&error]) {
    *outError = error;
    return;
  }
  base::apple::SetBackupExclusion(base::apple::NSURLToFilePath(fileURL));
}

// Creates a directory if it doesn't exist yet. Propagates unexpected errors.
+ (void)createDirectoryIfNecessary:(NSURL*)directoryURL
                             error:(NSError**)outError {
  NSError* error = nil;
  if (![[NSFileManager defaultManager] createDirectoryAtURL:directoryURL
                                withIntermediateDirectories:YES
                                                 attributes:nil
                                                      error:&error]) {
    *outError = error;
    return;
  }
  base::apple::SetBackupExclusion(base::apple::NSURLToFilePath(directoryURL));
}

@end

@implementation ArchivableCredentialStore

#pragma mark - Public

- (instancetype)initWithFileURL:(NSURL*)fileURL {
  CHECK(fileURL.isFileURL) << "URL must be a file URL.";
  ArchivableCredentialStoragePersistence* persistence =
      [[ArchivableCredentialStoragePersistence alloc] initWithFileURL:fileURL];
  return [super initWithPersistence:persistence];
}

@end

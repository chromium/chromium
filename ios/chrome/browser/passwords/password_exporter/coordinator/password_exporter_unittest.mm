// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/password_exporter/coordinator/password_exporter.h"

#import <Foundation/Foundation.h>

#import "base/strings/utf_string_conversions.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "base/test/task_environment.h"
#import "components/password_manager/core/browser/password_form.h"
#import "components/password_manager/core/browser/password_manager_metrics_util.h"
#import "components/password_manager/core/browser/password_string.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/passwords/password_exporter/coordinator/password_exporter_for_testing.h"
#import "ios/chrome/common/ui/reauthentication/fake_reauthentication_module.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"

@interface FakePasswordSerializerBridge : NSObject <PasswordSerializerBridge>

// Allows for on demand execution of the block that handles the serialized
// passwords.
- (void)executeHandler;

@end

@implementation FakePasswordSerializerBridge {
  // Handler processing the serialized passwords.
  void (^_serializedPasswordsHandler)(std::string);
}

- (void)serializePasswords:
            (const std::vector<password_manager::CredentialUIEntry>&)passwords
                   handler:(void (^)(std::string))serializedPasswordsHandler {
  _serializedPasswordsHandler = serializedPasswordsHandler;
}

- (void)executeHandler {
  _serializedPasswordsHandler("test serialized passwords string");
}

@end

@interface FakePasswordFileWriter : NSObject <FileWriterProtocol>

// Allows for on demand execution of the block that should be executed after
// the file has finished writing.
- (void)executeHandler;

// Releases the stored write-status handler without invoking it.
- (void)dropHandler;

// Indicates if the writing of the file was finished successfully or with an
// error.
@property(nonatomic, assign) WriteToURLStatus writingStatus;

// Whether a write operation was attempted.
@property(nonatomic, assign) BOOL writeAttempted;

// The file URL passed to the most recent `-writeData:toURL:handler:` call.
@property(nonatomic, copy, readonly) NSURL* fileURL;

@end

@implementation FakePasswordFileWriter {
  // Handler executed after the file write operation finishes.
  void (^_writeStatusHandler)(WriteToURLStatus);
}

@synthesize writingStatus = _writingStatus;
@synthesize writeAttempted = _writeAttempted;

- (instancetype)init {
  self = [super init];
  if (self) {
    _writeAttempted = NO;
  }
  return self;
}

- (void)writeData:(NSData*)data
            toURL:(NSURL*)fileURL
          handler:(void (^)(WriteToURLStatus))handler {
  _writeAttempted = YES;
  _fileURL = [fileURL copy];
  _writeStatusHandler = handler;
}

- (void)executeHandler {
  void (^handler)(WriteToURLStatus) = _writeStatusHandler;
  _writeStatusHandler = nil;
  handler(self.writingStatus);
}

- (void)dropHandler {
  _writeStatusHandler = nil;
}

@end

using ActivityCompletionHandler = void (^)(NSString* activityType,
                                           BOOL completed,
                                           NSArray* returnedItems,
                                           NSError* activityError);

// `PasswordExporterDelegate` fake without OCMock invocation retention, used to
// test delegate deallocation and activity completion handler lifetime.
@interface FakePasswordExporterDelegate : NSObject <PasswordExporterDelegate>

// Whether to retain the completion handler passed to
// `-showActivityViewWithActivityItems:completionHandler:`. Defaults to `YES`.
@property(nonatomic, assign) BOOL shouldRetainCompletionHandler;

// Whether `-showActivityViewWithActivityItems:completionHandler:` was called.
@property(nonatomic, assign, readonly) BOOL didCallShowActivityView;

// Activity items passed to the most recent
// `-showActivityViewWithActivityItems:completionHandler:` call.
@property(nonatomic, copy, readonly) NSArray* activityItems;

// Completion handler passed to the most recent
// `-showActivityViewWithActivityItems:completionHandler:` call when
// `shouldRetainCompletionHandler` is `YES`.
@property(nonatomic, copy) ActivityCompletionHandler completionHandler;

// Localized error reason passed to the most recent
// `-showExportErrorAlertWithLocalizedReason:` call.
@property(nonatomic, copy, readonly) NSString* errorReason;

@end

@implementation FakePasswordExporterDelegate

- (instancetype)init {
  self = [super init];
  if (self) {
    _shouldRetainCompletionHandler = YES;
  }
  return self;
}

#pragma mark - PasswordExporterDelegate

- (void)showSetPasscodeForPasswordExportDialog {
  // No-op.
}

- (void)showPreparingPasswordsAlert {
  // No-op.
}

- (void)showExportErrorAlertWithLocalizedReason:(NSString*)errorReason {
  _errorReason = [errorReason copy];
}

- (void)showActivityViewWithActivityItems:(NSArray*)activityItems
                        completionHandler:
                            (ActivityCompletionHandler)completionHandler {
  _didCallShowActivityView = YES;
  _activityItems = [activityItems copy];
  if (self.shouldRetainCompletionHandler) {
    self.completionHandler = completionHandler;
  }
}

- (void)updateExportPasswordsButton {
  // No-op.
}

@end

namespace {

class PasswordExporterTest : public PlatformTest {
 public:
  PasswordExporterTest() = default;

 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    temp_directories_to_clean_ = [[NSMutableArray alloc] init];
    fake_reauthentication_module_ = [[FakeReauthenticationModule alloc] init];
    // Drain the autoreleased mock so it can deallocate during `TearDown()`.
    @autoreleasepool {
      password_exporter_delegate_ =
          OCMProtocolMock(@protocol(PasswordExporterDelegate));
    }
    password_exporter_ = [[PasswordExporter alloc]
        initWithReauthenticationModule:fake_reauthentication_module_
                              delegate:password_exporter_delegate_];
  }

  void TearDown() override {
    // Release Objective-C members while `task_environment_` is still active so
    // any cleanup closures released during teardown can post to the thread
    // pool, then drain pending tasks.
    password_exporter_ = nil;
    password_exporter_delegate_ = nil;
    fake_reauthentication_module_ = nil;
    base::ThreadPoolInstance::Get()->FlushForTesting();
    NSFileManager* file_manager = [NSFileManager defaultManager];
    for (NSURL* directory_url in temp_directories_to_clean_) {
      [file_manager removeItemAtURL:directory_url error:nil];
    }
    temp_directories_to_clean_ = nil;
    PlatformTest::TearDown();
  }

  // Creates a dummy file at `file_url` and its parent directory so tests can
  // verify cleanup.
  bool CreateTemporaryFileAtURL(NSURL* file_url) {
    if (!file_url) {
      return false;
    }
    NSFileManager* file_manager = [NSFileManager defaultManager];
    NSURL* directory_url = [file_url URLByDeletingLastPathComponent];
    [temp_directories_to_clean_ addObject:directory_url];
    NSError* error = nil;
    if (![file_manager createDirectoryAtURL:directory_url
                withIntermediateDirectories:YES
                                 attributes:nil
                                      error:&error] ||
        error) {
      return false;
    }
    NSData* data = [@"test" dataUsingEncoding:NSUTF8StringEncoding];
    if (![data writeToURL:file_url options:NSDataWritingAtomic error:&error] ||
        error) {
      return false;
    }
    return [file_manager fileExistsAtPath:file_url.path];
  }

  std::vector<password_manager::CredentialUIEntry> CreatePasswordList() {
    password_manager::PasswordForm password_form;
    password_form.url = GURL("http://accounts.google.com/a/LoginAuth");
    password_form.username_value = u"test@testmail.com";
    password_form.password_value = password_manager::PasswordString(u"test1");

    return {password_manager::CredentialUIEntry(password_form)};
  }

  // Declared before Objective-C members so the thread pool outlives any
  // cleanup closures released during fixture destruction.
  base::test::TaskEnvironment task_environment_;
  base::HistogramTester histogram_tester_;
  NSMutableArray<NSURL*>* temp_directories_to_clean_;
  id password_exporter_delegate_;
  PasswordExporter* password_exporter_;
  FakeReauthenticationModule* fake_reauthentication_module_;
};

// Tests that when reauthentication is successful, writing the passwords file
// is attempted and a call to show the activity view is made.
TEST_F(PasswordExporterTest, PasswordFileWriteReauthSucceeded) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordFileWriter* fake_password_file_writer =
      [[FakePasswordFileWriter alloc] init];
  fake_password_file_writer.writingStatus = WriteToURLStatus::SUCCESS;
  [password_exporter_ setPasswordFileWriter:fake_password_file_writer];

  OCMExpect([password_exporter_delegate_
      showActivityViewWithActivityItems:[OCMArg any]
                      completionHandler:[OCMArg any]]);

  [password_exporter_ startExportFlow:CreatePasswordList()];

  // Wait for all asynchronous tasks to complete.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(fake_password_file_writer.writeAttempted);

  // Execute file write completion handler to continue the flow.
  [fake_password_file_writer executeHandler];

  EXPECT_OCMOCK_VERIFY(password_exporter_delegate_);
}

// Tests that if the file writing fails because of not enough disk space
// the appropriate error is displayed and the export operation
// is interrupted.
TEST_F(PasswordExporterTest, WritingFailedOutOfDiskSpace) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordFileWriter* fake_password_file_writer =
      [[FakePasswordFileWriter alloc] init];
  fake_password_file_writer.writingStatus =
      WriteToURLStatus::OUT_OF_DISK_SPACE_ERROR;
  [password_exporter_ setPasswordFileWriter:fake_password_file_writer];

  OCMExpect([password_exporter_delegate_
      showExportErrorAlertWithLocalizedReason:
          l10n_util::GetNSString(
              IDS_IOS_EXPORT_PASSWORDS_OUT_OF_SPACE_ALERT_MESSAGE)]);
  [[password_exporter_delegate_ reject]
      showActivityViewWithActivityItems:[OCMArg any]
                      completionHandler:[OCMArg any]];
  [password_exporter_ startExportFlow:CreatePasswordList()];

  // Wait for all asynchronous tasks to complete.
  task_environment_.RunUntilIdle();

  // Use @try/@catch as -reject raises an exception.
  @try {
    [fake_password_file_writer executeHandler];
    EXPECT_OCMOCK_VERIFY(password_exporter_delegate_);
  } @catch (NSException* exception) {
    // The exception is raised when
    // - showActivityViewWithActivityItems:completionHandler:
    // is invoked. As this should not happen, mark the test as failed.
    GTEST_FAIL();
  }

  // Failure to write the passwords file ends the export operation.
  EXPECT_EQ(ExportState::IDLE, password_exporter_.exportState);
}

// Tests that if a file write fails with an error other than not having
// enough disk space, the appropriate error is displayed and the export
// operation is interrupted.
TEST_F(PasswordExporterTest, WritingFailedUnknownError) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordFileWriter* fake_password_file_writer =
      [[FakePasswordFileWriter alloc] init];
  fake_password_file_writer.writingStatus = WriteToURLStatus::UNKNOWN_ERROR;
  [password_exporter_ setPasswordFileWriter:fake_password_file_writer];

  OCMExpect([password_exporter_delegate_
      showExportErrorAlertWithLocalizedReason:
          l10n_util::GetNSString(
              IDS_IOS_EXPORT_PASSWORDS_UNKNOWN_ERROR_ALERT_MESSAGE)]);
  [[password_exporter_delegate_ reject]
      showActivityViewWithActivityItems:[OCMArg any]
                      completionHandler:[OCMArg any]];
  [password_exporter_ startExportFlow:CreatePasswordList()];

  // Wait for all asynchronous tasks to complete.
  task_environment_.RunUntilIdle();

  // Use @try/@catch as -reject raises an exception.
  @try {
    [fake_password_file_writer executeHandler];
    EXPECT_OCMOCK_VERIFY(password_exporter_delegate_);
  } @catch (NSException* exception) {
    // The exception is raised when
    // - showActivityViewWithActivityItems:completionHandler:
    // is invoked. As this should not happen, mark the test as failed.
    GTEST_FAIL();
  }

  // Failure to write the passwords file ends the export operation.
  EXPECT_EQ(ExportState::IDLE, password_exporter_.exportState);
}

// Tests that when reauthentication fails the export flow is interrupted.
TEST_F(PasswordExporterTest, ExportInterruptedWhenReauthFails) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kFailure;
  FakePasswordSerializerBridge* fake_password_serializer_bridge =
      [[FakePasswordSerializerBridge alloc] init];
  [password_exporter_
      setPasswordSerializerBridge:fake_password_serializer_bridge];

  FakePasswordFileWriter* fake_password_file_writer =
      [[FakePasswordFileWriter alloc] init];
  [password_exporter_ setPasswordFileWriter:fake_password_file_writer];

  [[password_exporter_delegate_ reject]
      showActivityViewWithActivityItems:[OCMArg any]
                      completionHandler:[OCMArg any]];

  // Use @try/@catch as -reject raises an exception.
  @try {
    [password_exporter_ startExportFlow:CreatePasswordList()];

    // Wait for all asynchronous tasks to complete.
    task_environment_.RunUntilIdle();
    EXPECT_OCMOCK_VERIFY(password_exporter_delegate_);
  } @catch (NSException* exception) {
    // The exception is raised when
    // - showActivityViewWithActivityItems:completionHandler:
    // is invoked. As this should not happen, mark the test as failed.
    GTEST_FAIL();
  }
  // Serializing passwords hasn't finished.
  EXPECT_EQ(ExportState::ONGOING, password_exporter_.exportState);

  [fake_password_serializer_bridge executeHandler];

  // Make sure this test doesn't pass only because file writing hasn't finished
  // yet.
  task_environment_.RunUntilIdle();

  // Serializing passwords has finished, but reauthentication was not
  // successful, so writing the file was not attempted.
  EXPECT_FALSE(fake_password_file_writer.writeAttempted);
  EXPECT_EQ(ExportState::IDLE, password_exporter_.exportState);
}

// Tests that cancelling the export while serialization is still ongoing
// waits for it to finish before cleaning up.
TEST_F(PasswordExporterTest, CancelWaitsForSerializationFinished) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordSerializerBridge* fake_password_serializer_bridge =
      [[FakePasswordSerializerBridge alloc] init];
  [password_exporter_
      setPasswordSerializerBridge:fake_password_serializer_bridge];

  FakePasswordFileWriter* fake_password_file_writer =
      [[FakePasswordFileWriter alloc] init];
  [password_exporter_ setPasswordFileWriter:fake_password_file_writer];

  [[password_exporter_delegate_ reject]
      showActivityViewWithActivityItems:[OCMArg any]
                      completionHandler:[OCMArg any]];

  [password_exporter_ startExportFlow:CreatePasswordList()];
  [password_exporter_ cancelExport];
  EXPECT_EQ(ExportState::CANCELLING, password_exporter_.exportState);

  // Use @try/@catch as -reject raises an exception.
  @try {
    [fake_password_serializer_bridge executeHandler];
    // Wait for all asynchronous tasks to complete.
    task_environment_.RunUntilIdle();
    EXPECT_OCMOCK_VERIFY(password_exporter_delegate_);
  } @catch (NSException* exception) {
    // The exception is raised when
    // - showActivityViewWithActivityItems:completionHandler:
    // is invoked. As this should not happen, mark the test as failed.
    GTEST_FAIL();
  }
  EXPECT_FALSE(fake_password_file_writer.writeAttempted);
  EXPECT_EQ(ExportState::IDLE, password_exporter_.exportState);
}

// Tests that if the export is cancelled before writing to file finishes
// successfully the request to show the activity controller isn't made.
TEST_F(PasswordExporterTest, CancelledBeforeWriteToFileFinishesSuccessfully) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordFileWriter* fake_password_file_writer =
      [[FakePasswordFileWriter alloc] init];
  fake_password_file_writer.writingStatus = WriteToURLStatus::SUCCESS;
  [password_exporter_ setPasswordFileWriter:fake_password_file_writer];

  [[password_exporter_delegate_ reject]
      showActivityViewWithActivityItems:[OCMArg any]
                      completionHandler:[OCMArg any]];

  [password_exporter_ startExportFlow:CreatePasswordList()];
  // Wait for all asynchronous tasks to complete.
  task_environment_.RunUntilIdle();
  [password_exporter_ cancelExport];
  EXPECT_EQ(ExportState::CANCELLING, password_exporter_.exportState);

  // Use @try/@catch as -reject raises an exception.
  @try {
    [fake_password_file_writer executeHandler];
    EXPECT_OCMOCK_VERIFY(password_exporter_delegate_);
  } @catch (NSException* exception) {
    // The exception is raised when
    // - showActivityViewWithActivityItems:completionHandler:
    // is invoked. As this should not happen, mark the test as failed.
    GTEST_FAIL();
  }
  EXPECT_EQ(ExportState::IDLE, password_exporter_.exportState);
}

// Tests that if the export is cancelled before writing to file fails
// with an error, the request to show the error alert isn't made.
TEST_F(PasswordExporterTest, CancelledBeforeWriteToFileFails) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordFileWriter* fake_password_file_writer =
      [[FakePasswordFileWriter alloc] init];
  fake_password_file_writer.writingStatus = WriteToURLStatus::UNKNOWN_ERROR;
  [password_exporter_ setPasswordFileWriter:fake_password_file_writer];

  [[password_exporter_delegate_ reject]
      showExportErrorAlertWithLocalizedReason:[OCMArg any]];

  [password_exporter_ startExportFlow:CreatePasswordList()];
  // Wait for all asynchronous tasks to complete.
  task_environment_.RunUntilIdle();
  [password_exporter_ cancelExport];
  EXPECT_EQ(ExportState::CANCELLING, password_exporter_.exportState);

  // Use @try/@catch as -reject raises an exception.
  @try {
    [fake_password_file_writer executeHandler];
    EXPECT_OCMOCK_VERIFY(password_exporter_delegate_);
  } @catch (NSException* exception) {
    // The exception is raised when
    // - showExportErrorAlertWithLocalizedReason:
    // is invoked. As this should not happen, mark the test as failed.
    GTEST_FAIL();
  }
  EXPECT_EQ(ExportState::IDLE, password_exporter_.exportState);
}

// Tests that cancelling an export while the temporary file is being written
// deletes the temporary file and its parent directory once writing finishes.
TEST_F(PasswordExporterTest,
       DeletesTemporaryFileWhenCancelledBeforeWriteFinishes) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordFileWriter* fake_password_file_writer =
      [[FakePasswordFileWriter alloc] init];
  fake_password_file_writer.writingStatus = WriteToURLStatus::SUCCESS;
  [password_exporter_ setPasswordFileWriter:fake_password_file_writer];

  [[password_exporter_delegate_ reject]
      showActivityViewWithActivityItems:[OCMArg any]
                      completionHandler:[OCMArg any]];

  [password_exporter_ startExportFlow:CreatePasswordList()];
  ASSERT_TRUE(base::test::RunUntil([fake_password_file_writer] {
    return fake_password_file_writer.writeAttempted;
  }));

  NSURL* file_url = fake_password_file_writer.fileURL;
  ASSERT_TRUE(CreateTemporaryFileAtURL(file_url));
  NSURL* directory_url = [file_url URLByDeletingLastPathComponent];

  [password_exporter_ cancelExport];
  EXPECT_EQ(password_exporter_.exportState, ExportState::CANCELLING);

  [fake_password_file_writer executeHandler];
  base::ThreadPoolInstance::Get()->FlushForTesting();

  NSFileManager* file_manager = [NSFileManager defaultManager];
  EXPECT_FALSE([file_manager fileExistsAtPath:file_url.path]);
  EXPECT_FALSE([file_manager fileExistsAtPath:directory_url.path]);
  EXPECT_EQ(password_exporter_.exportState, ExportState::IDLE);
  EXPECT_OCMOCK_VERIFY(password_exporter_delegate_);
}

// Tests that deallocating `PasswordExporter` while the temporary file is being
// written still deletes the temporary file and its parent directory once
// writing finishes.
TEST_F(PasswordExporterTest,
       DeletesTemporaryFileWhenExporterDeallocatedDuringWrite) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordFileWriter* fake_password_file_writer =
      [[FakePasswordFileWriter alloc] init];
  fake_password_file_writer.writingStatus = WriteToURLStatus::SUCCESS;

  [[password_exporter_delegate_ reject]
      showActivityViewWithActivityItems:[OCMArg any]
                      completionHandler:[OCMArg any]];

  __weak PasswordExporter* weak_exporter = nil;
  @autoreleasepool {
    PasswordExporter* exporter = [[PasswordExporter alloc]
        initWithReauthenticationModule:fake_reauthentication_module_
                              delegate:password_exporter_delegate_];
    weak_exporter = exporter;
    [exporter setPasswordFileWriter:fake_password_file_writer];
    [exporter startExportFlow:CreatePasswordList()];
    ASSERT_TRUE(base::test::RunUntil([fake_password_file_writer] {
      return fake_password_file_writer.writeAttempted;
    }));
  }
  ASSERT_EQ(weak_exporter, nil);

  NSURL* file_url = fake_password_file_writer.fileURL;
  ASSERT_TRUE(CreateTemporaryFileAtURL(file_url));
  NSURL* directory_url = [file_url URLByDeletingLastPathComponent];

  [fake_password_file_writer executeHandler];
  base::ThreadPoolInstance::Get()->FlushForTesting();

  NSFileManager* file_manager = [NSFileManager defaultManager];
  EXPECT_FALSE([file_manager fileExistsAtPath:file_url.path]);
  EXPECT_FALSE([file_manager fileExistsAtPath:directory_url.path]);
  EXPECT_OCMOCK_VERIFY(password_exporter_delegate_);
}

// Tests that dropping the file-write completion handler without invoking it
// deletes the temporary file and its parent directory.
TEST_F(PasswordExporterTest, DeletesTemporaryFileWhenWriteHandlerDropped) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordFileWriter* fake_password_file_writer =
      [[FakePasswordFileWriter alloc] init];
  fake_password_file_writer.writingStatus = WriteToURLStatus::SUCCESS;
  [password_exporter_ setPasswordFileWriter:fake_password_file_writer];

  [password_exporter_ startExportFlow:CreatePasswordList()];
  ASSERT_TRUE(base::test::RunUntil([fake_password_file_writer] {
    return fake_password_file_writer.writeAttempted;
  }));

  NSURL* file_url = fake_password_file_writer.fileURL;
  ASSERT_TRUE(CreateTemporaryFileAtURL(file_url));
  NSURL* directory_url = [file_url URLByDeletingLastPathComponent];

  [fake_password_file_writer dropHandler];
  base::ThreadPoolInstance::Get()->FlushForTesting();

  NSFileManager* file_manager = [NSFileManager defaultManager];
  EXPECT_FALSE([file_manager fileExistsAtPath:file_url.path]);
  EXPECT_FALSE([file_manager fileExistsAtPath:directory_url.path]);
}

// Tests that temporary directories created during failed writes are deleted,
// the appropriate localized error is shown, and the export state resets to
// `ExportState::IDLE`.
TEST_F(PasswordExporterTest, DeletesTemporaryDirectoryWhenWriteFails) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordExporterDelegate* fake_delegate =
      [[FakePasswordExporterDelegate alloc] init];
  PasswordExporter* exporter = [[PasswordExporter alloc]
      initWithReauthenticationModule:fake_reauthentication_module_
                            delegate:fake_delegate];
  NSFileManager* file_manager = [NSFileManager defaultManager];

  for (WriteToURLStatus status : {WriteToURLStatus::OUT_OF_DISK_SPACE_ERROR,
                                  WriteToURLStatus::UNKNOWN_ERROR}) {
    FakePasswordFileWriter* fake_password_file_writer =
        [[FakePasswordFileWriter alloc] init];
    fake_password_file_writer.writingStatus = status;
    [exporter setPasswordFileWriter:fake_password_file_writer];

    [exporter startExportFlow:CreatePasswordList()];
    ASSERT_TRUE(base::test::RunUntil([fake_password_file_writer] {
      return fake_password_file_writer.writeAttempted;
    }));

    NSURL* file_url = fake_password_file_writer.fileURL;
    ASSERT_TRUE(CreateTemporaryFileAtURL(file_url));
    NSURL* directory_url = [file_url URLByDeletingLastPathComponent];

    [fake_password_file_writer executeHandler];
    base::ThreadPoolInstance::Get()->FlushForTesting();

    NSString* expected_reason = l10n_util::GetNSString(
        status == WriteToURLStatus::OUT_OF_DISK_SPACE_ERROR
            ? IDS_IOS_EXPORT_PASSWORDS_OUT_OF_SPACE_ALERT_MESSAGE
            : IDS_IOS_EXPORT_PASSWORDS_UNKNOWN_ERROR_ALERT_MESSAGE);
    EXPECT_FALSE(fake_delegate.didCallShowActivityView);
    EXPECT_NSEQ(fake_delegate.errorReason, expected_reason);
    ASSERT_EQ(exporter.exportState, ExportState::IDLE);
    EXPECT_FALSE([file_manager fileExistsAtPath:directory_url.path]);
  }
}

// Tests that deallocating `PasswordExporter` while the activity view is
// presented keeps the temporary file available until the completion handler
// runs, and deletes it on completion (with repeated calls being safe no-ops).
TEST_F(PasswordExporterTest,
       DeletesTemporaryFileWhenExporterDeallocatedBeforeShareCompletion) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordExporterDelegate* fake_delegate =
      [[FakePasswordExporterDelegate alloc] init];
  FakePasswordFileWriter* fake_password_file_writer =
      [[FakePasswordFileWriter alloc] init];
  fake_password_file_writer.writingStatus = WriteToURLStatus::SUCCESS;

  NSURL* file_url = nil;
  __weak PasswordExporter* weak_exporter = nil;
  @autoreleasepool {
    PasswordExporter* exporter = [[PasswordExporter alloc]
        initWithReauthenticationModule:fake_reauthentication_module_
                              delegate:fake_delegate];
    weak_exporter = exporter;
    [exporter setPasswordFileWriter:fake_password_file_writer];
    [exporter startExportFlow:CreatePasswordList()];
    ASSERT_TRUE(base::test::RunUntil([fake_password_file_writer] {
      return fake_password_file_writer.writeAttempted;
    }));

    file_url = fake_password_file_writer.fileURL;
    ASSERT_TRUE(CreateTemporaryFileAtURL(file_url));

    [fake_password_file_writer executeHandler];
    ASSERT_TRUE(fake_delegate.didCallShowActivityView);
    ASSERT_NE(fake_delegate.completionHandler, nil);
  }
  ASSERT_EQ(weak_exporter, nil);

  NSFileManager* file_manager = [NSFileManager defaultManager];
  NSURL* directory_url = [file_url URLByDeletingLastPathComponent];
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_TRUE([file_manager fileExistsAtPath:file_url.path]);

  fake_delegate.completionHandler(nil, YES, nil, nil);
  base::ThreadPoolInstance::Get()->FlushForTesting();

  EXPECT_FALSE([file_manager fileExistsAtPath:file_url.path]);
  EXPECT_FALSE([file_manager fileExistsAtPath:directory_url.path]);

  // Repeated completion handler invocations must remain safe no-ops.
  fake_delegate.completionHandler(nil, YES, nil, nil);
  base::ThreadPoolInstance::Get()->FlushForTesting();
}

// Tests that if the `PasswordExporterDelegate` is deallocated before the
// activity view is presented, the temporary file and its parent directory are
// deleted and the export state resets to `ExportState::IDLE`.
TEST_F(PasswordExporterTest,
       DeletesTemporaryFileWhenDelegateDeallocatedBeforeActivityView) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordFileWriter* fake_password_file_writer =
      [[FakePasswordFileWriter alloc] init];
  fake_password_file_writer.writingStatus = WriteToURLStatus::SUCCESS;

  PasswordExporter* exporter = nil;
  __weak FakePasswordExporterDelegate* weak_delegate = nil;
  @autoreleasepool {
    FakePasswordExporterDelegate* delegate =
        [[FakePasswordExporterDelegate alloc] init];
    weak_delegate = delegate;
    exporter = [[PasswordExporter alloc]
        initWithReauthenticationModule:fake_reauthentication_module_
                              delegate:delegate];
    [exporter setPasswordFileWriter:fake_password_file_writer];
    [exporter startExportFlow:CreatePasswordList()];
    ASSERT_TRUE(base::test::RunUntil([fake_password_file_writer] {
      return fake_password_file_writer.writeAttempted;
    }));
  }
  ASSERT_EQ(weak_delegate, nil);

  NSURL* file_url = fake_password_file_writer.fileURL;
  ASSERT_TRUE(CreateTemporaryFileAtURL(file_url));
  NSURL* directory_url = [file_url URLByDeletingLastPathComponent];

  [fake_password_file_writer executeHandler];
  base::ThreadPoolInstance::Get()->FlushForTesting();

  NSFileManager* file_manager = [NSFileManager defaultManager];
  EXPECT_FALSE([file_manager fileExistsAtPath:file_url.path]);
  EXPECT_FALSE([file_manager fileExistsAtPath:directory_url.path]);
  EXPECT_EQ(exporter.exportState, ExportState::IDLE);
}

// Tests that the temporary file and its parent directory are deleted if the
// delegate immediately drops the activity completion handler without retaining
// or invoking it.
TEST_F(PasswordExporterTest,
       DeletesTemporaryFileWhenCompletionHandlerDroppedImmediately) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordExporterDelegate* fake_delegate =
      [[FakePasswordExporterDelegate alloc] init];
  fake_delegate.shouldRetainCompletionHandler = NO;
  PasswordExporter* exporter = [[PasswordExporter alloc]
      initWithReauthenticationModule:fake_reauthentication_module_
                            delegate:fake_delegate];
  FakePasswordFileWriter* fake_password_file_writer =
      [[FakePasswordFileWriter alloc] init];
  fake_password_file_writer.writingStatus = WriteToURLStatus::SUCCESS;
  [exporter setPasswordFileWriter:fake_password_file_writer];

  [exporter startExportFlow:CreatePasswordList()];
  ASSERT_TRUE(base::test::RunUntil([fake_password_file_writer] {
    return fake_password_file_writer.writeAttempted;
  }));

  NSURL* file_url = fake_password_file_writer.fileURL;
  ASSERT_TRUE(CreateTemporaryFileAtURL(file_url));
  NSURL* directory_url = [file_url URLByDeletingLastPathComponent];

  [fake_password_file_writer executeHandler];
  ASSERT_TRUE(fake_delegate.didCallShowActivityView);
  base::ThreadPoolInstance::Get()->FlushForTesting();

  NSFileManager* file_manager = [NSFileManager defaultManager];
  EXPECT_FALSE([file_manager fileExistsAtPath:file_url.path]);
  EXPECT_FALSE([file_manager fileExistsAtPath:directory_url.path]);
}

// Tests that calling `-resetExportState` while the activity view is open keeps
// the temporary file intact, and releasing a retained completion handler
// without invoking it deletes the temporary file and its parent directory.
TEST_F(PasswordExporterTest,
       DeletesTemporaryFileWhenCompletionHandlerReleasedWithoutInvocation) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordExporterDelegate* fake_delegate =
      [[FakePasswordExporterDelegate alloc] init];
  PasswordExporter* exporter = [[PasswordExporter alloc]
      initWithReauthenticationModule:fake_reauthentication_module_
                            delegate:fake_delegate];
  FakePasswordFileWriter* fake_password_file_writer =
      [[FakePasswordFileWriter alloc] init];
  fake_password_file_writer.writingStatus = WriteToURLStatus::SUCCESS;
  [exporter setPasswordFileWriter:fake_password_file_writer];

  NSURL* file_url = nil;
  NSURL* directory_url = nil;
  NSFileManager* file_manager = [NSFileManager defaultManager];
  // Drain any autoreleased retain from reading
  // `fake_delegate.completionHandler`.
  @autoreleasepool {
    [exporter startExportFlow:CreatePasswordList()];
    ASSERT_TRUE(base::test::RunUntil([fake_password_file_writer] {
      return fake_password_file_writer.writeAttempted;
    }));

    file_url = fake_password_file_writer.fileURL;
    ASSERT_TRUE(CreateTemporaryFileAtURL(file_url));
    directory_url = [file_url URLByDeletingLastPathComponent];

    [fake_password_file_writer executeHandler];
    ASSERT_TRUE(fake_delegate.didCallShowActivityView);
    ASSERT_NE(fake_delegate.completionHandler, nil);

    // Resetting export state when the share sheet disappears must not delete
    // the temporary file while a share extension may still be reading it.
    [exporter resetExportState];
    base::ThreadPoolInstance::Get()->FlushForTesting();
    EXPECT_TRUE([file_manager fileExistsAtPath:file_url.path]);

    fake_delegate.completionHandler = nil;
  }

  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_FALSE([file_manager fileExistsAtPath:file_url.path]);
  EXPECT_FALSE([file_manager fileExistsAtPath:directory_url.path]);
}

// Tests that the real `PasswordFileWriter` writes the serialized passwords to
// disk and cleans up the temporary file and parent directory on share
// completion.
TEST_F(PasswordExporterTest,
       RealFileWriterWritesAndCleansUpTemporaryFileOnShareCompletion) {
  fake_reauthentication_module_.expectedResult =
      ReauthenticationResult::kSuccess;
  FakePasswordExporterDelegate* fake_delegate =
      [[FakePasswordExporterDelegate alloc] init];
  PasswordExporter* exporter = [[PasswordExporter alloc]
      initWithReauthenticationModule:fake_reauthentication_module_
                            delegate:fake_delegate];
  FakePasswordSerializerBridge* fake_password_serializer_bridge =
      [[FakePasswordSerializerBridge alloc] init];
  [exporter setPasswordSerializerBridge:fake_password_serializer_bridge];

  [exporter startExportFlow:CreatePasswordList()];
  [fake_password_serializer_bridge executeHandler];
  ASSERT_TRUE(base::test::RunUntil(
      [fake_delegate] { return fake_delegate.didCallShowActivityView; }));

  ASSERT_EQ(fake_delegate.activityItems.count, 1U);
  NSURL* exported_file_url = fake_delegate.activityItems.firstObject;
  ASSERT_TRUE([exported_file_url isKindOfClass:[NSURL class]]);
  ASSERT_NE(fake_delegate.completionHandler, nil);

  NSURL* directory_url = [exported_file_url URLByDeletingLastPathComponent];
  [temp_directories_to_clean_ addObject:directory_url];

  NSFileManager* file_manager = [NSFileManager defaultManager];
  ASSERT_TRUE([file_manager fileExistsAtPath:exported_file_url.path]);
  NSError* read_error = nil;
  NSString* written_contents =
      [NSString stringWithContentsOfURL:exported_file_url
                               encoding:NSUTF8StringEncoding
                                  error:&read_error];
  EXPECT_EQ(read_error, nil);
  EXPECT_NSEQ(written_contents, @"test serialized passwords string");

  fake_delegate.completionHandler(nil, YES, nil, nil);
  base::ThreadPoolInstance::Get()->FlushForTesting();

  EXPECT_FALSE([file_manager fileExistsAtPath:exported_file_url.path]);
  EXPECT_FALSE([file_manager fileExistsAtPath:directory_url.path]);
  EXPECT_EQ(exporter.exportState, ExportState::IDLE);
}

}  // namespace

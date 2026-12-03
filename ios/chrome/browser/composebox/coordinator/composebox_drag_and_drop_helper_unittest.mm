// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/coordinator/composebox_drag_and_drop_helper.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <string>
#import <string_view>

#import "base/files/file.h"
#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_constants.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

// Creates an `NSItemProvider` that supplies `file_url` for `content_type`.
NSItemProvider* MakeFileItemProvider(NSURL* file_url, UTType* content_type) {
  NSItemProvider* provider = [[NSItemProvider alloc] init];
  const NSItemProviderRepresentationVisibility visibility =
      NSItemProviderRepresentationVisibilityAll;
  [provider
      registerFileRepresentationForTypeIdentifier:content_type.identifier
                                      fileOptions:0
                                       visibility:visibility
                                      loadHandler:^NSProgress*(
                                          void (^completion_handler)(
                                              NSURL*, BOOL, NSError*)) {
                                        completion_handler(file_url, NO, nil);
                                        return nil;
                                      }];
  return provider;
}

class ComposeboxDragAndDropHelperTest : public PlatformTest {
 protected:
  // Writes `contents` to `file_name` inside `temp_dir` (creating it if needed)
  // and returns the corresponding file URL.
  NSURL* WriteTempFile(base::ScopedTempDir& temp_dir,
                       std::string_view file_name,
                       std::string_view contents) {
    if (!temp_dir.IsValid()) {
      EXPECT_TRUE(temp_dir.CreateUniqueTempDir());
    }
    base::FilePath file_path = temp_dir.GetPath().AppendASCII(file_name);
    EXPECT_TRUE(base::WriteFile(file_path, contents));
    return [NSURL fileURLWithPath:base::SysUTF8ToNSString(file_path.value())];
  }

  base::test::TaskEnvironment task_environment_;
};

// Tests that a dropped PDF is read into memory with `application/pdf`.
TEST_F(ComposeboxDragAndDropHelperTest, LoadsPDFInMemory) {
  base::ScopedTempDir source_dir;
  NSURL* file_url =
      WriteTempFile(source_dir, "dropped_report.pdf", "pdf drop payload");
  NSItemProvider* provider = MakeFileItemProvider(file_url, UTTypePDF);

  base::test::TestFuture<ComposeboxDroppedFileResult> future;
  LoadComposeboxDroppedFile(provider, /*is_pdf=*/true, future.GetCallback());
  ASSERT_TRUE(future.Wait());

  const ComposeboxDroppedFileResult& result = future.Get();
  EXPECT_EQ(result.status, ComposeboxDroppedFileStatus::kSuccess);
  EXPECT_NSEQ(result.file_name, @"dropped_report.pdf");
  EXPECT_EQ(result.mime_type, "application/pdf");
  NSData* expected_data =
      [@"pdf drop payload" dataUsingEncoding:NSUTF8StringEncoding];
  EXPECT_NSEQ(result.data, expected_data);
}

// Tests that a dropped raw file resolves its dynamic MIME type.
TEST_F(ComposeboxDragAndDropHelperTest, ResolvesDynamicMimeTypeForRawFile) {
  base::ScopedTempDir source_dir;
  NSURL* file_url =
      WriteTempFile(source_dir, "dropped_notes.txt", "plain text payload");
  NSItemProvider* provider = MakeFileItemProvider(file_url, UTTypeData);

  base::test::TestFuture<ComposeboxDroppedFileResult> future;
  LoadComposeboxDroppedFile(provider, /*is_pdf=*/false, future.GetCallback());
  ASSERT_TRUE(future.Wait());

  const ComposeboxDroppedFileResult& result = future.Get();
  EXPECT_EQ(result.status, ComposeboxDroppedFileStatus::kSuccess);
  EXPECT_NSEQ(result.file_name, @"dropped_notes.txt");
  EXPECT_EQ(result.mime_type, "text/plain");
}

// Tests that a dropped file larger than `kMaxFileAttachmentSize` returns
// `kTooLarge` without reading data.
TEST_F(ComposeboxDragAndDropHelperTest, RejectsOversizedFile) {
  base::ScopedTempDir source_dir;
  ASSERT_TRUE(source_dir.CreateUniqueTempDir());
  base::FilePath file_path =
      source_dir.GetPath().AppendASCII("dropped_oversized.pdf");
  base::File sparse_file(
      file_path, base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
  ASSERT_TRUE(sparse_file.IsValid());
  ASSERT_TRUE(
      sparse_file.SetLength(static_cast<int64_t>(kMaxFileAttachmentSize) + 1));
  sparse_file.Close();

  NSURL* file_url =
      [NSURL fileURLWithPath:base::SysUTF8ToNSString(file_path.value())];
  NSItemProvider* provider = MakeFileItemProvider(file_url, UTTypePDF);

  base::test::TestFuture<ComposeboxDroppedFileResult> future;
  LoadComposeboxDroppedFile(provider, /*is_pdf=*/true, future.GetCallback());
  ASSERT_TRUE(future.Wait());

  const ComposeboxDroppedFileResult& result = future.Get();
  EXPECT_EQ(result.status, ComposeboxDroppedFileStatus::kTooLarge);
  EXPECT_EQ(result.data, nil);
}

// Tests that a dropped directory under `UTTypeData` returns `kFailed`.
TEST_F(ComposeboxDragAndDropHelperTest, RejectsDirectory) {
  base::ScopedTempDir source_dir;
  ASSERT_TRUE(source_dir.CreateUniqueTempDir());
  base::FilePath bundle_path =
      source_dir.GetPath().AppendASCII("dropped_bundle");
  ASSERT_TRUE(base::CreateDirectory(bundle_path));
  ASSERT_TRUE(
      base::WriteFile(bundle_path.AppendASCII("nested.txt"), "nested payload"));
  NSURL* bundle_url =
      [NSURL fileURLWithPath:base::SysUTF8ToNSString(bundle_path.value())];
  NSItemProvider* provider = MakeFileItemProvider(bundle_url, UTTypeData);

  base::test::TestFuture<ComposeboxDroppedFileResult> future;
  LoadComposeboxDroppedFile(provider, /*is_pdf=*/false, future.GetCallback());
  ASSERT_TRUE(future.Wait());

  const ComposeboxDroppedFileResult& result = future.Get();
  EXPECT_EQ(result.status, ComposeboxDroppedFileStatus::kFailed);
  EXPECT_EQ(result.data, nil);
}

}  // namespace

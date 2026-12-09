// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/share_extension/model/share_extension_utils.h"

#import <Foundation/Foundation.h>

#import "base/apple/foundation_util.h"
#import "base/files/scoped_temp_dir.h"
#import "ios/chrome/browser/share_extension/model/parsed_share_extension_entry.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

class ShareExtensionUtilsTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
  }

  NSURL* WriteArchive(NSDictionary* dict) {
    NSError* error = nil;
    NSData* data = [NSKeyedArchiver archivedDataWithRootObject:dict
                                         requiringSecureCoding:NO
                                                         error:&error];
    EXPECT_EQ(error, nil);
    EXPECT_NE(data, nil);
    NSURL* file_url = base::apple::FilePathToNSURL(
        temp_dir_.GetPath().AppendASCII("item.archive"));
    EXPECT_TRUE([data writeToURL:file_url atomically:YES]);
    return file_url;
  }

  NSMutableDictionary* BaseValidEntry() {
    return [@{
      app_group::kShareItemURL : [NSURL URLWithString:@"https://example.com"],
      app_group::kShareItemTitle : @"Example",
      app_group::kShareItemDate : [NSDate date],
      app_group::kShareItemType : @(app_group::BOOKMARK_ITEM),
      app_group::kShareItemSource : app_group::kShareItemSourceShareExtension,
    } mutableCopy];
  }

 private:
  base::ScopedTempDir temp_dir_;
};

TEST_F(ShareExtensionUtilsTest, ParsesValidEntry) {
  NSURL* file_url = WriteArchive(BaseValidEntry());
  ParsedShareExtensionEntry* entry = PerformBlockingFileReadAndParse(file_url);
  EXPECT_TRUE([entry parsedEntryIsValid]);
  EXPECT_NSEQ(entry.url, [NSURL URLWithString:@"https://example.com"]);
  EXPECT_NSEQ(entry.title, @"Example");
}

TEST_F(ShareExtensionUtilsTest, IgnoresInvalidURLType) {
  NSMutableDictionary* dict = BaseValidEntry();
  dict[app_group::kShareItemURL] = @"https://example.com";
  NSURL* file_url = WriteArchive(dict);
  ParsedShareExtensionEntry* entry = PerformBlockingFileReadAndParse(file_url);
  EXPECT_EQ(entry.url, nil);
  EXPECT_FALSE([entry parsedEntryIsValid]);
}

TEST_F(ShareExtensionUtilsTest, IgnoresInvalidTitleType) {
  NSMutableDictionary* dict = BaseValidEntry();
  dict[app_group::kShareItemTitle] = @123;
  NSURL* file_url = WriteArchive(dict);
  ParsedShareExtensionEntry* entry = PerformBlockingFileReadAndParse(file_url);
  EXPECT_EQ(entry.title, nil);
  EXPECT_TRUE([entry parsedEntryIsValid]);
}

}  // namespace

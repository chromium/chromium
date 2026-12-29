// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_mediator_helper.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <string>
#import <utility>
#import <vector>

#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/drive/model/drive_list.h"
#import "ios/chrome/browser/web/model/choose_file/choose_file_event.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// Returns a file-selection event accepting `mime_types`.
ChooseFileEvent MakeChooseFileEvent(web::FakeWebState* web_state,
                                    std::vector<std::string> mime_types) {
  return ChooseFileEvent::Builder()
      .SetWebState(web_state)
      .SetAcceptMimeTypes(std::move(mime_types))
      .Build();
}

// Returns whether a downloadable Drive file with `mime_type` is enabled for
// `accepted_types`.
bool IsDownloadableFileEnabled(NSString* mime_type,
                               NSArray<UTType*>* accepted_types) {
  DriveItem item;
  item.identifier = @"file_id";
  item.name = @"file_name";
  item.can_download = true;
  item.mime_type = mime_type;
  return DriveFilePickerItemShouldBeEnabled(item, accepted_types,
                                            /*ignore_accepted_types=*/NO,
                                            /*for_composebox=*/NO);
}

// Returns `date` formatted into the subtitle string identified by `message_id`.
NSString* ExpectedSubtitle(int message_id, NSDate* date) {
  NSString* date_string =
      [NSDateFormatter localizedStringFromDate:date
                                     dateStyle:NSDateFormatterMediumStyle
                                     timeStyle:NSDateFormatterNoStyle];
  return l10n_util::GetNSStringF(message_id,
                                 base::SysNSStringToUTF16(date_string));
}

using DriveFilePickerMediatorHelperTest = PlatformTest;

// Tests that `video/*` maps to `UTTypeMovie` and enables downloadable video
// files while leaving audio and unrelated file types disabled.
TEST_F(DriveFilePickerMediatorHelperTest, VideoWildcardEnablesVideoItems) {
  web::FakeWebState web_state;
  NSArray<UTType*>* accepted_types =
      UTTypesAcceptedForEvent(MakeChooseFileEvent(&web_state, {"video/*"}));

  EXPECT_NSEQ(@[ UTTypeMovie ], accepted_types);
  EXPECT_TRUE(IsDownloadableFileEnabled(@"video/mp4", accepted_types));
  EXPECT_TRUE(IsDownloadableFileEnabled(@"video/quicktime", accepted_types));
  EXPECT_FALSE(IsDownloadableFileEnabled(@"audio/mpeg", accepted_types));
  EXPECT_FALSE(IsDownloadableFileEnabled(@"audio/mp4", accepted_types));
  EXPECT_FALSE(IsDownloadableFileEnabled(@"image/jpeg", accepted_types));
  EXPECT_FALSE(IsDownloadableFileEnabled(@"application/pdf", accepted_types));
}

// Tests that `audio/*` stays mapped to `UTTypeAudio` and enables downloadable
// audio files without enabling video or unrelated file types.
TEST_F(DriveFilePickerMediatorHelperTest, AudioWildcardEnablesAudioItems) {
  web::FakeWebState web_state;
  NSArray<UTType*>* accepted_types =
      UTTypesAcceptedForEvent(MakeChooseFileEvent(&web_state, {"audio/*"}));

  EXPECT_NSEQ(@[ UTTypeAudio ], accepted_types);
  EXPECT_TRUE(IsDownloadableFileEnabled(@"audio/mpeg", accepted_types));
  EXPECT_FALSE(IsDownloadableFileEnabled(@"video/mp4", accepted_types));
  EXPECT_FALSE(IsDownloadableFileEnabled(@"image/jpeg", accepted_types));
}

// Tests that a Recent item whose latest event is a user edit uses the
// "Modified by me" subtitle.
TEST_F(DriveFilePickerMediatorHelperTest, RecentSubtitleModifiedByMe) {
  NSDate* created_date = [NSDate dateWithTimeIntervalSince1970:1'700'000'000];
  NSDate* modified_date = [NSDate dateWithTimeIntervalSince1970:1'700'100'000];
  DriveItem item;
  item.mime_type = @"application/pdf";
  item.created_time = created_date;
  item.modified_by_me_time = modified_date;

  EXPECT_NSEQ(
      ExpectedSubtitle(IDS_IOS_DRIVE_FILE_PICKER_SUBTITLE_MODIFIED_BY_ME,
                       modified_date),
      DriveFilePickerItemSubtitleRecent(item));
}

// Tests that a newly created Recent item uses "Created" for Drive-native,
// shortcut, and empty-MIME items, and "Uploaded" for binary files, including
// client-side encrypted MIME types.
TEST_F(DriveFilePickerMediatorHelperTest, RecentSubtitleCreatedOrUploaded) {
  NSDate* created_date = [NSDate dateWithTimeIntervalSince1970:1'700'000'000];
  auto subtitle_for_mime = ^(NSString* mime_type) {
    DriveItem item;
    item.created_time = created_date;
    item.mime_type = mime_type;
    return DriveFilePickerItemSubtitleRecent(item);
  };
  NSString* expected_created = ExpectedSubtitle(
      IDS_IOS_DRIVE_FILE_PICKER_SUBTITLE_CREATED, created_date);
  NSString* expected_uploaded = ExpectedSubtitle(
      IDS_IOS_DRIVE_FILE_PICKER_SUBTITLE_UPLOADED, created_date);

  EXPECT_NSEQ(expected_created,
              subtitle_for_mime(@"application/vnd.google-apps.document"));
  EXPECT_NSEQ(expected_created,
              subtitle_for_mime(@"application/vnd.google-apps.shortcut"));
  EXPECT_NSEQ(
      expected_created,
      subtitle_for_mime(@"application/vnd.google-gsuite.document-blob"));
  EXPECT_NSEQ(
      expected_created,
      subtitle_for_mime(@"application/vnd.google-gsuite.encrypted; "
                        @"content=\"application/vnd.google-apps.document\""));
  EXPECT_NSEQ(expected_created, subtitle_for_mime(nil));

  EXPECT_NSEQ(expected_uploaded, subtitle_for_mime(@"application/pdf"));
  EXPECT_NSEQ(expected_uploaded,
              subtitle_for_mime(@"application/vnd.google-gsuite.encrypted; "
                                @"content=\"text/plain\""));
}

}  // namespace

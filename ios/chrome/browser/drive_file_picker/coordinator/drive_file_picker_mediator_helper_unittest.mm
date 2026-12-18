// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_mediator_helper.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <string>
#import <utility>
#import <vector>

#import "ios/chrome/browser/drive/model/drive_list.h"
#import "ios/chrome/browser/web/model/choose_file/choose_file_event.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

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

}  // namespace

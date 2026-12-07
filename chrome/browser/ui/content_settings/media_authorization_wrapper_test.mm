// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/content_settings/media_authorization_wrapper_test.h"

void MediaAuthorizationWrapperTest::SetMockMediaPermissionStatus(
    AVAuthorizationStatus status) {
  video_permission_status_ = status;
  audio_permission_status_ = status;
}

void MediaAuthorizationWrapperTest::SetMockMediaPermissionStatus(
    AVAuthorizationStatus video_status,
    AVAuthorizationStatus audio_status) {
  video_permission_status_ = video_status;
  audio_permission_status_ = audio_status;
}

AVAuthorizationStatus
MediaAuthorizationWrapperTest::AuthorizationStatusForMediaType(
    NSString* media_type) {
  if ([media_type isEqualToString:AVMediaTypeVideo]) {
    return video_permission_status_;
  }
  if ([media_type isEqualToString:AVMediaTypeAudio]) {
    return audio_permission_status_;
  }
  return AVAuthorizationStatusNotDetermined;
}

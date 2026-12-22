// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "remoting/host/mac/permission_utils.h"

#import <AVFoundation/AVFoundation.h>
#import <ApplicationServices/ApplicationServices.h>
#import <Foundation/Foundation.h>

#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "ui/base/cocoa/permissions_utils.h"

namespace remoting::mac {

bool CanInjectInput() {
  return AXIsProcessTrusted();
}

bool CanRecordScreen() {
  return ui::IsScreenCaptureAllowed();
}

void RequestScreenCapturePermission() {
  ui::TryPromptUserForScreenCapture();
}

bool CanCaptureAudio() {
  AVAuthorizationStatus auth_status =
      [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio];
  return auth_status == AVAuthorizationStatusAuthorized;
}

void RequestAudioCapturePermission(base::OnceCallback<void(bool)> callback) {
  auto task_runner = base::SequencedTaskRunner::GetCurrentDefault();
  __block auto block_callback = std::move(callback);
  [AVCaptureDevice
      requestAccessForMediaType:AVMediaTypeAudio
              completionHandler:^(BOOL granted) {
                task_runner->PostTask(
                    FROM_HERE,
                    base::BindOnce(std::move(block_callback), granted));
              }];
  return;
}

}  // namespace remoting::mac

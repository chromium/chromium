// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/media/webrtc/desktop_media_picker_manager.h"

#include <memory>

#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "content/public/browser/desktop_media_id.h"
#include "content/public/browser/web_contents.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

content::DesktopMediaID TabMediaId(int render_process_id, int frame_id) {
  return content::DesktopMediaID(
      content::DesktopMediaID::TYPE_WEB_CONTENTS,
      content::DesktopMediaID::kNullId,
      content::WebContentsMediaCaptureId(render_process_id, frame_id));
}

class DesktopMediaPickerManagerTest : public ChromeRenderViewHostTestHarness {
 protected:
  void TearDown() override {
    // The manager is a process-wide singleton. Don't leak a record into
    // other tests.
    manager()->TakeDialogAcceptedWhileActive(web_contents(),
                                             content::DesktopMediaID());
    ChromeRenderViewHostTestHarness::TearDown();
  }

  DesktopMediaPickerManager* manager() {
    return DesktopMediaPickerManager::Get();
  }
};

TEST_F(DesktopMediaPickerManagerTest, NothingRecorded) {
  EXPECT_FALSE(manager()->TakeDialogAcceptedWhileActive(web_contents(),
                                                        TabMediaId(1, 2)));
}

TEST_F(DesktopMediaPickerManagerTest, MatchingCaptureIsTakenOnce) {
  content::DesktopMediaID accepted = TabMediaId(1, 2);
  accepted.audio_share = true;
  manager()->OnDialogAcceptedWhileActive(web_contents(), accepted);

  // Fields that don't identify the captured surface are ignored.
  EXPECT_TRUE(manager()->TakeDialogAcceptedWhileActive(web_contents(),
                                                       TabMediaId(1, 2)));
  EXPECT_FALSE(manager()->TakeDialogAcceptedWhileActive(web_contents(),
                                                        TabMediaId(1, 2)));
}

TEST_F(DesktopMediaPickerManagerTest, OtherSurfaceDoesNotMatch) {
  manager()->OnDialogAcceptedWhileActive(web_contents(), TabMediaId(1, 2));
  EXPECT_FALSE(manager()->TakeDialogAcceptedWhileActive(web_contents(),
                                                        TabMediaId(1, 3)));
  // The record is cleared by the mismatched take as well.
  EXPECT_FALSE(manager()->TakeDialogAcceptedWhileActive(web_contents(),
                                                        TabMediaId(1, 2)));
}

TEST_F(DesktopMediaPickerManagerTest, OtherWebContentsDoesNotMatch) {
  std::unique_ptr<content::WebContents> other = CreateTestWebContents();
  manager()->OnDialogAcceptedWhileActive(other.get(), TabMediaId(1, 2));
  EXPECT_FALSE(manager()->TakeDialogAcceptedWhileActive(web_contents(),
                                                        TabMediaId(1, 2)));
}

TEST_F(DesktopMediaPickerManagerTest, ShowingAnotherPickerClearsRecord) {
  manager()->OnDialogAcceptedWhileActive(web_contents(), TabMediaId(1, 2));
  manager()->OnShowDialog(DesktopMediaPicker::Params());
  EXPECT_FALSE(manager()->TakeDialogAcceptedWhileActive(web_contents(),
                                                        TabMediaId(1, 2)));
}

}  // namespace

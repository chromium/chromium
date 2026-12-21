// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/scoped_feature_list.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/omnibox/common/omnibox_features.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "url/gurl.h"

class DrivePickerHostTest : public WebUIMochaBrowserTest {
 protected:
  DrivePickerHostTest() {
    set_test_loader_host(chrome::kChromeUIDrivePickerHostHost);
    scoped_feature_list_.InitAndEnableFeature(
        omnibox::kComposeboxDriveContextMenuOption);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(DrivePickerHostTest, App) {
  RunTest("drive_picker/drive_picker_host_app_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(DrivePickerHostTest, Sanitizer) {
  RunTest("drive_picker/drive_picker_sanitizer_test.js", "mocha.run()");
}

class DrivePickerHostUntrustedMochaTest : public WebUIMochaBrowserTest {
 protected:
  DrivePickerHostUntrustedMochaTest() {
    set_test_loader_host(chrome::kChromeUIDrivePickerHostHost);
    set_test_loader_scheme(content::kChromeUIUntrustedScheme);
    scoped_feature_list_.InitAndEnableFeature(
        omnibox::kComposeboxDriveContextMenuOption);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

using DrivePickerHostUntrustedMochaBrowserTest =
    DrivePickerHostUntrustedMochaTest;

IN_PROC_BROWSER_TEST_F(DrivePickerHostUntrustedMochaBrowserTest, UntrustedApp) {
  RunTest("drive_picker/drive_picker_untrusted_app_test.js", "mocha.run()");
}

// Regression test for crbug.com/597380226: Closure's modal dialog wrapper and
// picker iframe must not show a focus outline while loading, while interactive
// controls such as the fallback close button keep their focus ring.
IN_PROC_BROWSER_TEST_F(DrivePickerHostUntrustedMochaBrowserTest,
                       SuppressesPickerContainerOutline) {
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(content::NavigateToURL(
      contents, GURL(chrome::kChromeUIDrivePickerHostUntrustedURL)));
  contents->Focus();

  EXPECT_EQ("ok", content::EvalJs(contents, R"(
    (() => {
      const dialog = document.createElement('div');
      dialog.setAttribute('role', 'dialog');
      dialog.tabIndex = 0;

      const closeButton = document.createElement('span');
      closeButton.className = 'picker-dialog-title-close';
      closeButton.setAttribute('role', 'button');
      closeButton.tabIndex = 0;
      dialog.appendChild(closeButton);

      const frame = document.createElement('iframe');
      frame.className = 'picker-dialog-frame';
      frame.tabIndex = 0;
      dialog.appendChild(frame);

      document.body.appendChild(dialog);

      // Before `setDialogCss_()` adds `.picker-dialog`.
      dialog.focus();
      const beforeClass = getComputedStyle(dialog).outlineStyle;

      // After `setDialogCss_()` adds `.picker-dialog`.
      dialog.classList.add('picker-dialog');
      dialog.focus();
      const afterClass = getComputedStyle(dialog).outlineStyle;

      frame.focus();
      const frameOutline = getComputedStyle(frame).outlineStyle;

      // Control assertion: an interactive child still gets a focus ring.
      closeButton.focus();
      const closeOutline = getComputedStyle(closeButton).outlineStyle;

      if (beforeClass !== 'none' || afterClass !== 'none' ||
          frameOutline !== 'none' || closeOutline === 'none') {
        return `before=${beforeClass},after=${afterClass},` +
               `frame=${frameOutline},close=${closeOutline}`;
      }
      return 'ok';
    })()
  )"));
}

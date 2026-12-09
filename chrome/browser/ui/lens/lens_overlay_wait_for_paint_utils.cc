// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/lens/lens_overlay_wait_for_paint_utils.h"

#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"

namespace lens {

void WaitForPaint(BrowserWindowInterface* browser,
                  const GURL& url,
                  ui::mojom::WindowOpenDisposition disposition,
                  int browser_test_flags) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser, url, disposition, browser_test_flags));
  content::WaitForCopyableViewInWebContents(
      browser->GetTabStripModel()->GetActiveTab()->GetContents());
}

}  // namespace lens

// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/test_support/interactive_glic_test.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "content/public/test/browser_test.h"

namespace glic {

class GlicUiInteractiveUiTest : public test::InteractiveGlicTest {
 public:
  GlicUiInteractiveUiTest() = default;
  ~GlicUiInteractiveUiTest() override = default;

  auto WaitForMockElementChecked(const DeepQuery& where, bool checked) {
    return Do([this, where, checked]() {
      content::RenderFrameHost* frame = FindGlicGuestMainFrame();
      ASSERT_TRUE(frame);
      auto result =
          content::EvalJs(frame, content::JsReplace(R"js(
        (async () => {
          return new Promise((resolve) => {
            const check = () => {
              const el = document.querySelector($1);
              if (el && el.checked === $2) {
                resolve(true);
              } else {
                setTimeout(check, 100);
              }
            };
            check();
          });
        })()
      )js",
                                                    where[0], checked));
      EXPECT_EQ(true, result);
    });
  }
};

// TODO(crbug.com/454087646): Not reliable yet.
IN_PROC_BROWSER_TEST_F(GlicUiInteractiveUiTest,
                       CanNotAttachWithMinimizedBrowser) {
  RunTestSequence(
      OpenGlic(GlicInstrumentMode::kHostAndContents), Detach(),
      WaitForMockElementChecked({"#canAttachCheckbox"}, true), Do([&]() {
        BrowserView::GetBrowserViewForBrowser(browser())->Minimize();
      }),
      WaitForMockElementChecked({"#canAttachCheckbox"}, false));
}

}  // namespace glic

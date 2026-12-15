// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string_view>

#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/base/base_window.h"

namespace glic {

class GlicUiBrowserTest : public GlicBrowserTest {
 public:
  GlicUiBrowserTest() { SetGlicPagePath("/glic/test_client/index.html"); }
  ~GlicUiBrowserTest() override = default;

  [[nodiscard]] TestResult<> WaitForMockElementChecked(
      GlicInstanceImpl* instance,
      std::string_view selector,
      bool checked) {
    return RunUntilEqual<bool>(
        [&]() {
          content::RenderFrameHost* frame =
              instance->host().GetGuestMainFrame();
          if (!frame) {
            return false;
          }
          auto result = content::EvalJs(frame, content::JsReplace(
                                                   R"js((() => {
                           const el = document.querySelector($1);
                           return !!el && el.checked === $2;
                         })())js",
                                                   selector, checked));
          return result.is_ok() && result.ExtractBool();
        },
        true, "Timeout waiting for mock element checked state");
  }
};

IN_PROC_BROWSER_TEST_F(GlicUiBrowserTest, CanNotAttachWithMinimizedBrowser) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  RegisterConversation(instance, "conversation_id_default");
  instance->host().DetachPanel();
  ASSERT_TRUE(RunUntil([instance]() { return instance->IsDetached(); },
                       "Failed to wait for Glic to detach"));
  ASSERT_OK(WaitForMockElementChecked(instance, "#canAttachCheckbox", true));
  GetBrowser()->GetWindow()->Minimize();
  ASSERT_OK(WaitForMockElementChecked(instance, "#canAttachCheckbox", false));
}

}  // namespace glic

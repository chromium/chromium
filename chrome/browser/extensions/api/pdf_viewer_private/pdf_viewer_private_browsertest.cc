// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/extensions/api/pdf_viewer_private/pdf_viewer_private_api.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/api_test_utils.h"

namespace glic {

namespace {

class PdfViewerPrivateBrowserTestGlicEnabled : public GlicBrowserTest {
 public:
  PdfViewerPrivateBrowserTestGlicEnabled() {
    SetGlicPagePath("/glic/test_client/index.html");
  }
  ~PdfViewerPrivateBrowserTestGlicEnabled() override = default;

 private:
  base::test::ScopedFeatureList feature_list_{features::kPdfGlicSummarize};
};

IN_PROC_BROWSER_TEST_F(PdfViewerPrivateBrowserTestGlicEnabled, GlicSummarize) {
  auto* tab = GetTabListInterface()->GetActiveTab();
  auto function =
      base::MakeRefCounted<extensions::PdfViewerPrivateGlicSummarizeFunction>();
  function->SetRenderFrameHost(tab->GetContents()->GetPrimaryMainFrame());

  auto expected = extensions::api_test_utils::RunFunctionAndReturnExpected(
      function.get(), "[]", GetProfile());
  EXPECT_TRUE(expected.has_value());
  EXPECT_OK(
      WaitForSidePanelState(tab, GlicSidePanelCoordinator::State::kShown));
}

IN_PROC_BROWSER_TEST_F(PdfViewerPrivateBrowserTestGlicEnabled,
                       GlicSummarizeUnconsented) {
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);

  auto* tab = GetTabListInterface()->GetActiveTab();
  auto function =
      base::MakeRefCounted<extensions::PdfViewerPrivateGlicSummarizeFunction>();
  function->SetRenderFrameHost(tab->GetContents()->GetPrimaryMainFrame());

  auto expected = extensions::api_test_utils::RunFunctionAndReturnExpected(
      function.get(), "[]", GetProfile());
  EXPECT_TRUE(expected.has_value());
  EXPECT_OK(
      WaitForSidePanelState(tab, GlicSidePanelCoordinator::State::kShown));

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));

  std::string invocation_log;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    content::WebContents* guest = instance->host().web_client_contents();
    if (!guest) {
      return false;
    }
    auto result = content::EvalJs(
        guest, "document.getElementById('invocationLog')?.textContent ?? ''");
    if (!result.is_string()) {
      return false;
    }
    invocation_log = result.ExtractString();
    return invocation_log.find("invoke(") != std::string::npos;
  }));
  EXPECT_NE(invocation_log.find("\"freOverride\": 3"), std::string::npos)
      << invocation_log;
  EXPECT_NE(invocation_log.find("\"autoSubmit\": true"), std::string::npos)
      << invocation_log;
}

using PdfViewerPrivateBrowserTestGlicDisabled = InProcessBrowserTest;

IN_PROC_BROWSER_TEST_F(PdfViewerPrivateBrowserTestGlicDisabled, GlicSummarize) {
  auto* tab = GetTabListInterface()->GetActiveTab();
  auto function =
      base::MakeRefCounted<extensions::PdfViewerPrivateGlicSummarizeFunction>();
  function->SetRenderFrameHost(tab->GetContents()->GetPrimaryMainFrame());

  std::string error = extensions::api_test_utils::RunFunctionAndReturnError(
      function.get(), "[]", GetProfile());
  EXPECT_EQ("Glic is not enabled.", error);
}

}  // namespace
}  // namespace glic

// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <variant>
#include <vector>

#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/string_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/permissions/system/system_permission_settings.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/permissions/features.h"
#include "components/permissions/permission_prompt_observer.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/test/permission_request_observer.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/blink/public/common/features_generated.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

namespace {

class TestPermissionPromptObserver
    : public permissions::PermissionPromptObserver::Observer {
 public:
  TestPermissionPromptObserver() = default;
  ~TestPermissionPromptObserver() override = default;

  void OnPermissionPromptChanged(bool is_showing,
                                 const gfx::Size& prompt_size) override {
    is_showing_history_.push_back(is_showing);
    sizes_.push_back(prompt_size);
  }

  const std::vector<bool>& is_showing_history() const {
    return is_showing_history_;
  }
  const std::vector<gfx::Size>& sizes() const { return sizes_; }

 private:
  std::vector<bool> is_showing_history_;
  std::vector<gfx::Size> sizes_;
};

}  // namespace

class EmbeddedPermissionPromptUiTest : public DialogBrowserTest {
 public:
  void SetUpOnMainThread() override {
    DialogBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    set_baseline("5591772");
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void ShowUi(const std::string& name) override {
    // The test name matches the element id to click.
    std::string element_id;
    base::ReplaceChars(name, "_", "-", &element_id);

    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), embedded_https_test_server().GetURL(
                       "example.com", "/permissions/permission_element.html")));

    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    permissions::PermissionRequestManager* manager =
        permissions::PermissionRequestManager::FromWebContents(web_contents);
    manager->set_requesting_origin_for_testing(GURL("https://example.com"));

    permissions::PermissionRequestObserver observer(web_contents);

    ASSERT_TRUE(content::ExecJs(
        web_contents, content::JsReplace("clickById($1)", element_id)));

    observer.Wait();
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
};

class DefaultParamEmbeddedPermissionPromptUiTest
    : public EmbeddedPermissionPromptUiTest {
 public:
  DefaultParamEmbeddedPermissionPromptUiTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{blink::features::kGeolocationElement, {}},
         {blink::features::kUserMediaElement, {}},
         {blink::features::kUserMediaElementLegacy, {}},
         {blink::features::kBypassPepcSecurityForTesting, {}}},
        {});
  }
};

IN_PROC_BROWSER_TEST_F(DefaultParamEmbeddedPermissionPromptUiTest,
                       InvokeUi_camera) {
  ShowAndVerifyUi();
}
IN_PROC_BROWSER_TEST_F(DefaultParamEmbeddedPermissionPromptUiTest,
                       InvokeUi_microphone) {
  ShowAndVerifyUi();
}
IN_PROC_BROWSER_TEST_F(DefaultParamEmbeddedPermissionPromptUiTest,
                       InvokeUi_camera_microphone) {
  ShowAndVerifyUi();
}

// Regression test for crbug.com/562105979: Verify clicking an embedded
// permission element in a non-tab WebContents does not crash and shows no
// prompt.
IN_PROC_BROWSER_TEST_F(DefaultParamEmbeddedPermissionPromptUiTest,
                       NonTabWebContentsDoesNotShowPrompt) {
  std::unique_ptr<content::WebContents> non_tab_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(GetProfile()));
  permissions::PermissionRequestManager::CreateForWebContents(
      non_tab_contents.get());
  ASSERT_EQ(nullptr,
            tabs::TabInterface::MaybeGetFromContents(non_tab_contents.get()));

  ASSERT_TRUE(content::NavigateToURL(
      non_tab_contents.get(),
      embedded_https_test_server().GetURL(
          "example.com", "/permissions/permission_element.html")));
  permissions::PermissionRequestManager::FromWebContents(non_tab_contents.get())
      ->set_requesting_origin_for_testing(GURL("https://example.com"));

  permissions::PermissionRequestObserver observer(non_tab_contents.get());
  ASSERT_TRUE(content::ExecJs(non_tab_contents.get(), "clickById('camera')"));
  observer.Wait();

  EXPECT_FALSE(observer.request_shown());
  EXPECT_TRUE(observer.is_view_recreate_failed());
}

// Regression test for b/593013936: Verify accepting an embedded permission
// prompt (which closes the view via PrepareToClose()) notifies
// PermissionPromptObserver with is_showing = false exactly once.
IN_PROC_BROWSER_TEST_F(DefaultParamEmbeddedPermissionPromptUiTest,
                       NotifiesPermissionPromptObserverOnAccept) {
  // Ensure OS-level microphone permission is treated as allowed so Accept()
  // finalizes the embedded prompt flow instead of transitioning to an OS
  // permission prompt on macOS.
  system_permission_settings::ScopedSettingsForTesting scoped_system_permission(
      ContentSettingsType::MEDIASTREAM_MIC, /*blocked=*/false);

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  permissions::PermissionPromptObserver::CreateForWebContents(web_contents);
  permissions::PermissionPromptObserver* prompt_observer =
      permissions::PermissionPromptObserver::FromWebContents(web_contents);

  TestPermissionPromptObserver test_observer;
  base::ScopedObservation<permissions::PermissionPromptObserver,
                          permissions::PermissionPromptObserver::Observer>
      observation{&test_observer};
  observation.Observe(prompt_observer);

  ShowUi("microphone");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !test_observer.is_showing_history().empty() &&
           test_observer.is_showing_history().back();
  }));
  EXPECT_FALSE(test_observer.sizes().back().IsEmpty());

  const size_t showing_notifications =
      test_observer.is_showing_history().size();
  permissions::PermissionRequestManager::FromWebContents(web_contents)
      ->Accept(/*prompt_options=*/std::monostate());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return test_observer.is_showing_history().size() > showing_notifications &&
           !test_observer.is_showing_history().back();
  }));

  // Flush pending widget close/destroy tasks and ensure is_showing=false was
  // only sent once and no spurious is_showing=true followed.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(showing_notifications + 1,
            test_observer.is_showing_history().size());
  EXPECT_FALSE(test_observer.is_showing_history().back());
  EXPECT_EQ(gfx::Size(), test_observer.sizes().back());
}

class WindowMiddleEmbeddedPermissionPromptUiTest
    : public EmbeddedPermissionPromptUiTest {
 public:
  WindowMiddleEmbeddedPermissionPromptUiTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {
            {blink::features::kGeolocationElement, {}},
            {blink::features::kUserMediaElement, {}},
            {blink::features::kUserMediaElementLegacy, {}},
            {blink::features::kBypassPepcSecurityForTesting, {}},
            {permissions::features::kPermissionElementPromptPositioning,
             {{"PermissionElementPromptPositioningParam", "window_middle"}}},
        },
        {});
  }
};

IN_PROC_BROWSER_TEST_F(WindowMiddleEmbeddedPermissionPromptUiTest,
                       InvokeUi_camera) {
  ShowAndVerifyUi();
}
IN_PROC_BROWSER_TEST_F(WindowMiddleEmbeddedPermissionPromptUiTest,
                       InvokeUi_microphone) {
  ShowAndVerifyUi();
}
IN_PROC_BROWSER_TEST_F(WindowMiddleEmbeddedPermissionPromptUiTest,
                       InvokeUi_camera_microphone) {
  ShowAndVerifyUi();
}

class NearElementEmbeddedPermissionPromptUiTest
    : public EmbeddedPermissionPromptUiTest {
 public:
  NearElementEmbeddedPermissionPromptUiTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {
            {blink::features::kGeolocationElement, {}},
            {blink::features::kUserMediaElement, {}},
            {blink::features::kUserMediaElementLegacy, {}},
            {blink::features::kBypassPepcSecurityForTesting, {}},
            {permissions::features::kPermissionElementPromptPositioning,
             {{"PermissionElementPromptPositioningParam", "near_element"}}},
        },
        {});
  }
};

IN_PROC_BROWSER_TEST_F(NearElementEmbeddedPermissionPromptUiTest,
                       InvokeUi_camera) {
  ShowAndVerifyUi();
}
IN_PROC_BROWSER_TEST_F(NearElementEmbeddedPermissionPromptUiTest,
                       InvokeUi_microphone) {
  ShowAndVerifyUi();
}
IN_PROC_BROWSER_TEST_F(NearElementEmbeddedPermissionPromptUiTest,
                       InvokeUi_camera_microphone) {
  ShowAndVerifyUi();
}

class LegacyPromptEmbeddedPermissionPromptUiTest
    : public EmbeddedPermissionPromptUiTest {
 public:
  LegacyPromptEmbeddedPermissionPromptUiTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {
            {blink::features::kGeolocationElement, {}},
            {blink::features::kUserMediaElement, {}},
            {blink::features::kUserMediaElementLegacy, {}},
            {blink::features::kBypassPepcSecurityForTesting, {}},
            {permissions::features::kPermissionElementPromptPositioning,
             {{"PermissionElementPromptPositioningParam", "legacy_prompt"}}},
        },
        {});
  }
};

IN_PROC_BROWSER_TEST_F(LegacyPromptEmbeddedPermissionPromptUiTest,
                       InvokeUi_camera) {
  ShowAndVerifyUi();
}
IN_PROC_BROWSER_TEST_F(LegacyPromptEmbeddedPermissionPromptUiTest,
                       InvokeUi_microphone) {
  ShowAndVerifyUi();
}
IN_PROC_BROWSER_TEST_F(LegacyPromptEmbeddedPermissionPromptUiTest,
                       InvokeUi_camera_microphone) {
  ShowAndVerifyUi();
}

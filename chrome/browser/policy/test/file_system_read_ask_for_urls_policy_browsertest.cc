// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string_view>
#include <utility>

#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/values.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "content/public/browser/file_system_access_permission_context.h"
#include "content/public/browser/file_system_access_permission_grant.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/file_system_chooser_test_helpers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace policy {

namespace {

using AccessTrigger = content::FileSystemAccessPermissionContext::AccessTrigger;
using HandleType = content::FileSystemAccessPermissionContext::HandleType;
using blink::mojom::PermissionStatus;

}  // namespace

class FileSystemReadAskForUrlsPolicyTest : public PolicyTest {
 protected:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  content::FileSystemAccessPermissionContext* GetPermissionContext() {
    return chrome_test_utils::GetProfile(this)
        ->GetFileSystemAccessPermissionContext();
  }

  HostContentSettingsMap* GetContentSettings() {
    return HostContentSettingsMapFactory::GetForProfile(
        chrome_test_utils::GetProfile(this));
  }

  void SetAskForUrlsPolicy(base::ListValue urls) {
    PolicyMap policies;
    SetPolicy(&policies, key::kFileSystemReadAskForUrls,
              base::Value(std::move(urls)));
    UpdateProviderPolicy(policies);
  }

  void ExpectOpenFilePickerResult(
      const GURL& url,
      std::string_view expected_error,
      ui::SelectFileDialog::Type expected_dialog_type) {
    SCOPED_TRACE(url);
    content::WebContents* web_contents =
        chrome_test_utils::GetActiveWebContents(this);
    ASSERT_TRUE(content::NavigateToURL(web_contents, url));

    // `dialog_params` must outlive `scoped_factory`.
    content::SelectFileDialogParams dialog_params;
    ui::ScopedSetSelectFileDialogFactory scoped_factory(
        std::make_unique<content::CancellingSelectFileDialogFactory>(
            &dialog_params));

    content::EvalJsResult result = content::EvalJs(web_contents, R"JS(
      (async () => {
        try {
          await window.showOpenFilePicker();
          return 'resolved';
        } catch (e) {
          return e.name;
        }
      })()
    )JS");
    ASSERT_TRUE(result.is_string()) << result;
    EXPECT_EQ(result.ExtractString(), expected_error);
    EXPECT_EQ(dialog_params.type, expected_dialog_type);
  }

  void ExpectOpenFilePickerAllowed(const GURL& url) {
    ExpectOpenFilePickerResult(url, "AbortError",
                               ui::SelectFileDialog::SELECT_OPEN_FILE);
  }

  void ExpectOpenFilePickerBlocked(const GURL& url) {
    ExpectOpenFilePickerResult(url, "NotAllowedError",
                               ui::SelectFileDialog::SELECT_NONE);
  }
};

IN_PROC_BROWSER_TEST_F(FileSystemReadAskForUrlsPolicyTest,
                       OverridesBlockAndRefreshesDynamically) {
  content::FileSystemAccessPermissionContext* permission_context =
      GetPermissionContext();
  ASSERT_NE(permission_context, nullptr);

  const GURL a_url =
      embedded_https_test_server().GetURL("a.com", "/title1.html");
  const GURL sub_a_url =
      embedded_https_test_server().GetURL("sub.a.com", "/title1.html");
  const GURL b_url =
      embedded_https_test_server().GetURL("b.com", "/title1.html");
  const url::Origin a_origin = url::Origin::Create(a_url);
  const url::Origin sub_a_origin = url::Origin::Create(sub_a_url);
  const url::Origin b_origin = url::Origin::Create(b_url);

  // Seed default and per-origin BLOCK settings so the policy must override
  // both.
  GetContentSettings()->SetDefaultContentSetting(
      ContentSettingsType::FILE_SYSTEM_READ_GUARD, CONTENT_SETTING_BLOCK);
  GetContentSettings()->SetContentSettingDefaultScope(
      a_url, a_url, ContentSettingsType::FILE_SYSTEM_READ_GUARD,
      CONTENT_SETTING_BLOCK);

  // Without the policy, read access is blocked for both origins.
  EXPECT_FALSE(permission_context->CanObtainReadPermission(a_origin));
  EXPECT_FALSE(permission_context->CanObtainReadPermission(b_origin));
  ExpectOpenFilePickerBlocked(a_url);

  // Allowlist `a_origin` via FileSystemReadAskForUrls.
  SetAskForUrlsPolicy(base::ListValue().Append(a_origin.Serialize()));

  EXPECT_TRUE(permission_context->CanObtainReadPermission(a_origin));
  EXPECT_FALSE(permission_context->CanObtainReadPermission(b_origin));
  // Keep grant handles temporary so they release from `origin_state` before
  // subsequent policy updates.
  const content::PathInfo file_path(FILE_PATH_LITERAL("/foo/bar"));
  const content::PathInfo dir_path(FILE_PATH_LITERAL("/baz"));
  EXPECT_EQ(permission_context
                ->GetReadPermissionGrant(a_origin, file_path, HandleType::kFile,
                                         AccessTrigger::kOpen)
                ->GetStatus(),
            PermissionStatus::GRANTED);
  EXPECT_EQ(
      permission_context
          ->GetReadPermissionGrant(a_origin, dir_path, HandleType::kDirectory,
                                   AccessTrigger::kOpen)
          ->GetStatus(),
      PermissionStatus::ASK);
  EXPECT_EQ(permission_context
                ->GetReadPermissionGrant(b_origin, file_path, HandleType::kFile,
                                         AccessTrigger::kOpen)
                ->GetStatus(),
            PermissionStatus::DENIED);
  ExpectOpenFilePickerAllowed(a_url);
  ExpectOpenFilePickerBlocked(b_url);

  // Dynamically switch the policy to allowlist `b_origin` instead.
  SetAskForUrlsPolicy(base::ListValue().Append(b_origin.Serialize()));

  EXPECT_FALSE(permission_context->CanObtainReadPermission(a_origin));
  EXPECT_TRUE(permission_context->CanObtainReadPermission(b_origin));
  ExpectOpenFilePickerAllowed(b_url);
  ExpectOpenFilePickerBlocked(a_url);

  // Dynamically switch the policy to a subdomain wildcard pattern.
  SetAskForUrlsPolicy(base::ListValue().Append("[*.]a.com"));

  EXPECT_TRUE(permission_context->CanObtainReadPermission(sub_a_origin));
  EXPECT_FALSE(permission_context->CanObtainReadPermission(b_origin));
  ExpectOpenFilePickerAllowed(sub_a_url);
  ExpectOpenFilePickerBlocked(b_url);

  // Clear the policy and verify all origins return to blocked.
  UpdateProviderPolicy(PolicyMap());

  EXPECT_FALSE(permission_context->CanObtainReadPermission(a_origin));
  EXPECT_FALSE(permission_context->CanObtainReadPermission(sub_a_origin));
  EXPECT_FALSE(permission_context->CanObtainReadPermission(b_origin));
  EXPECT_EQ(permission_context
                ->GetReadPermissionGrant(a_origin, file_path, HandleType::kFile,
                                         AccessTrigger::kOpen)
                ->GetStatus(),
            PermissionStatus::DENIED);
  ExpectOpenFilePickerBlocked(sub_a_url);
  ExpectOpenFilePickerBlocked(b_url);
}

}  // namespace policy

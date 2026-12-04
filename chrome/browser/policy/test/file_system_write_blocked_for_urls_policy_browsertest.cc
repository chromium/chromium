// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <initializer_list>
#include <memory>
#include <string_view>
#include <utility>

#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/test_future.h"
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
#include "content/public/browser/render_frame_host.h"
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

class FileSystemWriteBlockedForUrlsPolicyTest : public PolicyTest {
 protected:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void SetBlockedUrlsPolicy(std::initializer_list<const char*> patterns) {
    base::ListValue blocked_urls;
    for (const char* pattern : patterns) {
      blocked_urls.Append(pattern);
    }
    PolicyMap policies;
    SetPolicy(&policies, key::kFileSystemWriteBlockedForUrls,
              base::Value(std::move(blocked_urls)));
    UpdateProviderPolicy(policies);
  }

  void ExpectPickerResult(const GURL& url,
                          std::string_view script,
                          std::string_view expected_error,
                          ui::SelectFileDialog::Type expected_dialog_type) {
    content::WebContents* web_contents =
        chrome_test_utils::GetActiveWebContents(this);
    ASSERT_TRUE(content::NavigateToURL(web_contents, url));

    // `params` must outlive `scoped_factory` because
    // `CancellingSelectFileDialogFactory` holds a `raw_ptr` to `params`.
    content::SelectFileDialogParams params;
    ui::ScopedSetSelectFileDialogFactory scoped_factory(
        std::make_unique<content::CancellingSelectFileDialogFactory>(&params));

    EXPECT_EQ(expected_error, content::EvalJs(web_contents, script));
    EXPECT_EQ(expected_dialog_type, params.type);
  }
};

IN_PROC_BROWSER_TEST_F(FileSystemWriteBlockedForUrlsPolicyTest,
                       BlocksExactAndSubdomainOriginsWithDynamicRefresh) {
  Profile* profile = chrome_test_utils::GetProfile(this);
  content::FileSystemAccessPermissionContext* permission_context =
      profile->GetFileSystemAccessPermissionContext();
  ASSERT_TRUE(permission_context);

  const GURL a_url =
      embedded_https_test_server().GetURL("a.com", "/empty.html");
  const GURL sub_b_url =
      embedded_https_test_server().GetURL("sub.b.com", "/empty.html");
  const GURL c_url =
      embedded_https_test_server().GetURL("c.com", "/empty.html");

  const url::Origin a_origin = url::Origin::Create(a_url);
  const url::Origin sub_b_origin = url::Origin::Create(sub_b_url);
  const url::Origin c_origin = url::Origin::Create(c_url);

  // Baseline when policy is unset: write access is permitted to prompt.
  EXPECT_TRUE(permission_context->CanObtainWritePermission(a_origin));
  EXPECT_TRUE(permission_context->CanObtainWritePermission(sub_b_origin));
  EXPECT_TRUE(permission_context->CanObtainWritePermission(c_origin));
  static constexpr char kSaveFilePickerScript[] =
      "window.showSaveFilePicker().then(() => 'RESOLVED', e => e.name)";
  ASSERT_NO_FATAL_FAILURE(
      ExpectPickerResult(a_url, kSaveFilePickerScript, "AbortError",
                         ui::SelectFileDialog::SELECT_SAVEAS_FILE));

  // Apply exact and wildcard subdomain blocks.
  SetBlockedUrlsPolicy({"https://a.com", "[*.]b.com"});

  EXPECT_FALSE(permission_context->CanObtainWritePermission(a_origin));
  EXPECT_FALSE(permission_context->CanObtainWritePermission(sub_b_origin));
  EXPECT_TRUE(permission_context->CanObtainWritePermission(c_origin));

  ASSERT_NO_FATAL_FAILURE(
      ExpectPickerResult(a_url, kSaveFilePickerScript, "NotAllowedError",
                         ui::SelectFileDialog::SELECT_NONE));
  ASSERT_NO_FATAL_FAILURE(
      ExpectPickerResult(sub_b_url, kSaveFilePickerScript, "NotAllowedError",
                         ui::SelectFileDialog::SELECT_NONE));
  ASSERT_NO_FATAL_FAILURE(
      ExpectPickerResult(c_url, kSaveFilePickerScript, "AbortError",
                         ui::SelectFileDialog::SELECT_SAVEAS_FILE));

  // Read-write directory picker is blocked, while read-only remains allowed.
  static constexpr char kReadWriteDirPickerScript[] =
      "window.showDirectoryPicker({mode: 'readwrite'})"
      ".then(() => 'RESOLVED', e => e.name)";
  ASSERT_NO_FATAL_FAILURE(
      ExpectPickerResult(a_url, kReadWriteDirPickerScript, "NotAllowedError",
                         ui::SelectFileDialog::SELECT_NONE));
  static constexpr char kReadDirPickerScript[] =
      "window.showDirectoryPicker({mode: 'read'})"
      ".then(() => 'RESOLVED', e => e.name)";
  ASSERT_NO_FATAL_FAILURE(
      ExpectPickerResult(a_url, kReadDirPickerScript, "AbortError",
                         ui::SelectFileDialog::SELECT_FOLDER));

  // Incognito/OTR profile inherits the managed block policy.
  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  content::FileSystemAccessPermissionContext* otr_permission_context =
      otr_profile->GetFileSystemAccessPermissionContext();
  ASSERT_TRUE(otr_permission_context);
  EXPECT_FALSE(otr_permission_context->CanObtainWritePermission(a_origin));
  EXPECT_TRUE(otr_permission_context->CanObtainWritePermission(c_origin));

  // Clearing the policy dynamically restores write access.
  UpdateProviderPolicy(PolicyMap());

  EXPECT_TRUE(permission_context->CanObtainWritePermission(a_origin));
  EXPECT_TRUE(permission_context->CanObtainWritePermission(sub_b_origin));
  ASSERT_NO_FATAL_FAILURE(
      ExpectPickerResult(a_url, kSaveFilePickerScript, "AbortError",
                         ui::SelectFileDialog::SELECT_SAVEAS_FILE));
}

IN_PROC_BROWSER_TEST_F(FileSystemWriteBlockedForUrlsPolicyTest,
                       OverridesUserSettingAndDeniesPermissionGrants) {
  Profile* profile = chrome_test_utils::GetProfile(this);
  content::FileSystemAccessPermissionContext* permission_context =
      profile->GetFileSystemAccessPermissionContext();
  ASSERT_TRUE(permission_context);

  const GURL a_url =
      embedded_https_test_server().GetURL("a.com", "/empty.html");
  const url::Origin a_origin = url::Origin::Create(a_url);

  // Pre-seed a user-level ASK setting to verify policy precedence.
  HostContentSettingsMapFactory::GetForProfile(profile)
      ->SetContentSettingDefaultScope(
          a_url, GURL(), ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
          CONTENT_SETTING_ASK);

  // Navigate without invoking `EvalJs()` so the frame has no transient user
  // activation; if the policy check were absent, `RequestPermission()`
  // would return `kNoUserActivation` synchronously instead of opening a
  // permission prompt.
  ASSERT_TRUE(content::NavigateToURL(
      chrome_test_utils::GetActiveWebContents(this), a_url));

  scoped_refptr<content::FileSystemAccessPermissionGrant> existing_grant =
      permission_context->GetWritePermissionGrant(
          a_origin, content::PathInfo(FILE_PATH_LITERAL("/foo/bar")),
          content::FileSystemAccessPermissionContext::HandleType::kFile,
          content::FileSystemAccessPermissionContext::AccessTrigger::kOpen);
  EXPECT_EQ(existing_grant->GetStatus(), blink::mojom::PermissionStatus::ASK);

  SetBlockedUrlsPolicy({"https://a.com"});

  EXPECT_FALSE(permission_context->CanObtainWritePermission(a_origin));

  content::RenderFrameHost* rfh =
      chrome_test_utils::GetActiveWebContents(this)->GetPrimaryMainFrame();
  base::test::TestFuture<
      content::FileSystemAccessPermissionGrant::PermissionRequestOutcome>
      future;
  existing_grant->RequestPermission(
      rfh->GetGlobalId(),
      content::FileSystemAccessPermissionGrant::UserActivationState::kRequired,
      future.GetCallback());
  EXPECT_EQ(future.Get(),
            content::FileSystemAccessPermissionGrant::PermissionRequestOutcome::
                kBlockedByContentSetting);
  EXPECT_EQ(existing_grant->GetStatus(),
            blink::mojom::PermissionStatus::DENIED);

  scoped_refptr<content::FileSystemAccessPermissionGrant> blocked_save_grant =
      permission_context->GetWritePermissionGrant(
          a_origin, content::PathInfo(FILE_PATH_LITERAL("/foo/baz")),
          content::FileSystemAccessPermissionContext::HandleType::kFile,
          content::FileSystemAccessPermissionContext::AccessTrigger::kSave);
  EXPECT_EQ(blocked_save_grant->GetStatus(),
            blink::mojom::PermissionStatus::DENIED);

  const url::Origin c_origin = url::Origin::Create(
      embedded_https_test_server().GetURL("c.com", "/empty.html"));
  scoped_refptr<content::FileSystemAccessPermissionGrant> unblocked_grant =
      permission_context->GetWritePermissionGrant(
          c_origin, content::PathInfo(FILE_PATH_LITERAL("/foo/qux")),
          content::FileSystemAccessPermissionContext::HandleType::kFile,
          content::FileSystemAccessPermissionContext::AccessTrigger::kOpen);
  EXPECT_EQ(unblocked_grant->GetStatus(), blink::mojom::PermissionStatus::ASK);
}

}  // namespace policy

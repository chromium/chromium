// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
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

constexpr char kOpenFilePickerJs[] =
    "window.showOpenFilePicker().then(() => 'Resolved', e => e.name)";
constexpr char kSaveFilePickerJs[] =
    "window.showSaveFilePicker().then(() => 'Resolved', e => e.name)";
constexpr char kDirectoryPickerJs[] =
    "window.showDirectoryPicker().then(() => 'Resolved', e => e.name)";
constexpr char kReadWriteDirectoryPickerJs[] =
    "window.showDirectoryPicker({mode: 'readwrite'}).then(() => 'Resolved', e "
    "=> e.name)";

struct PickerCase {
  std::string_view js_expression;
  ui::SelectFileDialog::Type expected_dialog;
};

constexpr PickerCase kPickerCases[] = {
    {kOpenFilePickerJs, ui::SelectFileDialog::SELECT_OPEN_FILE},
    {kSaveFilePickerJs, ui::SelectFileDialog::SELECT_SAVEAS_FILE},
    {kDirectoryPickerJs, ui::SelectFileDialog::SELECT_FOLDER},
    {kReadWriteDirectoryPickerJs, ui::SelectFileDialog::SELECT_FOLDER},
};

}  // namespace

class DefaultFileSystemReadGuardSettingPolicyTest : public PolicyTest {
 protected:
  struct PickerAttemptResult {
    std::string result;
    ui::SelectFileDialog::Type dialog_type = ui::SelectFileDialog::SELECT_NONE;
  };

  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    test_url_ = embedded_test_server()->GetURL("/empty.html");
    ASSERT_TRUE(NavigateToUrl(test_url_, this));
    ASSERT_EQ(test_url_, GetWebContents()->GetLastCommittedURL());
  }

  content::WebContents* GetWebContents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  HostContentSettingsMap* GetHostContentSettingsMap() {
    return HostContentSettingsMapFactory::GetForProfile(
        chrome_test_utils::GetProfile(this));
  }

  content::FileSystemAccessPermissionContext* GetPermissionContext() {
    return chrome_test_utils::GetProfile(this)
        ->GetFileSystemAccessPermissionContext();
  }

  PickerAttemptResult TryPicker(std::string_view js_expression) {
    // `params` must be declared before `scoped_factory` so `~scoped_factory`
    // destroys the factory before `params` goes out of scope.
    content::SelectFileDialogParams params;
    ui::ScopedSetSelectFileDialogFactory scoped_factory(
        std::make_unique<content::CancellingSelectFileDialogFactory>(&params));
    std::string result =
        content::EvalJs(GetWebContents(), js_expression).ExtractString();
    return {.result = std::move(result), .dialog_type = params.type};
  }

  void ExpectAllPickersAllowed() {
    for (const auto& picker : kPickerCases) {
      SCOPED_TRACE(picker.js_expression);
      PickerAttemptResult attempt = TryPicker(picker.js_expression);
      EXPECT_EQ("AbortError", attempt.result);
      EXPECT_EQ(picker.expected_dialog, attempt.dialog_type);
    }
  }

  void ExpectAllPickersBlocked() {
    for (const auto& picker : kPickerCases) {
      SCOPED_TRACE(picker.js_expression);
      PickerAttemptResult attempt = TryPicker(picker.js_expression);
      EXPECT_EQ("NotAllowedError", attempt.result);
      EXPECT_EQ(ui::SelectFileDialog::SELECT_NONE, attempt.dialog_type);
    }
  }

  void SetReadGuardPolicy(int value) {
    PolicyMap policies;
    SetPolicy(&policies, key::kDefaultFileSystemReadGuardSetting,
              base::Value(value));
    UpdateProviderPolicy(policies);
  }

  GURL test_url_;
};

IN_PROC_BROWSER_TEST_F(DefaultFileSystemReadGuardSettingPolicyTest,
                       BlockAndDynamicRefresh) {
  ExpectAllPickersAllowed();

  SetReadGuardPolicy(CONTENT_SETTING_BLOCK);
  ExpectAllPickersBlocked();

  SetReadGuardPolicy(CONTENT_SETTING_ASK);
  ExpectAllPickersAllowed();

  SetReadGuardPolicy(CONTENT_SETTING_BLOCK);
  ExpectAllPickersBlocked();

  UpdateProviderPolicy(PolicyMap());
  ExpectAllPickersAllowed();
}

IN_PROC_BROWSER_TEST_F(DefaultFileSystemReadGuardSettingPolicyTest,
                       PolicyOverridesUserContentSettings) {
  HostContentSettingsMap* settings_map = GetHostContentSettingsMap();
  ASSERT_TRUE(settings_map);

  settings_map->SetDefaultContentSetting(
      ContentSettingsType::FILE_SYSTEM_READ_GUARD, CONTENT_SETTING_BLOCK);
  ExpectAllPickersBlocked();

  SetReadGuardPolicy(CONTENT_SETTING_ASK);
  ExpectAllPickersAllowed();

  settings_map->SetDefaultContentSetting(
      ContentSettingsType::FILE_SYSTEM_READ_GUARD, CONTENT_SETTING_DEFAULT);
  settings_map->SetContentSettingDefaultScope(
      test_url_, test_url_, ContentSettingsType::FILE_SYSTEM_READ_GUARD,
      CONTENT_SETTING_ASK);
  UpdateProviderPolicy(PolicyMap());
  ExpectAllPickersAllowed();

  SetReadGuardPolicy(CONTENT_SETTING_BLOCK);
  ExpectAllPickersBlocked();
}

IN_PROC_BROWSER_TEST_F(DefaultFileSystemReadGuardSettingPolicyTest,
                       ReadPermissionGrantsAndInvalidAllowValueRejected) {
  using HandleType = content::FileSystemAccessPermissionContext::HandleType;
  using AccessTrigger =
      content::FileSystemAccessPermissionContext::AccessTrigger;

  content::FileSystemAccessPermissionContext* permission_context =
      GetPermissionContext();
  ASSERT_TRUE(permission_context);

  const url::Origin origin = url::Origin::Create(test_url_);
  const content::PathInfo file_path(
      base::FilePath(FILE_PATH_LITERAL("/foo/bar")));
  const content::PathInfo dir_path(base::FilePath(FILE_PATH_LITERAL("/baz/")));

  auto get_grant_status = [permission_context, &origin](
                              const content::PathInfo& path,
                              HandleType handle_type) {
    return permission_context
        ->GetReadPermissionGrant(origin, path, handle_type,
                                 AccessTrigger::kOpen)
        ->GetStatus();
  };

  // Block policy returns `DENIED` grants for both files and directories.
  SetReadGuardPolicy(CONTENT_SETTING_BLOCK);
  EXPECT_EQ(blink::mojom::PermissionStatus::DENIED,
            get_grant_status(file_path, HandleType::kFile));
  EXPECT_EQ(blink::mojom::PermissionStatus::DENIED,
            get_grant_status(dir_path, HandleType::kDirectory));

  // Ask policy grants file read for `kOpen` and prompts for directories.
  SetReadGuardPolicy(CONTENT_SETTING_ASK);
  EXPECT_EQ(blink::mojom::PermissionStatus::GRANTED,
            get_grant_status(file_path, HandleType::kFile));
  EXPECT_EQ(blink::mojom::PermissionStatus::ASK,
            get_grant_status(dir_path, HandleType::kDirectory));

  // Invalid `CONTENT_SETTING_ALLOW` (1) is rejected by strict schema validation
  // and must not auto-grant directory read access.
  SetReadGuardPolicy(CONTENT_SETTING_ALLOW);
  EXPECT_EQ(blink::mojom::PermissionStatus::ASK,
            get_grant_status(dir_path, HandleType::kDirectory));

  // Under a user `BLOCK` default, transitioning live from valid `ASK` (3) to
  // invalid `ALLOW` (1) clears the managed override, leaving pickers blocked
  // and `kFile` grants `DENIED`.
  HostContentSettingsMap* settings_map = GetHostContentSettingsMap();
  ASSERT_TRUE(settings_map);
  settings_map->SetDefaultContentSetting(
      ContentSettingsType::FILE_SYSTEM_READ_GUARD, CONTENT_SETTING_BLOCK);
  SetReadGuardPolicy(CONTENT_SETTING_ASK);
  ExpectAllPickersAllowed();
  EXPECT_EQ(blink::mojom::PermissionStatus::GRANTED,
            get_grant_status(file_path, HandleType::kFile));

  SetReadGuardPolicy(CONTENT_SETTING_ALLOW);
  ExpectAllPickersBlocked();
  EXPECT_EQ(blink::mojom::PermissionStatus::DENIED,
            get_grant_status(file_path, HandleType::kFile));
}

}  // namespace policy

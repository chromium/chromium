// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>

#include "base/values.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/file_system_access/chrome_file_system_access_permission_context.h"
#include "chrome/browser/file_system_access/file_system_access_permission_context_factory.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/file_system_chooser_test_helpers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace policy {

class FileSystemWriteGuardPolicyTest : public PolicyTest {
 protected:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    url_ = embedded_test_server()->GetURL("/title1.html");
    ASSERT_TRUE(content::NavigateToURL(GetWebContents(), url_));
  }

  content::WebContents* GetWebContents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  ChromeFileSystemAccessPermissionContext* GetPermissionContext() {
    return FileSystemAccessPermissionContextFactory::GetForProfile(
        chrome_test_utils::GetProfile(this));
  }

  url::Origin GetOrigin() const { return url::Origin::Create(url_); }

  void SetGuard(std::optional<int> value) {
    PolicyMap policies;
    if (value) {
      SetPolicy(&policies, key::kDefaultFileSystemWriteGuardSetting,
                base::Value(*value));
    }
    UpdateProviderPolicy(policies);
  }

  GURL url_;
};

IN_PROC_BROWSER_TEST_F(FileSystemWriteGuardPolicyTest,
                       BlockAndAskApplyDynamically) {
  EXPECT_TRUE(GetPermissionContext()->CanObtainWritePermission(GetOrigin()));

  SetGuard(CONTENT_SETTING_BLOCK);
  EXPECT_FALSE(GetPermissionContext()->CanObtainWritePermission(GetOrigin()));

  SetGuard(CONTENT_SETTING_ASK);
  EXPECT_TRUE(GetPermissionContext()->CanObtainWritePermission(GetOrigin()));

  SetGuard(std::nullopt);
  EXPECT_TRUE(GetPermissionContext()->CanObtainWritePermission(GetOrigin()));
}

IN_PROC_BROWSER_TEST_F(FileSystemWriteGuardPolicyTest,
                       PolicyOverridesUserDefault) {
  HostContentSettingsMapFactory::GetForProfile(
      chrome_test_utils::GetProfile(this))
      ->SetDefaultContentSetting(ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
                                 CONTENT_SETTING_BLOCK);
  EXPECT_FALSE(GetPermissionContext()->CanObtainWritePermission(GetOrigin()));

  SetGuard(CONTENT_SETTING_ASK);
  EXPECT_TRUE(GetPermissionContext()->CanObtainWritePermission(GetOrigin()));

  SetGuard(std::nullopt);
  EXPECT_FALSE(GetPermissionContext()->CanObtainWritePermission(GetOrigin()));
}

IN_PROC_BROWSER_TEST_F(FileSystemWriteGuardPolicyTest,
                       BlockRejectsSaveFilePickerWithoutDialog) {
  // Declare `params` before `scoped_factory` so the factory is destroyed
  // before `params` (LIFO), avoiding a dangling `raw_ptr`.
  content::SelectFileDialogParams params;
  ui::ScopedSetSelectFileDialogFactory scoped_factory(
      std::make_unique<content::CancellingSelectFileDialogFactory>(&params));

  SetGuard(CONTENT_SETTING_BLOCK);
  EXPECT_EQ(content::EvalJs(GetWebContents(),
                            "(async () => {"
                            "  try {"
                            "    await self.showSaveFilePicker();"
                            "    return 'resolved';"
                            "  } catch (e) {"
                            "    return e.name;"
                            "  }"
                            "})()"),
            "NotAllowedError");
  EXPECT_EQ(params.type, ui::SelectFileDialog::SELECT_NONE);
}

IN_PROC_BROWSER_TEST_F(FileSystemWriteGuardPolicyTest,
                       InvalidAllowValueIsIgnored) {
  SetGuard(CONTENT_SETTING_BLOCK);
  EXPECT_EQ(GetPermissionContext()->GetWriteGuardContentSetting(GetOrigin()),
            CONTENT_SETTING_BLOCK);

  SetGuard(CONTENT_SETTING_ALLOW);
  EXPECT_EQ(GetPermissionContext()->GetWriteGuardContentSetting(GetOrigin()),
            CONTENT_SETTING_ASK);
}

}  // namespace policy

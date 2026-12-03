// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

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
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom-shared.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace policy {

using AccessTrigger = content::FileSystemAccessPermissionContext::AccessTrigger;
using HandleType = content::FileSystemAccessPermissionContext::HandleType;
using PermissionStatus = blink::mojom::PermissionStatus;

class FileSystemWriteAskForUrlsPolicyTest : public PolicyTest {};

IN_PROC_BROWSER_TEST_F(FileSystemWriteAskForUrlsPolicyTest,
                       OverridesUserBlockDefaultAndPerOrigin) {
  Profile* profile = chrome_test_utils::GetProfile(this);
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile);
  content::FileSystemAccessPermissionContext* permission_context =
      profile->GetFileSystemAccessPermissionContext();
  ASSERT_NE(permission_context, nullptr);

  const url::Origin kAllowedOrigin =
      url::Origin::Create(GURL("https://www.example.com"));
  const url::Origin kSchemeMismatchOrigin =
      url::Origin::Create(GURL("http://www.example.com"));
  const url::Origin kWildcardApexOrigin =
      url::Origin::Create(GURL("https://example.edu"));
  const url::Origin kWildcardSubdomainOrigin =
      url::Origin::Create(GURL("https://sub.example.edu"));
  const url::Origin kUnlistedOrigin =
      url::Origin::Create(GURL("https://unlisted.test"));

  const content::PathInfo kOpenPath(FILE_PATH_LITERAL("/foo/open.txt"));
  const content::PathInfo kSavePath(FILE_PATH_LITERAL("/foo/save.txt"));

  // Dirty-profile baseline: block write and read defaults plus per-origin
  // write permission.
  settings_map->SetDefaultContentSetting(
      ContentSettingsType::FILE_SYSTEM_WRITE_GUARD, CONTENT_SETTING_BLOCK);
  settings_map->SetDefaultContentSetting(
      ContentSettingsType::FILE_SYSTEM_READ_GUARD, CONTENT_SETTING_BLOCK);
  settings_map->SetContentSettingDefaultScope(
      kAllowedOrigin.GetURL(), kAllowedOrigin.GetURL(),
      ContentSettingsType::FILE_SYSTEM_WRITE_GUARD, CONTENT_SETTING_BLOCK);

  EXPECT_FALSE(permission_context->CanObtainWritePermission(kAllowedOrigin));
  EXPECT_FALSE(
      permission_context->CanObtainWritePermission(kSchemeMismatchOrigin));
  EXPECT_FALSE(
      permission_context->CanObtainWritePermission(kWildcardApexOrigin));
  EXPECT_FALSE(
      permission_context->CanObtainWritePermission(kWildcardSubdomainOrigin));
  EXPECT_FALSE(permission_context->CanObtainWritePermission(kUnlistedOrigin));
  EXPECT_FALSE(permission_context->CanObtainReadPermission(kAllowedOrigin));

  // Include a malformed string pattern to verify `PolicyProvider` skips invalid
  // patterns without breaking valid entries.
  base::ListValue allowlist;
  allowlist.Append("https://www.example.com");
  allowlist.Append("[*.]example.edu");
  allowlist.Append("http://[invalid");
  PolicyMap policies;
  SetPolicy(&policies, key::kFileSystemWriteAskForUrls,
            base::Value(std::move(allowlist)));
  UpdateProviderPolicy(policies);

  EXPECT_TRUE(permission_context->CanObtainWritePermission(kAllowedOrigin));
  EXPECT_TRUE(
      permission_context->CanObtainWritePermission(kWildcardApexOrigin));
  EXPECT_TRUE(
      permission_context->CanObtainWritePermission(kWildcardSubdomainOrigin));
  EXPECT_FALSE(
      permission_context->CanObtainWritePermission(kSchemeMismatchOrigin));
  EXPECT_FALSE(permission_context->CanObtainWritePermission(kUnlistedOrigin));
  EXPECT_FALSE(permission_context->CanObtainReadPermission(kAllowedOrigin));

  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  content::FileSystemAccessPermissionContext* otr_permission_context =
      otr_profile->GetFileSystemAccessPermissionContext();
  ASSERT_NE(otr_permission_context, nullptr);
  EXPECT_TRUE(otr_permission_context->CanObtainWritePermission(kAllowedOrigin));
  EXPECT_FALSE(
      otr_permission_context->CanObtainWritePermission(kUnlistedOrigin));

  // Release each grant before requesting the next because
  // `active_permissions_map_` reuses still-live grants for the same origin and
  // path.
  scoped_refptr<content::FileSystemAccessPermissionGrant> grant =
      permission_context->GetWritePermissionGrant(
          kAllowedOrigin, kOpenPath, HandleType::kFile, AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  grant.reset();

  grant = permission_context->GetWritePermissionGrant(
      kWildcardSubdomainOrigin, kOpenPath, HandleType::kFile,
      AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::ASK);
  grant.reset();

  grant = permission_context->GetWritePermissionGrant(
      kAllowedOrigin, kSavePath, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  grant.reset();

  grant = permission_context->GetWritePermissionGrant(
      kWildcardSubdomainOrigin, kSavePath, HandleType::kFile,
      AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::GRANTED);
  grant.reset();

  grant = permission_context->GetWritePermissionGrant(
      kUnlistedOrigin, kSavePath, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::DENIED);
  grant.reset();

  // Dynamic refresh clear reverts write access to user-blocked baseline.
  UpdateProviderPolicy(PolicyMap());
  EXPECT_FALSE(permission_context->CanObtainWritePermission(kAllowedOrigin));
  EXPECT_FALSE(
      permission_context->CanObtainWritePermission(kWildcardApexOrigin));
  EXPECT_FALSE(
      permission_context->CanObtainWritePermission(kWildcardSubdomainOrigin));

  grant = permission_context->GetWritePermissionGrant(
      kAllowedOrigin, kSavePath, HandleType::kFile, AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::DENIED);
  grant.reset();

  grant = permission_context->GetWritePermissionGrant(
      kWildcardSubdomainOrigin, kSavePath, HandleType::kFile,
      AccessTrigger::kSave);
  EXPECT_EQ(grant->GetStatus(), PermissionStatus::DENIED);
  grant.reset();
}

}  // namespace policy

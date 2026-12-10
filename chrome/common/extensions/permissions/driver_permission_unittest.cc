// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/strings/stringprintf.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/version_info/channel.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/extensions/manifest_tests/chrome_manifest_test.h"
#include "components/bidi_mapper/features.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/error_utils.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/features/feature.h"
#include "extensions/common/features/feature_channel.h"
#include "extensions/common/features/feature_provider.h"
#include "extensions/common/manifest_constants.h"
#include "extensions/common/manifest_handlers/permissions_parser.h"
#include "extensions/common/mojom/api_permission_id.mojom.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/common/mojom/manifest.mojom-shared.h"
#include "extensions/common/permissions/api_permission.h"
#include "extensions/common/permissions/permission_set.h"
#include "extensions/common/permissions/permissions_data.h"
#include "extensions/common/permissions/permissions_info.h"
#include "extensions/test/test_context_data.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS));

namespace extensions {

namespace {

using mojom::APIPermissionID;

// Tests which extensions get the "driver" permission, which the chrome.driver
// API requires.
class DriverPermissionTest : public ChromeManifestTest {
 protected:
  // Returns a manifest that lists "driver" under `permissions_key`.
  static ManifestData GetManifestData(
      int manifest_version,
      const char* permissions_key = manifest_keys::kPermissions) {
    static constexpr char kManifest[] =
        R"({
             "name": "Test",
             "version": "0.1",
             "manifest_version": %d,
             "%s": ["driver"]
           })";
    return ManifestData::FromJSON(
        base::StringPrintf(kManifest, manifest_version, permissions_key));
  }

  // Returns an MV3 manifest that declares "agent": {} and lists "driver" under
  // "permissions".
  static ManifestData GetAgentManifestData() {
    static constexpr char kManifest[] =
        R"({
             "name": "Test",
             "version": "0.1",
             "manifest_version": 3,
             "agent": {},
             "permissions": ["driver"]
           })";
    return ManifestData::FromJSON(kManifest);
  }

  static bool HasDriverPermission(const Extension& extension) {
    return extension.permissions_data()->HasAPIPermission(
        APIPermissionID::kDriver);
  }

  static bool IsDriverApiAvailable(const Extension& extension) {
    const Feature* feature =
        FeatureProvider::GetAPIFeatures()->GetFeature("driver");
    return feature &&
           feature
               ->IsAvailableToContext(
                   &extension, mojom::ContextType::kPrivilegedExtension, GURL(),
                   kUnspecifiedContextId, TestContextData())
               .is_available();
  }
};

// Without the command-line switch, the permission is dropped with a warning
// even if the feature flag is enabled.
TEST_F(DriverPermissionTest, NotAvailableWithoutCommandLineSwitch) {
  base::test::ScopedFeatureList feature_list(
      bidi_mapper::features::kChromeDriverExtensionApi);

  scoped_refptr<const Extension> extension = LoadAndExpectWarning(
      GetManifestData(3),
      "'driver' requires the 'extension-driver-api' command line switch to be "
      "enabled.");
  ASSERT_TRUE(extension);
  EXPECT_FALSE(HasDriverPermission(*extension));
}

// Without the feature, the permission is dropped with a warning even if the
// command-line switch is set.
TEST_F(DriverPermissionTest, NotAvailableWithoutFeature) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kExtensionDriverApi);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      bidi_mapper::features::kChromeDriverExtensionApi);

  scoped_refptr<const Extension> extension = LoadAndExpectWarning(
      GetManifestData(3),
      "'driver' requires the 'ChromeDriverExtensionApi' feature flag to be "
      "enabled.");
  ASSERT_TRUE(extension);
  EXPECT_FALSE(HasDriverPermission(*extension));
}

TEST_F(DriverPermissionTest, AvailableWithFeatureAndSwitch) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kExtensionDriverApi);
  base::test::ScopedFeatureList feature_list(
      bidi_mapper::features::kChromeDriverExtensionApi);

  scoped_refptr<const Extension> extension =
      LoadAndExpectSuccess(GetManifestData(3));
  ASSERT_TRUE(extension);
  EXPECT_TRUE(extension->install_warnings().empty());
  EXPECT_TRUE(HasDriverPermission(*extension));
  const APIPermissionInfo* info =
      PermissionsInfo::GetInstance()->GetByID(APIPermissionID::kDriver);
  ASSERT_TRUE(info);
  EXPECT_TRUE(info->implies_full_url_access());
  EXPECT_TRUE(info->requires_management_ui_warning());
  const PermissionSet& active_permissions =
      extension->permissions_data()->active_permissions();
  EXPECT_TRUE(active_permissions.HasEffectiveAccessToAllHosts());
  EXPECT_TRUE(active_permissions.ShouldWarnAllHosts());
}

// The permission is for Manifest V3 extensions only.
TEST_F(DriverPermissionTest, RequiresManifestV3) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kExtensionDriverApi);
  base::test::ScopedFeatureList feature_list(
      bidi_mapper::features::kChromeDriverExtensionApi);

  scoped_refptr<const Extension> extension = LoadAndExpectWarning(
      GetManifestData(2), "'driver' requires manifest version of at least 3.");
  ASSERT_TRUE(extension);
  EXPECT_FALSE(HasDriverPermission(*extension));
}

// The permission cannot be optional, so an extension cannot gain or lose it
// while it runs.
TEST_F(DriverPermissionTest, CannotBeOptional) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kExtensionDriverApi);
  base::test::ScopedFeatureList feature_list(
      bidi_mapper::features::kChromeDriverExtensionApi);

  scoped_refptr<const Extension> extension = LoadAndExpectWarning(
      GetManifestData(3, manifest_keys::kOptionalPermissions),
      ErrorUtils::FormatErrorMessage(
          manifest_errors::kPermissionCannotBeOptional, "driver"));
  ASSERT_TRUE(extension);
  EXPECT_FALSE(HasDriverPermission(*extension));
  EXPECT_FALSE(PermissionsParser::GetOptionalPermissions(extension.get())
                   .HasAPIPermission(APIPermissionID::kDriver));
}

// MV3 agent extensions (both regular internal / Chrome Web Store installs and
// unpacked extensions) get the "driver" permission and API without the
// command-line switch when both `kApiAgent` and `kChromeDriverExtensionApi` are
// enabled.
TEST_F(DriverPermissionTest, AvailableForAgentWithoutCommandLineSwitch) {
  ScopedCurrentChannel stable(version_info::Channel::STABLE);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {bidi_mapper::features::kChromeDriverExtensionApi,
       extensions_features::kApiAgent},
      {});

  for (mojom::ManifestLocation location :
       {mojom::ManifestLocation::kInternal,
        mojom::ManifestLocation::kUnpacked}) {
    SCOPED_TRACE(location);
    scoped_refptr<const Extension> extension =
        LoadAndExpectSuccess(GetAgentManifestData(), location);
    ASSERT_TRUE(extension);
    EXPECT_TRUE(extension->install_warnings().empty());
    EXPECT_TRUE(HasDriverPermission(*extension));
    EXPECT_TRUE(IsDriverApiAvailable(*extension));
  }
}

// Without `kApiAgent`, agent extensions do not get "driver" without the
// command-line switch.
TEST_F(DriverPermissionTest, NotAvailableForAgentWithoutApiAgentFeature) {
  ScopedCurrentChannel stable(version_info::Channel::STABLE);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {bidi_mapper::features::kChromeDriverExtensionApi},
      {extensions_features::kApiAgent});

  for (mojom::ManifestLocation location :
       {mojom::ManifestLocation::kInternal,
        mojom::ManifestLocation::kUnpacked}) {
    SCOPED_TRACE(location);
    scoped_refptr<const Extension> extension = LoadAndExpectWarnings(
        GetAgentManifestData(),
        {"'agent' requires the 'ApiAgent' feature flag to be enabled.",
         "'driver' requires the 'extension-driver-api' command line switch to "
         "be enabled."},
        location);
    ASSERT_TRUE(extension);
    EXPECT_FALSE(HasDriverPermission(*extension));
    EXPECT_FALSE(IsDriverApiAvailable(*extension));
  }
}

// Even when both features are enabled, non-agent extensions without the "agent"
// manifest key do not get the "driver" permission or `chrome.driver` API
// without the command-line switch.
TEST_F(DriverPermissionTest, NotAvailableForNonAgentWithoutCommandLineSwitch) {
  ScopedCurrentChannel stable(version_info::Channel::STABLE);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {bidi_mapper::features::kChromeDriverExtensionApi,
       extensions_features::kApiAgent},
      {});

  for (mojom::ManifestLocation location :
       {mojom::ManifestLocation::kInternal,
        mojom::ManifestLocation::kUnpacked}) {
    SCOPED_TRACE(location);
    scoped_refptr<const Extension> extension = LoadAndExpectWarning(
        GetManifestData(3),
        "'driver' requires the 'extension-driver-api' command line switch to "
        "be enabled.",
        location);
    ASSERT_TRUE(extension);
    EXPECT_FALSE(HasDriverPermission(*extension));
    EXPECT_FALSE(IsDriverApiAvailable(*extension));
  }
}

}  // namespace

}  // namespace extensions

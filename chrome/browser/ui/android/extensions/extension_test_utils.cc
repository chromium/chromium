// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <utility>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/extensions/extension_management.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/extensions/extension_install_ui.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "components/sync/model/string_ordinal.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/disable_reason.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/install_flag.h"
#include "extensions/browser/permissions/scripting_permissions_modifier.h"
#include "extensions/browser/permissions_manager.h"
#include "extensions/browser/process_manager.h"
#include "extensions/common/api/extension_action/action_info.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/mojom/manifest.mojom-shared.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ui/android/extensions/test_support_jni_headers/ExtensionTestUtils_jni.h"

using base::FilePath;

namespace extensions {

static void JNI_ExtensionTestUtils_LoadUnpackedExtensionAsync(
    Profile* profile,
    const std::string& root_dir,
    base::OnceCallback<void(const std::string&)> callback) {
  ExtensionManagement::SetAllowUnpackedWithoutDeveloperModeForTesting(true);
  ChromeTestExtensionLoader loader(profile);
  loader.LoadUnpackedExtensionAsync(
      FilePath::FromUTF8Unsafe(root_dir),
      base::BindOnce(
          [](base::OnceCallback<void(const std::string&)> callback,
             const Extension* extension) {
            std::move(callback).Run(extension->id());
          },
          std::move(callback)));
}

static void
JNI_ExtensionTestUtils_SetAllowUnpackedWithoutDeveloperModeForTesting(
    bool allow) {
  ExtensionManagement::SetAllowUnpackedWithoutDeveloperModeForTesting(allow);
}

static void JNI_ExtensionTestUtils_EnableExtension(
    Profile* profile,
    const std::string& extension_id) {
  extensions::ExtensionRegistrar::Get(profile)->EnableExtension(extension_id);
}

static void JNI_ExtensionTestUtils_DisableExtension(
    Profile* profile,
    const std::string& extension_id) {
  extensions::ExtensionRegistrar::Get(profile)->DisableExtension(
      extension_id, {extensions::disable_reason::DISABLE_USER_ACTION});
}

static void JNI_ExtensionTestUtils_UninstallExtension(
    Profile* profile,
    const std::string& extension_id) {
  extensions::ExtensionRegistrar::Get(profile)->UninstallExtension(
      extension_id, extensions::UNINSTALL_REASON_FOR_TESTING, nullptr);
}

static jboolean JNI_ExtensionTestUtils_IsExtensionEnabled(
    Profile* profile,
    const std::string& extension_id) {
  return extensions::ExtensionRegistry::Get(profile)
      ->enabled_extensions()
      .Contains(extension_id);
}

static void JNI_ExtensionTestUtils_TriggerInstallSuccessForTesting(
    Profile* profile,
    const std::string& extension_id) {
  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(profile)->GetInstalledExtension(
          extension_id);
  CHECK(extension) << "Extension not found: " << extension_id;
  auto install_ui = ExtensionInstallUI::Create(profile);
  install_ui->OnInstallSuccess(base::WrapRefCounted(extension), nullptr);
}

static void JNI_ExtensionTestUtils_SetExtensionActionVisible(
    Profile* profile,
    const std::string& extension_id,
    bool visible) {
  auto* toolbar_model = ToolbarActionsModel::Get(profile);
  if (toolbar_model->IsActionPinned(extension_id) != visible) {
    toolbar_model->SetActionVisibility(extension_id, visible);
  }
}

static std::vector<ToolbarActionsModel::ActionId>
JNI_ExtensionTestUtils_GetPinnedActionIds(Profile* profile) {
  return ToolbarActionsModel::Get(profile)->pinned_action_ids();
}

static jint JNI_ExtensionTestUtils_GetRenderFrameHostCount(
    Profile* profile,
    const std::string& extension_id) {
  return extensions::ProcessManager::Get(profile)
      ->GetRenderFrameHostsForExtension(extension_id)
      .size();
}

static void JNI_ExtensionTestUtils_SetWithholdHostPermissions(
    Profile* profile,
    const std::string& extension_id,
    jboolean withhold) {
  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(profile)->GetInstalledExtension(
          extension_id);
  extensions::ScriptingPermissionsModifier(profile,
                                           base::WrapRefCounted(extension))
      .SetWithholdHostPermissions(withhold);
}

static void JNI_ExtensionTestUtils_AddHostAccessRequest(
    Profile* profile,
    content::WebContents* web_contents,
    const std::string& extension_id) {
  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(profile)->GetInstalledExtension(
          extension_id);
  int tab_id = extensions::ExtensionTabUtil::GetTabId(web_contents);
  extensions::PermissionsManager::Get(profile)->AddHostAccessRequest(
      web_contents, tab_id, *extension);
}

static jboolean JNI_ExtensionTestUtils_HasGrantedHostPermission(
    Profile* profile,
    const std::string& extension_id,
    const std::string& url) {
  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(profile)->GetInstalledExtension(
          extension_id);
  if (!extension) {
    return false;
  }
  return extensions::PermissionsManager::Get(profile)->HasGrantedHostPermission(
      *extension, GURL(url));
}

static std::string
JNI_ExtensionTestUtils_InstallWebstoreExtensionWithWithheldPermissions(
    Profile* profile,
    const std::string& name,
    const std::string& host_permission) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder(name)
          .SetManifestVersion(3)
          .SetAction(ActionInfo::Type::kAction)
          .AddHostPermission(host_permission)
          .SetLocation(mojom::ManifestLocation::kInternal)
          .AddFlags(Extension::FROM_WEBSTORE | Extension::WITHHOLD_PERMISSIONS)
          .Build();
  ExtensionRegistrar::Get(profile)->OnExtensionInstalled(
      extension.get(), syncer::StringOrdinal::CreateInitialOrdinal(),
      kInstallFlagInstallImmediately);
  return extension->id();
}

}  // namespace extensions

DEFINE_JNI(ExtensionTestUtils)

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/extensions/extensions_menu_delegate_android.h"

#include "base/android/jni_string.h"
#include "base/check_op.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/ui/android/extensions/extension_action_delegate_android.h"
#include "chrome/browser/ui/extensions/extensions_menu_view_model.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/permissions_manager.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/android/java_bitmap.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "url/gurl.h"
#include "url/origin.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ui/android/extensions/jni_headers/ExtensionsMenuBridge_jni.h"
#include "chrome/browser/ui/android/extensions/jni_headers/ExtensionsMenuTypes_jni.h"

namespace {

using jni_zero::ScopedJavaLocalRef;

constexpr gfx::Size kActionIconSize = gfx::Size(20, 20);

ScopedJavaLocalRef<JBitmap> ConvertToJavaBitmap(
    const ui::ImageModel& image_model) {
  if (image_model.IsEmpty() || !image_model.IsImage()) {
    return nullptr;
  }

  gfx::ImageSkia image_skia = image_model.GetImage().AsImageSkia();

  float icon_scale_factor = 1.0f;
  display::Screen* screen = display::Screen::Get();
  if (screen) {
    icon_scale_factor = screen->GetPrimaryDisplay().device_scale_factor();
  }

  const gfx::ImageSkiaRep& rep =
      image_skia.GetRepresentation(icon_scale_factor);
  const SkBitmap& bitmap = rep.GetBitmap();

  if (bitmap.isNull()) {
    return nullptr;
  }

  return gfx::ConvertToJavaBitmap(bitmap);
}

// Returns a Java ExtensionsMenuTypes.ControlState object.
ScopedJavaLocalRef<JExtensionsMenuTypes_ControlState> CreateJavaControlState(
    JNIEnv* env,
    const ExtensionsMenuViewModel::ControlState& state) {
  auto state_icon_bitmap = ConvertToJavaBitmap(state.icon);
  return ExtensionsMenuTypes_ControlStateJni::New(
      env, static_cast<int>(state.status), state.text, state.accessible_name,
      state.tooltip_text, state.is_on, state_icon_bitmap);
}

}  // namespace

namespace extensions {

using PermissionsManager = extensions::PermissionsManager;

ExtensionsMenuDelegateAndroid::ExtensionsMenuDelegateAndroid(
    BrowserWindowInterface* browser,
    ExtensionsToolbarAndroid* toolbar_android,
    jni_zero::JavaRef<JExtensionsMenuBridge> java_object)
    : browser_(browser),
      toolbar_android_(toolbar_android),
      menu_model_(std::make_unique<ExtensionsMenuViewModel>(browser,
                                                            /*delegate=*/this)),
      java_object_(java_object) {
  menu_model_observation_.Observe(menu_model_.get());
}

ExtensionsMenuDelegateAndroid::~ExtensionsMenuDelegateAndroid() = default;

void ExtensionsMenuDelegateAndroid::ExecuteAction(
    const extensions::ExtensionId& extension_id) {
  menu_model_->ExecuteAction(extension_id);
}

ScopedJavaLocalRef<JBitmap> ExtensionsMenuDelegateAndroid::GetActionIcon(
    int action_index) {
  ui::ImageModel icon_model =
      menu_model_->GetActionIcon(action_index, kActionIconSize);
  return ConvertToJavaBitmap(icon_model);
}

ScopedJavaLocalRef<JExtensionsMenuTypes_ExtensionSitePermissionsState>
ExtensionsMenuDelegateAndroid::GetExtensionSitePermissionsState(
    JNIEnv* env,
    const std::string& extension_id) {
  if (!menu_model_->CanShowSitePermissionsPage(extension_id)) {
    return nullptr;
  }
  ExtensionsMenuViewModel::ExtensionSitePermissionsState state =
      menu_model_->GetExtensionSitePermissionsState(extension_id,
                                                    kActionIconSize);

  ScopedJavaLocalRef<JExtensionsMenuTypes_ControlState> j_on_click_option =
      CreateJavaControlState(env, state.on_click_option);
  ScopedJavaLocalRef<JExtensionsMenuTypes_ControlState> j_on_site_option =
      CreateJavaControlState(env, state.on_site_option);
  ScopedJavaLocalRef<JExtensionsMenuTypes_ControlState> j_on_all_sites_option =
      CreateJavaControlState(env, state.on_all_sites_option);
  ScopedJavaLocalRef<JExtensionsMenuTypes_ControlState> j_show_requests_toggle =
      CreateJavaControlState(env, state.show_requests_toggle);

  return ExtensionsMenuTypes_ExtensionSitePermissionsStateJni::New(
      env, state.extension_name, ConvertToJavaBitmap(state.extension_icon),
      j_on_click_option, j_on_site_option, j_on_all_sites_option,
      j_show_requests_toggle, state.origin.Serialize());
}

ScopedJavaLocalRef<JExtensionsMenuTypes_MenuEntryState>
ExtensionsMenuDelegateAndroid::GetMenuEntry(JNIEnv* env, int action_index) {
  const auto& action_models = menu_model_->action_models();
  CHECK_GE(action_index, 0);
  CHECK_LT(static_cast<size_t>(action_index), action_models.size());

  const auto& action_model = action_models[action_index];
  extensions::ExtensionId id = action_model->GetId();
  ExtensionsMenuViewModel::MenuEntryState state =
      menu_model_->GetMenuEntryState(id, kActionIconSize);

  return ExtensionsMenuTypes_MenuEntryStateJni::New(
      env, id, CreateJavaControlState(env, state.action_button),
      CreateJavaControlState(env, state.context_menu_button),
      CreateJavaControlState(env, state.site_access_toggle),
      CreateJavaControlState(env, state.site_permissions_button),
      state.is_enterprise, state.origin.Serialize());
}

int ExtensionsMenuDelegateAndroid::GetOptionalSection() {
  return static_cast<int>(menu_model_->GetOptionalSection());
}

std::vector<ScopedJavaLocalRef<JExtensionsMenuTypes_HostAccessRequest>>
ExtensionsMenuDelegateAndroid::GetHostAccessRequests(JNIEnv* env) {
  std::vector<ScopedJavaLocalRef<JExtensionsMenuTypes_HostAccessRequest>>
      java_entries;

  const auto& requests = menu_model_->host_access_requests();
  for (const auto& extension_id : requests) {
    ExtensionsMenuViewModel::HostAccessRequest request =
        menu_model_->GetHostAccessRequest(extension_id, kActionIconSize);
    java_entries.push_back(ExtensionsMenuTypes_HostAccessRequestJni::New(
        env, request.extension_id, request.extension_name,
        ConvertToJavaBitmap(request.extension_icon)));
  }

  return java_entries;
}

std::vector<ScopedJavaLocalRef<JExtensionsMenuTypes_MenuEntryState>>
ExtensionsMenuDelegateAndroid::GetMenuEntries(JNIEnv* env) {
  std::vector<ScopedJavaLocalRef<JExtensionsMenuTypes_MenuEntryState>>
      java_entries;

  for (size_t i = 0; i < menu_model_->action_models().size(); ++i) {
    java_entries.push_back(GetMenuEntry(env, i));
  }

  return java_entries;
}

ScopedJavaLocalRef<JExtensionsMenuTypes_SiteSettingsState>
ExtensionsMenuDelegateAndroid::GetSiteSettings(JNIEnv* env) {
  ExtensionsMenuViewModel::SiteSettingsState site_settings_state =
      menu_model_->GetSiteSettingsState();

  ScopedJavaLocalRef<JExtensionsMenuTypes_ControlState> j_toggle_state =
      CreateJavaControlState(env, site_settings_state.toggle);

  return ExtensionsMenuTypes_SiteSettingsStateJni::New(
      env, site_settings_state.label, site_settings_state.has_tooltip,
      j_toggle_state);
}

bool ExtensionsMenuDelegateAndroid::IsReady() {
  return menu_model_->is_populated();
}

std::unique_ptr<ExtensionActionViewModel>
ExtensionsMenuDelegateAndroid::CreateActionViewModel(
    const extensions::ExtensionId& extension_id) {
  return ExtensionActionViewModel::Create(
      extension_id, browser_,
      std::make_unique<ExtensionActionDelegateAndroid>(browser_, extension_id,
                                                       toolbar_android_));
}

void ExtensionsMenuDelegateAndroid::OnPageNavigation() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onModelChanged(env);
}

void ExtensionsMenuDelegateAndroid::OnActionAdded(
    ExtensionActionViewModel* action_model,
    int index) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onActionAdded(env, index);
}

void ExtensionsMenuDelegateAndroid::OnActionRemoved(
    const ToolbarActionsModel::ActionId& action_id,
    int index) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onActionRemoved(env, index);
}

void ExtensionsMenuDelegateAndroid::OnActionUpdated(
    const ToolbarActionsModel::ActionId& action_id,
    int index) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onActionUpdated(env, index);
}

void ExtensionsMenuDelegateAndroid::OnActionIconUpdated(
    const ToolbarActionsModel::ActionId& action_id,
    int index) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onActionIconUpdated(env, index);
}

void ExtensionsMenuDelegateAndroid::OnActionsInitialized() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onReady(env);
}

void ExtensionsMenuDelegateAndroid::OnHostAccessRequestAdded(
    const extensions::ExtensionId& extension_id,
    int index) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onHostAccessRequestAdded(env, extension_id);
}

void ExtensionsMenuDelegateAndroid::OnHostAccessRequestUpdated(
    const extensions::ExtensionId& extension_id,
    int index) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onHostAccessRequestUpdated(env, extension_id);
}

void ExtensionsMenuDelegateAndroid::OnHostAccessRequestsCleared() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onHostAccessRequestsCleared(env);
}

void ExtensionsMenuDelegateAndroid::OnHostAccessRequestRemoved(
    const extensions::ExtensionId& extension_id,
    int index) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onHostAccessRequestRemoved(env, extension_id);
}

void ExtensionsMenuDelegateAndroid::OnShowHostAccessRequestsInToolbarChanged(
    const extensions::ExtensionId& extension_id,
    bool can_show_requests) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onShowHostAccessRequestsInToolbarChanged(env, extension_id);
}

void ExtensionsMenuDelegateAndroid::OnToolbarPinnedActionsChanged() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onPinnedActionsChanged(env);
}

void ExtensionsMenuDelegateAndroid::OnUserPermissionsSettingsChanged() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onModelChanged(env);
}

void ExtensionsMenuDelegateAndroid::CloseBubble() {
  // This method is not needed on Android because menu dismissal is handled
  // entirely in Java.
}

void ExtensionsMenuDelegateAndroid::OnActionButtonClicked(
    const extensions::ExtensionId& extension_id) {
  // This method is not needed on Android because execution is handled by Java
  // calling ExecuteAction directly.
}

void ExtensionsMenuDelegateAndroid::OnAllowExtensionClicked(
    const extensions::ExtensionId& extension_id) {
  menu_model_->AllowHostAccessRequest(extension_id);
}

void ExtensionsMenuDelegateAndroid::OnDismissExtensionClicked(
    const extensions::ExtensionId& extension_id) {
  menu_model_->DismissHostAccessRequest(extension_id);
}

void ExtensionsMenuDelegateAndroid::OnExtensionToggleSelected(
    const extensions::ExtensionId& extension_id,
    const url::Origin& origin,
    bool is_on) {
  if (is_on) {
    menu_model_->GrantSiteAccess(extension_id, origin);
  } else {
    menu_model_->RevokeSiteAccess(extension_id, origin);
  }
}

void ExtensionsMenuDelegateAndroid::OnShowRequestsTogglePressed(
    const extensions::ExtensionId& extension_id,
    bool is_on) {
  menu_model_->ShowHostAccessRequestsInToolbar(extension_id, is_on);
}

void ExtensionsMenuDelegateAndroid::OnSiteAccessSelected(
    const extensions::ExtensionId& extension_id,
    const url::Origin& origin,
    extensions::PermissionsManager::UserSiteAccess site_access) {
  menu_model_->UpdateSiteAccess(extension_id, origin, site_access);
}

void ExtensionsMenuDelegateAndroid::OnSiteSettingsToggleButtonPressed(
    bool is_on) {
  PermissionsManager::UserSiteSetting site_setting =
      is_on ? PermissionsManager::UserSiteSetting::kCustomizeByExtension
            : PermissionsManager::UserSiteSetting::kBlockAllExtensions;
  menu_model_->UpdateSiteSetting(site_setting);
}

void ExtensionsMenuDelegateAndroid::OnReloadPageButtonClicked() {
  menu_model_->ReloadWebContents();
}

void ExtensionsMenuDelegateAndroid::OnExtensionToggleSelected(
    const std::string& extension_id,
    const std::string& origin,
    bool is_on) {
  OnExtensionToggleSelected(extension_id, url::Origin::Create(GURL(origin)),
                            is_on);
}

void ExtensionsMenuDelegateAndroid::OnSiteAccessSelected(
    const std::string& extension_id,
    const std::string& origin,
    extensions::PermissionsManager::UserSiteAccess site_access) {
  OnSiteAccessSelected(extension_id, url::Origin::Create(GURL(origin)),
                       site_access);
}

void ExtensionsMenuDelegateAndroid::OpenMainPage() {
  // This method is not needed on Android because menu navigation is handled
  // entirely in Java.
}

void ExtensionsMenuDelegateAndroid::OpenSitePermissionsPage(
    const extensions::ExtensionId& extension_id) {
  // This method is not needed on Android because menu navigation is handled
  // entirely in Java.
}

void ExtensionsMenuDelegateAndroid::OnSiteSettingsToggleChanged(
    bool is_checked) {
  OnSiteSettingsToggleButtonPressed(is_checked);
}

static jni_zero::JniUniquePtr<ExtensionsMenuDelegateAndroid>
JNI_ExtensionsMenuBridge_Init(
    jni_zero::JavaRef<JExtensionsMenuBridge> java_object,
    BrowserWindowInterface* browser,
    ExtensionsToolbarAndroid* toolbar_android) {
  return jni_zero::MakeUnique<ExtensionsMenuDelegateAndroid>(
      browser, toolbar_android, java_object);
}

}  // namespace extensions

DEFINE_JNI(ExtensionsMenuBridge)

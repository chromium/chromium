// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/extensions/extensions_toolbar_android.h"

#include <algorithm>
#include <cstdint>
#include <utility>

#include "base/android/jni_string.h"
#include "base/check_deref.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/notimplemented.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/extensions/extension_view_host.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/android/extensions/extension_action_delegate_android.h"
#include "chrome/browser/ui/android/extensions/extension_action_popup_contents.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/extensions/extensions_toolbar_view_model.h"
#include "chrome/browser/ui/extensions/settings_api_bubble_helpers.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/permissions/site_permissions_helper.h"
#include "extensions/browser/permissions_manager.h"
#include "extensions/browser/ui_util.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/permissions/permissions_data.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/base_window.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/color/color_provider.h"
#include "ui/events/android/key_event_android.h"
#include "ui/gfx/android/java_bitmap.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/image/canvas_image_source.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/gfx/paint_vector_icon.h"
#include "url/gurl.h"
#include "url/origin.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/ui/android/extensions/jni_headers/ExtensionAction_jni.h"
#include "chrome/browser/ui/android/extensions/jni_headers/ExtensionsMenuButtonState_jni.h"
#include "chrome/browser/ui/android/extensions/jni_headers/ExtensionsToolbarBridge_jni.h"
#include "chrome/browser/ui/android/extensions/jni_headers/RequestAccessButtonParams_jni.h"

using base::android::AttachCurrentThread;
using content::WebContents;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace extensions {

ExtensionsToolbarAndroid::ExtensionsToolbarAndroid(
    BrowserWindowInterface* browser,
    const JavaRef<jobject>& java_object)
    : browser_(browser),
      toolbar_view_model_(std::make_unique<ExtensionsToolbarViewModel>(
          this,
          browser,
          ToolbarActionsModel::Get(browser_->GetProfile()))),
      scoped_toolbar_view_model_user_data_(browser->GetUnownedUserDataHost(),
                                           *toolbar_view_model_),
      keybinding_registry_(std::make_unique<ExtensionKeybindingRegistryAndroid>(
          browser_->GetProfile(),
          CHECK_DEREF(browser_->GetWindow()).GetNativeWindow(),
          TabListInterface::From(browser),
          toolbar_view_model_.get())),
      java_object_(java_object) {
  toolbar_view_model_observation_.Observe(toolbar_view_model_.get());

  if (toolbar_view_model_->AreActionsInitialized()) {
    // We missed the observer call for initialization.
    OnActionsInitialized();
  }
}

ExtensionsToolbarAndroid::~ExtensionsToolbarAndroid() = default;

bool ExtensionsToolbarAndroid::HasActivePopup() {
  return Java_ExtensionsToolbarBridge_hasActivePopup(AttachCurrentThread(),
                                                     java_object_);
}

void ExtensionsToolbarAndroid::TriggerPopup(
    const ToolbarActionsModel::ActionId& action_id,
    std::unique_ptr<ExtensionViewHost> host,
    PopupShowAction show_action,
    ShowPopupCallback callback) {
  bool inspect_with_devtools = show_action == PopupShowAction::kShowAndInspect;
  Java_ExtensionsToolbarBridge_triggerPopup(
      AttachCurrentThread(), java_object_, action_id,
      ExtensionActionPopupContents::Create(
          std::move(host), inspect_with_devtools, std::move(callback)),
      inspect_with_devtools);
}

void ExtensionsToolbarAndroid::ShowContextMenu(
    const ToolbarActionsModel::ActionId& action_id) {
  Java_ExtensionsToolbarBridge_showContextMenu(AttachCurrentThread(),
                                               java_object_, action_id);
}

std::unique_ptr<ExtensionActionViewModel>
ExtensionsToolbarAndroid::CreateActionViewModel(
    const ToolbarActionsModel::ActionId& action_id,
    ExtensionsContainer* extensions_container) {
  return ExtensionActionViewModel::Create(
      action_id, browser_,
      std::make_unique<ExtensionActionDelegateAndroid>(browser_.get(),
                                                       action_id, this));
}

jni_zero::ScopedJavaLocalRef<jobject>
ExtensionsToolbarAndroid::GetRequestAccessButtonParams(
    JNIEnv* env,
    content::WebContents* web_contents) {
  if (ToolbarActionsModel::CanShowActionsInToolbar(*browser_)) {
    request_access_button_params_ =
        toolbar_view_model_->GetRequestAccessButtonParams(web_contents);
  } else {
    request_access_button_params_ =
        ExtensionsToolbarViewModel::RequestAccessButtonParams();
  }
  return Java_RequestAccessButtonParams_Constructor(
      env, request_access_button_params_.extension_ids,
      request_access_button_params_.tooltip_text);
}

void ExtensionsToolbarAndroid::OnRequestAccessButtonParamsChanged(
    content::WebContents* web_contents) {
  request_access_button_params_ = {};
  Java_ExtensionsToolbarBridge_onRequestAccessButtonParamsChanged(
      AttachCurrentThread(), java_object_);
}

void ExtensionsToolbarAndroid::HideActivePopup() {
  return Java_ExtensionsToolbarBridge_hideActivePopup(AttachCurrentThread(),
                                                      java_object_);
}

void ExtensionsToolbarAndroid::CloseExtensionsMenuIfOpen() {
  Java_ExtensionsToolbarBridge_closeExtensionsMenuIfOpen(AttachCurrentThread(),
                                                         java_object_);
}

bool ExtensionsToolbarAndroid::CanShowToolbarActionPopupForAPICall(
    const std::string& action_id) {
  return !Java_ExtensionsToolbarBridge_hasPoppedOutAction(AttachCurrentThread(),
                                                          java_object_) &&
         !Java_ExtensionsToolbarBridge_hasActivePopup(AttachCurrentThread(),
                                                      java_object_);
}

void ExtensionsToolbarAndroid::ToggleExtensionsMenu() {
  // On Android, the menu is tied to the extensions menu button within Java and
  // therefore this method is not used.
  NOTIMPLEMENTED();
}

void ExtensionsToolbarAndroid::ShowManageExtensionsIPH() {
  Java_ExtensionsToolbarBridge_showManageExtensionsIPH(AttachCurrentThread(),
                                                       java_object_);
}

void ExtensionsToolbarAndroid::ShowPinnedByDefaultIPH(
    const std::string& extension_id) {
  JNIEnv* env = AttachCurrentThread();
  Java_ExtensionsToolbarBridge_showPinnedByDefaultIPH(env, java_object_,
                                                      extension_id);
}

void ExtensionsToolbarAndroid::OnActionsInitialized() {
  for (const auto& action_id : toolbar_view_model_->GetAllActionIds()) {
    RegisterIconObserverForAction(action_id);
  }
  Java_ExtensionsToolbarBridge_onActionsInitialized(AttachCurrentThread(),
                                                    java_object_);
}

void ExtensionsToolbarAndroid::OnActionAdded(
    const ToolbarActionsModel::ActionId& action_id) {
  RegisterIconObserverForAction(action_id);
  Java_ExtensionsToolbarBridge_onActionAdded(AttachCurrentThread(),
                                             java_object_, action_id);
}

void ExtensionsToolbarAndroid::OnActionRemoved(
    const ToolbarActionsModel::ActionId& action_id) {
  icon_subscriptions_.erase(action_id);
  // Post UI removal asynchronously so closing popups (e.g. an inspected popup
  // closing its DevTools window/tab) and updating Java models do not re-enter
  // C++ `base::ObserverList` iterations on the current stack frame.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&ExtensionsToolbarAndroid::NotifyActionRemoved,
                                weak_ptr_factory_.GetWeakPtr(), action_id));
}

void ExtensionsToolbarAndroid::OnActionUpdated(
    const ToolbarActionsModel::ActionId& action_id) {
  Java_ExtensionsToolbarBridge_onActionUpdated(AttachCurrentThread(),
                                               java_object_, action_id);
}

void ExtensionsToolbarAndroid::OnPinnedActionsChanged() {
  // Post asynchronously for the same reason as `OnActionRemoved()`: unpinning
  // or removing an extension reconciles the Java toolbar list, which can close
  // an active popup and trigger synchronous observer re-entrancy if run inline.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ExtensionsToolbarAndroid::NotifyPinnedActionsChanged,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ExtensionsToolbarAndroid::OnActiveWebContentsChanged(
    bool /*is_same_document*/,
    content::WebContents* web_contents) {
  request_access_button_params_ =
      ExtensionsToolbarViewModel::RequestAccessButtonParams();
  Java_ExtensionsToolbarBridge_onActiveWebContentsChanged(
      AttachCurrentThread(), java_object_, web_contents);
  if (web_contents) {
    extensions::MaybeShowExtensionControlledNewTabPage(browser_, web_contents);
    MaybeShowManageSiteAccessIPH(*web_contents);
  }
}

void ExtensionsToolbarAndroid::MaybeShowManageSiteAccessIPH(
    content::WebContents& web_contents) {
  if (!base::FeatureList::IsEnabled(
          extensions_features::kExtensionsMenuAccessControl) ||
      !base::FeatureList::IsEnabled(
          extensions_features::kExtensionInstallSiteAccessOptions)) {
    return;
  }

  const ui::BaseWindow* const window = browser_->GetWindow();
  if (!window || !window->IsActive()) {
    return;
  }

  const Extension* const eligible_extension =
      toolbar_view_model_->GetEligibleExtensionForManageSiteAccessIPH(
          web_contents);
  if (!eligible_extension) {
    return;
  }

  Java_ExtensionsToolbarBridge_showManageSiteAccessIPH(
      AttachCurrentThread(), java_object_, eligible_extension->id(),
      ui_util::GetFixupExtensionNameForUIDisplay(eligible_extension->name()));
}

bool ExtensionsToolbarAndroid::IsExtensionEligibleForManageSiteAccessIPH(
    const ToolbarActionsModel::ActionId& extension_id,
    content::WebContents* web_contents) {
  if (!web_contents) {
    return false;
  }

  Profile* const profile = browser_->GetProfile();
  if (!profile || profile->IsOffTheRecord()) {
    return false;
  }

  const GURL& url = web_contents->GetLastCommittedURL();
  const auto* const actions_model = ToolbarActionsModel::Get(profile);
  if (!url.is_valid() || !actions_model ||
      actions_model->IsRestrictedUrl(url)) {
    return false;
  }

  auto* const permissions_manager = PermissionsManager::Get(profile);
  if (!permissions_manager) {
    return false;
  }

  const url::Origin origin =
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();
  if (permissions_manager->GetUserSiteSetting(origin) !=
      PermissionsManager::UserSiteSetting::kCustomizeByExtension) {
    return false;
  }

  const auto* const extension_registry = ExtensionRegistry::Get(profile);
  const Extension* const extension =
      extension_registry
          ? extension_registry->enabled_extensions().GetByID(extension_id)
          : nullptr;
  if (!extension || extension->permissions_data()->IsPolicyBlockedHost(url)) {
    return false;
  }

  const PermissionsManager::ExtensionSiteAccess site_access =
      permissions_manager->GetSiteAccess(*extension, url);
  if (site_access.has_site_access || site_access.has_all_sites_access ||
      !site_access.withheld_site_access) {
    return false;
  }

  return SitePermissionsHelper(profile).GetSiteInteraction(*extension,
                                                           web_contents) ==
         SitePermissionsHelper::SiteInteraction::kWithheld;
}

void ExtensionsToolbarAndroid::OnToolbarControlStateUpdated() {
  Java_ExtensionsToolbarBridge_onToolbarControlStateUpdated(
      AttachCurrentThread(), java_object_);
}

jni_zero::ScopedJavaLocalRef<jobject> ExtensionsToolbarAndroid::GetAction(
    JNIEnv* env,
    const ToolbarActionsModel::ActionId& action_id,
    content::WebContents* web_contents) {
  ToolbarActionViewModel* action =
      toolbar_view_model_->GetActionModelForId(action_id);
  if (!action) {
    return nullptr;
  }

  auto hover_card_state = action->GetHoverCardState(web_contents);
  ExtensionActionViewModel::HoverCardUiState ui_state =
      action->GetHoverCardUiState(hover_card_state, web_contents);

  ScopedJavaLocalRef<jobject> java_hover_card_state =
      Java_HoverCardState_Constructor(
          env, static_cast<int>(hover_card_state.site_access),
          ui_state.site_access_title, ui_state.site_access_description,
          static_cast<int>(hover_card_state.policy), ui_state.policy_text);

  return Java_ExtensionAction_Constructor(
      env, action_id, action->GetActionName(),
      action->GetActionTitle(web_contents),
      action->GetAccessibleName(web_contents), java_hover_card_state);
}

SkBitmap ExtensionsToolbarAndroid::GetIcon(
    const ToolbarActionsModel::ActionId& action_id,
    content::WebContents* web_contents,
    int canvas_width_dp,
    int canvas_height_dp,
    float scale_factor) {
  gfx::Size size(canvas_width_dp, canvas_height_dp);

  ToolbarActionViewModel* action =
      toolbar_view_model_->GetActionModelForId(action_id);
  if (!action) {
    return SkBitmap();
  }
  ui::ImageModel model = action->GetIcon(web_contents, size);

  if (model.IsEmpty() || !model.IsImage()) {
    return SkBitmap();
  }

  gfx::ImageSkia image_skia = model.GetImage().AsImageSkia();

  const gfx::ImageSkiaRep& rep = image_skia.GetRepresentation(scale_factor);
  return rep.GetBitmap();
}

base::span<const ToolbarActionsModel::ActionId>
ExtensionsToolbarAndroid::GetAllActionIds() {
  return toolbar_view_model_->GetAllActionIds();
}

base::span<const ToolbarActionsModel::ActionId>
ExtensionsToolbarAndroid::GetPinnedActionIds() {
  if (!ToolbarActionsModel::CanShowActionsInToolbar(*browser_)) {
    return {};
  }
  return toolbar_view_model_->GetPinnedActionIds();
}

namespace {

class MenuButtonIconSource : public gfx::CanvasImageSource {
 public:
  MenuButtonIconSource(const gfx::VectorIcon& icon,
                       int width,
                       int height,
                       SkColor color)
      : gfx::CanvasImageSource(gfx::Size(width, height)),
        icon_(icon),
        color_(color) {}
  MenuButtonIconSource(const MenuButtonIconSource&) = delete;
  MenuButtonIconSource& operator=(const MenuButtonIconSource&) = delete;
  ~MenuButtonIconSource() override = default;

  // gfx::CanvasImageSource:
  void Draw(gfx::Canvas* canvas) override {
    int icon_size = std::min(size().width(), size().height());
    int x = (size().width() - icon_size) / 2;
    int y = (size().height() - icon_size) / 2;
    canvas->Translate(gfx::Vector2d(x, y));
    gfx::PaintVectorIcon(canvas, *icon_, icon_size, color_);
  }

 private:
  const raw_ref<const gfx::VectorIcon> icon_;
  SkColor color_;
};

}  // namespace

jni_zero::ScopedJavaLocalRef<jobject>
ExtensionsToolbarAndroid::GetMenuButtonState(JNIEnv* env,
                                             content::WebContents* web_contents,
                                             int canvas_width_dp,
                                             int canvas_height_dp,
                                             float scale_factor,
                                             int color) {
  auto state = toolbar_view_model_->GetButtonState(*web_contents);

  std::u16string tooltip =
      ExtensionsToolbarViewModel::GetToolbarButtonTooltipText(state);
  std::u16string accessible_text =
      ExtensionsToolbarViewModel::GetToolbarButtonAccessibleText(state);

  const gfx::VectorIcon& icon =
      ExtensionsToolbarViewModel::GetToolbarButtonIcon(state);

  gfx::ImageSkia image_skia = gfx::ImageSkia(
      std::make_unique<MenuButtonIconSource>(
          icon, canvas_width_dp, canvas_height_dp, static_cast<SkColor>(color)),
      gfx::Size(canvas_width_dp, canvas_height_dp));
  const SkBitmap& bitmap =
      image_skia.GetRepresentation(scale_factor).GetBitmap();

  return Java_ExtensionsMenuButtonState_Constructor(env, tooltip,
                                                    accessible_text, bitmap);
}

bool ExtensionsToolbarAndroid::HandleKeyDownEvent(
    const ui::KeyEventAndroid& key_event) {
  return keybinding_registry_->HandleKeyDownEvent(key_event);
}

bool ExtensionsToolbarAndroid::IsActionDraggable(
    const ToolbarActionsModel::ActionId& action_id) {
  return toolbar_view_model_->IsActionDraggable(action_id);
}

bool ExtensionsToolbarAndroid::OnRequestAccessButtonClicked(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return false;
  }

  ExtensionsToolbarViewModel::RequestAccessButtonParams params =
      std::exchange(request_access_button_params_, {});

  // Verify that the origin displayed when the action was initiated matches the
  // current origin of the WebContents.
  if (params.origin.opaque() ||
      !params.origin.IsSameOriginWith(
          web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin())) {
    return false;
  }

  if (params.extension_ids.empty()) {
    return false;
  }

  toolbar_view_model_->GrantSiteAccess(web_contents, params.extension_ids,
                                       params.origin);
  return true;
}

void ExtensionsToolbarAndroid::ExecuteUserAction(
    const ToolbarActionsModel::ActionId& action_id,
    ToolbarActionViewModel::InvocationSource source) {
  if (!toolbar_view_model_->GetActionModelForId(action_id)) {
    return;
  }
  toolbar_view_model_->ExecuteUserAction(action_id, source);
}

void ExtensionsToolbarAndroid::RegisterIconObserverForAction(
    const ToolbarActionsModel::ActionId& action_id) {
  ToolbarActionViewModel* action_model =
      toolbar_view_model_->GetActionModelForId(action_id);
  CHECK(action_model, base::NotFatalUntil::M162);

  icon_subscriptions_.insert_or_assign(
      action_id, action_model->RegisterIconUpdateObserver(base::BindRepeating(
                     &ExtensionsToolbarAndroid::OnActionIconUpdated,
                     base::Unretained(this), action_id)));
}

void ExtensionsToolbarAndroid::OnActionIconUpdated(
    const ToolbarActionsModel::ActionId& action_id) {
  Java_ExtensionsToolbarBridge_onActionUpdated(AttachCurrentThread(),
                                               java_object_, action_id);
}

void ExtensionsToolbarAndroid::NotifyActionRemoved(
    const ToolbarActionsModel::ActionId& action_id) {
  Java_ExtensionsToolbarBridge_onActionRemoved(AttachCurrentThread(),
                                               java_object_, action_id);
}

void ExtensionsToolbarAndroid::NotifyPinnedActionsChanged() {
  Java_ExtensionsToolbarBridge_onPinnedActionsChanged(AttachCurrentThread(),
                                                      java_object_);
}

void ExtensionsToolbarAndroid::MovePinnedAction(
    const ToolbarActionsModel::ActionId& action_id,
    int target_index) {
  if (!std::ranges::contains(toolbar_view_model_->GetPinnedActionIds(),
                             action_id)) {
    return;
  }
  toolbar_view_model_->MovePinnedAction(action_id, target_index);
}

void ExtensionsToolbarAndroid::MovePinnedActionBy(
    const ToolbarActionsModel::ActionId& action_id,
    int move_by) {
  toolbar_view_model_->MovePinnedActionBy(action_id, move_by);
}

static jni_zero::JniUniquePtr<ExtensionsToolbarAndroid>
JNI_ExtensionsToolbarBridge_Init(const jni_zero::JavaRef<jobject>& java_object,
                                 BrowserWindowInterface* browser) {
  return jni_zero::MakeUnique<ExtensionsToolbarAndroid>(browser, java_object);
}

}  // namespace extensions

DEFINE_JNI(ExtensionAction)
DEFINE_JNI(ExtensionsToolbarBridge)

// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_EXTENSIONS_EXTENSIONS_TOOLBAR_ANDROID_H_
#define CHROME_BROWSER_UI_ANDROID_EXTENSIONS_EXTENSIONS_TOOLBAR_ANDROID_H_

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ui/android/extensions/extension_keybinding_registry_android.h"
#include "chrome/browser/ui/android/extensions/jni_headers/ExtensionsToolbarBridge_shared_jni.h"
#include "chrome/browser/ui/extensions/extension_popup_types.h"
#include "chrome/browser/ui/extensions/extensions_toolbar_view_model.h"
#include "third_party/jni_zero/jni_zero.h"

class BrowserWindowInterface;

namespace extensions {

// The JNI bridge for the extensions UI.
// This bridge is created and owned by Java UI code.
class ExtensionsToolbarAndroid : public ExtensionsToolbarViewModel::Delegate,
                                 public ExtensionsToolbarViewModel::Observer {
 public:
  ExtensionsToolbarAndroid(
      BrowserWindowInterface* browser,
      jni_zero::JavaRef<JExtensionsToolbarBridge> java_object);
  ExtensionsToolbarAndroid(const ExtensionsToolbarAndroid&) = delete;
  ExtensionsToolbarAndroid& operator=(const ExtensionsToolbarAndroid&) = delete;
  ~ExtensionsToolbarAndroid() override;

  // Triggers the display of an extension popup in the Java UI.
  void TriggerPopup(const ToolbarActionsModel::ActionId& action_id,
                    std::unique_ptr<ExtensionViewHost> host,
                    PopupShowAction show_action,
                    ShowPopupCallback callback);

  // Shows the context menu for the given action ID.
  void ShowContextMenu(const ToolbarActionsModel::ActionId& action_id);

  // Returns whether there is an active popup.
  bool HasActivePopup();

  // ExtensionsToolbarViewModel::Delegate:
  std::unique_ptr<ExtensionActionViewModel> CreateActionViewModel(
      const ToolbarActionsModel::ActionId& action_id,
      ExtensionsContainer* extensions_container) override;
  void HideActivePopup() override;
  void CloseExtensionsMenuIfOpen() override;
  bool CanShowToolbarActionPopupForAPICall(
      const ToolbarActionsModel::ActionId& action_id) override;
  void ToggleExtensionsMenu() override;
  void ShowManageExtensionsIPH() override;
  void ShowPinnedByDefaultIPH(const std::string& extension_id) override;

  // ExtensionsToolbarViewModel::Observer:
  void OnActionsInitialized() override;
  void OnActionAdded(const ToolbarActionsModel::ActionId& action_id) override;
  void OnActionRemoved(const ToolbarActionsModel::ActionId& action_id) override;
  void OnActionUpdated(const ToolbarActionsModel::ActionId& action_id) override;
  void OnPinnedActionsChanged() override;
  void OnActiveWebContentsChanged(bool is_same_document,
                                  content::WebContents* web_contents) override;
  void OnToolbarControlStateUpdated() override;
  void OnRequestAccessButtonParamsChanged(
      content::WebContents* web_contents) override;

  // JNI implementations.
  jni_zero::ScopedJavaLocalRef<JRequestAccessButtonParams>
  GetRequestAccessButtonParams(JNIEnv* env, content::WebContents* web_contents);
  jni_zero::ScopedJavaLocalRef<JExtensionAction> GetAction(
      JNIEnv* env,
      const ToolbarActionsModel::ActionId& action_id,
      content::WebContents* web_contents);
  SkBitmap GetIcon(const ToolbarActionsModel::ActionId& action_id,
                   content::WebContents* web_contents,
                   int canvas_width_dp,
                   int canvas_height_dp,
                   float scale_factor);
  base::span<const ToolbarActionsModel::ActionId> GetAllActionIds();
  base::span<const ToolbarActionsModel::ActionId> GetPinnedActionIds();
  jni_zero::ScopedJavaLocalRef<JExtensionsMenuButtonState> GetMenuButtonState(
      JNIEnv* env,
      content::WebContents* web_contents,
      int canvas_width_dp,
      int canvas_height_dp,
      float scale_factor,
      int color);
  bool HandleKeyDownEvent(const ui::KeyEventAndroid& key_event);
  bool IsActionDraggable(const ToolbarActionsModel::ActionId& action_id);
  void ExecuteUserAction(const ToolbarActionsModel::ActionId& action_id,
                         ToolbarActionViewModel::InvocationSource source);
  bool OnRequestAccessButtonClicked(content::WebContents* web_contents);
  bool IsExtensionEligibleForManageSiteAccessIPH(
      const ToolbarActionsModel::ActionId& extension_id,
      content::WebContents* web_contents);
  void MovePinnedAction(const ToolbarActionsModel::ActionId& action_id,
                        int target_index);
  void MovePinnedActionBy(const ToolbarActionsModel::ActionId& action_id,
                          int move_by);

 private:
  void RegisterIconObserverForAction(
      const ToolbarActionsModel::ActionId& action_id);

  void OnActionIconUpdated(const ToolbarActionsModel::ActionId& action_id);

  void NotifyActionRemoved(const ToolbarActionsModel::ActionId& action_id);
  void NotifyPinnedActionsChanged();
  void MaybeShowManageSiteAccessIPH(content::WebContents& web_contents);

  const raw_ptr<BrowserWindowInterface> browser_;

  // The view model for this container.
  std::unique_ptr<ExtensionsToolbarViewModel> toolbar_view_model_;

  // Holds the current parameters for the request access button.
  ExtensionsToolbarViewModel::RequestAccessButtonParams
      request_access_button_params_;

  // Registers ExtensionsToolbarViewModel as the ExtensionsContainer for the
  // browser window.
  ui::ScopedUnownedUserData<ExtensionsContainer>
      scoped_toolbar_view_model_user_data_;

  // Map of action IDs to their respective `ExtensionActionViewModel` update
  // subscriptions for icon updates.
  std::map<ToolbarActionsModel::ActionId, base::CallbackListSubscription>
      icon_subscriptions_;

  // Observes and listens to changes to the view model.
  base::ScopedObservation<ExtensionsToolbarViewModel,
                          ExtensionsToolbarViewModel::Observer>
      toolbar_view_model_observation_{this};

  // The registry for keybindings.
  const std::unique_ptr<ExtensionKeybindingRegistryAndroid>
      keybinding_registry_;

  // Java counterpart that `this` is owned by.
  const jni_zero::ScopedJavaGlobalRef<JExtensionsToolbarBridge> java_object_;

  base::WeakPtrFactory<ExtensionsToolbarAndroid> weak_ptr_factory_{this};
};

}  // namespace extensions

#endif  // CHROME_BROWSER_UI_ANDROID_EXTENSIONS_EXTENSIONS_TOOLBAR_ANDROID_H_

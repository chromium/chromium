// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_ANDROID_UI_ACTOR_UI_TAB_CONTROLLER_ANDROID_H_
#define CHROME_BROWSER_ACTOR_ANDROID_UI_ACTOR_UI_TAB_CONTROLLER_ANDROID_H_

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/actor/actor_navigation_throttle.h"
#include "chrome/browser/actor/ui/actor_ui_tab_controller_interface.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "url/gurl.h"

class Profile;

namespace tabs {
class TabInterface;
}

namespace actor {
class ActorKeyedService;
}

namespace actor::ui {

class ActorUiTabControllerAndroid : public ActorUiTabControllerInterface {
 public:
  static bool ShouldCreateForProfile(Profile* profile);

  explicit ActorUiTabControllerAndroid(tabs::TabInterface& tab);
  ~ActorUiTabControllerAndroid() override;

  // ActorUiTabControllerInterface implementation.
  void OnUiTabStateChange(const UiTabState& ui_tab_state,
                          UiResultCallback callback) override;
  void SetActorTaskPaused() override;
  void SetActorTaskResume() override;
  base::WeakPtr<ActorUiTabControllerInterface> GetWeakPtr() override;
  UiTabState GetCurrentUiTabState() const override;
  bool MaybeDeferNavigation(tabs::TabInterface* tab,
                            const GURL& url,
                            NavigationConfirmedCallback callback) override;

  using UiTabStateDispatchCallbackForTesting =
      base::RepeatingCallback<bool(const UiTabState&, bool)>;

  // Test hook to skip the navigation confirmation dialog.
  static void SetSuppressNavigationDialogsForTesting(bool suppress);
  static bool ShouldSuppressNavigationDialogsForTesting();
  void SetUiTabStateDispatchCallbackForTesting(
      UiTabStateDispatchCallbackForTesting callback) {
    dispatch_callback_for_testing_ = std::move(callback);
  }
  bool is_paused_for_testing() const { return is_paused_; }

 private:
  const raw_ref<tabs::TabInterface> tab_;
  const raw_ptr<ActorKeyedService> actor_keyed_service_;
  UiTabState current_ui_tab_state_;
  bool is_paused_ = false;
  UiTabStateDispatchCallbackForTesting dispatch_callback_for_testing_;
  scoped_refptr<base::SingleThreadTaskRunner> task_runner_;

  base::WeakPtrFactory<ActorUiTabControllerAndroid> weak_factory_{this};
};

}  // namespace actor::ui

#endif  // CHROME_BROWSER_ACTOR_ANDROID_UI_ACTOR_UI_TAB_CONTROLLER_ANDROID_H_

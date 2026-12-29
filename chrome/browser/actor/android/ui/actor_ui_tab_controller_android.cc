// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/android/ui/actor_ui_tab_controller_android.h"

#include <optional>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/check_deref.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/profiles/profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/actor/android/jni_headers/ActorUiTabController_jni.h"

namespace actor::ui {

namespace {
bool g_suppress_navigation_dialogs_for_testing = false;
}  // namespace

// static
bool ActorUiTabControllerAndroid::ShouldCreateForProfile(Profile* profile) {
  return glic::GlicEnabling::IsProfileEligible(profile) &&
         actor::ActorKeyedService::Get(profile);
}

ActorUiTabControllerAndroid::ActorUiTabControllerAndroid(
    tabs::TabInterface& tab)
    : ActorUiTabControllerInterface(tab),
      tab_(tab),
      actor_keyed_service_(ActorKeyedService::Get(tab.GetProfile())),
      task_runner_(base::SingleThreadTaskRunner::GetCurrentDefault()) {}

ActorUiTabControllerAndroid::~ActorUiTabControllerAndroid() = default;

void ActorUiTabControllerAndroid::OnUiTabStateChange(
    const UiTabState& ui_tab_state,
    UiResultCallback callback) {
  ActorTask* task = actor_keyed_service_
                        ? actor_keyed_service_->GetTaskFromActorSurface(
                              ActorSurfaceHandle::From(tab_->GetHandle()))
                        : nullptr;
  const bool is_paused = task != nullptr && task->IsUnderUserControl();
  const bool is_active_ui_state =
      ui_tab_state.actor_overlay.is_active ||
      ui_tab_state.handoff_button.is_active ||
      ui_tab_state.tab_indicator != TabIndicatorStatus::kNone ||
      ui_tab_state.border_glow_visible;
  // Ignore stale active UI updates (e.g. queued async OnUiEvent tasks from
  // before pause) when the task is under user control.
  if (is_paused && is_active_ui_state) {
    task_runner_->PostTask(FROM_HERE,
                           base::BindOnce(std::move(callback), true));
    return;
  }
  if (current_ui_tab_state_ == ui_tab_state && is_paused_ == is_paused) {
    task_runner_->PostTask(FROM_HERE,
                           base::BindOnce(std::move(callback), true));
    return;
  }
  VLOG(4) << "Tab scoped UI components updated FROM -> TO:\n"
          << "ui_tab_state: " << current_ui_tab_state_ << " -> " << ui_tab_state
          << "\n";

  CHECK(tab_->GetContents(), base::NotFatalUntil::M161);
  bool success = false;
  if (dispatch_callback_for_testing_) {
    success = dispatch_callback_for_testing_.Run(ui_tab_state, is_paused);
  } else if (TabAndroid* tab_android =
                 TabAndroid::FromWebContents(tab_->GetContents())) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    success = ActorUiTabControllerJni::onUiTabStateChange(
        env, tab_android, ui_tab_state.actor_overlay.is_active,
        ui_tab_state.actor_overlay.border_glow_visible,
        ui_tab_state.actor_overlay.mouse_down,
        ui_tab_state.handoff_button.is_active,
        static_cast<int>(ui_tab_state.handoff_button.controller),
        static_cast<int>(ui_tab_state.tab_indicator),
        ui_tab_state.border_glow_visible, is_paused);
  }

  if (success) {
    bool indicator_changed =
        current_ui_tab_state_.tab_indicator != ui_tab_state.tab_indicator;
    current_ui_tab_state_ = ui_tab_state;
    is_paused_ = is_paused;

    if (indicator_changed) {
      // Notify TabAlertController. TabAndroid observes TabAlertController and
      // propagates alert state changes to the Java tab strip.
      NotifyActorTabIndicatorStateChanged(ui_tab_state.tab_indicator);
    }
  }

  task_runner_->PostTask(FROM_HERE,
                         base::BindOnce(std::move(callback), success));
}

void ActorUiTabControllerAndroid::SetActorTaskPaused() {
  if (auto* task = actor_keyed_service_->GetTaskFromActorSurface(
          ActorSurfaceHandle::From(tab_->GetHandle()))) {
    // Callers pause on behalf of the user, so `from_actor` is false.
    task->Pause(/*from_actor=*/false);
  }
}

void ActorUiTabControllerAndroid::SetActorTaskResume() {
  if (auto* task = actor_keyed_service_->GetTaskFromActorSurface(
          ActorSurfaceHandle::From(tab_->GetHandle()))) {
    if (task->GetState() == ActorTask::State::kWaitingOnUser &&
        task->IsUnderUserControl()) {
      task->Uninterrupt(std::nullopt);
    } else {
      task->Resume();
    }
  }
}

bool ActorUiTabControllerAndroid::MaybeDeferNavigation(
    tabs::TabInterface* tab,
    const GURL& url,
    NavigationConfirmedCallback callback) {
  if (tab && tab != &*tab_) {
    return false;
  }
  if (g_suppress_navigation_dialogs_for_testing) {
    return false;
  }
  CHECK(tab_->GetContents(), base::NotFatalUntil::M161);
  TabAndroid* tab_android = TabAndroid::FromWebContents(tab_->GetContents());
  if (!tab_android) {
    return false;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  return ActorUiTabControllerJni::maybeDeferNavigation(
      env, tab_android, url,
      base::android::ToJniCallback<JBoolean>(std::move(callback)));
}

// static
void ActorUiTabControllerAndroid::SetSuppressNavigationDialogsForTesting(
    bool suppress) {
  g_suppress_navigation_dialogs_for_testing = suppress;
}

// static
bool ActorUiTabControllerAndroid::ShouldSuppressNavigationDialogsForTesting() {
  return g_suppress_navigation_dialogs_for_testing;
}

base::WeakPtr<ActorUiTabControllerInterface>
ActorUiTabControllerAndroid::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

UiTabState ActorUiTabControllerAndroid::GetCurrentUiTabState() const {
  return current_ui_tab_state_;
}

static bool JNI_ActorUiTabController_IsActorUiSupported(Profile* profile) {
  return ActorUiTabControllerAndroid::ShouldCreateForProfile(profile);
}

}  // namespace actor::ui

DEFINE_JNI(ActorUiTabController)

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/android/actor_task_android.h"

#include <vector>

#include "base/android/jni_string.h"
#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "chrome/browser/actor/actor_util.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/profiles/profile.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_source_info.h"
#include "components/tabs/public/tab_interface.h"
#include "third_party/jni_zero/default_conversions.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/actor/android/jni_headers/ActorTask_jni.h"

using base::android::ScopedJavaLocalRef;

namespace actor {

namespace {
const char kActorTaskBridgeKey[] = "actor_task_bridge";
}  // namespace

// static
ActorTaskAndroid* ActorTaskAndroid::GetForTask(ActorTask* task) {
  if (!task) {
    return nullptr;
  }
  ActorTaskAndroid* bridge =
      static_cast<ActorTaskAndroid*>(task->GetUserData(kActorTaskBridgeKey));
  if (!bridge) {
    task->SetUserData(kActorTaskBridgeKey,
                      std::make_unique<ActorTaskAndroid>(task));
    bridge =
        static_cast<ActorTaskAndroid*>(task->GetUserData(kActorTaskBridgeKey));
  }
  return bridge;
}

ActorTaskAndroid::ActorTaskAndroid(ActorTask* task) : task_(task) {
  JNIEnv* env = base::android::AttachCurrentThread();
  java_obj_.Reset(
      env,
      Java_ActorTask_Constructor(
          env, reinterpret_cast<int64_t>(this), task_->id().GetUnsafeValue(),
          task_->title(), task_->GetProfile()->GetJavaObject(),
          GetGlicConversationId(), task_->IsExperimentalTriggering()));
}

ActorTaskAndroid::~ActorTaskAndroid() {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_ActorTask_clearNativePtr(env, java_obj_);
  task_ = nullptr;
}

ScopedJavaLocalRef<jobject> ActorTaskAndroid::GetJavaObject() {
  return ScopedJavaLocalRef<jobject>(java_obj_);
}

std::optional<std::string> ActorTaskAndroid::GetGlicConversationId() {
  if (!task_) {
    return std::nullopt;
  }
  const TaskSourceInfo& source_info = task_->source_info();
  if (!source_info.conversation) {
    return std::nullopt;
  }
  switch (source_info.conversation->provider) {
    case TaskSourceInfo::Conversation::Provider::kGemini: {
      const std::string& conversation_id = source_info.conversation->id;
      if (conversation_id.empty() || !base::IsStringUTF8(conversation_id)) {
        return std::nullopt;
      }
      return conversation_id;
    }
  }
  NOTREACHED();
}

std::string ActorTaskAndroid::GetCurrentActionName() {
  return task_->step_progress();
}

int32_t ActorTaskAndroid::GetState() {
  return static_cast<int>(task_->GetState());
}

bool ActorTaskAndroid::IsCompleted() {
  return task_->IsCompleted();
}

bool ActorTaskAndroid::IsUnderActorControl() {
  return task_->IsUnderActorControl();
}

void ActorTaskAndroid::Pause() {
  task_->Pause(/*from_actor=*/false);
}

void ActorTaskAndroid::Resume() {
  task_->Resume();
}

std::vector<int32_t> ActorTaskAndroid::GetTabs() {
  std::vector<int32_t> tab_ids;
  for (const auto& actor_surface_handle : task_->GetActorSurfaces()) {
    if (auto* tab_android =
            TabAndroid::FromTabHandle(actor_surface_handle.GetTabHandle())) {
      tab_ids.push_back(tab_android->GetAndroidId());
    }
  }
  return tab_ids;
}

std::vector<int32_t> ActorTaskAndroid::GetGlicPinnedTabs() {
  if (!task_) {
    return {};
  }
  glic::GlicInstance* instance = GetGlicInstanceForTask(*task_);
  if (!instance || !instance->GetSharingManager()) {
    return {};
  }
  std::vector<int32_t> tab_ids;
  for (tabs::TabInterface* tab :
       instance->GetSharingManager()->GetPinnedTabs()) {
    if (!tab) {
      continue;
    }
    if (auto* tab_android = TabAndroid::FromTabInterface(tab)) {
      int32_t tab_id = tab_android->GetAndroidId();
      if (tab_id != TabAndroid::kInvalidTabId) {
        tab_ids.push_back(tab_id);
      }
    }
  }
  return tab_ids;
}

std::vector<int32_t> ActorTaskAndroid::GetLastActedTabs() {
  std::vector<int32_t> tab_ids;
  for (const auto& actor_surface_handle : task_->GetLastActedActorSurfaces()) {
    if (auto* tab_android =
            TabAndroid::FromTabHandle(actor_surface_handle.GetTabHandle())) {
      tab_ids.push_back(tab_android->GetAndroidId());
    }
  }
  return tab_ids;
}

int32_t ActorTaskAndroid::GetLastActuatedTabId() {
  auto handle = task_->GetLastActuatedActorSurface().GetTabHandle();
  auto* tab_android = TabAndroid::FromTabHandle(handle);
  return tab_android ? tab_android->GetAndroidId() : TabAndroid::kInvalidTabId;
}

bool ActorTaskAndroid::IsActingOnTab(int32_t tab_id) {
  if (!task_->IsUnderActorControl()) {
    return false;
  }
  for (const auto& actor_surface_handle : task_->GetActorSurfaces()) {
    if (auto* tab_android =
            TabAndroid::FromTabHandle(actor_surface_handle.GetTabHandle())) {
      if (tab_android->GetAndroidId() == tab_id) {
        return true;
      }
    }
  }
  return false;
}

bool ActorTaskAndroid::HasHeadlessSurface() const {
  if (!task_) {
    return false;
  }
  for (const auto& actor_surface_handle : task_->GetActorSurfaces()) {
    if (ActorSurface* surface = actor_surface_handle.Get();
        surface && !surface->IsTab()) {
      return true;
    }
  }
  return false;
}
}  // namespace actor

DEFINE_JNI(ActorTask)

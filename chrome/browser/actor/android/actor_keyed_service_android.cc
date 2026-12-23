// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/android/actor_keyed_service_android.h"

#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/android/actor_task_android.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/profiles/profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/actor/android/jni_headers/ActorKeyedServiceFactory_jni.h"
#include "chrome/browser/actor/android/jni_headers/ActorKeyedService_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace actor {

namespace {
const char kActorKeyedServiceBridgeKey[] = "actor_keyed_service_bridge";
}  // namespace

ActorKeyedServiceAndroid* ActorKeyedServiceAndroid::Get(
    ActorKeyedService* service) {
  ActorKeyedServiceAndroid* bridge = static_cast<ActorKeyedServiceAndroid*>(
      service->GetUserData(kActorKeyedServiceBridgeKey));
  if (!bridge) {
    service->SetUserData(kActorKeyedServiceBridgeKey,
                         std::make_unique<ActorKeyedServiceAndroid>(service));
    bridge = static_cast<ActorKeyedServiceAndroid*>(
        service->GetUserData(kActorKeyedServiceBridgeKey));
  }
  return bridge;
}

ScopedJavaLocalRef<JActorKeyedService>
JNI_ActorKeyedServiceFactory_GetForProfile(Profile* profile) {
  if (!profile) {
    return nullptr;
  }

  ActorKeyedService* service =
      ActorKeyedServiceFactory::GetActorKeyedService(profile);
  if (!service) {
    return nullptr;
  }

  return ActorKeyedServiceAndroid::Get(service)->GetJavaObject();
}

ActorKeyedServiceAndroid::ActorKeyedServiceAndroid(ActorKeyedService* service)
    : service_(service) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_.Reset(
      env, ActorKeyedServiceJni::create(env, reinterpret_cast<int64_t>(this)));

  task_state_subscription_ = service_->AddTaskStateChangedCallback(
      base::BindRepeating(&ActorKeyedServiceAndroid::OnTaskStateChanged,
                          base::Unretained(this)));

  task_step_progress_subscription_ =
      service_->AddTaskStepProgressChangedCallback(base::BindRepeating(
          &ActorKeyedServiceAndroid::OnTaskStepProgressChanged,
          base::Unretained(this)));

  message_trigger_task_stopped_subscription_ =
      service_->AddMessageTriggerTaskStoppedCallback(base::BindRepeating(
          &ActorKeyedServiceAndroid::OnMessageTriggerTaskStopped,
          base::Unretained(this)));

  pending_task_count_subscription_ =
      service_->AddPendingTaskCountChangedCallback(base::BindRepeating(
          &ActorKeyedServiceAndroid::OnPendingTaskCountChanged,
          base::Unretained(this)));

  pending_task_added_subscription_ = service_->AddPendingTaskAddedCallback(
      base::BindRepeating(&ActorKeyedServiceAndroid::OnPendingTaskAdded,
                          base::Unretained(this)));
}

ActorKeyedServiceAndroid::~ActorKeyedServiceAndroid() {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->clearNativePtr(env);
}

ScopedJavaLocalRef<JActorKeyedService>
ActorKeyedServiceAndroid::GetJavaObject() {
  return ScopedJavaLocalRef<JActorKeyedService>(java_obj_);
}

std::vector<ScopedJavaLocalRef<JActorTask>>
ActorKeyedServiceAndroid::GetActiveTasks() {
  std::vector<ScopedJavaLocalRef<JActorTask>> j_tasks;
  for (const auto& [id, task] : service_->GetActiveTasks()) {
    j_tasks.push_back(ActorTaskAndroid::GetForTask(const_cast<ActorTask*>(task))
                          ->GetJavaObject());
  }
  return j_tasks;
}

int32_t ActorKeyedServiceAndroid::GetActiveTasksCount() {
  return static_cast<int32_t>(service_->GetActiveTasksCount());
}

ScopedJavaLocalRef<JActorTask> ActorKeyedServiceAndroid::GetTask(
    int32_t task_id) {
  ActorTask* task = service_->GetTask(TaskId(task_id));
  if (!task) {
    return nullptr;
  }
  return ActorTaskAndroid::GetForTask(task)->GetJavaObject();
}

int32_t ActorKeyedServiceAndroid::GetActiveTaskIdOnTab(int32_t tab_id,
                                                       bool include_paused) {
  for (const auto& [id, task] : service_->GetActiveTasks()) {
    if (!include_paused && !task->IsUnderActorControl()) {
      continue;
    }
    for (const auto& actor_surface_handle : task->GetActorSurfaces()) {
      if (auto* tab_android =
              TabAndroid::FromTabHandle(actor_surface_handle.GetTabHandle())) {
        if (tab_android->GetAndroidId() == tab_id) {
          return id.value();
        }
      }
    }
  }
  return TaskId().GetUnsafeValue();
}

void ActorKeyedServiceAndroid::StopTask(int32_t task_id, int32_t stop_reason) {
  service_->StopTask(TaskId(task_id),
                     static_cast<ActorTask::StoppedReason>(stop_reason));
}

void ActorKeyedServiceAndroid::SetTabReady(
    TabAndroid* tab,
    const std::string& glic_trigger_message_id) {
  service_->NotifyBackgroundTabReady(tab, glic_trigger_message_id);
}

void ActorKeyedServiceAndroid::NotifyBackgroundSetupFailed(
    const std::string& glic_trigger_message_id) {
  service_->NotifyBackgroundSetupFailed(glic_trigger_message_id);
}

void ActorKeyedServiceAndroid::OnTaskStateChanged(ActorTask& task) {
  JNIEnv* env = AttachCurrentThread();
  if (task.IsCompleted() && task.stopped_reason().has_value()) {
    java_obj_->onTaskStopped(env, task.id().GetUnsafeValue(),
                             static_cast<int>(task.stopped_reason().value()));
  }
  java_obj_->onTaskStateChanged(env, task.id().GetUnsafeValue(),
                                static_cast<int>(task.GetState()));
}

void ActorKeyedServiceAndroid::OnTaskStepProgressChanged(
    ActorTask& task,
    const std::string& step_progress) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->onTaskStepProgressChanged(env, task.id().GetUnsafeValue(),
                                       step_progress);
}

void ActorKeyedServiceAndroid::OnPendingTaskCountChanged(size_t pending_count) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->onPendingTaskCountChanged(env,
                                       static_cast<int32_t>(pending_count));
}

void ActorKeyedServiceAndroid::OnPendingTaskAdded(
    const std::string& context_id) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->onPendingTaskAdded(env, service_->GetProfile(), context_id);
}

int32_t ActorKeyedServiceAndroid::GetPendingTasksCount() {
  return static_cast<int32_t>(service_->GetPendingTasksCount());
}

void ActorKeyedServiceAndroid::AddExternalTriggerPendingTask(
    int64_t timeout_ms) {
  service_->AddExternalTriggerPendingTask(base::Milliseconds(timeout_ms));
}

void ActorKeyedServiceAndroid::AddPendingTask(const std::string& context_id) {
  service_->AddPendingTask(context_id);
}

void ActorKeyedServiceAndroid::RemovePendingTask(
    const std::string& context_id) {
  service_->RemovePendingTask(context_id);
}

void CreateBackgroundTabForTask(
    Profile* profile,
    TaskId task_id,
    ActorKeyedService::CreateActorTabCallback callback) {
  ActorKeyedService* service =
      ActorKeyedServiceFactory::GetActorKeyedService(profile);
  if (!service) {
    std::move(callback).Run(nullptr);
    return;
  }
  ActorKeyedServiceAndroid* bridge = ActorKeyedServiceAndroid::Get(service);
  bridge->GetJavaObject()->createBackgroundTabForTask(
      AttachCurrentThread(), profile, task_id.value(),
      base::android::ToJniCallback<JTab>(std::move(callback)));
}

void DiscardBackgroundTabForTask(Profile* profile,
                                 TaskId task_id,
                                 tabs::TabInterface* tab) {
  if (!profile || !tab) {
    return;
  }
  ActorKeyedService* service =
      ActorKeyedServiceFactory::GetActorKeyedService(profile);
  if (!service) {
    return;
  }
  ActorKeyedServiceAndroid* bridge = ActorKeyedServiceAndroid::Get(service);
  bridge->GetJavaObject()->discardBackgroundTabForTask(
      AttachCurrentThread(), profile, task_id.value(),
      static_cast<TabAndroid*>(tab));
}

void ActorKeyedServiceAndroid::OnMessageTriggerTaskStopped(
    const std::string& glic_trigger_message_id) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->onMessageTriggerTaskStopped(env, glic_trigger_message_id);
}

}  // namespace actor

DEFINE_JNI(ActorKeyedService)
DEFINE_JNI(ActorKeyedServiceFactory)

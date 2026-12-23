// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_ANDROID_ACTOR_KEYED_SERVICE_ANDROID_H_
#define CHROME_BROWSER_ACTOR_ANDROID_ACTOR_KEYED_SERVICE_ANDROID_H_

#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "base/supports_user_data.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/android/jni_headers/ActorKeyedService_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

class TabAndroid;

namespace actor {

class ActorKeyedServiceAndroid : public base::SupportsUserData::Data {
 public:
  static ActorKeyedServiceAndroid* Get(ActorKeyedService* service);

  explicit ActorKeyedServiceAndroid(ActorKeyedService* service);
  ~ActorKeyedServiceAndroid() override;

  ActorKeyedServiceAndroid(const ActorKeyedServiceAndroid&) = delete;
  ActorKeyedServiceAndroid& operator=(const ActorKeyedServiceAndroid&) = delete;

  jni_zero::ScopedJavaLocalRef<JActorKeyedService> GetJavaObject();

  std::vector<jni_zero::ScopedJavaLocalRef<JActorTask>> GetActiveTasks();
  int32_t GetActiveTasksCount();
  jni_zero::ScopedJavaLocalRef<JActorTask> GetTask(int32_t task_id);
  int32_t GetActiveTaskIdOnTab(int32_t tab_id, bool include_paused);
  void StopTask(int32_t task_id, int32_t stop_reason);

  int32_t GetPendingTasksCount();
  void AddExternalTriggerPendingTask(int64_t timeout_ms);
  void AddPendingTask(const std::string& context_id);
  void RemovePendingTask(const std::string& context_id);

  // Called by JNI.
  void SetTabReady(TabAndroid* tab, const std::string& glic_trigger_message_id);

  void NotifyBackgroundSetupFailed(const std::string& glic_trigger_message_id);

 private:
  void OnTaskStateChanged(ActorTask& task);
  void OnTaskStepProgressChanged(ActorTask& task,
                                 const std::string& step_progress);
  void OnMessageTriggerTaskStopped(const std::string& glic_trigger_message_id);
  void OnPendingTaskCountChanged(size_t pending_count);
  void OnPendingTaskAdded(const std::string& context_id);

  jni_zero::ScopedJavaGlobalRef<JActorKeyedService> java_obj_;
  raw_ptr<ActorKeyedService> service_;
  base::CallbackListSubscription task_state_subscription_;
  base::CallbackListSubscription task_step_progress_subscription_;
  base::CallbackListSubscription message_trigger_task_stopped_subscription_;
  base::CallbackListSubscription pending_task_count_subscription_;
  base::CallbackListSubscription pending_task_added_subscription_;
};

void CreateBackgroundTabForTask(
    Profile* profile,
    TaskId task_id,
    ActorKeyedService::CreateActorTabCallback callback);

void DiscardBackgroundTabForTask(Profile* profile,
                                 TaskId task_id,
                                 tabs::TabInterface* tab);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_ANDROID_ACTOR_KEYED_SERVICE_ANDROID_H_

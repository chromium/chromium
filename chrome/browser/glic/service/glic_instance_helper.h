// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SERVICE_GLIC_INSTANCE_HELPER_H_
#define CHROME_BROWSER_GLIC_SERVICE_GLIC_INSTANCE_HELPER_H_

#include <memory>
#include <optional>

#include "base/callback_list.h"
#include "build/build_config.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/service/metrics/metrics_types.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/android/jni_headers/GlicInstanceHelper_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#endif

namespace glic {

class GlicInstanceHelperMetrics;
enum class DaisyChainFirstAction;

// Attaches a InstanceId to a TabInterface. An instance of this class is
// created by and owned by TabFeatures.
class GlicInstanceHelper {
 public:
  DECLARE_USER_DATA(GlicInstanceHelper);

  static GlicInstanceHelper* From(tabs::TabInterface* tab);

  // Interface for the GlicInstance that interacts with this helper.
  class Instance {
   public:
    virtual const InstanceId& id() const = 0;
    virtual std::optional<std::string> conversation_id() const = 0;
    virtual std::string conversation_title() const = 0;
    virtual std::optional<int> task_id() const = 0;
    virtual bool IsShowing() const = 0;
    virtual bool HasActiveWebTab() const = 0;
  };

  explicit GlicInstanceHelper(tabs::TabInterface* tab);
  ~GlicInstanceHelper();

  std::optional<InstanceId> GetInstanceId() const;
  void SetBoundInstance(Instance* instance);

  std::optional<std::string> GetConversationId() const;
  std::string GetConversationTitle() const;
  std::optional<int> GetTaskId() const;

  void OnPinnedByInstance(Instance* instance);
  void OnUnpinnedByInstance(Instance* instance);
  void OnPinnedInstanceVisibilityChanged(Instance* instance);

  std::vector<Instance*> GetPinnedInstances() const;

  void SetIsDaisyChained(DaisyChainSource source);
  void OnDaisyChainAction(DaisyChainFirstAction action);

  base::CallbackListSubscription SubscribeToDestruction(
      base::RepeatingCallback<void(tabs::TabInterface*)> callback);

#if BUILDFLAG(IS_ANDROID)
  jni_zero::ScopedJavaLocalRef<JGlicInstanceHelper> GetJavaObject();
  void OnInstanceChanged();
  bool has_java_object_for_testing() const { return has_java_object_; }
#endif

 private:
  void UpdateGlicPinnedToVisibleInstanceProperty();

#if BUILDFLAG(IS_ANDROID)
  void DestroyJavaObject();
  void NotifyJavaInstanceChanged();
#endif

  raw_ptr<Instance> bound_instance_ = nullptr;
  base::flat_set<raw_ptr<Instance>> pinned_instances_;
  raw_ptr<tabs::TabInterface> tab_;
  std::unique_ptr<GlicInstanceHelperMetrics> metrics_;
  ui::ScopedUnownedUserData<GlicInstanceHelper> scoped_unowned_user_data_;
  base::RepeatingCallbackList<void(tabs::TabInterface*)>
      on_destroy_callback_list_;

#if BUILDFLAG(IS_ANDROID)
  bool has_java_object_ = false;
#endif
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SERVICE_GLIC_INSTANCE_HELPER_H_

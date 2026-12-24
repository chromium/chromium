// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_SUSTAINED_PAGE_MODE_MANAGER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_SUSTAINED_PAGE_MODE_MANAGER_H_

#import <vector>

#import "base/memory/raw_ref.h"
#import "base/memory/weak_ptr.h"

namespace base {
template <typename Signature>
class FunctionRef;
}  // namespace base

namespace web {
class WebState;
}  // namespace web

namespace actor {

enum class ActorTaskState;

// Current task membership and profile visibility during synchronous dispatch.
enum class TaskBackgroundStatus {
  // The task is stopping or gone. Neither reloads nor notices are allowed.
  kInactive,
  // The task is active, but only a reload already started may be reported.
  kForeground,
  // The task is active and the profile has no foreground scenes.
  kBackground,
};

// Queries the service without retaining it past the background transition.
using TaskBackgroundStatusQuery = base::FunctionRef<TaskBackgroundStatus()>;

// Handles sustained page mode entry for a single task. Owned by the task's
// `ActorTaskBackgroundWorker`. Skipped tabs are not retried during this stay
// in the background.
// TODO(crbug.com/587051202): Tabs are handled per profile, not per scene or
// `Browser`.
class ActorSustainedPageModeManager {
 public:
  // The owning task remains the source of truth across web view replacements.
  class Delegate {
   public:
    virtual ~Delegate() = default;

    // Returns the task's current state.
    virtual ActorTaskState GetTaskState() const = 0;

    // Returns whether the task still controls `web_state`.
    virtual bool IsControllingWebState(web::WebState* web_state) const = 0;

    // Reports a replacement that started a reload. `web_state` need not
    // report `IsLoading()` yet and background progress is best effort.
    virtual void OnControlledWebStateReloaded(web::WebState* web_state) = 0;
  };

  // `delegate` must outlive this manager.
  explicit ActorSustainedPageModeManager(Delegate& delegate);
  ~ActorSustainedPageModeManager();

  ActorSustainedPageModeManager(const ActorSustainedPageModeManager&) = delete;
  ActorSustainedPageModeManager& operator=(
      const ActorSustainedPageModeManager&) = delete;

  // Requests `kActive` for eligible tabs in `web_states` order and notifies
  // the delegate synchronously of reloads. Rechecks `get_status` across each
  // replacement. Does nothing when background entry is disabled.
  void OnProfileEnteredBackground(
      const std::vector<base::WeakPtr<web::WebState>>& web_states,
      TaskBackgroundStatusQuery get_status);

 private:
  // Returns whether `web_state` is non-null, live and still controlled.
  bool IsLiveControlledTab(web::WebState* web_state) const;

  const raw_ref<Delegate> delegate_;
  base::WeakPtrFactory<ActorSustainedPageModeManager> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_SUSTAINED_PAGE_MODE_MANAGER_H_

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_ACTOR_FLOW_DELEGATE_H_
#define CHROME_BROWSER_ACTOR_ACTOR_FLOW_DELEGATE_H_

#include "base/memory/weak_ptr.h"

namespace actor {

// Which browser UI an actor task shows. Shows browser UI by default.
struct ActorTaskUiOptions {
  // Whether browser UI tied to the task is shown.
  bool show_browser_ui = true;
};

// Decides which browser UI a task shows. Shows browser UI by default.
class ActorFlowDelegate {
 public:
  ActorFlowDelegate();
  ActorFlowDelegate(const ActorFlowDelegate&) = delete;
  ActorFlowDelegate& operator=(const ActorFlowDelegate&) = delete;
  virtual ~ActorFlowDelegate();

  // Returns which UI to show for a task. Read once when the task is created.
  virtual ActorTaskUiOptions GetUiOptions() const;

  // Returns a weak pointer to this delegate. Implementations vend it from a
  // WeakPtrFactory declared as their last member.
  virtual base::WeakPtr<ActorFlowDelegate> GetWeakPtr() = 0;
};

// Disables all browser UI for a task.
class DisabledUiActorFlowDelegate final : public ActorFlowDelegate {
 public:
  DisabledUiActorFlowDelegate();
  ~DisabledUiActorFlowDelegate() override;

  // ActorFlowDelegate:
  ActorTaskUiOptions GetUiOptions() const override;
  base::WeakPtr<ActorFlowDelegate> GetWeakPtr() override;

 private:
  base::WeakPtrFactory<DisabledUiActorFlowDelegate> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_ACTOR_FLOW_DELEGATE_H_

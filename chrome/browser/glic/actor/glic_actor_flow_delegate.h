// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_ACTOR_GLIC_ACTOR_FLOW_DELEGATE_H_
#define CHROME_BROWSER_GLIC_ACTOR_GLIC_ACTOR_FLOW_DELEGATE_H_

#include "base/memory/weak_ptr.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "components/actor/core/task_id.h"
#include "components/tabs/public/tab_interface.h"

namespace glic {

// Flow delegate for actor tasks that Glic creates directly. Shows browser UI
// and lists tasks in task activity UI. This is temporary until Glic migrates to
// actuation over transport.
class GlicActorFlowDelegate final : public actor::ActorFlowDelegate {
 public:
  GlicActorFlowDelegate();
  GlicActorFlowDelegate(const GlicActorFlowDelegate&) = delete;
  GlicActorFlowDelegate& operator=(const GlicActorFlowDelegate&) = delete;
  ~GlicActorFlowDelegate() override;

  // actor::ActorFlowDelegate:
  actor::ActorTaskUiOptions GetUiOptions() const override;
  void OnTaskTakenOver(actor::TaskId task_id,
                       tabs::TabHandle tab_handle) override;
  base::WeakPtr<actor::ActorFlowDelegate> GetWeakPtr() override;

 private:
  base::WeakPtrFactory<GlicActorFlowDelegate> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_ACTOR_GLIC_ACTOR_FLOW_DELEGATE_H_

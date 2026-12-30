// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/actor/glic_actor_flow_delegate.h"

#include "base/memory/weak_ptr.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/glic_enums.mojom.h"
#include "components/actor/core/task_id.h"
#include "components/tabs/public/tab_interface.h"

namespace glic {

GlicActorFlowDelegate::GlicActorFlowDelegate() = default;

GlicActorFlowDelegate::~GlicActorFlowDelegate() = default;

actor::ActorTaskUiOptions GlicActorFlowDelegate::GetUiOptions() const {
  return {.show_browser_ui = true,
          .show_in_task_activity_ui = true,
          .show_background_ui = true};
}

void GlicActorFlowDelegate::OnTaskTakenOver(actor::TaskId task_id,
                                            tabs::TabHandle tab_handle) {
  tabs::TabInterface* tab = tab_handle.Get();
  if (!tab) {
    return;
  }

  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  if (!browser) {
    return;
  }

  if (GlicKeyedService* glic_service =
          GlicKeyedService::Get(browser->GetProfile())) {
    glic_service->ShowUI(browser, mojom::InvocationSource::kHandoffButton);
  }
}

base::WeakPtr<actor::ActorFlowDelegate> GlicActorFlowDelegate::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace glic

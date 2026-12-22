// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_NAVIGATION_CONFIRMATION_YIELD_HANDLER_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_NAVIGATION_CONFIRMATION_YIELD_HANDLER_H_

#include "base/functional/callback_forward.h"
#include "chrome/browser/actor/actor_task_delegate.h"
#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"
#include "chrome/common/actor_webui.mojom-forward.h"

namespace actor {

// Pending yield handler that translates a `NavigationConfirmationResolution`
// agent yield response (or yield expiration cancellation) into a
// `NavigationConfirmationResponse`.
//
// Unlike `UserConfirmationYieldHandler`, navigation confirmation is an
// `AgentYield` that does not interrupt `ActorTask` into `kWaitingOnUser`, so it
// owns only the response callback. Destroying the handler without resolving or
// cancelling silently drops `callback_` so `TrackPendingNavigation`'s drop
// guard cancels deferred navigations on invalidation or teardown without
// recording a synthetic server verdict.
class NavigationConfirmationYieldHandler final
    : public ActuationYieldCoordinator::PendingYieldHandler {
 public:
  explicit NavigationConfirmationYieldHandler(
      ActorTaskDelegate::NavigationConfirmationCallback callback);
  NavigationConfirmationYieldHandler(
      const NavigationConfirmationYieldHandler&) = delete;
  NavigationConfirmationYieldHandler& operator=(
      const NavigationConfirmationYieldHandler&) = delete;
  ~NavigationConfirmationYieldHandler() override;

  // Builds a `NavigationConfirmationResponse` reporting
  // `kRequestPromiseNoSubscriber` so yield expiration fails closed without
  // recording a server rejection in metrics.
  static webui::mojom::NavigationConfirmationResponsePtr
  MakeNoSubscriberResponse();

  // ActuationYieldCoordinator::PendingYieldHandler:
  base::OnceClosure Resolve(const proto::ResolveYieldRequest& request) override;
  void Cancel() override;

 private:
  ActorTaskDelegate::NavigationConfirmationCallback callback_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_NAVIGATION_CONFIRMATION_YIELD_HANDLER_H_

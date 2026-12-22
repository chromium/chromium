// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/navigation_confirmation_yield_handler.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "chrome/browser/actor/actor_task_delegate.h"
#include "chrome/common/actor_webui.mojom.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"

namespace actor {

namespace {

webui::mojom::NavigationConfirmationResponsePtr MakeResponse(
    bool permission_granted) {
  return webui::mojom::NavigationConfirmationResponse::New(
      webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
          permission_granted));
}

}  // namespace

// static
webui::mojom::NavigationConfirmationResponsePtr
NavigationConfirmationYieldHandler::MakeNoSubscriberResponse() {
  return webui::mojom::NavigationConfirmationResponse::New(
      webui::mojom::ConfirmationRequestResult::NewErrorReason(
          webui::mojom::ConfirmationRequestErrorReason::
              kRequestPromiseNoSubscriber));
}

NavigationConfirmationYieldHandler::NavigationConfirmationYieldHandler(
    ActorTaskDelegate::NavigationConfirmationCallback callback)
    : callback_(std::move(callback)) {
  CHECK(callback_);
}

NavigationConfirmationYieldHandler::~NavigationConfirmationYieldHandler() =
    default;

base::OnceClosure NavigationConfirmationYieldHandler::Resolve(
    const proto::ResolveYieldRequest& request) {
  if (!callback_ || !request.has_navigation_confirmation()) {
    return base::OnceClosure();
  }

  return base::BindOnce(
      std::move(callback_),
      MakeResponse(request.navigation_confirmation().permission_granted()));
}

void NavigationConfirmationYieldHandler::Cancel() {
  if (!callback_) {
    return;
  }
  ActorTaskDelegate::NavigationConfirmationCallback callback =
      std::move(callback_);
  std::move(callback).Run(MakeNoSubscriberResponse());
}

}  // namespace actor

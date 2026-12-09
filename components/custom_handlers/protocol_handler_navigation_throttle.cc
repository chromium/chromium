// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/custom_handlers/protocol_handler_navigation_throttle.h"

#include "base/check_is_test.h"
#include "base/no_destructor.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "components/custom_handlers/protocol_handler.h"
#include "components/custom_handlers/protocol_handler_registry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"

namespace custom_handlers {

ProtocolHandlerNavigationThrottle::ProtocolHandlerNavigationThrottle(
    content::NavigationThrottleRegistry& registry,
    ProtocolHandlerRegistry& protocol_handler_registry)
    : content::NavigationThrottle(registry),
      protocol_handler_registry_(protocol_handler_registry.GetWeakPtr()) {}

ProtocolHandlerNavigationThrottle::~ProtocolHandlerNavigationThrottle() =
    default;

const char* ProtocolHandlerNavigationThrottle::GetNameForLogging() {
  return "ProtocolHandlerNavigationThrottle";
}

content::NavigationThrottle::ThrottleCheckResult
ProtocolHandlerNavigationThrottle::WillStartRequest() {
  return ThrottleNavigation();
}

content::NavigationThrottle::ThrottleCheckResult
ProtocolHandlerNavigationThrottle::WillRedirectRequest() {
  return ThrottleNavigation();
}

// static
void ProtocolHandlerNavigationThrottle::MaybeCreateAndAdd(
    ProtocolHandlerRegistry* protocol_handler_registry,
    content::NavigationThrottleRegistry& registry) {
  content::NavigationHandle& handle = registry.GetNavigationHandle();
  const GURL& url = handle.GetURL();
  if (protocol_handler_registry &&
      protocol_handler_registry->ProtocolHandlerNeedsConfirmation(
          url.scheme())) {
    registry.AddThrottle(std::make_unique<ProtocolHandlerNavigationThrottle>(
        registry, *protocol_handler_registry));
  }
}

// static
ProtocolHandlerNavigationThrottle::LaunchCallbackForTesting&
ProtocolHandlerNavigationThrottle::GetDialogLaunchCallbackForTesting() {
  static base::NoDestructor<LaunchCallbackForTesting> callback;
  return *callback;
}

content::NavigationThrottle::ThrottleCheckResult
ProtocolHandlerNavigationThrottle::ThrottleNavigation() {
  if (!protocol_handler_registry_) {
    return CANCEL;
  }
  const GURL& url = navigation_handle()->GetURL();
  if (protocol_handler_registry_->ProtocolHandlerNeedsConfirmation(
          url.scheme())) {
    RequestPermissionForHandler();
    return DEFER;
  }
  return PROCEED;
}

void ProtocolHandlerNavigationThrottle::RequestPermissionForHandler() {
  // We want a modal prompt dialog to be launched here, hence a SingleThread
  // runner is more convenient.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ProtocolHandlerNavigationThrottle::LaunchPermissionPrompt,
                     weak_factory_.GetWeakPtr()));
}

void ProtocolHandlerNavigationThrottle::LaunchPermissionPrompt() {
  if (!protocol_handler_registry_) {
    CancelDeferredNavigation(CANCEL);
    return;
  }

  // The registry is read here, and not when the navigation was deferred, so
  // that the handler the user is asked about is the default one right now: it
  // may have been replaced, removed, disabled or confirmed in the meantime.
  const GURL& url = navigation_handle()->GetURL();
  if (!protocol_handler_registry_->ProtocolHandlerNeedsConfirmation(
          url.scheme())) {
    Resume();
    return;
  }
  ProtocolHandler handler =
      protocol_handler_registry_->GetHandlerFor(url.scheme());

  HandlerPermissionGrantedCallback granted_callback = base::BindOnce(
      &ProtocolHandlerNavigationThrottle::OnProtocolHandlerPermissionGranted,
      weak_factory_.GetWeakPtr(), handler);
  HandlerPermissionDeniedCallback denied_callback = base::BindOnce(
      &ProtocolHandlerNavigationThrottle::OnProtocolHandlerPermissionDenied,
      weak_factory_.GetWeakPtr());

  auto& callback_for_test = GetDialogLaunchCallbackForTesting();  // IN-TEST
  if (callback_for_test) {                                        // IN-TEST
    CHECK_IS_TEST();                                              // IN-TEST
    callback_for_test.Run(std::move(granted_callback),            // IN-TEST
                          std::move(denied_callback));            // IN-TEST
  } else {
    CHECK_IS_NOT_TEST();
    RunConfirmProtocolHandlerDialog(navigation_handle()->GetWebContents(),
                                    handler, url::Origin::Create(url),
                                    std::move(granted_callback),
                                    std::move(denied_callback));
  }
}

void ProtocolHandlerNavigationThrottle::OnProtocolHandlerPermissionGranted(
    const ProtocolHandler& handler,
    bool remember) {
  // The user granted permission to use `handler`, the one they were asked
  // about. If it's no longer the default handler for the scheme, the
  // navigation must not go on with a handler the user hasn't seen.
  if (!protocol_handler_registry_ ||
      !protocol_handler_registry_->ConfirmProtocolHandler(handler, remember)) {
    CancelDeferredNavigation(CANCEL);
    return;
  }
  Resume();
}

void ProtocolHandlerNavigationThrottle::OnProtocolHandlerPermissionDenied() {
  CancelDeferredNavigation(CANCEL);
}

}  // namespace custom_handlers

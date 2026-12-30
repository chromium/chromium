// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_NAVIGATION_REVIEW_H_
#define CHROME_BROWSER_AGENTS_AGENT_NAVIGATION_REVIEW_H_

#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/common/extension_id.h"
#include "url/gurl.h"

namespace agents {

// Decision returned either by Chrome's pre-critic navigation policy check or by
// the owning agent's self-critic
// (`chrome.agent.tasks.respondToNavigationReview()`).
enum class NavigationReviewDecision {
  // Allow the navigation. When returned by Chrome's policy check, the request
  // proceeds to the agent self-critic. When returned by the agent self-critic,
  // the destination origin is granted to the active task with provenance
  // `OriginPermissionSource::kAgent` and the navigation resumes.
  kAllow,
  // Block and cancel the navigation.
  kDeny,
  // Ask the user via Chrome's navigation permission banner/prompt before
  // allowing. If the user approves, the destination origin is granted to the
  // active task with provenance `OriginPermissionSource::kUser`.
  kPrompt,
};

// Context describing a pending navigation in a writeable tab that is being
// reviewed by Chrome's navigation policy and/or the owning agent's self-critic.
struct NavigationReviewRequest {
  NavigationReviewRequest();
  NavigationReviewRequest(const NavigationReviewRequest&);
  NavigationReviewRequest& operator=(const NavigationReviewRequest&);
  NavigationReviewRequest(NavigationReviewRequest&&);
  NavigationReviewRequest& operator=(NavigationReviewRequest&&);
  ~NavigationReviewRequest();

  // Opaque identifier matching this review in `AgentService` and
  // `chrome.agent.tasks.respondToNavigationReview()`.
  std::string request_id;
  // Extension ID of the owning agent whose active task has write access to
  // `tab`.
  extensions::ExtensionId extension_id;
  // Conversation ID of the active task.
  std::string conversation_id;
  // Writeable tab attempting the navigation (null for headless tabs).
  tabs::TabHandle tab;
  // Headless tab ID when the navigating tab is a background headless tab.
  std::optional<int> headless_tab_id;
  // Last committed non-opaque URL of `tab` before this navigation, if any.
  GURL source_url;
  // Destination URL of the navigation or redirect.
  GURL destination_url;
  // True when evaluating a server redirect (`WillRedirectRequest`), false for
  // the initial request (`WillStartRequest`).
  bool is_redirect = false;
  // True for API-initiated navigations (`PAGE_TRANSITION_FROM_API`, including
  // BiDi and `chrome.tabs.update()`), false for page/renderer-initiated
  // navigations without `PAGE_TRANSITION_FROM_API`.
  bool is_api_initiated = false;
};

// Evaluates Chrome's own policy for a writeable-tab navigation before the
// request is forwarded to the agent self-critic.
//
// TODO(crbug.com/593046030): Permissions team integration point -- replace the
// default pass-through stub with Chrome's navigation safety/permission policy
// (returning `kAllow`, `kDeny`, or `kPrompt`).
using ChromeNavigationPolicyCallback = base::RepeatingCallback<void(
    const NavigationReviewRequest& request,
    base::OnceCallback<void(NavigationReviewDecision)> callback)>;

// Displays Chrome's permission banner/prompt for `request` and invokes
// `callback` with true if the user approved navigating to
// `request.destination_url`, or false if denied/dismissed. May return a cancel
// closure that dismisses the UI if the review is cancelled before a decision
// arrives.
//
// TODO(crbug.com/593046030): Permissions team integration point -- replace the
// default prompt stub with the dedicated navigation permission banner UI, and
// expand the callback contract beyond `bool` to a richer decision (e.g. allow
// once vs. for task vs. always allow/deny) plus whether Chrome policy or the
// agent self-critic triggered the prompt.
using NavigationPermissionBannerCallback =
    base::RepeatingCallback<base::OnceClosure(
        const NavigationReviewRequest& request,
        base::OnceCallback<void(bool)> callback)>;

// Result of attempting to dispatch a navigation review event to the owning
// agent's `chrome.agent.tasks.onNavigationReviewRequested` listener.
enum class NavigationReviewDispatchResult {
  // The extension has a listener and the review event was dispatched.
  kDispatched,
  // The extension has no listener registered for this event.
  kNoListener,
  // The extension has a listener, but dispatching failed (e.g. tab lookup
  // failed); callers should fail closed.
  kFailed,
};

// Forwards `request` to the owning agent's `onNavigationReviewRequested`
// self-critic listener.
using NavigationReviewDispatchCallback =
    base::RepeatingCallback<NavigationReviewDispatchResult(
        const NavigationReviewRequest& request)>;

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_NAVIGATION_REVIEW_H_

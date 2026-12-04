// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_load_metrics/browser/navigation_initiator.h"

#include <optional>

#include "base/functional/bind.h"
#include "components/page_load_metrics/browser/metrics_web_contents_observer.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/page_transition_types.h"

namespace page_load_metrics {

namespace {

std::optional<NavigationInitiator> GetEmbedderNavigationInitiator(
    content::NavigationHandle& navigation_handle) {
  content::WebContents* web_contents = navigation_handle.GetWebContents();
  if (!web_contents) {
    return std::nullopt;
  }

  const auto* observer =
      MetricsWebContentsObserver::FromWebContents(web_contents);
  if (!observer) {
    return std::nullopt;
  }

  return observer->GetEmbedderNavigationInitiator(navigation_handle);
}

}  // namespace

NAVIGATION_HANDLE_USER_DATA_KEY_IMPL(NavigationInitiatorHolder);

NavigationInitiatorHolder::NavigationInitiatorHolder(
    content::NavigationHandle& navigation_handle,
    NavigationInitiator initiator)
    : initiator_(initiator) {}

NavigationInitiatorHolder::~NavigationInitiatorHolder() = default;

// static
base::RepeatingCallback<void(content::NavigationHandle&)>
NavigationInitiatorHolder::AttacherCallback(NavigationInitiator initiator) {
  return base::BindRepeating(
      [](NavigationInitiator initiator,
         content::NavigationHandle& navigation_handle) {
        CreateForNavigationHandle(navigation_handle, initiator);
      },
      initiator);
}

NavigationInitiator GetNavigationInitiator(
    content::NavigationHandle& navigation_handle) {
  // The initiator supplied upfront by the embedder (e.g. via
  // `NavigationUIData`), available starting at `DidStartNavigation()`.
  if (std::optional<NavigationInitiator> initiator =
          GetEmbedderNavigationInitiator(navigation_handle)) {
    return *initiator;
  }

  // Legacy attachment path via `NavigationInitiatorHolder`, kept until all
  // triggers are migrated to upfront `NavigationUIData`.
  if (NavigationInitiatorHolder* holder =
          NavigationInitiatorHolder::GetForNavigationHandle(
              navigation_handle)) {
    return holder->initiator();
  }

  // Below are heuristics using `ui::PageTransition` and other properties of
  // `navigation_handle`, mainly targeting renderer-initiated navigations (plus
  // history/reload navigations).

  // Check forward/back and BFCache before reload, as reloaded entries preserve
  // `PAGE_TRANSITION_FORWARD_BACK` which `PageTransitionCoreTypeIs()` strips.
  if ((navigation_handle.GetPageTransition() &
       ui::PAGE_TRANSITION_FORWARD_BACK) ||
      navigation_handle.IsServedFromBackForwardCache()) {
    int history_offset = navigation_handle.GetNavigationEntryOffset();
    if (history_offset > 0) {
      return navigation_initiator::kForward;
    }

    if (history_offset < 0) {
      return navigation_initiator::kBackward;
    }

    // `history_offset` can be 0 when a reload navigation is served from BFCache
    // (crbug.com/420769973). Fall through to the subsequent checks so that it
    // is classified as `kReload`.
    // TODO(crbug.com/420769973): Fix this behavior, and avoid the fall-through.
  }

  if (ui::PageTransitionCoreTypeIs(navigation_handle.GetPageTransition(),
                                   ui::PAGE_TRANSITION_RELOAD)) {
    return navigation_initiator::kReload;
  }

  if (navigation_handle.IsRendererInitiated() &&
      navigation_handle.HasUserGesture()) {
    if (ui::PageTransitionCoreTypeIs(navigation_handle.GetPageTransition(),
                                     ui::PAGE_TRANSITION_LINK)) {
      return navigation_initiator::kLinkClick;
    }

    if (ui::PageTransitionCoreTypeIs(navigation_handle.GetPageTransition(),
                                     ui::PAGE_TRANSITION_FORM_SUBMIT)) {
      return navigation_initiator::kFormSubmission;
    }
  }

  return navigation_initiator::kOther;
}

}  // namespace page_load_metrics

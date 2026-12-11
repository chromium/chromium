// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TAB_HELPER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TAB_HELPER_H_

#import <memory>
#import <optional>

#import "base/callback_list.h"
#import "base/functional/callback_forward.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/observer_list.h"
#import "base/scoped_observation.h"
#import "components/actor/core/task_source_info.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/public/web_state_user_data.h"

class ActorTabHelperObserver;
class GURL;

namespace optimization_guide::proto {
class AnnotatedPageContent;
}  // namespace optimization_guide::proto

namespace web {
class WebState;
}  // namespace web

// `ActorTabHelper` is a tab helper used to track Actor-related state that is
// tab-bound.
class ActorTabHelper : public web::WebStateObserver,
                       public web::WebStateUserData<ActorTabHelper> {
 public:
  // When the `ActorControlState` changes, this callback is invoked with
  // the previous and new control states.
  using ControlStateCallbackList =
      base::RepeatingCallbackList<void(actor::ActorControlState,
                                       actor::ActorControlState)>;
  using ControlStateCallback = ControlStateCallbackList::CallbackType;

  ActorTabHelper(const ActorTabHelper&) = delete;
  ActorTabHelper& operator=(const ActorTabHelper&) = delete;
  ActorTabHelper(ActorTabHelper&&) = delete;
  ActorTabHelper& operator=(ActorTabHelper&&) = delete;

  ~ActorTabHelper() override;

  // Returns true if `web_state` is non-null, realized, and has an
  // `ActorTabHelper` in `ActorControlState::kActorControlled`.
  static bool IsActorControlled(const web::WebState* web_state);

  // Subscribes `callback` to `ActorControlState` changes on `web_state` when
  // `web_state` is realized and has an `ActorTabHelper`; otherwise returns an
  // empty subscription.
  [[nodiscard]] static base::CallbackListSubscription ObserveControlState(
      web::WebState* web_state,
      base::RepeatingClosure callback);

  // Sets the `ActorControlState` for the associated `WebState`, notifying
  // registered callbacks and observers if the control state changes. The render
  // process is kept alive while the control state is not `kInactive` (both
  // `kActorControlled` and `kUserControlled`), while keyboard/input-view
  // suppression applies only during `kActorControlled`.
  // TODO(crbug.com/581400371): Move `TaskSourceInfo`-specific UI configuration
  // out of `ActorTabHelper`. Currently `kTtc` tasks in `task_source_info` keep
  // the tab in `kInactive`.
  void SetControlState(
      actor::ActorControlState control_state,
      std::optional<actor::TaskSourceInfo> task_source_info = std::nullopt);

  // Returns the current `ActorControlState` of the associated
  // `WebState`.
  actor::ActorControlState GetControlState() const;

  // Caches the most recent actionable `AnnotatedPageContent` observed for this
  // tab for Time-of-Check to Time-of-Use (TOCTOU) validation. Non-actionable
  // snapshots are ignored.
  void DidObserveContent(
      const optimization_guide::proto::AnnotatedPageContent& content);

  // Returns the last observed actionable `AnnotatedPageContent`, or `nullptr`
  // if no observation has been recorded. The returned pointer is invalidated by
  // subsequent `DidObserveContent()`, `ClearLastObservedPageContent()`, or
  // `WebStateDestroyed()` calls.
  const optimization_guide::proto::AnnotatedPageContent*
  GetLastObservedPageContent() const;

  // Clears any cached `AnnotatedPageContent` for this tab.
  void ClearLastObservedPageContent();

  // Marks the associated `WebState` as being closed by the task controlling
  // it. A task ends when a tab it controls is closed, unless it closes the tab
  // itself.
  void SetClosedByTask() { closed_by_task_ = true; }

  // Returns whether the associated `WebState` is being closed by the task
  // controlling it.
  bool closed_by_task() const { return closed_by_task_; }

  // Returns whether the last committed non-same-document navigation resulted
  // in an error page.
  bool is_showing_error_page() const { return is_showing_error_page_; }

  // Intercepts a request to open `url` in a new tab while the tab is
  // `kActorControlled`, navigating the associated `WebState` in-place for valid
  // HTTP(S) URLs and suppressing other schemes. Returns `true` if the request
  // was handled, or `false` when the tab is not `kActorControlled`.
  bool MaybeHandleNewTabRequest(const GURL& url);

  // Registers a callback to be invoked when the `ActorControlState`
  // changes. The returned subscription manages the lifetime of the
  // registration and must be retained by callers.
  [[nodiscard]] base::CallbackListSubscription AddControlStateChangedCallback(
      ControlStateCallback callback);

  // Adds an observer that will be called on `ActorControlState` changes.
  void AddObserver(ActorTabHelperObserver* observer);

  // Removes `observer` from the list of observers.
  void RemoveObserver(ActorTabHelperObserver* observer);

  // web::WebStateObserver:
  void WasHidden(web::WebState* web_state) override;
  void WebStateDestroyed(web::WebState* web_state) override;

  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;

 private:
  friend class web::WebStateUserData<ActorTabHelper>;
  explicit ActorTabHelper(web::WebState* web_state);

  // Applies the keep-alive derived from `control_state_` to the WebState.
  void ApplyKeepRenderProcessAlive();

  // The current actor control state of the associated WebState.
  actor::ActorControlState control_state_ = actor::ActorControlState::kInactive;

  // Whether the associated `WebState` is being closed by the task controlling
  // it.
  bool closed_by_task_ = false;

  // The `WebState` associated with the `ActorTabHelper`. Outlives the helper
  // since the helper's lifetime is bound to the user data of the `WebState`.
  raw_ptr<web::WebState> web_state_ = nullptr;

  // Observation of `web_state_`.
  base::ScopedObservation<web::WebState, web::WebStateObserver>
      web_state_observation_{this};

  // The list of observers registered to receive notifications.
  base::ObserverList<ActorTabHelperObserver> observers_;

  // The list of callbacks registered to receive `ActorControlState` changes.
  ControlStateCallbackList control_state_callbacks_;

  // The most recent actionable `AnnotatedPageContent` observed for this tab.
  // Cleared by `ClearLastObservedPageContent()` and when the `WebState` is
  // destroyed.
  std::unique_ptr<optimization_guide::proto::AnnotatedPageContent>
      last_observed_page_content_;

  // Whether the last committed non-same-document navigation on `web_state_`
  // resulted in an error page.
  bool is_showing_error_page_ = false;

  base::WeakPtrFactory<ActorTabHelper> weak_ptr_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TAB_HELPER_H_

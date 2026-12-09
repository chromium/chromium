// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_TAB_OBSERVATION_CONTROLLER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_TAB_OBSERVATION_CONTROLLER_H_

#import <map>
#import <memory>
#import <vector>

#import "base/functional/callback_forward.h"
#import "base/memory/raw_ref.h"
#import "base/memory/weak_ptr.h"
#import "base/sequence_checker.h"
#import "components/actor/core/aggregated_journal.h"
#import "components/actor/public/mojom/actor_types.mojom-forward.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper.h"
#import "ios/web/public/web_state_id.h"

class GURL;
class PageContextWrapperFactory;

namespace web {
class WebState;
}  // namespace web

namespace actor {

// Observes controlled WebStates by capturing their PageContext (annotated page
// content and screenshots) and logging observation spans to the task's
// `AggregatedJournal`. Destroying an instance cancels and releases all
// in-flight observations. Must be created, used, and destroyed on a single
// sequence.
class TabObservationController {
 public:
  using SingleObservationCallback =
      base::OnceCallback<void(std::unique_ptr<TabObservationResponse>)>;
  using BatchObservationCallback = base::OnceCallback<void(
      std::vector<std::unique_ptr<TabObservationResponse>>)>;

  ~TabObservationController();

  TabObservationController(const TabObservationController&) = delete;
  TabObservationController& operator=(const TabObservationController&) = delete;

  // Starts observing the non-null `web_state`. `journal` must be non-null and,
  // along with `page_context_wrapper_factory` (if non-null), must outlive the
  // returned controller; defaults to `DefaultPageContextWrapperFactory` when
  // `page_context_wrapper_factory` is null. `callback` must be non-null, always
  // runs asynchronously as on Desktop, may destroy the returned controller, and
  // is dropped if destruction occurs first.
  [[nodiscard]] static std::unique_ptr<TabObservationController> ObserveTab(
      ActorTaskId task_id,
      AggregatedJournal* journal,
      web::WebState* web_state,
      SingleObservationCallback callback,
      PageContextWrapperFactory* page_context_wrapper_factory = nullptr);

  // Observes each distinct, non-null WebState in the non-empty `web_states`
  // under a shared `TabObservationController` journal span tagged with
  // `result_code`. Lifetime and `callback` guarantees match `ObserveTab()`.
  // TODO(crbug.com/593049114): Retry failed observations once and reload
  // crashed tabs before observing, like Desktop's `TabObservationController`.
  [[nodiscard]] static std::unique_ptr<TabObservationController> ObserveTabs(
      ActorTaskId task_id,
      AggregatedJournal* journal,
      const std::vector<web::WebState*>& web_states,
      mojom::ActionResultCode result_code,
      BatchObservationCallback callback,
      PageContextWrapperFactory* page_context_wrapper_factory = nullptr);

 private:
  TabObservationController(
      ActorTaskId task_id,
      AggregatedJournal* journal,
      PageContextWrapperFactory* page_context_wrapper_factory);

  // Owns an in-flight `PageContextWrapper` and its `RequestTabObservation`
  // journal span.
  struct PendingObservation {
    PendingObservation(
        PageContextWrapper* wrapper,
        std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry);
    PendingObservation(const PendingObservation&) = delete;
    PendingObservation& operator=(const PendingObservation&) = delete;
    ~PendingObservation();

    PageContextWrapper* wrapper;
    std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry;
  };

  // Starts observing a validated, non-duplicate `web_state`.
  void StartTabObservation(web::WebState* web_state,
                           SingleObservationCallback callback);

  // Starts a batch of tab observations under a shared journal span.
  void StartTabsObservation(const std::vector<web::WebState*>& web_states,
                            mojom::ActionResultCode result_code,
                            BatchObservationCallback callback);

  // Handles completion of a single tab's PageContext extraction.
  void OnPageContextExtractionComplete(
      web::WebStateID web_state_id,
      const GURL& last_committed_url,
      SingleObservationCallback callback,
      PageContextWrapperCallbackResponse response);

  // Delivers a single tab's observation, posted from its extraction completion.
  void DeliverObservation(SingleObservationCallback callback,
                          std::unique_ptr<TabObservationResponse> response);

  // Caches the observed page content and delivers a single-tab `ObserveTab()`
  // result.
  void OnSingleObservationComplete(
      SingleObservationCallback callback,
      std::unique_ptr<TabObservationResponse> response);

  // Ends the batch journal span, caches observed page content for each tab, and
  // delivers collected observations.
  void OnBatchObservationComplete(
      BatchObservationCallback callback,
      std::vector<std::unique_ptr<TabObservationResponse>> responses);

  // Caches actionable `AnnotatedPageContent` from `response` on the matching
  // live `WebState`'s `ActorTabHelper`, if still available.
  void CacheObservedPageContent(const TabObservationResponse& response);

  // Identifier of the owning actor task.
  const ActorTaskId task_id_;

  // Journal logging observation spans and data. Owned by `ActorService` and
  // outlives this controller.
  const raw_ref<AggregatedJournal> journal_;

  // Factory creating `PageContextWrapper` instances. Outlives this controller.
  const raw_ref<PageContextWrapperFactory> page_context_wrapper_factory_;

  // Journal span covering an active `ObserveTabs()` batch. Declared before
  // `pending_observations_` so individual `RequestTabObservation` spans end
  // before the enclosing `TabObservationController` span.
  std::unique_ptr<AggregatedJournal::PendingAsyncEntry>
      batch_observation_entry_;

  // In-progress observations and their per-tab journal spans.
  std::map<web::WebStateID, PendingObservation> pending_observations_;

  // Weak pointers to observed `WebState`s, retained until delivery so
  // actionable `AnnotatedPageContent` is cached on `ActorTabHelper` only when
  // the observation is actually delivered to the caller.
  std::map<web::WebStateID, base::WeakPtr<web::WebState>> observed_web_states_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<TabObservationController> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_TAB_OBSERVATION_CONTROLLER_H_

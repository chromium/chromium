// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_PRODUCER_H_
#define COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_PRODUCER_H_

#include <stddef.h>

#include <string>
#include <string_view>
#include <utility>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "components/page_content_annotations/content/logical_page_handle.h"
#include "components/page_content_annotations/content/scoped_stage_execution_tracker.h"

// Demand-driven push subscription primitives for stages in the page content
// pipeline. A `Producer<T>` asynchronously computes per-page artifacts of type
// `T` and composes a `SubscriberRegistry<T>` to track downstream demand,
// broadcast produced artifacts, and wire `ScopedStageExecutionTracker` across
// stages. See `producer_guide.md` for stage patterns and a complete example.

namespace page_content_annotations {

template <typename T>
class SubscriberRegistry;

// Callback invoked by `SubscriberRegistry<T>::Notify()` when a `Producer<T>`
// produces a per-page artifact of type `T` for `logical_page`, passing
// `tracker` to record telemetry for the subscriber's stage. Callers may rely on
// this being a `base::RepeatingCallback` and use standard callback utilities.
template <typename T>
using ConsumerCallback =
    base::RepeatingCallback<void(LogicalPageHandle& logical_page,
                                 ScopedStageExecutionTracker tracker,
                                 const T& payload)>;

// Interface for a pipeline stage or service that asynchronously produces
// per-page artifacts of type `T` (for example, extracted `PageContent` or
// computed `std::vector<PassageEmbedding>`). Active subscriptions also express
// downstream demand to the producer, allowing it to avoid performing expensive
// extraction or model execution when no consumers are subscribed.
template <typename T>
class Producer {
 public:
  Producer() = default;
  Producer(const Producer&) = delete;
  Producer& operator=(const Producer&) = delete;
  virtual ~Producer() = default;

  // Registers `callback` to receive artifacts produced for the downstream
  // pipeline stage named `stage_name` while the returned subscription remains
  // alive. Only delivers artifacts produced after subscribing; artifacts
  // produced prior to subscribing are not replayed. `stage_name` must match a
  // `PageContentMediatorStageName` variant in
  // tools/metrics/histograms/metadata/optimization/histograms.xml.
  virtual base::CallbackListSubscription Subscribe(
      std::string_view stage_name,
      ConsumerCallback<T> callback) = 0;

 protected:
  friend class SubscriberRegistry<T>;

  // Invoked synchronously by `SubscriberRegistry<T>` whenever a subscriber is
  // added or removed so the producer can re-evaluate downstream demand and
  // start or stop upstream subscriptions or background work accordingly.
  virtual void OnSubscribersChanged() = 0;
};

// Component owned by a `Producer<T>` implementation to manage its subscribers,
// track downstream demand, and broadcast produced artifacts.
template <typename T>
class SubscriberRegistry {
 public:
  explicit SubscriberRegistry(Producer<T>& producer) : producer_(producer) {}
  SubscriberRegistry(const SubscriberRegistry&) = delete;
  SubscriberRegistry& operator=(const SubscriberRegistry&) = delete;
  ~SubscriberRegistry() = default;

  // Registers a non-null `callback` for the downstream stage named `stage_name`
  // (non-empty and matching a `PageContentMediatorStageName` variant in
  // tools/metrics/histograms/metadata/optimization/histograms.xml) and invokes
  // the owning `Producer`'s `OnSubscribersChanged()` synchronously on
  // registration and when the returned subscription is destroyed (unless this
  // registry has already been destroyed).
  base::CallbackListSubscription Subscribe(std::string_view stage_name,
                                           ConsumerCallback<T> callback) {
    CHECK(!stage_name.empty());
    CHECK(callback);
    ++subscriber_count_;
    // Run `OnSubscriptionRemoved()` when the subscription is destroyed.
    base::ScopedClosureRunner on_removed_runner(
        base::BindOnce(&SubscriberRegistry::OnSubscriptionRemoved,
                       weak_ptr_factory_.GetWeakPtr()));
    base::CallbackListSubscription subscription =
        callback_list_.Add(base::BindRepeating(
            [](const std::string& stage,
               const ConsumerCallback<T>& consumer_callback,
               const base::ScopedClosureRunner&,
               base::WeakPtr<LogicalPageHandle> logical_page,
               const ScopedStageExecutionTracker& completed_stage_tracker,
               const T& payload) {
              if (logical_page) {
                consumer_callback.Run(
                    *logical_page,
                    ScopedStageExecutionTracker::CreateForDownstreamStage(
                        stage, completed_stage_tracker),
                    payload);
              }
            },
            std::string(stage_name), std::move(callback),
            base::OwnedRef(std::move(on_removed_runner))));
    producer_->OnSubscribersChanged();
    return subscription;
  }

  bool HasSubscribers() const { return subscriber_count_ > 0; }
  size_t GetSubscriberCount() const { return subscriber_count_; }

  // Broadcasts `payload` for `logical_page` to active subscribers, passing each
  // a downstream `ScopedStageExecutionTracker` bound to its registered
  // `stage_name` and inheriting cumulative pipeline timing from
  // `completed_stage_tracker` (which must already have recorded
  // `Status::kSucceeded` for `logical_page`). Stops notifying remaining
  // subscribers if an earlier callback invalidates `logical_page`.
  void Notify(LogicalPageHandle& logical_page,
              const ScopedStageExecutionTracker& completed_stage_tracker,
              const T& payload) {
    CHECK(completed_stage_tracker.HasSucceededFor(logical_page));
    callback_list_.Notify(logical_page.GetWeakPtr(), completed_stage_tracker,
                          payload);
  }

 private:
  void OnSubscriptionRemoved() {
    CHECK_GT(subscriber_count_, 0u);
    --subscriber_count_;
    producer_->OnSubscribersChanged();
  }

  size_t subscriber_count_ = 0;
  base::RepeatingCallbackList<void(base::WeakPtr<LogicalPageHandle>,
                                   const ScopedStageExecutionTracker&,
                                   const T&)>
      callback_list_;
  const raw_ref<Producer<T>> producer_;
  base::WeakPtrFactory<SubscriberRegistry<T>> weak_ptr_factory_{this};
};

}  // namespace page_content_annotations

#endif  // COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_PRODUCER_H_

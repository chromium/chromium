// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/accessibility/ax_post_layout_callback_queue.h"

#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/location.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_lifecycle.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/page_animator.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object_cache_impl.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

namespace {

enum class FrameTreeState { kDetached, kDirtyLayout, kCleanLayout };

bool IsDocumentLayoutCleanInternal(const Document& doc,
                                   bool check_invalidation_disallowed) {
  const LocalFrameView* view = doc.View();
  const LayoutView* layout_view = doc.GetLayoutView();
  return view && layout_view &&
         (!check_invalidation_disallowed || !doc.InvalidationDisallowed()) &&
         doc.Lifecycle().GetState() >= DocumentLifecycle::kPrePaintClean &&
         !doc.NeedsLayoutTreeUpdate() && !view->NeedsLayout() &&
         !layout_view->NeedsPaintPropertyUpdate() &&
         !layout_view->DescendantNeedsPaintPropertyUpdate();
}

FrameTreeState GetFrameTreeState(const Document& doc,
                                 const AXObjectCacheImpl* cache,
                                 bool check_invalidation_disallowed = true) {
  const LocalFrame* frame = doc.GetFrame();
  const LocalFrameView* main_view = doc.View();
  if (!frame || !main_view) {
    return FrameTreeState::kDetached;
  }
  bool clean = true;
  for (const LocalFrame* curr = frame; curr;
       curr = DynamicTo<LocalFrame>(curr->Tree().Parent())) {
    const LocalFrameView* view = curr->View();
    if (!view || (!curr->IsLocalRoot() && !view->IsAttached())) {
      return FrameTreeState::kDetached;
    }
    if (clean && (!curr->GetDocument() ||
                  !IsDocumentLayoutCleanInternal(
                      *curr->GetDocument(), check_invalidation_disallowed))) {
      clean = false;
    }
  }
  if (clean && main_view->IsUpdatingLifecycle()) {
    clean = false;
  }
  if (clean && cache) {
    if (const Document* popup_doc = cache->GetPopupDocumentIfShowing();
        popup_doc && (!IsDocumentLayoutCleanInternal(
                          *popup_doc, check_invalidation_disallowed) ||
                      popup_doc->View()->IsUpdatingLifecycle())) {
      clean = false;
    }
  }
  return clean ? FrameTreeState::kCleanLayout : FrameTreeState::kDirtyLayout;
}

void ScheduleVisualUpdate(Document& doc) {
  if (Page* page = doc.GetPage();
      page && !page->Animator().IsServicingAnimations()) {
    page->Animator().ScheduleVisualUpdate(doc.GetFrame());
  }
}

}  // namespace

AXPostLayoutCallbackQueue::AXPostLayoutCallbackQueue(AXObjectCacheImpl& cache)
    : PageVisibilityObserver(cache.GetDocument().GetPage()), cache_(cache) {}

// static
bool AXPostLayoutCallbackQueue::IsDocumentLayoutClean(const Document& doc) {
  return IsDocumentLayoutCleanInternal(doc,
                                       /*check_invalidation_disallowed=*/true);
}

// static
bool AXPostLayoutCallbackQueue::IsFrameTreeLayoutClean(const Document& doc) {
  return GetFrameTreeState(
             doc, To<AXObjectCacheImpl>(doc.ExistingAXObjectCache())) ==
         FrameTreeState::kCleanLayout;
}

// static
bool AXPostLayoutCallbackQueue::IsFrameTreeLayoutClean(
    const AXObjectCacheImpl& cache) {
  return GetFrameTreeState(cache.GetDocument(), &cache) ==
         FrameTreeState::kCleanLayout;
}

void AXPostLayoutCallbackQueue::Enqueue(base::OnceClosure callback,
                                        bool allow_unthrottle) {
  CHECK(callback);
  if (!cache_->CanProcessPostLayoutCallbacks()) {
    return;
  }
  queue_.push_back(Entry{std::move(callback), allow_unthrottle});
  unthrottled_count_ += allow_unthrottle;
  Schedule();
}

void AXPostLayoutCallbackQueue::DidFinishPostLifecycleSteps(
    const LocalFrameView& view) {
  if (!HasPendingDrainWork() || !cache_->CanProcessPostLayoutCallbacks()) {
    return;
  }
  CHECK_EQ(&view, cache_->GetDocument().View());
  // RunPostLifecycleSteps() holds InvalidationDisallowedScope while notifying
  // observers, so ignore InvalidationDisallowed() here; PostDrainTask() runs
  // asynchronously after the scope exits and Drain() re-checks full IsReady().
  if (!view.IsDisplayLockThrottled() &&
      GetFrameTreeState(cache_->GetDocument(), cache_.Get(),
                        /*check_invalidation_disallowed=*/false) !=
          FrameTreeState::kDetached &&
      (HasUnthrottled() || IsReady(/*allow_unthrottle=*/false,
                                   /*check_invalidation_disallowed=*/false))) {
    PostDrainTask();
  } else {
    Schedule(/*after_flush=*/false, /*in_post_lifecycle=*/true);
  }
}

void AXPostLayoutCallbackQueue::PageVisibilityChanged() {
  if (HasPendingDrainWork()) {
    Schedule();
  }
}

void AXPostLayoutCallbackQueue::WakeIfReady() {
  if (!draining_ && HasPendingDrainWork() && IsReady(HasUnthrottled())) {
    PostDrainTask();
  }
}

void AXPostLayoutCallbackQueue::OnSerializationReceived(
    bool scheduled_immediate) {
  if (!std::exchange(pending_action_serialization_, false) ||
      !scheduled_immediate || !cache_->CanProcessPostLayoutCallbacks()) {
    return;
  }
  if (cache_->GetDocument().View()->CanThrottleRendering() ||
      !cache_->GetDocument().GetPage()->IsPageVisible()) {
    flush_on_drain_ = true;
    Schedule();
  }
}

void AXPostLayoutCallbackQueue::Dispose() {
  SetPage(nullptr);
  if (LocalFrameView* view = cache_->GetDocument().View()) {
    view->CancelOneShotPostLifecycleNotification(this);
  }
  weak_factory_.Invalidate();
  queue_.clear();
  unthrottled_count_ = 0;
  pending_action_serialization_ = false;
  flush_on_drain_ = false;
}

void AXPostLayoutCallbackQueue::Trace(Visitor* visitor) const {
  visitor->Trace(cache_);
  visitor->Trace(weak_factory_);
  LocalFrameView::LifecycleNotificationObserver::Trace(visitor);
  PageVisibilityObserver::Trace(visitor);
}

bool AXPostLayoutCallbackQueue::IsReady(
    bool allow_unthrottle,
    bool check_invalidation_disallowed) const {
  if (!cache_->CanProcessPostLayoutCallbacks() ||
      cache_->lifecycle().GetState() !=
          AXObjectCacheLifecycle::kDeferTreeUpdates ||
      cache_->IsFrozen() || cache_->IsDirty() ||
      GetFrameTreeState(cache_->GetDocument(), cache_.Get(),
                        check_invalidation_disallowed) !=
          FrameTreeState::kCleanLayout) {
    return false;
  }
  return !cache_->GetDocument().View()->IsDisplayLockThrottled() ||
         allow_unthrottle;
}

void AXPostLayoutCallbackQueue::Schedule(bool after_flush,
                                         bool in_post_lifecycle) {
  if (draining_ || !HasPendingDrainWork() ||
      !cache_->CanProcessPostLayoutCallbacks()) {
    return;
  }
  const bool has_unthrottled = HasUnthrottled();
  if (!after_flush && !in_post_lifecycle && IsReady(has_unthrottled)) {
    PostDrainTask();
    return;
  }

  LocalFrameView* view = cache_->GetDocument().View();
  Page* page = cache_->GetDocument().GetPage();
  CHECK(view && page);

  const FrameTreeState frame_state =
      GetFrameTreeState(cache_->GetDocument(), cache_.Get(),
                        /*check_invalidation_disallowed=*/!in_post_lifecycle);
  const bool blocked_by_lock_or_detach =
      view->IsDisplayLockThrottled() ||
      frame_state == FrameTreeState::kDetached;

  // Arm one-shot post-lifecycle observer before returning on lock/detach/hidden
  // so queued callbacks wake when unlocked/re-attached/shown without spinning.
  // Non-locked/non-detached observers also use kFireWhenThrottled so cleaning
  // -> throttling transitions inside RunPostLifecycleSteps wake without
  // spinning.
  view->RequestOneShotPostLifecycleNotification(
      this, blocked_by_lock_or_detach
                ? LocalFrameView::PostLifecycleNotificationBehavior::
                      kSuppressWhenThrottled
                : LocalFrameView::PostLifecycleNotificationBehavior::
                      kFireWhenThrottled);

  if (blocked_by_lock_or_detach || !page->IsPageVisible()) {
    if (has_unthrottled && !after_flush && !in_post_lifecycle &&
        !blocked_by_lock_or_detach) {
      PostDrainTask();
    }
    return;
  }

  if (has_unthrottled) {
    ScheduleVisualUpdate(cache_->GetDocument());
    if (Document* popup_doc = cache_->GetPopupDocumentIfShowing();
        popup_doc && !IsDocumentLayoutClean(*popup_doc)) {
      ScheduleVisualUpdate(*popup_doc);
    }
    return;
  }

  if (!cache_->HasSerializationInFlightOrScheduled() ||
      frame_state != FrameTreeState::kCleanLayout) {
    cache_->ScheduleAXUpdate();
  }
}

void AXPostLayoutCallbackQueue::PostDrainTask() {
  if (draining_ || !HasPendingDrainWork() ||
      !cache_->CanProcessPostLayoutCallbacks() ||
      weak_factory_.HasWeakCells()) {
    return;
  }
  cache_->GetDocument()
      .GetTaskRunner(TaskType::kInternalDefault)
      ->PostTask(FROM_HERE,
                 BindOnce(&AXPostLayoutCallbackQueue::Drain,
                          WrapPersistent(weak_factory_.GetWeakCell())));
}

bool AXPostLayoutCallbackQueue::FlushUnthrottled() {
  auto can_flush = [&](FrameTreeState state) {
    return state != FrameTreeState::kDetached &&
           cache_->CanProcessPostLayoutCallbacks() && !cache_->IsFrozen() &&
           !cache_->GetDocument().View()->IsDisplayLockThrottled();
  };
  const FrameTreeState state =
      GetFrameTreeState(cache_->GetDocument(), cache_.Get());
  if (!can_flush(state) ||
      !cache_->FlushLifecycleAndCommitAXUpdates(
          /*update_lifecycles=*/state != FrameTreeState::kCleanLayout,
          /*commit_when_in_flight=*/false, [&] {
            return can_flush(
                GetFrameTreeState(cache_->GetDocument(), cache_.Get()));
          })) {
    return false;
  }
  flush_on_drain_ = false;
  if (cache_->CanProcessPostLayoutCallbacks() &&
      cache_->RequestImmediateActionSerializationIfInFlight()) {
    pending_action_serialization_ = true;
  }
  return true;
}

void AXPostLayoutCallbackQueue::Drain() {
  weak_factory_.Invalidate();
  bool ran_unthrottled = false;
  bool flush_failed = false;
  bool post_loop_flushed = false;

  {
    base::AutoReset<bool> draining(&draining_, true);
    for (wtf_size_t initial_remaining = queue_.size();
         !queue_.empty() && cache_->CanProcessPostLayoutCallbacks();) {
      if (!IsReady(HasUnthrottled())) {
        if (initial_remaining == 0 || !HasUnthrottled()) {
          break;
        }
        FlushUnthrottled();
        if (!IsReady(HasUnthrottled())) {
          flush_failed = true;
          break;
        }
      }
      if (initial_remaining > 0) {
        --initial_remaining;
      }
      Entry entry = std::move(queue_.front());
      queue_.pop_front();
      if (entry.allow_unthrottle) {
        CHECK_GT(unthrottled_count_, 0u);
        --unthrottled_count_;
      }
      ran_unthrottled |= entry.allow_unthrottle;
      cache_->lifecycle_.AdvanceTo(
          AXObjectCacheLifecycle::kProcessPostLayoutCallbacks);
      std::move(entry.callback).Run();
      if (cache_->lifecycle_.IsActive()) {
        cache_->lifecycle_.EnsureStateAtMost(
            AXObjectCacheLifecycle::kDeferTreeUpdates);
      }
    }

    if ((ran_unthrottled || flush_on_drain_) &&
        cache_->CanProcessPostLayoutCallbacks()) {
      post_loop_flushed = true;
      flush_failed |= !FlushUnthrottled();
    }
  }

  weak_factory_.Invalidate();

  if (!cache_->CanProcessPostLayoutCallbacks()) {
    Dispose();
    return;
  }

  if (!HasPendingDrainWork()) {
    return;
  }

  // If post-loop flushing left the queue ready on a hidden page or throttled
  // frame (where no visual frame will arrive to wake it), post a drain task.
  // On visible unthrottled pages, defer remaining re-entrant work to the next
  // frame (after_flush=true) to avoid a tight task-loop spin.
  if (!flush_failed && IsReady(HasUnthrottled())) {
    LocalFrameView* view = cache_->GetDocument().View();
    Page* page = cache_->GetDocument().GetPage();
    if (view && page &&
        (!page->IsPageVisible() || view->CanThrottleRendering())) {
      PostDrainTask();
      return;
    }
  }

  Schedule(/*after_flush=*/flush_failed || post_loop_flushed);
}

}  // namespace blink

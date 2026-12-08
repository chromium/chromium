// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_ACCESSIBILITY_AX_POST_LAYOUT_CALLBACK_QUEUE_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_ACCESSIBILITY_AX_POST_LAYOUT_CALLBACK_QUEUE_H_

#include "base/functional/callback.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/page/page_visibility_observer.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/weak_cell.h"
#include "third_party/blink/renderer/platform/wtf/deque.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

namespace blink {

class AXObjectCacheImpl;
class Document;

// Quarantined post-lifecycle callback queue owned by AXObjectCacheImpl.
// Runs callbacks strictly FIFO at top-level task time once layout, paint
// properties, and AX state are clean, without synchronous re-entrancy.
class MODULES_EXPORT AXPostLayoutCallbackQueue final
    : public GarbageCollected<AXPostLayoutCallbackQueue>,
      public LocalFrameView::LifecycleNotificationObserver,
      public PageVisibilityObserver {
 public:
  explicit AXPostLayoutCallbackQueue(AXObjectCacheImpl& cache);

  static bool IsDocumentLayoutClean(const Document& doc);
  static bool IsFrameTreeLayoutClean(const Document& doc);
  static bool IsFrameTreeLayoutClean(const AXObjectCacheImpl& cache);

  void Enqueue(base::OnceClosure callback, bool allow_unthrottle);
  void DidFinishPostLifecycleSteps(const LocalFrameView& view) override;
  void PageVisibilityChanged() override;
  void WakeIfReady();
  void OnSerializationReceived(bool scheduled_immediate);
  void Dispose();

  bool HasUnthrottled() const {
    return unthrottled_count_ > 0 || flush_on_drain_;
  }
  bool IsDraining() const { return draining_; }
  wtf_size_t PendingCountForTesting() const { return queue_.size(); }
  bool HasPendingDrainForTesting() const {
    return weak_factory_.HasWeakCells();
  }

  void Trace(Visitor* visitor) const override;

 private:
  struct Entry {
    base::OnceClosure callback;
    bool allow_unthrottle = false;
  };

  bool HasPendingDrainWork() const {
    return !queue_.empty() || flush_on_drain_;
  }
  bool IsReady(bool allow_unthrottle,
               bool check_invalidation_disallowed = true) const;
  void Schedule(bool after_flush = false, bool in_post_lifecycle = false);
  void PostDrainTask();
  bool FlushUnthrottled();
  void Drain();

  Member<AXObjectCacheImpl> cache_;
  Deque<Entry> queue_;
  wtf_size_t unthrottled_count_ = 0;
  bool pending_action_serialization_ = false;
  bool flush_on_drain_ = false;
  bool draining_ = false;
  WeakCellFactory<AXPostLayoutCallbackQueue> weak_factory_{this};
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_ACCESSIBILITY_AX_POST_LAYOUT_CALLBACK_QUEUE_H_

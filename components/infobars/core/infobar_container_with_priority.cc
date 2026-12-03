// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/infobars/core/infobar_container_with_priority.h"

#include <stddef.h>

#include <algorithm>
#include <string>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_container.h"
#include "components/infobars/core/infobar_delegate.h"
#include "components/infobars/core/infobar_manager.h"

namespace infobars {

namespace {

// Helper to get histogram suffix based on priority.
std::string GetPrioritySuffix(InfoBarDelegate::InfobarPriority priority) {
  switch (priority) {
    case InfoBarDelegate::InfobarPriority::kCriticalSecurity:
      return "CriticalSecurity";
    case InfoBarDelegate::InfobarPriority::kDefault:
      return "Default";
    case InfoBarDelegate::InfobarPriority::kLow:
      return "Low";
  }

  NOTREACHED();
}

bool IsCloseable(const InfoBar* infobar) {
  return !infobar->delegate() || infobar->delegate()->IsCloseable();
}
}  // namespace

InfoBarContainerWithPriority::InfoBarContainerWithPriority(Delegate* delegate)
    : InfoBarContainer(delegate) {}

InfoBarContainerWithPriority::~InfoBarContainerWithPriority() = default;

size_t InfoBarContainerWithPriority::GetInfoBarPriorityCapFor(
    InfoBarDelegate::InfobarPriority priority) const {
  switch (priority) {
    case InfoBarDelegate::InfobarPriority::kCriticalSecurity:
      return 2;
    case InfoBarDelegate::InfobarPriority::kDefault:
      return 1;
    case InfoBarDelegate::InfobarPriority::kLow:
      return 1;
  }

  NOTREACHED();
}

void InfoBarContainerWithPriority::ChangeInfoBarManager(
    InfoBarManager* infobar_manager) {
  scoped_observation_.Reset();

  bool state_changed = !infobars().empty();
  {
    // Use the base class's mechanism to suppress all intermediate calls to
    // OnInfoBarStateChanged. This ensures we only re-layout the UI once.
    base::AutoReset<bool> ignore_changes(&ignore_infobar_state_changed_, true);

    // Hide and remove all existing infobars without animation. Hiding the
    // infobar triggers its removal from the container.
    while (!infobars().empty()) {
      infobars().front()->Hide(false);
    }

    // If there are items left in the queue when the manager changes/shuts down,
    // they are considered "starved".
    if (!pending_infobars_.empty()) {
      base::UmaHistogramCounts100("InfoBar.Prioritization.StarvedCount",
                                  pending_infobars_.size());
      for (const auto& entry : pending_infobars_) {
        if (entry.infobar && entry.infobar->delegate()) {
          base::UmaHistogramSparse("InfoBar.Prioritization.Starved",
                                   entry.infobar->delegate()->GetIdentifier());
        }
      }
    }

    pending_infobars_.clear();
    visible_.clear();

    NotifyPendingCountChangedIfNeeded();

    if (infobar_manager) {
      scoped_observation_.Observe(infobar_manager);
      if (!manager()->infobars().empty()) {
        state_changed = true;
      }

      // OnInfoBarAdded contains the AdmitOrQueue logic needed to properly
      // handle prioritization. Iterate over a snapshot of the initial infobars
      // because showing an infobar fires a synchronous native accessibility
      // alert that may re-entrantly mutate `manager()->infobars()` or change
      // the observed manager. Any infobar added re-entrantly is handled by
      // OnInfoBarAdded().
      const std::vector<InfoBar*> initial_infobars(
          manager()->infobars().begin(), manager()->infobars().end());
      for (InfoBar* infobar : initial_infobars) {
        if (manager() != infobar_manager) {
          return;
        }
        if (!std::ranges::contains(manager()->infobars(), infobar)) {
          continue;
        }
        const auto priority = infobar->delegate()
                                  ? infobar->delegate()->GetPriority()
                                  : InfoBarDelegate::InfobarPriority::kDefault;
        AdmitOrQueue(infobar, priority, /*animate=*/false);
      }
    }
  }

  NotifyPendingCountChangedIfNeeded();

  if (state_changed) {
    OnInfoBarStateChanged(false);
  }
}

void InfoBarContainerWithPriority::OnInfoBarAdded(InfoBar* infobar) {
  const auto priority = infobar->delegate()
                            ? infobar->delegate()->GetPriority()
                            : InfoBarDelegate::InfobarPriority::kDefault;
  AdmitOrQueue(infobar, priority, /*animate=*/true);
  NotifyPendingCountChangedIfNeeded();
}

void InfoBarContainerWithPriority::OnInfoBarRemoved(InfoBar* infobar,
                                                    bool animate) {
  // An infobar is being removed from the manager. It could be in our visible
  // list or our pending list. We must remove it from whichever list it's in
  // to prevent holding a dangling pointer.
  //
  // 1. Try to remove from pending.
  size_t pending_removed = std::erase_if(
      pending_infobars_, [infobar](const PendingInfoBarEntry& entry) {
        return entry.infobar == infobar;
      });

  // 2. Try to remove from visible.
  size_t visible_removed = ClearVisible(infobar);

  if (visible_removed > 0) {
    // It was visible, so it is in the base container.
    // We must call base::OnInfoBarRemoved to clear owner and remove from view.
    InfoBarContainer::OnInfoBarRemoved(infobar, animate);

    // Now that a slot is free, try to promote from pending.
    Promote();
  } else {
    // It was not visible. It must have been pending. Do NOT call
    // base::OnInfoBarRemoved because it was never added to the base container.
    CHECK(pending_removed > 0 || !infobar->delegate());
  }

  NotifyPendingCountChangedIfNeeded();
}

void InfoBarContainerWithPriority::OnInfoBarReplaced(InfoBar* old_infobar,
                                                     InfoBar* new_infobar) {
  const auto new_priority = new_infobar->delegate()
                                ? new_infobar->delegate()->GetPriority()
                                : InfoBarDelegate::InfobarPriority::kDefault;
  const size_t pending_removed = std::erase_if(
      pending_infobars_, [old_infobar](const PendingInfoBarEntry& entry) {
        return entry.infobar == old_infobar;
      });
  if (pending_removed > 0) {
    AdmitOrQueue(new_infobar, new_priority, /*animate=*/false,
                 /*allow_duplicate=*/true);
    NotifyPendingCountChangedIfNeeded();
    return;
  }

  const bool was_visible = ClearVisible(old_infobar) > 0;

  if (was_visible && !CanAdmit(new_infobar, new_priority)) {
    // The replacement is outranked by a queued infobar: queue it and promote.
    InfoBarContainer::OnInfoBarRemoved(old_infobar, /*animate=*/false);
    EnqueueInfoBar(new_infobar, new_priority);
    Promote();
    NotifyPendingCountChangedIfNeeded();
    return;
  }

  // Let the base class update its own internal state (infobars_ list and
  // platform-specific views). This keeps the usual lifetime and container
  // invariants intact and avoids double-calling CloseSoon().
  InfoBarContainer::OnInfoBarReplaced(old_infobar, new_infobar);

  // If the old infobar was visible, the replacement should be tracked as
  // visible as well, under its priority.
  if (was_visible) {
    MarkVisible(new_infobar, new_priority);
    Promote();
    NotifyPendingCountChangedIfNeeded();
  }
}

void InfoBarContainerWithPriority::AddInfoBarAndTrack(
    InfoBar* infobar,
    size_t position,
    bool animate,
    InfoBarDelegate::InfobarPriority priority) {
  MarkVisible(infobar, priority);
  AddInfoBar(infobar, position, animate);
  RecordInfoBarPendingQueueSize();
}

bool InfoBarContainerWithPriority::CanAdmit(
    const InfoBar* infobar,
    InfoBarDelegate::InfobarPriority priority) const {
  if (!IsCloseable(infobar)) {
    return true;
  }

  // 1) Handle CRITICAL priority.
  if (priority == InfoBarDelegate::InfobarPriority::kCriticalSecurity) {
    return CountVisible(priority) < GetInfoBarPriorityCapFor(priority);
  }

  // From this point on, only DEFAULT and LOW priorities are handled.
  // Lower priorities are queued if any CRITICAL-priority infobar is visible
  // or pending.
  if (CountVisible(InfoBarDelegate::InfobarPriority::kCriticalSecurity) > 0 ||
      HasPendingOfPriority(
          InfoBarDelegate::InfobarPriority::kCriticalSecurity)) {
    return false;
  }

  // 2) Handle DEFAULT priority.
  if (priority == InfoBarDelegate::InfobarPriority::kDefault) {
    // A DEFAULT-priority infobar is only shown if its cap has not been
    // reached and it would not preempt an already-visible LOW-priority one.
    return CountVisible(InfoBarDelegate::InfobarPriority::kLow) == 0 &&
           CountVisible(priority) < GetInfoBarPriorityCapFor(priority);
  }

  // 3) Handle LOW priority.
  //
  // A LOW-priority infobar is only shown if no higher-priority infobars are
  // visible or pending, and if its own cap has not been reached.
  return CountVisible(InfoBarDelegate::InfobarPriority::kDefault) == 0 &&
         !HasPendingOfPriority(InfoBarDelegate::InfobarPriority::kDefault) &&
         CountVisible(priority) < GetInfoBarPriorityCapFor(priority);
}

void InfoBarContainerWithPriority::AdmitOrQueue(
    InfoBar* infobar,
    InfoBarDelegate::InfobarPriority priority,
    bool animate,
    bool allow_duplicate) {
  // If an identical infobar is already in the queue, do nothing. This avoids
  // enqueuing duplicates.
  if (!allow_duplicate && IsDuplicateOfPending(infobar)) {
    return;
  }

  if (CanAdmit(infobar, priority)) {
    AddInfoBarAndTrack(infobar, infobars().size(), animate, priority);
  } else {
    EnqueueInfoBar(infobar, priority);
  }
}

void InfoBarContainerWithPriority::Promote() {
  // 1) Promote CRITICAL-priority infobars.
  PromoteInfobarsOfPriority(
      InfoBarDelegate::InfobarPriority::kCriticalSecurity,
      GetInfoBarPriorityCapFor(
          InfoBarDelegate::InfobarPriority::kCriticalSecurity));

  // Defer LOW-priority promotion if any DEFAULT-priority infobar is visible or
  // pending.
  if (CountVisible(InfoBarDelegate::InfobarPriority::kCriticalSecurity) > 0 ||
      HasPendingOfPriority(
          InfoBarDelegate::InfobarPriority::kCriticalSecurity)) {
    return;
  }

  // 2) Promote DEFAULT-priority infobars.
  PromoteInfobarsOfPriority(
      InfoBarDelegate::InfobarPriority::kDefault,
      GetInfoBarPriorityCapFor(InfoBarDelegate::InfobarPriority::kDefault));

  // Defer LOW-priority promotion if any DEFAULT-priority infobar is visible or
  // pending.
  if (CountVisible(InfoBarDelegate::InfobarPriority::kDefault) > 0 ||
      HasPendingOfPriority(InfoBarDelegate::InfobarPriority::kDefault)) {
    return;
  }

  // 3) Promote LOW-priority infobars.
  PromoteInfobarsOfPriority(
      InfoBarDelegate::InfobarPriority::kLow,
      GetInfoBarPriorityCapFor(InfoBarDelegate::InfobarPriority::kLow));
}

void InfoBarContainerWithPriority::PromoteInfobarsOfPriority(
    InfoBarDelegate::InfobarPriority priority,
    size_t priority_cap) {
  while (CountVisible(priority) < priority_cap) {
    auto it = std::ranges::find(pending_infobars_, priority,
                                &PendingInfoBarEntry::priority);
    if (it == pending_infobars_.end()) {
      break;
    }

    const base::TimeDelta wait_time = base::TimeTicks::Now() - it->enqueued_at;
    base::UmaHistogramMediumTimes(
        base::StrCat({"InfoBar.Prioritization.", GetPrioritySuffix(priority),
                      "WaitTime"}),
        wait_time);

    InfoBar* bar_to_promote = it->infobar;
    pending_infobars_.erase(it);
    AddInfoBarAndTrack(bar_to_promote, infobars().size(), /*animate=*/true,
                       priority);
  }
}

void InfoBarContainerWithPriority::EnqueueInfoBar(
    InfoBar* infobar,
    InfoBarDelegate::InfobarPriority priority) {
  // Find the first entry with a lower priority.
  auto it = std::ranges::find_if(
      pending_infobars_,
      [priority](const auto& other) { return other.priority < priority; });

  // Insert the new entry before it. This maintains a descending priority
  // order. For entries of the same priority, this preserves FIFO order
  // because new entries are added to the end of their priority group.
  pending_infobars_.insert(it, {.infobar = infobar,
                                .priority = priority,
                                .enqueued_at = base::TimeTicks::Now()});
}

bool InfoBarContainerWithPriority::IsDuplicateOfPending(
    InfoBar* infobar) const {
  if (!infobar || !infobar->delegate()) {
    return false;
  }
  return std::ranges::any_of(pending_infobars_, [&](const auto& pending) {
    return pending.infobar && pending.infobar->delegate() &&
           pending.infobar->delegate()->EqualsDelegate(infobar->delegate());
  });
}

void InfoBarContainerWithPriority::MarkVisible(
    InfoBar* infobar,
    InfoBarDelegate::InfobarPriority priority) {
  visible_.push_back({.infobar = infobar,
                      .priority = priority,
                      .closeable = IsCloseable(infobar)});
}

size_t InfoBarContainerWithPriority::ClearVisible(InfoBar* infobar) {
  return std::erase_if(visible_, [infobar](const VisibleEntry& entry) {
    return entry.infobar == infobar;
  });
}

size_t InfoBarContainerWithPriority::CountVisible(
    InfoBarDelegate::InfobarPriority priority) const {
  return std::ranges::count_if(visible_, [priority](const VisibleEntry& entry) {
    return entry.closeable && entry.priority == priority;
  });
}

bool InfoBarContainerWithPriority::HasPendingOfPriority(
    InfoBarDelegate::InfobarPriority priority) const {
  return std::ranges::any_of(pending_infobars_, [priority](const auto& entry) {
    return entry.priority == priority;
  });
}

void InfoBarContainerWithPriority::RecordInfoBarPendingQueueSize() {
  base::UmaHistogramExactLinear("InfoBar.Prioritization.QueueSize",
                                static_cast<int>(pending_infobars_.size()), 50);
}

void InfoBarContainerWithPriority::NotifyPendingCountChangedIfNeeded() {
  const size_t count = pending_infobars_.size();
  if (count == last_notified_pending_count_) {
    return;
  }

  last_notified_pending_count_ = count;
  PlatformSpecificPendingInfoBarCountChanged(count);
}

}  // namespace infobars

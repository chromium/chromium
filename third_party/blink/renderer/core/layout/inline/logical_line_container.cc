// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/inline/logical_line_container.h"

#include "base/no_destructor.h"
#include "third_party/blink/renderer/core/layout/inline/logical_line_item.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/wtf/leak_annotations.h"
#include "third_party/blink/renderer/platform/wtf/thread_specific.h"

namespace blink {

namespace {

// Layout passes nest (an inline formatting context can contain atomic inlines
// with inline formatting contexts of their own), so more than one scratch
// container can be in use at a time. This is how many idle ones are kept.
constexpr wtf_size_t kMaxIdleScratchContainers = 8;

using ScratchContainers = GCedHeapVector<Member<LogicalLineContainer>>;

ScratchContainers& IdleScratchContainers() {
  static base::NoDestructor<ThreadSpecific<Persistent<ScratchContainers>>>
      thread_specific_containers;
  Persistent<ScratchContainers>& handle = **thread_specific_containers;
  if (!handle) {
    handle = MakeGarbageCollected<ScratchContainers>();
    LEAK_SANITIZER_IGNORE_OBJECT(&handle);
  }
  return *handle;
}

}  // namespace

LogicalLineContainer::LogicalLineContainer()
    : base_line_(MakeGarbageCollected<LogicalLineItems>()) {}

// static
LogicalLineContainer* LogicalLineContainer::AcquireScratch() {
  ScratchContainers& idle = IdleScratchContainers();
  if (idle.empty()) {
    return MakeGarbageCollected<LogicalLineContainer>();
  }
  LogicalLineContainer* container = idle.back();
  idle.pop_back();
  return container;
}

// static
void LogicalLineContainer::ReleaseScratch(LogicalLineContainer* container) {
  DCHECK(container);
  container->Clear();
  // `Clear()` does not reset this. Only annotation lines are propagated, and
  // `Clear()` drops those.
  DCHECK(!container->BaseLine().WasPropagated());
  ScratchContainers& idle = IdleScratchContainers();
  DCHECK(!idle.Contains(container));
  if (idle.size() < kMaxIdleScratchContainers) {
    idle.push_back(container);
  }
}

void LogicalLineContainer::Trace(Visitor* visitor) const {
  visitor->Trace(base_line_);
  visitor->Trace(annotation_line_list_);
}

void LogicalLineContainer::Clear() {
  base_line_->clear();
  for (auto& line : annotation_line_list_) {
    line->clear();
  }
  annotation_line_list_.clear();
  text_fit_scale_ = 1.0f;
}

void LogicalLineContainer::Shrink() {
  base_line_->Shrink(0);
  for (auto& line : annotation_line_list_) {
    line->clear();
  }
  annotation_line_list_.Shrink(0);
  text_fit_scale_ = 1.0f;
}

void LogicalLineContainer::MoveInBlockDirection(LayoutUnit delta) {
  base_line_->MoveInBlockDirection(delta);
  for (auto& line : annotation_line_list_) {
    line->MoveInBlockDirection(delta);
  }
}

wtf_size_t LogicalLineContainer::EstimatedFragmentItemCount() const {
  wtf_size_t count = 1 + base_line_->size();
  for (const auto& line : annotation_line_list_) {
    count += 1 + line->size();
  }
  return count;
}

}  // namespace blink

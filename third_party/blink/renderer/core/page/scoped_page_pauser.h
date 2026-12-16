/*
 * Copyright (C) 2006, 2007, 2008, 2009 Apple Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_PAGE_SCOPED_PAGE_PAUSER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_PAGE_SCOPED_PAGE_PAUSER_H_

#include <optional>

#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/scheduler/public/event_loop.h"
#include "third_party/blink/renderer/platform/scheduler/public/main_thread_scheduler.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"

namespace v8 {
class Isolate;
}

namespace blink {

// Kill-switch. When enabled, defers Blink microtask checkpoints while inside a
// `ScopedPagePauser` (or DevTools pause loop) entered or destroyed with an
// active V8 context on the call stack (e.g., scripted `window.print()`,
// `alert()`, or a DevTools breakpoint pause).
CORE_EXPORT BASE_DECLARE_FEATURE(kDeferMicrotasksInScopedPagePauserWithScript);

class Page;

class CORE_EXPORT ScopedPagePauser final {
  USING_FAST_MALLOC(ScopedPagePauser);

 public:
  // Defers main-thread microtask checkpoints for its lifetime when `isolate`
  // has an active V8 context and `kDeferMicrotasksInScopedPagePauserWithScript`
  // is enabled.
  class CORE_EXPORT ScopedMicrotaskDeferral final {
    DISALLOW_NEW();

   public:
    explicit ScopedMicrotaskDeferral(v8::Isolate* isolate);
    ScopedMicrotaskDeferral(const ScopedMicrotaskDeferral&) = delete;
    ScopedMicrotaskDeferral& operator=(const ScopedMicrotaskDeferral&) = delete;
    ~ScopedMicrotaskDeferral();

   private:
    std::optional<scheduler::EventLoop::ScopedDeferMicrotasks> deferral_;
  };

  // `isolate` is the V8 isolate associated with the triggering frame/page, used
  // to detect whether JavaScript is active on the stack. Pass `nullptr` only
  // from non-scripted callers (e.g., OomInterventionImpl).
  explicit ScopedPagePauser(v8::Isolate* isolate, Page* primary_page = nullptr);
  ScopedPagePauser(const ScopedPagePauser&) = delete;
  ScopedPagePauser& operator=(const ScopedPagePauser&) = delete;
  ~ScopedPagePauser();

 private:
  friend class Page;

  static void SetPaused(Page* primary_page, bool);
  static bool IsActive();

  const raw_ptr<v8::Isolate> isolate_;
  // Declared before `pause_handle_` so `microtask_deferral_` stays alive
  // throughout `~ScopedPagePauser()` (including `SetPaused(nullptr, false)`)
  // and is destroyed after `pause_handle_`.
  ScopedMicrotaskDeferral microtask_deferral_;
  std::unique_ptr<MainThreadScheduler::RendererPauseHandle> pause_handle_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_PAGE_SCOPED_PAGE_PAUSER_H_

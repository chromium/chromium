// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_BASE_SCOPED_TIME_H_
#define UI_BASE_SCOPED_TIME_H_

#include "base/component_export.h"
#include "base/memory/stack_allocated.h"
#include "base/threading/thread_checker.h"
#include "base/time/time.h"
#include "ui/base/identifier/unique_identifier.h"

namespace ui {

class ScopedTime;

// Unique identifier tagging a `ScopedTime` value so independent callers on the
// same thread do not collide. Declare with `DECLARE_SCOPED_TIME_ID()` (or
// `DECLARE_EXPORTED_SCOPED_TIME_ID()` across components) and define in a .cc
// file with the matching `DEFINE_*` macro.
DECLARE_UNIQUE_IDENTIFIER_TYPE(ScopedTimeId, ScopedTime);

// Associates a `base::TimeTicks` value with a `ScopedTimeId` for the lifetime
// of the scope on the current thread, restoring any previous value for that ID
// on destruction.
//
// Use this to pass a timestamp across intermediate interfaces (such as
// `MenuModel::ExecuteCommand()`) that cannot carry a `base::TimeTicks`
// parameter directly, without threading extra parameters through every layer.
//
// Thread-affine (backed by thread-local storage) and stack-only: nested scopes
// for the same ID shadow outer scopes until exit, while distinct IDs nest
// independently. Timestamps do not cross `PostTask()` or thread boundaries;
// capture `GetCurrent()` before deferring work. Pass a null
// `base::TimeTicks()` to shadow an outer scope when the current dispatch has
// no valid timestamp (for example, a canceled menu or synthetic event). Avoid
// spanning nested run loops, or unrelated work inside the loop may read a
// stale timestamp.
//
// Example:
//   // header:
//   DECLARE_SCOPED_TIME_ID(kMyEventTime);
//   // .cc:
//   DEFINE_SCOPED_TIME_ID(kMyEventTime);
//
//   void OnItemActivated(const ui::Event& event) {
//     ui::ScopedTime scoped_time(kMyEventTime, event.time_stamp());
//     delegate_->ExecuteCommand(command_id, event.flags());
//   }
//
//   void Delegate::ExecuteCommand(int command_id, int event_flags) {
//     base::TimeTicks event_time = ui::ScopedTime::GetCurrent(kMyEventTime);
//     ...
//   }
class [[nodiscard]] COMPONENT_EXPORT(UI_BASE) ScopedTime {
  STACK_ALLOCATED();

 public:
  // `id` must be non-null.
  ScopedTime(ScopedTimeId id, base::TimeTicks time);
  ScopedTime(const ScopedTime&) = delete;
  ScopedTime& operator=(const ScopedTime&) = delete;
  ~ScopedTime();

  // Returns the timestamp bound by the innermost active `ScopedTime` for `id`
  // on this thread, or a null `base::TimeTicks` if none is active or the
  // innermost scope bound a null timestamp. `id` must be non-null.
  static base::TimeTicks GetCurrent(ScopedTimeId id);

 private:
  const ScopedTimeId id_;
  const base::TimeTicks time_;
  const ScopedTime* previous_ = nullptr;
  THREAD_CHECKER(thread_checker_);
};

}  // namespace ui

#define DECLARE_SCOPED_TIME_ID(IdName) \
  DECLARE_UNIQUE_IDENTIFIER_VALUE(::ui::ScopedTimeId, IdName)
#define DEFINE_SCOPED_TIME_ID(IdName) \
  DEFINE_UNIQUE_IDENTIFIER_VALUE(::ui::ScopedTimeId, IdName)

#define DECLARE_EXPORTED_SCOPED_TIME_ID(ExportName, IdName)                \
  DECLARE_EXPORTED_UNIQUE_IDENTIFIER_VALUE(ExportName, ::ui::ScopedTimeId, \
                                           IdName)
#define DEFINE_EXPORTED_SCOPED_TIME_ID(IdName) \
  DEFINE_EXPORTED_UNIQUE_IDENTIFIER_VALUE(::ui::ScopedTimeId, IdName)

#define DEFINE_LOCAL_SCOPED_TIME_ID(IdName)                      \
  DEFINE_MACRO_LOCAL_UNIQUE_IDENTIFIER_VALUE(__FILE__, __LINE__, \
                                             ::ui::ScopedTimeId, IdName)

namespace ui {

// Timestamp (in the `ui::EventTimeForNow()` clock domain) of the `ui::Event`
// or `ui::PlatformEvent` currently being dispatched.
DECLARE_EXPORTED_SCOPED_TIME_ID(COMPONENT_EXPORT(UI_BASE), kInputEventTime);

}  // namespace ui

#endif  // UI_BASE_SCOPED_TIME_H_

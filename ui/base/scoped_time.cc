// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/scoped_time.h"

#include "base/check.h"
#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/time/time.h"

namespace ui {

namespace {

constinit thread_local const ScopedTime* g_current_scoped_time = nullptr;

const ScopedTime* GetCurrentScopedTime() {
  // Workaround false-positive MSAN use-of-uninitialized-value on
  // thread_local storage for loaded libraries:
  // https://github.com/google/sanitizers/issues/1265
  MSAN_UNPOISON(&g_current_scoped_time, sizeof(g_current_scoped_time));
  return g_current_scoped_time;
}

}  // namespace

DEFINE_EXPORTED_SCOPED_TIME_ID(kInputEventTime);

ScopedTime::ScopedTime(ScopedTimeId id, base::TimeTicks time)
    : id_(id), time_(time) {
  CHECK(id_);
  previous_ = GetCurrentScopedTime();
  g_current_scoped_time = this;
}

ScopedTime::~ScopedTime() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  CHECK_EQ(GetCurrentScopedTime(), this);
  g_current_scoped_time = previous_;
}

// static
base::TimeTicks ScopedTime::GetCurrent(ScopedTimeId id) {
  CHECK(id);
  for (const ScopedTime* node = GetCurrentScopedTime(); node;
       node = node->previous_) {
    if (node->id_ == id) {
      return node->time_;
    }
  }
  return base::TimeTicks();
}

}  // namespace ui

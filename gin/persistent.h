// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GIN_PERSISTENT_H_
#define GIN_PERSISTENT_H_

#include "gin/public/cppgc.h"
#include "v8/include/cppgc/persistent.h"
#include "v8/include/cppgc/source-location.h"

namespace gin {

// Wraps a raw pointer into a cppgc::Persistent.
template <typename T>
cppgc::Persistent<T> WrapPersistent(
    T* value,
    const cppgc::SourceLocation& loc = GIN_CPPGC_LOCATION_FROM_HERE) {
  return cppgc::Persistent<T>(value, loc);
}

// Wraps a raw pointer into a cppgc::WeakPersistent.
template <typename T>
cppgc::WeakPersistent<T> WrapWeakPersistent(
    T* value,
    const cppgc::SourceLocation& loc = GIN_CPPGC_LOCATION_FROM_HERE) {
  return cppgc::WeakPersistent<T>(value, loc);
}

}  // namespace gin

#endif  // GIN_PERSISTENT_H_

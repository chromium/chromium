// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GIN_PUBLIC_DEBUG_H_
#define GIN_PUBLIC_DEBUG_H_

#include "build/build_config.h"
#include "gin/gin_export.h"

#if BUILDFLAG(IS_WIN)
#include "v8/include/v8-callbacks.h"
#endif

namespace gin {

class GIN_EXPORT Debug {
 public:
#if BUILDFLAG(IS_WIN)
  /* Sets a callback that is invoked for exceptions that arise in V8-generated
   * code (jitted code or embedded builtins).
   */
  static void SetUnhandledExceptionCallback(
      v8::UnhandledExceptionCallback callback);
#endif
};

}  // namespace gin

#endif  // GIN_PUBLIC_DEBUG_H_

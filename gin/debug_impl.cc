// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "build/build_config.h"
#include "gin/public/debug.h"

#if BUILDFLAG(IS_WIN)
#include "v8/include/v8-initialization.h"
#endif

namespace gin {

#if BUILDFLAG(IS_WIN)
// static
void Debug::SetUnhandledExceptionCallback(
    v8::UnhandledExceptionCallback callback) {
  v8::V8::SetUnhandledExceptionCallback(callback);
}
#endif

}  // namespace gin

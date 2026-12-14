// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/cert/preloaded_strong_keys_data.h"

#include "base/build_time.h"
#include "build/build_config.h"
#include "net/cert/preloaded_strong_keys_source.h"
#include "net/net_buildflags.h"

namespace net {

#if BUILDFLAG(CHROME_ROOT_STORE_SUPPORTED) || BUILDFLAG(IS_FUCHSIA)
namespace {

#include "net/cert/preloaded_strong_keys_static.h"  // nogncheck

}  // namespace
#endif

const PreloadedStrongKeysSource* GetCompiledPreloadedStrongKeysSource() {
#if BUILDFLAG(CHROME_ROOT_STORE_SUPPORTED) || BUILDFLAG(IS_FUCHSIA)
  return &kPreloadedStrongKeysSource;
#else
  return nullptr;
#endif
}

base::Time GetPreloadedStrongKeysBuildTime() {
  return base::GetBuildTime();
}

}  // namespace net

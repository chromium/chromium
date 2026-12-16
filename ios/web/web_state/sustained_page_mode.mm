// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/public/sustained_page_mode.h"

#import <Foundation/Foundation.h>

#import "base/check.h"
#import "build/blink_buildflags.h"
#import "ios/public/provider/web/sustained_page_api.h"
#import "ios/web/common/features.h"

namespace web {

bool IsSustainedPageModeSupported() {
  CHECK([NSThread isMainThread]);
  if (!features::IsSustainedPageModeEnabled()) {
    return false;
  }

#if BUILDFLAG(USE_BLINK)
  return false;
#else
  return provider::IsSustainedPageSupported();
#endif
}

}  // namespace web

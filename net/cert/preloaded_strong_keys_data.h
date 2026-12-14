// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_CERT_PRELOADED_STRONG_KEYS_DATA_H_
#define NET_CERT_PRELOADED_STRONG_KEYS_DATA_H_

#include "base/time/time.h"

namespace net {

struct PreloadedStrongKeysSource;

// Returns the compiled-in PreloadedStrongKeysSource, or nullptr if the
// preloaded list is not compiled into this build.
const PreloadedStrongKeysSource* GetCompiledPreloadedStrongKeysSource();

// Returns the build timestamp used to check timeliness of the compiled-in list.
base::Time GetPreloadedStrongKeysBuildTime();

}  // namespace net

#endif  // NET_CERT_PRELOADED_STRONG_KEYS_DATA_H_

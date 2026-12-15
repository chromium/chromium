// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_BASE_RAND_CALLBACK_H_
#define NET_BASE_RAND_CALLBACK_H_

#include <stdint.h>

#include "base/functional/callback.h"

namespace net {

typedef base::RepeatingCallback<int(int, int)> RandIntCallback;

// Returns a random integer in [0, range), matching base::RandGenerator().
using RandGeneratorCallback = base::RepeatingCallback<uint64_t(uint64_t)>;

}  // namespace net

#endif  // NET_BASE_RAND_CALLBACK_H_

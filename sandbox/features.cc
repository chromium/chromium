// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "sandbox/features.h"

namespace sandbox::features {
#if BUILDFLAG(IS_WIN)
bool IsAppContainerSandboxSupported() {
  // TODO(crbug.com/597405591): Remove this helper once all callers are removed.
  return true;
}
#endif
}  // namespace sandbox::features

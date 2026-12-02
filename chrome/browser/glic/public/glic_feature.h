// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_PUBLIC_GLIC_FEATURE_H_
#define CHROME_BROWSER_GLIC_PUBLIC_GLIC_FEATURE_H_

#include "chrome/browser/glic/host/glic_provider_feature.mojom-shared.h"

namespace glic {

// A Glic feature whose availability depends on the profile's Glic provider.
// Defined in glic_provider_feature.mojom so that chrome://glic/internals can
// use it.
using GlicFeature = mojom::GlicFeature;

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_PUBLIC_GLIC_FEATURE_H_

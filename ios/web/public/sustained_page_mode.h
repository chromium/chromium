// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_PUBLIC_SUSTAINED_PAGE_MODE_H_
#define IOS_WEB_PUBLIC_SUSTAINED_PAGE_MODE_H_

namespace web {

// Whether the web views of a `WebState` use sustained page mode.
enum class SustainedPageMode {
  // Sustained page mode is not used.
  kDefault,
  // Sustained page mode is used. Embedders use this mode only for the
  // `WebState`s that need it, for as long as they need it.
  kActive,
};

// Returns whether `SustainedPageMode::kActive` can be used. When false,
// `WebState::SetSustainedPageMode(kActive)` does nothing. The answer can change
// while the app runs, so callers must not cache it. Must be called on the main
// thread.
bool IsSustainedPageModeSupported();

}  // namespace web

#endif  // IOS_WEB_PUBLIC_SUSTAINED_PAGE_MODE_H_

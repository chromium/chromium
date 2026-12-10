// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_PASTEBOARD_WRITE_OPTIONS_H_
#define IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_PASTEBOARD_WRITE_OPTIONS_H_

#include <optional>

#include "base/time/time.h"

// Options controlling how items are written to the system pasteboard.
struct PasteboardWriteOptions {
  // Restricts items to the local device (excluded from Universal Clipboard).
  bool local_only = false;
  // Relative duration after which the system clears the items.
  std::optional<base::TimeDelta> expiration;

  bool operator==(const PasteboardWriteOptions&) const = default;
};

#endif  // IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_PASTEBOARD_WRITE_OPTIONS_H_

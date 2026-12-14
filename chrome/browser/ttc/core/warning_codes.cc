// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/warning_codes.h"

#include <ostream>

#include "base/notreached.h"

namespace ttc {

std::ostream& operator<<(std::ostream& os, WarningCode warning) {
  switch (warning) {
    case WarningCode::kSpeakerMuted:
      return os << "SpeakerMuted";
    case WarningCode::kSpeakerVolumeLow:
      return os << "SpeakerVolumeLow";
    case WarningCode::kPageRestricted:
      return os << "PageRestricted";
    case WarningCode::kSystemMicrophoneMuted:
      return os << "SystemMicrophoneMuted";
  }
  NOTREACHED();
}

}  // namespace ttc

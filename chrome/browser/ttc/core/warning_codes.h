// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_WARNING_CODES_H_
#define CHROME_BROWSER_TTC_CORE_WARNING_CODES_H_

#include <iosfwd>

namespace ttc {

// Problems that the user is warned about while a TTC session continues.
enum class WarningCode {
  // The system muted the default audio output, so the user can't hear the
  // model's replies.
  kSpeakerMuted,

  // The default audio output's volume is so low that the user might not hear
  // the model's replies.
  kSpeakerVolumeLow,
};

std::ostream& operator<<(std::ostream& os, WarningCode warning);

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_WARNING_CODES_H_

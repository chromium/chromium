// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/ai_prototyping/utils/stream_transport_util.h"

namespace ai_prototyping {

const char* StartClientSessionErrorToString(
    stream_transport::StartClientSessionError error) {
  switch (error) {
    case stream_transport::StartClientSessionError::kChannelUnavailable:
      return "kChannelUnavailable";
    case stream_transport::StartClientSessionError::kSessionLimitReached:
      return "kSessionLimitReached";
    case stream_transport::StartClientSessionError::kSessionIdConflict:
      return "kSessionIdConflict";
    case stream_transport::StartClientSessionError::kTransientError:
      return "kTransientError";
    case stream_transport::StartClientSessionError::kPermanentError:
      return "kPermanentError";
  }
}

}  // namespace ai_prototyping

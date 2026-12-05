// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_MEDIA_SESSION_PUBLIC_CPP_MEDIA_SESSION_ACTION_SET_H_
#define SERVICES_MEDIA_SESSION_PUBLIC_CPP_MEDIA_SESSION_ACTION_SET_H_

#include "base/containers/enum_set.h"
#include "base/containers/span.h"
#include "services/media_session/public/mojom/media_session.mojom-shared.h"

namespace media_session {

using MediaSessionActionSet = base::EnumSet<mojom::MediaSessionAction>;

// Converts a span of actions (which may include unknown future values for this
// [Stable, Extensible] enum) to a MediaSessionActionSet, ignoring unknown
// values.
inline MediaSessionActionSet ToMediaSessionActionSet(
    base::span<const mojom::MediaSessionAction> actions) {
  MediaSessionActionSet action_set;
  for (mojom::MediaSessionAction action : actions) {
    if (mojom::IsKnownEnumValue(action)) {
      action_set.Put(action);
    }
  }
  return action_set;
}

}  // namespace media_session

#endif  // SERVICES_MEDIA_SESSION_PUBLIC_CPP_MEDIA_SESSION_ACTION_SET_H_

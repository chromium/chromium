// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_MEDIA_ROUTER_BROWSER_MIRRORING_TO_FLINGING_SWITCHER_H_
#define COMPONENTS_MEDIA_ROUTER_BROWSER_MIRRORING_TO_FLINGING_SWITCHER_H_

#include "components/media_router/common/media_source.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "url/origin.h"

namespace media_router {

// Returns true if an auto-join request for `source_id` from `origin` in the
// tab identified by `frame_tree_node_id` is eligible to switch an active Cast
// mirroring session to a Cast flinging session.
//
// Eligibility requires:
// - `frame_tree_node_id` identifies the primary main frame of a live
//   WebContents whose last committed origin matches `origin` (non-opaque).
// - `source_id` is a non-streaming Cast presentation URL with at least one
//   Cast app ID.
// - The WebContents has a DefaultPresentationRequest from `origin` whose
//   non-streaming Cast presentation URLs include all Cast app IDs in
//   `source_id`.
//
// Must be called on the UI thread.
bool CanSwitchMirroringToFlinging(const MediaSource::Id& source_id,
                                  const url::Origin& origin,
                                  content::FrameTreeNodeId frame_tree_node_id);

// Switch mirroring session to a flinging session if the site (e.g. WebContents
// associated with the given `frame_tree_node_id`) has an eligible Cast
// DefaultPresentationRequest (e.g. uses the Cast Web Sender).
// Must be called on the UI thread.
void SwitchToFlingingIfPossible(content::FrameTreeNodeId frame_tree_node_id);

}  // namespace media_router

#endif  // COMPONENTS_MEDIA_ROUTER_BROWSER_MIRRORING_TO_FLINGING_SWITCHER_H_

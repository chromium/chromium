// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_GET_POINTER_RESULT_BUILDER_H_
#define CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_GET_POINTER_RESULT_BUILDER_H_

#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool_request.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_snapshot.h"
#include "chrome/browser/actor/tools/tool_result.h"

namespace actor {

struct PointerContext;

// Builds the result of a get_pointer call from `context`, what was captured of
// the page: an image of the page around where the user pointed, with a
// crosshair on each spot, and a description of each spot and of the page
// element there. `locations` are the places the user pointed at, most recent
// first, in the DIP space of the viewport that `context` is of; one outside
// the viewport is left out, since nothing can be shown or found there.
//
// The result's data is a GetPointerToolResult. Its dict, with all positions
// and sizes in the viewport's DIPs:
//
//   {
//     "status": "ok",
//     // In the order the user pointed. "index" is the number on the point's
//     // crosshair when there are several. "kind" is "press", "dwell" (the
//     // pointer rested there) or "moving" (it was only passing). "node" is
//     // the element there as DescribeNodeAtPoint() describes it, and is
//     // absent if there is none. It has the element's identity, which is the
//     // pair of its DOM node id and document id. The server replaces the pair
//     // with the node id that the model knows the element by, or removes it
//     // if there is none.
//     "points": [{"index": 1, "x": 412, "y": 233, "kind": "dwell",
//                 "node": {"dom_node_id": 57, "document_id": "...",
//                          "type": "image", "label": "...",
//                          "bounds": {...}}}],
//     // The part of the viewport that the image shows.
//     "crop_region": {"x": 162, "y": 83, "width": 500, "height": 300},
//     "viewport": {"width": 1280, "height": 720}
//   }
//
// Frames whose documents have another origin than the page's are painted over
// in the image, whichever of the two it shows; see
// PaintOverCrossOriginFrames().
//
// If no location is in the viewport, the user's selection in the page's main
// document is used instead. The image then has no crosshair, and "points" is
// replaced by one of:
//
//   // The start of the selected text.
//   "selection": {"text": "...", "bounds": {...}}
//   // If only whitespace is selected: the first few images and other media
//   // in the selection, each like "node" above but never with its identity.
//   "selection": {"nodes": [{"type": "image", ...}], "bounds": {...}}
//
// A selection outside the viewport, inside a text field, or with neither text
// nor media is ignored.
//
// If no location is in the viewport and there is no such selection, the dict
// is {"status": "no_active_pointer"}, without an image. If the screenshot in
// `context` cannot be made into the image, the result is an error.
//
// Decoding, drawing and encoding are CPU-bound; this uses nothing bound to a
// thread, so the caller can run it on a worker thread.
ToolResult BuildGetPointerResult(const PointerContext& context,
                                 base::span<const PointerLocation> locations);

// Builds one `PointerSnapshot` per target in `targets` from `context`, decoding
// and redacting cross-origin frames once for the whole batch. The targets are
// separate requests that share one capture, so each gets its own result, at
// its index in the returned vector. A target outside the viewport gets
// nullopt, which does not fail the others. If the screenshot is unreadable,
// all get nullopt. Safe to run on a worker thread.
std::vector<std::optional<PointerSnapshot>> BuildPointerSnapshots(
    const PointerContext& context,
    std::vector<PointerSnapshotTarget> targets);

// Builds a `GetPointerToolResult` from pre-captured word `snapshots`, in spoken
// order. There must be at least one. Each point has "index", "word", "x", "y",
// "kind" ("word", or "area" with "area_bounds" when an area gesture was
// detected), and optional "node", as in BuildGetPointerResult(). With a single
// snapshot, its crop JPEG and "crop_region" are returned directly. With
// multiple snapshots, they are stacked vertically into one JPEG with numbered
// word headers ("1. this", "2. that") and "crop_region" is omitted. Safe to run
// on a worker thread.
ToolResult BuildGetPointerResultFromSnapshots(
    base::span<const PointerSnapshot> snapshots);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_GET_POINTER_RESULT_BUILDER_H_

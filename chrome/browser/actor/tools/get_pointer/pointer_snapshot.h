// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Types for capturing the spots on a page that the user pointed at, for use by
// code outside the actor. A caller describes each spot with a
// PointerSnapshotTarget and asks a PointerSnapshotCapturer for a
// PointerSnapshot of it. The rest of the get_pointer tool's capture and
// result-building code stays private to the actor.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_POINTER_SNAPSHOT_H_
#define CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_POINTER_SNAPSHOT_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"

namespace content {
class Page;
class WebContents;
}  // namespace content

namespace actor {

struct PointerContext;
class PointerContextCapturer;
struct ToolError;

// The most snapshots that one get_pointer result can show. With more than one,
// their images are stacked into a single image.
inline constexpr size_t kMaxPointerSnapshotsPerResult = 5;

// One spot to snapshot out of a captured page.
struct PointerSnapshotTarget {
  // The deictic word spoken when the user pointed (e.g. "this").
  std::string word;
  // Where the user pointed, in the viewport's DIP space.
  gfx::PointF point;
  // When set, captures an area gesture highlight (`area_bounds`) instead of a
  // single crosshair at `point`.
  std::optional<gfx::RectF> area_bounds;
};

// A snapshot of one spot the user pointed at when they spoke a deictic word.
// Keeps only the cropped, cross-origin-redacted JPEG around the spot and its
// element description and geometry, not the full viewport screenshot or page
// content.
struct PointerSnapshot {
  PointerSnapshot();
  PointerSnapshot(const PointerSnapshot&);
  PointerSnapshot& operator=(const PointerSnapshot&);
  PointerSnapshot(PointerSnapshot&&) noexcept;
  PointerSnapshot& operator=(PointerSnapshot&&) noexcept;
  ~PointerSnapshot();

  // The deictic word spoken when this snapshot was taken (e.g. "this").
  std::string word;
  // Where the user pointed, in the viewport's DIP space.
  gfx::PointF point;
  // Non-empty in the viewport's DIP space when the gesture covered an area
  // (e.g. circling or scrubbing) rather than a single point.
  std::optional<gfx::RectF> area_bounds;
  // Viewport size in DIPs when captured.
  gfx::Size viewport;
  // Cropped region of the viewport in DIPs.
  gfx::Rect crop_region;
  // Device pixels per DIP of `crop_jpeg`.
  float scale_factor = 1.0f;
  // Cropped, redacted, crosshair- or area-annotated JPEG in device pixels.
  std::vector<uint8_t> crop_jpeg;
  // Element covering `area_bounds` (via `DescribeNodeForArea()`) or at `point`
  // (via `DescribeNodeAtPoint()`), if any.
  std::optional<base::DictValue> node;
  // The primary page this snapshot was captured on, stamped on the UI thread
  // by `PointerSnapshotCapturer`.
  base::WeakPtr<content::Page> page;
};

// What a `PointerSnapshotSource` answers with: the snapshots made as the user
// spoke their current request, in the order to report them in. There may be
// none. Or `std::nullopt` if the get_pointer tool is to give up rather than
// capture the page itself, e.g. because the caller's session has ended; the
// tool then fails with `kActionsCancelled`.
using PointerSnapshotsCallback =
    base::OnceCallback<void(std::optional<std::vector<PointerSnapshot>>)>;

// Where the get_pointer tool gets its snapshots when it runs. The snapshots
// are made and kept by the tool's caller, which hears the user speak. A source
// may answer before it returns or later, e.g. once a capture that is under way
// has finished, and answers once. It must answer within the tool's capture
// timeout, with the snapshots that it has by then: the tool fails if it has to
// give up on a source.
using PointerSnapshotSource =
    base::RepeatingCallback<void(PointerSnapshotsCallback)>;

// Captures a tab's page and builds `PointerSnapshot`s for spots on that page on
// a worker thread. Callers that request another spot on the same page while a
// capture is already in flight share that capture.
class PointerSnapshotCapturer {
 public:
  using SnapshotCallback =
      base::OnceCallback<void(std::optional<PointerSnapshot>)>;

  explicit PointerSnapshotCapturer(base::TimeDelta timeout);
  PointerSnapshotCapturer(const PointerSnapshotCapturer&) = delete;
  PointerSnapshotCapturer& operator=(const PointerSnapshotCapturer&) = delete;
  ~PointerSnapshotCapturer();

  // Captures the primary page of `web_contents` (or shares an in-flight capture
  // of the same page) and invokes `callback` with the built snapshot, or
  // nullopt if capture fails, times out, the page changes, or `target.point` is
  // outside the viewport. `web_contents` may be null, crashed or without a
  // view; `callback` then runs with nullopt before Capture() returns.
  // `web_contents` is not kept after the call: if it is destroyed during the
  // capture, `callback` gets nullopt. The caller must have checked page
  // eligibility before calling. Destroying `this` or calling `Cancel()` drops
  // pending callbacks.
  void Capture(content::WebContents* web_contents,
               PointerSnapshotTarget target,
               SnapshotCallback callback);

  // Cancels any in-flight capture and drops pending callbacks.
  void Cancel();

  size_t capture_count_for_testing() const {
    return capture_count_for_testing_;
  }

 private:
  struct PendingRequest;

  void OnCaptured(base::expected<PointerContext, ToolError> context);
  void OnSnapshotsBuilt(base::WeakPtr<content::Page> target_page,
                        std::vector<SnapshotCallback> callbacks,
                        std::vector<std::optional<PointerSnapshot>> snapshots);

  const base::TimeDelta timeout_;
  std::unique_ptr<PointerContextCapturer> capturer_;
  base::WeakPtr<content::Page> target_page_;
  std::vector<PendingRequest> pending_requests_;
  size_t capture_count_for_testing_ = 0;

  base::WeakPtrFactory<PointerSnapshotCapturer> weak_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_POINTER_SNAPSHOT_H_

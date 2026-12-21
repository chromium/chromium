// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/tracing_support.h"

#include <cstdint>
#include <optional>

#include "base/hash/hash.h"
#include "base/no_destructor.h"
#include "base/rand_util.h"
#include "base/trace_event/trace_event.h"
#include "third_party/blink/public/common/tracing_support.h"

namespace content {
namespace {

std::optional<base::trace_event::TrackRegistration<perfetto::NamedTrack>>&
GetWebContentsListTrackRegistrationStorage() {
  static base::NoDestructor<
      std::optional<base::trace_event::TrackRegistration<perfetto::NamedTrack>>>
      page_group_track;
  return *page_group_track;
}

}  // namespace

perfetto::Track GetChildProcessTracingTrack(ChildProcessId process_id) {
  // Use a per-process random seed so different browser/WebView instances don't
  // generate colliding track UUIDs for the same `ChildProcessId`.
  static const uint64_t kProcessTrackSeed = base::RandUint64();
  return perfetto::Track::Global(base::HashInts(
      kProcessTrackSeed, std::hash<ChildProcessId>()(process_id)));
}

perfetto::NamedTrack CreateTracingTrackUnderChildProcess(
    ChildProcessId process_id,
    perfetto::StaticString name,
    uint64_t id) {
  return perfetto::NamedTrack(name, id,
                              GetChildProcessTracingTrack(process_id));
}

perfetto::StateTrack GetLocalFrameTracingTrack(
    const blink::LocalFrameToken& frame_token,
    bool is_main_frame,
    ChildProcessId process_id) {
  return blink::GetLocalFrameTracingTrack(
      frame_token, is_main_frame, GetChildProcessTracingTrack(process_id));
}

perfetto::StateTrack GetWebContentsTracingTrack(
    const WebContents::UniqueToken& web_contents_token,
    perfetto::StaticString name) {
  auto& page_group_track = GetWebContentsListTrackRegistrationStorage();
  if (!page_group_track.has_value()) {
    page_group_track.emplace(
        perfetto::NamedTrack::Global("WebContentsList", 0));
  }

  auto track = perfetto::StateTrack(
      name, base::UnguessableTokenHash()(web_contents_token.value()),
      page_group_track->track());
  return track;
}

CONTENT_EXPORT perfetto::Flow GetNavigationTracingFlow(int64_t navigation_id) {
  return perfetto::Flow::Global(navigation_id, "navigation_id");
}

void ResetWebContentsListTrackRegistrationForTesting() {
  GetWebContentsListTrackRegistrationStorage().reset();
}

}  // namespace content

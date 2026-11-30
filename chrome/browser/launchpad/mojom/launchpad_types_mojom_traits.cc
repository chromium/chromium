// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/launchpad/mojom/launchpad_types_mojom_traits.h"

#include <cmath>
#include <utility>
#include <variant>

#include "base/notreached.h"
#include "mojo/public/cpp/base/time_mojom_traits.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "url/mojom/url_gurl_mojom_traits.h"

namespace mojo {

// static
launchpad::mojom::TaskStatus
EnumTraits<launchpad::mojom::TaskStatus, launchpad::LaunchpadTask::Status>::
    ToMojom(launchpad::LaunchpadTask::Status input) {
  switch (input) {
    case launchpad::LaunchpadTask::Status::kActive:
      return launchpad::mojom::TaskStatus::kActive;
    case launchpad::LaunchpadTask::Status::kCompleted:
      return launchpad::mojom::TaskStatus::kCompleted;
    case launchpad::LaunchpadTask::Status::kDismissed:
      return launchpad::mojom::TaskStatus::kDismissed;
  }
  NOTREACHED();
}

// static
launchpad::LaunchpadTask::Status
EnumTraits<launchpad::mojom::TaskStatus, launchpad::LaunchpadTask::Status>::
    FromMojom(launchpad::mojom::TaskStatus input) {
  switch (input) {
    case launchpad::mojom::TaskStatus::kActive:
      return launchpad::LaunchpadTask::Status::kActive;
    case launchpad::mojom::TaskStatus::kCompleted:
      return launchpad::LaunchpadTask::Status::kCompleted;
    case launchpad::mojom::TaskStatus::kDismissed:
      return launchpad::LaunchpadTask::Status::kDismissed;
  }
  NOTREACHED();
}

// static
bool StructTraits<launchpad::mojom::GmailReferenceDataView,
                  launchpad::GmailReference>::
    Read(launchpad::mojom::GmailReferenceDataView data,
         launchpad::GmailReference* out) {
  return data.ReadMessageUrl(&out->url) && out->url.is_valid() &&
         out->url.SchemeIsHTTPOrHTTPS() && data.ReadSubject(&out->subject);
}

// static
bool StructTraits<launchpad::mojom::ChromeHistoryEntryDataView,
                  launchpad::ChromeHistoryEntry>::
    Read(launchpad::mojom::ChromeHistoryEntryDataView data,
         launchpad::ChromeHistoryEntry* out) {
  return data.ReadUrl(&out->url) && out->url.is_valid() &&
         out->url.SchemeIsHTTPOrHTTPS() && data.ReadTitle(&out->title) &&
         data.ReadVisitTimestamp(&out->visit_timestamp);
}

// static
launchpad::mojom::SourceReferenceDataView::Tag UnionTraits<
    launchpad::mojom::SourceReferenceDataView,
    launchpad::SourceReference>::GetTag(const launchpad::SourceReference& ref) {
  using Tag = launchpad::mojom::SourceReferenceDataView::Tag;
  return std::visit(
      absl::Overload{
          [](const launchpad::GmailReference&) { return Tag::kGmail; },
          [](const launchpad::ChromeHistoryEntry&) {
            return Tag::kChromeHistoryEntry;
          },
      },
      ref);
}

// static
bool UnionTraits<launchpad::mojom::SourceReferenceDataView,
                 launchpad::SourceReference>::
    Read(launchpad::mojom::SourceReferenceDataView data,
         launchpad::SourceReference* out) {
  switch (data.tag()) {
    case launchpad::mojom::SourceReferenceDataView::Tag::kGmail: {
      launchpad::GmailReference gmail;
      if (!data.ReadGmail(&gmail)) {
        return false;
      }
      *out = std::move(gmail);
      return true;
    }
    case launchpad::mojom::SourceReferenceDataView::Tag::kChromeHistoryEntry: {
      launchpad::ChromeHistoryEntry history_entry;
      if (!data.ReadChromeHistoryEntry(&history_entry)) {
        return false;
      }
      *out = std::move(history_entry);
      return true;
    }
  }
  return false;
}

// static
bool StructTraits<launchpad::mojom::LaunchpadTaskDataView,
                  launchpad::LaunchpadTask>::
    Read(launchpad::mojom::LaunchpadTaskDataView data,
         launchpad::LaunchpadTask* out) {
  if (!data.ReadId(&out->id) || out->id.empty() ||
      !data.ReadTitle(&out->title) ||
      !data.ReadDescription(&out->description) ||
      !data.ReadStatus(&out->status) ||
      !data.ReadSourceReferences(&out->source_references) ||
      !data.ReadActionableUrl(&out->actionable_url)) {
    return false;
  }
  if (out->actionable_url.has_value() &&
      (!out->actionable_url->is_valid() ||
       !out->actionable_url->SchemeIsHTTPOrHTTPS())) {
    return false;
  }
  const float score = data.score();
  if (!std::isfinite(score)) {
    return false;
  }
  out->importance_score = score;
  return true;
}

// static
bool StructTraits<launchpad::mojom::TasksGenerationMetadataDataView,
                  launchpad::TasksGenerationMetadata>::
    Read(launchpad::mojom::TasksGenerationMetadataDataView data,
         launchpad::TasksGenerationMetadata* out) {
  if (!data.ReadLastGenerationTime(&out->last_generation_time)) {
    return false;
  }
  if (out->last_generation_time.has_value() &&
      out->last_generation_time->is_null()) {
    return false;
  }
  out->is_generating = data.is_generating();
  out->has_error = data.has_error();
  return true;
}

}  // namespace mojo

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/launchpad/mojom/launchpad_types_mojom_traits.h"

#include <cmath>
#include <utility>
#include <variant>

#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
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
bool StructTraits<
    launchpad::mojom::HumanActionDataView,
    launchpad::HumanAction>::Read(launchpad::mojom::HumanActionDataView data,
                                  launchpad::HumanAction* out) {
  return data.ReadTargetUrl(&out->target_url) && out->target_url.is_valid() &&
         out->target_url.SchemeIsHTTPOrHTTPS();
}

// static
bool StructTraits<launchpad::mojom::ViewReferencesActionDataView,
                  launchpad::ViewReferencesAction>::
    Read(launchpad::mojom::ViewReferencesActionDataView data,
         launchpad::ViewReferencesAction* out) {
  return data.ReadReferences(&out->references) && !out->references.empty();
}

// static
bool StructTraits<launchpad::mojom::BrowserTaskActionDataView,
                  launchpad::BrowserTaskAction>::
    Read(launchpad::mojom::BrowserTaskActionDataView data,
         launchpad::BrowserTaskAction* out) {
  return data.ReadTargetUrl(&out->target_url) && out->target_url.is_valid() &&
         out->target_url.SchemeIsHTTPOrHTTPS() &&
         data.ReadActionPrompt(&out->action_prompt) &&
         !base::TrimWhitespaceASCII(out->action_prompt, base::TRIM_ALL).empty();
}

// static
launchpad::mojom::ActionPayloadDataView::Tag
UnionTraits<launchpad::mojom::ActionPayloadDataView,
            launchpad::LaunchpadAction::Payload>::
    GetTag(const launchpad::LaunchpadAction::Payload& payload) {
  using Tag = launchpad::mojom::ActionPayloadDataView::Tag;
  return std::visit(
      absl::Overload{
          [](const launchpad::HumanAction&) { return Tag::kHumanAction; },
          [](const launchpad::ViewReferencesAction&) {
            return Tag::kViewReferencesAction;
          },
          [](const launchpad::BrowserTaskAction&) {
            return Tag::kBrowserTaskAction;
          },
      },
      payload);
}

// static
bool UnionTraits<launchpad::mojom::ActionPayloadDataView,
                 launchpad::LaunchpadAction::Payload>::
    Read(launchpad::mojom::ActionPayloadDataView data,
         launchpad::LaunchpadAction::Payload* out) {
  switch (data.tag()) {
    case launchpad::mojom::ActionPayloadDataView::Tag::kHumanAction: {
      launchpad::HumanAction human_action;
      if (!data.ReadHumanAction(&human_action)) {
        return false;
      }
      *out = std::move(human_action);
      return true;
    }
    case launchpad::mojom::ActionPayloadDataView::Tag::kViewReferencesAction: {
      launchpad::ViewReferencesAction view_references_action;
      if (!data.ReadViewReferencesAction(&view_references_action)) {
        return false;
      }
      *out = std::move(view_references_action);
      return true;
    }
    case launchpad::mojom::ActionPayloadDataView::Tag::kBrowserTaskAction: {
      launchpad::BrowserTaskAction browser_task_action;
      if (!data.ReadBrowserTaskAction(&browser_task_action)) {
        return false;
      }
      *out = std::move(browser_task_action);
      return true;
    }
  }
  return false;
}

// static
bool StructTraits<launchpad::mojom::LaunchpadActionDataView,
                  launchpad::LaunchpadAction>::
    Read(launchpad::mojom::LaunchpadActionDataView data,
         launchpad::LaunchpadAction* out) {
  return data.ReadLabel(&out->label) && data.ReadPayload(&out->payload);
}

// static
bool StructTraits<
    launchpad::mojom::DeadlineDateDataView,
    launchpad::DeadlineDate>::Read(launchpad::mojom::DeadlineDateDataView data,
                                   launchpad::DeadlineDate* out) {
  out->year = data.year();
  out->month = data.month();
  out->day = data.day();
  return launchpad::IsValidDeadlineDate(*out);
}

// static
launchpad::mojom::TaskDeadlineDataView::Tag UnionTraits<
    launchpad::mojom::TaskDeadlineDataView,
    launchpad::TaskDeadline>::GetTag(const launchpad::TaskDeadline& deadline) {
  using Tag = launchpad::mojom::TaskDeadlineDataView::Tag;
  return std::visit(
      absl::Overload{
          [](const launchpad::DeadlineDate&) { return Tag::kDate; },
          [](base::Time) { return Tag::kTime; },
      },
      deadline);
}

// static
bool UnionTraits<
    launchpad::mojom::TaskDeadlineDataView,
    launchpad::TaskDeadline>::Read(launchpad::mojom::TaskDeadlineDataView data,
                                   launchpad::TaskDeadline* out) {
  switch (data.tag()) {
    case launchpad::mojom::TaskDeadlineDataView::Tag::kDate: {
      launchpad::DeadlineDate date;
      if (!data.ReadDate(&date)) {
        return false;
      }
      *out = date;
      return true;
    }
    case launchpad::mojom::TaskDeadlineDataView::Tag::kTime: {
      base::Time time;
      if (!data.ReadTime(&time) || !launchpad::IsValidTimestamp(time)) {
        return false;
      }
      *out = time;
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
      !data.ReadActions(&out->actions) || !data.ReadDeadline(&out->deadline)) {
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
      !launchpad::IsValidTimestamp(*out->last_generation_time)) {
    return false;
  }
  out->is_generating = data.is_generating();
  out->has_error = data.has_error();
  return true;
}

}  // namespace mojo

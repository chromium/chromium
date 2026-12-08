// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_LAUNCHPAD_MOJOM_LAUNCHPAD_TYPES_MOJOM_TRAITS_H_
#define CHROME_BROWSER_LAUNCHPAD_MOJOM_LAUNCHPAD_TYPES_MOJOM_TRAITS_H_

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/time/time.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "chrome/browser/launchpad/mojom/launchpad_types.mojom-shared.h"
#include "mojo/public/cpp/bindings/enum_traits.h"
#include "mojo/public/cpp/bindings/struct_traits.h"
#include "mojo/public/cpp/bindings/union_traits.h"
#include "url/gurl.h"

namespace mojo {

template <>
struct EnumTraits<launchpad::mojom::TaskStatus,
                  launchpad::LaunchpadTask::Status> {
  static launchpad::mojom::TaskStatus ToMojom(
      launchpad::LaunchpadTask::Status input);
  static launchpad::LaunchpadTask::Status FromMojom(
      launchpad::mojom::TaskStatus input);
};

template <>
struct StructTraits<launchpad::mojom::GmailReferenceDataView,
                    launchpad::GmailReference> {
  static const GURL& message_url(const launchpad::GmailReference& ref) {
    return ref.url;
  }

  static const std::string& subject(const launchpad::GmailReference& ref) {
    return ref.subject;
  }

  static bool Read(launchpad::mojom::GmailReferenceDataView data,
                   launchpad::GmailReference* out);
};

template <>
struct StructTraits<launchpad::mojom::ChromeHistoryEntryDataView,
                    launchpad::ChromeHistoryEntry> {
  static const GURL& url(const launchpad::ChromeHistoryEntry& entry) {
    return entry.url;
  }

  static const std::string& title(const launchpad::ChromeHistoryEntry& entry) {
    return entry.title;
  }

  static base::Time visit_timestamp(
      const launchpad::ChromeHistoryEntry& entry) {
    return entry.visit_timestamp;
  }

  static bool Read(launchpad::mojom::ChromeHistoryEntryDataView data,
                   launchpad::ChromeHistoryEntry* out);
};

template <>
struct UnionTraits<launchpad::mojom::SourceReferenceDataView,
                   launchpad::SourceReference> {
  static launchpad::mojom::SourceReferenceDataView::Tag GetTag(
      const launchpad::SourceReference& ref);

  static const launchpad::GmailReference& gmail(
      const launchpad::SourceReference& ref) {
    return std::get<launchpad::GmailReference>(ref);
  }

  static const launchpad::ChromeHistoryEntry& chrome_history_entry(
      const launchpad::SourceReference& ref) {
    return std::get<launchpad::ChromeHistoryEntry>(ref);
  }

  static bool Read(launchpad::mojom::SourceReferenceDataView data,
                   launchpad::SourceReference* out);
};

template <>
struct StructTraits<launchpad::mojom::HumanActionDataView,
                    launchpad::HumanAction> {
  static const GURL& target_url(const launchpad::HumanAction& action) {
    return action.target_url;
  }

  static bool Read(launchpad::mojom::HumanActionDataView data,
                   launchpad::HumanAction* out);
};

template <>
struct StructTraits<launchpad::mojom::ViewReferencesActionDataView,
                    launchpad::ViewReferencesAction> {
  static const std::vector<launchpad::SourceReference>& references(
      const launchpad::ViewReferencesAction& action) {
    return action.references;
  }

  static bool Read(launchpad::mojom::ViewReferencesActionDataView data,
                   launchpad::ViewReferencesAction* out);
};

template <>
struct StructTraits<launchpad::mojom::BrowserTaskActionDataView,
                    launchpad::BrowserTaskAction> {
  static const GURL& target_url(const launchpad::BrowserTaskAction& action) {
    return action.target_url;
  }

  static const std::string& action_prompt(
      const launchpad::BrowserTaskAction& action) {
    return action.action_prompt;
  }

  static bool Read(launchpad::mojom::BrowserTaskActionDataView data,
                   launchpad::BrowserTaskAction* out);
};

template <>
struct UnionTraits<launchpad::mojom::ActionPayloadDataView,
                   launchpad::LaunchpadAction::Payload> {
  static launchpad::mojom::ActionPayloadDataView::Tag GetTag(
      const launchpad::LaunchpadAction::Payload& payload);

  static const launchpad::HumanAction& human_action(
      const launchpad::LaunchpadAction::Payload& payload) {
    return std::get<launchpad::HumanAction>(payload);
  }

  static const launchpad::ViewReferencesAction& view_references_action(
      const launchpad::LaunchpadAction::Payload& payload) {
    return std::get<launchpad::ViewReferencesAction>(payload);
  }

  static const launchpad::BrowserTaskAction& browser_task_action(
      const launchpad::LaunchpadAction::Payload& payload) {
    return std::get<launchpad::BrowserTaskAction>(payload);
  }

  static bool Read(launchpad::mojom::ActionPayloadDataView data,
                   launchpad::LaunchpadAction::Payload* out);
};

template <>
struct StructTraits<launchpad::mojom::LaunchpadActionDataView,
                    launchpad::LaunchpadAction> {
  static const std::string& label(const launchpad::LaunchpadAction& action) {
    return action.label;
  }

  static const launchpad::LaunchpadAction::Payload& payload(
      const launchpad::LaunchpadAction& action) {
    return action.payload;
  }

  static bool Read(launchpad::mojom::LaunchpadActionDataView data,
                   launchpad::LaunchpadAction* out);
};

template <>
struct StructTraits<launchpad::mojom::DeadlineDateDataView,
                    launchpad::DeadlineDate> {
  static int32_t year(const launchpad::DeadlineDate& date) { return date.year; }
  static int32_t month(const launchpad::DeadlineDate& date) {
    return date.month;
  }
  static int32_t day(const launchpad::DeadlineDate& date) { return date.day; }

  static bool Read(launchpad::mojom::DeadlineDateDataView data,
                   launchpad::DeadlineDate* out);
};

template <>
struct UnionTraits<launchpad::mojom::TaskDeadlineDataView,
                   launchpad::TaskDeadline> {
  static launchpad::mojom::TaskDeadlineDataView::Tag GetTag(
      const launchpad::TaskDeadline& deadline);

  static const launchpad::DeadlineDate& date(
      const launchpad::TaskDeadline& deadline) {
    return std::get<launchpad::DeadlineDate>(deadline);
  }

  static base::Time time(const launchpad::TaskDeadline& deadline) {
    return std::get<base::Time>(deadline);
  }

  static bool Read(launchpad::mojom::TaskDeadlineDataView data,
                   launchpad::TaskDeadline* out);
};

template <>
struct StructTraits<launchpad::mojom::LaunchpadTaskDataView,
                    launchpad::LaunchpadTask> {
  static const std::string& id(const launchpad::LaunchpadTask& task) {
    return task.id;
  }
  static const std::string& title(const launchpad::LaunchpadTask& task) {
    return task.title;
  }
  static const std::string& description(const launchpad::LaunchpadTask& task) {
    return task.description;
  }
  static launchpad::LaunchpadTask::Status status(
      const launchpad::LaunchpadTask& task) {
    return task.status;
  }
  static float score(const launchpad::LaunchpadTask& task) {
    return task.importance_score;
  }
  static const std::vector<launchpad::SourceReference>& source_references(
      const launchpad::LaunchpadTask& task) {
    return task.source_references;
  }
  static const std::vector<launchpad::LaunchpadAction>& actions(
      const launchpad::LaunchpadTask& task) {
    return task.actions;
  }
  static const std::optional<launchpad::TaskDeadline>& deadline(
      const launchpad::LaunchpadTask& task) {
    return task.deadline;
  }

  static bool Read(launchpad::mojom::LaunchpadTaskDataView data,
                   launchpad::LaunchpadTask* out);
};

template <>
struct StructTraits<launchpad::mojom::TasksGenerationMetadataDataView,
                    launchpad::TasksGenerationMetadata> {
  static bool is_generating(
      const launchpad::TasksGenerationMetadata& metadata) {
    return metadata.is_generating;
  }

  static const std::optional<base::Time>& last_generation_time(
      const launchpad::TasksGenerationMetadata& metadata) {
    return metadata.last_generation_time;
  }

  static bool has_error(const launchpad::TasksGenerationMetadata& metadata) {
    return metadata.has_error;
  }

  static bool Read(launchpad::mojom::TasksGenerationMetadataDataView data,
                   launchpad::TasksGenerationMetadata* out);
};

}  // namespace mojo

#endif  // CHROME_BROWSER_LAUNCHPAD_MOJOM_LAUNCHPAD_TYPES_MOJOM_TRAITS_H_

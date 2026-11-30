// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_LAUNCHPAD_MOJOM_LAUNCHPAD_TYPES_MOJOM_TRAITS_H_
#define CHROME_BROWSER_LAUNCHPAD_MOJOM_LAUNCHPAD_TYPES_MOJOM_TRAITS_H_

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
  static const std::optional<GURL>& actionable_url(
      const launchpad::LaunchpadTask& task) {
    return task.actionable_url;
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

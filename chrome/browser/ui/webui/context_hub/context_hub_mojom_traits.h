// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_CONTEXT_HUB_CONTEXT_HUB_MOJOM_TRAITS_H_
#define CHROME_BROWSER_UI_WEBUI_CONTEXT_HUB_CONTEXT_HUB_MOJOM_TRAITS_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "base/time/time.h"
#include "chrome/browser/context_hub/auto_todos/auto_todo_entry.h"
#include "chrome/browser/context_hub/memory_bank/memory_bank_chat_types.h"
#include "chrome/browser/context_hub/memory_bank/memory_bank_entry.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-forward.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-shared.h"
#include "components/optimization_guide/proto/features/context_hub.pb.h"
#include "components/personal_context/proto/features/common_data.pb.h"
#include "components/personal_context/proto/features/smart_search.pb.h"
#include "mojo/public/cpp/bindings/array_traits_protobuf.h"
#include "mojo/public/cpp/bindings/enum_traits.h"
#include "mojo/public/cpp/bindings/struct_traits.h"
#include "mojo/public/cpp/bindings/union_traits.h"
#include "url/gurl.h"

namespace mojo {

template <>
struct StructTraits<browser::context_hub::mojom::GmailReferenceDataView,
                    context_hub::GmailReference> {
  static const GURL& message_url(const context_hub::GmailReference& ref) {
    return ref.url;
  }

  static const std::string& subject(const context_hub::GmailReference& ref) {
    return ref.subject;
  }

  static bool Read(browser::context_hub::mojom::GmailReferenceDataView data,
                   context_hub::GmailReference* out);
};

template <>
struct StructTraits<browser::context_hub::mojom::ChromeHistoryEntryDataView,
                    context_hub::ChromeHistoryEntry> {
  static const GURL& url(const context_hub::ChromeHistoryEntry& entry) {
    return entry.url;
  }

  static const std::string& title(
      const context_hub::ChromeHistoryEntry& entry) {
    return entry.title;
  }

  static base::Time visit_timestamp(
      const context_hub::ChromeHistoryEntry& entry) {
    return entry.visit_timestamp;
  }

  static bool Read(browser::context_hub::mojom::ChromeHistoryEntryDataView data,
                   context_hub::ChromeHistoryEntry* out);
};

template <>
struct StructTraits<browser::context_hub::mojom::SearchQueryDataView,
                    context_hub::SearchQuery> {
  static const std::string& query(const context_hub::SearchQuery& search) {
    return search.query;
  }

  static const GURL& search_url(const context_hub::SearchQuery& search) {
    return search.search_url;
  }

  static base::Time timestamp(const context_hub::SearchQuery& search) {
    return search.timestamp;
  }

  static bool Read(browser::context_hub::mojom::SearchQueryDataView data,
                   context_hub::SearchQuery* out);
};

template <>
struct UnionTraits<browser::context_hub::mojom::SourceReferenceDataView,
                   context_hub::SourceReference> {
  static browser::context_hub::mojom::SourceReferenceDataView::Tag GetTag(
      const context_hub::SourceReference& ref);

  static const context_hub::GmailReference& gmail(
      const context_hub::SourceReference& ref) {
    return std::get<context_hub::GmailReference>(ref);
  }

  static browser::context_hub::mojom::PhotosReferencePtr photos(
      const context_hub::SourceReference& ref);

  static browser::context_hub::mojom::DriveFilePtr drive(
      const context_hub::SourceReference& ref);

  static const context_hub::ChromeHistoryEntry& chrome_history_entry(
      const context_hub::SourceReference& ref) {
    return std::get<context_hub::ChromeHistoryEntry>(ref);
  }

  static const context_hub::SearchQuery& search_query(
      const context_hub::SourceReference& ref) {
    return std::get<context_hub::SearchQuery>(ref);
  }

  static bool Read(browser::context_hub::mojom::SourceReferenceDataView data,
                   context_hub::SourceReference* out);
};

template <>
struct EnumTraits<browser::context_hub::mojom::EntryType,
                  context_hub::MemoryBankType> {
  static browser::context_hub::mojom::EntryType ToMojom(
      context_hub::MemoryBankType input);
  static context_hub::MemoryBankType FromMojom(
      browser::context_hub::mojom::EntryType input);
};

template <>
struct StructTraits<browser::context_hub::mojom::MemoryBankEntryDataView,
                    context_hub::MemoryBankEntry> {
  static int64_t id(const context_hub::MemoryBankEntry& entry) {
    return entry.id;
  }
  static context_hub::MemoryBankType type(
      const context_hub::MemoryBankEntry& entry) {
    return entry.type;
  }
  static base::Time timestamp(const context_hub::MemoryBankEntry& entry) {
    return entry.timestamp;
  }
  static const GURL& url(const context_hub::MemoryBankEntry& entry) {
    return entry.url;
  }
  static const std::string& tab_title(
      const context_hub::MemoryBankEntry& entry) {
    return entry.tab_title;
  }
  static const std::optional<std::string>& selected_text(
      const context_hub::MemoryBankEntry& entry) {
    return entry.selected_text;
  }
  static const std::optional<GURL>& image_url(
      const context_hub::MemoryBankEntry& entry) {
    return entry.image_url;
  }
  static const std::vector<std::string>& tags(
      const context_hub::MemoryBankEntry& entry) {
    return entry.tags;
  }
  static const std::optional<std::string>& note(
      const context_hub::MemoryBankEntry& entry) {
    return entry.note;
  }
  static const std::optional<std::string>& collection(
      const context_hub::MemoryBankEntry& entry) {
    return entry.collection;
  }

  static bool Read(browser::context_hub::mojom::MemoryBankEntryDataView data,
                   context_hub::MemoryBankEntry* out);
};

template <>
struct StructTraits<browser::context_hub::mojom::DriveFileDataView,
                    personal_context::proto::DriveFile> {
  static GURL url(const personal_context::proto::DriveFile& drive_file) {
    return GURL(drive_file.url());
  }

  static std::string_view name(
      const personal_context::proto::DriveFile& drive_file) {
    return drive_file.name();
  }

  static bool Read(browser::context_hub::mojom::DriveFileDataView data,
                   personal_context::proto::DriveFile* out);
};

template <>
struct UnionTraits<browser::context_hub::mojom::SourceReferenceDataView,
                   personal_context::proto::SourceReference> {
  static browser::context_hub::mojom::SourceReferenceDataView::Tag GetTag(
      const personal_context::proto::SourceReference& ref);

  static context_hub::GmailReference gmail(
      const personal_context::proto::SourceReference& ref);

  static browser::context_hub::mojom::PhotosReferencePtr photos(
      const personal_context::proto::SourceReference& ref);

  static const personal_context::proto::DriveFile& drive(
      const personal_context::proto::SourceReference& ref) {
    return ref.drive();
  }

  static context_hub::ChromeHistoryEntry chrome_history_entry(
      const personal_context::proto::SourceReference& ref);

  static context_hub::SearchQuery search_query(
      const personal_context::proto::SourceReference& ref);

  static bool Read(browser::context_hub::mojom::SourceReferenceDataView data,
                   personal_context::proto::SourceReference* out);
};

template <>
struct StructTraits<browser::context_hub::mojom::SmartSearchResultDataView,
                    personal_context::proto::SmartSearchItem> {
  static std::string_view description(
      const personal_context::proto::SmartSearchItem& item) {
    return item.description();
  }

  static const google::protobuf::RepeatedPtrField<
      personal_context::proto::SourceReference>&
  source_references(const personal_context::proto::SmartSearchItem& item) {
    return item.source_references();
  }

  static bool Read(browser::context_hub::mojom::SmartSearchResultDataView data,
                   personal_context::proto::SmartSearchItem* out);
};

template <>
struct StructTraits<browser::context_hub::mojom::ChatReferenceDataView,
                    context_hub::MemoryBankChatCitation> {
  static const std::string& title(
      const context_hub::MemoryBankChatCitation& citation) {
    return citation.title;
  }

  static const GURL& url(const context_hub::MemoryBankChatCitation& citation) {
    return citation.url;
  }

  static const std::optional<GURL>& image_url(
      const context_hub::MemoryBankChatCitation& citation) {
    return citation.image_url;
  }

  static bool Read(browser::context_hub::mojom::ChatReferenceDataView data,
                   context_hub::MemoryBankChatCitation* out);
};

template <>
struct StructTraits<browser::context_hub::mojom::MemoryBankChatMessageDataView,
                    context_hub::MemoryBankChatHistoryTurn> {
  static browser::context_hub::mojom::ChatRole role(
      const context_hub::MemoryBankChatHistoryTurn& entry);

  static std::string_view content(
      const context_hub::MemoryBankChatHistoryTurn& entry) {
    return entry.turn.message_content();
  }

  static const std::vector<context_hub::MemoryBankChatCitation>& references(
      const context_hub::MemoryBankChatHistoryTurn& entry) {
    return entry.citations;
  }

  static bool Read(
      browser::context_hub::mojom::MemoryBankChatMessageDataView data,
      context_hub::MemoryBankChatHistoryTurn* out);
};

}  // namespace mojo

#endif  // CHROME_BROWSER_UI_WEBUI_CONTEXT_HUB_CONTEXT_HUB_MOJOM_TRAITS_H_

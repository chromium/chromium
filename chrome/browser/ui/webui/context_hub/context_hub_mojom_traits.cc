// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/context_hub/context_hub_mojom_traits.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/check_op.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom.h"
#include "components/personal_context/proto/features/common_data.pb.h"
#include "components/personal_context/proto/features/project_resume.pb.h"
#include "mojo/public/cpp/base/time_mojom_traits.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "url/gurl.h"
#include "url/mojom/url_gurl_mojom_traits.h"

namespace mojo {

namespace {

bool IsValidCalendarDate(int32_t year, int32_t month, int32_t day) {
  if (year < 1 || year > 9999 || month < 1 || month > 12 || day < 1) {
    return false;
  }
  static constexpr std::array<int32_t, 12> kDaysInMonth = {
      31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  int32_t max_day = kDaysInMonth[month - 1];
  if (month == 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) {
    max_day = 29;
  }
  return day <= max_day;
}

}  // namespace

// static
bool StructTraits<browser::context_hub::mojom::GmailReferenceDataView,
                  context_hub::GmailReference>::
    Read(browser::context_hub::mojom::GmailReferenceDataView data,
         context_hub::GmailReference* out) {
  return data.ReadMessageUrl(&out->url) && data.ReadSubject(&out->subject);
}

// static
bool StructTraits<browser::context_hub::mojom::ChromeHistoryEntryDataView,
                  context_hub::ChromeHistoryEntry>::
    Read(browser::context_hub::mojom::ChromeHistoryEntryDataView data,
         context_hub::ChromeHistoryEntry* out) {
  return data.ReadUrl(&out->url) && data.ReadTitle(&out->title) &&
         data.ReadVisitTimestamp(&out->visit_timestamp);
}

// static
bool StructTraits<browser::context_hub::mojom::SearchQueryDataView,
                  context_hub::SearchQuery>::
    Read(browser::context_hub::mojom::SearchQueryDataView data,
         context_hub::SearchQuery* out) {
  return data.ReadQuery(&out->query) && data.ReadSearchUrl(&out->search_url) &&
         data.ReadTimestamp(&out->timestamp);
}

// static
browser::context_hub::mojom::SourceReferenceDataView::Tag UnionTraits<
    browser::context_hub::mojom::SourceReferenceDataView,
    context_hub::SourceReference>::GetTag(const context_hub::SourceReference&
                                              ref) {
  using Tag = browser::context_hub::mojom::SourceReferenceDataView::Tag;
  return std::visit(
      absl::Overload{
          [](const context_hub::GmailReference&) { return Tag::kGmail; },
          [](const context_hub::ChromeHistoryEntry&) {
            return Tag::kChromeHistoryEntry;
          },
          [](const context_hub::SearchQuery&) { return Tag::kSearchQuery; },
      },
      ref);
}

// static
browser::context_hub::mojom::PhotosReferencePtr UnionTraits<
    browser::context_hub::mojom::SourceReferenceDataView,
    context_hub::SourceReference>::photos(const context_hub::SourceReference&
                                              ref) {
  NOTREACHED();
}

// static
browser::context_hub::mojom::DriveFilePtr UnionTraits<
    browser::context_hub::mojom::SourceReferenceDataView,
    context_hub::SourceReference>::drive(const context_hub::SourceReference&
                                             ref) {
  NOTREACHED();
}

// static
bool UnionTraits<browser::context_hub::mojom::SourceReferenceDataView,
                 context_hub::SourceReference>::
    Read(browser::context_hub::mojom::SourceReferenceDataView data,
         context_hub::SourceReference* out) {
  switch (data.tag()) {
    case browser::context_hub::mojom::SourceReferenceDataView::Tag::kGmail: {
      context_hub::GmailReference gmail;
      if (!data.ReadGmail(&gmail)) {
        return false;
      }
      *out = std::move(gmail);
      return true;
    }
    case browser::context_hub::mojom::SourceReferenceDataView::Tag::
        kChromeHistoryEntry: {
      context_hub::ChromeHistoryEntry history_entry;
      if (!data.ReadChromeHistoryEntry(&history_entry)) {
        return false;
      }
      *out = std::move(history_entry);
      return true;
    }
    case browser::context_hub::mojom::SourceReferenceDataView::Tag::
        kSearchQuery: {
      context_hub::SearchQuery search_query;
      if (!data.ReadSearchQuery(&search_query)) {
        return false;
      }
      *out = std::move(search_query);
      return true;
    }
    case browser::context_hub::mojom::SourceReferenceDataView::Tag::kPhotos:
    case browser::context_hub::mojom::SourceReferenceDataView::Tag::kDrive:
      return false;
  }
  return false;
}

// static
browser::context_hub::mojom::EntryType EnumTraits<
    browser::context_hub::mojom::EntryType,
    context_hub::MemoryBankType>::ToMojom(context_hub::MemoryBankType input) {
  switch (input) {
    case context_hub::MemoryBankType::kTab:
      return browser::context_hub::mojom::EntryType::kTab;
    case context_hub::MemoryBankType::kTextSelection:
      return browser::context_hub::mojom::EntryType::kTextSelection;
    case context_hub::MemoryBankType::kImage:
      return browser::context_hub::mojom::EntryType::kImage;
  }
  NOTREACHED();
}

// static
context_hub::MemoryBankType EnumTraits<browser::context_hub::mojom::EntryType,
                                       context_hub::MemoryBankType>::
    FromMojom(browser::context_hub::mojom::EntryType input) {
  switch (input) {
    case browser::context_hub::mojom::EntryType::kTab:
      return context_hub::MemoryBankType::kTab;
    case browser::context_hub::mojom::EntryType::kTextSelection:
      return context_hub::MemoryBankType::kTextSelection;
    case browser::context_hub::mojom::EntryType::kImage:
      return context_hub::MemoryBankType::kImage;
  }
  NOTREACHED();
}

// static
bool StructTraits<browser::context_hub::mojom::MemoryBankEntryDataView,
                  context_hub::MemoryBankEntry>::
    Read(browser::context_hub::mojom::MemoryBankEntryDataView data,
         context_hub::MemoryBankEntry* out) {
  out->id = data.id();
  return data.ReadType(&out->type) && data.ReadTimestamp(&out->timestamp) &&
         data.ReadUrl(&out->url) && data.ReadTabTitle(&out->tab_title) &&
         data.ReadSelectedText(&out->selected_text) &&
         data.ReadImageUrl(&out->image_url) && data.ReadTags(&out->tags) &&
         data.ReadNote(&out->note) && data.ReadCollection(&out->collection);
}

// static
browser::context_hub::mojom::SourceReferenceDataView::Tag
UnionTraits<browser::context_hub::mojom::SourceReferenceDataView,
            personal_context::proto::SourceReference>::
    GetTag(const personal_context::proto::SourceReference& ref) {
  switch (ref.source_reference_case()) {
    case personal_context::proto::SourceReference::kDrive:
      return browser::context_hub::mojom::SourceReferenceDataView::Tag::kDrive;
    case personal_context::proto::SourceReference::kGmail:
      return browser::context_hub::mojom::SourceReferenceDataView::Tag::kGmail;
    case personal_context::proto::SourceReference::kPhotos:
      return browser::context_hub::mojom::SourceReferenceDataView::Tag::kPhotos;
    case personal_context::proto::SourceReference::kChromeHistoryEntry:
      return browser::context_hub::mojom::SourceReferenceDataView::Tag::
          kChromeHistoryEntry;
    case personal_context::proto::SourceReference::kSearchQuery:
      return browser::context_hub::mojom::SourceReferenceDataView::Tag::
          kSearchQuery;
    case personal_context::proto::SourceReference::kCalendarEvent:
    case personal_context::proto::SourceReference::SOURCE_REFERENCE_NOT_SET:
      NOTREACHED();
  }
}

// static
context_hub::GmailReference
UnionTraits<browser::context_hub::mojom::SourceReferenceDataView,
            personal_context::proto::SourceReference>::
    gmail(const personal_context::proto::SourceReference& ref) {
  std::string_view url = ref.gmail().message_urls().desktop_web_url();
  if (url.empty()) {
    url = ref.gmail().message_url();
  }
  return context_hub::GmailReference{
      .url = GURL(url),
      .subject = std::string(ref.gmail().subject()),
  };
}

// static
browser::context_hub::mojom::PhotosReferencePtr
UnionTraits<browser::context_hub::mojom::SourceReferenceDataView,
            personal_context::proto::SourceReference>::
    photos(const personal_context::proto::SourceReference& ref) {
  auto photos = browser::context_hub::mojom::PhotosReference::New();
  photos->photos_url = GURL(ref.photos().photos_url());
  return photos;
}

// static
context_hub::ChromeHistoryEntry
UnionTraits<browser::context_hub::mojom::SourceReferenceDataView,
            personal_context::proto::SourceReference>::
    chrome_history_entry(const personal_context::proto::SourceReference& ref) {
  const personal_context::proto::ChromeHistoryEntry& entry =
      ref.chrome_history_entry();
  base::Time visit_timestamp;
  if (entry.has_visit_timestamp()) {
    visit_timestamp = base::Time::FromSecondsSinceUnixEpoch(
                          entry.visit_timestamp().seconds()) +
                      base::Nanoseconds(entry.visit_timestamp().nanos());
  }
  return context_hub::ChromeHistoryEntry{
      .url = GURL(entry.url()),
      .title = std::string(entry.title()),
      .visit_timestamp = visit_timestamp,
  };
}

// static
context_hub::SearchQuery
UnionTraits<browser::context_hub::mojom::SourceReferenceDataView,
            personal_context::proto::SourceReference>::
    search_query(const personal_context::proto::SourceReference& ref) {
  const personal_context::proto::SearchQuery& search = ref.search_query();
  base::Time timestamp;
  if (search.has_timestamp()) {
    timestamp =
        base::Time::FromSecondsSinceUnixEpoch(search.timestamp().seconds()) +
        base::Nanoseconds(search.timestamp().nanos());
  }
  return context_hub::SearchQuery{
      .query = std::string(search.query()),
      // Smart Search results are not re-linked to a search engine; only Auto
      // Todo references (built in ContextHubService) carry a search URL.
      .search_url = GURL(),
      .timestamp = timestamp,
  };
}

// static
bool StructTraits<browser::context_hub::mojom::DriveFileDataView,
                  personal_context::proto::DriveFile>::
    Read(browser::context_hub::mojom::DriveFileDataView data,
         personal_context::proto::DriveFile* out) {
  GURL url;
  if (!data.ReadUrl(&url)) {
    return false;
  }
  out->set_url(url.spec());

  std::string_view name;
  if (!data.ReadName(&name)) {
    return false;
  }
  out->set_name(name);
  return true;
}

// static
bool UnionTraits<browser::context_hub::mojom::SourceReferenceDataView,
                 personal_context::proto::SourceReference>::
    Read(browser::context_hub::mojom::SourceReferenceDataView data,
         personal_context::proto::SourceReference* out) {
  switch (data.tag()) {
    case browser::context_hub::mojom::SourceReferenceDataView::Tag::kDrive:
      return data.ReadDrive(out->mutable_drive());
    case browser::context_hub::mojom::SourceReferenceDataView::Tag::kGmail: {
      context_hub::GmailReference gmail_ref;
      if (!data.ReadGmail(&gmail_ref)) {
        return false;
      }
      out->mutable_gmail()->mutable_message_urls()->set_desktop_web_url(
          gmail_ref.url.spec());
      out->mutable_gmail()->set_subject(gmail_ref.subject);
      return true;
    }
    case browser::context_hub::mojom::SourceReferenceDataView::Tag::kPhotos: {
      browser::context_hub::mojom::PhotosReferencePtr photos_ref;
      if (!data.ReadPhotos(&photos_ref)) {
        return false;
      }
      out->mutable_photos()->set_photos_url(photos_ref->photos_url.spec());
      return true;
    }
    case browser::context_hub::mojom::SourceReferenceDataView::Tag::
        kChromeHistoryEntry: {
      context_hub::ChromeHistoryEntry history_entry;
      if (!data.ReadChromeHistoryEntry(&history_entry)) {
        return false;
      }
      personal_context::proto::ChromeHistoryEntry* history_proto =
          out->mutable_chrome_history_entry();
      history_proto->set_url(history_entry.url.spec());
      history_proto->set_title(history_entry.title);
      if (history_entry.visit_timestamp >= base::Time::UnixEpoch() &&
          !history_entry.visit_timestamp.is_inf()) {
        const base::TimeDelta since_epoch =
            history_entry.visit_timestamp - base::Time::UnixEpoch();
        personal_context::proto::Timestamp* timestamp =
            history_proto->mutable_visit_timestamp();
        timestamp->set_seconds(since_epoch.InSeconds());
        timestamp->set_nanos(static_cast<int32_t>(
            (since_epoch % base::Seconds(1)).InNanoseconds()));
      }
      return true;
    }
    case browser::context_hub::mojom::SourceReferenceDataView::Tag::
        kSearchQuery: {
      context_hub::SearchQuery search_query;
      if (!data.ReadSearchQuery(&search_query)) {
        return false;
      }
      personal_context::proto::SearchQuery* search_proto =
          out->mutable_search_query();
      search_proto->set_query(search_query.query);
      if (search_query.timestamp >= base::Time::UnixEpoch() &&
          !search_query.timestamp.is_inf()) {
        const base::TimeDelta since_epoch =
            search_query.timestamp - base::Time::UnixEpoch();
        personal_context::proto::Timestamp* timestamp =
            search_proto->mutable_timestamp();
        timestamp->set_seconds(since_epoch.InSeconds());
        timestamp->set_nanos(static_cast<int32_t>(
            (since_epoch % base::Seconds(1)).InNanoseconds()));
      }
      return true;
    }
  }
  return false;
}

// static
bool StructTraits<browser::context_hub::mojom::SmartSearchResultDataView,
                  personal_context::proto::SmartSearchItem>::
    Read(browser::context_hub::mojom::SmartSearchResultDataView data,
         personal_context::proto::SmartSearchItem* out) {
  std::string_view description;
  if (!data.ReadDescription(&description)) {
    return false;
  }
  out->set_description(description);
  return data.ReadSourceReferences(out->mutable_source_references());
}

// static
bool StructTraits<browser::context_hub::mojom::ChatReferenceDataView,
                  context_hub::MemoryBankChatCitation>::
    Read(browser::context_hub::mojom::ChatReferenceDataView data,
         context_hub::MemoryBankChatCitation* out) {
  std::string title;
  GURL url;
  std::optional<GURL> image_url;
  if (!data.ReadTitle(&title) || !data.ReadUrl(&url) ||
      !data.ReadImageUrl(&image_url)) {
    return false;
  }
  out->title = std::move(title);
  out->url = std::move(url);
  out->image_url = std::move(image_url);
  return true;
}

// static
browser::context_hub::mojom::ChatRole
StructTraits<browser::context_hub::mojom::MemoryBankChatMessageDataView,
             context_hub::MemoryBankChatHistoryTurn>::
    role(const context_hub::MemoryBankChatHistoryTurn& entry) {
  if (entry.turn.role() ==
      optimization_guide::proto::ChatHistoryTurn::ROLE_USER) {
    return browser::context_hub::mojom::ChatRole::kUser;
  }
  CHECK_EQ(entry.turn.role(),
           optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  return browser::context_hub::mojom::ChatRole::kAssistant;
}

// static
bool StructTraits<browser::context_hub::mojom::MemoryBankChatMessageDataView,
                  context_hub::MemoryBankChatHistoryTurn>::
    Read(browser::context_hub::mojom::MemoryBankChatMessageDataView data,
         context_hub::MemoryBankChatHistoryTurn* out) {
  browser::context_hub::mojom::ChatRole role;
  std::string_view content;
  std::vector<context_hub::MemoryBankChatCitation> citations;
  if (!data.ReadRole(&role) || !data.ReadContent(&content) ||
      !data.ReadReferences(&citations)) {
    return false;
  }
  switch (role) {
    case browser::context_hub::mojom::ChatRole::kUser:
      out->turn.set_role(optimization_guide::proto::ChatHistoryTurn::ROLE_USER);
      break;
    case browser::context_hub::mojom::ChatRole::kAssistant:
      out->turn.set_role(
          optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
      break;
  }
  out->turn.set_message_content(content);
  out->citations = std::move(citations);
  return true;
}

// static
browser::context_hub::mojom::ProjectCardKind
EnumTraits<browser::context_hub::mojom::ProjectCardKind,
           personal_context::proto::ProjectCard::Kind>::
    ToMojom(personal_context::proto::ProjectCard::Kind input) {
  switch (input) {
    case personal_context::proto::ProjectCard::KIND_UNSPECIFIED:
      return browser::context_hub::mojom::ProjectCardKind::kUnspecified;
    case personal_context::proto::ProjectCard::KIND_PROJECT:
      return browser::context_hub::mojom::ProjectCardKind::kProject;
    case personal_context::proto::ProjectCard::KIND_AREA:
      return browser::context_hub::mojom::ProjectCardKind::kArea;
    default:
      return browser::context_hub::mojom::ProjectCardKind::kUnspecified;
  }
}

// static
personal_context::proto::ProjectCard::Kind
EnumTraits<browser::context_hub::mojom::ProjectCardKind,
           personal_context::proto::ProjectCard::Kind>::
    FromMojom(browser::context_hub::mojom::ProjectCardKind input) {
  switch (input) {
    case browser::context_hub::mojom::ProjectCardKind::kUnspecified:
      return personal_context::proto::ProjectCard::KIND_UNSPECIFIED;
    case browser::context_hub::mojom::ProjectCardKind::kProject:
      return personal_context::proto::ProjectCard::KIND_PROJECT;
    case browser::context_hub::mojom::ProjectCardKind::kArea:
      return personal_context::proto::ProjectCard::KIND_AREA;
  }
  NOTREACHED();
}

// static
browser::context_hub::mojom::ProjectCardStatus
EnumTraits<browser::context_hub::mojom::ProjectCardStatus,
           personal_context::proto::ProjectCard::Status>::
    ToMojom(personal_context::proto::ProjectCard::Status input) {
  switch (input) {
    case personal_context::proto::ProjectCard::STATUS_UNSPECIFIED:
      return browser::context_hub::mojom::ProjectCardStatus::kUnspecified;
    case personal_context::proto::ProjectCard::STATUS_ACTIVE:
      return browser::context_hub::mojom::ProjectCardStatus::kActive;
    case personal_context::proto::ProjectCard::STATUS_WAITING:
      return browser::context_hub::mojom::ProjectCardStatus::kWaiting;
    case personal_context::proto::ProjectCard::STATUS_WINDING_DOWN:
      return browser::context_hub::mojom::ProjectCardStatus::kWindingDown;
    default:
      return browser::context_hub::mojom::ProjectCardStatus::kUnspecified;
  }
}

// static
personal_context::proto::ProjectCard::Status
EnumTraits<browser::context_hub::mojom::ProjectCardStatus,
           personal_context::proto::ProjectCard::Status>::
    FromMojom(browser::context_hub::mojom::ProjectCardStatus input) {
  switch (input) {
    case browser::context_hub::mojom::ProjectCardStatus::kUnspecified:
      return personal_context::proto::ProjectCard::STATUS_UNSPECIFIED;
    case browser::context_hub::mojom::ProjectCardStatus::kActive:
      return personal_context::proto::ProjectCard::STATUS_ACTIVE;
    case browser::context_hub::mojom::ProjectCardStatus::kWaiting:
      return personal_context::proto::ProjectCard::STATUS_WAITING;
    case browser::context_hub::mojom::ProjectCardStatus::kWindingDown:
      return personal_context::proto::ProjectCard::STATUS_WINDING_DOWN;
  }
  NOTREACHED();
}

// static
browser::context_hub::mojom::ProjectPendingActionType
EnumTraits<browser::context_hub::mojom::ProjectPendingActionType,
           personal_context::proto::ProjectCard::PendingAction::Type>::
    ToMojom(personal_context::proto::ProjectCard::PendingAction::Type input) {
  switch (input) {
    case personal_context::proto::ProjectCard::PendingAction::TYPE_UNSPECIFIED:
      return browser::context_hub::mojom::ProjectPendingActionType::
          kUnspecified;
    case personal_context::proto::ProjectCard::PendingAction::TYPE_REPLY:
      return browser::context_hub::mojom::ProjectPendingActionType::kReply;
    case personal_context::proto::ProjectCard::PendingAction::TYPE_REVIEW:
      return browser::context_hub::mojom::ProjectPendingActionType::kReview;
    case personal_context::proto::ProjectCard::PendingAction::TYPE_COMMENT:
      return browser::context_hub::mojom::ProjectPendingActionType::kComment;
    case personal_context::proto::ProjectCard::PendingAction::TYPE_DECISION:
      return browser::context_hub::mojom::ProjectPendingActionType::kDecision;
    case personal_context::proto::ProjectCard::PendingAction::TYPE_OTHER:
      return browser::context_hub::mojom::ProjectPendingActionType::kOther;
    default:
      return browser::context_hub::mojom::ProjectPendingActionType::
          kUnspecified;
  }
}

// static
personal_context::proto::ProjectCard::PendingAction::Type
EnumTraits<browser::context_hub::mojom::ProjectPendingActionType,
           personal_context::proto::ProjectCard::PendingAction::Type>::
    FromMojom(browser::context_hub::mojom::ProjectPendingActionType input) {
  switch (input) {
    case browser::context_hub::mojom::ProjectPendingActionType::kUnspecified:
      return personal_context::proto::ProjectCard::PendingAction::
          TYPE_UNSPECIFIED;
    case browser::context_hub::mojom::ProjectPendingActionType::kReply:
      return personal_context::proto::ProjectCard::PendingAction::TYPE_REPLY;
    case browser::context_hub::mojom::ProjectPendingActionType::kReview:
      return personal_context::proto::ProjectCard::PendingAction::TYPE_REVIEW;
    case browser::context_hub::mojom::ProjectPendingActionType::kComment:
      return personal_context::proto::ProjectCard::PendingAction::TYPE_COMMENT;
    case browser::context_hub::mojom::ProjectPendingActionType::kDecision:
      return personal_context::proto::ProjectCard::PendingAction::TYPE_DECISION;
    case browser::context_hub::mojom::ProjectPendingActionType::kOther:
      return personal_context::proto::ProjectCard::PendingAction::TYPE_OTHER;
  }
  NOTREACHED();
}

// static
bool StructTraits<browser::context_hub::mojom::ProjectPendingActionDataView,
                  personal_context::proto::ProjectCard::PendingAction>::
    Read(browser::context_hub::mojom::ProjectPendingActionDataView data,
         personal_context::proto::ProjectCard::PendingAction* out) {
  std::string_view text;
  personal_context::proto::ProjectCard::PendingAction::Type type;
  if (!data.ReadText(&text) || !data.ReadType(&type) ||
      !data.ReadSourceReferences(out->mutable_source_references())) {
    return false;
  }
  out->set_text(text);
  out->set_type(type);
  return true;
}

// static
bool StructTraits<browser::context_hub::mojom::ProjectHighlightDataView,
                  personal_context::proto::ProjectCard::Highlight>::
    Read(browser::context_hub::mojom::ProjectHighlightDataView data,
         personal_context::proto::ProjectCard::Highlight* out) {
  std::string_view text;
  if (!data.ReadText(&text) ||
      !data.ReadSourceReferences(out->mutable_source_references())) {
    return false;
  }
  out->set_text(text);
  return true;
}

// static
bool StructTraits<browser::context_hub::mojom::ProjectResourceDataView,
                  personal_context::proto::ProjectCard::Resource>::
    Read(browser::context_hub::mojom::ProjectResourceDataView data,
         personal_context::proto::ProjectCard::Resource* out) {
  std::string_view reason;
  if (!data.ReadReason(&reason) ||
      !data.ReadSourceReference(out->mutable_source_reference())) {
    return false;
  }
  out->set_reason(reason);
  return true;
}

// static
bool StructTraits<browser::context_hub::mojom::CalendarDateDataView,
                  personal_context::proto::Date>::
    Read(browser::context_hub::mojom::CalendarDateDataView data,
         personal_context::proto::Date* out) {
  if (!IsValidCalendarDate(data.year(), data.month(), data.day())) {
    return false;
  }
  out->set_year(data.year());
  out->set_month(data.month());
  out->set_day(data.day());
  return true;
}

// static
std::optional<personal_context::proto::Date>
StructTraits<browser::context_hub::mojom::ProjectCardDataView,
             personal_context::proto::ProjectCard>::
    last_activity_date(const personal_context::proto::ProjectCard& card) {
  if (!card.has_last_activity_date()) {
    return std::nullopt;
  }
  return card.last_activity_date();
}

// static
bool StructTraits<browser::context_hub::mojom::ProjectCardDataView,
                  personal_context::proto::ProjectCard>::
    Read(browser::context_hub::mojom::ProjectCardDataView data,
         personal_context::proto::ProjectCard* out) {
  std::string_view card_id;
  std::string_view title;
  std::string_view summary;
  personal_context::proto::ProjectCard::Kind kind;
  personal_context::proto::ProjectCard::Status status;
  std::string_view user_focus;
  std::optional<personal_context::proto::Date> last_activity_date;
  if (!std::isfinite(data.score()) || data.score() < 0.0f ||
      data.score() > 1.0f || !data.ReadCardId(&card_id) ||
      !data.ReadTitle(&title) || !data.ReadSummary(&summary) ||
      !data.ReadKind(&kind) || !data.ReadStatus(&status) ||
      !data.ReadUserFocus(&user_focus) ||
      !data.ReadPendingActions(out->mutable_pending_actions()) ||
      !data.ReadHighlights(out->mutable_highlights()) ||
      !data.ReadResources(out->mutable_resources()) ||
      !data.ReadSourceReferences(out->mutable_source_references()) ||
      !data.ReadLastActivityDate(&last_activity_date)) {
    return false;
  }
  out->set_card_id(card_id);
  out->set_title(title);
  out->set_summary(summary);
  out->set_kind(kind);
  out->set_status(status);
  out->set_score(data.score());
  out->set_user_focus(user_focus);
  if (last_activity_date.has_value()) {
    *out->mutable_last_activity_date() = std::move(*last_activity_date);
  }
  return true;
}

}  // namespace mojo

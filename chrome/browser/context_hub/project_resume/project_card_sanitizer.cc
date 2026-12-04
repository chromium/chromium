// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/project_resume/project_card_sanitizer.h"

#include <stddef.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "components/personal_context/proto/features/common_data.pb.h"
#include "components/personal_context/proto/features/project_resume.pb.h"
#include "third_party/protobuf/src/google/protobuf/repeated_ptr_field.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace context_hub {

namespace {

using personal_context::proto::ProjectCard;
using personal_context::proto::SourceReference;

// Returns whether `url` can be opened from a Project Resume card.
bool IsOpenableUrl(const GURL& url) {
  return url.is_valid() && url.SchemeIsHTTPOrHTTPS() &&
         url.spec().size() <= url::kMaxURLChars;
}

std::string TrimmedCopy(std::string_view text) {
  return std::string(base::TrimWhitespaceASCII(text, base::TRIM_ALL));
}

// Prepares `ref` for display, leaving in it only the URL that was checked.
// Returns the URL that `ref` opens, or an empty `GURL` if `ref` must be
// dropped: its type is not shown, or it has no HTTP(S) URL.
GURL SanitizeReference(SourceReference& ref) {
  GURL url;
  switch (ref.source_reference_case()) {
    case SourceReference::kGmail: {
      personal_context::proto::GmailReference& gmail = *ref.mutable_gmail();
      gmail.set_subject(TrimmedCopy(gmail.subject()));
      // Keep only the checked desktop web URL so that no unchecked URL stays
      // in the card. The server populates `message_urls.desktop_web_url`, not
      // the deprecated `message_url`.
      url = GURL(gmail.message_urls().desktop_web_url());
      gmail.clear_message_url();
      gmail.clear_message_urls();
      if (IsOpenableUrl(url)) {
        gmail.mutable_message_urls()->set_desktop_web_url(url.spec());
      }
      break;
    }
    case SourceReference::kDrive:
      ref.mutable_drive()->set_name(TrimmedCopy(ref.drive().name()));
      url = GURL(ref.drive().url());
      if (IsOpenableUrl(url)) {
        ref.mutable_drive()->set_url(url.spec());
      }
      break;
    case SourceReference::kChromeHistoryEntry:
      ref.mutable_chrome_history_entry()->set_title(
          TrimmedCopy(ref.chrome_history_entry().title()));
      url = GURL(ref.chrome_history_entry().url());
      if (IsOpenableUrl(url)) {
        ref.mutable_chrome_history_entry()->set_url(url.spec());
      }
      break;
    // Project Resume shows only the reference types above. Calendar events
    // will join them once the WebUI has a type for them.
    case SourceReference::kCalendarEvent:
    case SourceReference::kPhotos:
    case SourceReference::kSearchQuery:
    case SourceReference::SOURCE_REFERENCE_NOT_SET:
      break;
  }
  return IsOpenableUrl(url) ? url : GURL();
}

// Keeps only the references in `refs` that can be shown.
void SanitizeReferences(
    google::protobuf::RepeatedPtrField<SourceReference>& refs) {
  google::protobuf::RepeatedPtrField<SourceReference> kept;
  for (SourceReference& ref : refs) {
    if (SanitizeReference(ref).is_valid()) {
      *kept.Add() = std::move(ref);
    }
  }
  refs.Swap(&kept);
}

// Trims the text of each item in `items` and keeps only the items that still
// have text, with the references that can be shown.
template <typename T>
void SanitizeTextItems(google::protobuf::RepeatedPtrField<T>& items) {
  google::protobuf::RepeatedPtrField<T> kept;
  for (T& item : items) {
    item.set_text(TrimmedCopy(item.text()));
    if (item.text().empty()) {
      continue;
    }
    SanitizeReferences(*item.mutable_source_references());
    *kept.Add() = std::move(item);
  }
  items.Swap(&kept);
}

// Returns whether `date` is a calendar date.
bool IsValidDate(const personal_context::proto::Date& date) {
  if (date.year() < 1 || date.year() > 9999) {
    return false;
  }
  const base::Time::Exploded exploded = {
      .year = date.year(), .month = date.month(), .day_of_month = date.day()};
  base::Time unused;
  return base::Time::FromUTCExploded(exploded, &unused);
}

// Prepares `card` for caching and display. Returns false if `card` must be
// dropped because it has no title.
bool SanitizeCard(ProjectCard& card) {
  card.set_title(TrimmedCopy(card.title()));
  if (card.title().empty()) {
    return false;
  }
  card.set_card_id(TrimmedCopy(card.card_id()));
  card.set_summary(TrimmedCopy(card.summary()));
  card.set_user_focus(TrimmedCopy(card.user_focus()));

  // Enum values added by a newer server are treated as unspecified.
  if (!ProjectCard::Kind_IsValid(card.kind())) {
    card.set_kind(ProjectCard::KIND_UNSPECIFIED);
  }
  if (!ProjectCard::Status_IsValid(card.status())) {
    card.set_status(ProjectCard::STATUS_UNSPECIFIED);
  }
  card.set_score(std::isfinite(card.score())
                     ? std::clamp(card.score(), 0.0f, 1.0f)
                     : 0.0f);

  SanitizeTextItems(*card.mutable_pending_actions());
  for (ProjectCard::PendingAction& action : *card.mutable_pending_actions()) {
    if (!ProjectCard::PendingAction::Type_IsValid(action.type())) {
      action.set_type(ProjectCard::PendingAction::TYPE_UNSPECIFIED);
    }
  }
  SanitizeTextItems(*card.mutable_highlights());

  // A resource is a link, so it is dropped without one. Keep one per URL.
  google::protobuf::RepeatedPtrField<ProjectCard::Resource> resources;
  base::flat_set<GURL> seen_resource_urls;
  for (ProjectCard::Resource& resource : *card.mutable_resources()) {
    GURL url = SanitizeReference(*resource.mutable_source_reference());
    if (!url.is_valid() || !seen_resource_urls.insert(std::move(url)).second) {
      continue;
    }
    resource.set_reason(TrimmedCopy(resource.reason()));
    *resources.Add() = std::move(resource);
  }
  card.mutable_resources()->Swap(&resources);

  SanitizeReferences(*card.mutable_source_references());

  if (card.has_last_activity_date() &&
      !IsValidDate(card.last_activity_date())) {
    card.clear_last_activity_date();
  }
  return true;
}

}  // namespace

std::vector<ProjectCard> SanitizeProjectCards(
    personal_context::proto::ProjectResumeResponse response) {
  std::vector<ProjectCard> cards;
  cards.reserve(response.cards_size());
  base::flat_set<std::string> seen_card_ids;
  size_t next_generated_card_number = 1;
  for (ProjectCard& card : *response.mutable_cards()) {
    if (!SanitizeCard(card)) {
      continue;
    }
    // Cards are told apart by ID, so replace a missing or repeated one.
    while (card.card_id().empty() ||
           !seen_card_ids.emplace(card.card_id()).second) {
      card.set_card_id(base::StrCat(
          {"card_", base::NumberToString(next_generated_card_number++)}));
    }
    cards.push_back(std::move(card));
  }
  return cards;
}

}  // namespace context_hub

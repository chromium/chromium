// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/project_resume/project_card_sanitizer.h"

#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "components/personal_context/proto/features/common_data.pb.h"
#include "components/personal_context/proto/features/project_resume.pb.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/url_constants.h"

namespace context_hub {
namespace {

using personal_context::proto::ProjectCard;
using personal_context::proto::ProjectResumeResponse;

// Returns the sanitized form of a response whose only card is `card`.
std::vector<ProjectCard> SanitizeCard(const ProjectCard& card) {
  ProjectResumeResponse response;
  *response.add_cards() = card;
  return SanitizeProjectCards(std::move(response));
}

TEST(ProjectCardSanitizerTest, TrimsTextAndKeepsValidValues) {
  ProjectCard card;
  card.set_card_id("launch");
  card.set_title("  Project Resume Launch \n");
  card.set_summary(" Proto change in review. ");
  card.set_user_focus(" You own the client. ");
  card.set_kind(ProjectCard::KIND_PROJECT);
  card.set_status(ProjectCard::STATUS_ACTIVE);
  card.set_score(0.5f);
  card.mutable_last_activity_date()->set_year(2026);
  card.mutable_last_activity_date()->set_month(11);
  card.mutable_last_activity_date()->set_day(19);
  ProjectCard::PendingAction* action = card.add_pending_actions();
  action->set_text(" Reply to the proto review ");
  action->set_type(ProjectCard::PendingAction::TYPE_REPLY);
  card.add_highlights()->set_text(" Design review scheduled ");

  std::vector<ProjectCard> cards = SanitizeCard(card);

  ASSERT_EQ(cards.size(), 1u);
  EXPECT_EQ(cards[0].card_id(), "launch");
  EXPECT_EQ(cards[0].title(), "Project Resume Launch");
  EXPECT_EQ(cards[0].summary(), "Proto change in review.");
  EXPECT_EQ(cards[0].user_focus(), "You own the client.");
  EXPECT_EQ(cards[0].kind(), ProjectCard::KIND_PROJECT);
  EXPECT_EQ(cards[0].status(), ProjectCard::STATUS_ACTIVE);
  EXPECT_EQ(cards[0].score(), 0.5f);
  EXPECT_EQ(cards[0].last_activity_date().day(), 19);
  ASSERT_EQ(cards[0].pending_actions_size(), 1);
  EXPECT_EQ(cards[0].pending_actions(0).text(), "Reply to the proto review");
  EXPECT_EQ(cards[0].pending_actions(0).type(),
            ProjectCard::PendingAction::TYPE_REPLY);
  ASSERT_EQ(cards[0].highlights_size(), 1);
  EXPECT_EQ(cards[0].highlights(0).text(), "Design review scheduled");
}

TEST(ProjectCardSanitizerTest, DropsCardsAndItemsWithoutText) {
  ProjectResumeResponse response;
  response.add_cards()->set_title("   ");
  ProjectCard* card = response.add_cards();
  card->set_title("Kept");
  card->add_pending_actions()->set_text("  ");
  card->add_highlights()->set_text("\n");

  std::vector<ProjectCard> cards = SanitizeProjectCards(std::move(response));

  ASSERT_EQ(cards.size(), 1u);
  EXPECT_EQ(cards[0].title(), "Kept");
  EXPECT_EQ(cards[0].pending_actions_size(), 0);
  EXPECT_EQ(cards[0].highlights_size(), 0);
}

TEST(ProjectCardSanitizerTest, KeepsOnlyReferencesThatCanBeOpened) {
  ProjectCard card;
  card.set_title("References");
  personal_context::proto::ChromeHistoryEntry* history =
      card.add_source_references()->mutable_chrome_history_entry();
  history->set_title(" Spec ");
  // Stored in the form in which it was checked.
  history->set_url(" HTTPS://Example.com/spec ");
  personal_context::proto::DriveFile* drive =
      card.add_source_references()->mutable_drive();
  drive->set_name(" PRD ");
  // Also stored in the form in which it was checked.
  drive->set_url(" HTTP://Docs.Example.com/prd ");
  // Dropped: not an HTTP(S) URL.
  card.add_source_references()->mutable_drive()->set_url("javascript:alert(1)");
  // Dropped: an HTTP(S) scheme, but not a valid URL.
  card.add_source_references()->mutable_drive()->set_url("https://");
  // Dropped: a reference type that is shown, without a URL.
  card.add_source_references()->mutable_chrome_history_entry()->set_title(
      "No URL");
  // Dropped: longer than a URL is allowed to be.
  card.add_source_references()->mutable_drive()->set_url(
      "https://docs.google.com/" + std::string(url::kMaxURLChars, 'a'));
  // Dropped: reference types that Project Resume does not show.
  card.add_source_references()->mutable_calendar_event()->set_event_url(
      "https://calendar.google.com/calendar/event?eid=abc");
  card.add_source_references()->mutable_photos()->set_photos_url(
      "https://photos.google.com/photo/1");
  card.add_source_references()->mutable_search_query()->set_query("query");
  // Dropped: no reference set.
  card.add_source_references();

  // References of pending actions and highlights are filtered the same way,
  // and the item is kept even when all its references are dropped.
  ProjectCard::PendingAction* action = card.add_pending_actions();
  action->set_text("Reply");
  action->add_source_references()->mutable_drive()->set_url(
      "https://docs.google.com/document/d/1");
  action->add_source_references()->mutable_drive()->set_url("ftp://example/1");
  ProjectCard::Highlight* highlight = card.add_highlights();
  highlight->set_text("Review scheduled");
  highlight->add_source_references()->mutable_calendar_event()->set_event_url(
      "https://calendar.google.com/calendar/event?eid=def");

  std::vector<ProjectCard> cards = SanitizeCard(card);

  ASSERT_EQ(cards.size(), 1u);
  ASSERT_EQ(cards[0].source_references_size(), 2);
  EXPECT_EQ(cards[0].source_references(0).chrome_history_entry().title(),
            "Spec");
  EXPECT_EQ(cards[0].source_references(0).chrome_history_entry().url(),
            "https://example.com/spec");
  EXPECT_EQ(cards[0].source_references(1).drive().name(), "PRD");
  EXPECT_EQ(cards[0].source_references(1).drive().url(),
            "http://docs.example.com/prd");
  ASSERT_EQ(cards[0].pending_actions_size(), 1);
  ASSERT_EQ(cards[0].pending_actions(0).source_references_size(), 1);
  EXPECT_EQ(cards[0].pending_actions(0).source_references(0).drive().url(),
            "https://docs.google.com/document/d/1");
  ASSERT_EQ(cards[0].highlights_size(), 1);
  EXPECT_EQ(cards[0].highlights(0).source_references_size(), 0);
}

TEST(ProjectCardSanitizerTest, KeepsOnlyGmailDesktopWebUrl) {
  ProjectCard card;
  card.set_title("Gmail");
  // Keeps only the checked desktop web URL and drops mobile/deprecated URLs.
  personal_context::proto::GmailReference* valid =
      card.add_source_references()->mutable_gmail();
  valid->set_subject(" Re: Project Resume protos ");
  valid->set_message_url("https://mail.google.com/legacy");
  valid->mutable_message_urls()->set_desktop_web_url(
      " HTTPS://Mail.Google.com/desktop ");
  valid->mutable_message_urls()->set_mobile_web_url(
      "https://mail.google.com/mobile");
  // Dropped: desktop URL cannot be opened (deprecated `message_url` is not
  // used as a fallback).
  personal_context::proto::GmailReference* legacy_only =
      card.add_source_references()->mutable_gmail();
  legacy_only->set_message_url("https://mail.google.com/legacy-only");
  legacy_only->mutable_message_urls()->set_desktop_web_url(
      "javascript:void(0)");

  std::vector<ProjectCard> cards = SanitizeCard(card);

  ASSERT_EQ(cards.size(), 1u);
  ASSERT_EQ(cards[0].source_references_size(), 1);
  const personal_context::proto::GmailReference& desktop =
      cards[0].source_references(0).gmail();
  EXPECT_EQ(desktop.subject(), "Re: Project Resume protos");
  EXPECT_EQ(desktop.message_urls().desktop_web_url(),
            "https://mail.google.com/desktop");
  EXPECT_TRUE(desktop.message_urls().mobile_web_url().empty());
  EXPECT_TRUE(desktop.message_url().empty());
}

TEST(ProjectCardSanitizerTest, KeepsOneResourcePerUrl) {
  ProjectCard card;
  card.set_title("Resources");
  ProjectCard::Resource* resource = card.add_resources();
  resource->set_reason(" latest PRD ");
  resource->mutable_source_reference()->mutable_drive()->set_url(
      "https://docs.google.com/document/d/prd");
  // Dropped: same URL as the resource above.
  ProjectCard::Resource* repeated = card.add_resources();
  repeated->set_reason("again");
  repeated->mutable_source_reference()->mutable_drive()->set_url(
      "https://docs.google.com/document/d/prd");
  // Dropped: no reference to open.
  card.add_resources()->set_reason("no link");
  // Dropped: its reference cannot be opened.
  card.add_resources()->mutable_source_reference()->mutable_drive()->set_url(
      "javascript:alert(1)");

  std::vector<ProjectCard> cards = SanitizeCard(card);

  ASSERT_EQ(cards.size(), 1u);
  ASSERT_EQ(cards[0].resources_size(), 1);
  EXPECT_EQ(cards[0].resources(0).reason(), "latest PRD");
  EXPECT_EQ(cards[0].resources(0).source_reference().drive().url(),
            "https://docs.google.com/document/d/prd");
}

TEST(ProjectCardSanitizerTest, ResetsValuesOutOfRange) {
  ProjectCard card;
  card.set_title("Out of range");
  card.set_kind(static_cast<ProjectCard::Kind>(99));
  card.set_status(static_cast<ProjectCard::Status>(99));
  card.set_score(7.5f);
  ProjectCard::PendingAction* action = card.add_pending_actions();
  action->set_text("Reply");
  action->set_type(static_cast<ProjectCard::PendingAction::Type>(99));

  std::vector<ProjectCard> cards = SanitizeCard(card);

  ASSERT_EQ(cards.size(), 1u);
  EXPECT_EQ(cards[0].kind(), ProjectCard::KIND_UNSPECIFIED);
  EXPECT_EQ(cards[0].status(), ProjectCard::STATUS_UNSPECIFIED);
  EXPECT_EQ(cards[0].score(), 1.0f);
  ASSERT_EQ(cards[0].pending_actions_size(), 1);
  EXPECT_EQ(cards[0].pending_actions(0).type(),
            ProjectCard::PendingAction::TYPE_UNSPECIFIED);

  card.set_score(-1.0f);
  EXPECT_EQ(SanitizeCard(card)[0].score(), 0.0f);
  card.set_score(std::numeric_limits<float>::quiet_NaN());
  EXPECT_EQ(SanitizeCard(card)[0].score(), 0.0f);
}

TEST(ProjectCardSanitizerTest, ClearsDatesThatAreNotCalendarDates) {
  ProjectCard card;
  card.set_title("Dates");
  personal_context::proto::Date* date = card.mutable_last_activity_date();
  date->set_year(2024);
  date->set_month(2);
  date->set_day(29);
  EXPECT_TRUE(SanitizeCard(card)[0].has_last_activity_date());

  date->set_year(2026);
  EXPECT_FALSE(SanitizeCard(card)[0].has_last_activity_date());

  date->set_month(13);
  date->set_day(1);
  EXPECT_FALSE(SanitizeCard(card)[0].has_last_activity_date());

  date->set_year(0);
  date->set_month(1);
  EXPECT_FALSE(SanitizeCard(card)[0].has_last_activity_date());
}

TEST(ProjectCardSanitizerTest, GivesEachCardItsOwnId) {
  ProjectResumeResponse response;
  ProjectCard* first = response.add_cards();
  first->set_card_id("launch");
  first->set_title("First");
  // Has no ID once it is trimmed.
  ProjectCard* blank = response.add_cards();
  blank->set_card_id("  ");
  blank->set_title("Blank ID");
  // Repeats the first ID once it is trimmed.
  ProjectCard* repeated = response.add_cards();
  repeated->set_card_id(" launch ");
  repeated->set_title("Repeated ID");
  // A server ID that a generated one must not repeat.
  ProjectCard* generated_looking = response.add_cards();
  generated_looking->set_card_id("card_3");
  generated_looking->set_title("Looks generated");
  response.add_cards()->set_title("Also no ID");

  std::vector<ProjectCard> cards = SanitizeProjectCards(std::move(response));

  ASSERT_EQ(cards.size(), 5u);
  EXPECT_EQ(cards[0].card_id(), "launch");
  EXPECT_EQ(cards[1].card_id(), "card_1");
  EXPECT_EQ(cards[2].card_id(), "card_2");
  EXPECT_EQ(cards[3].card_id(), "card_3");
  EXPECT_EQ(cards[4].card_id(), "card_4");
}

}  // namespace
}  // namespace context_hub

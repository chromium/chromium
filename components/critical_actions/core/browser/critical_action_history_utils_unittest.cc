// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/critical_actions/core/browser/critical_action_history_utils.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/time/time.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace critical_actions {

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

const base::Time kNow = base::Time::FromSecondsSinceUnixEpoch(1'700'000'000);

CriticalActionEntry CreateAction(std::string id,
                                 int64_t visit_id,
                                 base::Time timestamp,
                                 ActionType type = ActionType::kFormFill,
                                 std::string conversation_id = "conversation",
                                 std::string actor_task_id = "task") {
  // Populated directly rather than via CriticalActionEntry::Builder, which
  // rejects ActionType::kUnknown; such rows can still come from the database.
  CriticalActionEntry entry;
  entry.critical_action_id = std::move(id);
  entry.visit_id = visit_id;
  entry.timestamp = timestamp;
  entry.action_type = type;
  entry.action_source = ActionSource::kActor;
  entry.conversation_id = std::move(conversation_id);
  entry.actor_task_id = std::move(actor_task_id);
  return entry;
}

std::vector<std::string> IdsForVisit(const CriticalActionsByVisitId& actions,
                                     int64_t visit_id) {
  std::vector<std::string> ids;
  auto it = actions.find(visit_id);
  if (it != actions.end()) {
    for (const CriticalActionEntry& action : it->second) {
      ids.push_back(action.critical_action_id);
    }
  }
  return ids;
}

}  // namespace

TEST(CriticalActionHistoryUtilsTest, GroupEmpty) {
  EXPECT_THAT(GroupCriticalActionsByVisitId({}), IsEmpty());
}

TEST(CriticalActionHistoryUtilsTest, GroupsByVisitIdKeepingOrder) {
  CriticalActionsByVisitId result = GroupCriticalActionsByVisitId({
      CreateAction("a", /*visit_id=*/1, kNow, ActionType::kFormFill),
      CreateAction("b", /*visit_id=*/2, kNow - base::Seconds(1)),
      CreateAction("c", /*visit_id=*/1, kNow - base::Seconds(2),
                   ActionType::kGooglePasswordManager),
  });

  EXPECT_EQ(result.size(), 2u);
  EXPECT_THAT(IdsForVisit(result, 1), ElementsAre("a", "c"));
  EXPECT_THAT(IdsForVisit(result, 2), ElementsAre("b"));
}

TEST(CriticalActionHistoryUtilsTest, DropsUnknownActions) {
  CriticalActionsByVisitId result = GroupCriticalActionsByVisitId({
      CreateAction("unknown", /*visit_id=*/1, kNow, ActionType::kUnknown),
      CreateAction("known", /*visit_id=*/1, kNow - base::Seconds(1)),
  });

  EXPECT_THAT(IdsForVisit(result, 1), ElementsAre("known"));
}

TEST(CriticalActionHistoryUtilsTest, DropsVisitWithOnlyUnknownActions) {
  CriticalActionsByVisitId result = GroupCriticalActionsByVisitId({
      CreateAction("unknown", /*visit_id=*/1, kNow, ActionType::kUnknown),
  });

  EXPECT_THAT(result, IsEmpty());
}

TEST(CriticalActionHistoryUtilsTest, MergesDuplicatesWithinTolerance) {
  CriticalActionsByVisitId result = GroupCriticalActionsByVisitId({
      CreateAction("latest", /*visit_id=*/1, kNow),
      CreateAction("dup", /*visit_id=*/1, kNow - base::Seconds(3)),
      CreateAction("dup_at_edge", /*visit_id=*/1, kNow - base::Seconds(5)),
  });

  EXPECT_THAT(IdsForVisit(result, 1), ElementsAre("latest"));
}

TEST(CriticalActionHistoryUtilsTest, KeepsActionsOutsideTolerance) {
  CriticalActionsByVisitId result = GroupCriticalActionsByVisitId({
      CreateAction("latest", /*visit_id=*/1, kNow),
      CreateAction("just_outside", /*visit_id=*/1,
                   kNow - base::Seconds(5) - base::Milliseconds(1)),
  });

  EXPECT_THAT(IdsForVisit(result, 1), ElementsAre("latest", "just_outside"));
}

// The tolerance window is relative to the most recently *kept* action, so a
// chain of closely spaced logs does not collapse into a single action.
TEST(CriticalActionHistoryUtilsTest, ToleranceIsRelativeToLastKeptAction) {
  CriticalActionsByVisitId result = GroupCriticalActionsByVisitId({
      CreateAction("a", /*visit_id=*/1, kNow),
      CreateAction("b", /*visit_id=*/1, kNow - base::Seconds(4)),
      CreateAction("c", /*visit_id=*/1, kNow - base::Seconds(8)),
  });

  EXPECT_THAT(IdsForVisit(result, 1), ElementsAre("a", "c"));
}

TEST(CriticalActionHistoryUtilsTest, RespectsCustomTolerance) {
  CriticalActionsByVisitId result = GroupCriticalActionsByVisitId(
      {
          CreateAction("a", /*visit_id=*/1, kNow),
          CreateAction("b", /*visit_id=*/1, kNow - base::Seconds(3)),
      },
      /*dedup_tolerance=*/base::Seconds(1));

  EXPECT_THAT(IdsForVisit(result, 1), ElementsAre("a", "b"));
}

TEST(CriticalActionHistoryUtilsTest, DoesNotMergeDifferentKeys) {
  const base::Time t = kNow - base::Seconds(1);
  CriticalActionsByVisitId result = GroupCriticalActionsByVisitId({
      CreateAction("base", /*visit_id=*/1, kNow),
      CreateAction("other_type", /*visit_id=*/1, t,
                   ActionType::kGooglePasswordManager),
      CreateAction("other_conversation", /*visit_id=*/1, t,
                   ActionType::kFormFill, "conversation2"),
      CreateAction("other_task", /*visit_id=*/1, t, ActionType::kFormFill,
                   "conversation", "task2"),
      CreateAction("other_visit", /*visit_id=*/2, t),
  });

  EXPECT_THAT(
      IdsForVisit(result, 1),
      ElementsAre("base", "other_type", "other_conversation", "other_task"));
  EXPECT_THAT(IdsForVisit(result, 2), ElementsAre("other_visit"));
}

TEST(CriticalActionHistoryUtilsTest, MergesFormFillTypesOfGranularFormFills) {
  CriticalActionEntry autofill = CreateAction("autofill", /*visit_id=*/1, kNow,
                                              ActionType::kFormFillContactInfo);
  autofill.metadata = R"({"form_fill_types":["ADDRESS","NAME"]})";
  CriticalActionEntry actor =
      CreateAction("actor", /*visit_id=*/1, kNow - base::Seconds(2),
                   ActionType::kFormFillContactInfo);
  actor.metadata = R"({"form_fill_types":["ADDRESS","EMAIL"]})";
  // Records without attributes still merge, and add nothing.
  CriticalActionEntry actor_no_types =
      CreateAction("actor_no_types", /*visit_id=*/1, kNow - base::Seconds(3),
                   ActionType::kFormFillContactInfo);
  // A different group is never merged with Contact info.
  CriticalActionEntry card =
      CreateAction("card", /*visit_id=*/1, kNow - base::Seconds(1),
                   ActionType::kFormFillPayments);
  card.metadata = R"({"form_fill_types":["CREDIT_CARD"]})";

  CriticalActionsByVisitId result =
      GroupCriticalActionsByVisitId({autofill, card, actor, actor_no_types});

  ASSERT_THAT(IdsForVisit(result, 1), ElementsAre("autofill", "card"));
  EXPECT_EQ(result[1][0].GetFormFillTypes(),
            FormFillTypes({FormFillType::kAddress, FormFillType::kName,
                           FormFillType::kEmail}));
  EXPECT_EQ(result[1][1].GetFormFillTypes(),
            FormFillTypes({FormFillType::kCreditCard}));
}

TEST(CriticalActionHistoryUtilsTest,
     DoesNotMergeFormFillTypesOutsideTolerance) {
  CriticalActionEntry latest = CreateAction("latest", /*visit_id=*/1, kNow,
                                            ActionType::kFormFillContactInfo);
  latest.metadata = R"({"form_fill_types":["ADDRESS"]})";
  CriticalActionEntry older =
      CreateAction("older", /*visit_id=*/1, kNow - base::Seconds(6),
                   ActionType::kFormFillContactInfo);
  older.metadata = R"({"form_fill_types":["PHONE"]})";

  CriticalActionsByVisitId result =
      GroupCriticalActionsByVisitId({latest, older});

  ASSERT_THAT(IdsForVisit(result, 1), ElementsAre("latest", "older"));
  EXPECT_EQ(result[1][0].GetFormFillTypes(),
            FormFillTypes({FormFillType::kAddress}));
  EXPECT_EQ(result[1][1].GetFormFillTypes(),
            FormFillTypes({FormFillType::kPhone}));
}

// A duplicate merges into the most recently kept action of its group, not the
// first one.
TEST(CriticalActionHistoryUtilsTest, MergesFormFillTypesIntoLatestKeptAction) {
  CriticalActionEntry latest = CreateAction("latest", /*visit_id=*/1, kNow,
                                            ActionType::kFormFillContactInfo);
  latest.metadata = R"({"form_fill_types":["ADDRESS"]})";
  CriticalActionEntry older =
      CreateAction("older", /*visit_id=*/1, kNow - base::Seconds(6),
                   ActionType::kFormFillContactInfo);
  older.metadata = R"({"form_fill_types":["PHONE"]})";
  CriticalActionEntry older_dup =
      CreateAction("older_dup", /*visit_id=*/1, kNow - base::Seconds(8),
                   ActionType::kFormFillContactInfo);
  older_dup.metadata = R"({"form_fill_types":["EMAIL"]})";

  CriticalActionsByVisitId result =
      GroupCriticalActionsByVisitId({latest, older, older_dup});

  ASSERT_THAT(IdsForVisit(result, 1), ElementsAre("latest", "older"));
  EXPECT_EQ(result[1][0].GetFormFillTypes(),
            FormFillTypes({FormFillType::kAddress}));
  EXPECT_EQ(result[1][1].GetFormFillTypes(),
            FormFillTypes({FormFillType::kPhone, FormFillType::kEmail}));
}

// Attributes are kept when only the dropped duplicate has them.
TEST(CriticalActionHistoryUtilsTest,
     MergesFormFillTypesIntoKeptActionWithoutTypes) {
  CriticalActionEntry latest = CreateAction("latest", /*visit_id=*/1, kNow,
                                            ActionType::kFormFillContactInfo);
  CriticalActionEntry dup =
      CreateAction("dup", /*visit_id=*/1, kNow - base::Seconds(1),
                   ActionType::kFormFillContactInfo);
  dup.metadata = R"({"form_fill_types":["NAME"]})";

  CriticalActionsByVisitId result =
      GroupCriticalActionsByVisitId({latest, dup});

  ASSERT_THAT(IdsForVisit(result, 1), ElementsAre("latest"));
  EXPECT_EQ(result[1][0].GetFormFillTypes(),
            FormFillTypes({FormFillType::kName}));
}

// Legacy `kFormFill` duplicates are dropped as before, without touching the
// kept action's metadata.
TEST(CriticalActionHistoryUtilsTest, DoesNotMergeMetadataOfLegacyFormFills) {
  CriticalActionEntry latest =
      CreateAction("latest", /*visit_id=*/1, kNow, ActionType::kFormFill);
  latest.metadata = R"({"filled_types":["NAME_FULL"]})";
  CriticalActionEntry dup = CreateAction(
      "dup", /*visit_id=*/1, kNow - base::Seconds(1), ActionType::kFormFill);
  dup.metadata = R"({"form_fill_types":["ADDRESS"]})";

  CriticalActionsByVisitId result =
      GroupCriticalActionsByVisitId({latest, dup});

  ASSERT_THAT(IdsForVisit(result, 1), ElementsAre("latest"));
  EXPECT_EQ(result[1][0].metadata, latest.metadata);
}

TEST(CriticalActionHistoryUtilsTest,
     DoesNotMergeDistinctWebMcpToolsWithinTolerance) {
  CriticalActionEntry first =
      CreateAction("book_hotel", /*visit_id=*/1, kNow, ActionType::kWebMcpTool);
  first.metadata =
      R"({"tool_name":"book_hotel","tool_title":"Book hotel room"})";
  CriticalActionEntry second = CreateAction(
      "search_flights", /*visit_id=*/1, kNow - base::Seconds(2),
      ActionType::kWebMcpTool);
  second.metadata =
      R"({"tool_name":"search_flights","tool_title":"Search flights"})";
  CriticalActionEntry title_only = CreateAction(
      "check_weather", /*visit_id=*/1, kNow - base::Seconds(3),
      ActionType::kWebMcpTool);
  title_only.metadata = R"({"tool_title":"Check weather"})";
  CriticalActionEntry no_metadata = CreateAction(
      "no_metadata", /*visit_id=*/1, kNow - base::Seconds(4),
      ActionType::kWebMcpTool);

  CriticalActionsByVisitId result = GroupCriticalActionsByVisitId(
      {first, second, title_only, no_metadata});

  EXPECT_THAT(
      IdsForVisit(result, 1),
      ElementsAre("book_hotel", "search_flights", "check_weather",
                  "no_metadata"));
}

TEST(CriticalActionHistoryUtilsTest, MergesSameWebMcpToolWithinTolerance) {
  CriticalActionEntry latest =
      CreateAction("latest", /*visit_id=*/1, kNow, ActionType::kWebMcpTool);
  latest.metadata = R"({"tool_name":"search_flights","tool_title":"Search"})";
  CriticalActionEntry dup = CreateAction(
      "dup", /*visit_id=*/1, kNow - base::Seconds(2), ActionType::kWebMcpTool);
  dup.metadata = R"({"tool_name":"search_flights","tool_title":"Search"})";
  CriticalActionEntry outside = CreateAction(
      "outside", /*visit_id=*/1, kNow - base::Seconds(6),
      ActionType::kWebMcpTool);
  outside.metadata = R"({"tool_name":"search_flights"})";

  CriticalActionsByVisitId result =
      GroupCriticalActionsByVisitId({latest, dup, outside});

  EXPECT_THAT(IdsForVisit(result, 1), ElementsAre("latest", "outside"));
}

TEST(CriticalActionHistoryUtilsTest,
     PickChatLinkoutActionIdEmptyReturnsNullopt) {
  EXPECT_EQ(PickChatLinkoutActionId({}, /*prefer_conversation_anchor=*/false),
            std::nullopt);
  EXPECT_EQ(PickChatLinkoutActionId({}, /*prefer_conversation_anchor=*/true),
            std::nullopt);
}

TEST(CriticalActionHistoryUtilsTest,
     PickChatLinkoutActionIdRequiresConversationIdAndActionId) {
  CriticalActionEntry no_conv =
      CreateAction("no-conv", /*visit_id=*/1, kNow, ActionType::kFormFill);
  no_conv.conversation_id = "";
  no_conv.conversation_anchor_id = "r_orphan_anchor";

  CriticalActionEntry no_id =
      CreateAction("", /*visit_id=*/1, kNow, ActionType::kDownload);
  no_id.conversation_id = "c_1";
  no_id.conversation_anchor_id = "r_turn_1";

  EXPECT_EQ(PickChatLinkoutActionId({no_conv, no_id},
                                    /*prefer_conversation_anchor=*/true),
            std::nullopt);
  EXPECT_EQ(PickChatLinkoutActionId({no_conv, no_id},
                                    /*prefer_conversation_anchor=*/false),
            std::nullopt);
}

TEST(CriticalActionHistoryUtilsTest,
     PickChatLinkoutActionIdPrefersAnchoredActionWhenRequested) {
  CriticalActionEntry no_conv =
      CreateAction("no-conv", /*visit_id=*/1, kNow, ActionType::kFormFill);
  no_conv.conversation_id = "";

  CriticalActionEntry unanchored =
      CreateAction("unanchored", /*visit_id=*/1, kNow - base::Seconds(10),
                   ActionType::kDownload);
  unanchored.conversation_id = "c_1";
  unanchored.conversation_anchor_id = "";

  CriticalActionEntry anchored_first =
      CreateAction("anchored-first", /*visit_id=*/1, kNow - base::Seconds(20),
                   ActionType::kWebMcpTool);
  anchored_first.conversation_id = "c_1";
  anchored_first.conversation_anchor_id = "r_turn_2";

  CriticalActionEntry anchored_second =
      CreateAction("anchored-second", /*visit_id=*/1, kNow - base::Seconds(30),
                   ActionType::kFormFill);
  anchored_second.conversation_id = "c_1";
  anchored_second.conversation_anchor_id = "r_turn_1";

  const std::vector<CriticalActionEntry> actions = {
      no_conv, unanchored, anchored_first, anchored_second};

  EXPECT_EQ(
      PickChatLinkoutActionId(actions, /*prefer_conversation_anchor=*/true),
      "anchored-first");
  EXPECT_EQ(
      PickChatLinkoutActionId(actions, /*prefer_conversation_anchor=*/false),
      "unanchored");
}

TEST(CriticalActionHistoryUtilsTest,
     PickChatLinkoutActionIdFallsBackToUnanchoredActionWithConversation) {
  CriticalActionEntry no_conv =
      CreateAction("no-conv", /*visit_id=*/1, kNow, ActionType::kFormFill);
  no_conv.conversation_id = "";

  CriticalActionEntry with_conv =
      CreateAction("with-conv", /*visit_id=*/1, kNow - base::Seconds(10),
                   ActionType::kDownload);
  with_conv.conversation_id = "c_1";
  with_conv.conversation_anchor_id = "";

  const std::vector<CriticalActionEntry> actions = {no_conv, with_conv};

  EXPECT_EQ(
      PickChatLinkoutActionId(actions, /*prefer_conversation_anchor=*/true),
      "with-conv");
  EXPECT_EQ(
      PickChatLinkoutActionId(actions, /*prefer_conversation_anchor=*/false),
      "with-conv");
}

}  // namespace critical_actions

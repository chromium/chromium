// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/launchpad/mojom/launchpad_types_mojom_traits.h"

#include <limits>
#include <optional>
#include <utility>
#include <variant>

#include "base/time/time.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "chrome/browser/launchpad/mojom/launchpad_types.mojom.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

launchpad::LaunchpadTask MakeValidTask() {
  launchpad::LaunchpadTask task;
  task.id = "task_uuid_1";
  task.title = "Review design doc";
  task.description = "Leave comments before EOD";
  task.status = launchpad::LaunchpadTask::Status::kActive;
  task.importance_score = 0.5f;
  return task;
}

TEST(LaunchpadTypesMojomTraitsTest, TaskStatusRoundTrip) {
  constexpr std::pair<launchpad::LaunchpadTask::Status,
                      launchpad::mojom::TaskStatus>
      kCases[] = {
          {launchpad::LaunchpadTask::Status::kActive,
           launchpad::mojom::TaskStatus::kActive},
          {launchpad::LaunchpadTask::Status::kCompleted,
           launchpad::mojom::TaskStatus::kCompleted},
          {launchpad::LaunchpadTask::Status::kDismissed,
           launchpad::mojom::TaskStatus::kDismissed},
      };
  for (const auto& [cpp_status, mojom_status] : kCases) {
    EXPECT_EQ(mojom_status,
              (mojo::EnumTraits<
                  launchpad::mojom::TaskStatus,
                  launchpad::LaunchpadTask::Status>::ToMojom(cpp_status)));
    launchpad::LaunchpadTask::Status round_tripped;
    ASSERT_TRUE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::TaskStatus>(
            cpp_status, round_tripped));
    EXPECT_EQ(cpp_status, round_tripped);
  }
}

TEST(LaunchpadTypesMojomTraitsTest, LaunchpadTaskRoundTrip) {
  launchpad::LaunchpadTask input_task = MakeValidTask();
  input_task.status = launchpad::LaunchpadTask::Status::kCompleted;
  input_task.importance_score = 0.75f;
  input_task.actionable_url = GURL("https://docs.google.com/document/d/123");
  input_task.source_references.push_back(launchpad::GmailReference{
      .url = GURL("https://mail.google.com/mail/u/0/#inbox/xyz"),
      .subject = "Design review request",
  });
  input_task.source_references.push_back(launchpad::ChromeHistoryEntry{
      .url = GURL("https://docs.google.com/document/d/123"),
      .title = "LaunchPad Design",
      .visit_timestamp = base::Time::UnixEpoch() + base::Seconds(1700000123),
  });
  input_task.source_references.push_back(launchpad::ChromeHistoryEntry{
      .url = GURL("https://example.com/no-timestamp"),
      .title = "Unset Timestamp Entry",
      .visit_timestamp = base::Time(),
  });

  launchpad::LaunchpadTask output_task;
  ASSERT_TRUE(
      mojo::test::SerializeAndDeserialize<launchpad::mojom::LaunchpadTask>(
          input_task, output_task));
  EXPECT_EQ(input_task.id, output_task.id);
  EXPECT_EQ(input_task.title, output_task.title);
  EXPECT_EQ(input_task.description, output_task.description);
  EXPECT_EQ(input_task.status, output_task.status);
  EXPECT_FLOAT_EQ(input_task.importance_score, output_task.importance_score);
  EXPECT_EQ(input_task.actionable_url, output_task.actionable_url);
  ASSERT_EQ(3u, output_task.source_references.size());

  const auto* gmail =
      std::get_if<launchpad::GmailReference>(&output_task.source_references[0]);
  ASSERT_TRUE(gmail);
  EXPECT_EQ(GURL("https://mail.google.com/mail/u/0/#inbox/xyz"), gmail->url);
  EXPECT_EQ("Design review request", gmail->subject);

  const auto* history = std::get_if<launchpad::ChromeHistoryEntry>(
      &output_task.source_references[1]);
  ASSERT_TRUE(history);
  EXPECT_EQ(GURL("https://docs.google.com/document/d/123"), history->url);
  EXPECT_EQ("LaunchPad Design", history->title);
  EXPECT_EQ(base::Time::UnixEpoch() + base::Seconds(1700000123),
            history->visit_timestamp);

  const auto* null_timestamp_history =
      std::get_if<launchpad::ChromeHistoryEntry>(
          &output_task.source_references[2]);
  ASSERT_TRUE(null_timestamp_history);
  EXPECT_EQ(GURL("https://example.com/no-timestamp"),
            null_timestamp_history->url);
  EXPECT_EQ("Unset Timestamp Entry", null_timestamp_history->title);
  EXPECT_TRUE(null_timestamp_history->visit_timestamp.is_null());
}

TEST(LaunchpadTypesMojomTraitsTest, MojomStructPtrToCppTask) {
  auto mojom_task = launchpad::mojom::LaunchpadTask::New();
  mojom_task->id = "task_uuid_2";
  mojom_task->title = "Archive receipts";
  mojom_task->description = "Tax folder";
  mojom_task->status = launchpad::LaunchpadTask::Status::kDismissed;
  mojom_task->score = 0.25f;
  mojom_task->actionable_url = std::nullopt;
  mojom_task->source_references.push_back(launchpad::GmailReference{
      .url = GURL("https://mail.google.com/mail/u/0/#inbox/receipt"),
      .subject = "Order receipt",
  });
  mojom_task->source_references.push_back(launchpad::ChromeHistoryEntry{
      .url = GURL("https://example.com/receipts"),
      .title = "Receipts",
      .visit_timestamp = base::Time(),
  });

  launchpad::LaunchpadTask from_mojom;
  ASSERT_TRUE(
      mojo::test::SerializeAndDeserialize<launchpad::mojom::LaunchpadTask>(
          mojom_task, from_mojom));
  EXPECT_EQ("task_uuid_2", from_mojom.id);
  EXPECT_EQ("Archive receipts", from_mojom.title);
  EXPECT_EQ("Tax folder", from_mojom.description);
  EXPECT_EQ(launchpad::LaunchpadTask::Status::kDismissed, from_mojom.status);
  EXPECT_FLOAT_EQ(0.25f, from_mojom.importance_score);
  EXPECT_EQ(std::nullopt, from_mojom.actionable_url);
  ASSERT_EQ(2u, from_mojom.source_references.size());

  const auto* gmail =
      std::get_if<launchpad::GmailReference>(&from_mojom.source_references[0]);
  ASSERT_TRUE(gmail);
  EXPECT_EQ(GURL("https://mail.google.com/mail/u/0/#inbox/receipt"),
            gmail->url);
  EXPECT_EQ("Order receipt", gmail->subject);

  const auto* history = std::get_if<launchpad::ChromeHistoryEntry>(
      &from_mojom.source_references[1]);
  ASSERT_TRUE(history);
  EXPECT_EQ(GURL("https://example.com/receipts"), history->url);
  EXPECT_EQ("Receipts", history->title);
  EXPECT_TRUE(history->visit_timestamp.is_null());
}

TEST(LaunchpadTypesMojomTraitsTest, RejectsEmptyId) {
  launchpad::LaunchpadTask task = MakeValidTask();
  task.id.clear();

  launchpad::LaunchpadTask output;
  EXPECT_FALSE(
      mojo::test::SerializeAndDeserialize<launchpad::mojom::LaunchpadTask>(
          task, output));
}

TEST(LaunchpadTypesMojomTraitsTest, RejectsInvalidOrDisallowedActionableUrl) {
  for (const GURL& bad_url : {
           GURL(),
           GURL("not-a-url"),
           GURL("chrome://settings"),
           GURL("javascript:alert(1)"),
           GURL("file:///etc/passwd"),
       }) {
    launchpad::LaunchpadTask task = MakeValidTask();
    task.actionable_url = bad_url;

    launchpad::LaunchpadTask output;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::LaunchpadTask>(
            task, output))
        << "Expected rejection for actionable_url: "
        << bad_url.possibly_invalid_spec();
  }
}

TEST(LaunchpadTypesMojomTraitsTest, RejectsInvalidOrDisallowedGmailUrl) {
  for (const GURL& bad_url : {
           GURL(),
           GURL("not-a-url"),
           GURL("chrome://settings"),
           GURL("javascript:alert(1)"),
       }) {
    launchpad::GmailReference ref{
        .url = bad_url,
        .subject = "Subject",
    };
    launchpad::GmailReference output;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::GmailReference>(
            ref, output))
        << "Expected rejection for GmailReference url: "
        << bad_url.possibly_invalid_spec();
  }
}

TEST(LaunchpadTypesMojomTraitsTest,
     RejectsInvalidOrDisallowedChromeHistoryUrl) {
  for (const GURL& bad_url : {
           GURL(),
           GURL("not-a-url"),
           GURL("chrome://settings"),
           GURL("javascript:alert(1)"),
           GURL("file:///etc/passwd"),
       }) {
    launchpad::ChromeHistoryEntry entry{
        .url = bad_url,
        .title = "Title",
        .visit_timestamp = base::Time(),
    };
    launchpad::ChromeHistoryEntry output;
    EXPECT_FALSE(mojo::test::SerializeAndDeserialize<
                 launchpad::mojom::ChromeHistoryEntry>(entry, output))
        << "Expected rejection for ChromeHistoryEntry url: "
        << bad_url.possibly_invalid_spec();
  }
}

TEST(LaunchpadTypesMojomTraitsTest, RejectsNonFiniteScore) {
  for (float bad_score : {
           std::numeric_limits<float>::quiet_NaN(),
           std::numeric_limits<float>::infinity(),
           -std::numeric_limits<float>::infinity(),
       }) {
    launchpad::LaunchpadTask task = MakeValidTask();
    task.importance_score = bad_score;

    launchpad::LaunchpadTask output;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::LaunchpadTask>(
            task, output));
  }
}

TEST(LaunchpadTypesMojomTraitsTest, TasksGenerationMetadataRoundTrip) {
  launchpad::TasksGenerationMetadata unset_input;
  unset_input.is_generating = true;
  unset_input.last_generation_time = std::nullopt;
  unset_input.has_error = false;

  launchpad::TasksGenerationMetadata unset_output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              launchpad::mojom::TasksGenerationMetadata>(unset_input,
                                                         unset_output));
  EXPECT_TRUE(unset_output.is_generating);
  EXPECT_EQ(std::nullopt, unset_output.last_generation_time);
  EXPECT_FALSE(unset_output.has_error);

  launchpad::TasksGenerationMetadata completed_input;
  completed_input.is_generating = false;
  completed_input.last_generation_time =
      base::Time::UnixEpoch() + base::Seconds(1700000555);
  completed_input.has_error = true;

  launchpad::TasksGenerationMetadata completed_output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              launchpad::mojom::TasksGenerationMetadata>(completed_input,
                                                         completed_output));
  EXPECT_FALSE(completed_output.is_generating);
  EXPECT_EQ(base::Time::UnixEpoch() + base::Seconds(1700000555),
            completed_output.last_generation_time);
  EXPECT_TRUE(completed_output.has_error);
}

TEST(LaunchpadTypesMojomTraitsTest, RejectsNullLastGenerationTime) {
  launchpad::TasksGenerationMetadata input;
  input.is_generating = false;
  input.last_generation_time = base::Time();
  input.has_error = false;

  launchpad::TasksGenerationMetadata output;
  EXPECT_FALSE(mojo::test::SerializeAndDeserialize<
               launchpad::mojom::TasksGenerationMetadata>(input, output));
}

}  // namespace

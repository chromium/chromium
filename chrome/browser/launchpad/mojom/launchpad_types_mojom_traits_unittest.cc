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
  input_task.actions.push_back(launchpad::LaunchpadAction{
      .label = "Open doc",
      .payload =
          launchpad::HumanAction{
              .target_url = GURL("https://docs.google.com/document/d/123"),
          },
  });
  input_task.actions.push_back(launchpad::LaunchpadAction{
      .label = "Open references",
      .payload =
          launchpad::ViewReferencesAction{
              .references =
                  {
                      launchpad::GmailReference{
                          .url = GURL(
                              "https://mail.google.com/mail/u/0/#inbox/xyz"),
                          .subject = "Design review request",
                      },
                      launchpad::ChromeHistoryEntry{
                          .url = GURL("https://docs.google.com/document/d/123"),
                          .title = "LaunchPad Design",
                          .visit_timestamp = base::Time::UnixEpoch() +
                                             base::Seconds(1700000123),
                      },
                  },
          },
  });
  input_task.actions.push_back(launchpad::LaunchpadAction{
      .label = "Fill RSVP",
      .payload =
          launchpad::BrowserTaskAction{
              .target_url = GURL("https://example.com/rsvp"),
              .action_prompt = "Fill out the RSVP form with attending = yes.",
          },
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

  ASSERT_EQ(3u, output_task.actions.size());
  EXPECT_EQ("Open doc", output_task.actions[0].label);
  const auto* human =
      std::get_if<launchpad::HumanAction>(&output_task.actions[0].payload);
  ASSERT_TRUE(human);
  EXPECT_EQ(GURL("https://docs.google.com/document/d/123"), human->target_url);

  EXPECT_EQ("Open references", output_task.actions[1].label);
  const auto* view_refs = std::get_if<launchpad::ViewReferencesAction>(
      &output_task.actions[1].payload);
  ASSERT_TRUE(view_refs);
  ASSERT_EQ(2u, view_refs->references.size());
  const auto* view_ref_gmail =
      std::get_if<launchpad::GmailReference>(&view_refs->references[0]);
  ASSERT_TRUE(view_ref_gmail);
  EXPECT_EQ(GURL("https://mail.google.com/mail/u/0/#inbox/xyz"),
            view_ref_gmail->url);
  EXPECT_EQ("Design review request", view_ref_gmail->subject);
  const auto* view_ref_history =
      std::get_if<launchpad::ChromeHistoryEntry>(&view_refs->references[1]);
  ASSERT_TRUE(view_ref_history);
  EXPECT_EQ(GURL("https://docs.google.com/document/d/123"),
            view_ref_history->url);
  EXPECT_EQ("LaunchPad Design", view_ref_history->title);
  EXPECT_EQ(base::Time::UnixEpoch() + base::Seconds(1700000123),
            view_ref_history->visit_timestamp);

  EXPECT_EQ("Fill RSVP", output_task.actions[2].label);
  const auto* browser_task =
      std::get_if<launchpad::BrowserTaskAction>(&output_task.actions[2].payload);
  ASSERT_TRUE(browser_task);
  EXPECT_EQ(GURL("https://example.com/rsvp"), browser_task->target_url);
  EXPECT_EQ("Fill out the RSVP form with attending = yes.",
            browser_task->action_prompt);
}

TEST(LaunchpadTypesMojomTraitsTest, MojomStructPtrToCppTask) {
  auto mojom_task = launchpad::mojom::LaunchpadTask::New();
  mojom_task->id = "task_uuid_2";
  mojom_task->title = "Archive receipts";
  mojom_task->description = "Tax folder";
  mojom_task->status = launchpad::LaunchpadTask::Status::kDismissed;
  mojom_task->score = 0.25f;
  mojom_task->source_references.push_back(launchpad::GmailReference{
      .url = GURL("https://mail.google.com/mail/u/0/#inbox/receipt"),
      .subject = "Order receipt",
  });
  mojom_task->source_references.push_back(launchpad::ChromeHistoryEntry{
      .url = GURL("https://example.com/receipts"),
      .title = "Receipts",
      .visit_timestamp = base::Time(),
  });
  mojom_task->actions.push_back(launchpad::LaunchpadAction{
      .label = "",
      .payload =
          launchpad::HumanAction{
              .target_url = GURL("https://example.com/receipts"),
          },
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
  ASSERT_EQ(2u, from_mojom.source_references.size());
  ASSERT_EQ(1u, from_mojom.actions.size());
  EXPECT_EQ("", from_mojom.actions[0].label);
  const auto* human =
      std::get_if<launchpad::HumanAction>(&from_mojom.actions[0].payload);
  ASSERT_TRUE(human);
  EXPECT_EQ(GURL("https://example.com/receipts"), human->target_url);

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

TEST(LaunchpadTypesMojomTraitsTest, RejectsInvalidOrDisallowedHumanActionUrl) {
  for (const GURL& bad_url : {
           GURL(),
           GURL("not-a-url"),
           GURL("chrome://settings"),
           GURL("javascript:alert(1)"),
           GURL("file:///etc/passwd"),
       }) {
    launchpad::HumanAction action{.target_url = bad_url};
    launchpad::HumanAction output;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::HumanAction>(
            action, output))
        << "Expected rejection for HumanAction target_url: "
        << bad_url.possibly_invalid_spec();
  }
}

TEST(LaunchpadTypesMojomTraitsTest, RejectsEmptyOrInvalidViewReferencesAction) {
  launchpad::ViewReferencesAction empty_action;
  launchpad::ViewReferencesAction empty_output;
  EXPECT_FALSE(
      mojo::test::SerializeAndDeserialize<
          launchpad::mojom::ViewReferencesAction>(empty_action, empty_output));

  launchpad::ViewReferencesAction bad_ref_action{
      .references =
          {
              launchpad::ChromeHistoryEntry{
                  .url = GURL("chrome://settings"),
                  .title = "Settings",
                  .visit_timestamp = base::Time(),
              },
          },
  };
  launchpad::ViewReferencesAction bad_ref_output;
  EXPECT_FALSE(mojo::test::SerializeAndDeserialize<
               launchpad::mojom::ViewReferencesAction>(bad_ref_action,
                                                       bad_ref_output));
}

TEST(LaunchpadTypesMojomTraitsTest, RejectsInvalidBrowserTaskAction) {
  for (const GURL& bad_url : {
           GURL(),
           GURL("not-a-url"),
           GURL("chrome://settings"),
           GURL("javascript:alert(1)"),
           GURL("file:///etc/passwd"),
       }) {
    launchpad::BrowserTaskAction action{
        .target_url = bad_url,
        .action_prompt = "Fill form",
    };
    launchpad::BrowserTaskAction output;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::BrowserTaskAction>(
            action, output))
        << "Expected rejection for BrowserTaskAction target_url: "
        << bad_url.possibly_invalid_spec();
  }

  for (const char* bad_prompt : {"", "   ", "\t\r\n"}) {
    launchpad::BrowserTaskAction action{
        .target_url = GURL("https://example.com/rsvp"),
        .action_prompt = bad_prompt,
    };
    launchpad::BrowserTaskAction output;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::BrowserTaskAction>(
            action, output))
        << "Expected rejection for BrowserTaskAction prompt: '" << bad_prompt
        << "'";
  }
}

TEST(LaunchpadTypesMojomTraitsTest, RejectsInvalidTaskActions) {
  {
    launchpad::LaunchpadTask task = MakeValidTask();
    task.actions.push_back(launchpad::LaunchpadAction{
        .label = "Bad URL",
        .payload =
            launchpad::HumanAction{
                .target_url = GURL("javascript:alert(1)"),
            },
    });
    launchpad::LaunchpadTask output;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::LaunchpadTask>(
            task, output));
  }
  {
    launchpad::LaunchpadTask task = MakeValidTask();
    task.actions.push_back(launchpad::LaunchpadAction{
        .label = "Empty references",
        .payload = launchpad::ViewReferencesAction{},
    });
    launchpad::LaunchpadTask output;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::LaunchpadTask>(
            task, output));
  }
  {
    launchpad::LaunchpadTask task = MakeValidTask();
    task.actions.push_back(launchpad::LaunchpadAction{
        .label = "Whitespace prompt",
        .payload =
            launchpad::BrowserTaskAction{
                .target_url = GURL("https://example.com/rsvp"),
                .action_prompt = "   ",
            },
    });
    launchpad::LaunchpadTask output;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::LaunchpadTask>(
            task, output));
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

TEST(LaunchpadTypesMojomTraitsTest, RejectsInvalidLastGenerationTime) {
  for (base::Time bad_time :
       {base::Time(), base::Time() - base::Microseconds(1), base::Time::Min(),
        base::Time::Max()}) {
    launchpad::TasksGenerationMetadata input;
    input.is_generating = false;
    input.last_generation_time = bad_time;
    input.has_error = false;

    launchpad::TasksGenerationMetadata output;
    EXPECT_FALSE(mojo::test::SerializeAndDeserialize<
                 launchpad::mojom::TasksGenerationMetadata>(input, output));
  }
}

TEST(LaunchpadTypesMojomTraitsTest, TaskDeadlineRoundTrip) {
  // Unset deadline.
  {
    launchpad::LaunchpadTask input = MakeValidTask();
    launchpad::LaunchpadTask output;
    ASSERT_TRUE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::LaunchpadTask>(
            input, output));
    EXPECT_EQ(std::nullopt, output.deadline);
  }

  // Date deadline (including leap day).
  {
    launchpad::LaunchpadTask input = MakeValidTask();
    input.deadline =
        launchpad::DeadlineDate{.year = 2024, .month = 2, .day = 29};
    launchpad::LaunchpadTask output;
    ASSERT_TRUE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::LaunchpadTask>(
            input, output));
    ASSERT_TRUE(output.deadline.has_value());
    const auto* date = std::get_if<launchpad::DeadlineDate>(&*output.deadline);
    ASSERT_TRUE(date);
    EXPECT_EQ((launchpad::DeadlineDate{.year = 2024, .month = 2, .day = 29}),
              *date);
  }

  // Time deadline.
  {
    const base::Time expected_time =
        base::Time::UnixEpoch() + base::Seconds(1800000000);
    launchpad::LaunchpadTask input = MakeValidTask();
    input.deadline = expected_time;
    launchpad::LaunchpadTask output;
    ASSERT_TRUE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::LaunchpadTask>(
            input, output));
    ASSERT_TRUE(output.deadline.has_value());
    const auto* time = std::get_if<base::Time>(&*output.deadline);
    ASSERT_TRUE(time);
    EXPECT_EQ(expected_time, *time);
  }
}

TEST(LaunchpadTypesMojomTraitsTest, RejectsInvalidTaskDeadline) {
  for (const launchpad::DeadlineDate& bad_date : {
           launchpad::DeadlineDate{.year = 0, .month = 1, .day = 1},
           launchpad::DeadlineDate{.year = 10000, .month = 1, .day = 1},
           launchpad::DeadlineDate{.year = 2026, .month = 0, .day = 1},
           launchpad::DeadlineDate{.year = 2026, .month = 13, .day = 1},
           launchpad::DeadlineDate{.year = 2026, .month = 1, .day = 0},
           launchpad::DeadlineDate{.year = 2025, .month = 2, .day = 29},
           launchpad::DeadlineDate{.year = 2026, .month = 4, .day = 31},
       }) {
    launchpad::LaunchpadTask input = MakeValidTask();
    input.deadline = bad_date;
    launchpad::LaunchpadTask output;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::LaunchpadTask>(
            input, output));
  }

  for (base::Time bad_time :
       {base::Time(), base::Time() - base::Microseconds(1), base::Time::Min(),
        base::Time::Max()}) {
    launchpad::LaunchpadTask input = MakeValidTask();
    input.deadline = bad_time;
    launchpad::LaunchpadTask output;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<launchpad::mojom::LaunchpadTask>(
            input, output));
  }
}

}  // namespace

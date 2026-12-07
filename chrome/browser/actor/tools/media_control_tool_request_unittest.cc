// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/media_control_tool_request.h"

#include <optional>

#include "base/time/time.h"
#include "chrome/browser/actor/actor_surface_impl.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/common/actor.mojom.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/media_session.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

TEST(MediaControlToolRequestTest, CreateToolRejectsUnsupportedSuspendType) {
  MockToolDelegate delegate;
  tabs::MockTabInterface mock_tab;
  ActorSurfaceImpl actor_surface(ActorSurfaceHandle::CreateForTesting(),
                                 mock_tab.GetHandle());

  for (auto suspend_type : {content::MediaSession::SuspendType::kSystem,
                            content::MediaSession::SuspendType::kUI}) {
    PlayMediaToolRequest play_request(actor_surface.GetHandle(), suspend_type);
    auto play_result = play_request.CreateTool(TaskId(1), delegate);
    EXPECT_NE(play_result.tool, nullptr);
    ASSERT_TRUE(play_result.result);
    EXPECT_EQ(play_result.result->code, mojom::ActionResultCode::kOk);

    PauseMediaToolRequest pause_request(actor_surface.GetHandle(),
                                        suspend_type);
    auto pause_result = pause_request.CreateTool(TaskId(1), delegate);
    EXPECT_NE(pause_result.tool, nullptr);
    ASSERT_TRUE(pause_result.result);
    EXPECT_EQ(pause_result.result->code, mojom::ActionResultCode::kOk);
  }

  PlayMediaToolRequest invalid_play(
      actor_surface.GetHandle(), content::MediaSession::SuspendType::kContent);
  auto invalid_play_result = invalid_play.CreateTool(TaskId(1), delegate);
  EXPECT_EQ(invalid_play_result.tool, nullptr);
  ASSERT_TRUE(invalid_play_result.result);
  EXPECT_EQ(invalid_play_result.result->code,
            mojom::ActionResultCode::kArgumentsInvalid);

  PauseMediaToolRequest invalid_pause(
      actor_surface.GetHandle(), content::MediaSession::SuspendType::kContent);
  auto invalid_pause_result = invalid_pause.CreateTool(TaskId(1), delegate);
  EXPECT_EQ(invalid_pause_result.tool, nullptr);
  ASSERT_TRUE(invalid_pause_result.result);
  EXPECT_EQ(invalid_pause_result.result->code,
            mojom::ActionResultCode::kArgumentsInvalid);
}

std::optional<int64_t> ParseMs(std::string_view timecode) {
  std::optional<base::TimeDelta> seek_time =
      SeekMediaToolRequest::FromTimecode(timecode);
  if (!seek_time) {
    return std::nullopt;
  }
  return seek_time->InMilliseconds();
}

TEST(SeekMediaToolRequestTest, FromTimecodeValid) {
  EXPECT_EQ(ParseMs("0"), 0);
  EXPECT_EQ(ParseMs("30"), 30'000);
  EXPECT_EQ(ParseMs("90"), 90'000);
  EXPECT_EQ(ParseMs("1:45"), 105'000);
  EXPECT_EQ(ParseMs("90:00"), 5'400'000);
  EXPECT_EQ(ParseMs("1:02:15"), 3'735'000);
  EXPECT_EQ(ParseMs("0:00:59"), 59'000);
  EXPECT_EQ(ParseMs(" 1 : 02 "), 62'000);
}

TEST(SeekMediaToolRequestTest, FromTimecodeInvalid) {
  // Malformed.
  EXPECT_EQ(ParseMs(""), std::nullopt);
  EXPECT_EQ(ParseMs("abc"), std::nullopt);
  EXPECT_EQ(ParseMs("1.5"), std::nullopt);
  EXPECT_EQ(ParseMs("1:2:3:4"), std::nullopt);
  // Empty fields.
  EXPECT_EQ(ParseMs(":30"), std::nullopt);
  EXPECT_EQ(ParseMs("1:"), std::nullopt);
  EXPECT_EQ(ParseMs("1::30"), std::nullopt);
  // Out-of-range minutes/seconds.
  EXPECT_EQ(ParseMs("1:60"), std::nullopt);
  EXPECT_EQ(ParseMs("1:60:00"), std::nullopt);
  EXPECT_EQ(ParseMs("1:00:60"), std::nullopt);
  // Negative values.
  EXPECT_EQ(ParseMs("-1"), std::nullopt);
  EXPECT_EQ(ParseMs("-1:30"), std::nullopt);
  EXPECT_EQ(ParseMs("1:-1"), std::nullopt);
  EXPECT_EQ(ParseMs("-1:00:00"), std::nullopt);
}

}  // namespace
}  // namespace actor

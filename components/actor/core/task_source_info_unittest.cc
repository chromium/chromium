// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/actor/core/task_source_info.h"

#include <optional>

#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

TEST(TaskSourceInfoTest, ClientOnlyConstructorSetsClient) {
  TaskSourceInfo source_info(TaskSourceInfo::Client::kGlic);

  EXPECT_EQ(source_info.type, TaskSourceInfo::Client::kGlic);
}

TEST(TaskSourceInfoTest, ClientOnlyConstructorLeavesConversationUnset) {
  TaskSourceInfo source_info(TaskSourceInfo::Client::kGlic);

  EXPECT_FALSE(source_info.conversation.has_value());
}

TEST(TaskSourceInfoTest, ConversationConstructorSetsConversation) {
  TaskSourceInfo::Conversation conversation{
      TaskSourceInfo::Conversation::Provider::kGemini, "conv-123"};
  TaskSourceInfo source_info(TaskSourceInfo::Client::kGlic, conversation);

  EXPECT_EQ(source_info.conversation, conversation);
}

TEST(TaskSourceInfoTest, GetConversationIdReturnsIdWhenSet) {
  TaskSourceInfo source_info(
      TaskSourceInfo::Client::kGlic,
      TaskSourceInfo::Conversation{
          TaskSourceInfo::Conversation::Provider::kGemini, "conv-123"});

  EXPECT_EQ(GetConversationId(source_info), "conv-123");
}

TEST(TaskSourceInfoTest, GetConversationIdReturnsNulloptWhenUnset) {
  TaskSourceInfo source_info(TaskSourceInfo::Client::kGlic);

  EXPECT_EQ(GetConversationId(source_info), std::nullopt);
}

TEST(TaskSourceInfoTest, GetConversationIdReturnsNulloptWhenEmpty) {
  TaskSourceInfo source_info(
      TaskSourceInfo::Client::kGlic,
      TaskSourceInfo::Conversation{
          TaskSourceInfo::Conversation::Provider::kGemini, "conv-123"});
  source_info.conversation->id.clear();

  EXPECT_EQ(GetConversationId(source_info), std::nullopt);
}

}  // namespace
}  // namespace actor

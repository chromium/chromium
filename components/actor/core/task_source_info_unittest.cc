// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/actor/core/task_source_info.h"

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

}  // namespace
}  // namespace actor

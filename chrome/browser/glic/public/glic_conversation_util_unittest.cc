// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/glic_conversation_util.h"

#include <optional>

#include "components/actor/core/task_source_info.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {
namespace {

TEST(GlicConversationUtilTest, ReturnsIdForGlicGeminiConversation) {
  actor::TaskSourceInfo source_info(
      actor::TaskSourceInfo::Client::kGlic,
      actor::TaskSourceInfo::Conversation{
          actor::TaskSourceInfo::Conversation::Provider::kGemini, "c_Conv123"});

  EXPECT_EQ(GetGeminiConversationId(source_info), "c_Conv123");
}

TEST(GlicConversationUtilTest, ReturnsIdForBrowserActuatorGeminiConversation) {
  actor::TaskSourceInfo source_info(
      actor::TaskSourceInfo::Client::kBrowserActuator,
      actor::TaskSourceInfo::Conversation{
          actor::TaskSourceInfo::Conversation::Provider::kGemini, "c_Conv123"});

  EXPECT_EQ(GetGeminiConversationId(source_info), "c_Conv123");
}

TEST(GlicConversationUtilTest, ReturnsNulloptWhenConversationUnset) {
  actor::TaskSourceInfo source_info(actor::TaskSourceInfo::Client::kGlic);

  EXPECT_EQ(GetGeminiConversationId(source_info), std::nullopt);
}

TEST(GlicConversationUtilTest,
     ReturnsNulloptForOtherClientWithoutConversation) {
  actor::TaskSourceInfo source_info(
      actor::TaskSourceInfo::Client::kExperimentalActor);

  EXPECT_EQ(GetGeminiConversationId(source_info), std::nullopt);
}

TEST(GlicConversationUtilTest, ReturnsNulloptWhenConversationIdEmpty) {
  actor::TaskSourceInfo source_info(
      actor::TaskSourceInfo::Client::kGlic,
      actor::TaskSourceInfo::Conversation{
          actor::TaskSourceInfo::Conversation::Provider::kGemini, "c_Conv123"});
  source_info.conversation->id.clear();

  EXPECT_EQ(GetGeminiConversationId(source_info), std::nullopt);
}

}  // namespace
}  // namespace glic

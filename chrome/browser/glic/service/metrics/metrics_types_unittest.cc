// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/metrics/metrics_types.h"

#include "chrome/browser/glic/host/glic.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {
namespace {

TEST(MetricsTypesTest, GetInvocationSourceString) {
  EXPECT_EQ("ExperimentalTriggering",
            GetInvocationSourceString(
                mojom::InvocationSource::kExperimentalTriggering));
  EXPECT_EQ("UniversalCart",
            GetInvocationSourceString(mojom::InvocationSource::kUniversalCart));
  EXPECT_EQ("PasswordChange", GetInvocationSourceString(
                                  mojom::InvocationSource::kPasswordChange));
  EXPECT_EQ(
      "DaisyChainOnNewTab",
      GetInvocationSourceString(mojom::InvocationSource::kDaisyChainOnNewTab));
  EXPECT_EQ("DaisyChainOnFollowLink",
            GetInvocationSourceString(
                mojom::InvocationSource::kDaisyChainOnFollowLink));
  EXPECT_EQ(
      "ConversationSwitch",
      GetInvocationSourceString(mojom::InvocationSource::kConversationSwitch));
  EXPECT_EQ(
      "DetachAttachButton",
      GetInvocationSourceString(mojom::InvocationSource::kDetachAttachButton));
  EXPECT_EQ("TabRestore",
            GetInvocationSourceString(mojom::InvocationSource::kTabRestore));
  EXPECT_EQ("ReshowInactive", GetInvocationSourceString(
                                  mojom::InvocationSource::kReshowInactive));
  EXPECT_EQ(
      "ContextHubTopics",
      GetInvocationSourceString(mojom::InvocationSource::kContextHubTopics));
  EXPECT_EQ(
      "ContextHubAutoTodos",
      GetInvocationSourceString(mojom::InvocationSource::kContextHubAutoTodos));
  EXPECT_EQ("WebContentsContextMenuLink",
            GetInvocationSourceString(
                mojom::InvocationSource::kWebContentsContextMenuLink));
  EXPECT_EQ("WebContentsContextMenuPage",
            GetInvocationSourceString(
                mojom::InvocationSource::kWebContentsContextMenuPage));
  EXPECT_EQ("WebContentsContextMenuTextSelection",
            GetInvocationSourceString(
                mojom::InvocationSource::kWebContentsContextMenuTextSelection));
  EXPECT_EQ("ActorTool",
            GetInvocationSourceString(mojom::InvocationSource::kActorTool));
  EXPECT_EQ(
      "ActivityListBubble",
      GetInvocationSourceString(mojom::InvocationSource::kActivityListBubble));
  EXPECT_EQ(
      "HistoryPageCriticalActionChatLinkout",
      GetInvocationSourceString(
          mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  EXPECT_EQ("ContextHubRecordReplay",
            GetInvocationSourceString(
                mojom::InvocationSource::kContextHubRecordReplay));
  EXPECT_EQ(
      "ActorTaskTabAdded",
      GetInvocationSourceString(mojom::InvocationSource::kActorTaskTabAdded));
}

TEST(MetricsTypesTest, GetResponseSegmentation) {
  // Attached Text
  EXPECT_EQ(ResponseSegmentation::kExperimentalTriggeringAttachedText,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kText,
                mojom::InvocationSource::kExperimentalTriggering));

  // Attached Audio
  EXPECT_EQ(ResponseSegmentation::kExperimentalTriggeringAttachedAudio,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kAudio,
                mojom::InvocationSource::kExperimentalTriggering));

  // Detached Text
  EXPECT_EQ(ResponseSegmentation::kExperimentalTriggeringDetachedText,
            GetResponseSegmentation(
                /*attached=*/false, mojom::WebClientMode::kText,
                mojom::InvocationSource::kExperimentalTriggering));

  // Detached Audio
  EXPECT_EQ(ResponseSegmentation::kExperimentalTriggeringDetachedAudio,
            GetResponseSegmentation(
                /*attached=*/false, mojom::WebClientMode::kAudio,
                mojom::InvocationSource::kExperimentalTriggering));

  // PasswordChange Attached Text
  EXPECT_EQ(ResponseSegmentation::kPasswordChangeAttachedText,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kText,
                mojom::InvocationSource::kPasswordChange));

  // PasswordChange Attached Audio
  EXPECT_EQ(ResponseSegmentation::kPasswordChangeAttachedAudio,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kAudio,
                mojom::InvocationSource::kPasswordChange));

  // PasswordChange Detached Text
  EXPECT_EQ(ResponseSegmentation::kPasswordChangeDetachedText,
            GetResponseSegmentation(
                /*attached=*/false, mojom::WebClientMode::kText,
                mojom::InvocationSource::kPasswordChange));

  // PasswordChange Detached Audio
  EXPECT_EQ(ResponseSegmentation::kPasswordChangeDetachedAudio,
            GetResponseSegmentation(
                /*attached=*/false, mojom::WebClientMode::kAudio,
                mojom::InvocationSource::kPasswordChange));

  // DaisyChainOnNewTab Attached Text
  EXPECT_EQ(ResponseSegmentation::kDaisyChainOnNewTabAttachedText,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kText,
                mojom::InvocationSource::kDaisyChainOnNewTab));

  // DaisyChainOnFollowLink Detached Audio
  EXPECT_EQ(ResponseSegmentation::kDaisyChainOnFollowLinkDetachedAudio,
            GetResponseSegmentation(
                /*attached=*/false, mojom::WebClientMode::kAudio,
                mojom::InvocationSource::kDaisyChainOnFollowLink));

  // ConversationSwitch Detached Audio
  EXPECT_EQ(ResponseSegmentation::kConversationSwitchDetachedAudio,
            GetResponseSegmentation(
                /*attached=*/false, mojom::WebClientMode::kAudio,
                mojom::InvocationSource::kConversationSwitch));

  // DetachAttachButton Attached Audio
  EXPECT_EQ(ResponseSegmentation::kDetachAttachButtonAttachedAudio,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kAudio,
                mojom::InvocationSource::kDetachAttachButton));

  // TabRestore Detached Text
  EXPECT_EQ(ResponseSegmentation::kTabRestoreDetachedText,
            GetResponseSegmentation(
                /*attached=*/false, mojom::WebClientMode::kText,
                mojom::InvocationSource::kTabRestore));

  // ReshowInactive Attached Text
  EXPECT_EQ(ResponseSegmentation::kReshowInactiveAttachedText,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kText,
                mojom::InvocationSource::kReshowInactive));

  // ContextHubTopics Attached Text
  EXPECT_EQ(ResponseSegmentation::kContextHubTopicsAttachedText,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kText,
                mojom::InvocationSource::kContextHubTopics));

  // ContextHubAutoTodos Attached Text
  EXPECT_EQ(ResponseSegmentation::kContextHubAutoTodosAttachedText,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kText,
                mojom::InvocationSource::kContextHubAutoTodos));

  // WebContentsContextMenuLink Attached Text
  EXPECT_EQ(ResponseSegmentation::kWebContentsContextMenuLinkAttachedText,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kText,
                mojom::InvocationSource::kWebContentsContextMenuLink));

  // WebContentsContextMenuPage Detached Audio
  EXPECT_EQ(ResponseSegmentation::kWebContentsContextMenuPageDetachedAudio,
            GetResponseSegmentation(
                /*attached=*/false, mojom::WebClientMode::kAudio,
                mojom::InvocationSource::kWebContentsContextMenuPage));

  // WebContentsContextMenuTextSelection Attached Text
  EXPECT_EQ(
      ResponseSegmentation::kWebContentsContextMenuTextSelectionAttachedText,
      GetResponseSegmentation(
          /*attached=*/true, mojom::WebClientMode::kText,
          mojom::InvocationSource::kWebContentsContextMenuTextSelection));

  // ActorTool Attached Text
  EXPECT_EQ(ResponseSegmentation::kActorToolAttachedText,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kText,
                mojom::InvocationSource::kActorTool));

  // ActivityListBubble Attached Text
  EXPECT_EQ(ResponseSegmentation::kActivityListBubbleAttachedText,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kText,
                mojom::InvocationSource::kActivityListBubble));

  // ActivityListBubble Attached Audio
  EXPECT_EQ(ResponseSegmentation::kActivityListBubbleAttachedAudio,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kAudio,
                mojom::InvocationSource::kActivityListBubble));

  // ActivityListBubble Detached Text
  EXPECT_EQ(ResponseSegmentation::kActivityListBubbleDetachedText,
            GetResponseSegmentation(
                /*attached=*/false, mojom::WebClientMode::kText,
                mojom::InvocationSource::kActivityListBubble));

  // ActivityListBubble Detached Audio
  EXPECT_EQ(ResponseSegmentation::kActivityListBubbleDetachedAudio,
            GetResponseSegmentation(
                /*attached=*/false, mojom::WebClientMode::kAudio,
                mojom::InvocationSource::kActivityListBubble));

  // HistoryPageCriticalActionChatLinkout Attached Text
  EXPECT_EQ(
      ResponseSegmentation::kHistoryPageCriticalActionChatLinkoutAttachedText,
      GetResponseSegmentation(
          /*attached=*/true, mojom::WebClientMode::kText,
          mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));

  // HistoryPageCriticalActionChatLinkout Attached Audio
  EXPECT_EQ(
      ResponseSegmentation::kHistoryPageCriticalActionChatLinkoutAttachedAudio,
      GetResponseSegmentation(
          /*attached=*/true, mojom::WebClientMode::kAudio,
          mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));

  // HistoryPageCriticalActionChatLinkout Detached Text
  EXPECT_EQ(
      ResponseSegmentation::kHistoryPageCriticalActionChatLinkoutDetachedText,
      GetResponseSegmentation(
          /*attached=*/false, mojom::WebClientMode::kText,
          mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));

  // HistoryPageCriticalActionChatLinkout Detached Audio
  EXPECT_EQ(
      ResponseSegmentation::kHistoryPageCriticalActionChatLinkoutDetachedAudio,
      GetResponseSegmentation(
          /*attached=*/false, mojom::WebClientMode::kAudio,
          mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));

  // ContextHubRecordReplay Attached Text
  EXPECT_EQ(ResponseSegmentation::kContextHubRecordReplayAttachedText,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kText,
                mojom::InvocationSource::kContextHubRecordReplay));

  // ContextHubRecordReplay Attached Audio
  EXPECT_EQ(ResponseSegmentation::kContextHubRecordReplayAttachedAudio,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kAudio,
                mojom::InvocationSource::kContextHubRecordReplay));

  // ContextHubRecordReplay Detached Text
  EXPECT_EQ(ResponseSegmentation::kContextHubRecordReplayDetachedText,
            GetResponseSegmentation(
                /*attached=*/false, mojom::WebClientMode::kText,
                mojom::InvocationSource::kContextHubRecordReplay));

  // ContextHubRecordReplay Detached Audio
  EXPECT_EQ(ResponseSegmentation::kContextHubRecordReplayDetachedAudio,
            GetResponseSegmentation(
                /*attached=*/false, mojom::WebClientMode::kAudio,
                mojom::InvocationSource::kContextHubRecordReplay));

  EXPECT_EQ(ResponseSegmentation::kActorTaskTabAddedAttachedText,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kText,
                mojom::InvocationSource::kActorTaskTabAdded));
  EXPECT_EQ(ResponseSegmentation::kActorTaskTabAddedAttachedAudio,
            GetResponseSegmentation(
                /*attached=*/true, mojom::WebClientMode::kAudio,
                mojom::InvocationSource::kActorTaskTabAdded));
  EXPECT_EQ(ResponseSegmentation::kActorTaskTabAddedDetachedText,
            GetResponseSegmentation(
                /*attached=*/false, mojom::WebClientMode::kText,
                mojom::InvocationSource::kActorTaskTabAdded));
  EXPECT_EQ(ResponseSegmentation::kActorTaskTabAddedDetachedAudio,
            GetResponseSegmentation(
                /*attached=*/false, mojom::WebClientMode::kAudio,
                mojom::InvocationSource::kActorTaskTabAdded));
}

}  // namespace
}  // namespace glic

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/metrics/metrics_types.h"

#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"

namespace glic {

std::string GetDaisyChainSourceString(DaisyChainSource source) {
  switch (source) {
    case DaisyChainSource::kGlicContents:
      return "GlicContents";
    case DaisyChainSource::kTabContents:
      return "TabContents";
    case DaisyChainSource::kActorAddTab:
      return "ActorAddTab";
    case DaisyChainSource::kNewTab:
      return "NewTab";
    case DaisyChainSource::kWebHandoff:
      return "WebHandoff";
    case DaisyChainSource::kAutoOpenPdf:
      return "AutoOpenPdf";
    case DaisyChainSource::kLastActiveInstance:
      return "LastActiveInstance";
    case DaisyChainSource::kBookmark:
      return "Bookmark";
    case DaisyChainSource::kUnknown:
      return "Unknown";
  }
}

ResponseSegmentation GetResponseSegmentation(bool attached,
                                             mojom::WebClientMode mode,
                                             mojom::InvocationSource source) {
  if (mode == mojom::WebClientMode::kUnknown) {
    return ResponseSegmentation::kUnknown;
  }

  ModeOffset modeOffset;
  if (mode == mojom::WebClientMode::kText && attached) {
    modeOffset = ModeOffset::kTextAttached;
  } else if (mode == mojom::WebClientMode::kAudio && attached) {
    modeOffset = ModeOffset::kAudioAttached;
  } else if (mode == mojom::WebClientMode::kText && !attached) {
    modeOffset = ModeOffset::kTextDetached;
  } else {
    modeOffset = ModeOffset::kAudioDetached;
  }

  int baseIndex =
      static_cast<int>(source) * (static_cast<int>(ModeOffset::kMaxValue));
  int offset = static_cast<int>(modeOffset);

  return static_cast<ResponseSegmentation>(baseIndex + offset);
}

std::string GetInvocationSourceString(mojom::InvocationSource source) {
  switch (source) {
    case mojom::InvocationSource::kActorTaskIcon:
      return "ActorTaskIcon";
    case mojom::InvocationSource::kAfterSignIn:
      return "AfterSignIn";
    case mojom::InvocationSource::kAnchoredContextualCue:
      return "AnchoredContextualCue";
    case mojom::InvocationSource::kAutoOpenedByContextualCue:
      return "AutoOpenedByContextualCue";
    case mojom::InvocationSource::kAutoOpenedForPdf:
      return "AutoOpenedForPdf";
    case mojom::InvocationSource::kCaptureRegionHotkey:
      return "CaptureRegionHotkey";
    case mojom::InvocationSource::kFre:
      return "Fre";
    case mojom::InvocationSource::kHandoffButton:
      return "HandoffButton";
    case mojom::InvocationSource::kIph:
      return "Iph";
    case mojom::InvocationSource::kNavigationCapture:
      return "NavigationCapture";
    case mojom::InvocationSource::kNudge:
      return "Nudge";
    case mojom::InvocationSource::kOsButton:
      return "OsButton";
    case mojom::InvocationSource::kOsButtonMenu:
      return "OsButtonMenu";
    case mojom::InvocationSource::kOsHotkey:
      return "OsHotkey";
    case mojom::InvocationSource::kPasswordChange:
      return "PasswordChange";
    case mojom::InvocationSource::kPdfSummarizeButton:
      return "PdfSummarizeButton";
    case mojom::InvocationSource::kProfilePicker:
      return "ProfilePicker";
    case mojom::InvocationSource::kSharedImage:
      return "SharedImage";
    case mojom::InvocationSource::kSharedTab:
      return "SharedTab";
    case mojom::InvocationSource::kSkills:
      return "Skills";
    case mojom::InvocationSource::kTextSelectionNudge:
      return "TextSelectionNudge";
    case mojom::InvocationSource::kTextSelectionWidget:
      return "TextSelectionWidget";
    case mojom::InvocationSource::kThreeDotsMenu:
      return "ThreeDotsMenu";
    case mojom::InvocationSource::kTopChromeButton:
      return "TopChromeButton";
    case mojom::InvocationSource::kUniversalCart:
      return "UniversalCart";
    case mojom::InvocationSource::kExperimentalTriggering:
      return "ExperimentalTriggering";
    case mojom::InvocationSource::kIndigoPageAction:
      return "IndigoPageAction";
    case mojom::InvocationSource::kWebDragDrop:
      return "WebDragDrop";
    case mojom::InvocationSource::kUnsupported:
      return "Unsupported";
    case mojom::InvocationSource::kWebContentsContextMenu:
      return "WebContentsContextMenu";
    case mojom::InvocationSource::kWhatsNew:
      return "WhatsNew";
    case mojom::InvocationSource::kAutofill:
      return "Autofill";
    case mojom::InvocationSource::kToolbarButton:
      return "ToolbarButton";
    case mojom::InvocationSource::kZeroStateAutoSummarize:
      return "ZeroStateAutoSummarize";
    case mojom::InvocationSource::kPromotionPage:
      return "PromotionPage";
    case mojom::InvocationSource::kDaisyChainOnNewTab:
      return "DaisyChainOnNewTab";
    case mojom::InvocationSource::kDaisyChainOnFollowLink:
      return "DaisyChainOnFollowLink";
    case mojom::InvocationSource::kConversationSwitch:
      return "ConversationSwitch";
    case mojom::InvocationSource::kDetachAttachButton:
      return "DetachAttachButton";
    case mojom::InvocationSource::kTabRestore:
      return "TabRestore";
    case mojom::InvocationSource::kReshowInactive:
      return "ReshowInactive";
    case mojom::InvocationSource::kTabContextMenu:
      return "TabContextMenu";
    case mojom::InvocationSource::kWebContinuity:
      return "WebContinuity";
    case mojom::InvocationSource::kHistoryPageChatLinkout:
      return "HistoryPageChatLinkout";
    case mojom::InvocationSource::kContextHubTopics:
      return "ContextHubTopics";
    case mojom::InvocationSource::kContextHubAutoTodos:
      return "ContextHubAutoTodos";
    case mojom::InvocationSource::kWebContentsContextMenuLink:
      return "WebContentsContextMenuLink";
    case mojom::InvocationSource::kWebContentsContextMenuPage:
      return "WebContentsContextMenuPage";
    case mojom::InvocationSource::kWebContentsContextMenuTextSelection:
      return "WebContentsContextMenuTextSelection";
    case mojom::InvocationSource::kActorTool:
      return "ActorTool";
    case mojom::InvocationSource::kActivityListBubble:
      return "ActivityListBubble";
    case mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout:
      return "HistoryPageCriticalActionChatLinkout";
    case mojom::InvocationSource::kContextHubRecordReplay:
      return "ContextHubRecordReplay";
    case mojom::InvocationSource::kActorTaskTabAdded:
      return "ActorTaskTabAdded";
  }
}

std::string_view GetEmbedderTypeString(EmbedderType type) {
  switch (type) {
    case EmbedderType::kSidePanel:
      return "SidePanel";
    case EmbedderType::kFloaty:
      return "Floaty";
    case EmbedderType::kTab:
      return "Tab";
    case EmbedderType::kUnknown:
      return "Unknown";
  }
}

ukm::SourceId GetUkmSourceIdForTab(tabs::TabInterface* tab) {
  if (!tab) {
    return ukm::NoURLSourceId();
  }
  content::WebContents* contents = tab->GetContents();
  if (!contents || !contents->GetPrimaryMainFrame()) {
    return ukm::NoURLSourceId();
  }
  return contents->GetPrimaryMainFrame()->GetPageUkmSourceId();
}

void RecordOptInShown(OptInFlow flow) {
  base::RecordAction(base::UserMetricsAction("Glic.Fre.Shown"));
  // Justification: Shared across Glic FRE (consumer and GEiC) and experimental
  // triggering opt-in flows.
  base::UmaHistogramEnumeration("Glic.Fre.Shown.FlowSource", flow);
}

void RecordOptInImpression(OptInFlow flow) {
  base::RecordAction(
      base::UserMetricsAction("Glic.Onboarding.OptInImpression"));
  // Justification: Shared across Glic FRE (consumer and GEiC) and experimental
  // triggering opt-in flows.
  base::UmaHistogramEnumeration("Glic.Onboarding.OptInImpression.FlowSource",
                                flow);
}

void RecordOptInAccepted(OptInFlow flow) {
  base::RecordAction(base::UserMetricsAction("Glic.Onboarding.OptInAccept"));
  // Justification: Shared across Glic FRE (consumer and GEiC) and experimental
  // triggering opt-in flows.
  base::UmaHistogramEnumeration("Glic.Fre.Accept.FlowSource", flow);
}

void RecordOptInDismissed(OptInFlow flow) {
  base::RecordAction(base::UserMetricsAction("Glic.Fre.Dismissed"));
  // Justification: Shared across Glic FRE (consumer and GEiC) and experimental
  // triggering opt-in flows.
  base::UmaHistogramEnumeration("Glic.Fre.Dismissed.FlowSource", flow);
}

void RecordOptInRejected(OptInFlow flow) {
  base::RecordAction(base::UserMetricsAction("Glic.Fre.NoThanks"));
  // Justification: Shared across Glic FRE (consumer and GEiC) and experimental
  // triggering opt-in flows.
  base::UmaHistogramEnumeration("Glic.Fre.NoThanks.FlowSource", flow);
}

}  // namespace glic

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_script_tool_rejection_handler.h"

#include <algorithm>
#include <compare>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/unguessable_token.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/profiles/profile.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/document_user_data.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-shared.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/script_tools/script_tool_utils.h"
#include "third_party/blink/public/mojom/devtools/inspector_issue.mojom.h"

namespace glic {
namespace {

// Bounds on untrusted IPC inputs from the remote-web Glic guest renderer.
constexpr size_t kMaxEntriesPerCall = 32;
constexpr size_t kMaxToolNamesPerDocument = 64;
constexpr size_t kMaxRecordedRejectionsPerDocument = 16;

struct ScriptToolRejectionKey {
  blink::mojom::WebMCPToolRejectionReason reason =
      blink::mojom::WebMCPToolRejectionReason::kUnspecified;
  std::vector<std::string> sorted_tool_names;

  friend auto operator<=>(const ScriptToolRejectionKey&,
                          const ScriptToolRejectionKey&) = default;
};

ScriptToolRejectionKey MakeScriptToolRejectionKey(
    blink::mojom::WebMCPToolRejectionReason reason,
    base::span<const std::string> tool_names) {
  std::vector<std::string> sorted_names(tool_names.begin(), tool_names.end());
  std::ranges::sort(sorted_names);
  return {.reason = reason, .sorted_tool_names = std::move(sorted_names)};
}

// Tracks script tool rejections already surfaced for a document so repeated
// turns do not flood browser-side DevTools issue storage.
class ScriptToolRejectionDocumentData
    : public content::DocumentUserData<ScriptToolRejectionDocumentData> {
 public:
  ~ScriptToolRejectionDocumentData() override = default;

  bool TryRecord(ScriptToolRejectionKey key) {
    if (recorded_rejections_.size() >= kMaxRecordedRejectionsPerDocument) {
      return false;
    }
    return recorded_rejections_.insert(std::move(key)).second;
  }

 private:
  explicit ScriptToolRejectionDocumentData(content::RenderFrameHost* rfh)
      : DocumentUserData<ScriptToolRejectionDocumentData>(rfh) {}

  friend content::DocumentUserData<ScriptToolRejectionDocumentData>;
  DOCUMENT_USER_DATA_KEY_DECL();

  base::flat_set<ScriptToolRejectionKey> recorded_rejections_;
};

DOCUMENT_USER_DATA_KEY_IMPL(ScriptToolRejectionDocumentData);

blink::mojom::WebMCPToolRejectionReason ToInspectorIssueReason(
    mojom::ScriptToolRejectionReason reason) {
  switch (reason) {
    case mojom::ScriptToolRejectionReason::kUnspecified:
      return blink::mojom::WebMCPToolRejectionReason::kUnspecified;
    case mojom::ScriptToolRejectionReason::kSecurity:
      return blink::mojom::WebMCPToolRejectionReason::kSecurity;
    case mojom::ScriptToolRejectionReason::kQuality:
      return blink::mojom::WebMCPToolRejectionReason::kQuality;
    case mojom::ScriptToolRejectionReason::kThrottling:
      return blink::mojom::WebMCPToolRejectionReason::kThrottling;
    case mojom::ScriptToolRejectionReason::kScanPending:
      return blink::mojom::WebMCPToolRejectionReason::kScanPending;
  }
}

std::vector<std::string> SanitizeScriptToolNames(
    base::span<const std::string> raw_tool_names) {
  std::vector<std::string> names;
  const base::span<const std::string> bounded_names = raw_tool_names.first(
      std::min(raw_tool_names.size(), kMaxToolNamesPerDocument * 4));
  names.reserve(std::min(bounded_names.size(), kMaxToolNamesPerDocument));
  for (const std::string& raw_name : bounded_names) {
    if (!blink::IsValidScriptToolName(raw_name)) {
      continue;
    }
    if (std::ranges::contains(names, raw_name)) {
      continue;
    }
    names.push_back(raw_name);
    if (names.size() >= kMaxToolNamesPerDocument) {
      break;
    }
  }
  return names;
}

void SurfaceScriptToolRejection(content::RenderFrameHost& target_rfh,
                                blink::mojom::WebMCPToolRejectionReason reason,
                                std::vector<std::string> tool_names) {
  auto details = blink::mojom::InspectorIssueDetails::New();
  details->web_mcp_tool_rejection_issue_details =
      blink::mojom::WebMCPToolRejectionIssueDetails::New(reason,
                                                         std::move(tool_names));
  target_rfh.ReportInspectorIssue(blink::mojom::InspectorIssueInfo::New(
      blink::mojom::InspectorIssueCode::kWebMCPToolRejectionIssue,
      std::move(details)));
}

}  // namespace

void ReportScriptToolRejections(
    const Profile& profile,
    base::span<const mojom::ScriptToolRejectionPtr> rejections) {
  if (!base::FeatureList::IsEnabled(blink::features::kWebMCP) ||
      !base::FeatureList::IsEnabled(
          features::kGlicReportScriptToolRejections)) {
    return;
  }
  size_t processed_documents = 0;
  for (const mojom::ScriptToolRejectionPtr& rejection :
       rejections.first(std::min(rejections.size(), kMaxEntriesPerCall))) {
    CHECK(rejection);
    const blink::mojom::WebMCPToolRejectionReason issue_reason =
        ToInspectorIssueReason(rejection->reason);
    for (const mojom::ScriptToolRejectionDocumentPtr& doc :
         rejection->documents) {
      if (processed_documents >= kMaxEntriesPerCall) {
        return;
      }
      ++processed_documents;
      CHECK(doc);
      if (!doc->tab_id.has_value()) {
        continue;
      }
      tabs::TabInterface* tab = tabs::TabHandle(*doc->tab_id).Get();
      if (!tab) {
        continue;
      }
      content::WebContents* contents = tab->GetContents();
      if (!contents || contents->GetBrowserContext() != &profile) {
        continue;
      }
      content::RenderFrameHost* target_rfh =
          optimization_guide::GetRenderFrameForDocumentIdentifier(
              *contents, doc->document_id.ToString());
      // Restrict to live frames in `contents`'s primary page (excluding fenced
      // frames and inner WebContents) with `Permissions-Policy: tools` enabled.
      if (!target_rfh ||
          target_rfh->GetMainFrame() != contents->GetPrimaryMainFrame() ||
          !target_rfh->IsRenderFrameLive() ||
          !target_rfh->IsFeatureEnabled(
              network::mojom::PermissionsPolicyFeature::kTools)) {
        continue;
      }
      std::vector<std::string> tool_names =
          SanitizeScriptToolNames(doc->tool_names);
      if (tool_names.empty()) {
        continue;
      }
      if (!ScriptToolRejectionDocumentData::GetOrCreateForCurrentDocument(
               target_rfh)
               ->TryRecord(
                   MakeScriptToolRejectionKey(issue_reason, tool_names))) {
        continue;
      }
      SurfaceScriptToolRejection(*target_rfh, issue_reason,
                                 std::move(tool_names));
    }
  }
}

}  // namespace glic

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SELECTION_SUGGESTION_SERVICE_H_
#define CHROME_BROWSER_SELECTION_SUGGESTION_SERVICE_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/selection/feedback_zip_builder.h"
#include "chrome/browser/selection/mojom/action.mojom-shared.h"
#include "chrome/browser/selection/page_context.h"
#include "chrome/browser/selection/suggestion.h"
#include "chrome/browser/selection/suggestion_tool.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class GoogleGroupsManager;
class SkBitmap;

namespace content {
class WebContents;
}

namespace optimization_guide {
class ModelQualityLogEntry;
struct OptimizationGuideModelExecutionResult;
class RemoteModelExecutor;
namespace proto {
class SmartSelectionSuggestionsRequest;
}  // namespace proto
}  // namespace optimization_guide

namespace tabs {
class TabInterface;
}

namespace selection {

// Callback signature for suggestions retrieval.
using SuggestionsCallback = base::OnceCallback<void(
    std::vector<std::unique_ptr<Suggestion>> suggestions,
    FeedbackZipBuilder feedback_zip_builder)>;

struct EncodedImage {
  // Encodes `image` as PNG or JPEG.
  static std::optional<EncodedImage> Create(const SkBitmap& image);

  std::vector<uint8_t> bytes;
  std::string mime_type;
};

// TabFeature associated service for requesting zero-state or context-aware
// selection suggestions from registered feature tools.
class SuggestionService {
 public:
  DECLARE_USER_DATA(SuggestionService);

  SuggestionService(
      tabs::TabInterface* tab,
      optimization_guide::RemoteModelExecutor* remote_model_executor,
      const GoogleGroupsManager* google_groups_manager);
  virtual ~SuggestionService();

  SuggestionService(const SuggestionService&) = delete;
  SuggestionService& operator=(const SuggestionService&) = delete;

  static SuggestionService* From(tabs::TabInterface* tab);
  static SuggestionService* FromTabWebContents(
      content::WebContents* tab_web_contents);

  // Registers `tool`. There must not be a tool with the same `ToolId` already
  // registered.
  void RegisterTool(SuggestionTool* tool);
  void UnregisterTool(SuggestionTool* tool);

  // Updates the screen content (screenshot and APC) for the active tab.
  void UpdateScreenContent(
      const SkBitmap& screenshot,
      const optimization_guide::proto::AnnotatedPageContent& apc);

  // Requests zero-state or context-aware suggestions from registered tools
  // for the selection and page snapshot in `context`. `active_endpoint_id`
  // indicates which prompt endpoint is currently selected in the UI, if any.
  virtual void RequestSuggestions(
      PageContextWithSelection context,
      std::optional<mojom::PromptEndpointId> active_endpoint_id,
      SuggestionsCallback callback);

  // Prewarms the remote model executor (e.g. OAuth token) if server suggestions
  // and prewarming are enabled and the cooldown has passed.
  void MaybePrewarmServerRequest();

 private:
  // Returns whether `feature` is enabled for the profile, falling back to
  // `base::FeatureList::IsEnabled` if `google_groups_manager_` is null.
  bool IsFeatureGroupEnabled(const base::Feature& feature) const;

  // Returns whether `tab_` is currently eligible for page context sharing.
  // Fails closed if `PageContextEligibilityHelper` is missing or its status is
  // not `kEligible`.
  bool IsPageContextEligible() const;

  // Attaches `image` (if any) to `request` and sends it to MES.
  void SendServerSuggestionsRequest(
      PageContextWithSelection context,
      std::optional<mojom::PromptEndpointId> active_endpoint_id,
      SuggestionsCallback callback,
      base::TimeTicks request_start_time,
      optimization_guide::proto::SmartSelectionSuggestionsRequest request,
      std::optional<EncodedImage> image);

  // Processes the server response by calling tools to convert the response into
  // `Suggestion`s and calling the initial `callback` with them.
  void OnServerSuggestions(
      PageContextWithSelection context,
      std::optional<mojom::PromptEndpointId> active_endpoint_id,
      SuggestionsCallback callback,
      FeedbackZipBuilder feedback_zip_builder,
      base::TimeTicks request_start_time,
      base::TimeTicks mes_request_start_time,
      size_t num_image_bytes,
      size_t num_apc_bytes,
      optimization_guide::OptimizationGuideModelExecutionResult result,
      std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry);

  const raw_ref<tabs::TabInterface> tab_;
  const raw_ptr<optimization_guide::RemoteModelExecutor> remote_model_executor_;
  const raw_ptr<const GoogleGroupsManager> google_groups_manager_;
  base::flat_map<SuggestionTool::ToolId, raw_ptr<SuggestionTool>> tools_;

  // The timestamp of the last attempt to prewarm the auth token, used to
  // throttle prewarm requests.
  base::TimeTicks last_auth_prewarm_time_;

  ui::ScopedUnownedUserData<SuggestionService> scoped_unowned_user_data_;

  base::WeakPtrFactory<SuggestionService> weak_factory_{this};
};

}  // namespace selection

#endif  // CHROME_BROWSER_SELECTION_SUGGESTION_SERVICE_H_

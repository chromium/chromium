// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/contextual_search/input_state_model_routing.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/fixed_flat_map.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_overlay_mime_type.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/input_state.h"
#include "net/base/url_util.h"
#include "third_party/omnibox_proto/aim_eligibility_response.pb.h"
#include "third_party/omnibox_proto/tool_config.pb.h"
#include "third_party/omnibox_proto/url_param.pb.h"
#include "url/gurl.h"

namespace contextual_search {

namespace {

// TODO(crbug.com/579428915): Share the param constants and the config lookups
// below with `InputStateModel`.
constexpr char kUdmKey[] = "udm";
constexpr char kNemKey[] = "nem";
constexpr char kAimUdmValue[] = "50";

// Returns whether `params` select AIM: `udm=50` or any `nem`.
bool ParamsRouteToAim(const UrlParams& params) {
  if (params.contains(kNemKey)) {
    return true;
  }
  auto it = params.find(kUdmKey);
  return it != params.end() && it->second == kAimUdmValue;
}

// AIM needs `udm=50`, or `nem` instead of `udm`.
void AddAimParam(UrlParams& params) {
  if (params.contains(kNemKey)) {
    params.erase(kUdmKey);
  } else {
    params[kUdmKey] = kAimUdmValue;
  }
}

// Adds `to_merge` to `params`, replacing params with the same key.
void MergeParams(
    UrlParams& params,
    const google::protobuf::RepeatedPtrField<omnibox::UrlParam>& to_merge) {
  for (const auto& param : to_merge) {
    params[param.param_key()] = param.param_value();
  }
}

// Returns the config for `tool`, or null if there's none.
const omnibox::ToolConfig* FindToolConfig(const omnibox::InputState& state,
                                          omnibox::ToolKey tool) {
  auto it = std::ranges::find(state.tool_configs, tool,
                              &omnibox::ToolConfig::tool_key);
  return it != state.tool_configs.end() ? &*it : nullptr;
}

// Returns the config for `model`, or null if there's none.
const omnibox::ModelConfig* FindModelConfig(const omnibox::InputState& state,
                                            omnibox::ModelKey model) {
  auto it = std::ranges::find(state.model_configs, model,
                              &omnibox::ModelConfig::model_key);
  return it != state.model_configs.end() ? &*it : nullptr;
}

}  // namespace

FulfillmentDecision::FulfillmentDecision() = default;
FulfillmentDecision::FulfillmentDecision(const FulfillmentDecision&) = default;
FulfillmentDecision& FulfillmentDecision::operator=(
    const FulfillmentDecision&) = default;
FulfillmentDecision::FulfillmentDecision(FulfillmentDecision&&) noexcept =
    default;
FulfillmentDecision& FulfillmentDecision::operator=(
    FulfillmentDecision&&) noexcept = default;
FulfillmentDecision::~FulfillmentDecision() = default;

SrpEligibleAttachments EligibleAttachmentsForMode(SrpInputMode mode) {
  switch (mode) {
    case SrpInputMode::kNone:
      return {};
    case SrpInputMode::kSingleImage:
      return {.single_image = true};
    case SrpInputMode::kMultiImage:
      return {.single_image = true, .multi_image = true};
    case SrpInputMode::kAnyCombinationImagesFiles:
      return {.single_image = true, .multi_image = true, .files = true};
    case SrpInputMode::kAnyCombinationImagesFilesTabs:
      return {.single_image = true,
              .multi_image = true,
              .files = true,
              .tabs = true};
    case SrpInputMode::kAnyCombinationImagesFilesDrive:
      return {.single_image = true,
              .multi_image = true,
              .files = true,
              .drive = true};
    case SrpInputMode::kAnyCombinationAllTypes:
      return {.single_image = true,
              .multi_image = true,
              .files = true,
              .tabs = true,
              .drive = true};
  }
  NOTREACHED();
}

std::optional<SrpInputMode> ParseSrpInputMode(std::string_view name) {
  static constexpr auto kModes =
      base::MakeFixedFlatMap<std::string_view, SrpInputMode>({
          {"none", SrpInputMode::kNone},
          {"single_image", SrpInputMode::kSingleImage},
          {"multi_image", SrpInputMode::kMultiImage},
          {"any_combination_images_files",
           SrpInputMode::kAnyCombinationImagesFiles},
          {"any_combination_images_files_tabs",
           SrpInputMode::kAnyCombinationImagesFilesTabs},
          {"any_combination_images_files_drive",
           SrpInputMode::kAnyCombinationImagesFilesDrive},
          {"any_combination_all_types", SrpInputMode::kAnyCombinationAllTypes},
      });
  auto it = kModes.find(name);
  if (it == kModes.end()) {
    return std::nullopt;
  }
  return it->second;
}

SrpInputMode SrpInputModeFromFeatureParams() {
  return ParseSrpInputMode(omnibox::kDynamicAimFulfillmentSrpInputMode.Get())
      .value_or(SrpInputMode::kSingleImage);
}

std::optional<SrpInputMode> ServerSrpInputModeFromResponse(
    const omnibox::AimEligibilityResponse& response) {
  if (!response.has_srp_input_mode()) {
    return std::nullopt;
  }
  if (!omnibox::AimEligibilityResponse::SrpInputMode_IsValid(
          response.srp_input_mode())) {
    return SrpInputMode::kAnyCombinationAllTypes;
  }
  return static_cast<SrpInputMode>(response.srp_input_mode());
}

AttachmentCounts CountAttachments(const std::vector<FileInfo>& file_infos,
                                  size_t pending_tab_count) {
  AttachmentCounts counts;
  for (const auto& file_info : file_infos) {
    if (file_info.is_superceded) {
      continue;
    }
    // LINT.IfChange(CountAttachments)
    if (file_info.tab_url.has_value()) {
      ++counts.tabs;
    } else if (file_info.input_data &&
               file_info.input_data->drive_id.has_value()) {
      ++counts.drive;
    } else if (file_info.mime_type == lens::MimeType::kImage) {
      ++counts.images;
    } else {
      // Anything else counts as a file. If a kind needs an exception to SRP,
      // give it its own count in `AttachmentCounts`.
      ++counts.files;
    }
    // LINT.ThenChange(//components/contextual_search/input_state_model.cc:GetCurrentInputTypes)
  }
  counts.tabs += base::checked_cast<int>(pending_tab_count);
  return counts;
}

bool AttachmentsCanGoToSrp(const AttachmentCounts& attachments,
                           const SrpEligibleAttachments& eligible) {
  // Unpacks every kind, so adding one to `AttachmentCounts` breaks the build
  // until it's handled here.
  const auto [images, files, tabs, drive] = attachments;
  if (tabs > 0 && !eligible.tabs) {
    return false;
  }
  if (drive > 0 && !eligible.drive) {
    return false;
  }
  if (images == 0 && files == 0) {
    return true;
  }
  if (files > 0) {
    return eligible.files;
  }
  if (images > 1) {
    return eligible.multi_image;
  }
  return eligible.single_image;
}

FulfillmentDecision ComputeFulfillment(const omnibox::InputState& state,
                                       bool aim_mode_active,
                                       const AttachmentCounts& attachments,
                                       const SrpEligibleAttachments& eligible,
                                       bool has_valid_config) {
  const bool has_tool = state.active_tool != omnibox::kUnspecifiedToolKey;
  const omnibox::ToolConfig* tool_config =
      has_tool ? FindToolConfig(state, state.active_tool) : nullptr;
  UrlParams params;
  if (tool_config) {
    MergeParams(params, tool_config->aim_url_params());
  }

  // A tool goes by its params, or to AIM if it has no config.
  const bool tool_needs_aim =
      has_tool && (!tool_config || ParamsRouteToAim(params));
  const bool attachments_need_aim =
      !AttachmentsCanGoToSrp(attachments, eligible);

  FulfillmentDecision decision;
  decision.will_fulfill_in_aim =
      !has_valid_config ||
      // Whether AI Mode was activated by the current composition.
      aim_mode_active || tool_needs_aim || attachments_need_aim;
  if (!decision.will_fulfill_in_aim) {
    decision.url_params = std::move(params);
    return decision;
  }

  // Use the chosen model if it's still allowed, otherwise the default.
  decision.model =
      std::ranges::contains(state.allowed_models, state.active_model)
          ? state.active_model
          : state.GetDefaultModel();
  if (!tool_config || !tool_config->disable_active_model_selection()) {
    if (const omnibox::ModelConfig* model_config =
            FindModelConfig(state, decision.model)) {
      MergeParams(params, model_config->aim_url_params());
    }
  }
  AddAimParam(params);
  decision.url_params = std::move(params);
  return decision;
}

FulfillmentDecision ResolveSubmitFulfillment(
    const FulfillmentDecision& decision,
    UrlParams submit_params) {
  FulfillmentDecision resolved = decision;
  resolved.will_fulfill_in_aim =
      decision.will_fulfill_in_aim || ParamsRouteToAim(submit_params);
  for (const auto& [key, value] : decision.url_params) {
    submit_params[key] = value;
  }
  if (resolved.will_fulfill_in_aim) {
    AddAimParam(submit_params);
  }
  resolved.url_params = std::move(submit_params);
  return resolved;
}

bool UrlRoutesToAim(const GURL& url) {
  UrlParams params;
  for (const char* key : {kUdmKey, kNemKey}) {
    std::string value;
    if (net::GetValueForKeyInQuery(url, key, &value)) {
      params[key] = std::move(value);
    }
  }
  return ParamsRouteToAim(params);
}

}  // namespace contextual_search

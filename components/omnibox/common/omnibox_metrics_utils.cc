// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/common/omnibox_metrics_utils.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "third_party/omnibox_proto/model_mode.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"

namespace omnibox {

// LINT.IfChange(ToolMode)
std::string GetToolModeString(ToolKey mode) {
  switch (mode) {
    case omnibox::TOOL_MODE_UNSPECIFIED:
      return "Unspecified";
    case omnibox::TOOL_MODE_DEEP_SEARCH:
      return "DeepSearch";
    case omnibox::TOOL_MODE_CANVAS:
      return "Canvas";
    case omnibox::TOOL_MODE_GEMINI_PRO:
      return "GeminiPro";
    case omnibox::TOOL_MODE_IMAGE_GEN:
      return "ImageGen";
    case omnibox::TOOL_MODE_DEEP_BROWSE:
      return "DeepBrowse";
    case omnibox::TOOL_MODE_IMAGE_GEN_SELFIE:
      return "ImageGenSelfie";
    case omnibox::TOOL_MODE_IMAGE_GEN_UPLOAD:
      return "ImageGenUpload";
    case omnibox::TOOL_MODE_DISABLE_SUGGEST:
      return "DisableSuggest";
    case omnibox::TOOL_MODE_AIM:
      return "Aim";
    case omnibox::TOOL_MODE_AIM_GEN_PROMPT:
      return "AimGenPrompt";
    case omnibox::TOOL_MODE_AGENT_TASK:
      return "AgentTask";
    case omnibox::TOOL_MODE_SEARCH_MORE:
      return "SearchMore";
    case omnibox::TOOL_MODE_FLAGSHIP:
      return "Flagship";
    default:
      return "Unspecified";
  }
}
// LINT.ThenChange(//third_party/omnibox_proto/tool_mode.proto:ToolMode,
// //tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxToolMode)

// LINT.IfChange(ModelMode)
std::string GetModelModeString(ModelKey mode) {
  switch (mode) {
    case omnibox::MODEL_MODE_UNSPECIFIED:
      return "Unspecified";
    case omnibox::MODEL_MODE_GEMINI_REGULAR:
      return "GeminiRegular";
    case omnibox::MODEL_MODE_GEMINI_PRO:
      return "GeminiPro";
    case omnibox::MODEL_MODE_GEMINI_PRO_AUTOROUTE:
      return "GeminiProAutoroute";
    case omnibox::MODEL_MODE_GEMINI_PRO_NO_GEN_UI:
      return "GeminiProNoGenUi";
    case omnibox::MODEL_MODE_GEMINI_FLASH_LATEST:
      return "GeminiFlashLatest";
    case omnibox::MODEL_MODE_GEMINI_PRO_LATEST:
      return "GeminiProLatest";
    case omnibox::MODEL_MODE_GEMINI_PREVIEW:
      return "GeminiPreview";
    case omnibox::MODEL_MODE_AIM_MODEL_ALFA:
      return "AimModelAlfa";
    case omnibox::MODEL_MODE_AIM_MODEL_BRAVO:
      return "AimModelBravo";
    case omnibox::MODEL_MODE_AIM_MODEL_CHARLIE:
      return "AimModelCharlie";
    case omnibox::MODEL_MODE_AIM_MODEL_DELTA:
      return "AimModelDelta";
    case omnibox::MODEL_MODE_AIM_MODEL_ECHO:
      return "AimModelEcho";
    case omnibox::MODEL_MODE_AIM_MODEL_FOXTROT:
      return "AimModelFoxtrot";
    case omnibox::MODEL_MODE_AIM_MODEL_GOLF:
      return "AimModelGolf";
    case omnibox::MODEL_MODE_AIM_MODEL_HOTEL:
      return "AimModelHotel";
    case omnibox::MODEL_MODE_AIM_MODEL_INDIA:
      return "AimModelIndia";
    case omnibox::MODEL_MODE_AIM_MODEL_JULIETT:
      return "AimModelJuliett";
    case omnibox::MODEL_MODE_AIM_MODEL_KILO:
      return "AimModelKilo";
    case omnibox::MODEL_MODE_AIM_MODEL_LIMA:
      return "AimModelLima";
    case omnibox::MODEL_MODE_AIM_MODEL_MIKE:
      return "AimModelMike";
    case omnibox::MODEL_MODE_AIM_MODEL_NOVEMBER:
      return "AimModelNovember";
    case omnibox::MODEL_MODE_AIM_MODEL_OSCAR:
      return "AimModelOscar";
    case omnibox::MODEL_MODE_AIM_MODEL_PAPA:
      return "AimModelPapa";
    case omnibox::MODEL_MODE_AIM_MODEL_QUEBEC:
      return "AimModelQuebec";
    case omnibox::MODEL_MODE_AIM_MODEL_ROMEO:
      return "AimModelRomeo";
    case omnibox::MODEL_MODE_AIM_MODEL_SIERRA:
      return "AimModelSierra";
    case omnibox::MODEL_MODE_AIM_MODEL_TANGO:
      return "AimModelTango";
    case omnibox::MODEL_MODE_AIM_MODEL_UNIFORM:
      return "AimModelUniform";
    case omnibox::MODEL_MODE_AIM_MODEL_VICTOR:
      return "AimModelVictor";
    case omnibox::MODEL_MODE_AIM_MODEL_WHISKEY:
      return "AimModelWhiskey";
    case omnibox::MODEL_MODE_AIM_MODEL_XRAY:
      return "AimModelXray";
    case omnibox::MODEL_MODE_AIM_MODEL_YANKEE:
      return "AimModelYankee";
    case omnibox::MODEL_MODE_AIM_MODEL_ZULU:
      return "AimModelZulu";
    default:
      return "Unspecified";
  }
}
// LINT.ThenChange(//third_party/omnibox_proto/model_mode.proto:ModelMode,
// //tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxModelMode)

// LINT.IfChange(GetContextTypeString)
std::string GetContextTypeString(ContextType type) {
  switch (type) {
    case ContextType::kTab:
      return "Tab";
    case ContextType::kFile:
      return "File";
    case ContextType::kImage:
      return "Image";
    case ContextType::kImageGen:
      return "ImageGen";
    case ContextType::kDeepResearch:
      return "DeepResearch";
    case ContextType::kDrive:
      return "Drive";
    case ContextType::kCanvas:
      return "Canvas";
    case ContextType::kAutoModel:
      return "AutoModel";
    case ContextType::kThinkingModel:
      return "ThinkingModel";
    case ContextType::kRegularModel:
      return "RegularModel";
    case ContextType::kProNoGenUiModel:
      return "ProNoGenUiModel";
    case ContextType::kUnknown:
      return "Unknown";
  }
}
// LINT.ThenChange(//ui/webui/resources/cr_components/composebox/common.ts:getContextTypeString)

void LogResultToContentReadyEarlyExitReason(
    ResultToContentReadyEarlyExitReason reason,
    std::string_view prefix) {
  base::UmaHistogramEnumeration(
      base::StrCat({prefix, ".ResultToContentReadyEarlyExitReason"}), reason);
}

void RecordPopupShowToPaintDuration(
    std::string_view prefix,
    base::TimeDelta delta,
    bool is_first_show,
    std::optional<bool> taken_from_other_window) {
  base::UmaHistogramTimes(base::StrCat({prefix, ".ShowToPaint.Duration"}),
                          delta);
  if (!is_first_show) {
    return;
  }
  base::UmaHistogramTimes(
      base::StrCat({prefix, ".ShowToPaint.Duration.FirstShow"}), delta);
  // Splits the first show in this window by whether the page was already loaded
  // in another window.
  if (taken_from_other_window.has_value()) {
    base::UmaHistogramTimes(
        base::StrCat({prefix, ".ShowToPaint.Duration.FirstShow.",
                      *taken_from_other_window ? "Taken" : "Created"}),
        delta);
  }
}

}  // namespace omnibox

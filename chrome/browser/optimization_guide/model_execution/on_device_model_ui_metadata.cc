// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/optimization_guide/model_execution/on_device_model_ui_metadata.h"

#include <string_view>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/grit/generated_resources.h"
#include "media/base/media_switches.h"
#include "services/on_device_model/public/cpp/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "ui/base/l10n/l10n_util.h"

namespace optimization_guide {

namespace {

bool IsGemma4VersionEnabled(std::string_view expected_version) {
  return base::FeatureList::IsEnabled(
             on_device_model::features::kAIApiFoundationalModel) &&
         base::GetFieldTrialParamValueByFeature(
             on_device_model::features::kAIApiFoundationalModel,
             "model_version") == expected_version;
}
std::u16string GetCategoryTitle(OnDeviceModelCategory category) {
  switch (category) {
    case OnDeviceModelCategory::kGeneralPurpose:
      return l10n_util::GetStringUTF16(
          IDS_ON_DEVICE_MODEL_CATEGORY_GENERAL_PURPOSE_TITLE);
    case OnDeviceModelCategory::kProofreading:
      return l10n_util::GetStringUTF16(
          IDS_ON_DEVICE_MODEL_CATEGORY_PROOFREADING_TITLE);
    case OnDeviceModelCategory::kSummarizing:
      return l10n_util::GetStringUTF16(
          IDS_ON_DEVICE_MODEL_CATEGORY_SUMMARIZING_TITLE);
    case OnDeviceModelCategory::kLiveTranscription:
      return l10n_util::GetStringUTF16(
          IDS_ON_DEVICE_MODEL_CATEGORY_LIVE_TRANSCRIPTION_TITLE);
  }
}

std::u16string GetCategoryDescription(OnDeviceModelCategory category) {
  switch (category) {
    case OnDeviceModelCategory::kGeneralPurpose:
      return l10n_util::GetStringUTF16(
          IDS_ON_DEVICE_MODEL_CATEGORY_GENERAL_PURPOSE_DESCRIPTION);
    case OnDeviceModelCategory::kProofreading:
      return l10n_util::GetStringUTF16(
          IDS_ON_DEVICE_MODEL_CATEGORY_PROOFREADING_DESCRIPTION);
    case OnDeviceModelCategory::kSummarizing:
      return l10n_util::GetStringUTF16(
          IDS_ON_DEVICE_MODEL_CATEGORY_SUMMARIZING_DESCRIPTION);
    case OnDeviceModelCategory::kLiveTranscription:
      return l10n_util::GetStringUTF16(
          IDS_ON_DEVICE_MODEL_CATEGORY_LIVE_TRANSCRIPTION_DESCRIPTION);
  }
}

std::vector<std::u16string> GetCategoryDetails(OnDeviceModelCategory category) {
  switch (category) {
    case OnDeviceModelCategory::kGeneralPurpose:
      return {
          l10n_util::GetStringUTF16(
              IDS_ON_DEVICE_MODEL_CATEGORY_GENERAL_PURPOSE_DETAIL_1),
          l10n_util::GetStringUTF16(
              IDS_ON_DEVICE_MODEL_CATEGORY_GENERAL_PURPOSE_DETAIL_2),
      };
    case OnDeviceModelCategory::kProofreading:
      return {
          l10n_util::GetStringUTF16(
              IDS_ON_DEVICE_MODEL_CATEGORY_PROOFREADING_DETAIL_1),
          l10n_util::GetStringUTF16(
              IDS_ON_DEVICE_MODEL_CATEGORY_PROOFREADING_DETAIL_2),
      };
    case OnDeviceModelCategory::kSummarizing:
      return {
          l10n_util::GetStringUTF16(
              IDS_ON_DEVICE_MODEL_CATEGORY_SUMMARIZING_DETAIL_1),
          l10n_util::GetStringUTF16(
              IDS_ON_DEVICE_MODEL_CATEGORY_SUMMARIZING_DETAIL_2),
      };
    case OnDeviceModelCategory::kLiveTranscription:
      return {
          l10n_util::GetStringUTF16(
              IDS_ON_DEVICE_MODEL_CATEGORY_LIVE_TRANSCRIPTION_DETAIL_1),
          l10n_util::GetStringUTF16(
              IDS_ON_DEVICE_MODEL_CATEGORY_LIVE_TRANSCRIPTION_DETAIL_2),
      };
  }
}

}  // namespace

OnDeviceModelUiMetadata::OnDeviceModelUiMetadata() = default;

OnDeviceModelUiMetadata::OnDeviceModelUiMetadata(
    OnDeviceModelCategory category,
    std::u16string category_title,
    std::u16string category_description,
    std::u16string model_display_name,
    std::vector<std::u16string> details)
    : category(category),
      category_title(std::move(category_title)),
      category_description(std::move(category_description)),
      model_display_name(std::move(model_display_name)),
      details(std::move(details)) {}

OnDeviceModelUiMetadata::OnDeviceModelUiMetadata(
    const OnDeviceModelUiMetadata&) = default;
OnDeviceModelUiMetadata& OnDeviceModelUiMetadata::operator=(
    const OnDeviceModelUiMetadata&) = default;
OnDeviceModelUiMetadata::OnDeviceModelUiMetadata(OnDeviceModelUiMetadata&&) =
    default;
OnDeviceModelUiMetadata& OnDeviceModelUiMetadata::operator=(
    OnDeviceModelUiMetadata&&) = default;
OnDeviceModelUiMetadata::~OnDeviceModelUiMetadata() = default;

bool IsOnDeviceModelEnabled(OnDeviceBaseModel base_model,
                            OnDeviceModelCategory category) {
  switch (base_model) {
    case OnDeviceBaseModel::kGemma4:
      return on_device_model::features::IsGemma4Enabled();
    case OnDeviceBaseModel::kGemma4_4B:
      return IsGemma4VersionEnabled("v4_4b");
    case OnDeviceBaseModel::kGemma4_12B:
      return IsGemma4VersionEnabled("v4_12b");
    default:
      break;
  }

  switch (category) {
    case OnDeviceModelCategory::kGeneralPurpose:
      return true;
    case OnDeviceModelCategory::kProofreading:
      return base::FeatureList::IsEnabled(blink::features::kAIProofreadingAPI);
    case OnDeviceModelCategory::kSummarizing:
      return base::FeatureList::IsEnabled(
                 blink::features::kAISummarizationAPI) &&
             base::FeatureList::IsEnabled(
                 blink::features::kAISummarizationPerformancePreference);
    case OnDeviceModelCategory::kLiveTranscription:
      return base::FeatureList::IsEnabled(
          media::kOnDeviceWebSpeechSmallExpertModel);
  }
}

OnDeviceModelUiMetadata GetOnDeviceModelUiMetadata(
    const OnDeviceModelControl::ModelInfo& model_info) {
  return OnDeviceModelUiMetadata(model_info.category,
                                 GetCategoryTitle(model_info.category),
                                 GetCategoryDescription(model_info.category),
                                 base::UTF8ToUTF16(model_info.display_name),
                                 GetCategoryDetails(model_info.category));
}

}  // namespace optimization_guide

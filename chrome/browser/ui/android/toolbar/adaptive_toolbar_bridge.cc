// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/toolbar/adaptive_toolbar_bridge.h"

#include <stdint.h>

#include <string_view>

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "base/containers/fixed_flat_map.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/segmentation_platform/segmentation_platform_service_factory.h"
#include "chrome/browser/ui/android/toolbar/adaptive_toolbar_enums.h"
#include "components/segmentation_platform/public/android/segmentation_platform_conversion_bridge.h"
#include "components/segmentation_platform/public/constants.h"
#include "components/segmentation_platform/public/features.h"
#include "components/segmentation_platform/public/input_context.h"
#include "components/segmentation_platform/public/segmentation_platform_service.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ui/android/toolbar/adaptive_jni_headers/AdaptiveToolbarBridge_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using segmentation_platform::InputContext;

namespace {

constexpr auto kEnumLabelMapping =
    base::MakeFixedFlatMap<std::string_view, AdaptiveToolbarButtonVariant>({
        {
            segmentation_platform::kAdaptiveToolbarModelLabelNewTab,
            AdaptiveToolbarButtonVariant::kNewTab,
        },
        {
            segmentation_platform::kAdaptiveToolbarModelLabelShare,
            AdaptiveToolbarButtonVariant::kShare,
        },
        {
            segmentation_platform::kAdaptiveToolbarModelLabelVoice,
            AdaptiveToolbarButtonVariant::kVoice,
        },
        {
            segmentation_platform::kAdaptiveToolbarModelLabelTranslate,
            AdaptiveToolbarButtonVariant::kTranslate,
        },
        {
            segmentation_platform::kAdaptiveToolbarModelLabelAddToBookmarks,
            AdaptiveToolbarButtonVariant::kAddToBookmarks,
        },
        {
            segmentation_platform::kAdaptiveToolbarModelLabelReadAloud,
            AdaptiveToolbarButtonVariant::kReadAloud,
        },
        {
            segmentation_platform::kAdaptiveToolbarModelLabelOpenInBrowser,
            AdaptiveToolbarButtonVariant::kOpenInBrowser,
        },
    });

AdaptiveToolbarButtonVariant ActionLabelToAdaptiveToolbarButtonVariant(
    std::string_view label) {
  auto it = kEnumLabelMapping.find(label);
  if (it != kEnumLabelMapping.end()) {
    return it->second;
  }

  return AdaptiveToolbarButtonVariant::kUnknown;
}

void RunGetSelectedSegmentCallback(
    JavaRef<JCallback<JPair<JBoolean, JInteger>>> j_callback,
    const segmentation_platform::SegmentSelectionResult& result) {
  AdaptiveToolbarButtonVariant button_variant =
      AdaptiveToolbarButtonVariant::kUnknown;
  if (result.segment.has_value()) {
    switch (result.segment.value()) {
      case segmentation_platform::proto::SegmentId::
          OPTIMIZATION_TARGET_SEGMENTATION_NEW_TAB:
        button_variant = AdaptiveToolbarButtonVariant::kNewTab;
        break;
      case segmentation_platform::proto::SegmentId::
          OPTIMIZATION_TARGET_SEGMENTATION_SHARE:
        button_variant = AdaptiveToolbarButtonVariant::kShare;
        break;
      case segmentation_platform::proto::SegmentId::
          OPTIMIZATION_TARGET_SEGMENTATION_VOICE:
        button_variant = AdaptiveToolbarButtonVariant::kVoice;
        break;
      case segmentation_platform::proto::SegmentId::OPTIMIZATION_TARGET_UNKNOWN:
        button_variant = AdaptiveToolbarButtonVariant::kUnknown;
        break;
      default:
        NOTREACHED();
    }
  }

  jni_zero::ScopedJavaLocalRef<JPair<JBoolean, JInteger>> j_result =
      AdaptiveToolbarBridgeJni::createResult(
          AttachCurrentThread(), result.is_ready,
          static_cast<int32_t>(button_variant));
  base::android::RunObjectCallbackAndroid(j_callback, j_result);
}

void RunGetClassificationSingleResultCallback(
    JavaRef<JCallback<JPair<JBoolean, JInteger>>> j_callback,
    const segmentation_platform::ClassificationResult& result) {
  std::string_view button_to_show = result.ordered_labels.empty()
                                        ? std::string_view()
                                        : result.ordered_labels[0];

  bool is_ready =
      result.status == segmentation_platform::PredictionStatus::kSucceeded;
  int button_variant = static_cast<int32_t>(
      ActionLabelToAdaptiveToolbarButtonVariant(button_to_show));

  jni_zero::ScopedJavaLocalRef<JPair<JBoolean, JInteger>> j_result =
      AdaptiveToolbarBridgeJni::createResult(AttachCurrentThread(), is_ready,
                                             button_variant);
  base::android::RunObjectCallbackAndroid(j_callback, j_result);
}

void RunGetClassificationMultipleResultCallback(
    base::OnceCallback<void(bool, std::vector<int>)> callback,
    const segmentation_platform::ClassificationResult& result) {
  std::vector<int> ranked_buttons;
  ranked_buttons.reserve(result.ordered_labels.size());
  bool is_ready =
      result.status == segmentation_platform::PredictionStatus::kSucceeded;

  for (std::string_view label : result.ordered_labels) {
    ranked_buttons.emplace_back(
        static_cast<int32_t>(ActionLabelToAdaptiveToolbarButtonVariant(label)));
  }
  if (ranked_buttons.empty()) {
    ranked_buttons.emplace_back(
        static_cast<int32_t>(AdaptiveToolbarButtonVariant::kUnknown));
  }

  std::move(callback).Run(is_ready, ranked_buttons);
}

void RunGetAnnotatedNumericResultCallback(
    base::OnceCallback<void(bool, std::vector<int>)> callback,
    const segmentation_platform::AnnotatedNumericResult& result) {
  bool is_ready =
      result.status == segmentation_platform::PredictionStatus::kSucceeded;

  // Map that sorts elements with largest first.
  std::multimap<float, AdaptiveToolbarButtonVariant, std::greater<>>
      sorted_button_scores;

  for (const auto& [label, variant] : kEnumLabelMapping) {
    std::optional<float> score_for_button = result.GetResultForLabel(label);
    if (score_for_button.has_value()) {
      sorted_button_scores.emplace(score_for_button.value(), variant);
    }
  }

  std::vector<int> sorted_buttons;
  sorted_buttons.reserve(sorted_button_scores.size());
  for (const auto& [score, variant] : sorted_button_scores) {
    sorted_buttons.emplace_back(static_cast<int32_t>(variant));
  }
  if (sorted_buttons.empty()) {
    sorted_buttons.emplace_back(
        static_cast<int32_t>(AdaptiveToolbarButtonVariant::kUnknown));
  }

  std::move(callback).Run(is_ready, sorted_buttons);
}

void RunJavaCallbackWithRankedButtons(
    JavaRef<JCallback<JPair<JBoolean, JList<JInteger>>>> j_callback,
    bool is_ready,
    std::vector<int> ranked_buttons) {
  jni_zero::ScopedJavaLocalRef<JArray<int32_t>> java_ranked_buttons =
      base::android::ToJavaIntArray(AttachCurrentThread(), ranked_buttons);
  jni_zero::ScopedJavaLocalRef<JPair<JBoolean, JList<JInteger>>> j_result =
      AdaptiveToolbarBridgeJni::createResultList(AttachCurrentThread(),
                                                 is_ready, java_ranked_buttons);
  base::android::RunObjectCallbackAndroid(j_callback, j_result);
}

}  // namespace

static void JNI_AdaptiveToolbarBridge_GetRankedSessionVariantButtons(
    Profile* profile,
    bool j_use_raw_results,
    JavaRef<JCallback<JPair<JBoolean, JList<JInteger>>>> j_callback) {
  bool use_raw_results = j_use_raw_results;
  base::OnceCallback<void(bool, std::vector<int>)> wrapped_callback =
      base::BindOnce(
          &RunJavaCallbackWithRankedButtons,
          jni_zero::ScopedJavaGlobalRef<
              JCallback<JPair<JBoolean, JList<JInteger>>>>(j_callback));
  adaptive_toolbar::GetRankedSessionVariantButtons(profile, use_raw_results,
                                                   std::move(wrapped_callback));
}

static void JNI_AdaptiveToolbarBridge_GetSessionVariantButton(
    Profile* profile,
    JavaRef<JCallback<JPair<JBoolean, JInteger>>> j_callback) {
  if (!profile) {
    RunGetClassificationSingleResultCallback(
        j_callback, segmentation_platform::ClassificationResult(
                        segmentation_platform::PredictionStatus::kFailed));
    return;
  }

  segmentation_platform::SegmentationPlatformService*
      segmentation_platform_service = segmentation_platform::
          SegmentationPlatformServiceFactory::GetForProfile(profile);
  if (!segmentation_platform_service) {
    RunGetClassificationSingleResultCallback(
        j_callback, segmentation_platform::ClassificationResult(
                        segmentation_platform::PredictionStatus::kFailed));
    return;
  }

  bool use_multi_output = base::FeatureList::IsEnabled(
      segmentation_platform::features::
          kSegmentationPlatformAdaptiveToolbarV2Feature);
  if (use_multi_output) {
    segmentation_platform_service->GetClassificationResult(
        segmentation_platform::kAdaptiveToolbarSegmentationKey,
        segmentation_platform::PredictionOptions(),
        base::MakeRefCounted<segmentation_platform::InputContext>(),
        base::BindOnce(
            &RunGetClassificationSingleResultCallback,
            jni_zero::ScopedJavaGlobalRef<JCallback<JPair<JBoolean, JInteger>>>(
                j_callback)));
  } else {
    segmentation_platform_service->GetSelectedSegment(
        segmentation_platform::kAdaptiveToolbarSegmentationKey,
        base::BindOnce(
            &RunGetSelectedSegmentCallback,
            jni_zero::ScopedJavaGlobalRef<JCallback<JPair<JBoolean, JInteger>>>(
                j_callback)));
  }
}

namespace adaptive_toolbar {
// This method retrieves a list of toolbar buttons ranked by priority, only one
// button can be shown, but we return a list so we can try other options in case
// the top one is not available in the current UI (e.g. tablets already have a
// bookmark button, so we don't show it here).
// This list is retrieved from segmentation platform, which:
//   1) Runs an ML model which returns a score for each button.
//   2) Applies thresholds to filter out buttons with low scores.
//   3) Returns a list sorted by score.
// The current model's low score thresholds are set to use new tab as the
// default option, so the other ones get often filtered out, this is a problem
// in tablets because that button is not supported. The |use_raw_results| option
// uses a segmentation platform API that skips step 2, so we can use the
// unfiltered scores on tablets.
void GetRankedSessionVariantButtons(
    Profile* profile,
    bool use_raw_results,
    base::OnceCallback<void(bool, std::vector<int>)> callback) {
  if (!profile) {
    std::move(callback).Run(false, std::vector<int>());
    return;
  }

  segmentation_platform::SegmentationPlatformService*
      segmentation_platform_service = segmentation_platform::
          SegmentationPlatformServiceFactory::GetForProfile(profile);
  if (!segmentation_platform_service) {
    std::move(callback).Run(false, std::vector<int>());
    return;
  }

  if (use_raw_results) {
    segmentation_platform_service->GetAnnotatedNumericResult(
        segmentation_platform::kAdaptiveToolbarSegmentationKey,
        segmentation_platform::PredictionOptions(),
        base::MakeRefCounted<segmentation_platform::InputContext>(),
        base::BindOnce(&RunGetAnnotatedNumericResultCallback,
                       std::move(callback)));
  } else {
    segmentation_platform_service->GetClassificationResult(
        segmentation_platform::kAdaptiveToolbarSegmentationKey,
        segmentation_platform::PredictionOptions(),
        base::MakeRefCounted<segmentation_platform::InputContext>(),
        base::BindOnce(&RunGetClassificationMultipleResultCallback,
                       std::move(callback)));
  }
}
}  // namespace adaptive_toolbar

DEFINE_JNI(AdaptiveToolbarBridge)

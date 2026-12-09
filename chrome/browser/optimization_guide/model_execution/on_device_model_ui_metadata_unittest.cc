// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/optimization_guide/model_execution/on_device_model_ui_metadata.h"

#include "base/test/scoped_feature_list.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"
#include "media/base/media_switches.h"
#include "services/on_device_model/public/cpp/features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"

namespace optimization_guide {
namespace {

using ::testing::ElementsAre;

TEST(OnDeviceModelUiMetadataTest, IsOnDeviceModelEnabled) {
  // By default, Nano V3 and Proofreading (kAIProofreadingAPI is enabled by
  // default) are enabled while other experimental models/categories are gated
  // off.
  EXPECT_TRUE(IsOnDeviceModelEnabled(OnDeviceBaseModel::kV3NanoGpu,
                                     OnDeviceModelCategory::kGeneralPurpose));
  EXPECT_TRUE(IsOnDeviceModelEnabled(OnDeviceBaseModel::kV3NanoCpu,
                                     OnDeviceModelCategory::kGeneralPurpose));
  EXPECT_FALSE(IsOnDeviceModelEnabled(OnDeviceBaseModel::kGemma4,
                                      OnDeviceModelCategory::kGeneralPurpose));
  EXPECT_FALSE(IsOnDeviceModelEnabled(OnDeviceBaseModel::kGemma4_4B,
                                      OnDeviceModelCategory::kGeneralPurpose));
  EXPECT_FALSE(IsOnDeviceModelEnabled(OnDeviceBaseModel::kGemma4_12B,
                                      OnDeviceModelCategory::kGeneralPurpose));
  EXPECT_TRUE(IsOnDeviceModelEnabled(OnDeviceBaseModel::kProofreaderSmallExpert,
                                     OnDeviceModelCategory::kProofreading));
  EXPECT_FALSE(IsOnDeviceModelEnabled(OnDeviceBaseModel::kSummarizerSmallExpert,
                                      OnDeviceModelCategory::kSummarizing));
  EXPECT_FALSE(
      IsOnDeviceModelEnabled(OnDeviceBaseModel::kSpeechRecognitionSmallExpert,
                             OnDeviceModelCategory::kLiveTranscription));

  {
    // Disabling kAIProofreadingAPI (e.g. by a kill switch) hides proofreading.
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(blink::features::kAIProofreadingAPI);
    EXPECT_FALSE(
        IsOnDeviceModelEnabled(OnDeviceBaseModel::kProofreaderSmallExpert,
                               OnDeviceModelCategory::kProofreading));
  }

  {
    // Enabling kAIApiFoundationalModel without `model_version` keeps Gemma 4
    // variants hidden (consistent with AIManager falling back to Nano V3).
    base::test::ScopedFeatureList without_version;
    without_version.InitAndEnableFeature(
        on_device_model::features::kAIApiFoundationalModel);
    EXPECT_FALSE(IsOnDeviceModelEnabled(
        OnDeviceBaseModel::kGemma4, OnDeviceModelCategory::kGeneralPurpose));
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        on_device_model::features::kAIApiFoundationalModel,
        {{"model_version", "v4"}});
    EXPECT_TRUE(IsOnDeviceModelEnabled(OnDeviceBaseModel::kGemma4,
                                       OnDeviceModelCategory::kGeneralPurpose));
    EXPECT_FALSE(IsOnDeviceModelEnabled(
        OnDeviceBaseModel::kGemma4_4B, OnDeviceModelCategory::kGeneralPurpose));
    EXPECT_FALSE(
        IsOnDeviceModelEnabled(OnDeviceBaseModel::kGemma4_12B,
                               OnDeviceModelCategory::kGeneralPurpose));
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{blink::features::kAIProofreadingAPI, {}},
         {blink::features::kAISummarizationAPI, {}},
         {blink::features::kAISummarizationPerformancePreference, {}},
         {media::kOnDeviceWebSpeechSmallExpertModel, {}},
         {on_device_model::features::kAIApiFoundationalModel,
          {{"model_version", "v4_12b"}}}},
        {});
    EXPECT_FALSE(IsOnDeviceModelEnabled(
        OnDeviceBaseModel::kGemma4, OnDeviceModelCategory::kGeneralPurpose));
    EXPECT_TRUE(IsOnDeviceModelEnabled(OnDeviceBaseModel::kGemma4_12B,
                                       OnDeviceModelCategory::kGeneralPurpose));
    EXPECT_TRUE(
        IsOnDeviceModelEnabled(OnDeviceBaseModel::kProofreaderSmallExpert,
                               OnDeviceModelCategory::kProofreading));
    EXPECT_TRUE(
        IsOnDeviceModelEnabled(OnDeviceBaseModel::kSummarizerSmallExpert,
                               OnDeviceModelCategory::kSummarizing));
    EXPECT_TRUE(
        IsOnDeviceModelEnabled(OnDeviceBaseModel::kSpeechRecognitionSmallExpert,
                               OnDeviceModelCategory::kLiveTranscription));
  }
}

TEST(OnDeviceModelUiMetadataTest, GeneralPurposeModels) {
  auto gemma4 = GetOnDeviceModelUiMetadata(OnDeviceModelControl::ModelInfo(
      OnDeviceBaseModel::kGemma4, OnDeviceModelControl::ModelStatus::kReady,
      /*size_bytes=*/0, OnDeviceModelCategory::kGeneralPurpose, "Gemma 4"));
  EXPECT_EQ(gemma4.category, OnDeviceModelCategory::kGeneralPurpose);
  EXPECT_EQ(gemma4.category_title, u"General-purpose writing");
  EXPECT_EQ(gemma4.category_description,
            u"Helps write, rewrite, and summarize text");
  EXPECT_EQ(gemma4.model_display_name, u"Gemma 4");
  EXPECT_THAT(
      gemma4.details,
      ElementsAre(
          u"Helps draft, rephrase, and organize text on sites that use it",
          u"Handles many tasks, so one download covers multiple features"));

  auto nano_gpu = GetOnDeviceModelUiMetadata(OnDeviceModelControl::ModelInfo(
      OnDeviceBaseModel::kV3NanoGpu, OnDeviceModelControl::ModelStatus::kReady,
      /*size_bytes=*/0, OnDeviceModelCategory::kGeneralPurpose, "Gemini Nano"));
  EXPECT_EQ(nano_gpu.category, OnDeviceModelCategory::kGeneralPurpose);
  EXPECT_EQ(nano_gpu.category_title, u"General-purpose writing");
  EXPECT_EQ(nano_gpu.category_description,
            u"Helps write, rewrite, and summarize text");
  EXPECT_EQ(nano_gpu.model_display_name, u"Gemini Nano");
  EXPECT_THAT(
      nano_gpu.details,
      ElementsAre(
          u"Helps draft, rephrase, and organize text on sites that use it",
          u"Handles many tasks, so one download covers multiple features"));

  auto nano_cpu = GetOnDeviceModelUiMetadata(OnDeviceModelControl::ModelInfo(
      OnDeviceBaseModel::kV3NanoCpu, OnDeviceModelControl::ModelStatus::kReady,
      /*size_bytes=*/0, OnDeviceModelCategory::kGeneralPurpose, "Gemini Nano"));
  EXPECT_EQ(nano_cpu.category, OnDeviceModelCategory::kGeneralPurpose);
  EXPECT_EQ(nano_cpu.category_title, u"General-purpose writing");
  EXPECT_EQ(nano_cpu.category_description,
            u"Helps write, rewrite, and summarize text");
  EXPECT_EQ(nano_cpu.model_display_name, u"Gemini Nano");
  EXPECT_THAT(
      nano_cpu.details,
      ElementsAre(
          u"Helps draft, rephrase, and organize text on sites that use it",
          u"Handles many tasks, so one download covers multiple features"));
}

TEST(OnDeviceModelUiMetadataTest, LiveTranscriptionModel) {
  auto speech = GetOnDeviceModelUiMetadata(OnDeviceModelControl::ModelInfo(
      OnDeviceBaseModel::kSpeechRecognitionSmallExpert,
      OnDeviceModelControl::ModelStatus::kReady, /*size_bytes=*/0,
      OnDeviceModelCategory::kLiveTranscription, "Gemma 500M"));
  EXPECT_EQ(speech.category, OnDeviceModelCategory::kLiveTranscription);
  EXPECT_EQ(speech.category_title, u"Speech recognition");
  EXPECT_EQ(speech.category_description,
            u"Turns speech into text, like captions");
  EXPECT_EQ(speech.model_display_name, u"Gemma 500M");
  EXPECT_THAT(
      speech.details,
      ElementsAre(u"Works on sites that support live audio transcription",
                  u"Downloads once for all languages you use"));
}

TEST(OnDeviceModelUiMetadataTest, ProofreadingAndSummarizingModels) {
  auto proofreader = GetOnDeviceModelUiMetadata(OnDeviceModelControl::ModelInfo(
      OnDeviceBaseModel::kProofreaderSmallExpert,
      OnDeviceModelControl::ModelStatus::kReady, /*size_bytes=*/0,
      OnDeviceModelCategory::kProofreading, "Gemma 197M"));
  EXPECT_EQ(proofreader.category, OnDeviceModelCategory::kProofreading);
  EXPECT_EQ(proofreader.category_title, u"Proofreading");
  EXPECT_EQ(proofreader.category_description, u"Checks spelling and grammar");
  EXPECT_EQ(proofreader.model_display_name, u"Gemma 197M");
  EXPECT_THAT(
      proofreader.details,
      ElementsAre(
          u"Suggests fixes for spelling, grammar, and punctuation as you type",
          u"Only suggests fixes without rewriting your text"));

  auto summarizer = GetOnDeviceModelUiMetadata(OnDeviceModelControl::ModelInfo(
      OnDeviceBaseModel::kSummarizerSmallExpert,
      OnDeviceModelControl::ModelStatus::kReady, /*size_bytes=*/0,
      OnDeviceModelCategory::kSummarizing, "Gemma 197M"));
  EXPECT_EQ(summarizer.category, OnDeviceModelCategory::kSummarizing);
  EXPECT_EQ(summarizer.category_title, u"Summarizing");
  EXPECT_EQ(summarizer.category_description,
            u"Turns long pages of text into key points");
  EXPECT_EQ(summarizer.model_display_name, u"Gemma 197M");
  EXPECT_THAT(
      summarizer.details,
      ElementsAre(u"Gives you key points, a short summary, or a headline",
                  u"Faster and more compact than general-purpose writing"));

  auto gemma4_12b = GetOnDeviceModelUiMetadata(OnDeviceModelControl::ModelInfo(
      OnDeviceBaseModel::kGemma4_12B, OnDeviceModelControl::ModelStatus::kReady,
      /*size_bytes=*/0, OnDeviceModelCategory::kGeneralPurpose,
      "Custom Gemma 4 12B"));
  EXPECT_EQ(gemma4_12b.category, OnDeviceModelCategory::kGeneralPurpose);
  EXPECT_EQ(gemma4_12b.model_display_name, u"Custom Gemma 4 12B");
}

}  // namespace
}  // namespace optimization_guide

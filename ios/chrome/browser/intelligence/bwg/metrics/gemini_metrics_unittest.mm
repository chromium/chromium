// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"

#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/time/time.h"
#import "components/contextual_cueing/contextual_cueing_enums.h"
#import "components/optimization_guide/core/hints/optimization_guide_decision.h"
#import "components/page_content_annotations/core/page_content_annotation_type.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "testing/platform_test.h"

namespace {
const char kCameraFlowOSCameraAuthorizationRequestGranted[] =
    "MobileGeminiCameraFlowOSCameraAuthorizationRequestGranted";
const char kCameraFlowOSCameraAuthorizationRequestDenied[] =
    "MobileGeminiCameraFlowOSCameraAuthorizationRequestDenied";
const char kCameraFlowGeminiCameraPermissionAlertAllow[] =
    "MobileGeminiCameraFlowGeminiCameraPermissionAlertAllow";
const char kCameraFlowGeminiCameraPermissionAlertDontAllow[] =
    "MobileGeminiCameraFlowGeminiCameraPermissionAlertDontAllow";
const char kCameraFlowGoToOSSettingsAlertGoToSettings[] =
    "MobileGeminiCameraFlowGoToOSSettingsAlertGoToSettings";
const char kCameraFlowGoToOSSettingsAlertNoThanks[] =
    "MobileGeminiCameraFlowGoToOSSettingsAlertNoThanks";
const char kCameraFlowBegan[] = "MobileGeminiCameraFlowBegan";
const char kCameraFlowPresentCameraPicker[] =
    "MobileGeminiCameraFlowCameraPickerPresented";
const char kCameraFlowCameraPickerCancelled[] =
    "MobileGeminiCameraFlowCameraPickerCancelled";
const char kCameraFlowCameraPickerFinishedWithoutImage[] =
    "MobileGeminiCameraFlowCameraPickerFinishedWithoutImage";
const char kCameraFlowCameraPickerFinishedWithImage[] =
    "MobileGeminiCameraFlowCameraPickerFinishedWithImage";
const char kFeedbackThumbsUp[] = "MobileGeminiFeedbackThumbsUp";
const char kFeedbackThumbsDown[] = "MobileGeminiFeedbackThumbsDown";
const char kImageActionButtonTapped[] = "MobileGeminiImageActionButtonTapped";
const char kInputPlateAttachmentOptionTapped[] =
    "MobileGeminiInputPlateAttachmentOptionTapped";
const char kEntryPointAvailable[] = "MobileGeminiEntryPointAvailable";
const char kEntryPointDisabledByQuota[] =
    "MobileGeminiEntryPointDisabledByQuota";
const char kQuotaReached[] = "MobileGeminiQuotaReached";
}  // namespace

class GeminiMetricsTest : public PlatformTest {
 protected:
  base::HistogramTester histogram_tester_;
  base::UserActionTester user_action_tester_;
};

// Tests that the context menu entry point tapped metric is recorded correctly
// for different aspect ratios.
TEST_F(GeminiMetricsTest, TestImageRemixContextMenuEntryPointMetrics) {
  // Very tall (< 0.3).
  RecordImageRemixContextMenuEntryPointTapped(0.2);
  histogram_tester_.ExpectBucketCount(
      kImageRemixContextMenuEntryPointAspectRatioTappedHistogram,
      IOSGeminiAspectRatioBucket::kVeryTall, 1);

  // Tall (< 0.8).
  RecordImageRemixContextMenuEntryPointTapped(0.5);
  histogram_tester_.ExpectBucketCount(
      kImageRemixContextMenuEntryPointAspectRatioTappedHistogram,
      IOSGeminiAspectRatioBucket::kTall, 1);

  // Slightly tall (< 1.0).
  RecordImageRemixContextMenuEntryPointTapped(0.9);
  histogram_tester_.ExpectBucketCount(
      kImageRemixContextMenuEntryPointAspectRatioTappedHistogram,
      IOSGeminiAspectRatioBucket::kSlightlyTall, 1);

  // Perfect square (== 1.0).
  RecordImageRemixContextMenuEntryPointTapped(1.0);
  histogram_tester_.ExpectBucketCount(
      kImageRemixContextMenuEntryPointAspectRatioTappedHistogram,
      IOSGeminiAspectRatioBucket::kPerfectSquare, 1);

  // Slightly wide (<= 1.2).
  RecordImageRemixContextMenuEntryPointTapped(1.1);
  histogram_tester_.ExpectBucketCount(
      kImageRemixContextMenuEntryPointAspectRatioTappedHistogram,
      IOSGeminiAspectRatioBucket::kSlightlyWide, 1);

  // Wide (<= 1.7).
  RecordImageRemixContextMenuEntryPointTapped(1.5);
  histogram_tester_.ExpectBucketCount(
      kImageRemixContextMenuEntryPointAspectRatioTappedHistogram,
      IOSGeminiAspectRatioBucket::kWide, 1);

  // Very wide (> 1.7).
  RecordImageRemixContextMenuEntryPointTapped(2.0);
  histogram_tester_.ExpectBucketCount(
      kImageRemixContextMenuEntryPointAspectRatioTappedHistogram,
      IOSGeminiAspectRatioBucket::kVeryWide, 1);

  // Unknown (<= 0).
  RecordImageRemixContextMenuEntryPointTapped(0.0);
  histogram_tester_.ExpectBucketCount(
      kImageRemixContextMenuEntryPointAspectRatioTappedHistogram,
      IOSGeminiAspectRatioBucket::kUnknown, 1);
  RecordImageRemixContextMenuEntryPointTapped(-1.0);
  histogram_tester_.ExpectBucketCount(
      kImageRemixContextMenuEntryPointAspectRatioTappedHistogram,
      IOSGeminiAspectRatioBucket::kUnknown, 2);
}

TEST_F(GeminiMetricsTest, RecordGeminiCameraFlowOSAuthorizationResult) {
  RecordGeminiCameraFlowOSAuthorizationResult(true);

  histogram_tester_.ExpectUniqueSample(
      kCameraFlowOSAuthorizationRequestResultHistogram,
      IOSGeminiCameraFlowOSCameraAuthorizationResult::kGranted, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kCameraFlowOSCameraAuthorizationRequestGranted));
  EXPECT_EQ(0, user_action_tester_.GetActionCount(
                   kCameraFlowOSCameraAuthorizationRequestDenied));

  RecordGeminiCameraFlowOSAuthorizationResult(false);

  histogram_tester_.ExpectBucketCount(
      kCameraFlowOSAuthorizationRequestResultHistogram,
      IOSGeminiCameraFlowOSCameraAuthorizationResult::kDenied, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kCameraFlowOSCameraAuthorizationRequestGranted));
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kCameraFlowOSCameraAuthorizationRequestDenied));
}

TEST_F(GeminiMetricsTest,
       RecordGeminiCameraFlowGeminiCameraPermissionAlertResult) {
  RecordGeminiCameraFlowGeminiCameraPermissionAlertResult(true);

  histogram_tester_.ExpectUniqueSample(
      kCameraFlowGeminiCameraPermissionAlertResultHistogram,
      IOSGeminiCameraPermissionAlertResult::kAllow, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kCameraFlowGeminiCameraPermissionAlertAllow));
  EXPECT_EQ(0, user_action_tester_.GetActionCount(
                   kCameraFlowGeminiCameraPermissionAlertDontAllow));

  RecordGeminiCameraFlowGeminiCameraPermissionAlertResult(false);

  histogram_tester_.ExpectBucketCount(
      kCameraFlowGeminiCameraPermissionAlertResultHistogram,
      IOSGeminiCameraPermissionAlertResult::kDontAllow, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kCameraFlowGeminiCameraPermissionAlertAllow));
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kCameraFlowGeminiCameraPermissionAlertDontAllow));
}

TEST_F(GeminiMetricsTest, RecordGeminiCameraFlowGoToOSSettingsAlertResult) {
  RecordGeminiCameraFlowGoToOSSettingsAlertResult(true);

  histogram_tester_.ExpectUniqueSample(
      kCameraFlowGoToOSSettingsAlertResultHistogram,
      IOSGeminiGoToOSSettingsAlertResult::kGoToSettings, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kCameraFlowGoToOSSettingsAlertGoToSettings));
  EXPECT_EQ(0, user_action_tester_.GetActionCount(
                   kCameraFlowGoToOSSettingsAlertNoThanks));

  RecordGeminiCameraFlowGoToOSSettingsAlertResult(false);

  histogram_tester_.ExpectBucketCount(
      kCameraFlowGoToOSSettingsAlertResultHistogram,
      IOSGeminiGoToOSSettingsAlertResult::kNoThanks, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kCameraFlowGoToOSSettingsAlertGoToSettings));
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kCameraFlowGoToOSSettingsAlertNoThanks));
}

// Tests that response latency is recorded to the correct histograms based on
// page context, generated image presence, and multi-tab usage.
TEST_F(GeminiMetricsTest, TestResponseLatencyMetrics) {
  base::TimeDelta latency = base::Milliseconds(100);

  // Case 1: Page context present & generated image present & multi-tab not
  // used.
  RecordResponseLatency(latency, true, true, false);
  histogram_tester_.ExpectTimeBucketCount(kResponseLatencyWithContextHistogram,
                                          latency, 1);
  histogram_tester_.ExpectTimeBucketCount(
      kResponseLatencyWithGeneratedImageHistogram, latency, 1);
  histogram_tester_.ExpectTimeBucketCount(
      kResponseLatencyMultiTabNotUsedHistogram, latency, 1);
  histogram_tester_.ExpectTotalCount(kResponseLatencyMultiTabUsedHistogram, 0);
  histogram_tester_.ExpectTotalCount(kResponseLatencyWithoutContextHistogram,
                                     0);
  histogram_tester_.ExpectTotalCount(
      kResponseLatencyWithoutGeneratedImageHistogram, 0);

  // Case 2: Page context present & generated image absent & multi-tab not used.
  RecordResponseLatency(latency, true, false, false);
  histogram_tester_.ExpectTimeBucketCount(kResponseLatencyWithContextHistogram,
                                          latency, 2);
  histogram_tester_.ExpectTimeBucketCount(
      kResponseLatencyWithoutGeneratedImageHistogram, latency, 1);
  histogram_tester_.ExpectTimeBucketCount(
      kResponseLatencyMultiTabNotUsedHistogram, latency, 2);
  histogram_tester_.ExpectTotalCount(kResponseLatencyMultiTabUsedHistogram, 0);
  histogram_tester_.ExpectTotalCount(kResponseLatencyWithoutContextHistogram,
                                     0);
  histogram_tester_.ExpectTimeBucketCount(
      kResponseLatencyWithGeneratedImageHistogram, latency, 1);

  // Case 3: Page context absent, generated image present & multi-tab not used.
  RecordResponseLatency(latency, false, true, false);
  histogram_tester_.ExpectTimeBucketCount(kResponseLatencyWithContextHistogram,
                                          latency, 2);
  histogram_tester_.ExpectTimeBucketCount(
      kResponseLatencyWithoutContextHistogram, latency, 1);
  histogram_tester_.ExpectTimeBucketCount(
      kResponseLatencyWithGeneratedImageHistogram, latency, 2);
  histogram_tester_.ExpectTimeBucketCount(
      kResponseLatencyWithoutGeneratedImageHistogram, latency, 1);
  histogram_tester_.ExpectTimeBucketCount(
      kResponseLatencyMultiTabNotUsedHistogram, latency, 3);
  histogram_tester_.ExpectTotalCount(kResponseLatencyMultiTabUsedHistogram, 0);

  // Case 4: Page context absent, generated image absent & multi-tab used.
  RecordResponseLatency(latency, false, false, true);
  histogram_tester_.ExpectTimeBucketCount(kResponseLatencyWithContextHistogram,
                                          latency, 2);
  histogram_tester_.ExpectTimeBucketCount(
      kResponseLatencyWithoutContextHistogram, latency, 2);
  histogram_tester_.ExpectTimeBucketCount(
      kResponseLatencyWithGeneratedImageHistogram, latency, 2);
  histogram_tester_.ExpectTimeBucketCount(
      kResponseLatencyWithoutGeneratedImageHistogram, latency, 2);
  histogram_tester_.ExpectTimeBucketCount(
      kResponseLatencyMultiTabNotUsedHistogram, latency, 3);
  histogram_tester_.ExpectTimeBucketCount(kResponseLatencyMultiTabUsedHistogram,
                                          latency, 1);
}

TEST_F(GeminiMetricsTest, RecordGeminiCameraFlowBegan) {
  RecordGeminiCameraFlowBegan();
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kCameraFlowBegan));
}

TEST_F(GeminiMetricsTest,
       RecordGeminiCameraFlowOSCameraAuthorizationInitialStatus) {
  RecordGeminiCameraFlowOSCameraAuthorizationInitialStatus(
      IOSGeminiOSCameraAuthorizationInitialStatus::kNotDetermined);
  histogram_tester_.ExpectUniqueSample(
      kCameraFlowOSCameraAuthorizationInitialStatusHistogram,
      IOSGeminiOSCameraAuthorizationInitialStatus::kNotDetermined, 1);
}

TEST_F(GeminiMetricsTest,
       RecordGeminiCameraFlowGeminiCameraPermissionInitialValue) {
  RecordGeminiCameraFlowGeminiCameraPermissionInitialValue(true);
  histogram_tester_.ExpectUniqueSample(
      kCameraFlowGeminiCameraPermissionInitialValueHistogram, true, 1);
}

TEST_F(GeminiMetricsTest, RecordGeminiCameraFlowPresentCameraPicker) {
  RecordGeminiCameraFlowPresentCameraPicker();
  EXPECT_EQ(1,
            user_action_tester_.GetActionCount(kCameraFlowPresentCameraPicker));
}

TEST_F(GeminiMetricsTest, RecordGeminiCameraFlowCameraPickerResult) {
  RecordGeminiCameraFlowCameraPickerResult(
      IOSGeminiCameraPickerResult::kCancelled);
  histogram_tester_.ExpectUniqueSample(kCameraFlowCameraPickerResultHistogram,
                                       IOSGeminiCameraPickerResult::kCancelled,
                                       1);
  EXPECT_EQ(
      1, user_action_tester_.GetActionCount(kCameraFlowCameraPickerCancelled));
  EXPECT_EQ(0, user_action_tester_.GetActionCount(
                   kCameraFlowCameraPickerFinishedWithoutImage));
  EXPECT_EQ(0, user_action_tester_.GetActionCount(
                   kCameraFlowCameraPickerFinishedWithImage));

  RecordGeminiCameraFlowCameraPickerResult(
      IOSGeminiCameraPickerResult::kFinishedWithoutImage);
  histogram_tester_.ExpectBucketCount(
      kCameraFlowCameraPickerResultHistogram,
      IOSGeminiCameraPickerResult::kFinishedWithoutImage, 1);
  EXPECT_EQ(
      1, user_action_tester_.GetActionCount(kCameraFlowCameraPickerCancelled));
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kCameraFlowCameraPickerFinishedWithoutImage));
  EXPECT_EQ(0, user_action_tester_.GetActionCount(
                   kCameraFlowCameraPickerFinishedWithImage));

  RecordGeminiCameraFlowCameraPickerResult(
      IOSGeminiCameraPickerResult::kFinishedWithImage);
  histogram_tester_.ExpectBucketCount(
      kCameraFlowCameraPickerResultHistogram,
      IOSGeminiCameraPickerResult::kFinishedWithImage, 1);
  EXPECT_EQ(
      1, user_action_tester_.GetActionCount(kCameraFlowCameraPickerCancelled));
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kCameraFlowCameraPickerFinishedWithoutImage));
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kCameraFlowCameraPickerFinishedWithImage));
}

TEST_F(GeminiMetricsTest, RecordGeminiFeedback) {
  RecordGeminiFeedback(IOSGeminiFeedback::kThumbsUp);
  histogram_tester_.ExpectBucketCount(kFeedbackHistogram,
                                      IOSGeminiFeedback::kThumbsUp, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kFeedbackThumbsUp));

  RecordGeminiFeedback(IOSGeminiFeedback::kThumbsDown);
  histogram_tester_.ExpectBucketCount(kFeedbackHistogram,
                                      IOSGeminiFeedback::kThumbsDown, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kFeedbackThumbsDown));
}

TEST_F(GeminiMetricsTest, RecordGeminiImageActionButtonTapped) {
  RecordGeminiImageActionButtonTapped(gemini::ImageActionButtonType::kCopy);
  histogram_tester_.ExpectBucketCount(kImageActionButtonHistogram,
                                      gemini::ImageActionButtonType::kCopy, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kImageActionButtonTapped));

  RecordGeminiImageActionButtonTapped(gemini::ImageActionButtonType::kDownload);
  histogram_tester_.ExpectBucketCount(
      kImageActionButtonHistogram, gemini::ImageActionButtonType::kDownload, 1);
  EXPECT_EQ(2, user_action_tester_.GetActionCount(kImageActionButtonTapped));

  RecordGeminiImageActionButtonTapped(gemini::ImageActionButtonType::kShare);
  histogram_tester_.ExpectBucketCount(kImageActionButtonHistogram,
                                      gemini::ImageActionButtonType::kShare, 1);
  EXPECT_EQ(3, user_action_tester_.GetActionCount(kImageActionButtonTapped));

  RecordGeminiImageActionButtonTapped(gemini::ImageActionButtonType::kUnknown);
  histogram_tester_.ExpectBucketCount(
      kImageActionButtonHistogram, gemini::ImageActionButtonType::kUnknown, 1);
  EXPECT_EQ(4, user_action_tester_.GetActionCount(kImageActionButtonTapped));
}

TEST_F(GeminiMetricsTest, RecordGeminiInputPlateAttachmentOptionTapped) {
  RecordGeminiInputPlateAttachmentOptionTapped(
      gemini::InputPlateAttachmentOption::kCamera);
  histogram_tester_.ExpectBucketCount(
      kInputPlateAttachmentOptionHistogram,
      gemini::InputPlateAttachmentOption::kCamera, 1);
  EXPECT_EQ(
      1, user_action_tester_.GetActionCount(kInputPlateAttachmentOptionTapped));

  RecordGeminiInputPlateAttachmentOptionTapped(
      gemini::InputPlateAttachmentOption::kGallery);
  histogram_tester_.ExpectBucketCount(
      kInputPlateAttachmentOptionHistogram,
      gemini::InputPlateAttachmentOption::kGallery, 1);
  EXPECT_EQ(
      2, user_action_tester_.GetActionCount(kInputPlateAttachmentOptionTapped));

  RecordGeminiInputPlateAttachmentOptionTapped(
      gemini::InputPlateAttachmentOption::kCreateImageDeselected);
  histogram_tester_.ExpectBucketCount(
      kInputPlateAttachmentOptionHistogram,
      gemini::InputPlateAttachmentOption::kCreateImageDeselected, 1);
  EXPECT_EQ(
      3, user_action_tester_.GetActionCount(kInputPlateAttachmentOptionTapped));

  RecordGeminiInputPlateAttachmentOptionTapped(
      gemini::InputPlateAttachmentOption::kCreateImageSelected);
  histogram_tester_.ExpectBucketCount(
      kInputPlateAttachmentOptionHistogram,
      gemini::InputPlateAttachmentOption::kCreateImageSelected, 1);
  EXPECT_EQ(
      4, user_action_tester_.GetActionCount(kInputPlateAttachmentOptionTapped));

  RecordGeminiInputPlateAttachmentOptionTapped(
      gemini::InputPlateAttachmentOption::kUnknown);
  histogram_tester_.ExpectBucketCount(
      kInputPlateAttachmentOptionHistogram,
      gemini::InputPlateAttachmentOption::kUnknown, 1);
  EXPECT_EQ(
      5, user_action_tester_.GetActionCount(kInputPlateAttachmentOptionTapped));
}

// Tests that the Gemini ineligibility reasons are recorded correctly.
TEST_F(GeminiMetricsTest, RecordGeminiIneligibilityReasons) {
  const char* histogram = kGeminiIneligibilityReasonHistogram;
  RecordGeminiIneligibilityReasons(gemini::IneligibilityReasons());
  histogram_tester_.ExpectTotalCount(histogram, 0);

  gemini::IneligibilityReasons reasons =
      gemini::IneligibilityReasons()
        .set_workspace(true)
        .set_account_capability(true);

  RecordGeminiIneligibilityReasons(reasons);

  histogram_tester_.ExpectBucketCount(
      histogram, IOSGeminiIneligibilityReason::kWorkspaceRestricted, 1);

  histogram_tester_.ExpectBucketCount(
      histogram, IOSGeminiIneligibilityReason::kInsufficientAccountCapability,
      1);

  histogram_tester_.ExpectTotalCount(histogram, 2);
}

TEST_F(GeminiMetricsTest, RecordGeminiEditMenuSelectedTextLength) {
  RecordGeminiEditMenuSelectedTextLength(100);
  histogram_tester_.ExpectBucketCount(kEditMenuSelectedTextLengthHistogram, 100,
                                      1);
}

TEST_F(GeminiMetricsTest, RecordGeminiEntryPointAvailable) {
  RecordGeminiEntryPointAvailable(gemini::EntryPoint::EditMenu);
  histogram_tester_.ExpectBucketCount(kEntryPointAvailableHistogram,
                                      gemini::EntryPoint::EditMenu, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kEntryPointAvailable));
}

// Tests that the Gemini entry point disabled by quota metric is recorded
// correctly.
TEST_F(GeminiMetricsTest, TestRecordGeminiEntryPointDisabledByQuota) {
  RecordGeminiEntryPointDisabledByQuota(gemini::EntryPoint::ImageContextMenu);
  histogram_tester_.ExpectUniqueSample(kEntryPointDisabledByQuotaHistogram,
                                       gemini::EntryPoint::ImageContextMenu, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kEntryPointDisabledByQuota));
}

// Tests that the Gemini quota reached metric is recorded correctly.
TEST_F(GeminiMetricsTest, TestRecordGeminiQuotaReached) {
  RecordGeminiQuotaReached();
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kQuotaReached));
}

TEST_F(GeminiMetricsTest, RecordGeminiPageAvailability) {
  RecordGeminiPageAvailability(IOSGeminiPageAvailability::kAvailable);
  histogram_tester_.ExpectUniqueSample(kGeminiPageAvailabilityHistogram,
                                       IOSGeminiPageAvailability::kAvailable,
                                       1);

  RecordGeminiPageAvailability(IOSGeminiPageAvailability::kSearchResultPage);
  histogram_tester_.ExpectBucketCount(
      kGeminiPageAvailabilityHistogram,
      IOSGeminiPageAvailability::kSearchResultPage, 1);

  RecordGeminiPageAvailability(IOSGeminiPageAvailability::kUnavailable);
  histogram_tester_.ExpectBucketCount(kGeminiPageAvailabilityHistogram,
                                      IOSGeminiPageAvailability::kUnavailable,
                                      1);
}

TEST_F(GeminiMetricsTest, RecordGeminiGlicContextualCueDecision) {
  RecordGeminiGlicContextualCueDecision(
      optimization_guide::OptimizationGuideDecision::kTrue);
  histogram_tester_.ExpectBucketCount(
      kGlicContextualCueDecisionHistogram,
      optimization_guide::OptimizationGuideDecision::kTrue, 1);

  RecordGeminiGlicContextualCueDecision(
      optimization_guide::OptimizationGuideDecision::kFalse);
  histogram_tester_.ExpectBucketCount(
      kGlicContextualCueDecisionHistogram,
      optimization_guide::OptimizationGuideDecision::kFalse, 1);
}

TEST_F(GeminiMetricsTest, RecordContextualCueingDecision) {
  RecordContextualCueingDecision(
      contextual_cueing::ContextualCueingDecision::kSuccess);
  histogram_tester_.ExpectBucketCount(
      kContextualCueingDecisionHistogram,
      contextual_cueing::ContextualCueingDecision::kSuccess, 1);

  RecordContextualCueingDecision(
      contextual_cueing::ContextualCueingDecision::kHistorySyncOff);
  histogram_tester_.ExpectBucketCount(
      kContextualCueingDecisionHistogram,
      contextual_cueing::ContextualCueingDecision::kHistorySyncOff, 1);
}

// Tests that Chat prompt metrics (including context attachment) are recorded
// correctly.
TEST_F(GeminiMetricsTest, TestRecordGeminiPromptSent) {
  RecordGeminiPromptSent(/*is_nano_banana_enabled=*/true,
                         /*images_attached_count=*/2,
                         /*long_press_image_included=*/true,
                         /*has_page_context=*/true,
                         /*tabs_attached_count=*/1,
                         /*was_multi_tab_used=*/false);

  histogram_tester_.ExpectUniqueSample(kPromptImageRemixEnabledHistogram, true,
                                       1);
  histogram_tester_.ExpectUniqueSample(kPromptImagesAttachedCountHistogram, 2,
                                       1);
  histogram_tester_.ExpectUniqueSample(kPromptLongPressImageIncludedHistogram,
                                       true, 1);
  histogram_tester_.ExpectUniqueSample(kPromptContextAttachmentHistogram, true,
                                       1);
  histogram_tester_.ExpectUniqueSample(kPromptChatContextAttachmentHistogram,
                                       true, 1);
  histogram_tester_.ExpectTotalCount(kPromptLiveContextAttachmentHistogram, 0);
  histogram_tester_.ExpectUniqueSample(kPromptTabsAttachedCountHistogram, 1, 1);
  histogram_tester_.ExpectUniqueSample(kPromptMultiTabUsedHistogram, false, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount("MobileGeminiPromptSent"));
  EXPECT_EQ(1,
            user_action_tester_.GetActionCount("MobileGeminiChatPromptSent"));
  EXPECT_EQ(0,
            user_action_tester_.GetActionCount("MobileGeminiLivePromptSent"));

  RecordGeminiPromptSent(/*is_nano_banana_enabled=*/false,
                         /*images_attached_count=*/0,
                         /*long_press_image_included=*/false,
                         /*has_page_context=*/false,
                         /*tabs_attached_count=*/0,
                         /*was_multi_tab_used=*/false);

  histogram_tester_.ExpectBucketCount(kPromptContextAttachmentHistogram, false,
                                      1);
  histogram_tester_.ExpectBucketCount(kPromptChatContextAttachmentHistogram,
                                      false, 1);
  histogram_tester_.ExpectTotalCount(kPromptContextAttachmentHistogram, 2);
  histogram_tester_.ExpectTotalCount(kPromptChatContextAttachmentHistogram, 2);
  histogram_tester_.ExpectTotalCount(kPromptLiveContextAttachmentHistogram, 0);
  EXPECT_EQ(2, user_action_tester_.GetActionCount("MobileGeminiPromptSent"));
  EXPECT_EQ(2,
            user_action_tester_.GetActionCount("MobileGeminiChatPromptSent"));
  EXPECT_EQ(0,
            user_action_tester_.GetActionCount("MobileGeminiLivePromptSent"));
}

// Tests that Live prompt context attachment metrics are recorded correctly.
TEST_F(GeminiMetricsTest, TestRecordGeminiLivePromptSent) {
  RecordGeminiLivePromptSent(/*has_page_context=*/true);

  histogram_tester_.ExpectUniqueSample(kPromptContextAttachmentHistogram, true,
                                       1);
  histogram_tester_.ExpectUniqueSample(kPromptLiveContextAttachmentHistogram,
                                       true, 1);
  histogram_tester_.ExpectTotalCount(kPromptChatContextAttachmentHistogram, 0);
  EXPECT_EQ(1, user_action_tester_.GetActionCount("MobileGeminiPromptSent"));
  EXPECT_EQ(0,
            user_action_tester_.GetActionCount("MobileGeminiChatPromptSent"));
  EXPECT_EQ(1,
            user_action_tester_.GetActionCount("MobileGeminiLivePromptSent"));

  RecordGeminiLivePromptSent(/*has_page_context=*/false);

  histogram_tester_.ExpectBucketCount(kPromptContextAttachmentHistogram, false,
                                      1);
  histogram_tester_.ExpectBucketCount(kPromptLiveContextAttachmentHistogram,
                                      false, 1);
  histogram_tester_.ExpectTotalCount(kPromptChatContextAttachmentHistogram, 0);
  EXPECT_EQ(2, user_action_tester_.GetActionCount("MobileGeminiPromptSent"));
  EXPECT_EQ(0,
            user_action_tester_.GetActionCount("MobileGeminiChatPromptSent"));
  EXPECT_EQ(2,
            user_action_tester_.GetActionCount("MobileGeminiLivePromptSent"));
}
// Tests that RecordGeminiAppSwitcherAccountStatus records to the correct
// histogram.
TEST_F(GeminiMetricsTest, TestRecordGeminiAppSwitcherAccountStatus) {
  RecordGeminiAppSwitcherAccountStatus(
      GeminiAppSwitcherAccountStatus::kMatching);
  histogram_tester_.ExpectBucketCount(
      "IOS.Gemini.AISummarization.AccountStatus",
      GeminiAppSwitcherAccountStatus::kMatching, 1);

  RecordGeminiAppSwitcherAccountStatus(
      GeminiAppSwitcherAccountStatus::kMismatched);
  histogram_tester_.ExpectBucketCount(
      "IOS.Gemini.AISummarization.AccountStatus",
      GeminiAppSwitcherAccountStatus::kMismatched, 1);

  RecordGeminiAppSwitcherAccountStatus(
      GeminiAppSwitcherAccountStatus::kExternalAppOnlySignedIn);
  histogram_tester_.ExpectBucketCount(
      "IOS.Gemini.AISummarization.AccountStatus",
      GeminiAppSwitcherAccountStatus::kExternalAppOnlySignedIn, 1);

  RecordGeminiAppSwitcherAccountStatus(
      GeminiAppSwitcherAccountStatus::kClientAppOnlySignedIn);
  histogram_tester_.ExpectBucketCount(
      "IOS.Gemini.AISummarization.AccountStatus",
      GeminiAppSwitcherAccountStatus::kClientAppOnlySignedIn, 1);

  RecordGeminiAppSwitcherAccountStatus(
      GeminiAppSwitcherAccountStatus::kBothSignedOut);
  histogram_tester_.ExpectBucketCount(
      "IOS.Gemini.AISummarization.AccountStatus",
      GeminiAppSwitcherAccountStatus::kBothSignedOut, 1);

  histogram_tester_.ExpectTotalCount("IOS.Gemini.AISummarization.AccountStatus",
                                     5);
}

// Tests that `RecordGeminiSuggestionsSettingEnabled` records both enabled and
// disabled boolean samples.
TEST_F(GeminiMetricsTest, RecordGeminiSuggestionsSettingEnabled) {
  RecordGeminiSuggestionsSettingEnabled(true);
  histogram_tester_.ExpectBucketCount(kGeminiSuggestionsSettingEnabledHistogram,
                                      true, 1);

  RecordGeminiSuggestionsSettingEnabled(false);
  histogram_tester_.ExpectBucketCount(kGeminiSuggestionsSettingEnabledHistogram,
                                      false, 1);
  histogram_tester_.ExpectTotalCount(kGeminiSuggestionsSettingEnabledHistogram,
                                     2);
}

// Tests that `RecordGeminiAutoBrowseSettingEnabled` records both enabled and
// disabled boolean samples.
TEST_F(GeminiMetricsTest, RecordGeminiAutoBrowseSettingEnabled) {
  RecordGeminiAutoBrowseSettingEnabled(true);
  histogram_tester_.ExpectBucketCount(kGeminiAutoBrowseSettingEnabledHistogram,
                                      true, 1);

  RecordGeminiAutoBrowseSettingEnabled(false);
  histogram_tester_.ExpectBucketCount(kGeminiAutoBrowseSettingEnabledHistogram,
                                      false, 1);
  histogram_tester_.ExpectTotalCount(kGeminiAutoBrowseSettingEnabledHistogram,
                                     2);
}

// Tests that `RecordContextualCueShown` records form factor, category, and
// optional latency histograms.
TEST_F(GeminiMetricsTest, RecordContextualCueShown) {
  RecordContextualCueShown(contextual_cueing::CueFormFactor::kAnchoredMessage,
                           page_content_annotations::CategoryType::kEducation,
                           base::Milliseconds(250));
  histogram_tester_.ExpectBucketCount(
      kContextualCueFormFactorShownHistogram,
      contextual_cueing::CueFormFactor::kAnchoredMessage, 1);
  histogram_tester_.ExpectBucketCount(kContextualCueShownCategoryHistogram,
                                      IOSContextualCueCategory::kEducation, 1);
  histogram_tester_.ExpectUniqueTimeSample(kContextualCueShownLatencyHistogram,
                                           base::Milliseconds(250), 1);

  RecordContextualCueShown(contextual_cueing::CueFormFactor::kChip,
                           page_content_annotations::CategoryType::kShopping,
                           std::nullopt);
  histogram_tester_.ExpectBucketCount(kContextualCueFormFactorShownHistogram,
                                      contextual_cueing::CueFormFactor::kChip,
                                      1);
  histogram_tester_.ExpectBucketCount(kContextualCueShownCategoryHistogram,
                                      IOSContextualCueCategory::kShopping, 1);
  histogram_tester_.ExpectTotalCount(kContextualCueShownLatencyHistogram, 1);

  RecordContextualCueShown(contextual_cueing::CueFormFactor::kAnchoredMessage,
                           std::nullopt, std::nullopt);
  histogram_tester_.ExpectBucketCount(
      kContextualCueFormFactorShownHistogram,
      contextual_cueing::CueFormFactor::kAnchoredMessage, 2);
  histogram_tester_.ExpectBucketCount(kContextualCueShownCategoryHistogram,
                                      IOSContextualCueCategory::kUnknown, 1);

  RecordContextualCueShown(contextual_cueing::CueFormFactor::kChip,
                           page_content_annotations::CategoryType::kTravel,
                           std::nullopt);
  histogram_tester_.ExpectBucketCount(kContextualCueFormFactorShownHistogram,
                                      contextual_cueing::CueFormFactor::kChip,
                                      2);
  histogram_tester_.ExpectBucketCount(kContextualCueShownCategoryHistogram,
                                      IOSContextualCueCategory::kTravel, 1);
  histogram_tester_.ExpectTotalCount(kContextualCueFormFactorShownHistogram, 4);
  histogram_tester_.ExpectTotalCount(kContextualCueShownCategoryHistogram, 4);
  histogram_tester_.ExpectTotalCount(kContextualCueShownLatencyHistogram, 1);
}

// Tests that `RecordContextualCueInteraction` records overall, form-factor, and
// category histograms.
TEST_F(GeminiMetricsTest, RecordContextualCueInteraction) {
  RecordContextualCueInteraction(
      contextual_cueing::ContextualCueingInteraction::kCueClicked,
      contextual_cueing::CueFormFactor::kAnchoredMessage,
      page_content_annotations::CategoryType::kEducation);
  histogram_tester_.ExpectBucketCount(
      kContextualCueInteractionHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueClicked, 1);
  histogram_tester_.ExpectBucketCount(
      kContextualCueInteractionInfobarHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueClicked, 1);
  histogram_tester_.ExpectBucketCount(
      kContextualCueInteractionEducationHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueClicked, 1);

  RecordContextualCueInteraction(
      contextual_cueing::ContextualCueingInteraction::kCueDismissed,
      contextual_cueing::CueFormFactor::kAnchoredMessage,
      page_content_annotations::CategoryType::kShopping);
  histogram_tester_.ExpectBucketCount(
      kContextualCueInteractionHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueDismissed, 1);
  histogram_tester_.ExpectBucketCount(
      kContextualCueInteractionInfobarHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueDismissed, 1);
  histogram_tester_.ExpectBucketCount(
      kContextualCueInteractionShoppingHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueDismissed, 1);

  RecordContextualCueInteraction(
      contextual_cueing::ContextualCueingInteraction::kCueClicked,
      contextual_cueing::CueFormFactor::kChip, std::nullopt);
  histogram_tester_.ExpectBucketCount(
      kContextualCueInteractionHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueClicked, 2);
  histogram_tester_.ExpectBucketCount(
      kContextualCueInteractionOmniboxChipHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueClicked, 1);

  RecordContextualCueInteraction(
      contextual_cueing::ContextualCueingInteraction::kCueDismissed,
      contextual_cueing::CueFormFactor::kIcon, std::nullopt);
  histogram_tester_.ExpectBucketCount(
      kContextualCueInteractionHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueDismissed, 2);

  RecordContextualCueInteraction(
      contextual_cueing::ContextualCueingInteraction::kCueClicked,
      contextual_cueing::CueFormFactor::kChip,
      page_content_annotations::CategoryType::kTravel);
  histogram_tester_.ExpectBucketCount(
      kContextualCueInteractionHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueClicked, 3);
  histogram_tester_.ExpectBucketCount(
      kContextualCueInteractionOmniboxChipHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueClicked, 2);
  histogram_tester_.ExpectBucketCount(
      kContextualCueInteractionTravelHistogram,
      contextual_cueing::ContextualCueingInteraction::kCueClicked, 1);
  histogram_tester_.ExpectTotalCount(kContextualCueInteractionHistogram, 5);
  histogram_tester_.ExpectTotalCount(kContextualCueInteractionInfobarHistogram,
                                     2);
  histogram_tester_.ExpectTotalCount(
      kContextualCueInteractionOmniboxChipHistogram, 2);
  histogram_tester_.ExpectTotalCount(
      kContextualCueInteractionEducationHistogram, 1);
  histogram_tester_.ExpectTotalCount(kContextualCueInteractionShoppingHistogram,
                                     1);
  histogram_tester_.ExpectTotalCount(kContextualCueInteractionTravelHistogram,
                                     1);
}

// Tests that `RecordFirstRunConsentAction` records the user action, the
// aggregate histogram, and the entry point in the per-action histogram.
TEST_F(GeminiMetricsTest, RecordFirstRunConsentAction) {
  RecordFirstRunConsentAction(IOSGeminiFirstRunAction::kAccept,
                              gemini::EntryPoint::OverflowMenu);
  RecordFirstRunConsentAction(IOSGeminiFirstRunAction::kDismiss,
                              gemini::EntryPoint::ContextualCueChip);
  RecordFirstRunConsentAction(IOSGeminiFirstRunAction::kLinkClick,
                              gemini::EntryPoint::AIHub);

  EXPECT_EQ(1,
            user_action_tester_.GetActionCount("MobileGeminiFREConsentAccept"));
  EXPECT_EQ(
      1, user_action_tester_.GetActionCount("MobileGeminiFREConsentDismiss"));
  EXPECT_EQ(
      1, user_action_tester_.GetActionCount("MobileGeminiFREConsentLinkClick"));

  histogram_tester_.ExpectBucketCount(kFirstRunConsentActionHistogram,
                                      IOSGeminiFirstRunAction::kAccept, 1);
  histogram_tester_.ExpectBucketCount(kFirstRunConsentActionHistogram,
                                      IOSGeminiFirstRunAction::kDismiss, 1);
  histogram_tester_.ExpectBucketCount(kFirstRunConsentActionHistogram,
                                      IOSGeminiFirstRunAction::kLinkClick, 1);
  histogram_tester_.ExpectTotalCount(kFirstRunConsentActionHistogram, 3);

  histogram_tester_.ExpectUniqueSample(kFirstRunConsentActionAcceptHistogram,
                                       gemini::EntryPoint::OverflowMenu, 1);
  histogram_tester_.ExpectUniqueSample(kFirstRunConsentActionDismissHistogram,
                                       gemini::EntryPoint::ContextualCueChip,
                                       1);
  histogram_tester_.ExpectUniqueSample(kFirstRunConsentActionLinkClickHistogram,
                                       gemini::EntryPoint::AIHub, 1);
}

// Tests that `RecordActorFirstRunConsentAction` records each action in the
// Actor FRE consent action histogram.
TEST_F(GeminiMetricsTest, RecordActorFirstRunConsentAction) {
  RecordActorFirstRunConsentAction(IOSGeminiFirstRunAction::kAccept);
  RecordActorFirstRunConsentAction(IOSGeminiFirstRunAction::kDismiss);
  RecordActorFirstRunConsentAction(IOSGeminiFirstRunAction::kLinkClick);

  histogram_tester_.ExpectBucketCount(kActorFirstRunConsentActionHistogram,
                                      IOSGeminiFirstRunAction::kAccept, 1);
  histogram_tester_.ExpectBucketCount(kActorFirstRunConsentActionHistogram,
                                      IOSGeminiFirstRunAction::kDismiss, 1);
  histogram_tester_.ExpectBucketCount(kActorFirstRunConsentActionHistogram,
                                      IOSGeminiFirstRunAction::kLinkClick, 1);
  histogram_tester_.ExpectTotalCount(kActorFirstRunConsentActionHistogram, 3);
}

// Tests that `RecordActorFirstRunShown` records the Actor FRE shown user
// action.
TEST_F(GeminiMetricsTest, RecordActorFirstRunShown) {
  RecordActorFirstRunShown();

  EXPECT_EQ(1, user_action_tester_.GetActionCount("MobileGeminiActorFREShown"));
  EXPECT_EQ(0, user_action_tester_.GetActionCount("MobileGeminiFREShown"));
}

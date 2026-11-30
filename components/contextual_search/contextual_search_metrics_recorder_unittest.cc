// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/contextual_search/contextual_search_metrics_recorder.h"

#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/task_environment.h"
#include "base/unguessable_token.h"
#include "components/lens/lens_overlay_mime_type.h"
#include "components/omnibox/common/input_state.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace contextual_search {

namespace {
const char kContextualSearchSourceUnknownSuffix[] = ".Unknown";
const char kContextualSearchFileDeleted[] =
    "ContextualSearch.Session.File.DeletedCount";
const char kContextualSearchSessionDurationTotal[] =
    "ContextualSearch.Session.Duration.Total.Unknown";
const char kContextualSearchSessionAbandonedDuration[] =
    "ContextualSearch.Session.Duration.Abandoned.Unknown";
const char kContextualSearchSessionDurationQuerySubmitted[] =
    "ContextualSearch.Session.Duration.QuerySubmitted.Unknown";
const char kContextualSearchQuerySubmissionTime[] =
    "ContextualSearch.Query.Time.ToSubmission.Unknown";
const char kContextualSearchFileUploadAttemptPdf[] =
    "ContextualSearch.Session.File.Browser.UploadAttemptCount.Pdf.Unknown";
const char kContextualSearchFileUploadSuccessPdf[] =
    "ContextualSearch.Session.File.Browser.UploadSuccessCount.Pdf.Unknown";
const char kContextualSearchFileUploadSuccessAll[] =
    "ContextualSearch.Session.File.Browser.UploadSuccessCount.Unknown";
const char kContextualSearchFileUploadServerErrorPdf[] =
    "ContextualSearch.Session.File.Browser.UploadFailureCount.Pdf.Unknown";
const char kContextualSearchFileValidationBrowserErrorForPdf[] =
    "ContextualSearch.Session.File.Browser.ValidationFailureCount.Pdf."
    "BrowserProcessingError.Unknown";
const char kContextualSearchFileValidationBrowserErrorAll[] =
    "ContextualSearch.Session.File.Browser.ValidationFailureCount."
    "BrowserProcessingError.Unknown";
const char kContextualSearchFileUploadAttemptAll[] =
    "ContextualSearch.Session.File.Browser.UploadAttemptCount.Unknown";
const char kContextualSearchFileUploadAttempt[] =
    "ContextualSearch.Session.File.Browser.UploadAttemptCount.";
const char kContextualSearchFileUploadSuccess[] =
    "ContextualSearch.Session.File.Browser.UploadSuccessCount.";
const char kContextualSearchFileUploadFailure[] =
    "ContextualSearch.Session.File.Browser.UploadFailureCount.";
const char kContextualSearchFileUploadFailureAll[] =
    "ContextualSearch.Session.File.Browser.UploadFailureCount.Unknown";
const char kContextualSearchFileValidationErrorTypes[] =
    "ContextualSearch.Session.File.Browser.ValidationFailureCount.";
const char kContextualSearchQueryTextLength[] =
    "ContextualSearch.Query.TextLength.Unknown";
const char kContextualSearchQueryFileCount[] =
    "ContextualSearch.Query.FileCount.Unknown";
const char kContextualSearchQueryModality[] =
    "ContextualSearch.Query.Modality.V2.Unknown";
const char kContextualSearchQueryCount[] =
    "ContextualSearch.Session.QueryCount.Unknown";
const char kContextualSearchFileSizePdf[] =
    "ContextualSearch.File.Size.V2.Pdf.Unknown";
const char kContextualSearchFileSizeAll[] =
    "ContextualSearch.File.Size.V2.Unknown";
const char kContextualSearchFileSizeImage[] =
    "ContextualSearch.File.Size.V2.Image.Unknown";
const char kContextualSearchFileSizeTabViewportScreenshot[] =
    "ContextualSearch.File.Size.V2.Tab.ViewportScreenshot.Unknown";
const char kContextualSearchFileSizeTabPageContents[] =
    "ContextualSearch.File.Size.V2.Tab.PageContents.Unknown";
const char kContextualSearchToolMode[] = "ContextualSearch.Tools.Unknown";
const char kContextualSearchModelMode[] = "ContextualSearch.Models.Unknown";
constexpr char kContextualSearchKeyedTool[] =
    "ContextualSearch.KeyedTool.Unknown";
constexpr char kContextualSearchKeyedModel[] =
    "ContextualSearch.KeyedModel.Unknown";
const char kContextualSearchToolModeOnSubmission[] =
    "ContextualSearch.Tools.ModeOnSubmission.Unknown";
const char kContextualSearchModelModeOnSubmission[] =
    "ContextualSearch.Models.ModeOnSubmission.Unknown";
constexpr char kContextualSearchKeyedToolModeOnSubmission[] =
    "ContextualSearch.KeyedTool.ModeOnSubmission.Unknown";
constexpr char kContextualSearchKeyedModelModeOnSubmission[] =
    "ContextualSearch.KeyedModel.ModeOnSubmission.Unknown";
const char kContextualSearchInputsTypeOnSubmission[] =
    "ContextualSearch.Inputs.TypeOnSubmission.Unknown";
const char kContextualSearchTabContextAdded[] =
    "ContextualSearch.TabContextAdded.V2.Unknown";
const char kContextualSearchTabContextAddedFromSuggestionChip[] =
    "ContextualSearch.TabContextAddedFromTabSuggestionChip.Unknown";
const char kContextualSearchTabContextAddedFromPlusButton[] =
    "ContextualSearch.TabContextAddedFromPlusButton.Unknown";
const char kContextualSearchTabWithDuplicateTitleClicked[] =
    "ContextualSearch.TabWithDuplicateTitleClicked.V2.Unknown";

const char kContextualSearchFilePickedCountTabPicker[] =
    "ContextualSearch.File.PickedCount.TabPicker.Unknown";
const char kContextualSearchQueryAttachmentCountPdf[] =
    "ContextualSearch.Query.AttachmentCount.Pdf.Unknown";
const char kContextualSearchToolsSelected[] =
    "ContextualSearch.Tools.Selected.Unknown";
const char kContextualSearchModelsSelected[] =
    "ContextualSearch.Models.Selected.Unknown";
constexpr char kContextualSearchKeyedToolSelected[] =
    "ContextualSearch.KeyedTool.Selected.Unknown";
constexpr char kContextualSearchKeyedModelSelected[] =
    "ContextualSearch.KeyedModel.Selected.Unknown";
constexpr char kContextualSearchToolChangedByAIM[] =
    "ContextualSearch.Tools.ChangedByAIM.Unknown";
constexpr char kContextualSearchModelChangedByAIM[] =
    "ContextualSearch.Models.ChangedByAIM.Unknown";
constexpr char kContextualSearchKeyedToolChangedByAIM[] =
    "ContextualSearch.KeyedTool.ChangedByAIM.Unknown";
constexpr char kContextualSearchKeyedModelChangedByAIM[] =
    "ContextualSearch.KeyedModel.ChangedByAIM.Unknown";
const char kContextualSearchAttachmentButtonShown[] =
    "ContextualSearch.AttachmentButtonShown.Unknown";
const char kContextualSearchAttachmentButtonUsed[] =
    "ContextualSearch.AttachmentButtonUsed.Unknown";
const char kContextualSearchAttachmentsMenuToggled[] =
    "ContextualSearch.AttachmentsMenuToggled.Unknown";

const char kContextualSearchToolModeShown[] =
    "ContextualSearch.Tools.Shown.Unknown";
const char kContextualSearchModelModeShown[] =
    "ContextualSearch.Models.Shown.Unknown";
constexpr char kContextualSearchKeyedToolShown[] =
    "ContextualSearch.KeyedTool.Shown.Unknown";
constexpr char kContextualSearchKeyedModelShown[] =
    "ContextualSearch.KeyedModel.Shown.Unknown";
const char kContextualSearchSessionEndNavigationResultPdf[] =
    "ContextualSearch.SessionEnd.NavigationResult.Pdf.Unknown";
const char kContextualSearchSessionEndNavigatedToolMode[] =
    "ContextualSearch.SessionEnd.Navigated.ToolMode.Unknown";
const char kContextualSearchSessionEndAbandonedToolMode[] =
    "ContextualSearch.SessionEnd.Abandoned.ToolMode.Unknown";
const char kContextualSearchSessionEndNavigatedModelMode[] =
    "ContextualSearch.SessionEnd.Navigated.ModelMode.Unknown";
const char kContextualSearchSessionEndAbandonedModelMode[] =
    "ContextualSearch.SessionEnd.Abandoned.ModelMode.Unknown";
constexpr char kContextualSearchSessionEndNavigatedKeyedTool[] =
    "ContextualSearch.SessionEnd.Navigated.KeyedTool.Unknown";
constexpr char kContextualSearchSessionEndAbandonedKeyedTool[] =
    "ContextualSearch.SessionEnd.Abandoned.KeyedTool.Unknown";
constexpr char kContextualSearchSessionEndNavigatedKeyedModel[] =
    "ContextualSearch.SessionEnd.Navigated.KeyedModel.Unknown";
constexpr char kContextualSearchSessionEndAbandonedKeyedModel[] =
    "ContextualSearch.SessionEnd.Abandoned.KeyedModel.Unknown";
const char kContextualSearchEntrypointNavigated[] =
    "ContextualSearch.Entrypoint.Navigated";
const char kContextualSearchEntrypointAbandoned[] =
    "ContextualSearch.Entrypoint.Abandoned";

const char kContextualSearchSubmitQuery[] =
    "ContextualSearch.UserAction.SubmitQueryV2.Unknown";
const char kContextualSearchSubmitQueryV2WithoutContext[] =
    "ContextualSearch.UserAction.SubmitQueryV2.WithoutContext.Unknown";
const char kContextualSearchSubmitQueryV2WithTabContext[] =
    "ContextualSearch.UserAction.SubmitQueryV2.WithTabContext.Unknown";
const char kContextualSearchSubmitQueryV2WithNonTabContext[] =
    "ContextualSearch.UserAction.SubmitQueryV2.WithNonTabContext.Unknown";
const char kContextualSearchSubmitQueryV2WithContextNoText[] =
    "ContextualSearch.UserAction.SubmitQueryV2.WithContextNoText.Unknown";

std::string UploadStatusToString(ContextUploadStatus status) {
  switch (status) {
    case ContextUploadStatus::kNotUploaded:
      return "NotUploaded";
    case ContextUploadStatus::kProcessing:
      return "Processing";
    case ContextUploadStatus::kValidationFailed:
      return "ValidationFailed";
    case ContextUploadStatus::kUploadStarted:
      return "UploadStarted";
    case ContextUploadStatus::kUploadSuccessful:
      return "UploadSuccessful";
    case ContextUploadStatus::kUploadFailed:
      return "UploadFailed";
    default:
      return "Unknown";
  }
}
}  // namespace

class ContextualSearchMetricsRecorderTest : public testing::Test {
 public:
  ContextualSearchMetricsRecorderTest() = default;
  ~ContextualSearchMetricsRecorderTest() override = default;

  void SetUp() override { CreateMetricsRecorder(); }

  void CreateMetricsRecorder() {
    metrics_recorder_ = std::make_unique<ContextualSearchMetricsRecorder>(
        ContextualSearchSource::kUnknown);
  }

  ContextualSearchMetricsRecorder& metrics() { return *metrics_recorder_; }
  base::HistogramTester& histogram_tester() { return histogram_tester_; }
  base::UserActionTester& user_action_tester() { return user_action_tester_; }
  base::test::TaskEnvironment& task_environment() { return task_environment_; }

  void DestructMetricsRecorder() { metrics_recorder_.reset(); }

 private:
  std::unique_ptr<ContextualSearchMetricsRecorder> metrics_recorder_;
  base::HistogramTester histogram_tester_;
  base::UserActionTester user_action_tester_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_F(ContextualSearchMetricsRecorderTest, SubmitQueryWithoutContext) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().NotifyQuerySubmitted(/*has_tab_context=*/false,
                                 /*has_non_tab_context=*/false,
                                 /*query_text_length=*/10,
                                 /*file_count=*/0,
                                 /*has_drive_context=*/false);

  EXPECT_EQ(user_action_tester().GetActionCount(
                kContextualSearchSubmitQueryV2WithoutContext),
            1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchSubmitQuery,
      static_cast<int>(ContextualSearchContextState::kWithoutContext), 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, SubmitQueryWithTabContext) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().NotifyQuerySubmitted(/*has_tab_context=*/true,
                                 /*has_non_tab_context=*/false,
                                 /*query_text_length=*/0,
                                 /*file_count=*/1,
                                 /*has_drive_context=*/false);

  EXPECT_EQ(user_action_tester().GetActionCount(
                kContextualSearchSubmitQueryV2WithTabContext),
            1);
  histogram_tester().ExpectBucketCount(
      kContextualSearchSubmitQuery,
      static_cast<int>(ContextualSearchContextState::kWithTabContext), 1);
  histogram_tester().ExpectBucketCount(
      kContextualSearchSubmitQuery,
      static_cast<int>(ContextualSearchContextState::kWithContextNoText), 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, SubmitQueryWithDriveContext) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().NotifyQuerySubmitted(/*has_tab_context=*/false,
                                 /*has_non_tab_context=*/true,
                                 /*query_text_length=*/0,
                                 /*file_count=*/1,
                                 /*has_drive_context=*/true);

  histogram_tester().ExpectBucketCount(
      kContextualSearchSubmitQuery,
      static_cast<int>(ContextualSearchContextState::kWithDriveContext), 1);
  histogram_tester().ExpectBucketCount(
      kContextualSearchSubmitQuery,
      static_cast<int>(ContextualSearchContextState::kWithNonTabContext), 1);
  histogram_tester().ExpectBucketCount(
      kContextualSearchSubmitQuery,
      static_cast<int>(ContextualSearchContextState::kWithContextNoText), 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, SubmitQueryWithNonTabContext) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().NotifyQuerySubmitted(/*has_tab_context=*/false,
                                 /*has_non_tab_context=*/true,
                                 /*query_text_length=*/10,
                                 /*file_count=*/1,
                                 /*has_drive_context=*/false);

  EXPECT_EQ(user_action_tester().GetActionCount(
                kContextualSearchSubmitQueryV2WithNonTabContext),
            1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchSubmitQuery,
      static_cast<int>(ContextualSearchContextState::kWithNonTabContext), 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, SubmitQueryWithBothContext) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().NotifyQuerySubmitted(/*has_tab_context=*/true,
                                 /*has_non_tab_context=*/true,
                                 /*query_text_length=*/10,
                                 /*file_count=*/2,
                                 /*has_drive_context=*/false);

  // Tab context should take precedence.
  EXPECT_EQ(user_action_tester().GetActionCount(
                kContextualSearchSubmitQueryV2WithTabContext),
            1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchSubmitQuery,
      static_cast<int>(ContextualSearchContextState::kWithTabContext), 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, SessionAbandoned) {
  // Setup user flow.
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  task_environment().FastForwardBy(base::Seconds(60));
  metrics().NotifySessionStateChanged(SessionState::kSessionAbandoned);

  histogram_tester().ExpectTotalCount(kContextualSearchSessionAbandonedDuration,
                                      1);
  histogram_tester().ExpectTotalCount(kContextualSearchSessionDurationTotal, 1);
  // Check session duration times.
  histogram_tester().ExpectUniqueTimeSample(
      kContextualSearchSessionAbandonedDuration, base::Seconds(60), 1);
  histogram_tester().ExpectUniqueTimeSample(
      kContextualSearchSessionDurationTotal, base::Seconds(60), 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, SessionCompleted) {
  // Setup user flow.
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  task_environment().FastForwardBy(base::Seconds(10));
  metrics().NotifyQuerySubmitted(/*has_tab_context=*/false,
                                 /*has_non_tab_context=*/false,
                                 /*query_text_length=*/10,
                                 /*file_count=*/0,
                                 /*has_drive_context=*/false);
  metrics().NotifySessionStateChanged(SessionState::kNavigationOccurred);

  DestructMetricsRecorder();
  histogram_tester().ExpectTotalCount(
      kContextualSearchSessionDurationQuerySubmitted, 1);
  histogram_tester().ExpectTotalCount(kContextualSearchSessionDurationTotal, 1);
  histogram_tester().ExpectTotalCount(kContextualSearchQuerySubmissionTime, 1);
  // Check session duration times.
  histogram_tester().ExpectUniqueTimeSample(
      kContextualSearchSessionDurationQuerySubmitted, base::Seconds(10), 1);
  histogram_tester().ExpectUniqueTimeSample(
      kContextualSearchSessionDurationTotal, base::Seconds(10), 1);
  // Check query submission time.
  histogram_tester().ExpectUniqueTimeSample(
      kContextualSearchQuerySubmissionTime, base::Seconds(10), 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, MultiQuerySubmissionSession) {
  // Setup user flow.
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  task_environment().FastForwardBy(base::Seconds(30));
  metrics().NotifyQuerySubmitted(/*has_tab_context=*/false,
                                 /*has_non_tab_context=*/true,
                                 /*query_text_length=*/100,
                                 /*file_count=*/1,
                                 /*has_drive_context=*/false);
  metrics().NotifySessionStateChanged(SessionState::kNavigationOccurred);

  // Mimic the session remaining open when the AIM page is opened in another
  // tab/window. In this case more queries can be submitted.
  task_environment().FastForwardBy(base::Seconds(60));
  metrics().NotifyQuerySubmitted(/*has_tab_context=*/false,
                                 /*has_non_tab_context=*/false,
                                 /*query_text_length=*/10,
                                 /*file_count=*/0,
                                 /*has_drive_context=*/false);
  metrics().NotifySessionStateChanged(SessionState::kNavigationOccurred);

  metrics().NotifySessionStateChanged(SessionState::kSessionAbandoned);
  histogram_tester().ExpectTotalCount(
      kContextualSearchSessionDurationQuerySubmitted, 1);
  histogram_tester().ExpectTotalCount(kContextualSearchSessionDurationTotal, 1);
  histogram_tester().ExpectTotalCount(kContextualSearchQuerySubmissionTime, 2);
  // Check session duration times.
  histogram_tester().ExpectUniqueTimeSample(
      kContextualSearchSessionDurationQuerySubmitted, base::Seconds(90), 1);
  histogram_tester().ExpectUniqueTimeSample(
      kContextualSearchSessionDurationTotal, base::Seconds(90), 1);
  // Check query submission times.
  histogram_tester().ExpectTimeBucketCount(kContextualSearchQuerySubmissionTime,
                                           base::Seconds(30), 1);
  histogram_tester().ExpectTimeBucketCount(kContextualSearchQuerySubmissionTime,
                                           base::Seconds(90), 1);
  histogram_tester().ExpectBucketCount(kContextualSearchQueryFileCount, 1, 1);
  histogram_tester().ExpectBucketCount(kContextualSearchQueryCount, 2, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, TextOnlyQuerySubmissionSession) {
  // Setup user flow.
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  int text_length = 1000;
  int file_count = 0;
  metrics().NotifyQuerySubmitted(/*has_tab_context=*/false,
                                 /*has_non_tab_context=*/false,
                                 /*query_text_length=*/text_length,
                                 /*file_count=*/file_count,
                                 /*has_drive_context=*/false);

  histogram_tester().ExpectBucketCount(kContextualSearchQueryTextLength,
                                       text_length, 1);
  histogram_tester().ExpectBucketCount(
      kContextualSearchQueryModality,
      ContextualSearchMultimodalState::kTextOnly, 1);
  histogram_tester().ExpectBucketCount(kContextualSearchQueryFileCount,
                                       file_count, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, FileOnlyQuerySubmissionSession) {
  // Setup user flow.
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  int text_length = 0;
  int file_count = 2;
  metrics().NotifyQuerySubmitted(/*has_tab_context=*/true,
                                 /*has_non_tab_context=*/true,
                                 /*query_text_length=*/text_length,
                                 /*file_count=*/file_count,
                                 /*has_drive_context=*/false);

  histogram_tester().ExpectBucketCount(kContextualSearchQueryTextLength,
                                       text_length, 1);
  histogram_tester().ExpectBucketCount(
      kContextualSearchQueryModality,
      ContextualSearchMultimodalState::kFileOnly, 1);
  histogram_tester().ExpectBucketCount(kContextualSearchQueryFileCount,
                                       file_count, 1);

  EXPECT_EQ(user_action_tester().GetActionCount(
                kContextualSearchSubmitQueryV2WithTabContext),
            1);
  EXPECT_EQ(user_action_tester().GetActionCount(
                kContextualSearchSubmitQueryV2WithContextNoText),
            1);
  histogram_tester().ExpectBucketCount(
      kContextualSearchSubmitQuery,
      static_cast<int>(ContextualSearchContextState::kWithTabContext), 1);
  histogram_tester().ExpectBucketCount(
      kContextualSearchSubmitQuery,
      static_cast<int>(ContextualSearchContextState::kWithContextNoText), 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, MultimodalQuerySubmissionSession) {
  // Setup user flow.
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  int text_length = 1000;
  int file_count = 1;
  metrics().NotifyQuerySubmitted(/*has_tab_context=*/true,
                                 /*has_non_tab_context=*/false,
                                 /*query_text_length=*/text_length,
                                 /*file_count=*/file_count,
                                 /*has_drive_context=*/false);

  histogram_tester().ExpectBucketCount(kContextualSearchQueryTextLength,
                                       text_length, 1);
  histogram_tester().ExpectBucketCount(
      kContextualSearchQueryModality,
      ContextualSearchMultimodalState::kTextAndFile, 1);
  histogram_tester().ExpectBucketCount(kContextualSearchQueryFileCount,
                                       file_count, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, ToolMode) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().RecordToolMode(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  DestructMetricsRecorder();
  histogram_tester().ExpectUniqueSample(
      kContextualSearchToolMode, omnibox::ToolMode::TOOL_MODE_IMAGE_GEN, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchKeyedTool, omnibox::ToolMode::TOOL_MODE_IMAGE_GEN, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, ModelMode) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().RecordModelMode(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  DestructMetricsRecorder();
  histogram_tester().ExpectUniqueSample(
      kContextualSearchModelMode, omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchKeyedModel, omnibox::ModelMode::MODEL_MODE_GEMINI_PRO,
      1);
}

TEST_F(ContextualSearchMetricsRecorderTest, RecordsKeysOutsideTheEnums) {
  metrics().RecordToolMode(static_cast<omnibox::ToolKey>(1000));
  metrics().RecordToolMode(static_cast<omnibox::ToolKey>(-1));
  metrics().RecordModelMode(static_cast<omnibox::ModelKey>(1000));
  metrics().RecordModelMode(static_cast<omnibox::ModelKey>(-1));

  histogram_tester().ExpectBucketCount(kContextualSearchKeyedTool, 1000, 1);
  histogram_tester().ExpectBucketCount(kContextualSearchKeyedTool, -1, 1);
  histogram_tester().ExpectUniqueSample(kContextualSearchToolMode,
                                        omnibox::ToolMode_MAX + 1, 2);
  histogram_tester().ExpectBucketCount(kContextualSearchKeyedModel, 1000, 1);
  histogram_tester().ExpectBucketCount(kContextualSearchKeyedModel, -1, 1);
  histogram_tester().ExpectUniqueSample(kContextualSearchModelMode,
                                        omnibox::ModelMode_MAX + 1, 2);
}

TEST_F(ContextualSearchMetricsRecorderTest, FilePickedCount) {
  metrics().RecordFilePickedCount(
      ContextualSearchAttachmentButtonType::kTabPicker, 5);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchFilePickedCountTabPicker, 5, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, AttachmentCountAtSubmission) {
  metrics().RecordAttachmentCountAtSubmission(lens::MimeType::kPdf, 3);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchQueryAttachmentCountPdf, 3, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, ToolSelected) {
  metrics().RecordToolSelected(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  histogram_tester().ExpectUniqueSample(kContextualSearchToolsSelected,
                                        omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
                                        1);
  histogram_tester().ExpectUniqueSample(kContextualSearchKeyedToolSelected,
                                        omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
                                        1);
}

TEST_F(ContextualSearchMetricsRecorderTest, ModelSelected) {
  metrics().RecordModelSelected(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchModelsSelected,
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchKeyedModelSelected,
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, ToolChangedByAIM) {
  metrics().RecordToolChangedByAIM(omnibox::ToolMode::TOOL_MODE_CANVAS);
  histogram_tester().ExpectUniqueSample(kContextualSearchToolChangedByAIM,
                                        omnibox::ToolMode::TOOL_MODE_CANVAS, 1);
  histogram_tester().ExpectUniqueSample(kContextualSearchKeyedToolChangedByAIM,
                                        omnibox::ToolMode::TOOL_MODE_CANVAS, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, ModelChangedByAIM) {
  metrics().RecordModelChangedByAIM(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchModelChangedByAIM,
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchKeyedModelChangedByAIM,
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, AttachmentButtonShown) {
  metrics().RecordAttachmentButtonShown(
      ContextualSearchAttachmentButtonType::kCamera);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchAttachmentButtonShown,
      static_cast<int>(ContextualSearchAttachmentButtonType::kCamera), 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, AttachmentButtonUsed) {
  metrics().RecordAttachmentButtonUsed(
      ContextualSearchAttachmentButtonType::kCamera);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchAttachmentButtonUsed,
      static_cast<int>(ContextualSearchAttachmentButtonType::kCamera), 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, AttachmentsMenuToggled) {
  metrics().RecordAttachmentsMenuToggled(true);
  histogram_tester().ExpectUniqueSample(kContextualSearchAttachmentsMenuToggled,
                                        true, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, ModesOnSubmission) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().RecordModesOnSubmission(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
                                    omnibox::ModelMode::MODEL_MODE_GEMINI_PRO,
                                    {omnibox::InputType::INPUT_TYPE_LENS_IMAGE,
                                     omnibox::InputType::INPUT_TYPE_LENS_IMAGE,
                                     omnibox::InputType::INPUT_TYPE_LENS_FILE});
  DestructMetricsRecorder();
  histogram_tester().ExpectUniqueSample(kContextualSearchToolModeOnSubmission,
                                        omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
                                        1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchModelModeOnSubmission,
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchKeyedToolModeOnSubmission,
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchKeyedModelModeOnSubmission,
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, 1);
  histogram_tester().ExpectBucketCount(
      kContextualSearchInputsTypeOnSubmission,
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE, 1);
  histogram_tester().ExpectBucketCount(kContextualSearchInputsTypeOnSubmission,
                                       omnibox::InputType::INPUT_TYPE_LENS_FILE,
                                       1);
  histogram_tester().ExpectTotalCount(kContextualSearchInputsTypeOnSubmission,
                                      2);
}

TEST_F(ContextualSearchMetricsRecorderTest, TabContextAdded) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().RecordTabAddedMetrics(/*has_duplicate_title=*/false, std::nullopt,
                                  /*is_tab_suggestion_chip=*/false);
  metrics().RecordTabAddedMetrics(/*has_duplicate_title=*/true, std::nullopt,
                                  /*is_tab_suggestion_chip=*/false);
  DestructMetricsRecorder();

  histogram_tester().ExpectUniqueSample(kContextualSearchTabContextAdded, 2, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchTabContextAddedFromSuggestionChip, 0, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchTabContextAddedFromPlusButton, 2, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchTabWithDuplicateTitleClicked, 1, 1);

  histogram_tester().ExpectUniqueSample(
      kContextualSearchTabWithDuplicateTitleClicked, 1, 1);

  CreateMetricsRecorder();
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().RecordTabAddedMetrics(/*has_duplicate_title=*/false, std::nullopt,
                                  /*is_tab_suggestion_chip=*/true);
  DestructMetricsRecorder();
  histogram_tester().ExpectBucketCount(
      kContextualSearchTabContextAddedFromSuggestionChip, 1, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, FileUploadSuccess) {
  // Setup user flow.
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  task_environment().FastForwardBy(base::Seconds(30));
  // Simulate file upload.
  lens::MimeType file_mime_type = lens::MimeType::kPdf;
  ContextUploadStatus upload_status = ContextUploadStatus::kProcessing;
  metrics().OnContextUploadStatusChanged(file_mime_type, upload_status,
                                         std::nullopt);
  // Finally simulate upload success.
  upload_status = ContextUploadStatus::kUploadSuccessful;
  metrics().OnContextUploadStatusChanged(file_mime_type, upload_status,
                                         std::nullopt);

  DestructMetricsRecorder();
  histogram_tester().ExpectTotalCount(kContextualSearchFileUploadAttemptPdf, 1);
  histogram_tester().ExpectTotalCount(kContextualSearchFileUploadSuccessPdf, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, FileUploadError) {
  // Setup user flow.
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  task_environment().FastForwardBy(base::Seconds(30));
  // Simulate file upload.
  lens::MimeType file_mime_type = lens::MimeType::kPdf;
  ContextUploadStatus upload_status = ContextUploadStatus::kProcessing;
  metrics().OnContextUploadStatusChanged(file_mime_type, upload_status,
                                         std::nullopt);
  // Next simulate file upload failure.
  upload_status = ContextUploadStatus::kUploadFailed;
  metrics().OnContextUploadStatusChanged(file_mime_type, upload_status,
                                         ContextUploadErrorType::kServerError);

  DestructMetricsRecorder();
  histogram_tester().ExpectTotalCount(kContextualSearchFileUploadAttemptPdf, 1);
  histogram_tester().ExpectTotalCount(kContextualSearchFileUploadServerErrorPdf,
                                      1);
}

TEST_F(ContextualSearchMetricsRecorderTest, AggregatedUploadMetrics) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  task_environment().FastForwardBy(base::Seconds(30));

  metrics().OnContextUploadStatusChanged(
      lens::MimeType::kPdf, ContextUploadStatus::kProcessing, std::nullopt);
  metrics().OnContextUploadStatusChanged(lens::MimeType::kPdf,
                                         ContextUploadStatus::kUploadSuccessful,
                                         std::nullopt);

  metrics().OnContextUploadStatusChanged(
      lens::MimeType::kImage, ContextUploadStatus::kProcessing, std::nullopt);
  metrics().OnContextUploadStatusChanged(lens::MimeType::kImage,
                                         ContextUploadStatus::kUploadFailed,
                                         ContextUploadErrorType::kServerError);

  DestructMetricsRecorder();

  histogram_tester().ExpectUniqueSample(kContextualSearchFileUploadAttemptAll,
                                        2, 1);

  histogram_tester().ExpectUniqueSample(kContextualSearchFileUploadSuccessAll,
                                        1, 1);

  histogram_tester().ExpectUniqueSample(kContextualSearchFileUploadFailureAll,
                                        1, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, FileValidationError) {
  // Setup user flow.
  ContextUploadErrorType error =
      ContextUploadErrorType::kBrowserProcessingError;
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  task_environment().FastForwardBy(base::Seconds(30));
  // Simulate file validation error.
  lens::MimeType file_mime_type = lens::MimeType::kPdf;
  uint64_t file_size = 1000000;
  metrics().RecordFileSizeMetric(file_mime_type, file_size);
  ContextUploadStatus upload_status = ContextUploadStatus::kProcessing;
  metrics().OnContextUploadStatusChanged(file_mime_type, upload_status,
                                         std::nullopt);
  // Next simulate file validation error.
  upload_status = ContextUploadStatus::kValidationFailed;
  metrics().OnContextUploadStatusChanged(file_mime_type, upload_status, error);

  // Simulate another file validation error.
  upload_status = ContextUploadStatus::kProcessing;
  metrics().OnContextUploadStatusChanged(file_mime_type, upload_status,
                                         std::nullopt);
  upload_status = ContextUploadStatus::kValidationFailed;
  metrics().OnContextUploadStatusChanged(file_mime_type, upload_status, error);

  DestructMetricsRecorder();
  histogram_tester().ExpectBucketCount(kContextualSearchFileUploadAttemptPdf, 2,
                                       1);
  histogram_tester().ExpectBucketCount(
      kContextualSearchFileValidationBrowserErrorForPdf, 2, 1);
  histogram_tester().ExpectBucketCount(kContextualSearchFileSizePdf, file_size,
                                       1);
}

TEST_F(ContextualSearchMetricsRecorderTest, AggregatedFileValidationError) {
  ContextUploadErrorType error =
      ContextUploadErrorType::kBrowserProcessingError;
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  task_environment().FastForwardBy(base::Seconds(30));

  metrics().OnContextUploadStatusChanged(
      lens::MimeType::kPdf, ContextUploadStatus::kProcessing, std::nullopt);
  metrics().OnContextUploadStatusChanged(
      lens::MimeType::kPdf, ContextUploadStatus::kValidationFailed, error);

  metrics().OnContextUploadStatusChanged(
      lens::MimeType::kImage, ContextUploadStatus::kProcessing, std::nullopt);
  metrics().OnContextUploadStatusChanged(
      lens::MimeType::kImage, ContextUploadStatus::kValidationFailed, error);
  DestructMetricsRecorder();

  histogram_tester().ExpectUniqueSample(kContextualSearchFileUploadAttemptAll,
                                        2, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchFileValidationBrowserErrorAll, 2, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, AggregatedFileSizeMetrics) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().RecordFileSizeMetric(lens::MimeType::kPdf, 100);
  metrics().RecordFileSizeMetric(lens::MimeType::kPdf, 50 * 1024 * 1024);

  metrics().RecordFileSizeMetric(lens::MimeType::kImage, 200);
  DestructMetricsRecorder();

  histogram_tester().ExpectBucketCount(kContextualSearchFileSizePdf, 100, 1);
  histogram_tester().ExpectBucketCount(kContextualSearchFileSizePdf,
                                       50 * 1024 * 1024, 1);
  histogram_tester().ExpectTotalCount(kContextualSearchFileSizePdf, 2);
  histogram_tester().ExpectUniqueSample(kContextualSearchFileSizeImage, 200, 1);

  histogram_tester().ExpectTotalCount(kContextualSearchFileSizeAll, 3);
  histogram_tester().ExpectBucketCount(kContextualSearchFileSizeAll, 100, 1);
  histogram_tester().ExpectBucketCount(kContextualSearchFileSizeAll,
                                       50 * 1024 * 1024, 1);
  histogram_tester().ExpectBucketCount(kContextualSearchFileSizeAll, 200, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, RecordTabPartsSizes) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().RecordTabPartsSizes(100, 500);
  DestructMetricsRecorder();

  histogram_tester().ExpectUniqueSample(
      kContextualSearchFileSizeTabViewportScreenshot, 100, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchFileSizeTabPageContents, 500, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, MultiFileUpload) {
  // Setup user flow.
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  task_environment().FastForwardBy(base::Seconds(30));
  // Simulate unsuccessful file upload.
  lens::MimeType file_mime_type = lens::MimeType::kPdf;
  ContextUploadStatus upload_status = ContextUploadStatus::kProcessing;
  metrics().OnContextUploadStatusChanged(file_mime_type, upload_status,
                                         std::nullopt);
  upload_status = ContextUploadStatus::kUploadFailed;
  metrics().OnContextUploadStatusChanged(file_mime_type, upload_status,
                                         ContextUploadErrorType::kServerError);

  // Simulate successful file upload.
  upload_status = ContextUploadStatus::kProcessing;
  metrics().OnContextUploadStatusChanged(file_mime_type, upload_status,
                                         std::nullopt);
  upload_status = ContextUploadStatus::kUploadSuccessful;
  metrics().OnContextUploadStatusChanged(file_mime_type, upload_status,
                                         std::nullopt);

  DestructMetricsRecorder();
  histogram_tester().ExpectBucketCount(kContextualSearchFileUploadAttemptPdf, 2,
                                       1);
  histogram_tester().ExpectTotalCount(kContextualSearchFileUploadSuccessPdf, 1);
  histogram_tester().ExpectTotalCount(kContextualSearchFileUploadServerErrorPdf,
                                      1);
}

class MetricsRecorderFileTest
    : public ContextualSearchMetricsRecorderTest,
      public testing::WithParamInterface<
          std::tuple<ContextUploadStatus, lens::MimeType>> {
 public:
  void SetUp() override {
    ContextualSearchMetricsRecorderTest::SetUp();
    metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
    metrics().OnContextUploadStatusChanged(
        mime_type_param(), ContextUploadStatus::kProcessing, std::nullopt);
    mime_type_string_ = metrics().MimeTypeToString(mime_type_param());
  }
  void TestUploadSuccessMetrics() {
    histogram_tester().ExpectTotalCount(
        kContextualSearchFileUploadAttempt + mime_type_string_ +
            kContextualSearchSourceUnknownSuffix,
        1);
    histogram_tester().ExpectTotalCount(
        kContextualSearchFileUploadSuccess + mime_type_string_ +
            kContextualSearchSourceUnknownSuffix,
        1);
  }
  void TestUploadFailureMetrics() {
    histogram_tester().ExpectTotalCount(
        kContextualSearchFileUploadAttempt + mime_type_string_ +
            kContextualSearchSourceUnknownSuffix,
        1);
    histogram_tester().ExpectTotalCount(
        kContextualSearchFileUploadFailure + mime_type_string_ +
            kContextualSearchSourceUnknownSuffix,
        1);
  }

 protected:
  ContextUploadStatus status_param() const { return std::get<0>(GetParam()); }
  lens::MimeType mime_type_param() const { return std::get<1>(GetParam()); }

 private:
  std::string mime_type_string_;
};

TEST_P(MetricsRecorderFileTest, ContextUploadStatusChanged) {
  metrics().OnContextUploadStatusChanged(mime_type_param(), status_param(),
                                         std::nullopt);
  DestructMetricsRecorder();
  switch (status_param()) {
    case ContextUploadStatus::kUploadSuccessful:
      TestUploadSuccessMetrics();
      break;
    case ContextUploadStatus::kUploadFailed:
      TestUploadFailureMetrics();
      break;
    default:
      break;
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    MetricsRecorderFileTest,
    testing::Combine(testing::Values(ContextUploadStatus::kUploadSuccessful,
                                     ContextUploadStatus::kUploadFailed),
                     testing::Values(lens::MimeType::kPdf,
                                     lens::MimeType::kImage,
                                     lens::MimeType::kAnnotatedPageContent,
                                     lens::MimeType::kUnknown)));

class MetricsRecorderFileValidationTest
    : public ContextualSearchMetricsRecorderTest,
      public testing::WithParamInterface<
          std::tuple<ContextUploadErrorType, lens::MimeType>> {
 public:
  void SetUp() override {
    ContextualSearchMetricsRecorderTest::SetUp();
    metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
    metrics().OnContextUploadStatusChanged(
        mime_type_param(), ContextUploadStatus::kProcessing, std::nullopt);
    mime_type_string_ = metrics().MimeTypeToString(mime_type_param());
    error_type_string_ = metrics().FileErrorToString(error_param());
  }
  void TestValidationFailedMetrics() {
    histogram_tester().ExpectTotalCount(
        kContextualSearchFileUploadAttempt + mime_type_string_ +
            kContextualSearchSourceUnknownSuffix,
        1);
    histogram_tester().ExpectTotalCount(
        kContextualSearchFileValidationErrorTypes + mime_type_string_ + "." +
            error_type_string_ + kContextualSearchSourceUnknownSuffix,
        1);
  }

 protected:
  ContextUploadErrorType error_param() const { return std::get<0>(GetParam()); }
  lens::MimeType mime_type_param() const { return std::get<1>(GetParam()); }

 private:
  std::string mime_type_string_;
  std::string error_type_string_;
};

TEST_P(MetricsRecorderFileValidationTest, ValidationError) {
  metrics().OnContextUploadStatusChanged(
      mime_type_param(), ContextUploadStatus::kValidationFailed, error_param());
  DestructMetricsRecorder();
  TestValidationFailedMetrics();
}

INSTANTIATE_TEST_SUITE_P(
    All,
    MetricsRecorderFileValidationTest,
    testing::Combine(
        testing::Values(ContextUploadErrorType::kUnknown,
                        ContextUploadErrorType::kBrowserProcessingError,
                        ContextUploadErrorType::kNetworkError,
                        ContextUploadErrorType::kServerError,
                        ContextUploadErrorType::kServerSizeLimitExceeded,
                        ContextUploadErrorType::kAborted,
                        ContextUploadErrorType::kImageProcessingError),
        testing::Values(lens::MimeType::kPdf,
                        lens::MimeType::kImage,
                        lens::MimeType::kAnnotatedPageContent,
                        lens::MimeType::kUnknown)));

class MetricsRecorderFileDeletionTest
    : public ContextualSearchMetricsRecorderTest,
      public testing::WithParamInterface<
          std::tuple<lens::MimeType, ContextUploadStatus>> {
 public:
  void SetUp() override {
    ContextualSearchMetricsRecorderTest::SetUp();
    mime_type_string_ = metrics().MimeTypeToString(mime_type_param());
    status_string_ = UploadStatusToString(status_param());
  }

 protected:
  lens::MimeType mime_type_param() const { return std::get<0>(GetParam()); }
  ContextUploadStatus status_param() const { return std::get<1>(GetParam()); }
  std::string mime_type_string() const { return mime_type_string_; }
  std::string status_string() const { return status_string_; }

 private:
  std::string mime_type_string_;
  std::string status_string_;
};

TEST_P(MetricsRecorderFileDeletionTest, FileDeleted) {
  std::string file_type = "." + mime_type_string();
  std::string file_status = "." + status_string();
  // Setup user flow.
  metrics().RecordFileDeletedMetrics(true, mime_type_param(), status_param());

  DestructMetricsRecorder();
  histogram_tester().ExpectTotalCount(kContextualSearchFileDeleted + file_type +
                                          file_status +
                                          kContextualSearchSourceUnknownSuffix,
                                      1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    MetricsRecorderFileDeletionTest,
    testing::Combine(testing::Values(lens::MimeType::kPdf,
                                     lens::MimeType::kImage,
                                     lens::MimeType::kAnnotatedPageContent,
                                     lens::MimeType::kUnknown),
                     testing::Values(ContextUploadStatus::kNotUploaded,
                                     ContextUploadStatus::kProcessing,
                                     ContextUploadStatus::kValidationFailed,
                                     ContextUploadStatus::kUploadStarted,
                                     ContextUploadStatus::kUploadSuccessful,
                                     ContextUploadStatus::kUploadFailed,
                                     ContextUploadStatus::kUploadExpired,
                                     ContextUploadStatus::kUploadReplaced)));

TEST_F(ContextualSearchMetricsRecorderTest, ToolModeShown) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().RecordToolModeShown(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  DestructMetricsRecorder();
  histogram_tester().ExpectUniqueSample(kContextualSearchToolModeShown,
                                        omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
                                        1);
  histogram_tester().ExpectUniqueSample(kContextualSearchKeyedToolShown,
                                        omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
                                        1);
}

TEST_F(ContextualSearchMetricsRecorderTest, ModelModeShown) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().RecordModelModeShown(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  DestructMetricsRecorder();
  histogram_tester().ExpectUniqueSample(
      kContextualSearchModelModeShown,
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchKeyedModelShown,
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, FileTypesOnSessionEnd) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().RecordFileTypesOnSessionEnd({lens::MimeType::kPdf},
                                        /*navigated=*/true);
  DestructMetricsRecorder();
  histogram_tester().ExpectUniqueSample(
      kContextualSearchSessionEndNavigationResultPdf, true, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, ActiveModesOnSessionEnd) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().RecordActiveModesOnSessionEnd(
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO,
      /*navigated=*/true);
  metrics().RecordActiveModesOnSessionEnd(
      omnibox::ToolMode::TOOL_MODE_CANVAS,
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR,
      /*navigated=*/false);
  DestructMetricsRecorder();
  histogram_tester().ExpectUniqueSample(
      kContextualSearchSessionEndNavigatedToolMode,
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchSessionEndAbandonedToolMode,
      omnibox::ToolMode::TOOL_MODE_CANVAS, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchSessionEndNavigatedModelMode,
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchSessionEndAbandonedModelMode,
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchSessionEndNavigatedKeyedTool,
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchSessionEndAbandonedKeyedTool,
      omnibox::ToolMode::TOOL_MODE_CANVAS, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchSessionEndNavigatedKeyedModel,
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, 1);
  histogram_tester().ExpectUniqueSample(
      kContextualSearchSessionEndAbandonedKeyedModel,
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, NavigationResult) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().RecordNavigationResult(/*navigated=*/true);
  CreateMetricsRecorder();
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().RecordNavigationResult(/*navigated=*/false);
  DestructMetricsRecorder();
  histogram_tester().ExpectUniqueSample(kContextualSearchEntrypointNavigated,
                                        ContextualSearchSource::kUnknown, 1);
  histogram_tester().ExpectUniqueSample(kContextualSearchEntrypointAbandoned,
                                        ContextualSearchSource::kUnknown, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, FunnelMetrics) {
  metrics().NotifySessionStateChanged(SessionState::kSessionStarted);
  metrics().ActivateMetricsFunnel("AiMode");
  metrics().ActivateMetricsFunnel("DeepSearch");

  // Simulate file uploads.
  metrics().OnContextUploadStatusChanged(
      lens::MimeType::kPdf, ContextUploadStatus::kProcessing, std::nullopt);
  metrics().OnContextUploadStatusChanged(lens::MimeType::kPdf,
                                         ContextUploadStatus::kUploadSuccessful,
                                         std::nullopt);
  metrics().OnContextUploadStatusChanged(
      lens::MimeType::kImage, ContextUploadStatus::kProcessing, std::nullopt);
  metrics().OnContextUploadStatusChanged(lens::MimeType::kImage,
                                         ContextUploadStatus::kUploadFailed,
                                         ContextUploadErrorType::kServerError);

  // Simulate query submission.
  metrics().NotifyQuerySubmitted(/*has_tab_context=*/true,
                                 /*has_non_tab_context=*/true,
                                 /*query_text_length=*/100,
                                 /*file_count=*/2,
                                 /*has_drive_context=*/false);
  metrics().NotifySessionStateChanged(SessionState::kNavigationOccurred);

  DestructMetricsRecorder();

  // Check funnel-specific histograms.
  histogram_tester().ExpectBucketCount(
      "ContextualSearch.Query.TextLength.FunnelMetrics.AiMode.Unknown", 100,
      1);
  histogram_tester().ExpectBucketCount(
      "ContextualSearch.Query.TextLength.FunnelMetrics.DeepSearch.Unknown",
      100, 1);
  histogram_tester().ExpectBucketCount(
      "ContextualSearch.Query.FileCount.FunnelMetrics.AiMode.Unknown", 2, 1);
  histogram_tester().ExpectBucketCount(
      "ContextualSearch.Query.FileCount.FunnelMetrics.DeepSearch.Unknown", 2,
      1);
  histogram_tester().ExpectBucketCount(
      "ContextualSearch.Session.QueryCount.FunnelMetrics.AiMode.Unknown", 1,
      1);
  histogram_tester().ExpectBucketCount(
      "ContextualSearch.Session.QueryCount.FunnelMetrics.DeepSearch.Unknown",
      1, 1);

  // File upload metrics for AiMode funnel.
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Session.File.Browser.UploadAttemptCount.FunnelMetrics."
      "AiMode.Unknown",
      2, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Session.File.Browser.UploadAttemptCount.FunnelMetrics."
      "Pdf.AiMode.Unknown",
      1, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Session.File.Browser.UploadAttemptCount.FunnelMetrics."
      "Image.AiMode.Unknown",
      1, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Session.File.Browser.UploadSuccessCount.FunnelMetrics."
      "AiMode.Unknown",
      1, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Session.File.Browser.UploadSuccessCount.FunnelMetrics."
      "Pdf.AiMode.Unknown",
      1, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Session.File.Browser.UploadFailureCount.FunnelMetrics."
      "AiMode.Unknown",
      1, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Session.File.Browser.UploadFailureCount.FunnelMetrics."
      "Image.AiMode.Unknown",
      1, 1);

  // File upload metrics for DeepSearch funnel.
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Session.File.Browser.UploadAttemptCount.FunnelMetrics."
      "DeepSearch.Unknown",
      2, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Session.File.Browser.UploadAttemptCount.FunnelMetrics."
      "Pdf.DeepSearch.Unknown",
      1, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Session.File.Browser.UploadAttemptCount.FunnelMetrics."
      "Image.DeepSearch.Unknown",
      1, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Session.File.Browser.UploadSuccessCount.FunnelMetrics."
      "DeepSearch.Unknown",
      1, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Session.File.Browser.UploadSuccessCount.FunnelMetrics."
      "Pdf.DeepSearch.Unknown",
      1, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Session.File.Browser.UploadFailureCount.FunnelMetrics."
      "DeepSearch.Unknown",
      1, 1);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.Session.File.Browser.UploadFailureCount.FunnelMetrics."
      "Image.DeepSearch.Unknown",
      1, 1);
}

TEST_F(ContextualSearchMetricsRecorderTest, DynamicAimFulfillmentDestination) {
  metrics().RecordDynamicAimFulfillmentDestination(
      ContextualSearchDynamicAimFulfillmentDestination::kSrp);
  metrics().RecordDynamicAimFulfillmentDestination(
      ContextualSearchDynamicAimFulfillmentDestination::kAim);

  histogram_tester().ExpectBucketCount(
      "ContextualSearch.DynamicAimFulfillment.Destination.Unknown",
      ContextualSearchDynamicAimFulfillmentDestination::kSrp, 1);
  histogram_tester().ExpectBucketCount(
      "ContextualSearch.DynamicAimFulfillment.Destination.Unknown",
      ContextualSearchDynamicAimFulfillmentDestination::kAim, 1);
  histogram_tester().ExpectTotalCount(
      "ContextualSearch.DynamicAimFulfillment.Destination.Unknown", 2);

  metrics().UpdateContextualSearchSource(ContextualSearchSource::kNewTabPage);
  metrics().RecordDynamicAimFulfillmentDestination(
      ContextualSearchDynamicAimFulfillmentDestination::kSrp);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.DynamicAimFulfillment.Destination.NewTabPage",
      ContextualSearchDynamicAimFulfillmentDestination::kSrp, 1);

  metrics().UpdateContextualSearchSource(ContextualSearchSource::kOmnibox);
  metrics().RecordDynamicAimFulfillmentDestination(
      ContextualSearchDynamicAimFulfillmentDestination::kAim);
  histogram_tester().ExpectUniqueSample(
      "ContextualSearch.DynamicAimFulfillment.Destination.Omnibox",
      ContextualSearchDynamicAimFulfillmentDestination::kAim, 1);
}

}  // namespace contextual_search

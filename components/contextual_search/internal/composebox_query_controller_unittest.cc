// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/contextual_search/internal/composebox_query_controller.h"

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include "base/base64url.h"
#include "base/memory/raw_ref.h"
#include "base/numerics/safe_conversions.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/icu_test_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/repeating_test_future.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "base/version_info/channel.h"
#include "components/contextual_search/internal/test_composebox_query_controller.h"
#include "components/contextual_tasks/public/features.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_bitmap_processing.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/lens/lens_request_construction.h"
#include "components/lens/lens_url_utils.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/composebox/composebox_query.mojom.h"
#include "components/search_engines/search_engines_test_environment.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/variations/variations_client.h"
#include "net/base/net_errors.h"
#include "net/base/url_util.h"
#include "services/data_decoder/public/cpp/test_support/in_process_data_decoder.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/lens_server_proto/added_inputs.pb.h"
#include "third_party/lens_server_proto/aim_communication.pb.h"
#include "third_party/lens_server_proto/lens_overlay_contextual_inputs.pb.h"
#include "third_party/lens_server_proto/lens_overlay_lens_file.pb.h"
#include "third_party/lens_server_proto/lens_overlay_platform.pb.h"
#include "third_party/lens_server_proto/lens_overlay_server.pb.h"
#include "third_party/lens_server_proto/lens_overlay_service_deps.pb.h"
#include "third_party/lens_server_proto/lens_overlay_surface.pb.h"
#include "third_party/lens_server_proto/lens_overlay_visual_search_interaction_data.pb.h"
#include "third_party/lens_server_proto/modality_chip_props.pb.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/image/image_skia_operations.h"

#if !BUILDFLAG(IS_IOS)
#include "ui/gfx/codec/jpeg_codec.h"
#endif  // !BUILDFLAG(IS_IOS)

constexpr char kContextualInputsParameterKey[] = "cinpts";
constexpr char kQuerySubmissionTimeQueryParameter[] = "qsubts";
constexpr char kClientUploadDurationQueryParameter[] = "cud";
constexpr char kSessionIdQueryParameterKey[] = "gsessionid";
constexpr char kSearchModeQueryParameterKey[] = "udm";
constexpr char kVariationsHeaderKey[] = "X-Client-Data";
constexpr char kTestUser[] = "test_user@gmail.com";
constexpr char kTestSearchSessionId[] = "test_search_session_id";
constexpr char kTestServerSessionId[] = "test_server_session_id";
constexpr char kLocale[] = "en-US";
constexpr char kRegion[] = "US";
constexpr char kTimeZone[] = "America/Los_Angeles";
constexpr char kRequestIdParameterKey[] = "vsrid";
constexpr char kAimMultiContextQueryParameter[] = "amc";
constexpr char kVisualSearchInteractionDataParameterKey[] = "vsint";
constexpr char kAddedInputsParameterKey[] = "aai";
constexpr char kLnsSurfaceParameterKey[] = "lns_surface";
constexpr char kLnsSurfaceParameterValue[] = "42";
constexpr char kVisualInputTypeQueryParameter[] = "vit";
constexpr char kLnsModeQueryParameterKey[] = "lns_mode";
constexpr char kTestCellAddress[] = "test_cell_address";
constexpr char kTestServerAddress[] = "test_server_address";
constexpr char kAimUdmQueryParameterValue[] = "50";
constexpr char kMultimodalUdmQueryParameterValue[] = "24";
constexpr char kUnimodalUdmQueryParameterValue[] = "26";

#if BUILDFLAG(IS_ANDROID)
constexpr lens::CompressionType kExpectedPdfCompressionType =
    lens::CompressionType::UNCOMPRESSED;
#else
constexpr lens::CompressionType kExpectedPdfCompressionType =
    lens::CompressionType::ZSTD;
#endif  // !BUILDFLAG(IS_ANDROID)

base::Time kTestQueryStartTime =
    base::Time::FromMillisecondsSinceUnixEpoch(1000);

namespace contextual_search {

using ContextUploadStatusTuple =
    std::tuple<base::UnguessableToken,
               lens::MimeType,
               ContextUploadStatus,
               std::optional<ContextUploadErrorType>>;
using CreateSearchUrlRequestInfo =
    ComposeboxQueryController::CreateSearchUrlRequestInfo;
using CreateClientToAimRequestInfo =
    ComposeboxQueryController::CreateClientToAimRequestInfo;

using base::test::EqualsProto;

namespace {

// Observer that synchronously deletes the file from the controller when
// notified of `status_to_delete_file_on`, matching platform composebox UI
// observers (such as iOS and Android) on failed or expired uploads.
class DeleteFileOnStatusObserver
    : public ComposeboxQueryController::ContextUploadStatusObserver {
 public:
  DeleteFileOnStatusObserver(ComposeboxQueryController& controller,
                             ContextUploadStatus status_to_delete_file_on)
      : controller_(controller),
        status_to_delete_file_on_(status_to_delete_file_on) {
    controller_->AddObserver(this);
  }
  ~DeleteFileOnStatusObserver() override { controller_->RemoveObserver(this); }

  int num_deleted_files() const { return num_deleted_files_; }

  // ComposeboxQueryController::ContextUploadStatusObserver:
  void OnContextUploadStatusChanged(
      const base::UnguessableToken& context_token,
      lens::MimeType mime_type,
      ContextUploadStatus context_upload_status,
      const std::optional<ContextUploadErrorType>& error_type) override {
    if (context_upload_status == status_to_delete_file_on_ &&
        controller_->DeleteFile(context_token)) {
      ++num_deleted_files_;
    }
  }

 private:
  const raw_ref<ComposeboxQueryController> controller_;
  const ContextUploadStatus status_to_delete_file_on_;
  int num_deleted_files_ = 0;
};

}  // namespace

class ComposeboxQueryControllerTest
    : public testing::Test,
      public ComposeboxQueryController::ContextUploadStatusObserver {
 public:
  using QueryControllerState =
      TestComposeboxQueryController::QueryControllerState;

  ComposeboxQueryControllerTest() = default;
  ~ComposeboxQueryControllerTest() override = default;

  void CreateController(
      bool send_lns_surface,
      bool suppress_lns_surface_param_if_no_image = true,
      bool enable_viewport_images = true,
      bool use_separate_request_ids_for_viewport_images = false,
      bool enable_cluster_info_ttl = false,
      bool prioritize_suggestions_for_the_first_attached_document = false,
      bool attach_page_title_and_url_to_suggest_requests = false,
      bool enable_send_vit_for_single_context_next_queries = true,
      bool enable_send_raw_file_media_types = false,
      bool enable_only_send_aai_for_modality_chips = true,
      std::optional<bool> exclude_raw_and_drive_files = std::nullopt,
      bool enable_contextual_tasks_upload_chunking = false,
      bool enable_non_blocking_url_navigation = false) {
    scoped_feature_list_.Reset();
    std::vector<base::test::FeatureRefAndParams> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;

    if (enable_non_blocking_url_navigation) {
      enabled_features.push_back(
          {contextual_tasks::kContextualTasksNonBlockingUrlNavigation, {}});
    } else {
      disabled_features.push_back(
          contextual_tasks::kContextualTasksNonBlockingUrlNavigation);
    }

    if (use_separate_request_ids_for_viewport_images) {
      enabled_features.push_back(
          {lens::features::kLensUseSeparateRequestIdForViewportImages, {}});
    } else {
      disabled_features.push_back(
          lens::features::kLensUseSeparateRequestIdForViewportImages);
    }

    if (enable_send_vit_for_single_context_next_queries) {
      enabled_features.push_back(
          {lens::features::kLensSendVitForSingleContextNextQueries, {}});
    } else {
      disabled_features.push_back(
          lens::features::kLensSendVitForSingleContextNextQueries);
    }

    if (enable_send_raw_file_media_types) {
      enabled_features.push_back(
          {lens::features::kLensSendRawFileMediaTypes, {}});
    } else {
      disabled_features.push_back(lens::features::kLensSendRawFileMediaTypes);
    }

    if (enable_only_send_aai_for_modality_chips) {
      base::FieldTrialParams params;
      if (exclude_raw_and_drive_files.has_value()) {
        params["exclude_raw_and_drive_files"] =
            *exclude_raw_and_drive_files ? "true" : "false";
      }
      enabled_features.push_back(
          {lens::features::kLensOnlySendAaiForModalityChips, params});
    } else {
      disabled_features.push_back(
          lens::features::kLensOnlySendAaiForModalityChips);
    }

    if (enable_contextual_tasks_upload_chunking) {
      enabled_features.push_back(
          {contextual_tasks::kContextualTasksUploadChunking, {}});
    } else {
      disabled_features.push_back(
          contextual_tasks::kContextualTasksUploadChunking);
    }

    scoped_feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                       disabled_features);

    // Create the config params.
    auto config_params =
        std::make_unique<ContextualSearchContextController::ConfigParams>();
    config_params->send_lns_surface = send_lns_surface;
    config_params->suppress_lns_surface_param_if_no_image =
        suppress_lns_surface_param_if_no_image;
    config_params->enable_viewport_images = enable_viewport_images;
    config_params->prioritize_suggestions_for_the_first_attached_document =
        prioritize_suggestions_for_the_first_attached_document;
    config_params->attach_page_title_and_url_to_suggest_requests =
        attach_page_title_and_url_to_suggest_requests;

    // Create the controller.
    controller_ = std::make_unique<TestComposeboxQueryController>(
        identity_manager(), shared_url_loader_factory_,
        version_info::Channel::UNKNOWN, kLocale, template_url_service(),
        fake_variations_client_.get(), std::move(config_params),
        enable_cluster_info_ttl);
    controller_->AddObserver(this);

    // Initialize the cluster info response.
    lens::LensOverlayServerClusterInfoResponse cluster_info_response;
    cluster_info_response.set_search_session_id(kTestSearchSessionId);
    cluster_info_response.set_server_session_id(kTestServerSessionId);
    cluster_info_response.mutable_routing_info()->set_cell_address(
        kTestCellAddress);
    cluster_info_response.mutable_routing_info()->set_server_address(
        kTestServerAddress);
    controller_->set_fake_cluster_info_response(cluster_info_response);

    controller().set_on_query_controller_state_changed_callback(
        base::BindRepeating(
            &ComposeboxQueryControllerTest::OnQueryControllerStateChanged,
            base::Unretained(this)));
  }

  void SetUp() override {
    shared_url_loader_factory_ =
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_factory_);

    in_process_data_decoder_ =
        std::make_unique<data_decoder::test::InProcessDataDecoder>();

    fake_variations_client_ = std::make_unique<FakeVariationsClient>();
    CreateController(/*send_lns_surface=*/false);
  }

  void TearDown() override {
    if (controller_) {
      controller_->RemoveObserver(this);
    }
    while (!controller_state_future_.IsEmpty()) {
      controller_state_future_.Take();
    }
    while (!context_upload_status_future_.IsEmpty()) {
      context_upload_status_future_.Take();
    }
  }

  void WaitForClusterInfo(QueryControllerState expected_state =
                              QueryControllerState::kClusterInfoReceived,
                          int fetch_request_count = 1) {
    EXPECT_EQ(QueryControllerState::kAwaitingClusterInfoResponse,
              controller_state_future_.Take());

    EXPECT_EQ(expected_state, controller_state_future_.Take());
    EXPECT_EQ(expected_state, controller().query_controller_state());

    EXPECT_EQ(controller().num_cluster_info_fetch_requests_sent(),
              fetch_request_count);
    // The cluster info request should have the cors variations header.
    EXPECT_THAT(controller().last_sent_cors_exempt_headers(),
                testing::Contains(kVariationsHeaderKey));
  }

  void StartPdfFileUploadFlow(
      const base::UnguessableToken& file_token,
      const std::vector<uint8_t>& file_data,
      std::optional<int64_t> context_id = std::nullopt) {
    std::unique_ptr<lens::ContextualInputData> input_data =
        std::make_unique<lens::ContextualInputData>();
    input_data->primary_content_type = lens::MimeType::kPdf;
    input_data->context_input = std::vector<lens::ContextualInput>();
    input_data->context_input->push_back(
        lens::ContextualInput(file_data, lens::MimeType::kPdf));
    input_data->context_id = context_id;
    input_data->upload_type = lens::LensOverlayContextualInputUploadType::
        CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;

    controller().StartFileUploadFlow(file_token, std::move(input_data),
                                     /*image_options=*/std::nullopt);
  }

  void StartPdfRawFileUploadFlow(const base::UnguessableToken& file_token,
                                 const std::vector<uint8_t>& file_data) {
    std::unique_ptr<lens::ContextualInputData> input_data =
        std::make_unique<lens::ContextualInputData>();
    input_data->primary_content_type = lens::MimeType::kUnknown;
    input_data->mime_type_string = "application/pdf";
    input_data->context_input = std::vector<lens::ContextualInput>();
    input_data->context_input->push_back(
        lens::ContextualInput(file_data, lens::MimeType::kUnknown));
    input_data->upload_type = lens::LensOverlayContextualInputUploadType::
        CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;

    controller().StartFileUploadFlow(file_token, std::move(input_data),
                                     /*image_options=*/std::nullopt);
  }

  void StartImageFileUploadFlow(
      const base::UnguessableToken& file_token,
      const std::vector<uint8_t>& file_data,
      std::optional<lens::ImageEncodingOptions> image_options = std::nullopt,
      std::optional<int64_t> context_id = std::nullopt) {
    std::unique_ptr<lens::ContextualInputData> input_data =
        std::make_unique<lens::ContextualInputData>();
    input_data->primary_content_type = lens::MimeType::kImage;
    input_data->context_input = std::vector<lens::ContextualInput>();
    input_data->context_input->push_back(
        lens::ContextualInput(file_data, lens::MimeType::kImage));
    input_data->context_id = context_id;
    input_data->upload_type = lens::LensOverlayContextualInputUploadType::
        CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;

    controller().StartFileUploadFlow(file_token, std::move(input_data),
                                     image_options);
  }

  void StartModalityChipUploadFlow(
      const base::UnguessableToken& file_token,
      const lens::ModalityChipProps& modality_chip_props) {
    std::unique_ptr<lens::ContextualInputData> input_data =
        std::make_unique<lens::ContextualInputData>();
    input_data->modality_chip_props = modality_chip_props;

    controller().StartFileUploadFlow(file_token, std::move(input_data),
                                     /*image_options=*/std::nullopt);
  }

  void WaitForFileUpload(
      const base::UnguessableToken& file_token,
      lens::MimeType mime_type,
      ContextUploadStatus expected_status =
          ContextUploadStatus::kUploadSuccessful,
      std::optional<ContextUploadErrorType> expected_error_type = std::nullopt,
      bool expect_suggest_signals_ready = true,
      bool expect_upload_started = true) {
    ContextUploadStatusTuple processing_file_upload_status =
        context_upload_status_future_.Take();
    EXPECT_EQ(file_token, std::get<0>(processing_file_upload_status));
    EXPECT_EQ(mime_type, std::get<1>(processing_file_upload_status));
    EXPECT_EQ(ContextUploadStatus::kProcessing,
              std::get<2>(processing_file_upload_status));
    EXPECT_EQ(std::nullopt, std::get<3>(processing_file_upload_status));

    if (expect_suggest_signals_ready) {
      ContextUploadStatusTuple processing_suggest_file_upload_status =
          context_upload_status_future_.Take();
      EXPECT_EQ(file_token, std::get<0>(processing_suggest_file_upload_status));
      EXPECT_EQ(mime_type, std::get<1>(processing_suggest_file_upload_status));
      EXPECT_EQ(ContextUploadStatus::kProcessingSuggestSignalsReady,
                std::get<2>(processing_suggest_file_upload_status));
      EXPECT_EQ(std::nullopt,
                std::get<3>(processing_suggest_file_upload_status));
    }

    if (expected_status != ContextUploadStatus::kValidationFailed &&
        expect_upload_started) {
      // For client-side validation failures, the state will never change to
      // kUploadStarted.
      ContextUploadStatusTuple upload_started_file_upload_status =
          context_upload_status_future_.Take();
      EXPECT_EQ(file_token, std::get<0>(upload_started_file_upload_status));
      EXPECT_EQ(mime_type, std::get<1>(upload_started_file_upload_status));
      EXPECT_EQ(ContextUploadStatus::kUploadStarted,
                std::get<2>(upload_started_file_upload_status));
      EXPECT_EQ(std::nullopt, std::get<3>(upload_started_file_upload_status));
    }

    ContextUploadStatusTuple final_file_upload_status =
        context_upload_status_future_.Take();
    EXPECT_EQ(file_token, std::get<0>(final_file_upload_status));
    EXPECT_EQ(mime_type, std::get<1>(final_file_upload_status));
    EXPECT_EQ(expected_status, std::get<2>(final_file_upload_status));
    EXPECT_EQ(expected_error_type, std::get<3>(final_file_upload_status));

    if (expected_status == ContextUploadStatus::kValidationFailed ||
        (!expect_upload_started &&
         expected_status == ContextUploadStatus::kUploadFailed)) {
      // For client-side validation failures or early upload failures
      // (like failing to fetch cluster info), the file upload request will not
      // be sent.
      EXPECT_EQ(controller().num_file_upload_requests_sent(), 0);
    } else {
      EXPECT_GT(controller().num_file_upload_requests_sent() +
                    controller().num_chunk_upload_requests_sent(),
                0);
      EXPECT_THAT(GetGsessionIdFromUrl(controller().last_sent_fetch_url()),
                  testing::Optional(std::string(kTestServerSessionId)));
      // The file upload request should have the cors variations header.
      EXPECT_THAT(controller().last_sent_cors_exempt_headers(),
                  testing::Contains(kVariationsHeaderKey));
    }
  }

  // Initialize controller.
  void StartSession() {
    controller().InitializeIfNeeded();
  }

  base::UnguessableToken UploadSimpleTestAttachment(lens::MimeType mime_type) {
    // Act: Start the file upload flow.
    auto file_token = base::UnguessableToken::Create();
    switch (mime_type) {
      case lens::MimeType::kPdf: {
        StartPdfFileUploadFlow(file_token,
                               /*file_data=*/std::vector<uint8_t>());
        WaitForFileUpload(file_token, mime_type);
        break;
      }

      case lens::MimeType::kImage: {
        lens::ImageEncodingOptions image_options{.max_size = 1000,
                                                 .max_height = 10,
                                                 .max_width = 10,
                                                 .compression_quality = 10};
        StartImageFileUploadFlow(file_token, GetSimpleJPGBytes(),
                                 image_options);
        // NOTE: WaitForFileUpload() never completes/hangs the test.
        break;
      }

      case lens::MimeType::kAnnotatedPageContent: {
        auto input_data = std::make_unique<lens::ContextualInputData>();
        input_data->primary_content_type =
            lens::MimeType::kAnnotatedPageContent;
        input_data->context_input = std::vector<lens::ContextualInput>();
        input_data->page_url = GURL("https://page.url");
        input_data->page_title = "Page Title";
        input_data->context_input->emplace_back(lens::ContextualInput(
            std::vector<uint8_t>(), lens::MimeType::kAnnotatedPageContent));
        input_data->is_page_context_eligible = true;
        controller().StartFileUploadFlow(file_token, std::move(input_data),
                                         std::nullopt);
        WaitForFileUpload(file_token, mime_type);
        break;
      }

      default:
        EXPECT_TRUE(false) << "Unsupported Lens MIME Type";
    }

    if (controller().query_controller_state() !=
        QueryControllerState::kClusterInfoReceived) {
      WaitForClusterInfo();
    }

    // Assert: Validate file upload request and status changes.
    EXPECT_TRUE(controller().GetFileInfoForTesting(file_token));
    return file_token;
  }

  std::string GetEncodedRequestInfoForToken(
      const base::UnguessableToken& token) {
    std::optional<lens::LensOverlayRequestId> request_id =
        controller().GetFileInfoForTesting(token)->GetRequestIdForTesting();
    if (!request_id.has_value()) {
      return "";
    }
    return lens::Base64EncodeRequestId(*request_id);
  }

  TestComposeboxQueryController& controller() { return *controller_; }

  void OnQueryControllerStateChanged(QueryControllerState new_state) {
    controller_state_future_.AddValue(new_state);
  }

  // ComposeboxQueryController::ContextUploadStatusObserver:
  void OnContextUploadStatusChanged(
      const base::UnguessableToken& context_token,
      lens::MimeType mime_type,
      ContextUploadStatus context_upload_status,
      const std::optional<ContextUploadErrorType>& error_type) override {
    context_upload_status_future_.AddValue(context_token, mime_type,
                                           context_upload_status, error_type);
  }

#if !BUILDFLAG(IS_IOS)
  std::vector<uint8_t> CreateJPGBytes(int width, int height) {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(width, height);
    bitmap.eraseColor(SK_ColorRED);  // Fill with a solid color
    auto image_bytes = gfx::JPEGCodec::Encode(bitmap, 100);
    return image_bytes.value();
  }
#endif  // !BUILDFLAG(IS_IOS)

  std::vector<uint8_t> GetSimpleJPGBytes() {
    // Returns 1x1 progressive jpg image.
    // https://stackoverflow.com/questions/2253404
    return {
        0xFF, 0xD8, 0xFF, 0xDB, 0x00, 0x43, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01,
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0xFF,
        0xC2, 0x00, 0x0B, 0x08, 0x00, 0x01, 0x00, 0x01, 0x01, 0x01, 0x11, 0x00,
        0xFF, 0xC4, 0x00, 0x14, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0xFF, 0xDA,
        0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x00, 0x01, 0x3F, 0xFF, 0xD9,
    };
  }

  lens::LensOverlayRequestId DecodeRequestIdFromVsrid(std::string vsrid_param) {
    std::string serialized_proto;
    EXPECT_TRUE(base::Base64UrlDecode(
        vsrid_param, base::Base64UrlDecodePolicy::DISALLOW_PADDING,
        &serialized_proto));
    lens::LensOverlayRequestId proto;
    EXPECT_TRUE(proto.ParseFromString(serialized_proto));
    return proto;
  }

  std::optional<lens::LensOverlayRequestId> GetRequestIdFromUrl(
      std::string url_string) {
    GURL url = GURL(url_string);
    std::string vsrid_param;
    bool has_vsrid_param =
        net::GetValueForKeyInQuery(url, kRequestIdParameterKey, &vsrid_param);
    if (!has_vsrid_param) {
      return std::nullopt;
    }
    return DecodeRequestIdFromVsrid(vsrid_param);
  }

  lens::LensOverlayContextualInputs GetContextualInputsFromUrl(
      std::string url_string) {
    GURL url = GURL(url_string);
    std::string contextual_inputs_param;
    EXPECT_TRUE(net::GetValueForKeyInQuery(url, kContextualInputsParameterKey,
                                           &contextual_inputs_param));
    std::string serialized_proto;
    EXPECT_TRUE(base::Base64UrlDecode(
        contextual_inputs_param, base::Base64UrlDecodePolicy::DISALLOW_PADDING,
        &serialized_proto));
    lens::LensOverlayContextualInputs proto;
    EXPECT_TRUE(proto.ParseFromString(serialized_proto));
    return proto;
  }

  lens::LensOverlayVisualSearchInteractionData GetVsintFromUrl(
      const GURL& url) {
    std::string vsint_param;
    EXPECT_TRUE(net::GetValueForKeyInQuery(
        url, kVisualSearchInteractionDataParameterKey, &vsint_param));
    std::string serialized_proto;
    EXPECT_TRUE(base::Base64UrlDecode(
        vsint_param, base::Base64UrlDecodePolicy::DISALLOW_PADDING,
        &serialized_proto));
    lens::LensOverlayVisualSearchInteractionData proto;
    EXPECT_TRUE(proto.ParseFromString(serialized_proto));
    return proto;
  }

  std::optional<lens::AddedInputs> GetAddedInputsFromUrl(const GURL& url) {
    std::string added_inputs_param;
    bool has_added_inputs_param = net::GetValueForKeyInQuery(
        url, kAddedInputsParameterKey, &added_inputs_param);
    if (!has_added_inputs_param) {
      return std::nullopt;
    }
    std::string serialized_proto;
    EXPECT_TRUE(base::Base64UrlDecode(
        added_inputs_param, base::Base64UrlDecodePolicy::DISALLOW_PADDING,
        &serialized_proto));
    lens::AddedInputs proto;
    EXPECT_TRUE(proto.ParseFromString(serialized_proto));
    return proto;
  }

  // Creates the search URL for the query "hello" with `type`.
  GURL CreateSearchUrlForType(
      ComposeboxQueryController::SearchUrlType type,
      std::vector<base::UnguessableToken> file_tokens = {},
      std::map<std::string, std::string> additional_params = {}) {
    auto search_url_request_info =
        std::make_unique<CreateSearchUrlRequestInfo>();
    search_url_request_info->query_text = "hello";
    search_url_request_info->query_start_time = kTestQueryStartTime;
    search_url_request_info->search_url_type = type;
    search_url_request_info->file_tokens = std::move(file_tokens);
    search_url_request_info->additional_params = std::move(additional_params);
    base::test::TestFuture<GURL> url_future;
    controller().CreateSearchUrl(std::move(search_url_request_info),
                                 url_future.GetCallback());
    return url_future.Take();
  }

  std::unique_ptr<CreateSearchUrlRequestInfo> CreateRegionSearchUrlRequestInfo(
      const base::UnguessableToken& file_token,
      base::OnceCallback<void(lens::LensOverlayInteractionResponse)> callback) {
    auto search_url_request_info =
        std::make_unique<CreateSearchUrlRequestInfo>();
    search_url_request_info->query_text = "hello";
    search_url_request_info->search_url_type =
        ComposeboxQueryController::SearchUrlType::kStandard;
    search_url_request_info->query_start_time = kTestQueryStartTime;
    search_url_request_info->lens_overlay_selection_type =
        lens::LensOverlaySelectionType::REGION_SEARCH;
    search_url_request_info->image_crop = lens::ImageCrop();
    search_url_request_info->image_crop->mutable_zoomed_crop()
        ->mutable_crop()
        ->set_coordinate_type(lens::CoordinateType::NORMALIZED);
    search_url_request_info->image_crop->mutable_zoomed_crop()->set_zoom(1);
    search_url_request_info->image_crop->mutable_zoomed_crop()
        ->set_parent_height(25);
    search_url_request_info->file_tokens.push_back(file_token);
    search_url_request_info->client_logs = lens::LensOverlayClientLogs();
    search_url_request_info->interaction_response_callback =
        std::move(callback);
    return search_url_request_info;
  }

 protected:
  signin::IdentityTestEnvironment* identity_test_env() {
    return &identity_test_env_;
  }

  signin::IdentityManager* identity_manager() {
    return identity_test_env_.identity_manager();
  }

  TemplateURLService* template_url_service() {
    return search_engines_test_environment_.template_url_service();
  }

  // Returns an AccessTokenInfo with valid information that can be used for
  // completing access token requests.
  const signin::AccessTokenInfo& access_token_info() const {
    return access_token_info_;
  }

  // Returns the gsessionid parameter from the given url.
  std::optional<std::string> GetGsessionIdFromUrl(GURL url) {
    std::string gsessionid_param;
    bool has_gsessionid_param = net::GetValueForKeyInQuery(
        url, kSessionIdQueryParameterKey, &gsessionid_param);
    if (has_gsessionid_param) {
      return gsessionid_param;
    }
    return std::nullopt;
  }

  // Returns the task environment.
  base::test::TaskEnvironment& task_environment() { return task_environment_; }

  void ResetController() { controller_.reset(); }

  base::test::RepeatingTestFuture<QueryControllerState>
      controller_state_future_;
  base::test::RepeatingTestFuture<base::UnguessableToken,
                                  lens::MimeType,
                                  ContextUploadStatus,
                                  std::optional<ContextUploadErrorType>>
      context_upload_status_future_;

 private:
  base::test::ScopedRestoreDefaultTimezone scoped_timezone_{kTimeZone};
  base::test::ScopedRestoreICUDefaultLocale scoped_locale_{kLocale};
  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  search_engines::SearchEnginesTestEnvironment search_engines_test_environment_;
  network::TestURLLoaderFactory test_factory_;
  signin::IdentityTestEnvironment identity_test_env_;
  scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory_;
  std::unique_ptr<FakeVariationsClient> fake_variations_client_;
  std::unique_ptr<TestComposeboxQueryController> controller_;
  std::unique_ptr<data_decoder::test::InProcessDataDecoder>
      in_process_data_decoder_;
  signin::AccessTokenInfo access_token_info_{"access_token", base::Time::Max(),
                                             "id_token"};
};

TEST_F(ComposeboxQueryControllerTest,
       InitializeIfNeededDoesNotIssueClusterInfoRequest) {
  // Arrange: Enable the lazy fetch feature.
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      contextual_tasks::kContextualTasksLazyFetchClusterInfo);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Assert: No cluster info request is made.
  EXPECT_TRUE(controller_state_future_.IsEmpty());
  EXPECT_EQ(QueryControllerState::kOff, controller().query_controller_state());
}

TEST_F(ComposeboxQueryControllerTest,
       InitializeIfNeededIssuesClusterInfoRequestWhenLazyFetchDisabled) {
  // Arrange: Disable the lazy fetch feature.
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndDisableFeature(
      contextual_tasks::kContextualTasksLazyFetchClusterInfo);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();
}

TEST_F(ComposeboxQueryControllerTest,
       StartFileUploadFlowIssuesClusterInfoRequestIfOff) {
  // Arrange: Enable the lazy fetch feature.
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      contextual_tasks::kContextualTasksLazyFetchClusterInfo);

  // Act: Start file upload flow without calling InitializeIfNeeded.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();
}

TEST_F(ComposeboxQueryControllerTest,
       InitializeIfNeededIssuesClusterInfoRequestWithOAuth) {
  // Make primary account available.
  identity_test_env()->MakePrimaryAccountAvailable(
      kTestUser, signin::ConsentLevel::kSignin);

  // Act: Start the session.
  controller().InitializeIfNeeded();
  controller().TriggerFetchClusterInfo();
  identity_test_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      access_token_info().token, access_token_info().expiration_time,
      access_token_info().id_token);

  // Assert: Validate cluster info request and state changes
  WaitForClusterInfo();
}

TEST_F(ComposeboxQueryControllerTest,
       InitializeIfNeededIssuesClusterInfoRequestFailure) {
  // Simulate an error in the cluster info request.
  controller().set_next_cluster_info_request_should_return_error(true);

  // Act: Start the session.
  controller().InitializeIfNeeded();
  controller().TriggerFetchClusterInfo();

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo(
      /*expected_state=*/QueryControllerState::kClusterInfoInvalid);
}

TEST_F(ComposeboxQueryControllerTest, SetIsBackgroundedSuspendsPolling) {
  // Act: Initialize session and immediately background.
  controller().InitializeIfNeeded();
  controller().TriggerFetchClusterInfo();

  EXPECT_EQ(QueryControllerState::kAwaitingClusterInfoResponse,
            controller().query_controller_state());

  controller().SetIsBackgrounded(true);

  // Assert: Moves to invalid state (polling broken).
  EXPECT_EQ(QueryControllerState::kClusterInfoInvalid,
            controller().query_controller_state());

  task_environment().FastForwardBy(base::Seconds(30));

  // Assert: Remains invalid (no new poll).
  EXPECT_EQ(QueryControllerState::kClusterInfoInvalid,
            controller().query_controller_state());

  // Act: Foreground.
  controller().SetIsBackgrounded(false);

  // Assert: Resumes polling.
  EXPECT_EQ(QueryControllerState::kAwaitingClusterInfoResponse,
            controller().query_controller_state());
}

TEST_F(ComposeboxQueryControllerTest, SetIsBackgroundedAfterSuccessBreaksLoop) {
  // Act: Initialize and wait for success.
  controller().InitializeIfNeeded();
  controller().TriggerFetchClusterInfo();
  WaitForClusterInfo();  // Moves to kClusterInfoReceived

  controller().SetIsBackgrounded(true);
  EXPECT_EQ(QueryControllerState::kClusterInfoInvalid,
            controller().query_controller_state());

  // Fast forward past lifetime (e.g. 1 hour).
  task_environment().FastForwardBy(base::Hours(24));

  // Assert: Remains invalid (no new poll triggered by delayed task).
  EXPECT_EQ(QueryControllerState::kClusterInfoInvalid,
            controller().query_controller_state());
}

TEST_F(ComposeboxQueryControllerTest, ClusterInfoFailureFailsActiveUploads) {
  // Arrange: Simulate an error in the cluster info request.
  controller().set_next_cluster_info_request_should_return_error(true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (this also triggers the cluster info
  // fetch retry under the hood, but doesn't resolve immediately).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Assert: Validate cluster info request and state changes.
  // The first fetch fails.
  WaitForClusterInfo(
      /*expected_state=*/QueryControllerState::kClusterInfoInvalid);

  // The active file upload should fail with kServerError since cluster info
  // couldn't be fetched.
  WaitForFileUpload(
      file_token, lens::MimeType::kPdf,
      /*expected_status=*/ContextUploadStatus::kUploadFailed,
      /*expected_error_type=*/ContextUploadErrorType::kServerError,
      /*expect_suggest_signals_ready=*/false,
      /*expect_upload_started=*/false);
}

TEST_F(ComposeboxQueryControllerTest, ClusterInfoFailureRetries) {
  // Arrange: Simulate errors in the cluster info request.
  controller().set_next_cluster_info_request_should_return_error(true);

  // Act: Start the session.
  controller().InitializeIfNeeded();
  controller().TriggerFetchClusterInfo();
  // Assert: Validate cluster info request and state changes.
  // InitializeIfNeeded sets state to kAwaitingClusterInfoResponse then
  // kClusterInfoInvalid.
  WaitForClusterInfo(
      /*expected_state=*/QueryControllerState::kClusterInfoInvalid,
      /*fetch_request_count=*/1);

  // Act: Start file uploads to trigger retries.
  for (int i = 2; i <= 3; ++i) {
    controller().set_next_cluster_info_request_should_return_error(true);
    task_environment().FastForwardBy(base::Seconds(10));
    const base::UnguessableToken file_token = base::UnguessableToken::Create();
    // StartPdfFileUploadFlow will check if state is kClusterInfoInvalid.
    // If fewer than 5 retries, it calls FetchClusterInfo, which sets
    // state to kAwaitingClusterInfoResponse.
    StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());

    // Validate cluster info request retried.
    WaitForClusterInfo(
        /*expected_state=*/QueryControllerState::kClusterInfoInvalid,
        /*fetch_request_count=*/i);

    // Validate the active file upload failed.
    WaitForFileUpload(
        file_token, lens::MimeType::kPdf,
        /*expected_status=*/ContextUploadStatus::kUploadFailed,
        /*expected_error_type=*/ContextUploadErrorType::kServerError,
        /*expect_suggest_signals_ready=*/false,
        /*expect_upload_started=*/false);
  }

  // Act: Start another file upload. This time, no fetch should be attempted.
  // Set the next fetch request to succeed, if it happens.
  controller().set_next_cluster_info_request_should_return_error(false);
  const base::UnguessableToken last_file_token =
      base::UnguessableToken::Create();
  StartPdfFileUploadFlow(last_file_token, /*file_data=*/std::vector<uint8_t>());

  // Validate the active file upload failed immediately.
  WaitForFileUpload(
      last_file_token, lens::MimeType::kPdf,
      /*expected_status=*/ContextUploadStatus::kUploadFailed,
      /*expected_error_type=*/ContextUploadErrorType::kServerError,
      /*expect_suggest_signals_ready=*/false,
      /*expect_upload_started=*/false);

  // Assert: The number of fetch requests should still be 3
  // (kMaxClusterInfoRetries).
  EXPECT_EQ(controller().num_cluster_info_fetch_requests_sent(), 3);
}

TEST_F(ComposeboxQueryControllerTest, ClearClusterInfoResetsRetries) {
  // Arrange: Simulate an error in the cluster info request.
  controller().set_next_cluster_info_request_should_return_error(true);

  // Act: Start the session.
  controller().InitializeIfNeeded();
  controller().TriggerFetchClusterInfo();

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo(
      /*expected_state=*/QueryControllerState::kClusterInfoInvalid,
      /*fetch_request_count=*/1);

  // Act: Exhaust retries.
  for (int i = 2; i <= 3; ++i) {
    controller().set_next_cluster_info_request_should_return_error(true);
    task_environment().FastForwardBy(base::Seconds(10));
    const base::UnguessableToken file_token = base::UnguessableToken::Create();
    StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());

    // Validate cluster info request retried.
    WaitForClusterInfo(
        /*expected_state=*/QueryControllerState::kClusterInfoInvalid,
        /*fetch_request_count=*/i);

    // Validate the active file upload failed.
    WaitForFileUpload(
        file_token, lens::MimeType::kPdf,
        /*expected_status=*/ContextUploadStatus::kUploadFailed,
        /*expected_error_type=*/ContextUploadErrorType::kServerError,
        /*expect_suggest_signals_ready=*/false,
        /*expect_upload_started=*/false);
  }

  // Clear query controller info.
  controller().ClearClusterInfo();
  EXPECT_EQ(QueryControllerState::kOff, controller_state_future_.Take());

  // Arrange: Simulate another error.
  controller().set_next_cluster_info_request_should_return_error(true);

  // Start the session again.
  // Since retries were reset, a new fetch should be issued and fail.
  controller().InitializeIfNeeded();
  controller().TriggerFetchClusterInfo();

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo(
      /*expected_state=*/QueryControllerState::kClusterInfoInvalid,
      /*fetch_request_count=*/4);
}

TEST_F(ComposeboxQueryControllerTest, UploadFileRequestFailure) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Arrange: Simulate a failure in the file upload request.
  controller().set_next_file_upload_request_should_return_error(true);

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(
      file_token, lens::MimeType::kPdf,
      /*expected_status=*/ContextUploadStatus::kUploadFailed,
      /*expected_error_type=*/ContextUploadErrorType::kServerError);

  // Assert: The suggest inputs are empty.
  auto suggest_inputs = controller().CreateSuggestInputs({file_token});
  EXPECT_FALSE(suggest_inputs->has_search_session_id());
  EXPECT_FALSE(suggest_inputs->has_encoded_request_id());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_WaitsForMultipleFileUpload) {
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();
  const base::UnguessableToken file_token_3 = base::UnguessableToken::Create();
  const base::UnguessableToken file_token_4 = base::UnguessableToken::Create();

  // Act: Start the session.
  controller().InitializeIfNeeded();

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 0);
  EXPECT_FALSE(controller().is_any_context_uploading());

  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};

  std::vector<uint8_t> image_bytes = std::vector<uint8_t>();

  StartImageFileUploadFlow(file_token, GetSimpleJPGBytes(), image_options);
  StartImageFileUploadFlow(file_token_2, GetSimpleJPGBytes(), image_options);
  StartImageFileUploadFlow(file_token_3, image_bytes, image_options);
  StartImageFileUploadFlow(file_token_4, GetSimpleJPGBytes(), image_options);

  WaitForClusterInfo();

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 4);
  EXPECT_TRUE(controller().is_any_context_uploading());

  // Act: Generate the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());

  EXPECT_TRUE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 4);
  EXPECT_TRUE(controller().is_any_context_uploading());

  // Simulate 2 files as processing suggest signal ready since `processing` is
  // default:
  controller().update_context_upload_status_for_testing(
      file_token_2,
      contextual_search::ContextUploadStatus::kProcessingSuggestSignalsReady,
      std::nullopt);
  controller().update_context_upload_status_for_testing(
      file_token_4,
      contextual_search::ContextUploadStatus::kProcessingSuggestSignalsReady,
      std::nullopt);

  EXPECT_TRUE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 4);
  EXPECT_TRUE(controller().is_any_context_uploading());
  // Expect search URL is not generated yet.
  EXPECT_FALSE(url_future.IsReady());

  // Simulate each terminal state except `replaced` throughout the 4 files:
  controller().update_context_upload_status_for_testing(
      file_token_2, contextual_search::ContextUploadStatus::kUploadFailed,
      std::nullopt);

  EXPECT_TRUE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 3);
  EXPECT_TRUE(controller().is_any_context_uploading());
  EXPECT_FALSE(url_future.IsReady());

  controller().update_context_upload_status_for_testing(
      file_token_3, contextual_search::ContextUploadStatus::kValidationFailed,
      std::nullopt);

  EXPECT_TRUE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 2);
  EXPECT_TRUE(controller().is_any_context_uploading());
  EXPECT_FALSE(url_future.IsReady());

  controller().update_context_upload_status_for_testing(
      file_token_4, contextual_search::ContextUploadStatus::kUploadExpired,
      std::nullopt);

  EXPECT_TRUE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 1);
  EXPECT_TRUE(controller().is_any_context_uploading());
  EXPECT_FALSE(url_future.IsReady());

  controller().update_context_upload_status_for_testing(
      file_token, contextual_search::ContextUploadStatus::kUploadSuccessful,
      std::nullopt);

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 0);
  EXPECT_FALSE(controller().is_any_context_uploading());

  // Now that all uploads have reached a terminal state,
  // the search URL request should have been processed and
  // the URL should be created.
  GURL aim_url = url_future.Take();
  EXPECT_FALSE(aim_url.is_empty());
}

TEST_F(
    ComposeboxQueryControllerTest,
    CreateSearchUrl_ReplaceStateContinuesButDoesNotContinueForPendingStatuses) {
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  // Act: Start the session.
  controller().InitializeIfNeeded();

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 0);
  EXPECT_FALSE(controller().is_any_context_uploading());

  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};

  StartImageFileUploadFlow(file_token, GetSimpleJPGBytes(), image_options);

  WaitForClusterInfo();

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 1);
  EXPECT_TRUE(controller().is_any_context_uploading());

  // Act: Generate the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  base::test::TestFuture<GURL> url_future;

  controller().update_context_upload_status_for_testing(
      file_token, contextual_search::ContextUploadStatus::kUploadStarted,
      std::nullopt);

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 1);
  EXPECT_TRUE(controller().is_any_context_uploading());
  // Expect search URL is not generated yet.
  EXPECT_FALSE(url_future.IsReady());

  controller().update_context_upload_status_for_testing(
      file_token,
      contextual_search::ContextUploadStatus::kProcessingSuggestSignalsReady,
      std::nullopt);

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 1);
  EXPECT_TRUE(controller().is_any_context_uploading());
  EXPECT_FALSE(url_future.IsReady());

  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());

  EXPECT_TRUE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 1);
  EXPECT_TRUE(controller().is_any_context_uploading());
  // Expect search URL is not generated yet.
  EXPECT_FALSE(url_future.IsReady());

  controller().update_context_upload_status_for_testing(
      file_token, contextual_search::ContextUploadStatus::kUploadReplaced,
      std::nullopt);

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 0);
  EXPECT_FALSE(controller().is_any_context_uploading());

  // Now that all uploads have reached a terminal state,
  // the search URL request should have been processed and
  // the URL should be created.
  GURL aim_url = url_future.Take();
  EXPECT_FALSE(aim_url.is_empty());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_SecondNotUploadedRemovesUploading) {
  const base::UnguessableToken file_token = base::UnguessableToken::Create();

  // Act: Start the session.
  controller().InitializeIfNeeded();

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 0);
  EXPECT_FALSE(controller().is_any_context_uploading());

  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};

  StartImageFileUploadFlow(file_token, GetSimpleJPGBytes(), image_options);

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 1);
  EXPECT_TRUE(controller().is_any_context_uploading());

  // Act: Generate the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  base::test::TestFuture<GURL> url_future;

  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());

  EXPECT_TRUE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 1);
  EXPECT_TRUE(controller().is_any_context_uploading());
  EXPECT_FALSE(url_future.IsReady());

  // At this lower level, files start off as `kNotUploaded` in the
  // `StartFileUploadFlow` method. A second `kNotUploaded` status update
  // given by `update_context_upload_status...` should remove the file
  // from uploading consideration since it is not a valid multi-modal state.
  controller().update_context_upload_status_for_testing(
      file_token, contextual_search::ContextUploadStatus::kNotUploaded,
      std::nullopt);

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 0);
  EXPECT_FALSE(controller().is_any_context_uploading());

  ASSERT_TRUE(url_future.Wait());
  GURL aim_url = url_future.Take();
  EXPECT_FALSE(aim_url.is_empty());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_MultimodalRequestThenUploadCreatesUrl) {
  // Once multimodal cluster is done, uploading still holds back
  // `createSearchUrl`. Once both are done, the stashed `createSearchUrl` should
  // proceed and generate a URL. Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow to ensure we attempt a multimodal request.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Act: Generate the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());

  // Assert: The callback has not been run yet because the cluster info is
  // pending.
  EXPECT_FALSE(url_future.IsReady());
  EXPECT_TRUE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 1);
  EXPECT_TRUE(controller().is_any_context_uploading());

  // Act: Wait for the cluster info response.
  WaitForClusterInfo();
  // Still waiting on file upload to finish.
  EXPECT_FALSE(url_future.IsReady());

  // Finish uploading file.
  controller().update_context_upload_status_for_testing(
      file_token, contextual_search::ContextUploadStatus::kUploadFailed,
      std::nullopt);
  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 0);
  EXPECT_FALSE(controller().is_any_context_uploading());

  ASSERT_TRUE(url_future.Wait());
  GURL aim_url = url_future.Take();
  EXPECT_FALSE(aim_url.is_empty());
}

TEST_F(ComposeboxQueryControllerTest, CreateSearchUrl_ClearFilesResetsFiles) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();

  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  StartPdfFileUploadFlow(file_token_2,
                         /*file_data=*/std::vector<uint8_t>());

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 2);
  EXPECT_TRUE(controller().is_any_context_uploading());

  controller().ClearFiles();

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 0);
  EXPECT_FALSE(controller().is_any_context_uploading());

  // Try creating URL and clearing (will allow creation of URL).
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());
  StartPdfFileUploadFlow(file_token_2,
                         /*file_data=*/std::vector<uint8_t>());

  // Act: Generate the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());

  EXPECT_FALSE(url_future.IsReady());
  EXPECT_TRUE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 2);
  EXPECT_TRUE(controller().is_any_context_uploading());

  controller().ClearFiles();

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 0);
  EXPECT_FALSE(controller().is_any_context_uploading());

  ASSERT_TRUE(url_future.Wait());
  GURL aim_url = url_future.Take();
  EXPECT_FALSE(aim_url.is_empty());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_NonBlockingUrlNavigation) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/false,
      /*enable_non_blocking_url_navigation=*/true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 1);
  EXPECT_TRUE(controller().is_any_context_uploading());

  // Act: Generate the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kAim;
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());

  // Search URL should be created immediately without stashing.
  EXPECT_TRUE(url_future.IsReady());
  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_FALSE(url_future.Take().is_empty());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_SrpWaitsForUploadsWithNonBlockingUrlNavigation) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/false,
      /*enable_non_blocking_url_navigation=*/true);
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());
  EXPECT_TRUE(controller().is_any_context_uploading());

  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kSrp;
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());

  EXPECT_FALSE(url_future.IsReady());
  EXPECT_TRUE(controller().has_stashed_search_url_request());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_ReplaceStashedQueryUrlRequestByStartFileUpload) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();

  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 1);
  EXPECT_TRUE(controller().is_any_context_uploading());

  // Act: Generate the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());

  EXPECT_FALSE(url_future.IsReady());
  EXPECT_TRUE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 1);
  EXPECT_TRUE(controller().is_any_context_uploading());
  // Assert it is file token 1 that is stored in uploading files.
  EXPECT_THAT(controller().get_pending_context_uploads_for_testing(),
              testing::Contains(file_token));

  // Start new upload that will clear old query url request and old
  // files, and add the new files.
  StartPdfFileUploadFlow(file_token_2,
                         /*file_data=*/std::vector<uint8_t>());

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 1);
  EXPECT_TRUE(controller().is_any_context_uploading());
  GURL aim_url = url_future.Take();
  EXPECT_TRUE(aim_url.is_empty());

  // Assert it is file token 2 that is stored in uploading files.
  EXPECT_THAT(controller().get_pending_context_uploads_for_testing(),
              testing::Contains(file_token_2));
  // Assert that file token 1 is no longer in uploading files.
  EXPECT_THAT(controller().get_pending_context_uploads_for_testing(),
              testing::Not(testing::Contains(file_token)));

  // Act: Generate the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info_2 =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info_2->query_text = "test2";
  search_url_request_info_2->query_start_time = kTestQueryStartTime;
  base::test::TestFuture<GURL> url_future_2;

  controller().CreateSearchUrl(std::move(search_url_request_info_2),
                               url_future_2.GetCallback());

  EXPECT_FALSE(url_future_2.IsReady());
  EXPECT_TRUE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 1);
  EXPECT_TRUE(controller().is_any_context_uploading());

  controller().update_context_upload_status_for_testing(
      file_token_2, contextual_search::ContextUploadStatus::kUploadFailed,
      std::nullopt);

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 0);
  EXPECT_FALSE(controller().is_any_context_uploading());

  GURL aim_url_2 = url_future_2.Take();
  EXPECT_FALSE(aim_url_2.is_empty());
}

TEST_F(ComposeboxQueryControllerTest, DeleteContext_TriggersCreateSearchUrl) {
  // Add 2 files, then finish processing one, then delete last, and check
  // that it triggers `CreateSearchUrl`
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();

  // Act: Start the session.
  controller().InitializeIfNeeded();

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 0);
  EXPECT_FALSE(controller().is_any_context_uploading());

  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  std::vector<uint8_t> image_bytes = std::vector<uint8_t>();

  StartImageFileUploadFlow(file_token, image_bytes, image_options);
  StartImageFileUploadFlow(file_token_2, image_bytes, image_options);

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 2);
  EXPECT_TRUE(controller().is_any_context_uploading());

  // Act: Generate the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());

  EXPECT_TRUE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 2);
  EXPECT_TRUE(controller().is_any_context_uploading());

  // Verify tokens are in uploading set.
  EXPECT_THAT(controller().get_pending_context_uploads_for_testing(),
              testing::Contains(file_token));
  // Assert that file token 2 is no longer in uploading files.
  EXPECT_THAT(controller().get_pending_context_uploads_for_testing(),
              testing::Contains(file_token_2));

  // Simulate 2 files as processing suggest signal ready since `processing` is
  // default:
  controller().update_context_upload_status_for_testing(
      file_token_2, contextual_search::ContextUploadStatus::kUploadExpired,
      std::nullopt);

  EXPECT_TRUE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 1);
  EXPECT_TRUE(controller().is_any_context_uploading());
  // Expect search URL is not generated yet.
  EXPECT_FALSE(url_future.IsReady());

  // Verify token 1 is in uploading set only.
  EXPECT_THAT(controller().get_pending_context_uploads_for_testing(),
              testing::Contains(file_token));
  EXPECT_THAT(controller().get_pending_context_uploads_for_testing(),
              testing::Not(testing::Contains(file_token_2)));

  controller().DeleteFile(file_token);

  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_EQ(controller().get_num_context_uploading(), 0);
  EXPECT_FALSE(controller().is_any_context_uploading());

  // Now that all uploads have reached a terminal state,
  // the search URL request should have been processed and
  // the URL should be created.
  GURL aim_url = url_future.Take();
  EXPECT_FALSE(aim_url.is_empty());
}

// Starting a new file upload while a search URL request is stashed fails the
// stale request with an empty URL, so callers of CreateSearchUrl must handle an
// empty URL (b/578839213).
TEST_F(ComposeboxQueryControllerTest,
       StartFileUploadFlow_FailsStashedSearchUrlRequestWithEmptyUrl) {
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();

  // Act: Start the session and the first file upload.
  controller().InitializeIfNeeded();
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  std::vector<uint8_t> image_bytes = std::vector<uint8_t>();
  StartImageFileUploadFlow(file_token, image_bytes, image_options);
  WaitForClusterInfo();
  EXPECT_TRUE(controller().is_any_context_uploading());

  // Act: Request a search URL while the first upload is still in flight.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());

  // Assert: The request is stashed until the upload completes.
  EXPECT_TRUE(controller().has_stashed_search_url_request());
  EXPECT_FALSE(url_future.IsReady());

  // Act: Start a second file upload, which supersedes the stashed request.
  StartImageFileUploadFlow(file_token_2, image_bytes, image_options);

  // Assert: The stale request completes with an empty URL asynchronously, and
  // only the new upload is pending.
  EXPECT_FALSE(controller().has_stashed_search_url_request());
  EXPECT_TRUE(url_future.Take().is_empty());
  EXPECT_THAT(controller().get_pending_context_uploads_for_testing(),
              testing::Contains(file_token_2));
  EXPECT_THAT(controller().get_pending_context_uploads_for_testing(),
              testing::Not(testing::Contains(file_token)));
}

TEST_F(ComposeboxQueryControllerTest,
       StartFileUploadFlow_ControllerDestroyedDuringStashedSearchUrlCallback) {
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();

  controller().InitializeIfNeeded();
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  std::vector<uint8_t> image_bytes;
  StartImageFileUploadFlow(file_token, image_bytes, image_options);
  WaitForClusterInfo();
  ASSERT_TRUE(controller().is_any_context_uploading());

  base::WeakPtr<ContextualSearchContextController> weak_controller =
      controller().AsWeakPtr();
  auto search_url_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;

  base::RunLoop run_loop;
  bool callback_called = false;
  GURL received_url;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               base::BindLambdaForTesting([&](GURL url) {
                                 callback_called = true;
                                 received_url = std::move(url);
                                 ResetController();
                                 run_loop.Quit();
                               }));
  ASSERT_TRUE(controller().has_stashed_search_url_request());

  // Starting a second upload supersedes the stashed search URL request. The
  // failure callback is posted asynchronously so it cannot destroy the
  // controller mid-`StartFileUploadFlow()`.
  StartImageFileUploadFlow(file_token_2, image_bytes, image_options);
  EXPECT_FALSE(callback_called);
  EXPECT_TRUE(weak_controller);

  run_loop.Run();
  EXPECT_TRUE(callback_called);
  EXPECT_TRUE(received_url.is_empty());
  EXPECT_FALSE(weak_controller);
}

TEST_F(ComposeboxQueryControllerTest,
       DeleteFile_ControllerDestroyedDuringStashedSearchUrlCallback) {
  const base::UnguessableToken file_token = base::UnguessableToken::Create();

  controller().InitializeIfNeeded();
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  std::vector<uint8_t> image_bytes;
  StartImageFileUploadFlow(file_token, image_bytes, image_options);
  WaitForClusterInfo();
  ASSERT_TRUE(controller().is_any_context_uploading());

  base::WeakPtr<ContextualSearchContextController> weak_controller =
      controller().AsWeakPtr();
  auto search_url_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens = {file_token};

  base::RunLoop run_loop;
  bool callback_called = false;
  bool deleted_file_absent_in_callback = false;
  GURL received_url;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               base::BindLambdaForTesting([&](GURL url) {
                                 callback_called = true;
                                 deleted_file_absent_in_callback =
                                     controller().GetFileInfo(file_token) ==
                                     nullptr;
                                 received_url = std::move(url);
                                 ResetController();
                                 run_loop.Quit();
                               }));
  ASSERT_TRUE(controller().has_stashed_search_url_request());

  EXPECT_TRUE(controller().DeleteFile(file_token));
  EXPECT_FALSE(callback_called);
  EXPECT_TRUE(weak_controller);

  run_loop.Run();
  EXPECT_TRUE(callback_called);
  EXPECT_TRUE(deleted_file_absent_in_callback);
  EXPECT_FALSE(received_url.is_empty());
  EXPECT_FALSE(weak_controller);
}

TEST_F(ComposeboxQueryControllerTest,
       UploadFileWithoutClusterInfoNeverHasSuggestReady) {
  // Arrange: Simulate an error in the cluster info request.
  controller().set_next_cluster_info_request_should_return_error(true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo(
      /*expected_state=*/QueryControllerState::kClusterInfoInvalid);

  // Assert: Validate file upload request and status changes.
  ContextUploadStatusTuple processing_file_upload_status =
      context_upload_status_future_.Take();
  EXPECT_EQ(file_token, std::get<0>(processing_file_upload_status));
  EXPECT_EQ(ContextUploadStatus::kProcessing,
            std::get<2>(processing_file_upload_status));
  EXPECT_EQ(std::nullopt, std::get<3>(processing_file_upload_status));

  // The active file upload should fail with kServerError since cluster info
  // couldn't be fetched.
  ContextUploadStatusTuple final_file_upload_status =
      context_upload_status_future_.Take();
  EXPECT_EQ(file_token, std::get<0>(final_file_upload_status));
  EXPECT_EQ(lens::MimeType::kPdf, std::get<1>(final_file_upload_status));
  EXPECT_EQ(ContextUploadStatus::kUploadFailed,
            std::get<2>(final_file_upload_status));
  EXPECT_EQ(ContextUploadErrorType::kServerError,
            std::get<3>(final_file_upload_status));

  // Assert: context_upload_status_future_ is empty.
  EXPECT_TRUE(context_upload_status_future_.IsEmpty());
}

#if !BUILDFLAG(IS_IOS)
TEST_F(ComposeboxQueryControllerTest, UploadImageFileRequestSuccess) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::vector<uint8_t> image_bytes = CreateJPGBytes(100, 100);
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  StartImageFileUploadFlow(file_token, image_bytes, image_options);

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kImage);
  // Validate the file upload request payload.
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .image_data()
                .image_metadata()
                .width(),
            100);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .image_data()
                .image_metadata()
                .height(),
            100);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->client_logs()
                .phase_latencies_metadata()
                .phase_size(),
            1);
  // The logged encoded size should describe the image payload being uploaded.
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->client_logs()
                .phase_latencies_metadata()
                .phase(0)
                .image_encode_data()
                .encoded_image_size_bytes(),
            base::checked_cast<int64_t>(
                controller()
                    .last_sent_file_upload_request()
                    ->objects_request()
                    .image_data()
                    .payload()
                    .image_bytes()
                    .size()));
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  EXPECT_FALSE(controller()
                   .last_sent_file_upload_request()
                   ->objects_request()
                   .process_image_async());
  // Check that the vsrid matches that for an image upload.
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->sequence_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->image_sequence_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->long_context_id(),
            0);
  // Check that the routing info is in the vsrid.
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->routing_info()
                .cell_address(),
            kTestCellAddress);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->routing_info()
                .server_address(),
            kTestServerAddress);

  auto suggest_inputs = controller().CreateSuggestInputs({file_token});
  EXPECT_EQ(suggest_inputs->search_session_id(), kTestSearchSessionId);
  EXPECT_TRUE(suggest_inputs->send_gsession_vsrid_for_contextual_suggest());
}

TEST_F(ComposeboxQueryControllerTest,
       UploadImageFileRequestWithProcessImageAsyncEnabled) {
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  auto input_data = std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kImage;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(CreateJPGBytes(100, 100), lens::MimeType::kImage));
  input_data->process_image_async = true;

  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kImage);

  std::optional<lens::LensOverlayServerRequest> last_request =
      controller().last_sent_file_upload_request();
  ASSERT_TRUE(last_request.has_value());
  EXPECT_TRUE(last_request->objects_request().process_image_async());
}

TEST_F(ComposeboxQueryControllerTest,
       UploadImageFileRequestSuccessWithFileName) {
  base::HistogramTester histogram_tester;
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kImage;
  input_data->context_input = std::vector<lens::ContextualInput>();
  // Use CreateJPGBytes helper
  std::vector<uint8_t> image_bytes = CreateJPGBytes(100, 100);
  input_data->context_input->push_back(
      lens::ContextualInput(image_bytes, lens::MimeType::kImage));
  input_data->file_name = "test_image.jpg";

  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kImage);

  // Assert: Check that the file name is correctly set in the file info.
  auto* file_info = controller().GetFileInfoForTesting(file_token);
  ASSERT_TRUE(file_info);
  EXPECT_EQ(file_info->file_name, "test_image.jpg");

  // Validate the file upload request payload.
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .image_data()
                .image_metadata()
                .file_name(),
            "test_image.jpg");
  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ImageUpload.File.C2paDetected", false, 1);
}

TEST_F(ComposeboxQueryControllerTest, IsSupportedC2paMimeType) {
  EXPECT_TRUE(ComposeboxQueryController::IsSupportedC2paMimeType("image/jpeg"));
  EXPECT_TRUE(ComposeboxQueryController::IsSupportedC2paMimeType("image/jpg"));
  EXPECT_TRUE(ComposeboxQueryController::IsSupportedC2paMimeType("image/png"));
  EXPECT_TRUE(ComposeboxQueryController::IsSupportedC2paMimeType("image/webp"));
  EXPECT_TRUE(ComposeboxQueryController::IsSupportedC2paMimeType("image/heic"));
  EXPECT_TRUE(ComposeboxQueryController::IsSupportedC2paMimeType("image/heif"));
  // Case insensitivity
  EXPECT_TRUE(ComposeboxQueryController::IsSupportedC2paMimeType("IMAGE/JPEG"));
  EXPECT_TRUE(ComposeboxQueryController::IsSupportedC2paMimeType("image/PNG"));
  EXPECT_TRUE(ComposeboxQueryController::IsSupportedC2paMimeType("image/WebP"));
  EXPECT_TRUE(ComposeboxQueryController::IsSupportedC2paMimeType("IMAGE/HEIC"));
  EXPECT_TRUE(ComposeboxQueryController::IsSupportedC2paMimeType("image/HEIF"));

  // Unsupported MIME types
  EXPECT_FALSE(ComposeboxQueryController::IsSupportedC2paMimeType("image/bmp"));
  EXPECT_FALSE(ComposeboxQueryController::IsSupportedC2paMimeType("image/gif"));
  EXPECT_FALSE(
      ComposeboxQueryController::IsSupportedC2paMimeType("image/svg+xml"));
  EXPECT_FALSE(
      ComposeboxQueryController::IsSupportedC2paMimeType("application/pdf"));
  EXPECT_FALSE(ComposeboxQueryController::IsSupportedC2paMimeType(""));
  EXPECT_FALSE(
      ComposeboxQueryController::IsSupportedC2paMimeType(std::nullopt));
}

#if !BUILDFLAG(IS_IOS)
TEST_F(ComposeboxQueryControllerTest,
       UploadHeicImageFileRequestBypassesDecode) {
  base::HistogramTester histogram_tester;
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  auto input_data = std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kImage;
  input_data->mime_type_string = "image/heic";
  input_data->context_input = std::vector<lens::ContextualInput>();

  // Arbitrary raw HEIC header bytes that Blink's `ImageDecoder` cannot decode.
  std::vector<uint8_t> heic_bytes = {'f', 't', 'y',  'p',  'h',  'e',
                                     'i', 'c', 0x00, 0x01, 0x02, 0x03};
  input_data->context_input->push_back(
      lens::ContextualInput(heic_bytes, lens::MimeType::kImage));
  input_data->file_name = "test_photo.heic";

  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kImage);

  std::optional<lens::LensOverlayServerRequest> last_request =
      controller().last_sent_file_upload_request();
  ASSERT_TRUE(last_request.has_value());
  const lens::ImageData& image_data =
      last_request->objects_request().image_data();
  std::string expected_bytes(heic_bytes.begin(), heic_bytes.end());
  EXPECT_EQ(image_data.payload().image_bytes(), expected_bytes);
  EXPECT_EQ(image_data.image_metadata().width(), 0);
  EXPECT_EQ(image_data.image_metadata().height(), 0);
  EXPECT_EQ(image_data.image_metadata().file_name(), "test_photo.heic");
  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ImageUpload.File.C2paDetected", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ImageUpload.File.DownscaleAndEncodeFailed", false, 1);
  // The raw HEIC bytes have unknown dimensions, so no dimension is recorded.
  histogram_tester.ExpectTotalCount(
      "Lens.Composebox.ImageUpload.File.ProcessedMaxDimension", 0);
}

TEST_F(ComposeboxQueryControllerTest, UploadEmptyHeicImageFileRequestFailure) {
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  auto input_data = std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kImage;
  input_data->mime_type_string = "image/heif";
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kImage));
  input_data->file_name = "empty.heif";

  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kImage,
                    ContextUploadStatus::kValidationFailed,
                    ContextUploadErrorType::kImageProcessingError,
                    /*expect_suggest_signals_ready=*/false);
}

TEST_F(ComposeboxQueryControllerTest, UploadImageRequestC2paBypass) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensBypassCompressionForC2pa);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kImage;
  input_data->mime_type_string = "image/jpeg";
  input_data->context_input = std::vector<lens::ContextualInput>();

  // Use CreateJPGBytes helper
  std::vector<uint8_t> image_bytes = CreateJPGBytes(100, 100);
  std::string c2pa_str = "urn:c2pa:";
  image_bytes.insert(image_bytes.end(), c2pa_str.begin(), c2pa_str.end());

  input_data->context_input->push_back(
      lens::ContextualInput(image_bytes, lens::MimeType::kImage));
  input_data->file_name = "test_image.jpg";

  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kImage);

  // Validate the file upload request payload has the exact same bytes due to
  // bypass.
  std::string payload_bytes = controller()
                                  .last_sent_file_upload_request()
                                  ->objects_request()
                                  .image_data()
                                  .payload()
                                  .image_bytes();
  EXPECT_EQ(payload_bytes.size(), image_bytes.size());
  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ImageUpload.File.C2paDetected", true, 1);
}

TEST_F(ComposeboxQueryControllerTest,
       UploadImageRequestC2paUnsupportedMimeType) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensBypassCompressionForC2pa);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kImage;
  input_data->mime_type_string = "image/bmp";
  input_data->context_input = std::vector<lens::ContextualInput>();

  // Use CreateJPGBytes helper
  std::vector<uint8_t> image_bytes = CreateJPGBytes(100, 100);
  std::string c2pa_str = "urn:c2pa:";
  image_bytes.insert(image_bytes.end(), c2pa_str.begin(), c2pa_str.end());

  input_data->context_input->push_back(
      lens::ContextualInput(image_bytes, lens::MimeType::kImage));
  input_data->file_name = "test_image.bmp";

  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kImage);

  // Validate the file upload request payload was downscaled (bytes size should
  // be different) because the MIME type is not supported for C2PA bypass.
  std::string payload_bytes = controller()
                                  .last_sent_file_upload_request()
                                  ->objects_request()
                                  .image_data()
                                  .payload()
                                  .image_bytes();
  EXPECT_NE(payload_bytes.size(), image_bytes.size());
  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ImageUpload.File.C2paDetected", true, 1);
}

TEST_F(ComposeboxQueryControllerTest, UploadImageRequestC2paFlagDisabled) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndDisableFeature(
      lens::features::kLensBypassCompressionForC2pa);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kImage;
  input_data->mime_type_string = "image/jpeg";
  input_data->context_input = std::vector<lens::ContextualInput>();

  // Use CreateJPGBytes helper
  std::vector<uint8_t> image_bytes = CreateJPGBytes(100, 100);
  std::string c2pa_str = "urn:c2pa:";
  image_bytes.insert(image_bytes.end(), c2pa_str.begin(), c2pa_str.end());

  input_data->context_input->push_back(
      lens::ContextualInput(image_bytes, lens::MimeType::kImage));
  input_data->file_name = "test_image.jpg";

  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kImage);

  // Validate the file upload request payload was downscaled (bytes size should
  // be different).
  std::string payload_bytes = controller()
                                  .last_sent_file_upload_request()
                                  ->objects_request()
                                  .image_data()
                                  .payload()
                                  .image_bytes();
  EXPECT_NE(payload_bytes.size(), image_bytes.size());
  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ImageUpload.File.C2paDetected", true, 1);
}

TEST_F(ComposeboxQueryControllerTest,
       MaybeCreateC2paBypassImageDataExceedsPixelLimit) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      /*enabled_features=*/{lens::features::kLensBypassCompressionForC2pa},
      /*disabled_features=*/{
          lens::features::kLensBypassCompressionForC2paIgnorePixelLimit});

  std::vector<uint8_t> image_bytes = CreateJPGBytes(100, 100);
  std::string c2pa_str = "urn:c2pa:";
  image_bytes.insert(image_bytes.end(), c2pa_str.begin(), c2pa_str.end());

  // 2000x1600 = 3,200,000 pixels (> 3,000,000 kMaxC2paPixels).
  EXPECT_FALSE(ComposeboxQueryController::MaybeCreateC2paBypassImageData(
                   image_bytes, /*width=*/2000, /*height=*/1600, "image/jpeg")
                   .has_value());
}

TEST_F(ComposeboxQueryControllerTest,
       MaybeCreateC2paBypassImageDataIgnorePixelLimitEnabled) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {lens::features::kLensBypassCompressionForC2pa,
       lens::features::kLensBypassCompressionForC2paIgnorePixelLimit},
      /*disabled_features=*/{});

  std::vector<uint8_t> image_bytes = CreateJPGBytes(100, 100);
  std::string c2pa_str = "urn:c2pa:";
  image_bytes.insert(image_bytes.end(), c2pa_str.begin(), c2pa_str.end());

  // 4080x3072 = 12.5MP (> 3,000,000 kMaxC2paPixels).
  std::optional<lens::ImageData> result =
      ComposeboxQueryController::MaybeCreateC2paBypassImageData(
          image_bytes, /*width=*/4080, /*height=*/3072, "image/jpeg");
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->image_metadata().width(), 4080);
  EXPECT_EQ(result->image_metadata().height(), 3072);
  EXPECT_EQ(result->payload().image_bytes().size(), image_bytes.size());
}
#endif

TEST_F(ComposeboxQueryControllerTest, UploadDriveFileRequestSuccess) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow for a Drive file.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kUnknown;
  input_data->drive_id = "test_drive_id";
  input_data->mime_type_string = "application/pdf";
  input_data->file_name = "test_drive_file.pdf";

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kUnknown);

  // Assert: Check that the file name and drive ID are correctly set in the file info.
  auto* file_info = controller().GetFileInfoForTesting(file_token);
  ASSERT_TRUE(file_info);
  EXPECT_EQ(file_info->file_name, "test_drive_file.pdf");
  ASSERT_TRUE(file_info->GetRequestIdForTesting().has_value());
  EXPECT_EQ(file_info->GetRequestIdForTesting()->drive_id(), "test_drive_id");

  // Validate the file upload request payload has drive metadata with correct drive id.
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content_metadata()
                .drive_metadata()
                .drive_id(),
            "test_drive_id");
}

TEST_F(ComposeboxQueryControllerTest,
       UploadFileRemainsActiveAfterClusterInfoExpiration) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Fast forward time to expire the cluster info.
  // The default cluster info lifetime is 30 minutes.
  task_environment().FastForwardBy(base::Minutes(30) + base::Seconds(1));

  // Assert: Validate cluster info request and state changes.
  // The cluster info should be re-fetched.
  // First, the cluster info is cleared (state becomes kOff).
  EXPECT_EQ(QueryControllerState::kOff, controller_state_future_.Take());
  // Then, the state becomes kClusterInfoInvalid.
  EXPECT_EQ(QueryControllerState::kClusterInfoInvalid,
            controller_state_future_.Take());
  // Then, it starts fetching and becomes kAwaitingClusterInfoResponse.
  EXPECT_EQ(QueryControllerState::kAwaitingClusterInfoResponse,
            controller_state_future_.Take());
  // Finally, it receives the response and becomes kClusterInfoReceived.
  EXPECT_EQ(QueryControllerState::kClusterInfoReceived,
            controller_state_future_.Take());

  EXPECT_EQ(controller().num_cluster_info_fetch_requests_sent(), 2);

  // Assert: The file should still be in the active files map.
  ASSERT_TRUE(controller().GetFileInfoForTesting(file_token));
  // The file status should be kUploadExpired.
  EXPECT_EQ(controller().GetFileInfoForTesting(file_token)->upload_status,
            ContextUploadStatus::kUploadExpired);
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequestSuccessWithImplicitUpload_SetsIsImplicitUpload) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  input_data->is_implicit_upload = true;

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Assert: Check that is_implicit_upload is set correctly.
  EXPECT_TRUE(controller()
                  .GetFileInfoForTesting(file_token)
                  ->GetRequestIdForTesting()
                  ->is_implicit_upload());
}

TEST_F(ComposeboxQueryControllerTest, UploadPdfFileRequest_SetsContextId) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false);
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  int64_t context_id = 12345;
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>(), context_id);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);
  // Validate the file upload request payload.
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data(0)
                .content_type(),
            lens::ContentData::CONTENT_TYPE_PDF);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data(0)
                .compression_type(),
            kExpectedPdfCompressionType);
  // Check that the vsrid matches that for a pdf upload using the context_id
  // migration flow.
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->sequence_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->image_sequence_id(),
            0);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->long_context_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->context_id(),
            context_id);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .sequence_id(),
            1);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .image_sequence_id(),
            0);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .long_context_id(),
            1);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .context_id(),
            context_id);
  // Check that the routing info is in the vsrid.
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->routing_info()
                .cell_address(),
            kTestCellAddress);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->routing_info()
                .server_address(),
            kTestServerAddress);

  auto suggest_inputs = controller().CreateSuggestInputs({file_token});
  EXPECT_EQ(suggest_inputs->search_session_id(), kTestSearchSessionId);
  EXPECT_TRUE(suggest_inputs->send_gsession_vsrid_for_contextual_suggest());
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequest_IncrementsRequestId) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false);
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  int64_t context_id = 12345;
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>(), context_id);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Capture the first request ID.
  auto* first_file_info = controller().GetFileInfoForTesting(file_token);
  ASSERT_TRUE(first_file_info);
  auto first_request_id = first_file_info->GetRequestIdForTesting();
  EXPECT_EQ(first_request_id->sequence_id(), 1);
  EXPECT_EQ(first_request_id->context_id(), context_id);

  // Act: Start the file upload flow again with the same context ID (re-upload).
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token_2,
                         /*file_data=*/std::vector<uint8_t>(), context_id);

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token_2, lens::MimeType::kPdf);

  // Capture the second request ID.
  auto* second_file_info = controller().GetFileInfoForTesting(file_token_2);
  ASSERT_TRUE(second_file_info);
  auto second_request_id = second_file_info->GetRequestIdForTesting();

  // Verify that the request ID was incremented.
  EXPECT_EQ(second_request_id->sequence_id(), 2);
  EXPECT_EQ(second_request_id->context_id(), context_id);
  EXPECT_EQ(second_request_id->uuid(), first_request_id->uuid());
  EXPECT_NE(second_request_id->analytics_id(),
            first_request_id->analytics_id());
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequest_IncrementsRequestIdWithInteractions) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false);
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  int64_t context_id = 12345;
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>(), context_id);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Capture the first request ID.
  auto* first_file_info = controller().GetFileInfoForTesting(file_token);
  ASSERT_TRUE(first_file_info);
  auto first_request_id = first_file_info->GetRequestIdForTesting();
  EXPECT_EQ(first_request_id->sequence_id(), 1);
  EXPECT_EQ(first_request_id->context_id(), context_id);

  // Act: Trigger an interaction query.
  auto search_url_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kStandard;
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->lens_overlay_selection_type =
      lens::LensOverlaySelectionType::REGION_SEARCH;
  search_url_request_info->image_crop = lens::ImageCrop();
  search_url_request_info->image_crop->mutable_zoomed_crop()
      ->mutable_crop()
      ->set_coordinate_type(lens::CoordinateType::NORMALIZED);
  search_url_request_info->image_crop->mutable_zoomed_crop()->set_zoom(1);
  search_url_request_info->image_crop->mutable_zoomed_crop()->set_parent_height(
      25);
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->client_logs = lens::LensOverlayClientLogs();

  base::RunLoop run_loop;
  controller().AddEndpointFetcherCreatedCallback(
      base::BindLambdaForTesting([&]() { run_loop.Quit(); }));

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();
  run_loop.Run();

  // Act: Start the file upload flow again with the same context ID (re-upload).
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token_2,
                         /*file_data=*/std::vector<uint8_t>(), context_id);

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token_2, lens::MimeType::kPdf);

  // Capture the second request ID.
  auto* second_file_info = controller().GetFileInfoForTesting(file_token_2);
  ASSERT_TRUE(second_file_info);
  auto second_request_id = second_file_info->GetRequestIdForTesting();

  // Verify that the request ID was incremented to 4 (not 2, because of
  // interaction).
  EXPECT_EQ(second_request_id->sequence_id(), 4);
  EXPECT_EQ(second_request_id->context_id(), context_id);
  EXPECT_EQ(second_request_id->uuid(), first_request_id->uuid());
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequest_CorrectlySupercedesPreviousRequest) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false);
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the first file upload flow.
  const base::UnguessableToken file_token_1 = base::UnguessableToken::Create();
  int64_t context_id = 12345;
  StartPdfFileUploadFlow(file_token_1,
                         /*file_data=*/std::vector<uint8_t>(), context_id);

  WaitForClusterInfo();

  WaitForFileUpload(file_token_1, lens::MimeType::kPdf);

  // Check first file info.
  auto* file_info_1 = controller().GetFileInfoForTesting(file_token_1);
  ASSERT_TRUE(file_info_1);
  EXPECT_FALSE(file_info_1->is_superceded);
  auto request_id_1 = file_info_1->GetRequestIdForTesting();
  EXPECT_EQ(request_id_1->sequence_id(), 1);

  // Act: Start the second file upload flow with same context ID.
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token_2,
                         /*file_data=*/std::vector<uint8_t>(), context_id);
  WaitForFileUpload(file_token_2, lens::MimeType::kPdf);

  // Check superceded status.
  EXPECT_TRUE(file_info_1->is_superceded);

  auto* file_info_2 = controller().GetFileInfoForTesting(file_token_2);
  ASSERT_TRUE(file_info_2);
  EXPECT_FALSE(file_info_2->is_superceded);
  auto request_id_2 = file_info_2->GetRequestIdForTesting();
  EXPECT_EQ(request_id_2->sequence_id(), 2);
  // Verify it chained from request 1.
  EXPECT_EQ(request_id_2->uuid(), request_id_1->uuid());

  // Act: Start the third file upload flow with same context ID.
  const base::UnguessableToken file_token_3 = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token_3,
                         /*file_data=*/std::vector<uint8_t>(), context_id);
  WaitForFileUpload(file_token_3, lens::MimeType::kPdf);

  // Check superceded status.
  EXPECT_TRUE(file_info_1->is_superceded);
  EXPECT_TRUE(file_info_2->is_superceded);

  auto* file_info_3 = controller().GetFileInfoForTesting(file_token_3);
  ASSERT_TRUE(file_info_3);
  EXPECT_FALSE(file_info_3->is_superceded);
  auto request_id_3 = file_info_3->GetRequestIdForTesting();
  EXPECT_EQ(request_id_3->sequence_id(), 3);
  // Verify it chained from request 2.
  EXPECT_EQ(request_id_3->uuid(), request_id_2->uuid());
}

TEST_F(ComposeboxQueryControllerTest, UploadEmptyImageFileRequestFailure) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::vector<uint8_t> image_bytes = std::vector<uint8_t>();
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  StartImageFileUploadFlow(file_token, image_bytes, image_options);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kImage,
                    ContextUploadStatus::kValidationFailed,
                    ContextUploadErrorType::kImageProcessingError);
}

// Hardening test for: https:crbug.com/497396516
// Verifies that ComposeboxQueryController handles an empty viewport screenshot
// gracefully. This scenario can occur if the Lens Overlay fails to capture a
// screenshot (e.g., due to GPU context loss) while valid page contents are
// still present.
TEST_F(ComposeboxQueryControllerTest,
       CreateUploadRequestBodiesAndContinue_EmptyViewportUAF) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  auto file_token = base::UnguessableToken::Create();
  auto input_data = std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  // Viewport screenshot is empty but has_value() will be true.
  input_data->viewport_screenshot = SkBitmap();
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(lens::ContextualInput(
      std::vector<uint8_t>({1, 2, 3}), lens::MimeType::kPdf));

  lens::ImageEncodingOptions image_options = {
      .max_size = 1000,
      .max_height = 10,
      .max_width = 10,
      .compression_quality = 10,
  };
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();

  // Assert: The file upload should fail with kImageProcessingError due to the
  // empty viewport screenshot, and the file info should be removed from the
  // controller.
  EXPECT_FALSE(controller().GetFileInfoForTesting(file_token));
}

TEST_F(ComposeboxQueryControllerTest,
       CreateFileUploadRequestWithEmptyImageDataFails) {
  auto request_id = lens::LensOverlayRequestId();
  auto client_context = lens::LensOverlayClientContext();
  auto client_logs =
      base::MakeRefCounted<lens::RefCountedLensOverlayClientLogs>();

  base::test::TestFuture<
      lens::LensOverlayServerRequest,
      std::optional<contextual_search::ContextUploadErrorType>>
      future;
  TestComposeboxQueryController::
      CreateFileUploadRequestProtoWithImageDataAndContinue(
          request_id, client_context, client_logs, future.GetCallback(),
          /*page_url=*/std::nullopt, /*page_title=*/std::nullopt,
          /*file_name=*/std::nullopt,
          ComposeboxQueryController::UploadImageType::kViewport,
          lens::ImageData());  // Empty image data!
  auto [request, error_type] = future.Take();
  EXPECT_TRUE(request.objects_request().request_context().request_id().uuid() ==
              0);
  EXPECT_TRUE(error_type.has_value());
  EXPECT_EQ(*error_type,
            contextual_search::ContextUploadErrorType::kImageProcessingError);
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_F(ComposeboxQueryControllerTest, UploadPdfFileRequestSuccessWithFileName) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  input_data->file_name = "test_file.pdf";

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Assert: Check that the file name is correctly set in the file info.
  auto* file_info = controller().GetFileInfoForTesting(file_token);
  ASSERT_TRUE(file_info);
  EXPECT_EQ(file_info->file_name, "test_file.pdf");
}

TEST_F(ComposeboxQueryControllerTest, PopulatesContentMetadataForPdfUpload) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  input_data->page_title = "test title";
  input_data->file_name = "test_file.pdf";
  input_data->page_url = GURL("https://example.com");

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Assert: Check that ContentMetadata is correctly set.
  auto request = controller().last_sent_file_upload_request();
  ASSERT_TRUE(request.has_value());
  ASSERT_TRUE(request->has_objects_request());
  ASSERT_TRUE(request->objects_request().has_payload());
  ASSERT_TRUE(request->objects_request().payload().has_content_metadata());
  EXPECT_EQ(
      request->objects_request().payload().content_metadata().content_title(),
      "test title");
  EXPECT_EQ(request->objects_request().payload().content_metadata().file_name(),
            "test_file.pdf");
}

TEST_F(ComposeboxQueryControllerTest, UploadPdfFileRequestSuccess) {
  base::HistogramTester histogram_tester;
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);
  // Validate the file upload request payload.
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data(0)
                .content_type(),
            lens::ContentData::CONTENT_TYPE_PDF);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data(0)
                .compression_type(),
            kExpectedPdfCompressionType);
  // Check that the vsrid matches that for a pdf upload.
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->sequence_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->image_sequence_id(),
            0);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->long_context_id(),
            1);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .sequence_id(),
            1);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .image_sequence_id(),
            0);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .long_context_id(),
            1);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_PDF);
  // Check that the routing info is in the vsrid.
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->routing_info()
                .cell_address(),
            kTestCellAddress);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->routing_info()
                .server_address(),
            kTestServerAddress);
  EXPECT_TRUE(controller().last_sent_file_upload_request()->has_lens_intent());
  EXPECT_TRUE(
      controller().last_sent_file_upload_request()->process_image_for_aim());

  histogram_tester.ExpectTotalCount(
      "Lens.Composebox.ContextUpload.SuccessResponseTime", 1);
  histogram_tester.ExpectTotalCount(
      "Lens.Composebox.ContextUpload.FailureResponseTime", 0);
  histogram_tester.ExpectUniqueSample("ContextualTasks.FileUpload.HttpStatus",
                                      200, 1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.FileUpload.NetError",
                                      net::OK, 1);
}

TEST_F(ComposeboxQueryControllerTest, UploadPdfFileRequestFailure) {
  base::HistogramTester histogram_tester;
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Ensure that the upload request fails.
  controller().set_next_file_upload_request_should_return_error(true);

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf,
                    ContextUploadStatus::kUploadFailed,
                    ContextUploadErrorType::kServerError);

  histogram_tester.ExpectTotalCount(
      "Lens.Composebox.ContextUpload.SuccessResponseTime", 0);
  histogram_tester.ExpectTotalCount(
      "Lens.Composebox.ContextUpload.FailureResponseTime", 1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.FileUpload.HttpStatus",
                                      500, 1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.FileUpload.NetError",
                                      net::OK, 1);
}

TEST_F(ComposeboxQueryControllerTest, UploadPdfFileRequestFailure_NetError) {
  base::HistogramTester histogram_tester;
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Ensure that the upload request fails with a network error and no HTTP
  // status.
  controller().set_next_file_upload_request_should_return_error(true);
  controller().set_fake_server_response_http_status_code(-1);
  controller().set_fake_server_response_net_error_code(
      net::ERR_INTERNET_DISCONNECTED);

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf,
                    ContextUploadStatus::kUploadFailed,
                    ContextUploadErrorType::kServerError);

  histogram_tester.ExpectTotalCount(
      "Lens.Composebox.ContextUpload.SuccessResponseTime", 0);
  histogram_tester.ExpectTotalCount(
      "Lens.Composebox.ContextUpload.FailureResponseTime", 1);
  // Pure network errors without HTTP response headers should not record
  // HttpStatus.
  histogram_tester.ExpectTotalCount("ContextualTasks.FileUpload.HttpStatus", 0);
  histogram_tester.ExpectUniqueSample("ContextualTasks.FileUpload.NetError",
                                      std::abs(net::ERR_INTERNET_DISCONNECTED),
                                      1);
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequestFailure_HttpErrorAndNetError) {
  base::HistogramTester histogram_tester;
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Ensure that the upload request returns HTTP 502 with a net error.
  controller().set_next_file_upload_request_should_return_error(true);
  controller().set_fake_server_response_http_status_code(502);
  controller().set_fake_server_response_net_error_code(net::ERR_FAILED);

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf,
                    ContextUploadStatus::kUploadFailed,
                    ContextUploadErrorType::kServerError);

  histogram_tester.ExpectTotalCount(
      "Lens.Composebox.ContextUpload.SuccessResponseTime", 0);
  histogram_tester.ExpectTotalCount(
      "Lens.Composebox.ContextUpload.FailureResponseTime", 1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.FileUpload.HttpStatus",
                                      502, 1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.FileUpload.NetError",
                                      std::abs(net::ERR_FAILED), 1);
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequestSuccessWithNoLensUsageIntent) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  input_data->has_lens_usage_intent = false;

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Validate the file upload request payload.
  EXPECT_FALSE(controller().last_sent_file_upload_request()->has_lens_intent());
  EXPECT_FALSE(
      controller().last_sent_file_upload_request()->process_image_for_aim());
}

TEST_F(ComposeboxQueryControllerTest, UploadPageContextPdfFileRequestSuccess) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow with multiple context inputs and page
  // context params.
  GURL page_url = GURL("https://www.test.com");
  std::string page_title = "Test Page";
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->page_url = page_url;
  input_data->page_title = page_title;
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);
  // Validate the file upload request payload.
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data(0)
                .content_type(),
            lens::ContentData::CONTENT_TYPE_PDF);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data(1)
                .content_type(),
            lens::ContentData::CONTENT_TYPE_PDF);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data(0)
                .compression_type(),
            kExpectedPdfCompressionType);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data(1)
                .compression_type(),
            kExpectedPdfCompressionType);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .webpage_title(),
            page_title);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .webpage_url(),
            page_url.spec());
  // Check that the vsrid matches that for a pdf upload.
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->sequence_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->image_sequence_id(),
            0);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->long_context_id(),
            1);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .sequence_id(),
            1);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .image_sequence_id(),
            0);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .long_context_id(),
            1);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_PDF);
  // Check that the routing info is in the vsrid.
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->routing_info()
                .cell_address(),
            kTestCellAddress);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->routing_info()
                .server_address(),
            kTestServerAddress);
}

#if !BUILDFLAG(IS_IOS)
TEST_F(ComposeboxQueryControllerTest,
       UploadPageContextPdfFileWithViewportSeparateRequestIdsRequestSuccess) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow with multiple context inputs and page
  // context params.
  GURL page_url = GURL("https://www.test.com");
  std::string page_title = "Test Page";
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->page_url = page_url;
  input_data->page_title = page_title;
  input_data->pdf_current_page = 1;
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);  // Fill with a solid color
  input_data->viewport_screenshot = bitmap;
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Get the file and viewport upload requests.
  std::optional<lens::LensOverlayServerRequest> file_upload_request;
  std::optional<lens::LensOverlayServerRequest> viewport_upload_request;
  if (controller()
          .recent_sent_upload_request(0)
          ->objects_request()
          .has_image_data()) {
    EXPECT_FALSE(controller()
                     .recent_sent_upload_request(1)
                     ->objects_request()
                     .has_image_data());
    viewport_upload_request = controller().recent_sent_upload_request(0);
    file_upload_request = controller().recent_sent_upload_request(1);
  } else {
    EXPECT_TRUE(controller()
                    .recent_sent_upload_request(1)
                    ->objects_request()
                    .has_image_data());
    file_upload_request = controller().recent_sent_upload_request(0);
    viewport_upload_request = controller().recent_sent_upload_request(1);
  }

  // Validate that the media types specify just the type of context in the
  // individual upload request, instead of PDF_AND_IMAGE.
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_PDF);
  EXPECT_EQ(viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  // Validate that the file upload request and the viewport upload request have
  // different request id UUIDs but the same context_id.
  EXPECT_NE(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .uuid(),
            viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .uuid());
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .context_id(),
            viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .context_id());

  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Check that the contextual inputs param contains the request ids.
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  EXPECT_EQ(contextual_inputs.inputs_size(), 2);

  // The files may be in any order, so find the corresponding request ids.
  bool viewport_contextual_input_is_first_file =
      contextual_inputs.inputs(0).request_id().uuid() ==
      viewport_upload_request->objects_request()
          .request_context()
          .request_id()
          .uuid();
  const auto& viewport_contextual_input_from_cinpts =
      contextual_inputs.inputs(viewport_contextual_input_is_first_file ? 0 : 1);
  const auto& pdf_contextual_input_from_cinpts =
      contextual_inputs.inputs(viewport_contextual_input_is_first_file ? 1 : 0);

  // Check that the media types are different and match the expected media
  // types.
  EXPECT_EQ(viewport_contextual_input_from_cinpts.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  EXPECT_EQ(pdf_contextual_input_from_cinpts.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_PDF);

  // Check that the request_ids in cinpts have different UUIDs and the same
  // context_id.
  EXPECT_NE(viewport_contextual_input_from_cinpts.request_id().uuid(),
            pdf_contextual_input_from_cinpts.request_id().uuid());
  EXPECT_EQ(viewport_contextual_input_from_cinpts.request_id().context_id(),
            pdf_contextual_input_from_cinpts.request_id().context_id());

  // Check that is_viewport_image is set only on the viewport contextual input.
  EXPECT_TRUE(viewport_contextual_input_from_cinpts.is_viewport_image());
  EXPECT_FALSE(pdf_contextual_input_from_cinpts.is_viewport_image());
}

TEST_F(ComposeboxQueryControllerTest, CreateSearchUrlWithInvocationSource) {
  CreateController(/*send_lns_surface=*/false);
  controller().InitializeIfNeeded();

  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test query";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->invocation_source =
      lens::LensOverlayInvocationSource::kAppMenu;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  std::string source_param;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, "source", &source_param));
  EXPECT_EQ(source_param, "chrome.crn.menu");
}

TEST_F(ComposeboxQueryControllerTest, CreateSearchUrlWithVoiceSearch) {
  CreateController(/*send_lns_surface=*/false);
  controller().InitializeIfNeeded();

  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test voice query";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->is_voice_search = true;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  std::string gs_ivs_param;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, "gs_ivs", &gs_ivs_param));
  EXPECT_EQ(gs_ivs_param, "1");
}

TEST_F(ComposeboxQueryControllerTest, CreateSearchUrl_WithDriveId) {
  CreateController(/*send_lns_surface=*/false);
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kUnknown;
  input_data->mime_type_string = "application/vnd.google-apps.document";
  input_data->drive_id = "test_drive_id";
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kUnknown));
  input_data->upload_type = lens::LensOverlayContextualInputUploadType::
      CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kUnknown);

  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test query";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: vsrid parameter is not present.
  std::string vsrid_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(aim_url, "vsrid", &vsrid_value));

  // Assert: cinpts parameter is present and contains the drive_id.
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  EXPECT_EQ(contextual_inputs.inputs_size(), 1);
  EXPECT_EQ(contextual_inputs.inputs(0).drive_id(), "test_drive_id");
  EXPECT_EQ(contextual_inputs.inputs(0).request_id().uuid(),
            controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->uuid());
}

TEST_F(ComposeboxQueryControllerTest, CreateClientToAimRequestWithVoiceSearch) {
  controller().InitializeIfNeeded();

  std::unique_ptr<CreateClientToAimRequestInfo> client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  client_to_aim_request_info->query_text = "voice query";
  client_to_aim_request_info->query_text_source =
      lens::QueryPayload::QUERY_TEXT_SOURCE_VOICE_INPUT;
  client_to_aim_request_info->query_start_time = kTestQueryStartTime;

  std::optional<lens::ClientToAimMessage> client_to_aim_request =
      controller().CreateClientToAimRequest(
          std::move(client_to_aim_request_info));

  ASSERT_TRUE(client_to_aim_request.has_value());
  EXPECT_EQ(client_to_aim_request->submit_query().payload().query_text(),
            "voice query");
  EXPECT_EQ(client_to_aim_request->submit_query().payload().query_text_source(),
            lens::QueryPayload::QUERY_TEXT_SOURCE_VOICE_INPUT);
  auto cgi_params =
      client_to_aim_request->submit_query().payload().cgi_params();
  ASSERT_TRUE(cgi_params.contains("gs_ivs"));
  EXPECT_EQ(cgi_params.at("gs_ivs"), "1");
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPageContextPdfFileWithViewportRequestSuccess) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow with multiple context inputs and page
  // context params.
  GURL page_url = GURL("https://www.test.com");
  std::string page_title = "Test Page";
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->page_url = page_url;
  input_data->page_title = page_title;
  input_data->pdf_current_page = 1;
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);  // Fill with a solid color
  input_data->viewport_screenshot = bitmap;
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Get the file and viewport upload requests.
  std::optional<lens::LensOverlayServerRequest> file_upload_request;
  std::optional<lens::LensOverlayServerRequest> viewport_upload_request;
  if (controller()
          .recent_sent_upload_request(0)
          ->objects_request()
          .has_image_data()) {
    EXPECT_FALSE(controller()
                     .recent_sent_upload_request(1)
                     ->objects_request()
                     .has_image_data());
    viewport_upload_request = controller().recent_sent_upload_request(0);
    file_upload_request = controller().recent_sent_upload_request(1);
  } else {
    EXPECT_TRUE(controller()
                    .recent_sent_upload_request(1)
                    ->objects_request()
                    .has_image_data());
    file_upload_request = controller().recent_sent_upload_request(0);
    viewport_upload_request = controller().recent_sent_upload_request(1);
  }

  // Validate the file upload request payload.
  EXPECT_EQ(file_upload_request->objects_request()
                .payload()
                .content()
                .content_data(0)
                .content_type(),
            lens::ContentData::CONTENT_TYPE_PDF);
  EXPECT_EQ(file_upload_request->objects_request()
                .payload()
                .content()
                .content_data(0)
                .compression_type(),
            kExpectedPdfCompressionType);
  EXPECT_EQ(file_upload_request->objects_request()
                .payload()
                .content()
                .webpage_title(),
            page_title);
  EXPECT_EQ(
      file_upload_request->objects_request().payload().content().webpage_url(),
      page_url.spec());
  EXPECT_TRUE(file_upload_request->process_image_for_aim());
  // Validate the viewport upload request payload.
  EXPECT_EQ(viewport_upload_request->objects_request()
                .image_data()
                .image_metadata()
                .width(),
            100);
  EXPECT_EQ(viewport_upload_request->objects_request()
                .image_data()
                .image_metadata()
                .height(),
            100);
  EXPECT_EQ(viewport_upload_request->objects_request()
                .viewport_request_context()
                .pdf_page_number(),
            1);
  // Check that the vsrid matches that for a pdf upload with viewport.
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->sequence_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->image_sequence_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->long_context_id(),
            1);
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .sequence_id(),
            1);
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .image_sequence_id(),
            1);
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .long_context_id(),
            1);
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_PDF_AND_IMAGE);
  EXPECT_EQ(file_upload_request->objects_request()
                .viewport_request_context()
                .pdf_page_number(),
            1);
  EXPECT_EQ(viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .sequence_id(),
            1);
  EXPECT_EQ(viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .image_sequence_id(),
            1);
  EXPECT_EQ(viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .long_context_id(),
            1);
  EXPECT_EQ(viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_PDF_AND_IMAGE);
  EXPECT_TRUE(viewport_upload_request->process_image_for_aim());
  EXPECT_FALSE(
      viewport_upload_request->objects_request().process_image_async());
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPageContextWithViewportProcessImageAsyncEnabled) {
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  auto input_data = std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(lens::ContextualInput(
      std::vector<uint8_t>(), lens::MimeType::kAnnotatedPageContent));
  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);
  input_data->viewport_screenshot = bitmap;
  input_data->process_image_async = true;

  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kAnnotatedPageContent);

  std::optional<lens::LensOverlayServerRequest> first_request =
      controller().recent_sent_upload_request(0);
  std::optional<lens::LensOverlayServerRequest> second_request =
      controller().recent_sent_upload_request(1);
  ASSERT_TRUE(first_request.has_value());
  ASSERT_TRUE(second_request.has_value());
  std::optional<lens::LensOverlayServerRequest> viewport_request =
      first_request->objects_request().has_image_data() ? first_request
                                                        : second_request;
  std::optional<lens::LensOverlayServerRequest> page_content_request =
      first_request->objects_request().has_image_data() ? second_request
                                                        : first_request;

  EXPECT_TRUE(viewport_request->objects_request().has_image_data());
  EXPECT_TRUE(viewport_request->objects_request().process_image_async());
  EXPECT_FALSE(page_content_request->objects_request().has_image_data());
  EXPECT_FALSE(page_content_request->objects_request().process_image_async());
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPageContextWebpageContentWithViewportRequestSuccess) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow with context inputs and page context
  // params.
  GURL page_url = GURL("https://www.test.com");
  std::string page_title = "Test Page";
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->page_url = page_url;
  input_data->page_title = page_title;
  input_data->context_input->push_back(lens::ContextualInput(
      std::vector<uint8_t>(), lens::MimeType::kAnnotatedPageContent));
  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);  // Fill with a solid color
  input_data->viewport_screenshot = bitmap;
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kAnnotatedPageContent);

  // Act: Create the destination URL for the query. The destination URL can
  // only be created after the cluster info is received.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Verify that the vsint parameter is NOT present in the URL.
  std::string vsint_param;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      aim_url, kVisualSearchInteractionDataParameterKey, &vsint_param));

  // Get the file and viewport upload requests.
  std::optional<lens::LensOverlayServerRequest> file_upload_request;
  std::optional<lens::LensOverlayServerRequest> viewport_upload_request;
  if (controller()
          .recent_sent_upload_request(0)
          ->objects_request()
          .has_image_data()) {
    EXPECT_FALSE(controller()
                     .recent_sent_upload_request(1)
                     ->objects_request()
                     .has_image_data());
    viewport_upload_request = controller().recent_sent_upload_request(0);
    file_upload_request = controller().recent_sent_upload_request(1);
  } else {
    EXPECT_TRUE(controller()
                    .recent_sent_upload_request(1)
                    ->objects_request()
                    .has_image_data());
    file_upload_request = controller().recent_sent_upload_request(0);
    viewport_upload_request = controller().recent_sent_upload_request(1);
  }

  // Validate the file upload request payload.
  EXPECT_EQ(file_upload_request->objects_request()
                .payload()
                .content()
                .content_data(0)
                .content_type(),
            lens::ContentData::CONTENT_TYPE_ANNOTATED_PAGE_CONTENT);
  // Only pdf data is compressed - annotated page content should not be.
  EXPECT_EQ(file_upload_request->objects_request()
                .payload()
                .content()
                .content_data(0)
                .compression_type(),
            lens::CompressionType::UNCOMPRESSED);
  EXPECT_EQ(file_upload_request->objects_request()
                .payload()
                .content()
                .webpage_title(),
            page_title);
  EXPECT_EQ(
      file_upload_request->objects_request().payload().content().webpage_url(),
      page_url.spec());
  // Validate the viewport upload request payload.
  EXPECT_EQ(viewport_upload_request->objects_request()
                .image_data()
                .image_metadata()
                .width(),
            100);
  EXPECT_EQ(viewport_upload_request->objects_request()
                .image_data()
                .image_metadata()
                .height(),
            100);
  // Check that the vsrid matches that for a webpage content upload with
  // viewport.
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->sequence_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->image_sequence_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->long_context_id(),
            1);
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .sequence_id(),
            1);
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .image_sequence_id(),
            1);
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .long_context_id(),
            1);
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE_AND_IMAGE);
  EXPECT_EQ(viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .sequence_id(),
            1);
  EXPECT_EQ(viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .image_sequence_id(),
            1);
  EXPECT_EQ(viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .long_context_id(),
            1);
  EXPECT_EQ(viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE_AND_IMAGE);

  // Check that the Lens request id in the AIM url is in cinpts.
  std::string vsrid_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(aim_url, kRequestIdParameterKey,
                                          &vsrid_value));
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  ASSERT_EQ(contextual_inputs.inputs_size(), 1);
  EXPECT_EQ(lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE_AND_IMAGE,
            contextual_inputs.inputs(0).request_id().media_type());

  // Check that the amc is present and set to 1.
  std::string amc_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      aim_url, kAimMultiContextQueryParameter, &amc_value));
  EXPECT_EQ(amc_value, "1");
}

TEST_F(
    ComposeboxQueryControllerTest,
    UploadPageContextWebpageContentWithViewportSeparateRequestIdsRequestSuccess) {
  CreateController(
      /*send_lns_surface=*/true,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow with context inputs and page context
  // params.
  GURL page_url = GURL("https://www.test.com");
  std::string page_title = "Test Page";
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->page_url = page_url;
  input_data->page_title = page_title;
  input_data->context_input->push_back(lens::ContextualInput(
      std::vector<uint8_t>(), lens::MimeType::kAnnotatedPageContent));
  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);  // Fill with a solid color
  input_data->viewport_screenshot = bitmap;
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kAnnotatedPageContent);

  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Check that the lns_surface parameter is present and set to
  // kLnsSurfaceParameterValue ("42", lens::SURFACE_LENS_OVERLAY) because the
  // viewport image upload sets has_image_upload = true.
  std::string lns_surface_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kLnsSurfaceParameterKey,
                                         &lns_surface_value));
  EXPECT_EQ(lns_surface_value, kLnsSurfaceParameterValue);

  // Check that CreateSuggestInputs for the file sets has_encoded_request_id and
  // contextual_visual_input_type is "wp".
  auto suggest_inputs = controller().CreateSuggestInputs({file_token});
  ASSERT_TRUE(suggest_inputs);
  EXPECT_TRUE(suggest_inputs->has_encoded_request_id());
  EXPECT_EQ(suggest_inputs->contextual_visual_input_type(), "wp");

  // Get the file and viewport upload requests.
  std::optional<lens::LensOverlayServerRequest> file_upload_request;
  std::optional<lens::LensOverlayServerRequest> viewport_upload_request;
  if (controller()
          .recent_sent_upload_request(0)
          ->objects_request()
          .has_image_data()) {
    EXPECT_FALSE(controller()
                     .recent_sent_upload_request(1)
                     ->objects_request()
                     .has_image_data());
    viewport_upload_request = controller().recent_sent_upload_request(0);
    file_upload_request = controller().recent_sent_upload_request(1);
  } else {
    EXPECT_TRUE(controller()
                    .recent_sent_upload_request(1)
                    ->objects_request()
                    .has_image_data());
    file_upload_request = controller().recent_sent_upload_request(0);
    viewport_upload_request = controller().recent_sent_upload_request(1);
  }

  // Validate that the media types specify just the type of context in the
  // individual upload request, instead of WEBPAGE_AND_IMAGE.
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE);
  EXPECT_EQ(viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  EXPECT_NE(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .uuid(),
            viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .uuid());
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .context_id(),
            viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .context_id());

  // Check that the contextual inputs param contains both request ids and that
  // is_viewport_image, uuid, and context_id are properly set.
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  EXPECT_EQ(contextual_inputs.inputs_size(), 2);

  bool viewport_contextual_input_is_first_file =
      contextual_inputs.inputs(0).request_id().uuid() ==
      viewport_upload_request->objects_request()
          .request_context()
          .request_id()
          .uuid();
  const auto& viewport_contextual_input_from_cinpts =
      contextual_inputs.inputs(viewport_contextual_input_is_first_file ? 0 : 1);
  const auto& webpage_contextual_input_from_cinpts =
      contextual_inputs.inputs(viewport_contextual_input_is_first_file ? 1 : 0);

  EXPECT_EQ(viewport_contextual_input_from_cinpts.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  EXPECT_EQ(webpage_contextual_input_from_cinpts.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE);

  EXPECT_NE(viewport_contextual_input_from_cinpts.request_id().uuid(),
            webpage_contextual_input_from_cinpts.request_id().uuid());
  EXPECT_EQ(viewport_contextual_input_from_cinpts.request_id().context_id(),
            webpage_contextual_input_from_cinpts.request_id().context_id());

  EXPECT_TRUE(viewport_contextual_input_from_cinpts.is_viewport_image());
  EXPECT_FALSE(webpage_contextual_input_from_cinpts.is_viewport_image());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_SeparateViewportRequestIds_SendsUploadTypeOnBothInputs) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  auto input_data = std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->page_url = GURL("https://www.test.com");
  input_data->page_title = "Test Page";
  input_data->pdf_current_page = 1;
  input_data->is_implicit_upload = false;
  input_data->upload_type = lens::LensOverlayContextualInputUploadType::
      CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);
  input_data->viewport_screenshot = bitmap;
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  ASSERT_EQ(contextual_inputs.inputs_size(), 2);

  // Both inputs must have upload_type set to EXPLICIT, distinct UUIDs, and the
  // same context_id.
  EXPECT_TRUE(contextual_inputs.inputs(0).has_upload_type());
  EXPECT_EQ(contextual_inputs.inputs(0).upload_type(),
            lens::LensOverlayContextualInputUploadType::
                CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT);
  EXPECT_TRUE(contextual_inputs.inputs(1).has_upload_type());
  EXPECT_EQ(contextual_inputs.inputs(1).upload_type(),
            lens::LensOverlayContextualInputUploadType::
                CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT);
  EXPECT_NE(contextual_inputs.inputs(0).request_id().uuid(),
            contextual_inputs.inputs(1).request_id().uuid());
  EXPECT_EQ(contextual_inputs.inputs(0).request_id().context_id(),
            contextual_inputs.inputs(1).request_id().context_id());

  bool viewport_is_first = contextual_inputs.inputs(0).is_viewport_image();
  EXPECT_NE(contextual_inputs.inputs(0).is_viewport_image(),
            contextual_inputs.inputs(1).is_viewport_image());
  EXPECT_TRUE(
      contextual_inputs.inputs(viewport_is_first ? 0 : 1).is_viewport_image());
  EXPECT_FALSE(
      contextual_inputs.inputs(viewport_is_first ? 1 : 0).is_viewport_image());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSuggestInputs_MultifileWithViewportSeparateRequestIds) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/true);
  StartSession();

  // Upload file 1: PDF with viewport.
  const base::UnguessableToken pdf_token = base::UnguessableToken::Create();
  auto pdf_input_data = std::make_unique<lens::ContextualInputData>();
  pdf_input_data->primary_content_type = lens::MimeType::kPdf;
  pdf_input_data->context_input = std::vector<lens::ContextualInput>();
  pdf_input_data->page_url = GURL("https://www.pdf.com");
  pdf_input_data->page_title = "PDF Page";
  pdf_input_data->pdf_current_page = 1;
  pdf_input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  SkBitmap pdf_bitmap;
  pdf_bitmap.allocN32Pixels(100, 100);
  pdf_bitmap.eraseColor(SK_ColorRED);
  pdf_input_data->viewport_screenshot = pdf_bitmap;
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  controller().StartFileUploadFlow(pdf_token, std::move(pdf_input_data),
                                   image_options);
  WaitForFileUpload(pdf_token, lens::MimeType::kPdf);

  // Upload file 2: Webpage with viewport.
  const base::UnguessableToken webpage_token = base::UnguessableToken::Create();
  auto webpage_input_data = std::make_unique<lens::ContextualInputData>();
  webpage_input_data->primary_content_type =
      lens::MimeType::kAnnotatedPageContent;
  webpage_input_data->context_input = std::vector<lens::ContextualInput>();
  webpage_input_data->page_url = GURL("https://www.webpage.com");
  webpage_input_data->page_title = "Webpage Page";
  webpage_input_data->context_input->push_back(lens::ContextualInput(
      std::vector<uint8_t>(), lens::MimeType::kAnnotatedPageContent));
  SkBitmap webpage_bitmap;
  webpage_bitmap.allocN32Pixels(100, 100);
  webpage_bitmap.eraseColor(SK_ColorBLUE);
  webpage_input_data->viewport_screenshot = webpage_bitmap;
  controller().StartFileUploadFlow(webpage_token, std::move(webpage_input_data),
                                   image_options);
  WaitForFileUpload(webpage_token, lens::MimeType::kAnnotatedPageContent);

  auto suggest_inputs =
      controller().CreateSuggestInputs({pdf_token, webpage_token});
  ASSERT_TRUE(suggest_inputs);
  EXPECT_TRUE(suggest_inputs->has_encoded_contextual_inputs());

  std::string decoded_contextual_inputs;
  EXPECT_TRUE(
      base::Base64UrlDecode(suggest_inputs->encoded_contextual_inputs(),
                            base::Base64UrlDecodePolicy::DISALLOW_PADDING,
                            &decoded_contextual_inputs));

  lens::LensOverlayContextualInputs contextual_inputs;
  EXPECT_TRUE(contextual_inputs.ParseFromString(decoded_contextual_inputs));
  EXPECT_EQ(contextual_inputs.inputs_size(), 4);

  int document_count = 0;
  int viewport_count = 0;
  std::set<int64_t> document_context_ids;
  std::set<int64_t> viewport_context_ids;
  std::set<uint64_t> all_uuids;

  for (const auto& input : contextual_inputs.inputs()) {
    all_uuids.insert(input.request_id().uuid());
    if (input.is_viewport_image()) {
      viewport_count++;
      EXPECT_EQ(input.request_id().media_type(),
                lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
      viewport_context_ids.insert(input.request_id().context_id());
    } else {
      document_count++;
      EXPECT_TRUE(input.request_id().media_type() ==
                      lens::LensOverlayRequestId::MEDIA_TYPE_PDF ||
                  input.request_id().media_type() ==
                      lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE);
      document_context_ids.insert(input.request_id().context_id());
    }
  }

  EXPECT_EQ(document_count, 2);
  EXPECT_EQ(viewport_count, 2);
  EXPECT_EQ(all_uuids.size(), 4u);
  EXPECT_EQ(document_context_ids.size(), 2u);
  EXPECT_EQ(document_context_ids, viewport_context_ids);
}

TEST_F(ComposeboxQueryControllerTest,
       DelayedClusterInfoRoutingInfoPropagatesToViewportRequestId) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/true);

  // Set up custom routing info on cluster info response.
  lens::LensOverlayServerClusterInfoResponse cluster_info_response;
  cluster_info_response.set_search_session_id(kTestSearchSessionId);
  cluster_info_response.set_server_session_id(kTestServerSessionId);
  cluster_info_response.mutable_routing_info()->set_cell_address(
      "test_cell_address");
  cluster_info_response.mutable_routing_info()->set_server_address(
      "test_server_address");
  controller().set_fake_cluster_info_response(cluster_info_response);

  // Start the session, which initiates the cluster info request.
  controller().InitializeIfNeeded();

  // Call StartFileUploadFlow with PDF + viewport before cluster info response
  // arrives.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  auto input_data = std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->page_url = GURL("https://www.test.com");
  input_data->page_title = "Test Page";
  input_data->pdf_current_page = 1;
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);
  input_data->viewport_screenshot = bitmap;
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  std::optional<lens::LensOverlayServerRequest> file_upload_request;
  std::optional<lens::LensOverlayServerRequest> viewport_upload_request;
  if (controller()
          .recent_sent_upload_request(0)
          ->objects_request()
          .has_image_data()) {
    viewport_upload_request = controller().recent_sent_upload_request(0);
    file_upload_request = controller().recent_sent_upload_request(1);
  } else {
    file_upload_request = controller().recent_sent_upload_request(0);
    viewport_upload_request = controller().recent_sent_upload_request(1);
  }

  ASSERT_TRUE(file_upload_request.has_value());
  ASSERT_TRUE(viewport_upload_request.has_value());

  EXPECT_NE(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .uuid(),
            viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .uuid());
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .context_id(),
            viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .context_id());

  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .routing_info()
                .server_address(),
            "test_server_address");
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .routing_info()
                .cell_address(),
            "test_cell_address");

  EXPECT_EQ(viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .routing_info()
                .server_address(),
            "test_server_address");
  EXPECT_EQ(viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .routing_info()
                .cell_address(),
            "test_cell_address");

  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  ASSERT_EQ(contextual_inputs.inputs_size(), 2);
  EXPECT_NE(contextual_inputs.inputs(0).request_id().uuid(),
            contextual_inputs.inputs(1).request_id().uuid());
  EXPECT_EQ(contextual_inputs.inputs(0).request_id().context_id(),
            contextual_inputs.inputs(1).request_id().context_id());
  EXPECT_EQ(
      contextual_inputs.inputs(0).request_id().routing_info().server_address(),
      "test_server_address");
  EXPECT_EQ(
      contextual_inputs.inputs(0).request_id().routing_info().cell_address(),
      "test_cell_address");
  EXPECT_EQ(
      contextual_inputs.inputs(1).request_id().routing_info().server_address(),
      "test_server_address");
  EXPECT_EQ(
      contextual_inputs.inputs(1).request_id().routing_info().cell_address(),
      "test_cell_address");
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPageContextPdfFileWithViewportButViewportsDisabledRequestSuccess) {
  // Create the controller with viewports disabled.
  CreateController(/*send_lns_surface=*/false,
                   /*suppress_lns_surface_param_if_no_image=*/true,
                   /*enable_viewport_images=*/false);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow with viewport and pdf context inputs.
  GURL page_url = GURL("https://www.test.com");
  std::string page_title = "Test Page";
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->page_url = page_url;
  input_data->page_title = page_title;
  input_data->pdf_current_page = 1;
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);  // Fill with a solid color
  input_data->viewport_screenshot = bitmap;
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Get the file and viewport upload requests.
  std::optional<lens::LensOverlayServerRequest> file_upload_request =
      controller().last_sent_file_upload_request();

  // Validate the file upload request payload.
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_PDF);
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_F(ComposeboxQueryControllerTest,
       UploadPageContextWebpageContentWithPageContextIneligibleFailure) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow with context inputs and page context
  // params.
  GURL page_url = GURL("https://www.test.com");
  std::string page_title = "Test Page";
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->page_url = page_url;
  input_data->page_title = page_title;
  input_data->context_input->push_back(lens::ContextualInput(
      std::vector<uint8_t>(), lens::MimeType::kAnnotatedPageContent));
  input_data->is_page_context_eligible = false;
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   std::nullopt);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kAnnotatedPageContent,
                    ContextUploadStatus::kValidationFailed,
                    ContextUploadErrorType::kBrowserProcessingError,
                    /*expect_suggest_signals_ready=*/false);
}

TEST_F(ComposeboxQueryControllerTest, UploadInvalidMimeTypeFileRequestFailure) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();

  lens::MimeType mime_type = lens::MimeType::kJson;
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = mime_type;

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, mime_type,
                    ContextUploadStatus::kValidationFailed,
                    ContextUploadErrorType::kBrowserProcessingError,
                    /*expect_suggest_signals_ready=*/false);
}

TEST_F(ComposeboxQueryControllerTest, UploadUnknownMimeTypeFileRequestSuccess) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kUnknown;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->page_title = "Title";
  input_data->parsed_url = "https://www.example.com";

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kUnknown);

  // Validate the file upload request payload.
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .webpage_title(),
            "Title");
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .webpage_url(),
            "https://www.example.com");
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data_size(),
            0);
}

TEST_F(ComposeboxQueryControllerTest, UploadFileRequestSuccessWithOAuth) {
  // Arrange: Make primary account available.
  identity_test_env()->MakePrimaryAccountAvailable(
      kTestUser, signin::ConsentLevel::kSignin);

  // Act: Start the session.
  controller().InitializeIfNeeded();
  controller().TriggerFetchClusterInfo();

  identity_test_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      access_token_info().token, access_token_info().expiration_time,
      access_token_info().id_token);

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());
  identity_test_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      access_token_info().token, access_token_info().expiration_time,
      access_token_info().id_token);

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);
}

TEST_F(ComposeboxQueryControllerTest, UploadFileAndWaitForClusterInfoExpire) {
  // Enable cluster info TTL.
  controller().set_enable_cluster_info_ttl(true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Wait 1 hour.
  task_environment().FastForwardBy(base::Hours(1));

  // Assert: Validate file upload request and status changes.

  ContextUploadStatusTuple expired_file_upload_status =
      context_upload_status_future_.Take();
  EXPECT_EQ(file_token, std::get<0>(expired_file_upload_status));
  EXPECT_EQ(lens::MimeType::kPdf, std::get<1>(expired_file_upload_status));
  EXPECT_EQ(ContextUploadStatus::kUploadExpired,
            std::get<2>(expired_file_upload_status));
  EXPECT_EQ(std::nullopt, std::get<3>(expired_file_upload_status));
}

TEST_F(ComposeboxQueryControllerTest,
       UploadFileAndWaitForClusterInfoExpireWithObserverDeletingFile) {
  // Enable cluster info TTL.
  controller().set_enable_cluster_info_ttl(true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Arrange: Delete the file synchronously when its upload expires.
  DeleteFileOnStatusObserver deleting_observer(
      controller(), ContextUploadStatus::kUploadExpired);

  // Wait 1 hour for cluster info TTL expiration.
  task_environment().FastForwardBy(base::Hours(1));

  // Assert: The file was deleted cleanly when its upload expired without
  // writing to freed `FileInfo`.
  ContextUploadStatusTuple expired_file_upload_status =
      context_upload_status_future_.Take();
  EXPECT_EQ(file_token, std::get<0>(expired_file_upload_status));
  EXPECT_EQ(lens::MimeType::kPdf, std::get<1>(expired_file_upload_status));
  EXPECT_EQ(ContextUploadStatus::kUploadExpired,
            std::get<2>(expired_file_upload_status));
  EXPECT_EQ(std::nullopt, std::get<3>(expired_file_upload_status));
  EXPECT_EQ(1, deleting_observer.num_deleted_files());
  EXPECT_FALSE(controller().GetFileInfoForTesting(file_token));
}

TEST_F(ComposeboxQueryControllerTest,
       UploadFileRequestFailureWithObserverDeletingFile) {
  // Arrange: Register `deleting_observer` before the test fixture observer so
  // the file is deleted before subsequent observers are notified.
  controller().RemoveObserver(this);
  DeleteFileOnStatusObserver deleting_observer(
      controller(), ContextUploadStatus::kUploadFailed);
  controller().AddObserver(this);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Arrange: Simulate a failure in the file upload request.
  controller().set_next_file_upload_request_should_return_error(true);

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Assert: Subsequent observers still receive the copied `mime_type` cleanly
  // after the earlier observer deleted `FileInfo`.
  WaitForFileUpload(
      file_token, lens::MimeType::kPdf,
      /*expected_status=*/ContextUploadStatus::kUploadFailed,
      /*expected_error_type=*/ContextUploadErrorType::kServerError);
  EXPECT_EQ(1, deleting_observer.num_deleted_files());
  EXPECT_FALSE(controller().GetFileInfoForTesting(file_token));
}

TEST_F(ComposeboxQueryControllerTest,
       UploadFileWithObserverDeletingFileOnProcessing) {
  DeleteFileOnStatusObserver deleting_observer(
      controller(), ContextUploadStatus::kProcessing);
  controller().InitializeIfNeeded();
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());
  EXPECT_EQ(1, deleting_observer.num_deleted_files());
  EXPECT_FALSE(controller().GetFileInfoForTesting(file_token));
}

TEST_F(ComposeboxQueryControllerTest,
       UploadFileWithObserverDeletingFileOnSuggestSignalsReady) {
  controller().InitializeIfNeeded();

  // Upload an initial file so `cluster_info_` is populated before the second
  // upload starts, exercising the synchronous `kProcessingSuggestSignalsReady`
  // notification inside `StartFileUploadFlow()`.
  const base::UnguessableToken first_file_token =
      base::UnguessableToken::Create();
  StartPdfFileUploadFlow(first_file_token,
                         /*file_data=*/std::vector<uint8_t>());
  WaitForClusterInfo();
  WaitForFileUpload(first_file_token, lens::MimeType::kPdf);

  DeleteFileOnStatusObserver deleting_observer(
      controller(), ContextUploadStatus::kProcessingSuggestSignalsReady);
  const base::UnguessableToken second_file_token =
      base::UnguessableToken::Create();
  StartPdfFileUploadFlow(second_file_token,
                         /*file_data=*/std::vector<uint8_t>());
  EXPECT_EQ(1, deleting_observer.num_deleted_files());
  EXPECT_FALSE(controller().GetFileInfoForTesting(second_file_token));
}

TEST_F(ComposeboxQueryControllerTest,
       UploadFileWithAuthHeadersCallbackDeletingFileSynchronously) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      lens::features::kLensComposeboxIdentityDelegation);

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  bool deleted_in_auth_callback = false;
  controller().set_get_auth_headers_callback_for_testing(
      base::BindLambdaForTesting(
          [&](std::optional<size_t> auth_user_index,
              base::OnceCallback<void(std::vector<std::string>)> callback) {
            if (controller().GetFileInfoForTesting(file_token)) {
              deleted_in_auth_callback = controller().DeleteFile(file_token);
            }
            std::move(callback).Run({"Authorization: SAPISIDHASH 123"});
          }));

  controller().TriggerFetchClusterInfo();
  WaitForClusterInfo();

  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());
  EXPECT_TRUE(deleted_in_auth_callback);
  EXPECT_FALSE(controller().GetFileInfoForTesting(file_token));
}

TEST_F(ComposeboxQueryControllerTest,
       UploadFileWithObserverDeletingFileOnUploadStarted) {
  controller().RemoveObserver(this);
  DeleteFileOnStatusObserver deleting_observer(
      controller(), ContextUploadStatus::kUploadStarted);
  controller().AddObserver(this);

  controller().InitializeIfNeeded();
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  ContextUploadStatusTuple processing_status =
      context_upload_status_future_.Take();
  EXPECT_EQ(file_token, std::get<0>(processing_status));
  EXPECT_EQ(lens::MimeType::kPdf, std::get<1>(processing_status));
  EXPECT_EQ(ContextUploadStatus::kProcessing, std::get<2>(processing_status));

  ContextUploadStatusTuple suggest_ready_status =
      context_upload_status_future_.Take();
  EXPECT_EQ(file_token, std::get<0>(suggest_ready_status));
  EXPECT_EQ(lens::MimeType::kPdf, std::get<1>(suggest_ready_status));
  EXPECT_EQ(ContextUploadStatus::kProcessingSuggestSignalsReady,
            std::get<2>(suggest_ready_status));

  ContextUploadStatusTuple upload_started_status =
      context_upload_status_future_.Take();
  EXPECT_EQ(file_token, std::get<0>(upload_started_status));
  EXPECT_EQ(lens::MimeType::kPdf, std::get<1>(upload_started_status));
  EXPECT_EQ(ContextUploadStatus::kUploadStarted,
            std::get<2>(upload_started_status));

  EXPECT_EQ(1, deleting_observer.num_deleted_files());
  EXPECT_FALSE(controller().GetFileInfoForTesting(file_token));

  // Ensure the already-posted upload response callback handles the deleted
  // FileInfo cleanly without UAF.
  task_environment().RunUntilIdle();
  EXPECT_TRUE(context_upload_status_future_.IsEmpty());
}

TEST_F(ComposeboxQueryControllerTest,
       UploadFileRequestWithOAuthAndDelayedClusterInfo) {
  // Arrange: Make primary account available.
  identity_test_env()->MakePrimaryAccountAvailable(
      kTestUser, signin::ConsentLevel::kSignin);
  // Arrange: Listen for the controller state changes.
  base::test::TestFuture<QueryControllerState> controller_state_future;
  controller().set_on_query_controller_state_changed_callback(
      controller_state_future.GetRepeatingCallback());

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow without waiting for the cluster info
  // request to complete.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Assert: Validate file upload status change.
  ContextUploadStatusTuple processing_file_upload_status =
      context_upload_status_future_.Take();
  EXPECT_EQ(file_token, std::get<0>(processing_file_upload_status));
  EXPECT_EQ(lens::MimeType::kPdf, std::get<1>(processing_file_upload_status));
  EXPECT_EQ(ContextUploadStatus::kProcessing,
            std::get<2>(processing_file_upload_status));
  EXPECT_EQ(std::nullopt, std::get<3>(processing_file_upload_status));

  // Act: Send the oauth token for the cluster info or file upload request.
  identity_test_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      access_token_info().token, access_token_info().expiration_time,
      access_token_info().id_token);

  // Act: Send the oauth token for the other request.
  identity_test_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      access_token_info().token, access_token_info().expiration_time,
      access_token_info().id_token);

  // Assert: Validate cluster info request and state changes.
  EXPECT_EQ(QueryControllerState::kAwaitingClusterInfoResponse,
            controller_state_future.Take());
  EXPECT_EQ(QueryControllerState::kAwaitingClusterInfoResponse,
            controller().query_controller_state());

  EXPECT_EQ(QueryControllerState::kClusterInfoReceived,
            controller_state_future.Take());
  EXPECT_EQ(QueryControllerState::kClusterInfoReceived,
            controller().query_controller_state());

  EXPECT_EQ(controller().num_cluster_info_fetch_requests_sent(), 1);

  // Assert: Validate file status changes now that cluster info is received.
  ContextUploadStatusTuple suggest_ready_file_upload_status =
      context_upload_status_future_.Take();
  EXPECT_EQ(file_token, std::get<0>(suggest_ready_file_upload_status));
  EXPECT_EQ(lens::MimeType::kPdf,
            std::get<1>(suggest_ready_file_upload_status));
  EXPECT_EQ(ContextUploadStatus::kProcessingSuggestSignalsReady,
            std::get<2>(suggest_ready_file_upload_status));
  EXPECT_EQ(std::nullopt, std::get<3>(suggest_ready_file_upload_status));

  // Assert: Validate file upload request and status changes.
  ContextUploadStatusTuple upload_started_file_upload_status =
      context_upload_status_future_.Take();
  EXPECT_EQ(file_token, std::get<0>(upload_started_file_upload_status));
  EXPECT_EQ(lens::MimeType::kPdf,
            std::get<1>(upload_started_file_upload_status));
  EXPECT_EQ(ContextUploadStatus::kUploadStarted,
            std::get<2>(upload_started_file_upload_status));
  EXPECT_EQ(std::nullopt, std::get<3>(upload_started_file_upload_status));

  ContextUploadStatusTuple upload_successful_file_upload_status =
      context_upload_status_future_.Take();
  EXPECT_EQ(file_token, std::get<0>(upload_successful_file_upload_status));
  EXPECT_EQ(lens::MimeType::kPdf,
            std::get<1>(upload_successful_file_upload_status));
  EXPECT_EQ(ContextUploadStatus::kUploadSuccessful,
            std::get<2>(upload_successful_file_upload_status));
  EXPECT_EQ(std::nullopt, std::get<3>(upload_successful_file_upload_status));

  EXPECT_EQ(controller().num_file_upload_requests_sent(), 1);
  EXPECT_THAT(GetGsessionIdFromUrl(controller().last_sent_fetch_url()),
              testing::Optional(std::string(kTestServerSessionId)));
}

TEST_F(ComposeboxQueryControllerTest, CreateClientContextHasCorrectValues) {
  // Act: Get the client context.
  lens::LensOverlayClientContext client_context = controller().client_context();

  // Assert: Validate the client context values.
  EXPECT_EQ(client_context.surface(), lens::SURFACE_LENS_OVERLAY);
  EXPECT_EQ(client_context.platform(), lens::PLATFORM_LENS_OVERLAY);
  EXPECT_EQ(client_context.locale_context().language(), kLocale);
  EXPECT_EQ(client_context.locale_context().region(), kRegion);
  EXPECT_EQ(client_context.locale_context().time_zone(), kTimeZone);
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrlRequestQueuedUntilClusterInfoReceived) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow to ensure we attempt a multimodal request.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Act: Generate the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());

  // Assert: The callback has not been run yet because the cluster info is
  // pending.
  EXPECT_FALSE(url_future.IsReady());

  // Act: Wait for the cluster info response.
  WaitForClusterInfo();

  // Assert: The callback has been run now that the cluster info has been
  // received.
  ASSERT_TRUE(url_future.Wait());
  GURL aim_url = url_future.Take();

  // Check that the timestamps are attached to the url to verify the request was
  // processed.
  std::string qsubts_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      aim_url, kQuerySubmissionTimeQueryParameter, &qsubts_value));

  // Verify other expected parameters to ensure it's a valid AIM URL.
  std::string udm_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kSearchModeQueryParameterKey,
                                         &udm_value));
  EXPECT_EQ(udm_value, kAimUdmQueryParameterValue);
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrlWithInvalidClusterInfoReturnsAimUrl) {
  // Arrange: Simulate an error in the cluster info request.
  controller().set_next_cluster_info_request_should_return_error(true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow to ensure we attempt a multimodal request.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Act: Generate the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());

  // Files finished uploading. Ensure that still held back by cluster.
  controller().update_context_upload_status_for_testing(
      file_token, contextual_search::ContextUploadStatus::kUploadSuccessful,
      std::nullopt);

  // Assert: The callback has not been run yet because the cluster info is
  // pending, even though all files are done uploading.
  EXPECT_FALSE(url_future.IsReady());

  // Act: Wait for the cluster info response (which will fail).
  WaitForClusterInfo(QueryControllerState::kClusterInfoInvalid);

  // Assert: The callback should have been run with an AIM URL.
  ASSERT_TRUE(url_future.Wait());
  GURL aim_url = url_future.Take();
  EXPECT_FALSE(aim_url.is_empty());

  // Check that the udm parameter is set to 50 (AIM).
  std::string udm_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kSearchModeQueryParameterKey,
                                         &udm_value));
  EXPECT_EQ(udm_value, kAimUdmQueryParameterValue);
}

TEST_F(
    ComposeboxQueryControllerTest,
    CreateSearchUrlForTextOnlyQueryWhileAwaitingClusterInfoReturnsImmediately) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Generate the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());

  // Assert: The callback has been run immediately because text-only queries are
  // not queued.
  EXPECT_TRUE(url_future.IsReady());
  GURL aim_url = url_future.Take();

  // Check that the timestamps are attached to the url to verify the request was
  // processed.
  std::string qsubts_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      aim_url, kQuerySubmissionTimeQueryParameter, &qsubts_value));

  // Verify other expected parameters to ensure it's a valid AIM URL.
  std::string udm_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kSearchModeQueryParameterKey,
                                         &udm_value));
  EXPECT_EQ(udm_value, kAimUdmQueryParameterValue);
}

TEST_F(ComposeboxQueryControllerTest,
       UnimodalTextQuerySubmittedWithInvalidClusterInfoSuccess) {
  controller().set_next_cluster_info_request_should_return_error(true);

  // Act: Start the session.
  controller().InitializeIfNeeded();
  controller().TriggerFetchClusterInfo();

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo(QueryControllerState::kClusterInfoInvalid);

  // Act: Generate the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: Lens request id is NOT added to unimodal text queries.
  std::string vsrid_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(aim_url, kRequestIdParameterKey,
                                          &vsrid_value));

  // Assert: Gsession id is NOT added to unimodal text queries.
  std::string gsession_id_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(aim_url, kSessionIdQueryParameterKey,
                                          &gsession_id_value));

  // Check that the timestamps are attached to the url.
  std::string qsubts_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      aim_url, kQuerySubmissionTimeQueryParameter, &qsubts_value));

  std::string cud_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      aim_url, kClientUploadDurationQueryParameter, &cud_value));

  // Check that the amc parameter is set to 1.
  std::string amc_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      aim_url, kAimMultiContextQueryParameter, &amc_value));
  EXPECT_EQ(amc_value, "1");
}

TEST_F(ComposeboxQueryControllerTest, QuerySubmitted) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Generate the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: Lens request id is NOT added to unimodal text queries.
  std::string vsrid_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(aim_url, kRequestIdParameterKey,
                                          &vsrid_value));

  // Assert: Gsession id is NOT added to unimodal text queries.
  std::string gsession_id_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(aim_url, kSessionIdQueryParameterKey,
                                          &gsession_id_value));

  // Check that the timestamps are attached to the url.
  std::string qsubts_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      aim_url, kQuerySubmissionTimeQueryParameter, &qsubts_value));

  std::string cud_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      aim_url, kClientUploadDurationQueryParameter, &cud_value));

  // Check that the udm parameter is set to 50 (AIM).
  std::string udm_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kSearchModeQueryParameterKey,
                                         &udm_value));
  EXPECT_EQ(udm_value, kAimUdmQueryParameterValue);
}

TEST_F(ComposeboxQueryControllerTest, QuerySubmittedWithUploadedPdf) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create the destination URL for the query. The destination URL can
  // only be created after the cluster info is received.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Verify that the vsint parameter is NOT present in the URL.
  std::string vsint_param;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      aim_url, kVisualSearchInteractionDataParameterKey, &vsint_param));

  // Assert: Lens request id is sent via cinpts on AIM pdf queries.
  std::string vsrid_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(aim_url, kRequestIdParameterKey,
                                          &vsrid_value));
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  ASSERT_EQ(contextual_inputs.inputs_size(), 1);
  EXPECT_EQ(lens::LensOverlayRequestId::MEDIA_TYPE_PDF,
            contextual_inputs.inputs(0).request_id().media_type());

  // Assert: Gsession id is added to multimodal pdf queries.
  std::string gsession_id_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kSessionIdQueryParameterKey,
                                         &gsession_id_value));
  EXPECT_EQ(kTestSearchSessionId, gsession_id_value);

  // Check that the timestamps are attached to the url.
  std::string qsubts_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      aim_url, kQuerySubmissionTimeQueryParameter, &qsubts_value));

  std::string cud_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      aim_url, kClientUploadDurationQueryParameter, &cud_value));

  // Check that the udm value is set to 50 (AIM).
  std::string udm_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kSearchModeQueryParameterKey,
                                         &udm_value));
  EXPECT_EQ(udm_value, kAimUdmQueryParameterValue);

  // Check that the amc parameter is set to 1.
  std::string amc_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      aim_url, kAimMultiContextQueryParameter, &amc_value));
  EXPECT_EQ(amc_value, "1");
}

TEST_F(ComposeboxQueryControllerTest, CreateClientToAimRequestWithUploadedPdf) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());
  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create the ClientToAimRequest.
  std::unique_ptr<CreateClientToAimRequestInfo> client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  client_to_aim_request_info->query_text = "hello";
  client_to_aim_request_info->query_text_source =
      lens::QueryPayload::QUERY_TEXT_SOURCE_KEYBOARD_INPUT;
  client_to_aim_request_info->file_tokens.push_back(file_token);
  client_to_aim_request_info->query_start_time = kTestQueryStartTime;
  std::optional<lens::ClientToAimMessage> client_to_aim_request =
      controller().CreateClientToAimRequest(
          std::move(client_to_aim_request_info));

  // Assert: The ClientToAimRequest is populated correctly.
  ASSERT_TRUE(client_to_aim_request.has_value());
  ASSERT_EQ(client_to_aim_request->submit_query()
                .payload()
                .lens_image_query_data(0)
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_PDF);
  EXPECT_EQ(client_to_aim_request->submit_query().payload().query_text(),
            "hello");
  EXPECT_EQ(client_to_aim_request->submit_query().payload().query_text_source(),
            lens::QueryPayload::QUERY_TEXT_SOURCE_KEYBOARD_INPUT);
  EXPECT_EQ(client_to_aim_request->submit_query()
                .payload()
                .lens_image_query_data(0)
                .search_session_id(),
            kTestSearchSessionId);
}

TEST_F(ComposeboxQueryControllerTest, CreateClientToAimRequest_WithDriveId) {
  CreateController(/*send_lns_surface=*/false);
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kUnknown;
  input_data->mime_type_string = "application/vnd.google-apps.document";
  input_data->drive_id = "test_drive_id";
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kUnknown));
  input_data->upload_type = lens::LensOverlayContextualInputUploadType::
      CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kUnknown);

  std::unique_ptr<CreateClientToAimRequestInfo> client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  client_to_aim_request_info->query_text = "hello";
  client_to_aim_request_info->file_tokens.push_back(file_token);
  client_to_aim_request_info->query_start_time = kTestQueryStartTime;
  std::optional<lens::ClientToAimMessage> client_to_aim_request =
      controller().CreateClientToAimRequest(
          std::move(client_to_aim_request_info));

  ASSERT_TRUE(client_to_aim_request.has_value());
  ASSERT_EQ(client_to_aim_request->submit_query()
                .payload()
                .lens_image_query_data_size(),
            1);
  EXPECT_EQ(client_to_aim_request->submit_query()
                .payload()
                .lens_image_query_data(0)
                .drive_id(),
            "test_drive_id");
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequest_IncludesToolModeAndModelMode) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Create the ClientToAimRequest with specific tool and model modes.
  std::unique_ptr<CreateClientToAimRequestInfo> client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  client_to_aim_request_info->query_text = "hello";
  client_to_aim_request_info->active_tool =
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH;
  client_to_aim_request_info->active_model =
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO;
  client_to_aim_request_info->query_start_time = kTestQueryStartTime;
  lens::ClientToAimMessage client_to_aim_request =
      controller().CreateClientToAimRequest(
          std::move(client_to_aim_request_info));

  // Assert: The ClientToAimRequest is populated correctly.
  EXPECT_EQ(client_to_aim_request.submit_query().payload().model_mode(),
            lens::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_EQ(client_to_aim_request.submit_query().payload().tool_mode(),
            lens::ToolMode::TOOL_MODE_DEEP_SEARCH);

  // Act: Create another request with different modes.
  std::unique_ptr<CreateClientToAimRequestInfo> client_to_aim_request_info_2 =
      std::make_unique<CreateClientToAimRequestInfo>();
  client_to_aim_request_info_2->query_text = "hello 2";
  client_to_aim_request_info_2->active_tool =
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN;
  client_to_aim_request_info_2->active_model =
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR;
  client_to_aim_request_info_2->query_start_time = kTestQueryStartTime;
  lens::ClientToAimMessage client_to_aim_request_2 =
      controller().CreateClientToAimRequest(
          std::move(client_to_aim_request_info_2));

  // Assert: The second request is also populated correctly.
  EXPECT_EQ(client_to_aim_request_2.submit_query().payload().model_mode(),
            lens::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  EXPECT_EQ(client_to_aim_request_2.submit_query().payload().tool_mode(),
            lens::ToolMode::TOOL_MODE_IMAGE_GEN);
}

TEST_F(ComposeboxQueryControllerTest, CreateClientToAimRequestWithExitTool) {
  controller().InitializeIfNeeded();

  std::unique_ptr<CreateClientToAimRequestInfo> client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  client_to_aim_request_info->exit_tool_info =
      CreateClientToAimRequestInfo::ExitToolInfo{
          .tool_mode = omnibox::ToolMode::TOOL_MODE_CANVAS,
          .new_tool_mode = omnibox::ToolMode::TOOL_MODE_UNSPECIFIED,
      };

  lens::ClientToAimMessage client_to_aim_request =
      controller().CreateClientToAimRequest(
          std::move(client_to_aim_request_info));

  EXPECT_TRUE(client_to_aim_request.has_exit_tool());
  EXPECT_FALSE(client_to_aim_request.has_submit_query());
  EXPECT_EQ(client_to_aim_request.exit_tool().payload().tool_mode(),
            lens::ToolMode::TOOL_MODE_CANVAS);
  EXPECT_EQ(client_to_aim_request.exit_tool().payload().new_tool_mode(),
            lens::ToolMode::TOOL_MODE_UNSPECIFIED);
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequestWithAdditionalCgiParams) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Create the ClientToAimRequest.
  std::unique_ptr<CreateClientToAimRequestInfo> client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  client_to_aim_request_info->query_text = "hello";
  client_to_aim_request_info->query_text_source =
      lens::QueryPayload::QUERY_TEXT_SOURCE_KEYBOARD_INPUT;
  client_to_aim_request_info->additional_cgi_params["key1"] = "value1";
  client_to_aim_request_info->additional_cgi_params["key2"] = "value2";

  std::optional<lens::ClientToAimMessage> client_to_aim_request =
      controller().CreateClientToAimRequest(
          std::move(client_to_aim_request_info));

  // Assert: The ClientToAimRequest is populated correctly.
  ASSERT_TRUE(client_to_aim_request.has_value());
  EXPECT_EQ(client_to_aim_request->submit_query().payload().query_text(),
            "hello");
  EXPECT_EQ(client_to_aim_request->submit_query().payload().query_text_source(),
            lens::QueryPayload::QUERY_TEXT_SOURCE_KEYBOARD_INPUT);
  const auto& params =
      client_to_aim_request->submit_query().payload().cgi_params();
  EXPECT_EQ(params.size(), 2u);
  EXPECT_EQ(params.at("key1"), "value1");
  EXPECT_EQ(params.at("key2"), "value2");
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequestWithContextTurnMetadata) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Create the ClientToAimRequest.
  std::unique_ptr<CreateClientToAimRequestInfo> client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  client_to_aim_request_info->query_text = "hello";
  client_to_aim_request_info->query_text_source =
      lens::QueryPayload::QUERY_TEXT_SOURCE_KEYBOARD_INPUT;
  client_to_aim_request_info->context_turn_metadata.push_back(
      lens::ContextTurnMetadata());
  client_to_aim_request_info->context_turn_metadata[0].set_context_id(1);
  client_to_aim_request_info->context_turn_metadata[0]
      .mutable_tab_metadata()
      ->set_is_active_tab(true);

  std::optional<lens::ClientToAimMessage> client_to_aim_request =
      controller().CreateClientToAimRequest(
          std::move(client_to_aim_request_info));

  // Assert: The ClientToAimRequest is populated correctly.
  ASSERT_TRUE(client_to_aim_request.has_value());
  EXPECT_EQ(client_to_aim_request->submit_query().payload().query_text(),
            "hello");
  EXPECT_EQ(client_to_aim_request->submit_query().payload().query_text_source(),
            lens::QueryPayload::QUERY_TEXT_SOURCE_KEYBOARD_INPUT);
  EXPECT_EQ(client_to_aim_request->submit_query()
                .payload()
                .context_turn_metadata_size(),
            1);
  const auto& context_turn_metadata =
      client_to_aim_request->submit_query().payload().context_turn_metadata(0);
  EXPECT_EQ(context_turn_metadata.context_id(), 1);
  EXPECT_TRUE(context_turn_metadata.tab_metadata().is_active_tab());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequestWithRemovedContexts) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Create the ClientToAimRequest.
  std::unique_ptr<CreateClientToAimRequestInfo> client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  client_to_aim_request_info->query_text = "hello";
  client_to_aim_request_info->query_text_source =
      lens::QueryPayload::QUERY_TEXT_SOURCE_KEYBOARD_INPUT;

  lens::LensOverlayRequestId removed_context_1;
  removed_context_1.set_uuid(12345);
  removed_context_1.set_sequence_id(1);

  lens::LensOverlayRequestId removed_context_2;
  removed_context_2.set_uuid(67890);
  removed_context_2.set_sequence_id(2);

  client_to_aim_request_info->removed_contexts.push_back(removed_context_1);
  client_to_aim_request_info->removed_contexts.push_back(removed_context_2);

  lens::ClientToAimMessage client_to_aim_request =
      controller().CreateClientToAimRequest(
          std::move(client_to_aim_request_info));

  // Assert: The ClientToAimRequest is populated correctly.
  EXPECT_EQ(client_to_aim_request.submit_query().payload().query_text(),
            "hello");
  EXPECT_EQ(client_to_aim_request.submit_query().payload().query_text_source(),
            lens::QueryPayload::QUERY_TEXT_SOURCE_KEYBOARD_INPUT);
  ASSERT_EQ(
      client_to_aim_request.submit_query().payload().expired_lens_ids_size(),
      2);
  EXPECT_EQ(client_to_aim_request.submit_query().payload().expired_lens_ids(0),
            lens::Base64EncodeRequestId(removed_context_1));
  EXPECT_EQ(client_to_aim_request.submit_query().payload().expired_lens_ids(1),
            lens::Base64EncodeRequestId(removed_context_2));
}

TEST_F(ComposeboxQueryControllerTest,
       QuerySubmittedWithUploadedPdfStandardSearch) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create the destination URL for the query. The destination URL can
  // only be created after the cluster info is received.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kStandard;
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->query_start_time = kTestQueryStartTime;
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Verify that the vsint parameter is NOT present in the URL.
  std::string vsint_param;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      search_url, kVisualSearchInteractionDataParameterKey, &vsint_param));

  // Assert: Lens request id is added to multimodal pdf queries.
  std::string vsrid_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(search_url, kRequestIdParameterKey,
                                         &vsrid_value));
  EXPECT_FALSE(vsrid_value.empty());
  EXPECT_EQ(lens::LensOverlayRequestId::MEDIA_TYPE_PDF,
            DecodeRequestIdFromVsrid(vsrid_value).media_type());

  // Assert: Gsession id is added to multimodal pdf queries.
  std::string gsession_id_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      search_url, kSessionIdQueryParameterKey, &gsession_id_value));
  EXPECT_EQ(kTestSearchSessionId, gsession_id_value);

  // Check that the timestamps are attached to the url.
  std::string qsubts_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      search_url, kQuerySubmissionTimeQueryParameter, &qsubts_value));

  std::string cud_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      search_url, kClientUploadDurationQueryParameter, &cud_value));

  // Check that the udm value is set to 24 (multimodal search).
  std::string udm_value_24;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      search_url, kSearchModeQueryParameterKey, &udm_value_24));
  EXPECT_EQ(udm_value_24, kMultimodalUdmQueryParameterValue);

  // Act: Create the destination URL for the query, with no query text.
  std::unique_ptr<CreateSearchUrlRequestInfo>
      search_url_request_info_no_query_text =
          std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info_no_query_text->search_url_type =
      ComposeboxQueryController::SearchUrlType::kStandard;
  search_url_request_info_no_query_text->query_start_time = kTestQueryStartTime;
  search_url_request_info_no_query_text->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future_2;
  controller().CreateSearchUrl(std::move(search_url_request_info_no_query_text),
                               url_future_2.GetCallback());
  GURL no_query_text_url = url_future_2.Take();

  // Verify that the vsint parameter is NOT present in the URL.
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      no_query_text_url, kVisualSearchInteractionDataParameterKey,
      &vsint_param));

  // Check that the udm value is set to 26 (unimodal search).
  std::string udm_value_26;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      no_query_text_url, kSearchModeQueryParameterKey, &udm_value_26));
  EXPECT_EQ(udm_value_26, kUnimodalUdmQueryParameterValue);
}

TEST_F(ComposeboxQueryControllerTest,
       TextQuerySubmittedWithUploadedPdfNoInteraction) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create the destination URL for the query. The destination URL can
  // only be created after the cluster info is received.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kStandard;
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->lens_overlay_selection_type =
      lens::LensOverlaySelectionType::MULTIMODAL_SEARCH;
  search_url_request_info->file_tokens.push_back(file_token);

  search_url_request_info->client_logs = lens::LensOverlayClientLogs();

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Check that NO interaction request was created.
  auto interaction_request = controller().last_sent_interaction_request();
  EXPECT_FALSE(interaction_request.has_value());

  // Verify that the vsint parameter is NOT present in the URL.
  std::string vsint_param;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      search_url, kVisualSearchInteractionDataParameterKey, &vsint_param));

  // Assert: Lens request id is added to multimodal pdf queries.
  std::string vsrid_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(search_url, kRequestIdParameterKey,
                                         &vsrid_value));
  EXPECT_FALSE(vsrid_value.empty());
  EXPECT_EQ(lens::LensOverlayRequestId::MEDIA_TYPE_PDF,
            DecodeRequestIdFromVsrid(vsrid_value).media_type());

  // Assert: Gsession id is added to multimodal pdf queries.
  std::string gsession_id_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      search_url, kSessionIdQueryParameterKey, &gsession_id_value));
  EXPECT_EQ(kTestSearchSessionId, gsession_id_value);

  // Check that the timestamps are attached to the url.
  std::string qsubts_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      search_url, kQuerySubmissionTimeQueryParameter, &qsubts_value));

  std::string cud_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      search_url, kClientUploadDurationQueryParameter, &cud_value));

  // Check that the udm value is set to 24 (multimodal search).
  std::string udm_value_24;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      search_url, kSearchModeQueryParameterKey, &udm_value_24));
  EXPECT_EQ(udm_value_24, kMultimodalUdmQueryParameterValue);
}

TEST_F(ComposeboxQueryControllerTest, InteractionQuerySubmittedWithImageCrop) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create the destination URL for the query. The destination URL can
  // only be created after the cluster info is received.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kStandard;
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->lens_overlay_selection_type =
      lens::LensOverlaySelectionType::REGION_SEARCH;
  search_url_request_info->image_crop = lens::ImageCrop();
  search_url_request_info->image_crop->mutable_zoomed_crop()
      ->mutable_crop()
      ->set_coordinate_type(lens::CoordinateType::NORMALIZED);
  search_url_request_info->image_crop->mutable_zoomed_crop()->set_zoom(1);
  search_url_request_info->image_crop->mutable_zoomed_crop()->set_parent_height(
      25);
  search_url_request_info->file_tokens.push_back(file_token);

  search_url_request_info->client_logs = lens::LensOverlayClientLogs();

  // Runloop for when the interaction request is sent.
  base::RunLoop run_loop;
  controller().AddEndpointFetcherCreatedCallback(
      base::BindLambdaForTesting([&]() { run_loop.Quit(); }));

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Check that an interaction request was created.
  run_loop.Run();
  auto interaction_request = controller().last_sent_interaction_request();
  ASSERT_TRUE(interaction_request.has_value());
  EXPECT_TRUE(interaction_request->has_interaction_request());

  // Check that the vsint is populated correctly.
  auto vsint = GetVsintFromUrl(search_url);
  EXPECT_EQ(vsint.text_select().selected_texts(), "hello");
  EXPECT_TRUE(vsint.log_data().is_parent_query());
  EXPECT_EQ(vsint.interaction_type(),
            lens::LensOverlayInteractionRequestMetadata::REGION_SEARCH);
  EXPECT_TRUE(vsint.has_zoomed_crop());
  EXPECT_EQ(vsint.zoomed_crop().zoom(), 1);
  EXPECT_EQ(vsint.zoomed_crop().parent_height(), 25);
  EXPECT_EQ(vsint.zoomed_crop().crop().coordinate_type(),
            lens::CoordinateType::NORMALIZED);

  // Assert: Lens request id is added to multimodal pdf queries.
  std::string vsrid_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(search_url, kRequestIdParameterKey,
                                         &vsrid_value));
  EXPECT_FALSE(vsrid_value.empty());
  auto decoded_request_id = DecodeRequestIdFromVsrid(vsrid_value);
  EXPECT_EQ(lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE,
            decoded_request_id.media_type());
  EXPECT_TRUE(decoded_request_id.is_implicit_upload());

  // Assert: Gsession id is added to multimodal pdf queries.
  std::string gsession_id_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      search_url, kSessionIdQueryParameterKey, &gsession_id_value));
  EXPECT_EQ(kTestSearchSessionId, gsession_id_value);

  // Check that the timestamps are attached to the url.
  std::string qsubts_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      search_url, kQuerySubmissionTimeQueryParameter, &qsubts_value));

  std::string cud_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      search_url, kClientUploadDurationQueryParameter, &cud_value));

  // Check that the udm value is set to 24 (multimodal search).
  std::string udm_value_24;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      search_url, kSearchModeQueryParameterKey, &udm_value_24));
  EXPECT_EQ(udm_value_24, kMultimodalUdmQueryParameterValue);

  // Check that the vit parameter is NOT present for image queries.
  std::string vit_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      search_url, kVisualInputTypeQueryParameter, &vit_value));
}

#if !BUILDFLAG(IS_IOS)
TEST_F(ComposeboxQueryControllerTest, QuerySubmittedWithUploadedImage) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::vector<uint8_t> image_bytes = CreateJPGBytes(100, 100);
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  StartImageFileUploadFlow(file_token, image_bytes, image_options);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kImage);

  // Act: Create the destination URL for the query. The destination URL can
  // only be created after the cluster info is received.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Verify that the vsint parameter is NOT present in the URL.
  std::string vsint_param;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      aim_url, kVisualSearchInteractionDataParameterKey, &vsint_param));

  // Assert: Lens request id is sent via cinpts on AIM image queries.
  std::string vsrid_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(aim_url, kRequestIdParameterKey,
                                          &vsrid_value));
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  ASSERT_EQ(contextual_inputs.inputs_size(), 1);
  EXPECT_EQ(lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE,
            contextual_inputs.inputs(0).request_id().media_type());

  // Assert: Gsession id is added to multimodal pdf queries.
  std::string gsession_id_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kSessionIdQueryParameterKey,
                                         &gsession_id_value));
  EXPECT_EQ(kTestSearchSessionId, gsession_id_value);

  // Check that the timestamps are attached to the url.
  std::string qsubts_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      aim_url, kQuerySubmissionTimeQueryParameter, &qsubts_value));

  std::string cud_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      aim_url, kClientUploadDurationQueryParameter, &cud_value));

  // Check that the vit parameter is NOT present for image queries.
  std::string vit_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      aim_url, kVisualInputTypeQueryParameter, &vit_value));

  // Check that the amc parameter is set to 1.
  std::string amc_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      aim_url, kAimMultiContextQueryParameter, &amc_value));
  EXPECT_EQ(amc_value, "1");
}

TEST_F(ComposeboxQueryControllerTest,
       SingleContextImageUploadQueryHasCinptsAndQueryParam) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the image file upload flow.
  // Simulating user uploading an image via context menu.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::vector<uint8_t> image_bytes = CreateJPGBytes(100, 100);
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  StartImageFileUploadFlow(file_token, image_bytes, image_options);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kImage);

  // Act: Create the destination URL for the query.
  // The destination URL can only be created after the cluster info is received.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: vsrid parameter is not present; AIM queries use cinpts.
  std::string vsrid_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(aim_url, kRequestIdParameterKey,
                                          &vsrid_value));

  // Assert: q parameter contains the query text.
  std::string query_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, "q", &query_value));
  EXPECT_EQ(query_value, "hello");

  // Assert: cinpts parameter is present and contains MEDIA_TYPE_DEFAULT_IMAGE.
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  ASSERT_EQ(contextual_inputs.inputs_size(), 1);
  EXPECT_EQ(lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE,
            contextual_inputs.inputs(0).request_id().media_type());
}

TEST_F(ComposeboxQueryControllerTest, SrpSearch_SendsImageAsCinptsWithoutUdm) {
  controller().InitializeIfNeeded();
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  StartImageFileUploadFlow(file_token, CreateJPGBytes(100, 100), image_options);
  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kImage);

  GURL url = CreateSearchUrlForType(
      ComposeboxQueryController::SearchUrlType::kSrp, {file_token});
  std::string value;
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(url, kSearchModeQueryParameterKey, &value));
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(url, kLnsModeQueryParameterKey, &value));
  EXPECT_FALSE(net::GetValueForKeyInQuery(url, kRequestIdParameterKey, &value));
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(url, kSessionIdQueryParameterKey, &value));
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(url, kAimMultiContextQueryParameter, &value));
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(url.spec());
  ASSERT_EQ(contextual_inputs.inputs_size(), 1);
  EXPECT_EQ(contextual_inputs.inputs(0).upload_type(),
            lens::LensOverlayContextualInputUploadType::
                CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT);
}

TEST_F(ComposeboxQueryControllerTest, SrpSearch_TextOnlyWithoutUdm) {
  controller().InitializeIfNeeded();

  GURL url = CreateSearchUrlForType(
      ComposeboxQueryController::SearchUrlType::kSrp, {}, {{"imgn", "1"}});
  std::string value;
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(url, kSearchModeQueryParameterKey, &value));
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(url, kContextualInputsParameterKey, &value));
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "imgn", &value));
  EXPECT_EQ(value, "1");
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(url, kAimMultiContextQueryParameter, &value));
}

TEST_F(ComposeboxQueryControllerTest,
       SrpSearch_ExpiredClusterInfoSendsNoContext) {
  controller().set_enable_cluster_info_ttl(true);
  controller().InitializeIfNeeded();
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());
  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf);
  task_environment().FastForwardBy(base::Hours(1));

  GURL url = CreateSearchUrlForType(
      ComposeboxQueryController::SearchUrlType::kSrp, {file_token});
  std::string value;
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(url, kSearchModeQueryParameterKey, &value));
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(url, kContextualInputsParameterKey, &value));
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(url, kSessionIdQueryParameterKey, &value));
}

TEST_F(ComposeboxQueryControllerTest,
       MultiContextPdfAndImageUploadQueryHasCinptsAndQueryParam) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the first file upload flow - PDF.
  // Simulating user uploading a pdf via context menu.
  const base::UnguessableToken pdf_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(pdf_token, /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(pdf_token, lens::MimeType::kPdf);

  // Act: Start the second file upload flow - Image.
  // Simulating user uploading an image via context menu.
  const base::UnguessableToken image_token = base::UnguessableToken::Create();
  std::vector<uint8_t> image_bytes = CreateJPGBytes(100, 100);
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  StartImageFileUploadFlow(image_token, image_bytes, image_options);

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(image_token, lens::MimeType::kImage);

  // Act: Create the destination URL for the query.
  // Simulating user entering query text and submitting with both files
  // attached.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(pdf_token);
  search_url_request_info->file_tokens.push_back(image_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: vsrid parameter is not present.
  // Multi context uses cinpts instead of vsrid.
  std::string vsrid_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(aim_url, kRequestIdParameterKey,
                                          &vsrid_value));

  // Assert: cinpts parameter is present with both file request IDs.
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  EXPECT_EQ(contextual_inputs.inputs_size(), 2);

  // The files may be in any order, so find which is PDF and which is image.
  bool first_input_is_pdf =
      contextual_inputs.inputs(0).request_id().media_type() ==
      lens::LensOverlayRequestId::MEDIA_TYPE_PDF;
  auto pdf_request_id =
      contextual_inputs.inputs(first_input_is_pdf ? 0 : 1).request_id();
  auto image_request_id =
      contextual_inputs.inputs(first_input_is_pdf ? 1 : 0).request_id();

  EXPECT_EQ(pdf_request_id.media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_PDF);
  EXPECT_EQ(image_request_id.media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);

  // Assert: q parameter contains the query text.
  std::string query_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, "q", &query_value));
  EXPECT_EQ(query_value, "hello");

  // Assert: gsession id is present.
  std::string gsession_id_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kSessionIdQueryParameterKey,
                                         &gsession_id_value));
  EXPECT_EQ(kTestSearchSessionId, gsession_id_value);
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_F(ComposeboxQueryControllerTest,
       QuerySubmittedWithUploadedPdfButInvalidClusterInfoIsUnimodal) {
  // Arrange: Create the controller with cluster info TTL enabled.
  CreateController(
      /*send_lns_surface=*/true,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Ensure that future cluster info requests fail.
  controller().set_next_cluster_info_request_should_return_error(true);

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo(QueryControllerState::kClusterInfoInvalid);

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf,
                    ContextUploadStatus::kUploadFailed,
                    ContextUploadErrorType::kServerError,
                    /*expect_suggest_signals_ready=*/false,
                    /*expect_upload_started=*/false);

  // Wait 1 hour.
  task_environment().FastForwardBy(base::Hours(1));

  // Assert: Validate cluster info request and state changes.
  EXPECT_EQ(QueryControllerState::kClusterInfoInvalid,
            controller().query_controller_state());

  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: Lens request id is NOT added to unimodal text queries.
  std::string vsrid_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(aim_url, kRequestIdParameterKey,
                                          &vsrid_value));

  // Assert: Gsession id is NOT added to unimodal text queries.
  std::string gsession_id_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(aim_url, kSessionIdQueryParameterKey,
                                          &gsession_id_value));
}

TEST_F(ComposeboxQueryControllerTest, SuggestInputsForFirstDocument) {
  CreateController(
      /* send_lns_surface= */ false,
      /* suppress_lns_surface_param_if_no_image= */ true,
      /* enable_viewport_images= */ true,
      /* use_separate_request_ids_for_viewport_images= */ false,
      /* enable_cluster_info_ttl= */ false,
      /* prioritize_suggestions_for_the_first_attached_document= */ true);
  StartSession();

  auto pdf_token = UploadSimpleTestAttachment(lens::MimeType::kPdf);
  auto tab_token =
      UploadSimpleTestAttachment(lens::MimeType::kAnnotatedPageContent);
  auto image_token = UploadSimpleTestAttachment(lens::MimeType::kImage);

  {
    // Verify that when [1] pdf and [2] tab are attached, the [1] pdf is
    // used to serve suggestions.
    auto inputs = controller().CreateSuggestInputs({pdf_token, tab_token});

    EXPECT_EQ(inputs->encoded_request_id(),
              GetEncodedRequestInfoForToken(pdf_token));
    EXPECT_EQ(inputs->contextual_visual_input_type(), "pdf");
  }

  {
    // Verify that when [1] tab and [2] pdf are attached, the [1] tab is
    // used to serve suggestions.
    auto inputs = controller().CreateSuggestInputs({tab_token, pdf_token});

    EXPECT_EQ(inputs->encoded_request_id(),
              GetEncodedRequestInfoForToken(tab_token));
    EXPECT_EQ(inputs->contextual_visual_input_type(), "wp");
  }

  {
    // Verify that when [1] image and [2] pdf are attached, the [2] pdf is
    // used to serve suggestions.
    auto inputs = controller().CreateSuggestInputs({image_token, pdf_token});

    EXPECT_EQ(inputs->encoded_request_id(),
              GetEncodedRequestInfoForToken(pdf_token));
    EXPECT_EQ(inputs->contextual_visual_input_type(), "pdf");
  }

  {
    // Verify that when [1] image and [2] tab are attached, the [2] tab is
    // used to serve suggestions.
    auto inputs = controller().CreateSuggestInputs({image_token, tab_token});

    EXPECT_EQ(inputs->encoded_request_id(),
              GetEncodedRequestInfoForToken(tab_token));
    EXPECT_EQ(inputs->contextual_visual_input_type(), "wp");
  }

  {
    // Verify that when image is the sole attachment, it is used to serve
    // suggestions.
    auto inputs = controller().CreateSuggestInputs({image_token});

    EXPECT_EQ(inputs->encoded_request_id(),
              GetEncodedRequestInfoForToken(image_token));
    EXPECT_EQ(inputs->contextual_visual_input_type(), "img");
  }
}

TEST_F(ComposeboxQueryControllerTest, SuggestInputsForOnlyAttachment) {
  // Use the Controller with implicit parameters set to prioritize the only
  // attachment.
  StartSession();

  auto pdf_token = UploadSimpleTestAttachment(lens::MimeType::kPdf);
  auto tab_token =
      UploadSimpleTestAttachment(lens::MimeType::kAnnotatedPageContent);

  {
    // Check that the request id is set correctly with a single pdf attachment
    auto inputs = controller().CreateSuggestInputs({pdf_token});
    EXPECT_EQ(inputs->encoded_request_id(),
              GetEncodedRequestInfoForToken(pdf_token));
    EXPECT_EQ(inputs->contextual_visual_input_type(), "pdf");
  }

  {
    // Check that the request id is set correctly with a single tab attachment
    auto inputs = controller().CreateSuggestInputs({tab_token});
    EXPECT_EQ(inputs->encoded_request_id(),
              GetEncodedRequestInfoForToken(tab_token));
    EXPECT_EQ(inputs->contextual_visual_input_type(), "wp");
  }

  {
    // Check that multiple attachments result in encoded_contextual_inputs.
    auto inputs = controller().CreateSuggestInputs({pdf_token, tab_token});

    EXPECT_FALSE(inputs->has_encoded_request_id());
    EXPECT_TRUE(inputs->has_encoded_contextual_inputs());
    EXPECT_TRUE(inputs->has_search_session_id());
  }
}

TEST_F(ComposeboxQueryControllerTest, SuggestInputsForRawFile) {
  StartSession();

  const base::UnguessableToken pdf_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->mime_type_string = "application/pdf";
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));

  controller().StartFileUploadFlow(pdf_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);
  WaitForFileUpload(pdf_token, lens::MimeType::kPdf);

  auto inputs = controller().CreateSuggestInputs({pdf_token});
  EXPECT_EQ(inputs->encoded_request_id(),
            GetEncodedRequestInfoForToken(pdf_token));
  EXPECT_EQ(inputs->contextual_visual_input_type(), "pdf");
}

TEST_F(ComposeboxQueryControllerTest, DeleteFile_Failed) {
  identity_test_env()->MakePrimaryAccountAvailable(
      kTestUser, signin::ConsentLevel::kSignin);

  // Wait until the state changes to kClusterInfoReceived.
  base::RunLoop cluster_info_run_loop;
  controller().set_on_query_controller_state_changed_callback(
      base::BindLambdaForTesting([&](QueryControllerState state) {
        if (state == QueryControllerState::kClusterInfoReceived) {
          cluster_info_run_loop.Quit();
        }
      }));

  // Start the session.
  controller().InitializeIfNeeded();

  // Delete file.
  const bool deleted =
      controller().DeleteFile(base::UnguessableToken::Create());

  EXPECT_FALSE(deleted);
}

TEST_F(ComposeboxQueryControllerTest, ClearFiles) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Check that file is in cache.
  EXPECT_TRUE(controller().GetFileInfoForTesting(file_token));

  // Clear files.
  controller().ClearFiles();

  // Check that file is no longer in cache.
  EXPECT_FALSE(controller().GetFileInfoForTesting(file_token));
}

TEST_F(ComposeboxQueryControllerTest,
       QuerySubmittedWithLnsSurfaceAndNoImageSuppressedForSvg) {
  CreateController(
      /*send_lns_surface=*/true,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/false,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kUnknown;
  input_data->mime_type_string = "image/svg+xml";
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kUnknown));

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kUnknown);

  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: Lns surface is empty since it was suppressed due to no image.
  std::string lns_surface_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kLnsSurfaceParameterKey,
                                         &lns_surface_value));
  EXPECT_EQ(lns_surface_value, "");
}

TEST_F(ComposeboxQueryControllerTest,
       QuerySubmittedWithLnsSurfaceAndNoImageSuppressed) {
  CreateController(/*send_lns_surface=*/true,
                   /*suppress_lns_surface_param_if_no_image=*/true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create the destination URL for the query. The destination URL can
  // only be created after the cluster info is received.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: Lns surface is empty since it was suppressed due to no image.
  std::string lns_surface_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kLnsSurfaceParameterKey,
                                         &lns_surface_value));
  EXPECT_EQ(lns_surface_value, "");
}

TEST_F(ComposeboxQueryControllerTest, QuerySubmittedWithLnsSurfaceAndNoImage) {
  CreateController(/*send_lns_surface=*/true,
                   /*suppress_lns_surface_param_if_no_image=*/false);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create the destination URL for the query. The destination URL can
  // only be created after the cluster info is received.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: Lns surface is added to the url.
  std::string lns_surface_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kLnsSurfaceParameterKey,
                                         &lns_surface_value));
  EXPECT_EQ(lns_surface_value, kLnsSurfaceParameterValue);
}

TEST_F(ComposeboxQueryControllerTest,
       MultipleUploadedPdf_HasCorrectRequestIds) {
  CreateController(/*send_lns_surface=*/false,
                   /*suppress_lns_surface_param_if_no_image=*/true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the first file upload flow.
  const base::UnguessableToken first_file_token =
      base::UnguessableToken::Create();
  StartPdfFileUploadFlow(first_file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(first_file_token, lens::MimeType::kPdf);

  auto first_file_upload_request = controller().last_sent_file_upload_request();

  // Act: Start the second file upload flow.
  const base::UnguessableToken second_file_token =
      base::UnguessableToken::Create();
  StartPdfFileUploadFlow(second_file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(second_file_token, lens::MimeType::kPdf);

  auto second_file_upload_request =
      controller().last_sent_file_upload_request();

  // Validate the file upload request payloads.
  EXPECT_EQ(first_file_upload_request->objects_request()
                .payload()
                .content()
                .content_data(0)
                .content_type(),
            lens::ContentData::CONTENT_TYPE_PDF);
  EXPECT_EQ(second_file_upload_request->objects_request()
                .payload()
                .content()
                .content_data(0)
                .content_type(),
            lens::ContentData::CONTENT_TYPE_PDF);
  // Check that the vsrid matches that for the multi context flow.
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(first_file_token)
                ->GetRequestIdForTesting()
                ->sequence_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(second_file_token)
                ->GetRequestIdForTesting()
                ->sequence_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(first_file_token)
                ->GetRequestIdForTesting()
                ->image_sequence_id(),
            0);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(second_file_token)
                ->GetRequestIdForTesting()
                ->image_sequence_id(),
            0);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(first_file_token)
                ->GetRequestIdForTesting()
                ->long_context_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(second_file_token)
                ->GetRequestIdForTesting()
                ->long_context_id(),
            1);
  EXPECT_EQ(first_file_upload_request->objects_request()
                .request_context()
                .request_id()
                .sequence_id(),
            1);
  EXPECT_EQ(second_file_upload_request->objects_request()
                .request_context()
                .request_id()
                .sequence_id(),
            1);
  EXPECT_EQ(first_file_upload_request->objects_request()
                .request_context()
                .request_id()
                .image_sequence_id(),
            0);
  EXPECT_EQ(second_file_upload_request->objects_request()
                .request_context()
                .request_id()
                .image_sequence_id(),
            0);
  EXPECT_EQ(first_file_upload_request->objects_request()
                .request_context()
                .request_id()
                .long_context_id(),
            1);
  EXPECT_EQ(second_file_upload_request->objects_request()
                .request_context()
                .request_id()
                .long_context_id(),
            1);
  EXPECT_EQ(first_file_upload_request->objects_request()
                .request_context()
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_PDF);
  EXPECT_EQ(second_file_upload_request->objects_request()
                .request_context()
                .request_id()
                .media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_PDF);
  EXPECT_NE(first_file_upload_request->objects_request()
                .request_context()
                .request_id()
                .uuid(),
            second_file_upload_request->objects_request()
                .request_context()
                .request_id()
                .uuid());
  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(first_file_token);
  search_url_request_info->file_tokens.push_back(second_file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: Lens request id is NOT added to queries using multi-context flow.
  std::string vsrid_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(aim_url, kRequestIdParameterKey,
                                          &vsrid_value));

  // Assert: Gsession id is added to multimodal queries.
  std::string gsession_id_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kSessionIdQueryParameterKey,
                                         &gsession_id_value));
  EXPECT_EQ(kTestSearchSessionId, gsession_id_value);

  // Check that the timestamps are attached to the url.
  std::string qsubts_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      aim_url, kQuerySubmissionTimeQueryParameter, &qsubts_value));

  std::string cud_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      aim_url, kClientUploadDurationQueryParameter, &cud_value));

  // Check that the contextual inputs param contains the request ids.
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  EXPECT_EQ(contextual_inputs.inputs_size(), 2);

  // The files may be in any order, so find the corresponding request ids.
  bool first_contextual_input_is_first_file =
      contextual_inputs.inputs(0).request_id().uuid() ==
      controller()
          .GetFileInfoForTesting(first_file_token)
          ->GetRequestIdForTesting()
          ->uuid();
  auto first_file_request_id =
      controller()
          .GetFileInfoForTesting(first_contextual_input_is_first_file
                                     ? first_file_token
                                     : second_file_token)
          ->GetRequestIdForTesting();
  auto second_file_request_id =
      controller()
          .GetFileInfoForTesting(first_contextual_input_is_first_file
                                     ? second_file_token
                                     : first_file_token)
          ->GetRequestIdForTesting();

  EXPECT_THAT(contextual_inputs.inputs(0).request_id(),
              EqualsProto(*first_file_request_id));
  EXPECT_THAT(contextual_inputs.inputs(1).request_id(),
              EqualsProto(*second_file_request_id));

  // Check that the amc parameter is set to 1.
  std::string amc_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      aim_url, kAimMultiContextQueryParameter, &amc_value));
  EXPECT_EQ(amc_value, "1");
}

TEST_F(ComposeboxQueryControllerTest, UploadFileResponseSetsResponseBodies) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Arrange: Create a fake response with text.
  lens::LensOverlayServerResponse file_upload_response;
  file_upload_response.mutable_objects_response()
      ->mutable_text()
      ->set_content_language("en");
  file_upload_response.mutable_objects_response()->add_overlay_objects();

  controller().set_fake_file_upload_response(file_upload_response);

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Assert: Verify viewport text is set.
  auto* file_info = controller().GetFileInfoForTesting(file_token);
  ASSERT_TRUE(file_info);
  EXPECT_EQ(file_info->response_bodies.size(), 1u);
  lens::LensOverlayServerResponse server_response;
  ASSERT_TRUE(server_response.ParseFromString(file_info->response_bodies[0]));
  EXPECT_TRUE(server_response.has_objects_response());
  EXPECT_EQ(server_response.objects_response().text().content_language(), "en");
  EXPECT_EQ(server_response.objects_response().overlay_objects().size(), 1);
}

TEST_F(ComposeboxQueryControllerTest,
       UploadFileBeforeClusterInfoUpdatesRequestId) {
  // Act: Start the file upload flow BEFORE cluster info is received.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Act: Initialize the session (fetches cluster info).
  controller().InitializeIfNeeded();

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Assert: File upload should proceed and succeed.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Assert: The request ID in the file info should now have the routing info.
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->routing_info()
                .cell_address(),
            kTestCellAddress);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->routing_info()
                .server_address(),
            kTestServerAddress);

  // Assert: The actual sent request should also have the routing info.
  auto last_request = controller().last_sent_file_upload_request();
  ASSERT_TRUE(last_request.has_value());
  EXPECT_EQ(last_request->objects_request()
                .request_context()
                .request_id()
                .routing_info()
                .cell_address(),
            kTestCellAddress);
  EXPECT_EQ(last_request->objects_request()
                .request_context()
                .request_id()
                .routing_info()
                .server_address(),
            kTestServerAddress);
}

TEST_F(ComposeboxQueryControllerTest, CreateSuggestInputsWithPageTitleAndUrl) {
  // Arrange: Create controller with
  // attach_page_title_and_url_to_suggest_requests enabled.
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/true);
  StartSession();

  // Act: Start the file upload flow with page title and url.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  auto input_data = std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->page_url = GURL("https://page.url");
  input_data->page_title = "Page Title";
  input_data->context_input->emplace_back(lens::ContextualInput(
      std::vector<uint8_t>(), lens::MimeType::kAnnotatedPageContent));
  input_data->is_page_context_eligible = true;
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   std::nullopt);

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kAnnotatedPageContent);

  // Act: Create suggest inputs.
  auto suggest_inputs = controller().CreateSuggestInputs({file_token});

  // Assert: Verify page title and url are attached.
  EXPECT_TRUE(suggest_inputs->send_page_title_and_url());
  EXPECT_EQ(suggest_inputs->page_title(), "Page Title");
  EXPECT_EQ(suggest_inputs->page_url(), "https://page.url/");

  // Assert: Visual input type is set for the suggest request.
  EXPECT_EQ(suggest_inputs->contextual_visual_input_type(), "wp");
}

TEST_F(ComposeboxQueryControllerTest, CreateSuggestInputsWithParsedUrl) {
  // Arrange: Create controller with
  // attach_page_title_and_url_to_suggest_requests enabled.
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/true);
  StartSession();

  // Act: Start the file upload flow with page title and raw parsed_url.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  auto input_data = std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->parsed_url = "https://page.url";
  input_data->page_title = "Page Title";
  input_data->context_input->emplace_back(lens::ContextualInput(
      std::vector<uint8_t>(), lens::MimeType::kAnnotatedPageContent));
  input_data->is_page_context_eligible = true;
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   std::nullopt);

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kAnnotatedPageContent);

  // Act: Create suggest inputs.
  auto suggest_inputs = controller().CreateSuggestInputs({file_token});

  // Assert: Verify page title and raw parsed url are attached (without trailing
  // slash!).
  EXPECT_TRUE(suggest_inputs->send_page_title_and_url());
  EXPECT_EQ(suggest_inputs->page_title(), "Page Title");
  EXPECT_EQ(suggest_inputs->page_url(), "https://page.url");

  // Assert: Visual input type is set for the suggest request.
  EXPECT_EQ(suggest_inputs->contextual_visual_input_type(), "wp");
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSuggestInputsMultifileWithFeatureEnabled) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/true);
  StartSession();

  auto pdf_token_1 = UploadSimpleTestAttachment(lens::MimeType::kPdf);
  auto pdf_token_2 = UploadSimpleTestAttachment(lens::MimeType::kPdf);

  auto suggest_inputs =
      controller().CreateSuggestInputs({pdf_token_1, pdf_token_2});

  EXPECT_TRUE(suggest_inputs->has_encoded_contextual_inputs());
  EXPECT_FALSE(suggest_inputs->has_encoded_request_id());
  EXPECT_FALSE(suggest_inputs->has_contextual_visual_input_type());

  std::string decoded_contextual_inputs;
  EXPECT_TRUE(base::Base64UrlDecode(
      suggest_inputs->encoded_contextual_inputs(),
      base::Base64UrlDecodePolicy::DISALLOW_PADDING,
      &decoded_contextual_inputs));

  lens::LensOverlayContextualInputs contextual_inputs;
  EXPECT_TRUE(contextual_inputs.ParseFromString(decoded_contextual_inputs));
  EXPECT_EQ(contextual_inputs.inputs_size(), 2);
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSuggestInputsMultifileWithFeatureDisabled) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndDisableFeature(
      omnibox::kSuggestRequestSendsMultifileCgiParam);

  StartSession();

  auto pdf_token_1 = UploadSimpleTestAttachment(lens::MimeType::kPdf);
  auto pdf_token_2 = UploadSimpleTestAttachment(lens::MimeType::kPdf);

  auto suggest_inputs =
      controller().CreateSuggestInputs({pdf_token_1, pdf_token_2});

  EXPECT_FALSE(suggest_inputs->has_encoded_contextual_inputs());
  EXPECT_FALSE(suggest_inputs->has_encoded_request_id());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSuggestInputsMultifileWithPrioritizeFirstDocument) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/true,
      /*attach_page_title_and_url_to_suggest_requests=*/true);
  StartSession();

  auto pdf_token_1 = UploadSimpleTestAttachment(lens::MimeType::kPdf);
  auto pdf_token_2 = UploadSimpleTestAttachment(lens::MimeType::kPdf);

  auto suggest_inputs =
      controller().CreateSuggestInputs({pdf_token_1, pdf_token_2});

  EXPECT_FALSE(suggest_inputs->has_encoded_contextual_inputs());
  EXPECT_TRUE(suggest_inputs->has_encoded_request_id());
  EXPECT_TRUE(suggest_inputs->has_contextual_visual_input_type());
}

TEST_F(ComposeboxQueryControllerTest, QuerySubmittedWithInvocationSource) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->invocation_source =
      lens::LensOverlayInvocationSource::kAppMenu;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Assert: Invocation source is added to the url.
  std::string source_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(search_url, "source", &source_value));
  EXPECT_EQ(source_value, "chrome.crn.menu");
}

TEST_F(ComposeboxQueryControllerTest, HandleInteractionResponse) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Arrange: Set up the fake interaction response.
  lens::LensOverlayServerResponse interaction_response;
  interaction_response.mutable_interaction_response()
      ->mutable_text()
      ->set_content_language("en");
  controller().set_fake_interaction_response(interaction_response);

  // Arrange: Set up the callback to verify the response.
  base::test::TestFuture<lens::LensOverlayInteractionResponse> response_future;

  // Act: Send the request.
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(CreateRegionSearchUrlRequestInfo(
                                   file_token, response_future.GetCallback()),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Assert: Verify the interaction response is passed to the callback.
  lens::LensOverlayInteractionResponse actual_response = response_future.Take();
  EXPECT_EQ(actual_response.text().content_language(), "en");
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrlResetsInteractionBeforeFetcherCreated) {
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());
  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  lens::LensOverlayServerResponse interaction_response;
  interaction_response.mutable_interaction_response()
      ->mutable_text()
      ->set_content_language("en");
  controller().set_fake_interaction_response(interaction_response);

  // Trigger an interaction request without draining posted tasks, so
  // OnInteractionEndpointFetcherCreated and HandleInteractionResponse remain
  // queued.
  base::test::TestFuture<lens::LensOverlayInteractionResponse> response_future;
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(CreateRegionSearchUrlRequestInfo(
                                   file_token, response_future.GetCallback()),
                               url_future.GetCallback());
  ASSERT_TRUE(url_future.IsReady());
  ASSERT_TRUE(controller().last_sent_interaction_request().has_value());

  // Start a new upload that stays in flight and call CreateSearchUrl again so
  // it resets latest_interaction_request_data_ and returns early while waiting
  // for uploads.
  controller().set_disable_file_upload_response(true);
  const base::UnguessableToken pending_file_token =
      base::UnguessableToken::Create();
  StartPdfFileUploadFlow(pending_file_token,
                         /*file_data=*/std::vector<uint8_t>());
  ASSERT_TRUE(controller().is_any_context_uploading());

  base::test::TestFuture<GURL> pending_url_future;
  controller().CreateSearchUrl(
      CreateRegionSearchUrlRequestInfo(pending_file_token, base::DoNothing()),
      pending_url_future.GetCallback());
  EXPECT_FALSE(pending_url_future.IsReady());

  // Draining queued callbacks from the reset interaction request should not
  // crash or deliver the stale response.
  task_environment().RunUntilIdle();
  EXPECT_FALSE(response_future.IsReady());
  EXPECT_FALSE(pending_url_future.IsReady());
}

TEST_F(ComposeboxQueryControllerTest,
       SupersededInteractionRequestDoesNotClobberNewerRequest) {
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());
  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  lens::LensOverlayServerResponse first_response;
  first_response.mutable_interaction_response()
      ->mutable_text()
      ->set_content_language("en");
  controller().set_fake_interaction_response(first_response);

  base::test::TestFuture<lens::LensOverlayInteractionResponse> first_future;
  base::test::TestFuture<GURL> first_url_future;
  controller().CreateSearchUrl(
      CreateRegionSearchUrlRequestInfo(file_token, first_future.GetCallback()),
      first_url_future.GetCallback());
  ASSERT_TRUE(first_url_future.IsReady());

  // Immediately supersede the first interaction request before its queued
  // callbacks run.
  lens::LensOverlayServerResponse second_response;
  second_response.mutable_interaction_response()
      ->mutable_text()
      ->set_content_language("fr");
  controller().set_fake_interaction_response(second_response);

  base::test::TestFuture<lens::LensOverlayInteractionResponse> second_future;
  base::test::TestFuture<GURL> second_url_future;
  controller().CreateSearchUrl(
      CreateRegionSearchUrlRequestInfo(file_token, second_future.GetCallback()),
      second_url_future.GetCallback());
  ASSERT_TRUE(second_url_future.IsReady());

  task_environment().RunUntilIdle();
  EXPECT_FALSE(first_future.IsReady());
  ASSERT_TRUE(second_future.IsReady());
  EXPECT_EQ(second_future.Take().text().content_language(), "fr");
}

TEST_F(ComposeboxQueryControllerTest, StaleInteractionAuthHeadersAreIgnored) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      lens::features::kLensComposeboxIdentityDelegation);

  bool capture_auth_callbacks = false;
  std::vector<base::OnceCallback<void(std::vector<std::string>)>>
      pending_auth_callbacks;
  controller().set_get_auth_headers_callback_for_testing(
      base::BindLambdaForTesting(
          [&](std::optional<size_t> auth_user_index,
              base::OnceCallback<void(std::vector<std::string>)> callback) {
            if (capture_auth_callbacks) {
              pending_auth_callbacks.push_back(std::move(callback));
              return;
            }
            std::move(callback).Run({});
          }));

  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());
  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  capture_auth_callbacks = true;

  lens::LensOverlayServerResponse response;
  response.mutable_interaction_response()->mutable_text()->set_content_language(
      "fr");
  controller().set_fake_interaction_response(response);

  base::test::TestFuture<lens::LensOverlayInteractionResponse> first_future;
  base::test::TestFuture<GURL> first_url_future;
  controller().CreateSearchUrl(
      CreateRegionSearchUrlRequestInfo(file_token, first_future.GetCallback()),
      first_url_future.GetCallback());
  ASSERT_EQ(pending_auth_callbacks.size(), 1u);

  base::test::TestFuture<lens::LensOverlayInteractionResponse> second_future;
  base::test::TestFuture<GURL> second_url_future;
  controller().CreateSearchUrl(
      CreateRegionSearchUrlRequestInfo(file_token, second_future.GetCallback()),
      second_url_future.GetCallback());
  ASSERT_EQ(pending_auth_callbacks.size(), 2u);

  // Resolving headers for the superseded first request must not send the second
  // request or attach stale headers.
  const size_t headers_before =
      controller().sent_request_headers_history().size();
  std::move(pending_auth_callbacks[0]).Run({"Authorization", "Bearer stale"});
  EXPECT_EQ(controller().sent_request_headers_history().size(), headers_before);
  EXPECT_FALSE(controller().last_sent_interaction_request().has_value());

  // Resolving headers for the second request sends it with the fresh headers.
  std::move(pending_auth_callbacks[1]).Run({"Authorization", "Bearer fresh"});
  ASSERT_EQ(controller().sent_request_headers_history().size(),
            headers_before + 1);
  EXPECT_THAT(controller().sent_request_headers_history().back(),
              testing::Contains("Bearer fresh"));
  EXPECT_THAT(controller().sent_request_headers_history().back(),
              testing::Not(testing::Contains("Bearer stale")));

  task_environment().RunUntilIdle();
  EXPECT_FALSE(first_future.IsReady());
  ASSERT_TRUE(second_future.IsReady());
  EXPECT_EQ(second_future.Take().text().content_language(), "fr");
}

#if !BUILDFLAG(IS_IOS)
TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequestIncludesVisualSearchInteractionData) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::vector<uint8_t> image_bytes = CreateJPGBytes(100, 100);
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  StartImageFileUploadFlow(file_token, image_bytes, image_options);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kImage);

  // Create the client to aim request info.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};

  // Act: Create the client to aim request.
  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Assert: Verify that the visual search interaction data is NOT included.
  ASSERT_EQ(client_to_aim_message.submit_query()
                .payload()
                .lens_image_query_data_size(),
            1);
  const auto& lens_image_query_data =
      client_to_aim_message.submit_query().payload().lens_image_query_data(0);
  EXPECT_FALSE(lens_image_query_data.has_visual_search_interaction_data());
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequest_ForceIncludeInteractionData_HasInteraction) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (PDF).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Send interaction request via CreateSearchUrl.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->lens_overlay_selection_type =
      lens::LensOverlaySelectionType::REGION_SEARCH;

  // Set a specific crop to verify.
  search_url_request_info->image_crop = lens::ImageCrop();
  auto* zoomed_crop =
      search_url_request_info->image_crop->mutable_zoomed_crop();
  zoomed_crop->set_zoom(2.0);
  auto* crop = zoomed_crop->mutable_crop();
  crop->set_center_x(0.25);
  crop->set_center_y(0.25);
  crop->set_width(0.5);
  crop->set_height(0.5);
  crop->set_coordinate_type(lens::CoordinateType::NORMALIZED);

  // We need to wait for interaction request creation.
  base::RunLoop run_loop;
  controller().AddEndpointFetcherCreatedCallback(
      base::BindLambdaForTesting([&]() { run_loop.Quit(); }));

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  // Wait for interaction request to be sent.
  run_loop.Run();
  ASSERT_TRUE(url_future.Wait());

  // Now create ClientToAimRequest with force = true.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};
  create_client_to_aim_request_info->overlay_token = file_token;
  create_client_to_aim_request_info
      ->force_include_latest_interaction_request_data = true;

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Verify interaction data matches the one sent.
  ASSERT_EQ(client_to_aim_message.submit_query()
                .payload()
                .lens_image_query_data_size(),
            1);
  const auto& interaction_data = client_to_aim_message.submit_query()
                                     .payload()
                                     .lens_image_query_data(0)
                                     .visual_search_interaction_data();

  EXPECT_EQ(interaction_data.interaction_type(),
            lens::LensOverlayInteractionRequestMetadata::REGION_SEARCH);
  EXPECT_TRUE(interaction_data.has_zoomed_crop());
  EXPECT_FLOAT_EQ(interaction_data.zoomed_crop().zoom(), 2.0);
  EXPECT_FLOAT_EQ(interaction_data.zoomed_crop().crop().center_x(), 0.25);
}

TEST_F(
    ComposeboxQueryControllerTest,
    CreateClientToAimRequest_ForceIncludeInteractionData_SetsMediaTypeToImage) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (PDF).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Send interaction request via CreateSearchUrl.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->lens_overlay_selection_type =
      lens::LensOverlaySelectionType::REGION_SEARCH;

  // Set a specific crop to verify.
  search_url_request_info->image_crop = lens::ImageCrop();
  auto* zoomed_crop =
      search_url_request_info->image_crop->mutable_zoomed_crop();
  zoomed_crop->set_zoom(2.0);
  auto* crop = zoomed_crop->mutable_crop();
  crop->set_center_x(0.25);
  crop->set_center_y(0.25);
  crop->set_width(0.5);
  crop->set_height(0.5);
  crop->set_coordinate_type(lens::CoordinateType::NORMALIZED);

  // We need to wait for interaction request creation.
  base::RunLoop run_loop;
  controller().AddEndpointFetcherCreatedCallback(
      base::BindLambdaForTesting([&]() { run_loop.Quit(); }));

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  // Wait for interaction request to be sent.
  run_loop.Run();
  ASSERT_TRUE(url_future.Wait());

  // Now create ClientToAimRequest with force = true.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};
  create_client_to_aim_request_info->overlay_token = file_token;
  create_client_to_aim_request_info
      ->force_include_latest_interaction_request_data = true;

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Verify interaction data matches the one sent.
  ASSERT_EQ(client_to_aim_message.submit_query()
                .payload()
                .lens_image_query_data_size(),
            1);
  const auto& lens_image_query_data =
      client_to_aim_message.submit_query().payload().lens_image_query_data(0);

  EXPECT_EQ(lens_image_query_data.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  EXPECT_EQ(lens_image_query_data.visual_input_type(),
            lens::LensOverlayVisualInputType::VISUAL_INPUT_TYPE_UNKNOWN);
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequest_ForceIncludeInteractionData_NoInteraction) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (PDF).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Create ClientToAimRequest with force = true, but no interaction request
  // sent.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};
  create_client_to_aim_request_info
      ->force_include_latest_interaction_request_data = true;

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Verify interaction data is default (PDF_QUERY for PDF, with full region
  // initialized but potentially overridden or cleared? Default impl sets full
  // region).
  ASSERT_EQ(client_to_aim_message.submit_query()
                .payload()
                .lens_image_query_data_size(),
            1);
  const auto& lens_image_query_data =
      client_to_aim_message.submit_query().payload().lens_image_query_data(0);
  EXPECT_FALSE(lens_image_query_data.has_visual_search_interaction_data());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequest_RegionInteractionAttachesOnlyToOverlayToken) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow for an Overlay token.
  const base::UnguessableToken overlay_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> overlay_input =
      std::make_unique<lens::ContextualInputData>();
  overlay_input->primary_content_type = lens::MimeType::kUnknown;
  controller().StartFileUploadFlow(overlay_token, std::move(overlay_input),
                                   std::nullopt);

  WaitForClusterInfo();

  WaitForFileUpload(overlay_token, lens::MimeType::kUnknown);

  // Act: Start the file upload flow for a PDF tab.
  const base::UnguessableToken pdf_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(pdf_token, /*file_data=*/std::vector<uint8_t>());
  WaitForFileUpload(pdf_token, lens::MimeType::kPdf);

  // Act: Send interaction request via CreateSearchUrl on the overlay token.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->file_tokens.push_back(overlay_token);
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->lens_overlay_selection_type =
      lens::LensOverlaySelectionType::REGION_SEARCH;

  search_url_request_info->image_crop = lens::ImageCrop();
  auto* zoomed_crop =
      search_url_request_info->image_crop->mutable_zoomed_crop();
  zoomed_crop->set_zoom(2.0);
  auto* crop = zoomed_crop->mutable_crop();
  crop->set_center_x(0.25);
  crop->set_center_y(0.25);
  crop->set_width(0.5);
  crop->set_height(0.5);
  crop->set_coordinate_type(lens::CoordinateType::NORMALIZED);

  base::RunLoop run_loop;
  controller().AddEndpointFetcherCreatedCallback(
      base::BindLambdaForTesting([&]() { run_loop.Quit(); }));

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  run_loop.Run();
  ASSERT_TRUE(url_future.Wait());

  // Now create ClientToAimRequest with force = true, including both tokens.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {overlay_token, pdf_token};
  create_client_to_aim_request_info->overlay_token = overlay_token;
  create_client_to_aim_request_info
      ->force_include_latest_interaction_request_data = true;

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  ASSERT_EQ(client_to_aim_message.submit_query()
                .payload()
                .lens_image_query_data_size(),
            2);

  // Verify that overlay_token (lens_image_query_data 0) gets the region search
  // interaction.
  const auto& interaction_data_0 = client_to_aim_message.submit_query()
                                       .payload()
                                       .lens_image_query_data(0)
                                       .visual_search_interaction_data();
  EXPECT_EQ(interaction_data_0.interaction_type(),
            lens::LensOverlayInteractionRequestMetadata::REGION_SEARCH);
  EXPECT_TRUE(interaction_data_0.has_zoomed_crop());
  EXPECT_FLOAT_EQ(interaction_data_0.zoomed_crop().zoom(), 2.0);

  // Verify that pdf_token (lens_image_query_data 1) does not have interaction
  // data.
  const auto& lens_image_query_data_1 =
      client_to_aim_message.submit_query().payload().lens_image_query_data(1);
  EXPECT_FALSE(lens_image_query_data_1.has_visual_search_interaction_data());
}

TEST_F(ComposeboxQueryControllerTest, CreateClientToAimRequest_NoInteraction) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (PDF).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Create ClientToAimRequest with force = false.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};
  create_client_to_aim_request_info
      ->force_include_latest_interaction_request_data = false;

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Verify interaction data is default.
  ASSERT_EQ(client_to_aim_message.submit_query()
                .payload()
                .lens_image_query_data_size(),
            1);
  const auto& lens_image_query_data =
      client_to_aim_message.submit_query().payload().lens_image_query_data(0);
  EXPECT_FALSE(lens_image_query_data.has_visual_search_interaction_data());
}

TEST_F(ComposeboxQueryControllerTest, CreateSearchUrl_SkipsAddedInputsForPdf) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (PDF).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create search URL.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->query_start_time = kTestQueryStartTime;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Verify AddedInputs param (should be skipped).
  std::optional<lens::AddedInputs> added_inputs =
      GetAddedInputsFromUrl(search_url);
  EXPECT_FALSE(added_inputs.has_value());
}

TEST_F(ComposeboxQueryControllerTest, CreateSearchUrl_SkipsUnresolvedUrl) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (URL).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kUnknown;
  input_data->parsed_url = "https://example.com";
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kUnknown);

  // Act: Create search URL.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->query_start_time = kTestQueryStartTime;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Verify cinpts param.
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(search_url.spec());
  ASSERT_EQ(contextual_inputs.inputs_size(), 1);
  EXPECT_EQ(contextual_inputs.inputs(0).request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_UNRESOLVED_URL);

  // Verify AddedInputs param (should be skipped).
  std::optional<lens::AddedInputs> added_inputs =
      GetAddedInputsFromUrl(search_url);
  EXPECT_FALSE(added_inputs.has_value());
}

TEST_F(ComposeboxQueryControllerTest,
       UnresolvedUrl_GeneratesNewUuidAndContextId) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (PDF).
  const base::UnguessableToken file_token_1 = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token_1,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  WaitForFileUpload(file_token_1, lens::MimeType::kPdf);

  // Act: Start the file upload flow (URL).
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kUnknown;
  input_data->parsed_url = "https://example.com";
  controller().StartFileUploadFlow(file_token_2, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForFileUpload(file_token_2, lens::MimeType::kUnknown);

  // Assert: Verify that request IDs have different UUIDs and context IDs.
  auto* file_info_1 = controller().GetFileInfoForTesting(file_token_1);
  auto* file_info_2 = controller().GetFileInfoForTesting(file_token_2);

  ASSERT_TRUE(file_info_1);
  ASSERT_TRUE(file_info_2);
  ASSERT_TRUE(file_info_1->request_id.has_value());
  ASSERT_TRUE(file_info_2->request_id.has_value());

  EXPECT_NE(file_info_1->request_id->uuid(), file_info_2->request_id->uuid());
  EXPECT_NE(file_info_1->request_id->context_id(),
            file_info_2->request_id->context_id());
  EXPECT_FALSE(file_info_2->request_id->has_chrome_tab_data());
  EXPECT_TRUE(file_info_2->request_id->is_implicit_upload());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_SkipsMultipleUnresolvedUrls) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (URL 1).
  const base::UnguessableToken file_token_1 = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data_1 =
      std::make_unique<lens::ContextualInputData>();
  input_data_1->primary_content_type = lens::MimeType::kUnknown;
  input_data_1->parsed_url = "https://example1.com";
  controller().StartFileUploadFlow(file_token_1, std::move(input_data_1),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  WaitForFileUpload(file_token_1, lens::MimeType::kUnknown);

  // Act: Start the file upload flow (URL 2).
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data_2 =
      std::make_unique<lens::ContextualInputData>();
  input_data_2->primary_content_type = lens::MimeType::kUnknown;
  input_data_2->parsed_url = "https://example2.com";
  controller().StartFileUploadFlow(file_token_2, std::move(input_data_2),
                                   /*image_options=*/std::nullopt);

  WaitForFileUpload(file_token_2, lens::MimeType::kUnknown);

  // Act: Create search URL.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->file_tokens.push_back(file_token_1);
  search_url_request_info->file_tokens.push_back(file_token_2);
  search_url_request_info->query_start_time = kTestQueryStartTime;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Verify cinpts param.
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(search_url.spec());
  EXPECT_EQ(contextual_inputs.inputs_size(), 2);
  EXPECT_EQ(contextual_inputs.inputs(0).request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_UNRESOLVED_URL);
  EXPECT_EQ(contextual_inputs.inputs(1).request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_UNRESOLVED_URL);

  // Verify AddedInputs param (should be skipped).
  std::optional<lens::AddedInputs> added_inputs =
      GetAddedInputsFromUrl(search_url);
  EXPECT_FALSE(added_inputs.has_value());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_MultipleDriveFileUploads) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (Drive 1).
  const base::UnguessableToken file_token_1 = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data_1 =
      std::make_unique<lens::ContextualInputData>();
  input_data_1->primary_content_type = lens::MimeType::kUnknown;
  input_data_1->drive_id = "drive_1";
  input_data_1->mime_type_string = "application/vnd.google-apps.document";
  controller().StartFileUploadFlow(file_token_1, std::move(input_data_1),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  WaitForFileUpload(file_token_1, lens::MimeType::kUnknown);

  // Act: Start the file upload flow (Drive 2).
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data_2 =
      std::make_unique<lens::ContextualInputData>();
  input_data_2->primary_content_type = lens::MimeType::kUnknown;
  input_data_2->drive_id = "drive_2";
  input_data_2->mime_type_string = "application/vnd.google-apps.document";
  controller().StartFileUploadFlow(file_token_2, std::move(input_data_2),
                                   /*image_options=*/std::nullopt);

  WaitForFileUpload(file_token_2, lens::MimeType::kUnknown);

  // Verify the request IDs have different UUIDs and different context IDs.
  auto* file_info_1 = controller().GetFileInfoForTesting(file_token_1);
  auto* file_info_2 = controller().GetFileInfoForTesting(file_token_2);
  ASSERT_TRUE(file_info_1);
  ASSERT_TRUE(file_info_2);
  ASSERT_TRUE(file_info_1->request_id.has_value());
  ASSERT_TRUE(file_info_2->request_id.has_value());
  EXPECT_NE(file_info_1->request_id->uuid(), file_info_2->request_id->uuid());
  EXPECT_NE(file_info_1->request_id->context_id(),
            file_info_2->request_id->context_id());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_SkipsTabAndUnresolvedUrl) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (PDF).
  const base::UnguessableToken file_token_1 = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token_1,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  WaitForFileUpload(file_token_1, lens::MimeType::kPdf);

  // Act: Start the file upload flow (URL).
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kUnknown;
  input_data->parsed_url = "https://example.com";
  controller().StartFileUploadFlow(file_token_2, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForFileUpload(file_token_2, lens::MimeType::kUnknown);

  // Act: Create search URL.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->file_tokens.push_back(file_token_1);
  search_url_request_info->file_tokens.push_back(file_token_2);
  search_url_request_info->query_start_time = kTestQueryStartTime;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Verify cinpts param.
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(search_url.spec());
  EXPECT_EQ(contextual_inputs.inputs_size(), 2);

  // Verify AddedInputs param (should be skipped).
  std::optional<lens::AddedInputs> added_inputs =
      GetAddedInputsFromUrl(search_url);
  EXPECT_FALSE(added_inputs.has_value());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequest_SkipsUnresolvedUrl) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (URL).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kUnknown;
  input_data->parsed_url = "https://example.com";
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kUnknown);

  // Create ClientToAimRequest.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Verify lens_image_query_data.
  ASSERT_EQ(client_to_aim_message.submit_query()
                .payload()
                .lens_image_query_data_size(),
            1);
  const auto& lens_image_query_data =
      client_to_aim_message.submit_query().payload().lens_image_query_data(0);
  EXPECT_EQ(lens_image_query_data.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_UNRESOLVED_URL);

  // Verify AddedInputs param (should be skipped).
  EXPECT_FALSE(
      client_to_aim_message.submit_query().payload().has_added_inputs());
}

#if !BUILDFLAG(IS_IOS)
TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_ImageUpload_DoesNotIncludeAddedInputs) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (JPG).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::vector<uint8_t> image_bytes = CreateJPGBytes(100, 100);
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  StartImageFileUploadFlow(file_token, image_bytes, image_options);

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kImage);

  // Act: Create search URL.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->query_start_time = kTestQueryStartTime;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Verify AddedInputs param is NOT present.
  std::optional<lens::AddedInputs> added_inputs =
      GetAddedInputsFromUrl(search_url);
  ASSERT_FALSE(added_inputs.has_value());
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_StandardSearch_DoesNotIncludeAaiOrAmc) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (PDF).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create search URL.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kStandard;
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->query_start_time = kTestQueryStartTime;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Verify AddedInputs param is NOT present.
  std::string added_inputs_param;
  EXPECT_FALSE(net::GetValueForKeyInQuery(search_url, kAddedInputsParameterKey,
                                          &added_inputs_param));

  // Check that the amc parameter NOT present.
  std::string amc_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      search_url, kAimMultiContextQueryParameter, &amc_value));
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequest_SkipsAddedInputsForPdf) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (PDF).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Create ClientToAimRequest.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Verify AddedInputs field (should be skipped).
  const auto& payload = client_to_aim_message.submit_query().payload();
  EXPECT_FALSE(payload.has_added_inputs());
}

TEST_F(ComposeboxQueryControllerTest, StandardSearch_SendsVitParam) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kStandard;
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Assert: Vit param is present.
  std::string vit_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      search_url, kVisualInputTypeQueryParameter, &vit_value));
  EXPECT_EQ(vit_value, "pdf");
}

TEST_F(ComposeboxQueryControllerTest, AimSearch_SendsVitParamIfFlagEnabled) {
  // Arrange: Enable the flag.
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kAim;
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: Vit param is present.
  std::string vit_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      aim_url, kVisualInputTypeQueryParameter, &vit_value));
  EXPECT_EQ(vit_value, "pdf");
}

TEST_F(ComposeboxQueryControllerTest,
       AimSearch_SendsVitParam_WithRawFileMediaTypes) {
  // Arrange: Enable the flag and raw file media types.
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/true);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow with mime_type_string set.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kUnknown;
  input_data->mime_type_string = "APPLICATION/PDF";
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kUnknown));
  input_data->upload_type = lens::LensOverlayContextualInputUploadType::
      CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  // Assert: Validate cluster info request and state changes.
  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kUnknown);

  // Verify it actually used MEDIA_TYPE_RAW_FILE.
  auto* file_info = controller().GetFileInfoForTesting(file_token);
  ASSERT_TRUE(file_info);
  auto request_id = file_info->GetRequestIdForTesting();
  ASSERT_TRUE(request_id.has_value());
  EXPECT_EQ(request_id->media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_RAW_FILE);

  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kAim;
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: Vit param is present and set to pdf.
  std::string vit_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      aim_url, kVisualInputTypeQueryParameter, &vit_value));
  EXPECT_EQ(vit_value, "pdf");
}

TEST_F(ComposeboxQueryControllerTest,
       AimSearch_DoesNotSendVitParamIfFlagDisabled) {
  // Arrange: Disable the flag.
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/false);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kAim;
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: Vit param is NOT present.
  std::string vit_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      aim_url, kVisualInputTypeQueryParameter, &vit_value));
}

TEST_F(ComposeboxQueryControllerTest,
       TranslateTextQuery_DoesNotSendVitVsridOrUdmParam) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "translate";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kStandard;
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->lens_overlay_selection_type = lens::TRANSLATE_CHIP;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Assert: Vit param is NOT present.
  std::string vit_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      search_url, kVisualInputTypeQueryParameter, &vit_value));

  // Assert: Vsrid param is NOT present.
  std::string vsrid_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(search_url, kRequestIdParameterKey,
                                          &vsrid_value));

  // Assert: Udm param is NOT present.
  std::string udm_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      search_url, kSearchModeQueryParameterKey, &udm_value));

  // Assert: Gsession id is added.
  std::string gsession_id_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      search_url, kSessionIdQueryParameterKey, &gsession_id_value));
  EXPECT_EQ(kTestSearchSessionId, gsession_id_value);
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_IncludesAddedInputs_ForFileWithoutRequestId) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  // TODO(crbug.com/483174088): Replace this with a call to a new testing method
  // for uploading a non-Lens input, instead of relying on the Lens file upload
  // flow and then clearing the request id.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Clear the request id from the file info.
  auto* file_info = controller().GetMutableFileInfoForTesting(file_token);
  ASSERT_TRUE(file_info);
  file_info->request_id.reset();

  // Act: Create search URL.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kAim;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Verif NO vsrid or cinputs param.
  std::string vsrid_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(search_url, kRequestIdParameterKey,
                                          &vsrid_value));
  std::string cinputs_value;
  EXPECT_FALSE(net::GetValueForKeyInQuery(
      search_url, kContextualInputsParameterKey, &cinputs_value));

  // Verify AddedInputs param.
  std::optional<lens::AddedInputs> added_inputs =
      GetAddedInputsFromUrl(search_url);
  // TODO(crbug.com/483174088): Add support for non-Lens inputs.
  EXPECT_FALSE(added_inputs.has_value());
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequest_IncludesAddedInputs_ForFileWithoutRequestId) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  // TODO(crbug.com/483174088): Replace this with a call to a new testing method
  // for uploading a non-Lens input, instead of relying on the Lens file upload
  // flow and then clearing the request id.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Clear the request id from the file info.
  auto* file_info = controller().GetMutableFileInfoForTesting(file_token);
  ASSERT_TRUE(file_info);
  file_info->request_id.reset();

  // Create ClientToAimRequest.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Verify no Lens query image data in the request.
  EXPECT_EQ(client_to_aim_message.submit_query()
                .payload()
                .lens_image_query_data_size(),
            0);

  // Verify AddedInputs field.
  const auto& payload = client_to_aim_message.submit_query().payload();
  // TODO(crbug.com/483174088): Add support for non-Lens inputs.
  EXPECT_FALSE(payload.has_added_inputs());
}

TEST_F(ComposeboxQueryControllerTest, UploadModalityChipSuccess) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the modality chip upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  lens::ModalityChipProps modality_chip_props;
  modality_chip_props.set_id("test_chip_id");
  modality_chip_props.mutable_added_input()->mutable_lens_file()->set_vsrid(
      "test_vsrid");

  StartModalityChipUploadFlow(file_token, modality_chip_props);

  WaitForClusterInfo();

  // Assert: Validate file upload status changes.
  ContextUploadStatusTuple processing_file_upload_status =
      context_upload_status_future_.Take();
  EXPECT_EQ(file_token, std::get<0>(processing_file_upload_status));
  EXPECT_EQ(lens::MimeType::kUnknown,
            std::get<1>(processing_file_upload_status));
  EXPECT_EQ(ContextUploadStatus::kProcessing,
            std::get<2>(processing_file_upload_status));

  ContextUploadStatusTuple final_file_upload_status =
      context_upload_status_future_.Take();
  EXPECT_EQ(file_token, std::get<0>(final_file_upload_status));
  EXPECT_EQ(lens::MimeType::kUnknown, std::get<1>(final_file_upload_status));
  EXPECT_EQ(ContextUploadStatus::kUploadSuccessful,
            std::get<2>(final_file_upload_status));

  // Assert: Check that the modality chip props are correctly set in the file
  // info.
  auto* file_info = controller().GetFileInfoForTesting(file_token);
  ASSERT_TRUE(file_info);
  ASSERT_TRUE(file_info->input_data);
  ASSERT_TRUE(file_info->input_data->modality_chip_props.has_value());
  EXPECT_EQ(file_info->input_data->modality_chip_props->id(), "test_chip_id");

  // Verify that no network requests were sent for the chip upload.
  EXPECT_EQ(controller().num_file_upload_requests_sent(), 0);
}

TEST_F(ComposeboxQueryControllerTest, CreateSearchUrl_IncludesModalityChip) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the modality chip upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  lens::ModalityChipProps modality_chip_props;
  modality_chip_props.mutable_added_input()->mutable_lens_file()->set_vsrid(
      "test_vsrid");
  StartModalityChipUploadFlow(file_token, modality_chip_props);

  WaitForClusterInfo();

  EXPECT_EQ(std::get<2>(context_upload_status_future_.Take()),
            ContextUploadStatus::kProcessing);
  EXPECT_EQ(std::get<2>(context_upload_status_future_.Take()),
            ContextUploadStatus::kUploadSuccessful);

  // Act: Create search URL.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kAim;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Verify AddedInputs param.
  std::optional<lens::AddedInputs> added_inputs =
      GetAddedInputsFromUrl(search_url);
  ASSERT_TRUE(added_inputs.has_value());
  EXPECT_EQ(added_inputs->added_inputs_size(), 1);
  EXPECT_TRUE(added_inputs->added_inputs(0).has_lens_file());
  EXPECT_EQ(added_inputs->added_inputs(0).lens_file().vsrid(), "test_vsrid");
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequest_WithModalityChipVsrid_SetsRequestIdAndNotVit) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Create a LensOverlayRequestId and encode it as vsrid.
  lens::LensOverlayRequestId request_id;
  request_id.set_sequence_id(1);
  // Default media type maps to VISUAL_INPUT_TYPE_UNKNOWN.
  request_id.set_media_type(
      lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  std::string vsrid = lens::Base64EncodeRequestId(request_id);

  // Act: Start the modality chip upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  lens::ModalityChipProps modality_chip_props;
  modality_chip_props.mutable_added_input()->mutable_lens_file()->set_vsrid(
      vsrid);
  StartModalityChipUploadFlow(file_token, modality_chip_props);

  WaitForClusterInfo();

  EXPECT_EQ(std::get<2>(context_upload_status_future_.Take()),
            ContextUploadStatus::kProcessing);
  EXPECT_EQ(std::get<2>(context_upload_status_future_.Take()),
            ContextUploadStatus::kUploadSuccessful);

  // Create ClientToAimRequest.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Verify LensImageQueryData is created and RequestId is set.
  ASSERT_EQ(client_to_aim_message.submit_query()
                .payload()
                .lens_image_query_data_size(),
            1);
  const auto& lens_image_query_data =
      client_to_aim_message.submit_query().payload().lens_image_query_data(0);
  EXPECT_EQ(lens_image_query_data.request_id().sequence_id(), 1);

  // The visual_input_type should be UNKNOWN and not set.
  EXPECT_EQ(lens_image_query_data.visual_input_type(),
            lens::LensOverlayVisualInputType::VISUAL_INPUT_TYPE_UNKNOWN);
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequest_WithModalityChipVsrid_SetsRequestIdAndVit) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Create a LensOverlayRequestId and encode it as vsrid.
  lens::LensOverlayRequestId request_id;
  request_id.set_sequence_id(1);
  // PDF media type maps to VISUAL_INPUT_TYPE_PDF.
  request_id.set_media_type(lens::LensOverlayRequestId::MEDIA_TYPE_PDF);
  std::string vsrid = lens::Base64EncodeRequestId(request_id);

  // Act: Start the modality chip upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  lens::ModalityChipProps modality_chip_props;
  modality_chip_props.mutable_added_input()->mutable_lens_file()->set_vsrid(
      vsrid);
  StartModalityChipUploadFlow(file_token, modality_chip_props);

  WaitForClusterInfo();

  EXPECT_EQ(std::get<2>(context_upload_status_future_.Take()),
            ContextUploadStatus::kProcessing);
  EXPECT_EQ(std::get<2>(context_upload_status_future_.Take()),
            ContextUploadStatus::kUploadSuccessful);

  // Create ClientToAimRequest.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Verify LensImageQueryData is created and RequestId is set.
  ASSERT_EQ(client_to_aim_message.submit_query()
                .payload()
                .lens_image_query_data_size(),
            1);
  const auto& lens_image_query_data =
      client_to_aim_message.submit_query().payload().lens_image_query_data(0);
  EXPECT_EQ(lens_image_query_data.request_id().sequence_id(), 1);

  // The visual_input_type should be PDF.
  EXPECT_EQ(lens_image_query_data.visual_input_type(),
            lens::LensOverlayVisualInputType::VISUAL_INPUT_TYPE_PDF);
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequest_IncludesModalityChip) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the modality chip upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  lens::ModalityChipProps modality_chip_props;
  modality_chip_props.mutable_added_input()->mutable_lens_file()->set_vsrid(
      "test_vsrid");
  StartModalityChipUploadFlow(file_token, modality_chip_props);

  WaitForClusterInfo();

  EXPECT_EQ(std::get<2>(context_upload_status_future_.Take()),
            ContextUploadStatus::kProcessing);
  EXPECT_EQ(std::get<2>(context_upload_status_future_.Take()),
            ContextUploadStatus::kUploadSuccessful);

  // Create ClientToAimRequest.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Verify AddedInputs field.
  const auto& payload = client_to_aim_message.submit_query().payload();
  EXPECT_TRUE(payload.has_added_inputs());
  EXPECT_EQ(payload.added_inputs().added_inputs_size(), 1);
  EXPECT_TRUE(payload.added_inputs().added_inputs(0).has_lens_file());
  EXPECT_EQ(payload.added_inputs().added_inputs(0).lens_file().vsrid(),
            "test_vsrid");
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_DoesNotIncludeAddedInputs_WhenLensUsageIntentIsFalse) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (PDF).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  input_data->has_lens_usage_intent = false;

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create search URL.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kAim;
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->query_start_time = kTestQueryStartTime;
  // Set an image crop to force include_files_without_lens_usage_intent to be
  // false. This represents the region search use case.
  search_url_request_info->image_crop = lens::ImageCrop();

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Verify AddedInputs param is NOT present.
  std::string added_inputs_param;
  EXPECT_FALSE(net::GetValueForKeyInQuery(search_url, kAddedInputsParameterKey,
                                          &added_inputs_param));
}

TEST_F(
    ComposeboxQueryControllerTest,
    CreateClientToAimRequest_DoesNotIncludeAddedInputs_WhenLensUsageIntentIsFalse) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (PDF).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  input_data->has_lens_usage_intent = false;

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Create ClientToAimRequest.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Verify AddedInputs field is not present.
  const auto& payload = client_to_aim_message.submit_query().payload();
  EXPECT_FALSE(payload.has_added_inputs());
}

TEST_F(ComposeboxQueryControllerTest, MimeTypeStringFromFileInfo) {
  contextual_search::FileInfo file_info;

  file_info.mime_type = lens::MimeType::kPdf;
  EXPECT_EQ(ComposeboxQueryController::MimeTypeStringFromFileInfo(file_info),
            "application/pdf");

  file_info.mime_type = lens::MimeType::kHtml;
  EXPECT_EQ(ComposeboxQueryController::MimeTypeStringFromFileInfo(file_info),
            "text/html");

  file_info.mime_type = lens::MimeType::kPlainText;
  EXPECT_EQ(ComposeboxQueryController::MimeTypeStringFromFileInfo(file_info),
            "text/plain");

  file_info.mime_type = lens::MimeType::kAnnotatedPageContent;
  EXPECT_EQ(ComposeboxQueryController::MimeTypeStringFromFileInfo(file_info),
            "application/x-protobuf");

  file_info.mime_type = lens::MimeType::kUnknown;
  EXPECT_EQ(ComposeboxQueryController::MimeTypeStringFromFileInfo(file_info),
            "image/jpeg");

  file_info.mime_type = static_cast<lens::MimeType>(100);
  EXPECT_EQ(ComposeboxQueryController::MimeTypeStringFromFileInfo(file_info),
            std::nullopt);

  // Test unresolved URL upload
  file_info.mime_type = lens::MimeType::kUnknown;
  file_info.input_data = std::make_unique<lens::ContextualInputData>();
  file_info.input_data->primary_content_type = lens::MimeType::kUnknown;
  file_info.input_data->parsed_url = "https://example.com";
  EXPECT_EQ(ComposeboxQueryController::MimeTypeStringFromFileInfo(file_info),
            std::nullopt);
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_AimSearch_IncludesLnsMode) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kAim;
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: lns_mode param is present.
  std::string lns_mode_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kLnsModeQueryParameterKey,
                                         &lns_mode_value));
  EXPECT_EQ(lns_mode_value, "cvst");
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_AimSearch_OverwritesLnsModeIfPresent) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kAim;
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  // Add an existing lns_mode param with a different value.
  search_url_request_info->additional_params[kLnsModeQueryParameterKey] =
      "old_value";

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: lns_mode param is present and updated.
  std::string lns_mode_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(aim_url, kLnsModeQueryParameterKey,
                                         &lns_mode_value));
  EXPECT_EQ(lns_mode_value, "cvst");
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_AimSearch_DoesNotIncrementRequestId) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Capture the request ID before CreateSearchUrl.
  auto* file_info = controller().GetFileInfoForTesting(file_token);
  ASSERT_TRUE(file_info);
  auto original_request_id = file_info->GetRequestIdForTesting();
  EXPECT_EQ(original_request_id->sequence_id(), 1);

  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kAim;
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Assert: cinpts param is present and sequence_id is not incremented.
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  ASSERT_EQ(contextual_inputs.inputs_size(), 1);
  EXPECT_EQ(contextual_inputs.inputs(0).request_id().sequence_id(), 1);
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_StandardSearch_IncrementsRequestId) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Capture the request ID before CreateSearchUrl.
  auto* file_info = controller().GetFileInfoForTesting(file_token);
  ASSERT_TRUE(file_info);
  auto original_request_id = file_info->GetRequestIdForTesting();
  EXPECT_EQ(original_request_id->sequence_id(), 1);

  // Act: Create the destination URL for the query.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kStandard;
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Assert: vsrid param is present and sequence_id is incremented.
  std::optional<lens::LensOverlayRequestId> request_id =
      GetRequestIdFromUrl(search_url.spec());
  ASSERT_TRUE(request_id.has_value());
  EXPECT_EQ(request_id->sequence_id(), 2);
}

TEST_F(ComposeboxQueryControllerTest,
       CreateAddedInputs_IncludesFilesWithoutLensUsageIntent) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/false);
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (PDF) without Lens usage intent.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  input_data->has_lens_usage_intent = false;

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);
  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Case 1: include_files_without_lens_usage_intent = false.
  {
    auto added_inputs = controller().CreateAddedInputs(
        {file_token}, /*include_files_without_lens_usage_intent=*/false);
    EXPECT_EQ(added_inputs.added_inputs_size(), 0);
  }

  // Case 2: include_files_without_lens_usage_intent = true.
  {
    auto added_inputs = controller().CreateAddedInputs(
        {file_token}, /*include_files_without_lens_usage_intent=*/true);
    ASSERT_EQ(added_inputs.added_inputs_size(), 1);
    EXPECT_EQ(added_inputs.added_inputs(0).lens_file().vsrid(),
              GetEncodedRequestInfoForToken(file_token));
  }
}

TEST_F(ComposeboxQueryControllerTest, CreateAddedInputs_UnresolvedUrlUpload) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/false);
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (URL).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kUnknown;
  input_data->parsed_url = "https://example.com";
  input_data->has_lens_usage_intent = true;

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kUnknown);

  auto added_inputs = controller().CreateAddedInputs(
      {file_token}, /*include_files_without_lens_usage_intent=*/true);

  EXPECT_EQ(added_inputs.added_inputs_size(), 0);
  ASSERT_EQ(added_inputs.turn_title_thumbnail_size(), 1);
  EXPECT_EQ(added_inputs.turn_title_thumbnail(0).title(),
            "https://example.com");
  EXPECT_TRUE(added_inputs.turn_title_thumbnail(0).has_icon());
  EXPECT_EQ(added_inputs.turn_title_thumbnail(0).icon().type(),
            lens::AimIconType::ICON_TYPE_LINK);
}

TEST_F(ComposeboxQueryControllerTest, UploadRawFileRequestSuccess) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/true,
      /*enable_only_send_aai_for_modality_chips=*/false);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->mime_type_string = "application/pdf";
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Check that the vsrid matches that for a raw file upload.
  auto* file_info = controller().GetFileInfoForTesting(file_token);
  ASSERT_TRUE(file_info);
  auto request_id = file_info->GetRequestIdForTesting();
  ASSERT_TRUE(request_id.has_value());

  EXPECT_EQ(request_id->media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_RAW_FILE);
  EXPECT_EQ(request_id->mime_type(), "application/pdf");

  // Act: Create AddedInputs and verify mime type.
  auto added_inputs = controller().CreateAddedInputs(
      {file_token}, /*include_files_without_lens_usage_intent=*/true);
  ASSERT_EQ(added_inputs.added_inputs_size(), 1);
  EXPECT_TRUE(added_inputs.added_inputs(0).has_lens_file());
  EXPECT_EQ(added_inputs.added_inputs(0).lens_file().mime_type(),
            "application/pdf");
}

#if !BUILDFLAG(IS_IOS)
TEST_F(ComposeboxQueryControllerTest, StartContextUploadFlow_ViewportOnly) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false);
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow with ONLY viewport screenshot.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  // Empty context_input
  input_data->context_input = std::vector<lens::ContextualInput>();

  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);
  input_data->viewport_screenshot = bitmap;
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();

  // Assert: Validate file upload request and status changes.
  // Since there is no context input, only the viewport image should be
  // uploaded.
  WaitForFileUpload(file_token, lens::MimeType::kAnnotatedPageContent);

  // Check that the vsrid matches that for an image upload (image_sequence_id
  // incremented, long_context_id not incremented).
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->sequence_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->image_sequence_id(),
            1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->long_context_id(),
            0);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .sequence_id(),
            1);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .image_sequence_id(),
            1);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .long_context_id(),
            0);
  // Since the primary request_id already represents the viewport image upload,
  // a duplicate viewport_request_id_ should not be allocated.
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetViewportRequestIdForTesting(),
            nullptr);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->uuid(),
            controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .uuid());
}

TEST_F(ComposeboxQueryControllerTest,
       StartContextUploadFlow_ImageViewportOnly) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false);
  controller().InitializeIfNeeded();

  // Start the file upload flow in image viewport-only mode (mime_type = kImage,
  // empty context_input, viewport_screenshot populated), matching
  // LensQueryFlowRouter::CreateContextualInputData in kViewportOnly /
  // kSelectedRegionOnly modes.
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kImage;
  input_data->context_input = std::vector<lens::ContextualInput>();

  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);
  input_data->viewport_screenshot = bitmap;
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kImage);

  EXPECT_EQ(controller().num_file_upload_requests_sent(), 1);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetViewportRequestIdForTesting(),
            nullptr);
  EXPECT_EQ(controller()
                .GetFileInfoForTesting(file_token)
                ->GetRequestIdForTesting()
                ->uuid(),
            controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .uuid());

  // Verify that creating a search URL references only the uploaded request ID
  // in cinpts and does not emit an un-uploaded duplicate ID.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  std::optional<lens::LensOverlayRequestId> vsrid =
      GetRequestIdFromUrl(aim_url.spec());
  EXPECT_FALSE(vsrid.has_value());

  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  ASSERT_EQ(contextual_inputs.inputs_size(), 1);
  EXPECT_EQ(contextual_inputs.inputs(0).request_id().uuid(),
            controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .request_context()
                .request_id()
                .uuid());
}

TEST_F(
    ComposeboxQueryControllerTest,
    Recontextualization_SeparateViewportRequestIds_MixedPageAndViewportUpdates) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false);
  controller().InitializeIfNeeded();

  constexpr int64_t kContextId = 12345;
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  auto make_bitmap = [](SkColor color) {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(100, 100);
    bitmap.eraseColor(color);
    return bitmap;
  };

  // Turn 1: Upload both page content and viewport screenshot.
  const base::UnguessableToken file_token_1 = base::UnguessableToken::Create();
  auto input_data_1 = std::make_unique<lens::ContextualInputData>();
  input_data_1->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data_1->context_id = kContextId;
  input_data_1->context_input = std::vector<lens::ContextualInput>{
      lens::ContextualInput(std::vector<uint8_t>{1, 2, 3},
                            lens::MimeType::kAnnotatedPageContent)};
  input_data_1->viewport_screenshot = make_bitmap(SK_ColorRED);

  controller().StartFileUploadFlow(file_token_1, std::move(input_data_1),
                                   image_options);
  WaitForClusterInfo();
  WaitForFileUpload(file_token_1, lens::MimeType::kAnnotatedPageContent);

  const auto* file_info_1 = controller().GetFileInfoForTesting(file_token_1);
  ASSERT_NE(file_info_1, nullptr);
  ASSERT_TRUE(file_info_1->GetRequestIdForTesting().has_value());
  ASSERT_NE(file_info_1->GetViewportRequestIdForTesting(), nullptr);

  const lens::LensOverlayRequestId page_id_1 =
      *file_info_1->GetRequestIdForTesting();
  const lens::LensOverlayRequestId viewport_id_1 =
      *file_info_1->GetViewportRequestIdForTesting();
  const uint64_t kPageUuid = page_id_1.uuid();
  const uint64_t kViewportUuid = viewport_id_1.uuid();
  EXPECT_NE(kPageUuid, kViewportUuid);
  EXPECT_EQ(page_id_1.context_id(), kContextId);
  EXPECT_EQ(page_id_1.media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE);
  EXPECT_EQ(page_id_1.sequence_id(), 1);
  EXPECT_EQ(page_id_1.image_sequence_id(), 0);
  EXPECT_EQ(page_id_1.long_context_id(), 1);

  EXPECT_EQ(viewport_id_1.context_id(), kContextId);
  EXPECT_EQ(viewport_id_1.media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  EXPECT_EQ(viewport_id_1.sequence_id(), 1);
  EXPECT_EQ(viewport_id_1.image_sequence_id(), 1);
  EXPECT_EQ(viewport_id_1.long_context_id(), 0);

  // Turn 2: Recontextualize with both updated page content and updated viewport
  // screenshot.
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();
  auto input_data_2 = std::make_unique<lens::ContextualInputData>();
  input_data_2->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data_2->context_id = kContextId;
  input_data_2->is_implicit_upload = true;
  input_data_2->context_input = std::vector<lens::ContextualInput>{
      lens::ContextualInput(std::vector<uint8_t>{4, 5, 6, 7},
                            lens::MimeType::kAnnotatedPageContent)};
  input_data_2->viewport_screenshot = make_bitmap(SK_ColorBLUE);

  controller().StartFileUploadFlow(file_token_2, std::move(input_data_2),
                                   image_options);
  WaitForFileUpload(file_token_2, lens::MimeType::kAnnotatedPageContent);

  EXPECT_TRUE(controller().GetFileInfoForTesting(file_token_1)->is_superceded);
  const auto* file_info_2 = controller().GetFileInfoForTesting(file_token_2);
  ASSERT_NE(file_info_2, nullptr);
  ASSERT_TRUE(file_info_2->GetRequestIdForTesting().has_value());
  ASSERT_NE(file_info_2->GetViewportRequestIdForTesting(), nullptr);

  const lens::LensOverlayRequestId page_id_2 =
      *file_info_2->GetRequestIdForTesting();
  const lens::LensOverlayRequestId viewport_id_2 =
      *file_info_2->GetViewportRequestIdForTesting();
  EXPECT_EQ(page_id_2.uuid(), kPageUuid);
  EXPECT_EQ(page_id_2.context_id(), kContextId);
  EXPECT_EQ(page_id_2.media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE);
  EXPECT_EQ(page_id_2.sequence_id(), 2);
  EXPECT_EQ(page_id_2.image_sequence_id(), 0);
  EXPECT_EQ(page_id_2.long_context_id(), 2);

  EXPECT_EQ(viewport_id_2.uuid(), kViewportUuid);
  EXPECT_EQ(viewport_id_2.context_id(), kContextId);
  EXPECT_EQ(viewport_id_2.media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  EXPECT_EQ(viewport_id_2.sequence_id(), 2);
  EXPECT_EQ(viewport_id_2.image_sequence_id(), 2);
  EXPECT_EQ(viewport_id_2.long_context_id(), 0);

  // Turn 3: Recontextualize with only an updated viewport screenshot
  // (context_input is nullopt, matching QueryContextualizer when only the
  // viewport changed).
  const int requests_before_turn_3 =
      controller().num_file_upload_requests_sent();
  const base::UnguessableToken file_token_3 = base::UnguessableToken::Create();
  auto input_data_3 = std::make_unique<lens::ContextualInputData>();
  input_data_3->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data_3->context_id = kContextId;
  input_data_3->is_implicit_upload = true;
  input_data_3->context_input = std::nullopt;
  input_data_3->viewport_screenshot = make_bitmap(SK_ColorGREEN);

  controller().StartFileUploadFlow(file_token_3, std::move(input_data_3),
                                   image_options);
  WaitForFileUpload(file_token_3, lens::MimeType::kAnnotatedPageContent);

  // Only the viewport upload request should have been sent on Turn 3.
  EXPECT_EQ(controller().num_file_upload_requests_sent(),
            requests_before_turn_3 + 1);
  EXPECT_TRUE(controller().GetFileInfoForTesting(file_token_2)->is_superceded);
  const auto* file_info_3 = controller().GetFileInfoForTesting(file_token_3);
  ASSERT_NE(file_info_3, nullptr);
  ASSERT_TRUE(file_info_3->GetRequestIdForTesting().has_value());
  ASSERT_NE(file_info_3->GetViewportRequestIdForTesting(), nullptr);

  const lens::LensOverlayRequestId page_id_3 =
      *file_info_3->GetRequestIdForTesting();
  const lens::LensOverlayRequestId viewport_id_3 =
      *file_info_3->GetViewportRequestIdForTesting();
  // Page request ID stays at Turn 2's sequence numbers since no page content
  // was uploaded on Turn 3.
  EXPECT_EQ(page_id_3.uuid(), kPageUuid);
  EXPECT_EQ(page_id_3.context_id(), kContextId);
  EXPECT_EQ(page_id_3.media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE);
  EXPECT_EQ(page_id_3.sequence_id(), 2);
  EXPECT_EQ(page_id_3.image_sequence_id(), 0);
  EXPECT_EQ(page_id_3.long_context_id(), 2);

  // Viewport request ID increments to sequence_id = 3, image_sequence_id = 3.
  EXPECT_EQ(viewport_id_3.uuid(), kViewportUuid);
  EXPECT_EQ(viewport_id_3.context_id(), kContextId);
  EXPECT_EQ(viewport_id_3.media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  EXPECT_EQ(viewport_id_3.sequence_id(), 3);
  EXPECT_EQ(viewport_id_3.image_sequence_id(), 3);
  EXPECT_EQ(viewport_id_3.long_context_id(), 0);

  // Turn 4: Recontextualize with only updated page content (no viewport
  // screenshot).
  const int requests_before_turn_4 =
      controller().num_file_upload_requests_sent();
  const base::UnguessableToken file_token_4 = base::UnguessableToken::Create();
  auto input_data_4 = std::make_unique<lens::ContextualInputData>();
  input_data_4->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data_4->context_id = kContextId;
  input_data_4->is_implicit_upload = true;
  input_data_4->context_input = std::vector<lens::ContextualInput>{
      lens::ContextualInput(std::vector<uint8_t>{8, 9, 10, 11, 12},
                            lens::MimeType::kAnnotatedPageContent)};

  controller().StartFileUploadFlow(file_token_4, std::move(input_data_4),
                                   image_options);
  WaitForFileUpload(file_token_4, lens::MimeType::kAnnotatedPageContent);

  EXPECT_EQ(controller().num_file_upload_requests_sent(),
            requests_before_turn_4 + 1);
  EXPECT_TRUE(controller().GetFileInfoForTesting(file_token_3)->is_superceded);
  const auto* file_info_4 = controller().GetFileInfoForTesting(file_token_4);
  ASSERT_NE(file_info_4, nullptr);
  ASSERT_TRUE(file_info_4->GetRequestIdForTesting().has_value());
  EXPECT_EQ(file_info_4->GetViewportRequestIdForTesting(), nullptr);

  const lens::LensOverlayRequestId page_id_4 =
      *file_info_4->GetRequestIdForTesting();
  EXPECT_EQ(page_id_4.uuid(), kPageUuid);
  EXPECT_EQ(page_id_4.context_id(), kContextId);
  EXPECT_EQ(page_id_4.media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE);
  EXPECT_EQ(page_id_4.sequence_id(), 3);
  EXPECT_EQ(page_id_4.image_sequence_id(), 0);
  EXPECT_EQ(page_id_4.long_context_id(), 3);

  // Turn 5: Recontextualize with both page content and viewport screenshot
  // again; verify that viewport_request_id_ resumes incrementing from Turn 3's
  // viewport request ID (sequence_id = 4, image_sequence_id = 4).
  const base::UnguessableToken file_token_5 = base::UnguessableToken::Create();
  auto input_data_5 = std::make_unique<lens::ContextualInputData>();
  input_data_5->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data_5->context_id = kContextId;
  input_data_5->is_implicit_upload = true;
  input_data_5->context_input =
      std::vector<lens::ContextualInput>{lens::ContextualInput(
          std::vector<uint8_t>{13, 14}, lens::MimeType::kAnnotatedPageContent)};
  input_data_5->viewport_screenshot = make_bitmap(SK_ColorYELLOW);

  controller().StartFileUploadFlow(file_token_5, std::move(input_data_5),
                                   image_options);
  WaitForFileUpload(file_token_5, lens::MimeType::kAnnotatedPageContent);

  EXPECT_TRUE(controller().GetFileInfoForTesting(file_token_4)->is_superceded);
  const auto* file_info_5 = controller().GetFileInfoForTesting(file_token_5);
  ASSERT_NE(file_info_5, nullptr);
  ASSERT_TRUE(file_info_5->GetRequestIdForTesting().has_value());
  ASSERT_NE(file_info_5->GetViewportRequestIdForTesting(), nullptr);

  const lens::LensOverlayRequestId page_id_5 =
      *file_info_5->GetRequestIdForTesting();
  const lens::LensOverlayRequestId viewport_id_5 =
      *file_info_5->GetViewportRequestIdForTesting();
  EXPECT_EQ(page_id_5.uuid(), kPageUuid);
  EXPECT_EQ(page_id_5.context_id(), kContextId);
  EXPECT_EQ(page_id_5.media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE);
  EXPECT_EQ(page_id_5.sequence_id(), 4);
  EXPECT_EQ(page_id_5.image_sequence_id(), 0);
  EXPECT_EQ(page_id_5.long_context_id(), 4);

  EXPECT_EQ(viewport_id_5.uuid(), kViewportUuid);
  EXPECT_EQ(viewport_id_5.context_id(), kContextId);
  EXPECT_EQ(viewport_id_5.media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  EXPECT_EQ(viewport_id_5.sequence_id(), 4);
  EXPECT_EQ(viewport_id_5.image_sequence_id(), 4);
  EXPECT_EQ(viewport_id_5.long_context_id(), 0);

  // Verify CreateClientToAimRequest includes both the page and viewport
  // request IDs in lens_image_query_data.
  auto aim_request_info =
      std::make_unique<contextual_search::ContextualSearchContextController::
                           CreateClientToAimRequestInfo>();
  aim_request_info->query_text = "follow up";
  aim_request_info->file_tokens.push_back(file_token_5);
  lens::ClientToAimMessage aim_message =
      controller().CreateClientToAimRequest(std::move(aim_request_info));
  ASSERT_EQ(aim_message.submit_query().payload().lens_image_query_data_size(),
            2);
  const auto& aim_page_id = aim_message.submit_query()
                                .payload()
                                .lens_image_query_data(0)
                                .request_id();
  const auto& aim_viewport_id = aim_message.submit_query()
                                    .payload()
                                    .lens_image_query_data(1)
                                    .request_id();
  EXPECT_EQ(aim_page_id.uuid(), kPageUuid);
  EXPECT_EQ(aim_page_id.context_id(), kContextId);
  EXPECT_EQ(aim_page_id.sequence_id(), 4);
  EXPECT_EQ(aim_page_id.long_context_id(), 4);
  EXPECT_EQ(aim_viewport_id.uuid(), kViewportUuid);
  EXPECT_EQ(aim_viewport_id.context_id(), kContextId);
  EXPECT_EQ(aim_viewport_id.sequence_id(), 4);
  EXPECT_EQ(aim_viewport_id.image_sequence_id(), 4);

  // Verify that when a region search interaction occurs on a page+viewport
  // overlay token, CreateClientToAimRequest keeps the page entry's media_type
  // as MEDIA_TYPE_WEBPAGE and attaches visual_search_interaction_data to the
  // viewport entry (lens_image_query_data(1)).
  auto region_url_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  region_url_request_info->query_text = "region query";
  region_url_request_info->file_tokens.push_back(file_token_5);
  region_url_request_info->query_start_time = kTestQueryStartTime;
  region_url_request_info->lens_overlay_selection_type =
      lens::LensOverlaySelectionType::REGION_SEARCH;
  region_url_request_info->image_crop = lens::ImageCrop();
  auto* zoomed_crop =
      region_url_request_info->image_crop->mutable_zoomed_crop();
  zoomed_crop->set_zoom(2.0);
  auto* crop = zoomed_crop->mutable_crop();
  crop->set_center_x(0.25);
  crop->set_center_y(0.25);
  crop->set_width(0.5);
  crop->set_height(0.5);
  crop->set_coordinate_type(lens::CoordinateType::NORMALIZED);

  base::RunLoop region_run_loop;
  controller().AddEndpointFetcherCreatedCallback(
      base::BindLambdaForTesting([&]() { region_run_loop.Quit(); }));
  base::test::TestFuture<GURL> region_url_future;
  controller().CreateSearchUrl(std::move(region_url_request_info),
                               region_url_future.GetCallback());
  region_run_loop.Run();
  ASSERT_TRUE(region_url_future.Wait());

  auto region_aim_request_info =
      std::make_unique<contextual_search::ContextualSearchContextController::
                           CreateClientToAimRequestInfo>();
  region_aim_request_info->query_text = "region follow up";
  region_aim_request_info->file_tokens.push_back(file_token_5);
  region_aim_request_info->overlay_token = file_token_5;
  region_aim_request_info->force_include_latest_interaction_request_data = true;
  lens::ClientToAimMessage region_aim_message =
      controller().CreateClientToAimRequest(std::move(region_aim_request_info));
  ASSERT_EQ(
      region_aim_message.submit_query().payload().lens_image_query_data_size(),
      2);
  const auto& region_page_entry =
      region_aim_message.submit_query().payload().lens_image_query_data(0);
  const auto& region_viewport_entry =
      region_aim_message.submit_query().payload().lens_image_query_data(1);
  EXPECT_EQ(region_page_entry.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE);
  EXPECT_FALSE(region_page_entry.has_visual_search_interaction_data());
  EXPECT_EQ(region_viewport_entry.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  ASSERT_TRUE(region_viewport_entry.has_visual_search_interaction_data());
  EXPECT_EQ(
      region_viewport_entry.visual_search_interaction_data().interaction_type(),
      lens::LensOverlayInteractionRequestMetadata::REGION_SEARCH);
  EXPECT_FLOAT_EQ(region_viewport_entry.visual_search_interaction_data()
                      .zoomed_crop()
                      .zoom(),
                  2.0);
}

TEST_F(ComposeboxQueryControllerTest,
       Recontextualization_SeparateViewportRequestIds_ViewportOnlyToCombined) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false);
  controller().InitializeIfNeeded();

  constexpr int64_t kContextId = 67890;
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};
  auto make_bitmap = [](SkColor color) {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(100, 100);
    bitmap.eraseColor(color);
    return bitmap;
  };

  // Turn 1: Initial upload is viewport-only (no page content).
  const base::UnguessableToken file_token_1 = base::UnguessableToken::Create();
  auto input_data_1 = std::make_unique<lens::ContextualInputData>();
  input_data_1->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data_1->context_id = kContextId;
  input_data_1->viewport_screenshot = make_bitmap(SK_ColorRED);

  controller().StartFileUploadFlow(file_token_1, std::move(input_data_1),
                                   image_options);
  WaitForClusterInfo();
  WaitForFileUpload(file_token_1, lens::MimeType::kAnnotatedPageContent);

  const auto* file_info_1 = controller().GetFileInfoForTesting(file_token_1);
  ASSERT_NE(file_info_1, nullptr);
  ASSERT_TRUE(file_info_1->GetRequestIdForTesting().has_value());
  EXPECT_EQ(file_info_1->GetViewportRequestIdForTesting(), nullptr);
  const uint64_t kViewportUuid = file_info_1->GetRequestIdForTesting()->uuid();
  EXPECT_EQ(file_info_1->GetRequestIdForTesting()->context_id(), kContextId);
  EXPECT_EQ(file_info_1->GetRequestIdForTesting()->media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  EXPECT_EQ(file_info_1->GetRequestIdForTesting()->sequence_id(), 1);
  EXPECT_EQ(file_info_1->GetRequestIdForTesting()->image_sequence_id(), 1);

  // Turn 2: Second upload is also viewport-only.
  const base::UnguessableToken file_token_2 = base::UnguessableToken::Create();
  auto input_data_2 = std::make_unique<lens::ContextualInputData>();
  input_data_2->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data_2->context_id = kContextId;
  input_data_2->is_implicit_upload = true;
  input_data_2->viewport_screenshot = make_bitmap(SK_ColorBLUE);

  controller().StartFileUploadFlow(file_token_2, std::move(input_data_2),
                                   image_options);
  WaitForFileUpload(file_token_2, lens::MimeType::kAnnotatedPageContent);

  const auto* file_info_2 = controller().GetFileInfoForTesting(file_token_2);
  ASSERT_NE(file_info_2, nullptr);
  ASSERT_TRUE(file_info_2->GetRequestIdForTesting().has_value());
  EXPECT_EQ(file_info_2->GetViewportRequestIdForTesting(), nullptr);
  EXPECT_EQ(file_info_2->GetRequestIdForTesting()->uuid(), kViewportUuid);
  EXPECT_EQ(file_info_2->GetRequestIdForTesting()->context_id(), kContextId);
  EXPECT_EQ(file_info_2->GetRequestIdForTesting()->sequence_id(), 2);
  EXPECT_EQ(file_info_2->GetRequestIdForTesting()->image_sequence_id(), 2);

  // Turn 3: Upload includes both new page content and a new viewport
  // screenshot. A fresh page request ID should be minted with sequence_id = 1,
  // while the viewport request ID continues kViewportUuid at sequence_id = 3.
  const base::UnguessableToken file_token_3 = base::UnguessableToken::Create();
  auto input_data_3 = std::make_unique<lens::ContextualInputData>();
  input_data_3->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data_3->context_id = kContextId;
  input_data_3->is_implicit_upload = true;
  input_data_3->context_input = std::vector<lens::ContextualInput>{
      lens::ContextualInput(std::vector<uint8_t>{1, 2, 3},
                            lens::MimeType::kAnnotatedPageContent)};
  input_data_3->viewport_screenshot = make_bitmap(SK_ColorGREEN);

  controller().StartFileUploadFlow(file_token_3, std::move(input_data_3),
                                   image_options);
  WaitForFileUpload(file_token_3, lens::MimeType::kAnnotatedPageContent);

  const auto* file_info_3 = controller().GetFileInfoForTesting(file_token_3);
  ASSERT_NE(file_info_3, nullptr);
  ASSERT_TRUE(file_info_3->GetRequestIdForTesting().has_value());
  ASSERT_NE(file_info_3->GetViewportRequestIdForTesting(), nullptr);

  const lens::LensOverlayRequestId page_id_3 =
      *file_info_3->GetRequestIdForTesting();
  const lens::LensOverlayRequestId viewport_id_3 =
      *file_info_3->GetViewportRequestIdForTesting();
  EXPECT_NE(page_id_3.uuid(), kViewportUuid);
  EXPECT_EQ(page_id_3.context_id(), kContextId);
  EXPECT_EQ(page_id_3.media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE);
  EXPECT_EQ(page_id_3.sequence_id(), 1);
  EXPECT_EQ(page_id_3.image_sequence_id(), 0);
  EXPECT_EQ(page_id_3.long_context_id(), 1);

  EXPECT_EQ(viewport_id_3.uuid(), kViewportUuid);
  EXPECT_EQ(viewport_id_3.context_id(), kContextId);
  EXPECT_EQ(viewport_id_3.media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  EXPECT_EQ(viewport_id_3.sequence_id(), 3);
  EXPECT_EQ(viewport_id_3.image_sequence_id(), 3);
  EXPECT_EQ(viewport_id_3.long_context_id(), 0);
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_F(ComposeboxQueryControllerTest, BackgroundUploadTaskCleanup) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/true);

  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->mime_type_string = "application/pdf";
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kPdf);

#if BUILDFLAG(IS_IOS)
  EXPECT_EQ(
      0, base::ios::ScopedCriticalAction::GetNumActiveBackgroundTasksForTest());
#endif
}

TEST_F(ComposeboxQueryControllerTest,
       CreateAddedInputs_OnlySendAaiForModalityChips) {
  // Act: Start the session.
  controller().InitializeIfNeeded();

  // 1. Modality chip attachment.
  const base::UnguessableToken modality_token =
      base::UnguessableToken::Create();
  lens::ModalityChipProps modality_chip_props;
  modality_chip_props.set_id("test_chip_id");
  modality_chip_props.mutable_added_input()->mutable_lens_file()->set_vsrid(
      "modality_vsrid");
  StartModalityChipUploadFlow(modality_token, modality_chip_props);
  WaitForClusterInfo();
  {
    ContextUploadStatusTuple processing_status =
        context_upload_status_future_.Take();
    EXPECT_EQ(modality_token, std::get<0>(processing_status));
    EXPECT_EQ(ContextUploadStatus::kProcessing, std::get<2>(processing_status));

    ContextUploadStatusTuple final_status =
        context_upload_status_future_.Take();
    EXPECT_EQ(modality_token, std::get<0>(final_status));
    EXPECT_EQ(ContextUploadStatus::kUploadSuccessful,
              std::get<2>(final_status));
  }

  // 2. Unresolved URL attachment.
  const base::UnguessableToken url_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> url_input_data =
      std::make_unique<lens::ContextualInputData>();
  url_input_data->primary_content_type = lens::MimeType::kUnknown;
  url_input_data->parsed_url = "https://example.com";
  url_input_data->has_lens_usage_intent = true;
  controller().StartFileUploadFlow(url_token, std::move(url_input_data),
                                   /*image_options=*/std::nullopt);
  WaitForFileUpload(url_token, lens::MimeType::kUnknown);

  // 3. PDF attachment.
  const base::UnguessableToken pdf_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(pdf_token, /*file_data=*/std::vector<uint8_t>());
  WaitForFileUpload(pdf_token, lens::MimeType::kPdf);

  // Act: Call CreateAddedInputs.
  auto added_inputs = controller().CreateAddedInputs(
      {modality_token, url_token, pdf_token},
      /*include_files_without_lens_usage_intent=*/true);

  // Assert:
  // Only modality chip should be in added_inputs.
  ASSERT_EQ(added_inputs.added_inputs_size(), 1);
  EXPECT_EQ(added_inputs.added_inputs(0).lens_file().vsrid(), "modality_vsrid");

  // Unresolved URL should NOT be in turn_title_thumbnail.
  EXPECT_EQ(added_inputs.turn_title_thumbnail_size(), 0);
}

TEST_F(ComposeboxQueryControllerTest,
       CreateAddedInputs_OnlySendAaiForModalityChips_ExcludeRawAndDrive) {
  // Scenario 1: Feature enabled, exclude_raw_and_drive_files is true.
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/true,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/false);

  controller().InitializeIfNeeded();

  // 1. Modality chip.
  const base::UnguessableToken modality_token =
      base::UnguessableToken::Create();
  lens::ModalityChipProps modality_chip_props;
  modality_chip_props.set_id("test_chip_id");
  modality_chip_props.mutable_added_input()->mutable_lens_file()->set_vsrid(
      "modality_vsrid");
  StartModalityChipUploadFlow(modality_token, modality_chip_props);
  WaitForClusterInfo();
  {
    context_upload_status_future_.Take();
    context_upload_status_future_.Take();
  }

  // 2. Raw file.
  const base::UnguessableToken raw_file_token =
      base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> raw_file_input_data =
      std::make_unique<lens::ContextualInputData>();
  raw_file_input_data->primary_content_type = lens::MimeType::kPdf;
  raw_file_input_data->mime_type_string = "application/pdf";
  raw_file_input_data->context_input = std::vector<lens::ContextualInput>();
  raw_file_input_data->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  controller().StartFileUploadFlow(raw_file_token,
                                   std::move(raw_file_input_data),
                                   /*image_options=*/std::nullopt);
  WaitForFileUpload(raw_file_token, lens::MimeType::kPdf);

  // 3. Drive file.
  const base::UnguessableToken drive_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> drive_input_data =
      std::make_unique<lens::ContextualInputData>();
  drive_input_data->primary_content_type = lens::MimeType::kUnknown;
  drive_input_data->drive_id = "test_drive_id";
  drive_input_data->mime_type_string = "application/vnd.google-apps.document";
  controller().StartFileUploadFlow(drive_token, std::move(drive_input_data),
                                   /*image_options=*/std::nullopt);
  WaitForFileUpload(drive_token, lens::MimeType::kUnknown);

  // 4. Regular PDF (not raw, no mime_type_string).
  const base::UnguessableToken pdf_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(pdf_token, /*file_data=*/std::vector<uint8_t>());
  WaitForFileUpload(pdf_token, lens::MimeType::kPdf);

  // Act: Call CreateAddedInputs.
  auto added_inputs = controller().CreateAddedInputs(
      {modality_token, raw_file_token, drive_token, pdf_token},
      /*include_files_without_lens_usage_intent=*/true);

  // Assert: Modality chip, raw file, and Drive file should be in added_inputs.
  // PDF should be excluded.
  // Total added_inputs should be 3 (modality, raw, drive).
  ASSERT_EQ(added_inputs.added_inputs_size(), 3);

  std::set<std::string> vsrids;
  for (int i = 0; i < added_inputs.added_inputs_size(); ++i) {
    vsrids.insert(added_inputs.added_inputs(i).lens_file().vsrid());
  }

  EXPECT_TRUE(vsrids.contains("modality_vsrid"));

  auto* raw_file_info = controller().GetFileInfoForTesting(raw_file_token);
  EXPECT_TRUE(vsrids.contains(lens::Base64EncodeRequestId(
      raw_file_info->GetRequestIdForTesting().value())));

  auto* drive_file_info = controller().GetFileInfoForTesting(drive_token);
  EXPECT_TRUE(vsrids.contains(lens::Base64EncodeRequestId(
      drive_file_info->GetRequestIdForTesting().value())));

  // Scenario 2: Feature enabled, exclude_raw_and_drive_files is false (default).
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/true,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/std::nullopt,
      /*enable_contextual_tasks_upload_chunking=*/false);

  controller().InitializeIfNeeded();

  StartModalityChipUploadFlow(modality_token, modality_chip_props);
  WaitForClusterInfo();
  {
    context_upload_status_future_.Take();
    context_upload_status_future_.Take();
  }

  std::unique_ptr<lens::ContextualInputData> raw_file_input_data_2 =
      std::make_unique<lens::ContextualInputData>();
  raw_file_input_data_2->primary_content_type = lens::MimeType::kPdf;
  raw_file_input_data_2->mime_type_string = "application/pdf";
  raw_file_input_data_2->context_input = std::vector<lens::ContextualInput>();
  raw_file_input_data_2->context_input->push_back(
      lens::ContextualInput(std::vector<uint8_t>(), lens::MimeType::kPdf));
  controller().StartFileUploadFlow(raw_file_token,
                                   std::move(raw_file_input_data_2),
                                   /*image_options=*/std::nullopt);
  WaitForFileUpload(raw_file_token, lens::MimeType::kPdf);

  std::unique_ptr<lens::ContextualInputData> drive_input_data_2 =
      std::make_unique<lens::ContextualInputData>();
  drive_input_data_2->primary_content_type = lens::MimeType::kUnknown;
  drive_input_data_2->drive_id = "test_drive_id";
  drive_input_data_2->mime_type_string = "application/vnd.google-apps.document";
  controller().StartFileUploadFlow(drive_token, std::move(drive_input_data_2),
                                   /*image_options=*/std::nullopt);
  WaitForFileUpload(drive_token, lens::MimeType::kUnknown);

  StartPdfFileUploadFlow(pdf_token, /*file_data=*/std::vector<uint8_t>());
  WaitForFileUpload(pdf_token, lens::MimeType::kPdf);

  auto added_inputs_2 = controller().CreateAddedInputs(
      {modality_token, raw_file_token, drive_token, pdf_token},
      /*include_files_without_lens_usage_intent=*/true);

  // Assert: Only modality chip should be in added_inputs.
  ASSERT_EQ(added_inputs_2.added_inputs_size(), 1);
  EXPECT_EQ(added_inputs_2.added_inputs(0).lens_file().vsrid(),
            "modality_vsrid");
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_IncludesAddedInputs_WhenFlagDisabled) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/false);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (PDF).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Act: Create search URL.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->query_start_time = kTestQueryStartTime;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Verify AddedInputs param is present.
  std::optional<lens::AddedInputs> added_inputs =
      GetAddedInputsFromUrl(search_url);
  ASSERT_TRUE(added_inputs.has_value());
  EXPECT_EQ(added_inputs->added_inputs_size(), 1);
  EXPECT_TRUE(added_inputs->added_inputs(0).has_lens_file());
  const auto& lens_file = added_inputs->added_inputs(0).lens_file();
  EXPECT_EQ(lens_file.sticky_cluster_token(), kTestSearchSessionId);
  EXPECT_EQ(lens_file.mime_type(), "application/pdf");
  EXPECT_EQ(lens_file.vsrid(), GetEncodedRequestInfoForToken(file_token));
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_IncludesUnresolvedUrl_WhenFlagDisabled) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/false);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (URL).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kUnknown;
  input_data->parsed_url = "https://example.com";
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kUnknown);

  // Act: Create search URL.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->query_start_time = kTestQueryStartTime;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL search_url = url_future.Take();

  // Verify cinpts param.
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(search_url.spec());
  ASSERT_EQ(contextual_inputs.inputs_size(), 1);
  EXPECT_EQ(contextual_inputs.inputs(0).request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_UNRESOLVED_URL);

  // Verify AddedInputs param.
  std::optional<lens::AddedInputs> added_inputs =
      GetAddedInputsFromUrl(search_url);
  ASSERT_TRUE(added_inputs.has_value());
  EXPECT_EQ(added_inputs->added_inputs_size(), 0);
  EXPECT_EQ(added_inputs->turn_title_thumbnail_size(), 1);
  EXPECT_EQ(added_inputs->turn_title_thumbnail(0).title(),
            "https://example.com");
  EXPECT_EQ(added_inputs->turn_title_thumbnail(0).icon().type(),
            lens::AimIconType::ICON_TYPE_LINK);
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequest_IncludesAddedInputs_WhenFlagDisabled) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/false);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (PDF).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token,
                         /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Create ClientToAimRequest.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Verify AddedInputs field is present.
  const auto& payload = client_to_aim_message.submit_query().payload();
  EXPECT_TRUE(payload.has_added_inputs());
  EXPECT_EQ(payload.added_inputs().added_inputs_size(), 1);
  EXPECT_TRUE(payload.added_inputs().added_inputs(0).has_lens_file());
  const auto& lens_file = payload.added_inputs().added_inputs(0).lens_file();
  EXPECT_EQ(lens_file.sticky_cluster_token(), kTestSearchSessionId);
  EXPECT_EQ(lens_file.mime_type(), "application/pdf");
  EXPECT_EQ(lens_file.vsrid(), GetEncodedRequestInfoForToken(file_token));
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequest_IncludesUnresolvedUrl_WhenFlagDisabled) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/false,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/false);

  // Act: Start the session.
  controller().InitializeIfNeeded();

  // Act: Start the file upload flow (URL).
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kUnknown;
  input_data->parsed_url = "https://example.com";
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  WaitForClusterInfo();

  WaitForFileUpload(file_token, lens::MimeType::kUnknown);

  // Create ClientToAimRequest.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Verify lens_image_query_data.
  ASSERT_EQ(client_to_aim_message.submit_query()
                .payload()
                .lens_image_query_data_size(),
            1);
  const auto& lens_image_query_data =
      client_to_aim_message.submit_query().payload().lens_image_query_data(0);
  EXPECT_EQ(lens_image_query_data.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_UNRESOLVED_URL);

  // Verify AddedInputs param is present.
  const auto& added_inputs =
      client_to_aim_message.submit_query().payload().added_inputs();
  EXPECT_EQ(added_inputs.added_inputs_size(), 0);
  EXPECT_EQ(added_inputs.turn_title_thumbnail_size(), 1);
  EXPECT_EQ(added_inputs.turn_title_thumbnail(0).title(),
            "https://example.com");
  EXPECT_EQ(added_inputs.turn_title_thumbnail(0).icon().type(),
            lens::AimIconType::ICON_TYPE_LINK);
}

TEST_F(ComposeboxQueryControllerTest,
       CreateSearchUrl_SendsUploadType_SingleInput) {
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());
  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Set up search request.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "hello";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->search_url_type =
      ComposeboxQueryController::SearchUrlType::kAim;

  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  // Verify that cinpts is present and contains the upload type.
  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  EXPECT_EQ(contextual_inputs.inputs_size(), 1);
  EXPECT_EQ(contextual_inputs.inputs(0).upload_type(),
            lens::LensOverlayContextualInputUploadType::
                CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT);

  // Verify that vit is also present and set to pdf.
  std::string vit_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(
      aim_url, kVisualInputTypeQueryParameter, &vit_value));
  EXPECT_EQ(vit_value, "pdf");
}

TEST_F(ComposeboxQueryControllerTest,
       CreateClientToAimRequest_SendsUploadType) {
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());
  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Create ClientToAimRequest.
  auto create_client_to_aim_request_info =
      std::make_unique<CreateClientToAimRequestInfo>();
  create_client_to_aim_request_info->query_text = "test query";
  create_client_to_aim_request_info->file_tokens = {file_token};

  auto client_to_aim_message = controller().CreateClientToAimRequest(
      std::move(create_client_to_aim_request_info));

  // Verify lens_image_query_data has upload_type set.
  ASSERT_EQ(client_to_aim_message.submit_query()
                .payload()
                .lens_image_query_data_size(),
            1);
  const auto& lens_image_query_data =
      client_to_aim_message.submit_query().payload().lens_image_query_data(0);
  EXPECT_EQ(lens_image_query_data.contextual_input_upload_type(),
            lens::LensOverlayContextualInputUploadType::
                CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequest_ChunkingDisabledByDefault) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false);
  controller().InitializeIfNeeded();

  // PDF size > chunk size, but chunking is disabled.
  std::vector<uint8_t> large_pdf(
      lens::features::GetLensOverlayChunkSizeBytes() + 100, 'a');
  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, large_pdf);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Assert: Chunking wasn't used; only 1 file upload request was sent, and it
  // was the main objects request.
  EXPECT_EQ(controller().num_chunk_upload_requests_sent(), 0);
  EXPECT_EQ(controller().num_file_upload_requests_sent(), 1);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data(0)
                .content_type(),
            lens::ContentData::CONTENT_TYPE_PDF);
  EXPECT_FALSE(controller()
                   .last_sent_file_upload_request()
                   ->objects_request()
                   .payload()
                   .content()
                   .content_data(0)
                   .stored_chunk_options()
                   .read_stored_chunks());
}

TEST_F(ComposeboxQueryControllerTest, UploadPdfFileRequest_ChunkingEnabled) {
  base::HistogramTester histogram_tester;
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/true);
  controller().InitializeIfNeeded();

  // Create PDF that requires 2 chunks.
  size_t chunk_size = lens::features::GetLensOverlayChunkSizeBytes();
  std::vector<uint8_t> large_pdf(chunk_size + 100, 'a');

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, large_pdf);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Assert: Chunks were sent. Since file size is chunk_size + 100, it should be
  // split into 2 chunks.
  EXPECT_EQ(controller().num_chunk_upload_requests_sent(), 2);
  EXPECT_EQ(controller().num_file_upload_requests_sent(), 1);

  // Check chunks.
  EXPECT_EQ(controller().sent_chunk_upload_requests().size(), 2u);
  EXPECT_EQ(controller().sent_chunk_upload_requests()[0].chunk_id(), 0);
  EXPECT_EQ(controller().sent_chunk_upload_requests()[1].chunk_id(), 1);

  // Validate the final objects request references the chunks.
  EXPECT_TRUE(controller()
                  .last_sent_file_upload_request()
                  ->objects_request()
                  .payload()
                  .content()
                  .content_data(0)
                  .stored_chunk_options()
                  .read_stored_chunks());
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data(0)
                .stored_chunk_options()
                .total_stored_chunks(),
            2);
  histogram_tester.ExpectUniqueSample("ContextualTasks.UploadChunk.HttpStatus",
                                      200, 2);
  histogram_tester.ExpectUniqueSample("ContextualTasks.UploadChunk.NetError",
                                      net::OK, 2);
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequest_ChunkingEnabled_HttpError) {
  base::HistogramTester histogram_tester;
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/true);
  controller().InitializeIfNeeded();

  controller().set_next_file_upload_request_should_return_error(true);

  size_t chunk_size = lens::features::GetLensOverlayChunkSizeBytes();
  std::vector<uint8_t> large_pdf(chunk_size + 100, 'a');

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, large_pdf);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf,
                    ContextUploadStatus::kUploadFailed,
                    ContextUploadErrorType::kServerError);

  histogram_tester.ExpectUniqueSample("ContextualTasks.UploadChunk.HttpStatus",
                                      500, 1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.UploadChunk.NetError",
                                      net::OK, 1);
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequest_ChunkingEnabled_NetError) {
  base::HistogramTester histogram_tester;
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/true);
  controller().InitializeIfNeeded();

  controller().set_next_file_upload_request_should_return_error(true);
  controller().set_fake_server_response_http_status_code(-1);
  controller().set_fake_server_response_net_error_code(
      net::ERR_INTERNET_DISCONNECTED);

  size_t chunk_size = lens::features::GetLensOverlayChunkSizeBytes();
  std::vector<uint8_t> large_pdf(chunk_size + 100, 'a');

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, large_pdf);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf,
                    ContextUploadStatus::kUploadFailed,
                    ContextUploadErrorType::kServerError);

  histogram_tester.ExpectTotalCount("ContextualTasks.UploadChunk.HttpStatus",
                                    0);
  histogram_tester.ExpectUniqueSample("ContextualTasks.UploadChunk.NetError",
                                      std::abs(net::ERR_INTERNET_DISCONNECTED),
                                      1);
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequest_ChunkingEnabled_HttpErrorAndNetError) {
  base::HistogramTester histogram_tester;
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/true);
  controller().InitializeIfNeeded();

  controller().set_next_file_upload_request_should_return_error(true);
  controller().set_fake_server_response_http_status_code(502);
  controller().set_fake_server_response_net_error_code(net::ERR_FAILED);

  size_t chunk_size = lens::features::GetLensOverlayChunkSizeBytes();
  std::vector<uint8_t> large_pdf(chunk_size + 100, 'a');

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, large_pdf);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf,
                    ContextUploadStatus::kUploadFailed,
                    ContextUploadErrorType::kServerError);

  histogram_tester.ExpectUniqueSample("ContextualTasks.UploadChunk.HttpStatus",
                                      502, 1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.UploadChunk.NetError",
                                      std::abs(net::ERR_FAILED), 1);
}

TEST_F(ComposeboxQueryControllerTest, UploadPdfFileRequest_ChunkingRetry) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/true);
  controller().InitializeIfNeeded();

  size_t chunk_size = lens::features::GetLensOverlayChunkSizeBytes();
  std::vector<uint8_t> large_pdf(chunk_size + 100, 'a');

  // Set up mock responses.
  // The first time the objects request is made, we return a MISSING_CHUNKS
  // error.
  lens::LensOverlayServerResponse error_response;
  error_response.mutable_error()->set_error_type(
      lens::LensOverlayServerError_ErrorType_MISSING_CHUNKS);
  auto* missing_chunks =
      error_response.mutable_error()->mutable_missing_chunks_metadata();
  missing_chunks->set_has_chunk_metadata(true);
  missing_chunks->add_missing_chunk_ids(0);  // Only chunk 0 is missing.

  controller().set_fake_file_upload_response(error_response);

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, large_pdf);

  WaitForClusterInfo();

  int fetcher_count = 0;
  controller().AddEndpointFetcherCreatedCallback(
      base::BindLambdaForTesting([&]() {
        fetcher_count++;
        if (fetcher_count == 4) {
          lens::LensOverlayServerResponse success_response;
          success_response.mutable_objects_response();  // success
          controller().set_fake_file_upload_response(success_response);
        }
      }));

  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Assert: Chunks sent: initial 2 + retry 1 = 3.
  EXPECT_EQ(controller().num_chunk_upload_requests_sent(), 3);
  // Main objects requests sent: initial 1 + retried 1 = 2.
  EXPECT_EQ(controller().num_file_upload_requests_sent(), 2);

  // Check details.
  EXPECT_EQ(controller().sent_chunk_upload_requests().size(), 3u);
  EXPECT_EQ(controller().sent_chunk_upload_requests()[2].chunk_id(),
            0);  // Retry was chunk 0.
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequest_ChunkingRetryWithOutOfBoundsMissingChunkId) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/true);
  controller().InitializeIfNeeded();

  size_t chunk_size = lens::features::GetLensOverlayChunkSizeBytes();
  std::vector<uint8_t> large_pdf(chunk_size + 100, 'a');

  // Arrange: Respond to the objects request with a MISSING_CHUNKS error
  // containing a valid chunk ID followed by an out-of-bounds chunk ID.
  lens::LensOverlayServerResponse error_response;
  error_response.mutable_error()->set_error_type(
      lens::LensOverlayServerError_ErrorType_MISSING_CHUNKS);
  auto* missing_chunks =
      error_response.mutable_error()->mutable_missing_chunks_metadata();
  missing_chunks->set_has_chunk_metadata(true);
  missing_chunks->add_missing_chunk_ids(0);
  missing_chunks->add_missing_chunk_ids(99);
  controller().set_fake_file_upload_response(error_response);

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, large_pdf);

  WaitForClusterInfo();

  // Assert: The upload fails cleanly without UAF and without sending partial
  // retry chunk requests.
  WaitForFileUpload(file_token, lens::MimeType::kPdf,
                    ContextUploadStatus::kUploadFailed,
                    ContextUploadErrorType::kServerError);
  EXPECT_FALSE(controller().GetFileInfoForTesting(file_token));
  EXPECT_EQ(controller().num_chunk_upload_requests_sent(), 2);
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequest_ChunkingRetryWithNegativeMissingChunkId) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/true);
  controller().InitializeIfNeeded();

  size_t chunk_size = lens::features::GetLensOverlayChunkSizeBytes();
  std::vector<uint8_t> large_pdf(chunk_size + 100, 'a');

  // Arrange: Respond to the objects request with a negative missing chunk ID.
  lens::LensOverlayServerResponse error_response;
  error_response.mutable_error()->set_error_type(
      lens::LensOverlayServerError_ErrorType_MISSING_CHUNKS);
  auto* missing_chunks =
      error_response.mutable_error()->mutable_missing_chunks_metadata();
  missing_chunks->set_has_chunk_metadata(true);
  missing_chunks->add_missing_chunk_ids(-1);
  controller().set_fake_file_upload_response(error_response);

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, large_pdf);

  WaitForClusterInfo();

  // Assert: The upload fails cleanly and deletes the file without UAF.
  WaitForFileUpload(file_token, lens::MimeType::kPdf,
                    ContextUploadStatus::kUploadFailed,
                    ContextUploadErrorType::kServerError);
  EXPECT_FALSE(controller().GetFileInfoForTesting(file_token));
  EXPECT_EQ(controller().num_chunk_upload_requests_sent(), 2);
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequest_ChunkingWithObserverDeletingFileOnUploadStarted) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/true);
  controller().RemoveObserver(this);
  DeleteFileOnStatusObserver deleting_observer(
      controller(), ContextUploadStatus::kUploadStarted);
  controller().AddObserver(this);
  controller().InitializeIfNeeded();

  size_t chunk_size = lens::features::GetLensOverlayChunkSizeBytes();
  std::vector<uint8_t> large_pdf(chunk_size + 100, 'a');

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, large_pdf);

  WaitForClusterInfo();

  EXPECT_EQ(ContextUploadStatus::kProcessing,
            std::get<2>(context_upload_status_future_.Take()));
  EXPECT_EQ(ContextUploadStatus::kProcessingSuggestSignalsReady,
            std::get<2>(context_upload_status_future_.Take()));
  EXPECT_EQ(ContextUploadStatus::kUploadStarted,
            std::get<2>(context_upload_status_future_.Take()));

  EXPECT_EQ(1, deleting_observer.num_deleted_files());
  EXPECT_FALSE(controller().GetFileInfoForTesting(file_token));

  // Ensure the second chunk's posted callbacks and responses handle the
  // destroyed FileInfo and LensUploadChunker cleanly without UAF.
  task_environment().RunUntilIdle();
  EXPECT_TRUE(context_upload_status_future_.IsEmpty());
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequest_ChunkingWithSyncDeleteDuringOnChunksCompressed) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/true);
  controller().InitializeIfNeeded();
  controller().TriggerFetchClusterInfo();
  WaitForClusterInfo();

  size_t chunk_size = lens::features::GetLensOverlayChunkSizeBytes();
  std::vector<uint8_t> large_pdf(chunk_size + 100, 'a');
  const base::UnguessableToken file_token = base::UnguessableToken::Create();

  // Delete the file synchronously when the first chunk's EndpointFetcher is
  // created inside `LensUploadChunker::OnChunksCompressed()`, exercising its
  // `weak_this` loop guard from the controller side.
  bool deleted_on_first_chunk = false;
  controller().AddEndpointFetcherCreatedCallback(
      base::BindLambdaForTesting([&]() {
        if (!deleted_on_first_chunk &&
            controller().num_chunk_upload_requests_sent() == 1) {
          deleted_on_first_chunk = controller().DeleteFile(file_token);
        }
      }));

  StartPdfFileUploadFlow(file_token, large_pdf);
  task_environment().RunUntilIdle();

  EXPECT_TRUE(deleted_on_first_chunk);
  EXPECT_FALSE(controller().GetFileInfoForTesting(file_token));
  EXPECT_EQ(1, controller().num_chunk_upload_requests_sent());
  EXPECT_EQ(0, controller().num_file_upload_requests_sent());
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequest_ChunkingEnabled_RawFileMediaTypes) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/true,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/true);
  controller().InitializeIfNeeded();

  size_t chunk_size = lens::features::GetLensOverlayChunkSizeBytes();
  std::vector<uint8_t> large_pdf(chunk_size + 100, 'a');

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfRawFileUploadFlow(file_token, large_pdf);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kUnknown);

  // Assert: Chunked upload was still used because we correctly recognized
  // "application/pdf" mime type string.
  EXPECT_EQ(controller().num_chunk_upload_requests_sent(), 2);
  EXPECT_EQ(controller().num_file_upload_requests_sent(), 1);

  // Validate the final objects request references the chunks.
  EXPECT_TRUE(controller()
                  .last_sent_file_upload_request()
                  ->objects_request()
                  .payload()
                  .content()
                  .content_data(0)
                  .stored_chunk_options()
                  .read_stored_chunks());
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data(0)
                .stored_chunk_options()
                .total_stored_chunks(),
            2);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data(0)
                .content_type(),
            lens::ContentData::CONTENT_TYPE_PDF);
}

#if !BUILDFLAG(IS_IOS)
TEST_F(ComposeboxQueryControllerTest,
       UploadPdfFileRequest_ChunkingEnabled_WithViewport) {
  identity_test_env()->MakePrimaryAccountAvailable(
      kTestUser, signin::ConsentLevel::kSignin);
  identity_test_env()->SetAutomaticIssueOfAccessTokens(true);

  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/true);
  controller().InitializeIfNeeded();

  size_t chunk_size = lens::features::GetLensOverlayChunkSizeBytes();
  std::vector<uint8_t> large_pdf(chunk_size + 100, 'a');

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  auto input_data = std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->page_url = GURL("https://www.test.com");
  input_data->page_title = "Test Page";
  input_data->pdf_current_page = 1;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(
      lens::ContextualInput(large_pdf, lens::MimeType::kPdf));

  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);
  input_data->viewport_screenshot = bitmap;
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // Both the 2 PDF chunks AND both ObjectsRequests (viewport + final PDF
  // payload) must have completed before kUploadSuccessful was emitted.
  EXPECT_EQ(controller().num_chunk_upload_requests_sent(), 2);
  EXPECT_EQ(controller().num_file_upload_requests_sent(), 2);

  std::optional<lens::LensOverlayServerRequest> file_upload_request;
  std::optional<lens::LensOverlayServerRequest> viewport_upload_request;
  if (controller()
          .recent_sent_upload_request(0)
          ->objects_request()
          .has_image_data()) {
    viewport_upload_request = controller().recent_sent_upload_request(0);
    file_upload_request = controller().recent_sent_upload_request(1);
  } else {
    file_upload_request = controller().recent_sent_upload_request(0);
    viewport_upload_request = controller().recent_sent_upload_request(1);
  }

  ASSERT_TRUE(viewport_upload_request.has_value());
  ASSERT_TRUE(file_upload_request.has_value());
  EXPECT_TRUE(viewport_upload_request->objects_request().has_image_data());
  EXPECT_NE(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .uuid(),
            viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .uuid());
  EXPECT_EQ(file_upload_request->objects_request()
                .request_context()
                .request_id()
                .context_id(),
            viewport_upload_request->objects_request()
                .request_context()
                .request_id()
                .context_id());
  EXPECT_TRUE(file_upload_request->objects_request()
                  .payload()
                  .content()
                  .content_data(0)
                  .stored_chunk_options()
                  .read_stored_chunks());
  EXPECT_EQ(file_upload_request->objects_request()
                .payload()
                .content()
                .content_data(0)
                .stored_chunk_options()
                .total_stored_chunks(),
            2);

  // Call CreateSearchUrl and verify cinpts decodes to 2 inputs with different
  // UUIDs and the same context_id.
  std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info =
      std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->query_text = "chunked test";
  search_url_request_info->query_start_time = kTestQueryStartTime;
  search_url_request_info->file_tokens.push_back(file_token);
  base::test::TestFuture<GURL> url_future;
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  GURL aim_url = url_future.Take();

  lens::LensOverlayContextualInputs contextual_inputs =
      GetContextualInputsFromUrl(aim_url.spec());
  ASSERT_EQ(contextual_inputs.inputs_size(), 2);

  bool viewport_is_first = contextual_inputs.inputs(0).is_viewport_image();
  const auto& viewport_input =
      contextual_inputs.inputs(viewport_is_first ? 0 : 1);
  const auto& pdf_input = contextual_inputs.inputs(viewport_is_first ? 1 : 0);

  EXPECT_TRUE(viewport_input.is_viewport_image());
  EXPECT_EQ(viewport_input.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);

  EXPECT_FALSE(pdf_input.is_viewport_image());
  EXPECT_EQ(pdf_input.request_id().media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_PDF);

  EXPECT_NE(viewport_input.request_id().uuid(), pdf_input.request_id().uuid());
  EXPECT_EQ(viewport_input.request_id().context_id(),
            pdf_input.request_id().context_id());
}

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfWithViewport_DeletesFileDuringHeadersReadyLoop) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/false,
      /*enable_only_send_aai_for_modality_chips=*/true,
      /*exclude_raw_and_drive_files=*/true,
      /*enable_contextual_tasks_upload_chunking=*/true);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      lens::features::kLensComposeboxIdentityDelegation);
  bool defer_auth_headers = false;
  std::vector<base::OnceCallback<void(std::vector<std::string>)>>
      pending_auth_callbacks;
  controller().set_get_auth_headers_callback_for_testing(
      base::BindLambdaForTesting(
          [&](std::optional<size_t> auth_user_index,
              base::OnceCallback<void(std::vector<std::string>)> callback) {
            if (defer_auth_headers) {
              pending_auth_callbacks.push_back(std::move(callback));
            } else {
              std::move(callback).Run({"Authorization", "SAPISIDHASH 123"});
            }
          }));
  controller().InitializeIfNeeded();
  controller().TriggerFetchClusterInfo();
  WaitForClusterInfo();
  defer_auth_headers = true;

  size_t chunk_size = lens::features::GetLensOverlayChunkSizeBytes();
  std::vector<uint8_t> large_pdf(chunk_size + 100, 'a');

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  auto input_data = std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->page_url = GURL("https://www.test.com");
  input_data->page_title = "Test Page";
  input_data->pdf_current_page = 1;
  input_data->context_input = std::vector<lens::ContextualInput>{
      lens::ContextualInput(large_pdf, lens::MimeType::kPdf)};

  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);
  input_data->viewport_screenshot = bitmap;
  lens::ImageEncodingOptions image_options{.max_size = 1000000,
                                           .max_height = 1000,
                                           .max_width = 1000,
                                           .compression_quality = 30};

  // Start upload while auth headers are held so `upload_requests_[0]`
  // (viewport) is ready and `is_chunked_upload` is true before
  // `OnUploadRequestHeadersReady()` runs.
  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   image_options);
  task_environment().RunUntilIdle();

  // Also attach a non-chunked multi-request upload (viewport + small PDF) so
  // `upload_requests_.size() == 2` when `OnUploadRequestHeadersReady()` loops.
  const base::UnguessableToken multi_req_token =
      base::UnguessableToken::Create();
  auto multi_req_input = std::make_unique<lens::ContextualInputData>();
  multi_req_input->primary_content_type = lens::MimeType::kPdf;
  multi_req_input->page_url = GURL("https://www.test.com/small");
  multi_req_input->page_title = "Small PDF";
  multi_req_input->pdf_current_page = 1;
  multi_req_input->context_input = std::vector<lens::ContextualInput>{
      lens::ContextualInput({1, 2, 3, 4}, lens::MimeType::kPdf)};
  multi_req_input->viewport_screenshot = bitmap;
  controller().StartFileUploadFlow(multi_req_token, std::move(multi_req_input),
                                   image_options);
  task_environment().RunUntilIdle();

  ASSERT_EQ(2u, pending_auth_callbacks.size());

  bool deleted_chunked_in_loop = false;
  bool deleted_multi_req_in_loop = false;
  controller().AddEndpointFetcherCreatedCallback(
      base::BindLambdaForTesting([&]() {
        if (!deleted_chunked_in_loop &&
            controller().GetFileInfoForTesting(file_token)) {
          deleted_chunked_in_loop = controller().DeleteFile(file_token);
        } else if (!deleted_multi_req_in_loop &&
                   controller().GetFileInfoForTesting(multi_req_token)) {
          deleted_multi_req_in_loop = controller().DeleteFile(multi_req_token);
        }
      }));

  // Deliver auth headers for both files, triggering
  // `OnUploadRequestHeadersReady()` and deleting each file synchronously on
  // request 0.
  std::move(pending_auth_callbacks[0])
      .Run({"Authorization", "SAPISIDHASH 123"});
  std::move(pending_auth_callbacks[1])
      .Run({"Authorization", "SAPISIDHASH 123"});
  task_environment().RunUntilIdle();

  EXPECT_TRUE(deleted_chunked_in_loop);
  EXPECT_TRUE(deleted_multi_req_in_loop);
  EXPECT_FALSE(controller().GetFileInfoForTesting(file_token));
  EXPECT_FALSE(controller().GetFileInfoForTesting(multi_req_token));
  // Neither the chunker for `file_token` nor the second upload request for
  // `multi_req_token` should have been sent after synchronous deletion on
  // request 0.
  EXPECT_EQ(0, controller().num_chunk_upload_requests_sent());
  EXPECT_EQ(2, controller().num_file_upload_requests_sent());
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_F(ComposeboxQueryControllerTest,
       UploadPdfRawFileRequest_CompressesPdfAndSetsContentType) {
  CreateController(
      /*send_lns_surface=*/false,
      /*suppress_lns_surface_param_if_no_image=*/true,
      /*enable_viewport_images=*/true,
      /*use_separate_request_ids_for_viewport_images=*/true,
      /*enable_cluster_info_ttl=*/false,
      /*prioritize_suggestions_for_the_first_attached_document=*/false,
      /*attach_page_title_and_url_to_suggest_requests=*/false,
      /*enable_send_vit_for_single_context_next_queries=*/true,
      /*enable_send_raw_file_media_types=*/true,
      /*enable_only_send_aai_for_modality_chips=*/false);
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::vector<uint8_t> pdf_bytes = {1, 2, 3, 4, 5};
  StartPdfRawFileUploadFlow(file_token, pdf_bytes);

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kUnknown);

  // Validate the file upload request payload has CONTENT_TYPE_PDF and ZSTD
  // compression.
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data(0)
                .content_type(),
            lens::ContentData::CONTENT_TYPE_PDF);
  EXPECT_EQ(controller()
                .last_sent_file_upload_request()
                ->objects_request()
                .payload()
                .content()
                .content_data(0)
                .compression_type(),
            kExpectedPdfCompressionType);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ComposeboxQueryControllerTest,
       IdentityDelegationUsesAuthUserIndexWhenSet) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      lens::features::kLensComposeboxIdentityDelegation);

  controller().SetAuthUserIndex(2);

  std::optional<size_t> received_auth_user_index;
  controller().set_get_auth_headers_callback_for_testing(
      base::BindLambdaForTesting(
          [&](std::optional<size_t> auth_user_index,
              base::OnceCallback<void(std::vector<std::string>)> callback) {
            received_auth_user_index = auth_user_index;
            std::move(callback).Run({"Authorization: SAPISIDHASH 123"});
          }));

  controller().TriggerFetchClusterInfo();
  WaitForClusterInfo();

  EXPECT_EQ(received_auth_user_index, std::make_optional<size_t>(2));
}

TEST_F(ComposeboxQueryControllerTest,
       FileUploadUsesAuthUserIndexForIdentityDelegation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      lens::features::kLensComposeboxIdentityDelegation);

  controller().SetAuthUserIndex(3);

  lens::LensOverlayServerResponse fake_upload_response;
  fake_upload_response.mutable_objects_response()
      ->mutable_text()
      ->set_content_language("en");
  controller().set_fake_file_upload_response(fake_upload_response);

  std::vector<std::optional<size_t>> received_indices;
  controller().set_get_auth_headers_callback_for_testing(
      base::BindLambdaForTesting(
          [&](std::optional<size_t> auth_user_index,
              base::OnceCallback<void(std::vector<std::string>)> callback) {
            received_indices.push_back(auth_user_index);
            std::move(callback).Run({"Authorization: SAPISIDHASH 456"});
          }));

  controller().TriggerFetchClusterInfo();
  WaitForClusterInfo();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  EXPECT_GE(received_indices.size(), 2u);
  for (const auto& idx : received_indices) {
    EXPECT_EQ(idx, std::make_optional<size_t>(3));
  }

  const auto* file_info = controller().GetFileInfoForTesting(file_token);
  ASSERT_TRUE(file_info);
  ASSERT_EQ(file_info->response_bodies.size(), 1u);
  lens::LensOverlayServerResponse parsed_response;
  EXPECT_TRUE(parsed_response.ParseFromString(file_info->response_bodies[0]));
  EXPECT_EQ(parsed_response.objects_response().text().content_language(), "en");
}

TEST_F(ComposeboxQueryControllerTest, ClusterInfoMetricsRecordedOnSuccess) {
  base::HistogramTester histogram_tester;
  controller().TriggerFetchClusterInfo();
  WaitForClusterInfo();

  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ClusterInfo.Status",
      ComposeboxQueryController::ClusterInfoStatus::kSuccess, 1);
  histogram_tester.ExpectTotalCount("Lens.Composebox.ClusterInfo.ResponseTime",
                                    1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.ClusterInfo.HttpStatus",
                                      200, 1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.ClusterInfo.NetError",
                                      net::OK, 1);
}

TEST_F(ComposeboxQueryControllerTest, ClusterInfoMetricsRecordedOnHttpError) {
  base::HistogramTester histogram_tester;
  controller().set_next_cluster_info_request_should_return_error(true);
  controller().TriggerFetchClusterInfo();
  WaitForClusterInfo(
      /*expected_state=*/QueryControllerState::kClusterInfoInvalid);

  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ClusterInfo.Status",
      ComposeboxQueryController::ClusterInfoStatus::kHttpError, 1);
  histogram_tester.ExpectTotalCount("Lens.Composebox.ClusterInfo.ResponseTime",
                                    1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.ClusterInfo.HttpStatus",
                                      500, 1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.ClusterInfo.NetError",
                                      net::OK, 1);
}

TEST_F(ComposeboxQueryControllerTest, ClusterInfoMetricsRecordedOnNetError) {
  base::HistogramTester histogram_tester;
  controller().set_next_cluster_info_request_should_return_error(true);
  controller().set_fake_server_response_http_status_code(-1);
  controller().set_fake_server_response_net_error_code(
      net::ERR_INTERNET_DISCONNECTED);
  controller().TriggerFetchClusterInfo();
  WaitForClusterInfo(
      /*expected_state=*/QueryControllerState::kClusterInfoInvalid);

  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ClusterInfo.Status",
      ComposeboxQueryController::ClusterInfoStatus::kHttpError, 1);
  histogram_tester.ExpectTotalCount("Lens.Composebox.ClusterInfo.ResponseTime",
                                    1);
  histogram_tester.ExpectTotalCount("ContextualTasks.ClusterInfo.HttpStatus",
                                    0);
  histogram_tester.ExpectUniqueSample("ContextualTasks.ClusterInfo.NetError",
                                      std::abs(net::ERR_INTERNET_DISCONNECTED),
                                      1);
}

TEST_F(ComposeboxQueryControllerTest,
       ClusterInfoMetricsRecordedOnHttpErrorAndNetError) {
  base::HistogramTester histogram_tester;
  controller().set_next_cluster_info_request_should_return_error(true);
  controller().set_fake_server_response_http_status_code(502);
  controller().set_fake_server_response_net_error_code(net::ERR_FAILED);
  controller().TriggerFetchClusterInfo();
  WaitForClusterInfo(
      /*expected_state=*/QueryControllerState::kClusterInfoInvalid);

  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ClusterInfo.Status",
      ComposeboxQueryController::ClusterInfoStatus::kHttpError, 1);
  histogram_tester.ExpectTotalCount("Lens.Composebox.ClusterInfo.ResponseTime",
                                    1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.ClusterInfo.HttpStatus",
                                      502, 1);
  histogram_tester.ExpectUniqueSample("ContextualTasks.ClusterInfo.NetError",
                                      std::abs(net::ERR_FAILED), 1);
}

TEST_F(ComposeboxQueryControllerTest,
       ClusterInfoMetricsRecordedOnBackgrounded) {
  base::HistogramTester histogram_tester;
  controller().SetIsBackgrounded(true);
  controller().TriggerFetchClusterInfo();

  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ClusterInfo.Status",
      ComposeboxQueryController::ClusterInfoStatus::kBackgrounded, 1);
  histogram_tester.ExpectTotalCount("Lens.Composebox.ClusterInfo.ResponseTime",
                                    0);
}

TEST_F(ComposeboxQueryControllerTest,
       SearchUrlMetricsRecordedForAttachedAndIncludedFiles) {
  base::HistogramTester histogram_tester;
  controller().TriggerFetchClusterInfo();
  WaitForClusterInfo();

  const base::UnguessableToken file_token =
      UploadSimpleTestAttachment(lens::MimeType::kPdf);

  base::test::TestFuture<GURL> url_future;
  auto search_url_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->query_text = "test query";
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  EXPECT_TRUE(url_future.Wait());

  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.SearchUrl.HasClusterInfo", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.SearchUrl.ContextFilesAttached", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.SearchUrl.ContextFilesValidatedAndIncluded", 1, 1);
}

TEST_F(ComposeboxQueryControllerTest,
       SearchUrlMetricsRecordedWhenClusterInfoMissing) {
  base::HistogramTester histogram_tester;

  const base::UnguessableToken file_token =
      UploadSimpleTestAttachment(lens::MimeType::kPdf);
  controller().ClearClusterInfo();

  base::test::TestFuture<GURL> url_future;
  auto search_url_request_info = std::make_unique<CreateSearchUrlRequestInfo>();
  search_url_request_info->file_tokens.push_back(file_token);
  search_url_request_info->query_text = "test query";
  controller().CreateSearchUrl(std::move(search_url_request_info),
                               url_future.GetCallback());
  EXPECT_TRUE(url_future.Wait());

  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.SearchUrl.HasClusterInfo", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.SearchUrl.ContextFilesAttached", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.SearchUrl.ContextFilesValidatedAndIncluded", 0, 1);
}

TEST_F(ComposeboxQueryControllerTest, ContextUploadTerminalStatus_Success) {
  base::HistogramTester histogram_tester;
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  controller().ClearFiles();

  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ContextUpload.TerminalStatus",
      ComposeboxQueryController::ContextUploadTerminalStatus::kSuccess, 1);
}

TEST_F(ComposeboxQueryControllerTest, ContextUploadTerminalStatus_HttpError) {
  base::HistogramTester histogram_tester;
  controller().InitializeIfNeeded();

  controller().set_next_file_upload_request_should_return_error(true);

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf,
                    contextual_search::ContextUploadStatus::kUploadFailed,
                    contextual_search::ContextUploadErrorType::kServerError);

  controller().ClearFiles();

  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ContextUpload.TerminalStatus",
      ComposeboxQueryController::ContextUploadTerminalStatus::kHttpError, 1);
}

TEST_F(ComposeboxQueryControllerTest, ContextUploadTerminalStatus_Cancelled) {
  base::HistogramTester histogram_tester;
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());

  EXPECT_TRUE(controller().DeleteFile(file_token));

  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ContextUpload.TerminalStatus",
      ComposeboxQueryController::ContextUploadTerminalStatus::kCancelled, 1);
}

TEST_F(ComposeboxQueryControllerTest,
       ContextUploadTerminalStatus_InFlightAtTeardown) {
  base::HistogramTester histogram_tester;
  controller().InitializeIfNeeded();

  controller().set_disable_file_upload_response(true);

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();

  // Consume processing, suggest signals ready, and upload started status
  // events.
  auto status1 = context_upload_status_future_.Take();
  EXPECT_EQ(std::get<2>(status1),
            contextual_search::ContextUploadStatus::kProcessing);
  auto status2 = context_upload_status_future_.Take();
  EXPECT_EQ(
      std::get<2>(status2),
      contextual_search::ContextUploadStatus::kProcessingSuggestSignalsReady);
  auto status3 = context_upload_status_future_.Take();
  EXPECT_EQ(std::get<2>(status3),
            contextual_search::ContextUploadStatus::kUploadStarted);

  // Destroy the controller while the upload request is in-flight.
  ResetController();

  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ContextUpload.TerminalStatus",
      ComposeboxQueryController::ContextUploadTerminalStatus::
          kInFlightAtTeardown,
      1);
}

TEST_F(ComposeboxQueryControllerTest, ContextUploadTerminalStatus_NeverIssued) {
  base::HistogramTester histogram_tester;
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  std::unique_ptr<lens::ContextualInputData> input_data =
      std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kPdf;
  input_data->is_page_context_eligible = false;

  controller().StartFileUploadFlow(file_token, std::move(input_data),
                                   /*image_options=*/std::nullopt);

  auto status1 = context_upload_status_future_.Take();
  EXPECT_EQ(std::get<2>(status1),
            contextual_search::ContextUploadStatus::kProcessing);
  auto status2 = context_upload_status_future_.Take();
  EXPECT_EQ(std::get<2>(status2),
            contextual_search::ContextUploadStatus::kValidationFailed);

  // Destroy the controller.
  ResetController();

  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ContextUpload.TerminalStatus",
      ComposeboxQueryController::ContextUploadTerminalStatus::kNeverIssued, 1);
}

TEST_F(ComposeboxQueryControllerTest,
       ContextUploadTerminalStatus_ResponseAfterFileInfoDestroyed) {
  base::HistogramTester histogram_tester;
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  // Call HandleUploadResponse for a non-existent / destroyed file token.
  controller().HandleUploadResponse(
      file_token, /*request_index=*/0,
      std::make_unique<endpoint_fetcher::EndpointResponse>());

  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ContextUpload.TerminalStatus",
      ComposeboxQueryController::ContextUploadTerminalStatus::
          kResponseAfterFileInfoDestroyed,
      1);
}

TEST_F(ComposeboxQueryControllerTest,
       NonGoogleChromeApiKey_SkipsClusterInfoAndFailsUploads) {
  controller().set_is_google_chrome_api_key_used(false);

  // Act: Attempt to initialize and trigger cluster info fetch.
  controller().InitializeIfNeeded();
  controller().TriggerFetchClusterInfo();

  // Assert: No cluster info request should be sent and state remains kOff.
  EXPECT_EQ(controller().num_cluster_info_fetch_requests_sent(), 0);
  EXPECT_EQ(controller().query_controller_state(), QueryControllerState::kOff);

  // Act: Attempt to upload a PDF file.
  const base::UnguessableToken pdf_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(pdf_token, /*file_data=*/std::vector<uint8_t>());

  // Assert: The file upload fails immediately without sending any network
  // requests.
  WaitForFileUpload(
      pdf_token, lens::MimeType::kPdf,
      /*expected_status=*/ContextUploadStatus::kUploadFailed,
      /*expected_error_type=*/ContextUploadErrorType::kServerError,
      /*expect_suggest_signals_ready=*/false,
      /*expect_upload_started=*/false);
  EXPECT_EQ(controller().num_cluster_info_fetch_requests_sent(), 0);
  EXPECT_EQ(controller().num_file_upload_requests_sent(), 0);
  EXPECT_FALSE(controller().is_any_context_uploading());

  // Act: Attempt to upload a modality chip.
  const base::UnguessableToken chip_token = base::UnguessableToken::Create();
  lens::ModalityChipProps modality_chip_props;
  StartModalityChipUploadFlow(chip_token, modality_chip_props);

  // Assert: The modality chip also fails immediately instead of hanging in
  // kProcessing.
  WaitForFileUpload(
      chip_token, lens::MimeType::kUnknown,
      /*expected_status=*/ContextUploadStatus::kUploadFailed,
      /*expected_error_type=*/ContextUploadErrorType::kServerError,
      /*expect_suggest_signals_ready=*/false,
      /*expect_upload_started=*/false);
  EXPECT_FALSE(controller().is_any_context_uploading());
}

TEST_F(ComposeboxQueryControllerTest,
       ClusterInfoRetriesWithoutAuthorizationOn401) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      lens::features::kLensComposeboxIdentityDelegation);
  base::HistogramTester histogram_tester;

  controller().set_reject_requests_with_auth_header_with_401(true);
  controller().set_get_auth_headers_callback_for_testing(
      base::BindLambdaForTesting(
          [](std::optional<size_t> auth_user_index,
             base::OnceCallback<void(std::vector<std::string>)> callback) {
            std::move(callback).Run({"Origin", "https://www.google.com",
                                     "Authorization", "SAPISIDHASH 123_fake",
                                     "X-Goog-AuthUser", "0"});
          }));

  controller().TriggerFetchClusterInfo();
  WaitForClusterInfo(
      /*expected_state=*/QueryControllerState::kClusterInfoReceived,
      /*fetch_request_count=*/2);

  ASSERT_EQ(controller().sent_request_headers_history().size(), 2u);
  EXPECT_THAT(controller().sent_request_headers_history()[0],
              testing::Contains("Authorization"));
  EXPECT_THAT(controller().sent_request_headers_history()[1],
              testing::Not(testing::Contains("Authorization")));
  EXPECT_THAT(controller().sent_request_headers_history()[1],
              testing::Contains("Origin"));
  // Content-Type should not be duplicated on the retry request.
  EXPECT_EQ(std::ranges::count(controller().sent_request_headers_history()[1],
                               "Content-Type"),
            1);

  histogram_tester.ExpectUniqueSample(
      "Lens.IdentityDelegation.RetriedWithoutAuthOn401",
      lens::LensIdentityDelegationRetryRequestType::kComposeboxClusterInfo, 1);
  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ClusterInfo.Status",
      ComposeboxQueryController::ClusterInfoStatus::kSuccess, 1);
  histogram_tester.ExpectTotalCount("Lens.Composebox.ClusterInfo.ResponseTime",
                                    1);
}

TEST_F(ComposeboxQueryControllerTest,
       ClusterInfoDoesNotRetryMoreThanOnceOnPersistent401) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      lens::features::kLensComposeboxIdentityDelegation);
  base::HistogramTester histogram_tester;

  controller().set_all_cluster_info_requests_should_return_unauthorized(true);
  controller().set_get_auth_headers_callback_for_testing(
      base::BindLambdaForTesting(
          [](std::optional<size_t> auth_user_index,
             base::OnceCallback<void(std::vector<std::string>)> callback) {
            std::move(callback).Run({"Origin", "https://www.google.com",
                                     "Authorization", "SAPISIDHASH 123_fake",
                                     "X-Goog-AuthUser", "0"});
          }));

  controller().TriggerFetchClusterInfo();
  WaitForClusterInfo(
      /*expected_state=*/QueryControllerState::kClusterInfoInvalid,
      /*fetch_request_count=*/2);

  ASSERT_EQ(controller().sent_request_headers_history().size(), 2u);
  EXPECT_THAT(controller().sent_request_headers_history()[0],
              testing::Contains("Authorization"));
  EXPECT_THAT(controller().sent_request_headers_history()[1],
              testing::Not(testing::Contains("Authorization")));

  histogram_tester.ExpectUniqueSample(
      "Lens.IdentityDelegation.RetriedWithoutAuthOn401",
      lens::LensIdentityDelegationRetryRequestType::kComposeboxClusterInfo, 1);
  histogram_tester.ExpectUniqueSample(
      "Lens.Composebox.ClusterInfo.Status",
      ComposeboxQueryController::ClusterInfoStatus::kHttpError, 1);
}

TEST_F(ComposeboxQueryControllerTest,
       FileUploadRetriesWithoutAuthorizationOn401) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      lens::features::kLensComposeboxIdentityDelegation);
  base::HistogramTester histogram_tester;

  controller().set_reject_requests_with_auth_header_with_401(true);
  controller().set_get_auth_headers_callback_for_testing(
      base::BindLambdaForTesting(
          [](std::optional<size_t> auth_user_index,
             base::OnceCallback<void(std::vector<std::string>)> callback) {
            std::move(callback).Run({"Origin", "https://www.google.com",
                                     "Authorization", "SAPISIDHASH 456_fake",
                                     "X-Goog-AuthUser", "0"});
          }));

  controller().TriggerFetchClusterInfo();
  WaitForClusterInfo(
      /*expected_state=*/QueryControllerState::kClusterInfoReceived,
      /*fetch_request_count=*/2);

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  // 2 cluster info requests + 2 file upload requests (initial 401 + retry 200).
  EXPECT_EQ(controller().num_file_upload_requests_sent(), 2);
  ASSERT_EQ(controller().sent_request_headers_history().size(), 4u);
  EXPECT_THAT(controller().sent_request_headers_history()[2],
              testing::Contains("Authorization"));
  EXPECT_THAT(controller().sent_request_headers_history()[3],
              testing::Not(testing::Contains("Authorization")));
  EXPECT_THAT(controller().sent_request_headers_history()[3],
              testing::Contains("Origin"));

  histogram_tester.ExpectBucketCount(
      "Lens.IdentityDelegation.RetriedWithoutAuthOn401",
      lens::LensIdentityDelegationRetryRequestType::kComposeboxClusterInfo, 1);
  histogram_tester.ExpectBucketCount(
      "Lens.IdentityDelegation.RetriedWithoutAuthOn401",
      lens::LensIdentityDelegationRetryRequestType::kComposeboxFetchRequest, 1);
}

TEST_F(ComposeboxQueryControllerTest, MarkFileSuperceded) {
  controller().InitializeIfNeeded();

  const base::UnguessableToken file_token = base::UnguessableToken::Create();
  StartPdfFileUploadFlow(file_token, /*file_data=*/std::vector<uint8_t>());

  WaitForClusterInfo();
  WaitForFileUpload(file_token, lens::MimeType::kPdf);

  const auto* initial_file_info = controller().GetFileInfo(file_token);
  ASSERT_NE(initial_file_info, nullptr);
  EXPECT_FALSE(initial_file_info->is_superceded);

  const auto* superceded_file_info =
      controller().MarkFileSuperceded(file_token);
  ASSERT_EQ(superceded_file_info, initial_file_info);
  EXPECT_TRUE(superceded_file_info->is_superceded);
  EXPECT_TRUE(controller().GetFileInfo(file_token)->is_superceded);

  EXPECT_EQ(controller().MarkFileSuperceded(base::UnguessableToken::Create()),
            nullptr);
}

}  // namespace contextual_search

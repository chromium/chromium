// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CONTEXTUAL_SEARCH_INTERNAL_COMPOSEBOX_QUERY_CONTROLLER_H_
#define COMPONENTS_CONTEXTUAL_SEARCH_INTERNAL_COMPOSEBOX_QUERY_CONTROLLER_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_IOS)
#include "base/ios/scoped_critical_action.h"
#endif

#include "base/auto_reset.h"
#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/time/time.h"
#include "components/contextual_search/contextual_search_context_controller.h"
#include "components/endpoint_fetcher/endpoint_fetcher.h"
#include "components/lens/lens_overlay_request_id_generator.h"
#include "components/lens/lens_upload_chunker.h"
#include "components/lens/proto/server/lens_overlay_response.pb.h"
#include "net/base/backoff_entry.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/lens_server_proto/lens_overlay_cluster_info.pb.h"
#include "third_party/lens_server_proto/lens_overlay_request_id.pb.h"
#include "third_party/lens_server_proto/lens_overlay_server.pb.h"

namespace base {
class TaskRunner;
}  // namespace base

class TemplateURLService;

namespace lens {
enum class RequestIdUpdateMode;
class AddedInputs;
class ClientToAimMessage;
class ImageData;
class LensOverlayClientContext;
}  // namespace lens

namespace signin {
class IdentityManager;
class PrimaryAccountAccessTokenFetcher;
}  // namespace signin

namespace variations {
class VariationsClient;
}

namespace version_info {
enum class Channel;
}  // namespace version_info

class SkBitmap;

// Callback type alias for the file upload request body proto created.
using RequestBodyProtoCreatedCallback = base::OnceCallback<void(
    lens::LensOverlayServerRequest,
    std::optional<contextual_search::ContextUploadErrorType>)>;

// Callback type alias for the interaction request body proto created.
using InteractionRequestBodyProtoCreatedCallback =
    base::OnceCallback<void(lens::LensOverlayServerRequest)>;

namespace contextual_search {
class ComposeboxQueryControllerTest;
}  // namespace contextual_search

// TODO(crbug.com/449970296): Rename this class.
class ComposeboxQueryController
    : public contextual_search::ContextualSearchContextController {
 public:
  // LINT.IfChange(ComposeboxImageUploadType)
  enum class UploadImageType {
    kViewport = 0,
    kFile = 1,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/lens/histograms.xml:ComposeboxImageUploadType)

  // LINT.IfChange(LensComposeboxClusterInfoStatus)
  enum class ClusterInfoStatus {
    kSuccess = 0,
    kHttpError = 1,
    kProtoParseError = 2,
    kBackgrounded = 3,
    kMaxRetriesReached = 4,
    kMaxValue = kMaxRetriesReached,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/lens/enums.xml:LensComposeboxClusterInfoStatus)

  // LINT.IfChange(ContextUploadTerminalStatus)
  enum class ContextUploadTerminalStatus {
    kSuccess = 0,
    kHttpError = 1,
    kNeverIssued = 2,
    kResponseAfterFileInfoDestroyed = 3,
    kPendingChunkerRetry = 4,
    kInFlightAtTeardown = 5,
    kCancelled = 6,
    kMaxValue = kCancelled,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/lens/enums.xml:ContextUploadTerminalStatus)

  using GetAuthHeadersCallback = base::RepeatingCallback<void(
      std::optional<size_t>,
      base::OnceCallback<void(std::vector<std::string>)>)>;

  ComposeboxQueryController(
      signin::IdentityManager* identity_manager,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      version_info::Channel channel,
      std::string locale,
      TemplateURLService* template_url_service,
      variations::VariationsClient* variations_client,
      std::unique_ptr<
          contextual_search::ContextualSearchContextController::ConfigParams>
          config_params,
      GetAuthHeadersCallback get_auth_headers_callback);
  ~ComposeboxQueryController() override;

  // ContextualSearchContextController:
  void InitializeIfNeeded() override;
  void TriggerFetchClusterInfo() override;
  void SetIsBackgrounded(bool backgrounded) override;
  void CreateSearchUrl(
      std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info,
      base::OnceCallback<void(GURL)> callback) override;
  lens::ClientToAimMessage CreateClientToAimRequest(
      std::unique_ptr<CreateClientToAimRequestInfo>
          create_client_to_aim_request_info) override;
  void AddObserver(ContextUploadStatusObserver* obs) override;
  void RemoveObserver(ContextUploadStatusObserver* obs) override;
  void StartFileUploadFlow(
      const base::UnguessableToken& file_token,
      std::unique_ptr<lens::ContextualInputData> contextual_input_data,
      std::optional<lens::ImageEncodingOptions> image_options) override;
  bool DeleteFile(const base::UnguessableToken& file_token) override;
  void ClearFiles() override;
  std::unique_ptr<lens::proto::LensOverlaySuggestInputs> CreateSuggestInputs(
      const std::vector<base::UnguessableToken>& attached_context_tokens)
      override;
  const contextual_search::FileInfo* GetFileInfo(
      const base::UnguessableToken& file_token) override;
  const contextual_search::FileInfo* MarkFileSuperceded(
      const base::UnguessableToken& file_token) override;
  std::vector<raw_ptr<const contextual_search::FileInfo>> GetFileInfoList()
      override;
  void SetAuthUserIndex(size_t auth_user_index) override;
  base::WeakPtr<ContextualSearchContextController> AsWeakPtr() override;
  std::string search_session_id() const override;
  std::optional<lens::LensOverlayVisualSearchInteractionData>
  GetVisualSearchInteractionData(
      const base::UnguessableToken& file_token,
      const std::optional<std::string>& query_text) override;

  // Returns the request id to use for the viewport image upload request for the
  // given file token.
  virtual lens::LensOverlayRequestId GetRequestIdForViewportImage(
      const base::UnguessableToken& file_token);

  // Creates the AddedInputs proto for the given file tokens.
  lens::AddedInputs CreateAddedInputs(
      const std::vector<base::UnguessableToken>& file_tokens,
      bool include_files_without_lens_usage_intent);

  // Returns the string representation of the mime type, for use in calculating
  // the AddedInputs proto.
  static std::optional<std::string> MimeTypeStringFromFileInfo(
      const contextual_search::FileInfo& file_info);

  static constexpr int kMaxC2paPixels = 3000000;

  static bool HasC2paMetadata(base::span<const uint8_t> bytes);

  // Checks if the MIME type matches a supported C2PA MIME type (JPEG, PNG,
  // WebP, HEIC, HEIF).
  static bool IsSupportedC2paMimeType(
      std::optional<std::string_view> mime_type);

  // Computes whether the image qualifies for C2PA bypass based on feature
  // flags, MIME type, dimensions, and metadata. Returns an ImageData proto if
  // successful.
  static std::optional<lens::ImageData> MaybeCreateC2paBypassImageData(
      base::span<const uint8_t> original_image_bytes,
      int width,
      int height,
      std::optional<std::string_view> mime_type_string = std::nullopt);

  uint16_t get_num_context_uploading() {
    return static_cast<uint16_t>(pending_context_uploads_.size());
  }

  const std::set<base::UnguessableToken>&
  get_pending_context_uploads_for_testing() const {
    return pending_context_uploads_;
  }

  bool is_any_context_uploading() { return !pending_context_uploads_.empty(); }

  bool has_stashed_search_url_request() const {
    return !pending_search_url_request_.is_null();
  }

  void update_context_upload_status_for_testing(
      const base::UnguessableToken& context_token,
      contextual_search::ContextUploadStatus status,
      std::optional<contextual_search::ContextUploadErrorType> error_type) {
    UpdateContextUploadStatus(context_token, status, error_type);
  }

  // Enum for testing to track the state of the query controller.
  enum class QueryControllerState {
    // The initial state, before InitializeIfNeeded() is called.
    kOff = 0,
    // The cluster info request is in flight.
    kAwaitingClusterInfoResponse = 1,
    // The cluster info response has been received and is valid.
    kClusterInfoReceived = 2,
    // The cluster info response was not received, or the cluster info has
    // expired.
    kClusterInfoInvalid = 3,
  };

  void set_get_auth_headers_callback_for_testing(
      GetAuthHeadersCallback callback) {
    get_auth_headers_callback_ = std::move(callback);
  }

  // Allows tests to bypass the official Google Chrome API key check.
  static base::AutoReset<bool> SetIgnoreNonOfficialApiKeysForTesting(
      bool ignore = true);

 protected:
  // Struct containing information about an individual network request.
  // TODO(crbug.com/441351005): Make this struct private and rename it.
  struct UploadRequest {
   public:
    UploadRequest();
    ~UploadRequest();

    // The time the request was sent.
    base::TimeTicks start_time;
    // The time the response was received.
    base::TimeTicks response_time;
    // The response code of the request. 0 if the response has not been
    // received.
    int response_code = 0;
    // The request body to be sent to the server. Will be set asynchronously
    // after StartFileUploadFlow() is called.
    std::unique_ptr<lens::LensOverlayServerRequest> request_body;
    // The endpoint fetcher used for the request.
    std::unique_ptr<endpoint_fetcher::EndpointFetcher> endpoint_fetcher_;
    // The current terminal status for this request. Initialized to kNeverIssued
    // and updated as the request transitions through its lifecycle. Logged
    // exactly once to UMA upon destruction.
    ContextUploadTerminalStatus terminal_status =
        ContextUploadTerminalStatus::kNeverIssued;
  };

  // Struct containing file information for a file upload.
  // TODO(crbug.com/441351005): Make this struct private and rename it.
  struct FileInfo : public contextual_search::FileInfo {
   public:
    FileInfo();
    ~FileInfo() override;

    // Marks this file and all its upload requests as cancelled.
    void MarkAsCancelled();

    // Gets the request ID for this request for testing.
    std::optional<lens::LensOverlayRequestId> GetRequestIdForTesting() const {
      return request_id;
    }

    // Gets a pointer to the viewport request ID for this request for testing.
    const lens::LensOverlayRequestId* GetViewportRequestIdForTesting() const {
      return viewport_request_id ? &*viewport_request_id : nullptr;
    }

   private:
    friend class contextual_search::ComposeboxQueryControllerTest;
    friend class ComposeboxQueryController;
    friend class ComposeboxQueryControllerIOS;

    // Whether this file upload was explicitly cancelled.
    bool is_cancelled_ = false;

    // Caches the latest search URL request ID generated for this file,
    // allowing stateless recontextualization updates to maintain sequence
    // monotonicity.
    std::optional<lens::LensOverlayRequestId> request_id_for_updates;

    // Caches the latest viewport request ID generated for this context across
    // turns, allowing recontextualization updates (including across page-only
    // turns without a viewport screenshot) to maintain viewport sequence
    // monotonicity when separate viewport request IDs are enabled.
    std::optional<lens::LensOverlayRequestId> viewport_request_id_for_updates;

    // The headers to attach to the request. Will be set asynchronously after
    // StartFileUploadFlow() is called.
    std::unique_ptr<std::vector<std::string>> request_headers_;

    std::vector<uint8_t> file_content;

    // The access token fetcher used for getting OAuth for the context upload
    // request. Will be discarded after the OAuth headers are created.
    std::unique_ptr<signin::PrimaryAccountAccessTokenFetcher>
        context_upload_access_token_fetcher_;

    // The upload requests.
    std::vector<std::unique_ptr<UploadRequest>> upload_requests_;

    // The number of outstanding network requests. This is set in
    // StartFileUploadFlow() and decremented when successful network responses
    // are received.
    size_t num_outstanding_network_requests_ = 0;

    // True if the file should be chunked for upload.
    bool is_chunked_upload = false;

    // The request index in `upload_requests_` reserved for the final objects
    // request of a chunked upload.
    std::optional<size_t> chunked_upload_request_index;

    // The upload chunker delegate for the file.
    std::unique_ptr<lens::LensUploadChunker::Delegate> upload_chunker_delegate;

    // The upload chunker for the file.
    std::unique_ptr<lens::LensUploadChunker> upload_chunker;

    // The endpoint fetchers for the chunked upload requests.
    std::vector<std::unique_ptr<endpoint_fetcher::EndpointFetcher>>
        chunk_upload_endpoint_fetchers;

#if BUILDFLAG(IS_IOS)
    // Background execution assertion to prevent iOS from suspending the app
    // during a file upload.
    std::unique_ptr<base::ios::ScopedCriticalAction> background_action;
#endif
  };

  // Creates the request body proto for an image and calls the callback with the
  // request.
  static void CreateFileUploadRequestProtoWithImageDataAndContinue(
      lens::LensOverlayRequestId request_id,
      lens::LensOverlayClientContext client_context,
      scoped_refptr<lens::RefCountedLensOverlayClientLogs> client_logs,
      RequestBodyProtoCreatedCallback callback,
      std::optional<GURL> page_url,
      std::optional<std::string> page_title,
      std::optional<std::string> file_name,
      UploadImageType image_type,
      lens::ImageData image_data);

  // Creates the request body proto for an image and calls the callback with the
  // request.
  virtual void CreateImageUploadRequest(
      lens::LensOverlayRequestId request_id,
      std::vector<uint8_t> image_data,
      std::optional<lens::ImageEncodingOptions> options,
      std::optional<GURL> page_url,
      std::optional<std::string> page_title,
      std::optional<std::string> file_name,
      UploadImageType image_type,
      std::optional<std::string> mime_type_string,
      RequestBodyProtoCreatedCallback callback);

  // Returns the EndpointFetcher to use with the given params. Protected to
  // allow overriding in tests to mock server responses.
  using UploadProgressCallback =
      base::RepeatingCallback<void(uint64_t position, uint64_t total)>;
  virtual std::unique_ptr<endpoint_fetcher::EndpointFetcher>
  CreateEndpointFetcher(std::string request_string,
                        const GURL& fetch_url,
                        endpoint_fetcher::HttpMethod http_method,
                        base::TimeDelta timeout,
                        const std::vector<std::string>& request_headers,
                        const std::vector<std::string>& cors_exempt_headers,
                        UploadProgressCallback upload_progress_callback);

  // Creates the client context for Lens requests. Protected to allow access
  // from tests.
  lens::LensOverlayClientContext CreateClientContext() const;

  // Clears all cluster info.
  void ClearClusterInfo();

  // Resets the request cluster info state. Protected to allow tests to
  // override.
  virtual void ResetRequestClusterInfoState();

  // Returns whether the official Google Chrome API key is used, or if the
  // check is bypassed for testing. Official API keys are required to make
  // requests to the Lens Frontend server. Protected to allow tests to override.
  virtual bool IsGoogleChromeApiKeyUsed() const;

  // Sends an interaction request. Protected to allow tests
  // to override.
  virtual void SendInteractionRequest(
      std::unique_ptr<lens::LensOverlayRequestId> request_id,
      std::string query_text,
      std::optional<lens::ImageCrop> image_crop,
      std::optional<lens::LensOverlayClientLogs> client_logs,
      std::optional<lens::LensOverlaySelectionType> lens_overlay_selection_type,
      base::OnceCallback<void(lens::LensOverlayInteractionResponse)>
          interaction_response_callback);

  // Handles the response from an upload request. Protected to allow access from
  // tests.
  void HandleUploadResponse(
      const base::UnguessableToken& file_token,
      size_t request_index,
      std::unique_ptr<endpoint_fetcher::EndpointResponse> response);

  // The internal state of the query controller. Protected to allow tests to
  // access the state. Do not modify this state directly, use
  // SetQueryControllerState() instead.
  QueryControllerState query_controller_state_ = QueryControllerState::kOff;

  // Callback for when the query controller state changes. Protected to allow
  // tests to set the callback.
  base::RepeatingCallback<void(QueryControllerState state)>
      on_query_controller_state_changed_callback_;

  // The map of active files, keyed by the file token.
  // Protected to allow tests to access the files.
  // TODO(crbug.com/461865548): Determine if the query controller needs to send
  // the active files from previously committed turns to the server for
  // follow-up turns.
  std::map<base::UnguessableToken, std::unique_ptr<FileInfo>> active_files_;

  // Task runner used to create the file upload request proto asynchronously.
  scoped_refptr<base::TaskRunner> create_request_task_runner_;

 private:
  // Implementation of the LensUploadChunker::Delegate interface. Every chunked
  // file upload is handled by its own delegate.
  class ChunkUploadDelegate;

  // Data class for constructing an interaction request to the Lens server.
  struct LensServerInteractionRequest {
   public:
    explicit LensServerInteractionRequest(
        std::unique_ptr<lens::LensOverlayRequestId> request_id);
    ~LensServerInteractionRequest();

    // Returns the sequence ID of the request this data belongs to. Used
    // for cancelling any requests that have been superseded by another.
    int sequence_id() const { return request_id_->sequence_id(); }

    // Returns true if the request is a region interaction request.
    bool has_image_crop() const {
      return request_ && request_->has_interaction_request() &&
             request_->interaction_request().has_image_crop();
    }

    // The request ID for this request.
    const std::unique_ptr<lens::LensOverlayRequestId> request_id_;

    // The access token fetcher used for getting OAuth for the interaction
    // upload request. Will be discarded after the OAuth headers are created.
    std::unique_ptr<signin::PrimaryAccountAccessTokenFetcher>
        interaction_access_token_fetcher_;

    // The endpoint fetcher used for the interaction request.
    std::unique_ptr<endpoint_fetcher::EndpointFetcher>
        interaction_endpoint_fetcher_;

    // The request to be sent to the server. Must be set prior to making the
    // request.
    std::unique_ptr<lens::LensOverlayServerRequest> request_;

    // The headers to attach to the request.
    std::unique_ptr<std::vector<std::string>> request_headers_;

    // A callback to run once the request has been sent. This is optional, but
    // can be used to run some logic once the request has been sent.
    std::optional<base::OnceClosure> request_sent_callback_;

    // The callback to run when the interaction response is received.
    base::OnceCallback<void(lens::LensOverlayInteractionResponse)>
        interaction_response_callback_;

    // Whether or not the request has been sent.
    bool request_sent_ = false;

    // Whether or not the interaction request details have been attached to
    // a vsint param in a search query url / postmessage. This should only
    // occur once per interaction request.
    bool interaction_details_used_in_vsint_ = false;

    base::WeakPtrFactory<LensServerInteractionRequest> weak_ptr_factory_{this};
  };

  // Runs callback with empty GURL if creating search URL is aborted early.
  void BeforeCreateSearchUrl(
      std::unique_ptr<CreateSearchUrlRequestInfo> search_url_request_info,
      base::OnceCallback<void(GURL)> callback,
      bool failed_creation);

  // Returns a mutable pointer to allow internal modifications.
  FileInfo* GetMutableFileInfo(const base::UnguessableToken& file_token);

  // Builds the LensOverlayContextualInputs proto for the given context tokens.
  std::unique_ptr<lens::LensOverlayContextualInputs> CreateContextualInputs(
      const std::vector<base::UnguessableToken>& tokens,
      bool send_upload_type);

  // Fetches the OAuth headers and calls the callback with the headers. If the
  // OAuth cannot be retrieved (like if the user is not logged in), the callback
  // will be called with an empty vector. Returns the access token fetcher
  // making the request so it can be kept alive.
  using OAuthHeadersCreatedCallback =
      base::OnceCallback<void(std::vector<std::string>)>;
  std::unique_ptr<signin::PrimaryAccountAccessTokenFetcher>
  CreateAuthHeadersAndContinue(std::optional<size_t> auth_user_index,
                               OAuthHeadersCreatedCallback callback);

  // Gets an OAuth token for the cluster info request and proceeds with sending
  // a LensOverlayServerClusterInfoRequest to get the cluster info.
  void FetchClusterInfo();

  // Asynchronous handler for when the fetch cluster info request headers are
  // ready. Creates the endpoint fetcher and sends the cluster info request.
  void SendClusterInfoNetworkRequest(std::vector<std::string> request_headers);

  // Handles the response from the cluster info request.
  void HandleClusterInfoResponse(
      std::vector<std::string> request_headers,
      std::unique_ptr<endpoint_fetcher::EndpointResponse> response);

  // Sets the query controller state and notifies the query controller state
  // changed callback if it has changed.
  void SetQueryControllerState(QueryControllerState new_state);

  // Marks context upload as in terminal state (success, replaced, failed,
  // expired, validation failed) for given context token, and if
  // there are no more contexts to upload, create search URL.
  void MarkContextUploadAsInTerminalState(base::UnguessableToken context_token);

  // Updates the context upload status and notifies the context upload status
  // observers with an optional error type if the upload failed.
  void UpdateContextUploadStatus(
      base::UnguessableToken file_token,
      contextual_search::ContextUploadStatus status,
      std::optional<contextual_search::ContextUploadErrorType> error_type);

  // Handler for when the image from an image file upload is decoded. Creates
  // the request body proto and calls the callback with the request.
  void ProcessDecodedImageAndContinue(
      lens::LensOverlayRequestId request_id,
      const lens::ImageEncodingOptions& options,
      RequestBodyProtoCreatedCallback callback,
      std::optional<GURL> page_url,
      std::optional<std::string> page_title,
      std::optional<std::string> file_name,
      UploadImageType image_type,
      std::optional<std::string> mime_type_string,
      scoped_refptr<base::RefCountedData<std::vector<uint8_t>>>
          original_image_data,
      const SkBitmap& bitmap);

  // Creates the request body protos for the file and viewport upload requests
  // and calls the callbacks with the request.
  void CreateUploadRequestBodiesAndContinue(
      const base::UnguessableToken& file_token,
      std::unique_ptr<lens::ContextualInputData> contextual_input_data,
      std::optional<lens::ImageEncodingOptions> options);

  // Callback that takes the upload request body proto and adds the pdf page
  // index to it.
  void AddPageIndexToUploadRequestAndContinue(
      std::optional<size_t> pdf_page_index,
      RequestBodyProtoCreatedCallback callback,
      lens::LensOverlayServerRequest request,
      std::optional<contextual_search::ContextUploadErrorType> error_type);

  // Callback that takes the request body proto and adds the
  // has_lens_usage_intent bool to it.
  void AddLensUsageIntentToUploadRequestAndContinue(
      bool has_lens_usage_intent,
      RequestBodyProtoCreatedCallback callback,
      lens::LensOverlayServerRequest request,
      std::optional<contextual_search::ContextUploadErrorType> error_type);

  // Asynchronous handler for when an upload request body is ready.
  void OnUploadRequestBodyReady(
      const base::UnguessableToken& file_token,
      size_t request_index,
      lens::LensOverlayServerRequest request,
      std::optional<contextual_search::ContextUploadErrorType> error_type);

  // Asynchronous handler for when the request headers for uploading file and
  // viewport data are ready.
  void OnUploadRequestHeadersReady(const base::UnguessableToken& file_token,
                                   std::vector<std::string> headers);

  // Sends the upload request if the request body, headers, and cluster
  // info are ready.
  void MaybeSendUploadNetworkRequest(const base::UnguessableToken& file_token,
                                     size_t request_index);

  // Creates the endpoint fetcher and sends the upload network request.
  void SendUploadNetworkRequest(FileInfo* file_info, size_t request_index);

  // Asynchronous handler for when the request headers for the interaction
  // request are ready.
  void OnInteractionRequestHeadersReady(
      base::WeakPtr<LensServerInteractionRequest> request,
      std::vector<std::string> headers);

  // Sends pending the interaction request if the request body, headers, and
  // cluster info are ready.
  void TrySendInteractionRequest();

  // The callback for when the interaction request endpoint fetcher is created.
  void OnInteractionEndpointFetcherCreated(
      base::WeakPtr<LensServerInteractionRequest> request,
      std::unique_ptr<endpoint_fetcher::EndpointFetcher> endpoint_fetcher);

  // Handles the response from the interaction request.
  void HandleInteractionResponse(
      base::WeakPtr<LensServerInteractionRequest> request,
      std::unique_ptr<endpoint_fetcher::EndpointResponse> response);

  // Callback for when an upload endpoint fetcher is created, storing it
  // updating the file info state.
  void OnUploadEndpointFetcherCreated(
      const base::UnguessableToken& file_token,
      size_t request_index,
      std::unique_ptr<endpoint_fetcher::EndpointFetcher> endpoint_fetcher);

  // Performs the fetch request.
  void PerformFetchRequest(
      lens::LensOverlayServerRequest* request,
      std::vector<std::string>* request_headers,
      base::TimeDelta timeout,
      base::RepeatingCallback<
          void(std::unique_ptr<endpoint_fetcher::EndpointFetcher>)>
          fetcher_created_callback,
      endpoint_fetcher::EndpointFetcherCallback response_received_callback,
      UploadProgressCallback upload_progress_callback = base::NullCallback());

  // Lower-level overload accepting raw string payloads and explicit URL.
  void PerformFetchRequest(
      std::string request_string,
      std::vector<std::string>* request_headers,
      base::TimeDelta timeout,
      base::RepeatingCallback<
          void(std::unique_ptr<endpoint_fetcher::EndpointFetcher>)>
          fetcher_created_callback,
      endpoint_fetcher::EndpointFetcherCallback response_received_callback,
      UploadProgressCallback upload_progress_callback,
      GURL fetch_url);

  // Handles the response from a fetch request, retrying once without the
  // Authorization header if identity delegation is enabled and the server
  // returns HTTP 401.
  void OnFetchResponseReceived(
      std::string request_string,
      std::vector<std::string> request_headers,
      std::vector<std::string> cors_exempt_headers,
      GURL fetch_url,
      base::TimeDelta timeout,
      base::RepeatingCallback<
          void(std::unique_ptr<endpoint_fetcher::EndpointFetcher>)>
          fetcher_created_callback,
      endpoint_fetcher::EndpointFetcherCallback response_received_callback,
      UploadProgressCallback upload_progress_callback,
      std::unique_ptr<endpoint_fetcher::EndpointResponse> response);

  // Creates the encoded visual search interaction log data and attaches it to
  // the url param list.
  void AddEncodedVisualSearchInteractionLogDataParam(
      const FileInfo* file_info,
      const std::optional<std::string>& query_text,
      std::optional<lens::LensOverlaySelectionType> lens_overlay_selection_type,
      std::map<std::string, std::string>& url_params_map);

  // Constructs the visual search interaction data based on the file info and
  // interaction request data.
  std::optional<lens::LensOverlayVisualSearchInteractionData>
  ConstructVisualSearchInteractionData(
      const FileInfo* file_info,
      const std::optional<std::string>& query_text,
      std::optional<lens::LensOverlaySelectionType> lens_overlay_selection_type,
      bool force_include_latest_interaction_request_data);

  // Prepares a chunked upload by reserving the final payload request slot and
  // starting the upload chunker once headers and cluster info are ready.
  void PrepareChunkedUpload(const base::UnguessableToken& file_token);

  // Checks if the OAuth headers and cluster info are both ready. If they are,
  // initializes and starts the LensUploadChunker.
  void MaybeStartUploadChunker(const base::UnguessableToken& file_token);

  // Callback used by the chunker to dispatch individual chunk upload requests.
  // Sends the chunk payload to the chunking server endpoint.
  void UploadChunk(
      const base::UnguessableToken& file_token,
      const lens::LensOverlayUploadChunkRequest& request,
      base::RepeatingCallback<void(uint64_t position, uint64_t total)>
          progress_callback,
      base::OnceCallback<
          void(std::unique_ptr<endpoint_fetcher::EndpointResponse>)>
          completion_callback);

  // Callback executed by the chunker when all chunks have been successfully
  // uploaded to the staging area. Constructs the final metadata-only objects
  // request.
  void OnPageContentPayloadForChunkUploadReady(
      const base::UnguessableToken& file_token,
      const lens::LensOverlayRequestId& request_id,
      lens::Payload payload);

  // Callback executed by the chunker if any chunk fails to compress or upload,
  // or if retries are exhausted. Marks the file upload as failed.
  void OnChunkUploadError(const base::UnguessableToken& file_token,
                          lens::LensUploadChunker::ErrorType error_type);

  // Callback executed when an EndpointFetcher has been created for a chunk
  // upload request. Tracks the fetcher in the file's file info struct.
  void OnChunkUploadEndpointFetcherCreated(
      const base::UnguessableToken& file_token,
      std::unique_ptr<endpoint_fetcher::EndpointFetcher> endpoint_fetcher);

  // The last received cluster info.
  std::optional<lens::LensOverlayClusterInfo> cluster_info_ = std::nullopt;

  // Whether the app is currently in the background.
  bool is_backgrounded_ = false;

  // The number of times fetching cluster info has failed.
  int cluster_info_retries_ = 0;

  // The timestamp when the cluster info fetch was started.
  std::optional<base::TimeTicks> cluster_info_fetch_start_time_;

  // The endpoint fetcher used for the cluster info request.
  std::unique_ptr<endpoint_fetcher::EndpointFetcher>
      cluster_info_endpoint_fetcher_;

  // The access token fetcher used for getting OAuth for the cluster info
  // request. Will be discarded after the OAuth headers are created.
  std::unique_ptr<signin::PrimaryAccountAccessTokenFetcher>
      cluster_info_access_token_fetcher_;

  // Unowned IdentityManager for fetching access tokens. Could be null for
  // incognito profiles.
  const raw_ptr<signin::IdentityManager> identity_manager_;

  // The url loader factory to use for Lens network requests.
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;

  // The channel to use for Lens network requests.
  version_info::Channel channel_;

  // The locale used for creating the client context.
  std::string locale_;

  // The request id generator for this query flow instance.
  lens::LensOverlayRequestIdGenerator request_id_generator_;

  // The observer list, managed via AddObserver() and RemoveObserver().
  base::ObserverList<ContextUploadStatusObserver> observers_;

  // Owned by the Profile, and thus guaranteed to outlive this instance.
  const raw_ptr<TemplateURLService> template_url_service_;

  GetAuthHeadersCallback get_auth_headers_callback_;

  // Owned by the Profile, and thus guaranteed to outlive this instance.
  const raw_ptr<variations::VariationsClient> variations_client_;

  // Backoff entry used to control the retry logic for the cluster info request.
  net::BackoffEntry cluster_info_backoff_;

  // Whether or not to send the lns_surface parameter.
  // TODO(crbug.com/430070871): Remove this once the server supports the
  // `lns_surface` parameter.
  bool send_lns_surface_;

  // If `send_lns_surface_` is true, whether to suppress the `lns_surface`
  // parameter if there is no image upload. Does nothing if `send_lns_surface_`
  // is false.
  bool suppress_lns_surface_param_if_no_image_;

  // Whether or not to include viewport images with page context uploads.
  // TODO(crbug.com/448647393): Remove this once the server supports viewport
  // images for multi-context input.
  bool enable_viewport_images_;

  // Whether or not to send viewport images with separate request ids from
  // their associated page context.
  // Does nothing if `enable_viewport_images_` is false.
  bool use_separate_request_ids_for_viewport_images_;

  // Whether to offer ZPS for the first document attachment, when multiple
  // attachments are available (true), or the only attachment if exactly one
  // attachment is available (false).
  bool prioritize_suggestions_for_the_first_attached_document_;

  // Whether or not to attach the page title and url directly to the suggest
  // request params.
  bool attach_page_title_and_url_to_suggest_requests_;

  // The data for the interaction request in progress. Is null if no
  // interaction request has been made.
  std::unique_ptr<LensServerInteractionRequest>
      latest_interaction_request_data_;

  // The number of files that are sent in the AIM request.
  int num_files_in_request_ = 0;

  // The latest pending search URL request that was not sent due to waiting on
  // cluster info. If `failed_creation` is true, then `createUrl` is not called.
  base::OnceCallback<void(bool)> pending_search_url_request_;

  // The set of file tokens for files that are currently in a non-terminal
  // upload status. This is different from `active_files_` because
  // that map tracks files that are able to be part of a query based on
  // `IsValidContextUploadStatusForMultimodalRequest()`, whereas
  // this tracks which of those active files are still uploading.
  std::set<base::UnguessableToken> pending_context_uploads_;

  // The multi-login account index to use when fetching 1P auth headers.
  size_t auth_user_index_ = 0;

  base::WeakPtrFactory<ComposeboxQueryController> weak_ptr_factory_{this};
};

#endif  // COMPONENTS_CONTEXTUAL_SEARCH_INTERNAL_COMPOSEBOX_QUERY_CONTROLLER_H_

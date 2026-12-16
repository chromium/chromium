// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_TAB_SHARING_BROWSERTEST_HELPERS_H_
#define CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_TAB_SHARING_BROWSERTEST_HELPERS_H_

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"

namespace net::test_server {
struct HttpRequest;
class HttpResponse;
}  // namespace net::test_server

namespace optimization_guide::proto {
class ContentNode;
}  // namespace optimization_guide::proto

namespace extensions {

inline constexpr char kExpectedApcMimeType[] =
    "application/x-protobuf; "
    "type=chrome_intelligence_proto_features.AnnotatedPageContent";

struct ParsedUploadRequest {
  ParsedUploadRequest();
  ParsedUploadRequest(const ParsedUploadRequest&);
  ParsedUploadRequest& operator=(const ParsedUploadRequest&);
  ParsedUploadRequest(ParsedUploadRequest&&);
  ParsedUploadRequest& operator=(ParsedUploadRequest&&);
  ~ParsedUploadRequest();

  std::string auth_header;
  std::string content_type;
  std::string accept_header;
  std::string grpc_web_header;
  std::string user_agent_header;
  std::string attachment_name;
  bool is_encrypted = false;
  std::vector<uint8_t> serialized_keyset;
  bool used_inline_raw_contents = false;
  std::string scotty_blob_id;
  uint64_t blob_file_type = 0;
  uint64_t blob_file_source = 0;
  std::string blob_mime_type;
};

// Decrypts a Tink wire-format AES-256-GCM payload using the cleartext
// `google.crypto.tink.Keyset` proto bytes produced by the extension uploader.
std::optional<std::vector<uint8_t>> DecryptTinkAes256GcmPayload(
    base::span<const uint8_t> serialized_keyset,
    base::span<const uint8_t> encrypted_bytes);

// Recursively concatenates all text content nodes in an `AnnotatedPageContent`
// tree into `out`.
void CollectApcTextNodes(const optimization_guide::proto::ContentNode& node,
                         std::string* out);

// Fake OnePlatform ESF `$rpc` `ProcessFile` (`application/x-protobuf` +
// `google.rpc.StreamBody`) and Scotty raw-upload server handler for
// `GlicPrivateTabSharingBrowserTest`. Thread-safe for concurrent access from
// `net::EmbeddedTestServer`'s IO thread and the test main thread.
class FakeGlicContextUploadServer {
 public:
  // One-shot failure modes injected into the next `ProcessFile` request.
  enum class NextProcessFileFailure {
    kNone,
    kHttp401,
    kHttp200StreamBodyStatus16,
    kHttp403StreamBodyStatus16,
    kHttp403BareStatus16,
    kHttp403PermissionDenied,
    kHttp403TextPlainWithStatus16Bytes,
    kHttp403MalformedStatusField2,
    kHttp200MidStreamStatusError,
    kHttp200AttachmentStatusError,
    kHttp200NonProtobufContentType,
    kHttp200OversizedResponse,
    kHttp200VarintOverflowTag,
  };

  // One-shot failure modes injected into the next Scotty upload request.
  enum class NextScottyFailure {
    kNone,
    kHttp401,
    kHttp500,
  };

  FakeGlicContextUploadServer();
  FakeGlicContextUploadServer(const FakeGlicContextUploadServer&) = delete;
  FakeGlicContextUploadServer& operator=(const FakeGlicContextUploadServer&) =
      delete;
  ~FakeGlicContextUploadServer();

  // Handles configured ESF `ProcessFile` and Scotty upload requests; returns
  // nullptr for any other request so the fixture can serve HTML pages.
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request);

  void SetNextProcessFileFailure(NextProcessFileFailure failure);
  void SetNextScottyFailure(NextScottyFailure failure);
  void SetOmitProcessFileResponseBlobId(bool omit);
  void SetHoldNextProcessFile(bool hold);
  bool HasPausedProcessFileRequest();
  void ReleasePausedProcessFileRequest();
  void SetHoldNextScotty(bool hold);
  bool HasPausedScottyRequest();
  void ReleasePausedScottyRequest();

  int GetProcessFileAttempts();
  int GetUnauthorizedAttempts();
  int GetScottyAttempts();
  int GetScottyUnauthorizedAttempts();
  std::vector<ParsedUploadRequest> GetRecordedProcessFileRequests();
  std::map<std::string, std::vector<uint8_t>> GetScottyBlobs();

 private:
  base::Lock lock_;
  NextProcessFileFailure next_process_file_failure_ GUARDED_BY(lock_) =
      NextProcessFileFailure::kNone;
  NextScottyFailure next_scotty_failure_ GUARDED_BY(lock_) =
      NextScottyFailure::kNone;
  bool omit_process_file_response_blob_id_ GUARDED_BY(lock_) = false;
  bool hold_next_process_file_ GUARDED_BY(lock_) = false;
  base::OnceClosure paused_process_file_release_ GUARDED_BY(lock_);
  bool hold_next_scotty_ GUARDED_BY(lock_) = false;
  base::OnceClosure paused_scotty_release_ GUARDED_BY(lock_);
  int process_file_attempts_ GUARDED_BY(lock_) = 0;
  int unauthorized_attempts_ GUARDED_BY(lock_) = 0;
  int scotty_attempts_ GUARDED_BY(lock_) = 0;
  int scotty_unauthorized_attempts_ GUARDED_BY(lock_) = 0;
  std::vector<ParsedUploadRequest> process_file_requests_ GUARDED_BY(lock_);
  std::map<std::string, std::vector<uint8_t>> scotty_blobs_ GUARDED_BY(lock_);
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_TAB_SHARING_BROWSERTEST_HELPERS_H_

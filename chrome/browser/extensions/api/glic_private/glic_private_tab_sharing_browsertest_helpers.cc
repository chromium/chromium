// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_browsertest_helpers.h"

#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "crypto/aead.h"
#include "extensions/common/extension_features.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "url/gurl.h"

namespace extensions {
namespace {

constexpr char kExpectedTinkTypeUrl[] =
    "type.googleapis.com/google.crypto.tink.AesGcmKey";

struct RawProtoField {
  uint32_t field_number = 0;
  uint8_t wire_type = 0;
  uint64_t varint_value = 0;
  std::vector<uint8_t> bytes_value;
};

bool ReadVarint(base::span<const uint8_t> buf,
                size_t* offset,
                uint64_t* out_val) {
  uint64_t result = 0;
  int shift = 0;
  while (*offset < buf.size()) {
    uint8_t byte = buf[(*offset)++];
    if (shift < 64) {
      result |= static_cast<uint64_t>(byte & 0x7f) << shift;
    }
    if ((byte & 0x80) == 0) {
      *out_val = result;
      return true;
    }
    shift += 7;
    if (shift > 64) {
      return false;
    }
  }
  return false;
}

bool ParseProtoFields(base::span<const uint8_t> buf,
                      std::vector<RawProtoField>* out) {
  out->clear();
  size_t offset = 0;
  while (offset < buf.size()) {
    uint64_t tag = 0;
    if (!ReadVarint(buf, &offset, &tag)) {
      return false;
    }
    RawProtoField field;
    field.field_number = static_cast<uint32_t>(tag >> 3);
    field.wire_type = static_cast<uint8_t>(tag & 0x07);
    if (field.field_number == 0) {
      return false;
    }
    if (field.wire_type == 0) {
      if (!ReadVarint(buf, &offset, &field.varint_value)) {
        return false;
      }
    } else if (field.wire_type == 2) {
      uint64_t len = 0;
      if (!ReadVarint(buf, &offset, &len) || offset + len > buf.size()) {
        return false;
      }
      field.bytes_value.assign(buf.begin() + offset,
                               buf.begin() + offset + len);
      offset += len;
    } else if (field.wire_type == 1) {
      if (offset + 8 > buf.size()) {
        return false;
      }
      offset += 8;
    } else if (field.wire_type == 5) {
      if (offset + 4 > buf.size()) {
        return false;
      }
      offset += 4;
    } else {
      return false;
    }
    out->push_back(std::move(field));
  }
  return true;
}

void AppendVarint(std::vector<uint8_t>* out, uint64_t value) {
  while (value >= 0x80) {
    out->push_back(static_cast<uint8_t>((value & 0x7f) | 0x80));
    value >>= 7;
  }
  out->push_back(static_cast<uint8_t>(value));
}

void AppendVarintField(std::vector<uint8_t>* out,
                       uint32_t field_number,
                       uint64_t value) {
  AppendVarint(out, (static_cast<uint64_t>(field_number) << 3) | 0);
  AppendVarint(out, value);
}

void AppendBytesField(std::vector<uint8_t>* out,
                      uint32_t field_number,
                      base::span<const uint8_t> data) {
  AppendVarint(out, (static_cast<uint64_t>(field_number) << 3) | 2);
  AppendVarint(out, data.size());
  out->insert(out->end(), data.begin(), data.end());
}

void AppendStringField(std::vector<uint8_t>* out,
                       uint32_t field_number,
                       std::string_view str) {
  AppendBytesField(out, field_number, base::as_byte_span(str));
}

std::vector<uint8_t> BuildGoogleRpcStatus(uint64_t code,
                                          std::string_view message) {
  std::vector<uint8_t> status;
  if (code != 0) {
    AppendVarintField(&status, 1, code);
  }
  if (!message.empty()) {
    AppendStringField(&status, 2, message);
  }
  return status;
}

std::vector<uint8_t> BuildEsfProcessFileSuccessStream(
    std::string_view reference_id,
    std::string_view cache_key,
    std::string_view blob_id) {
  // Message 1: intermediate IN_PROGRESS (status = 2) WebProcessFileResponse
  // carrying `reference_id`, matching OnePlatform ESF streaming responses.
  std::vector<uint8_t> initial_attachment;
  AppendStringField(&initial_attachment, 6, reference_id);
  std::vector<uint8_t> progress_proto;
  AppendBytesField(&progress_proto, 1, initial_attachment);
  AppendVarintField(&progress_proto, 3, 2);

  // Message 2: terminal SUCCESS (status = 1) WebProcessFileResponse with
  // FileAttachment (file_id = 1 -> FileID.blob_id = 11 -> BlobID.blob_id = 1,
  // reference_id = 6) & ProcessedFileData (cache_key = 1).
  std::vector<uint8_t> attachment;
  if (!blob_id.empty()) {
    std::vector<uint8_t> blob_id_msg;
    AppendStringField(&blob_id_msg, 1, blob_id);
    std::vector<uint8_t> file_id_msg;
    AppendBytesField(&file_id_msg, 11, blob_id_msg);
    AppendBytesField(&attachment, 1, file_id_msg);
  }
  AppendStringField(&attachment, 6, reference_id);

  std::vector<uint8_t> processed_data;
  AppendStringField(&processed_data, 1, cache_key);

  std::vector<uint8_t> response_proto;
  AppendBytesField(&response_proto, 1, attachment);
  AppendVarintField(&response_proto, 3, 1);
  AppendBytesField(&response_proto, 4, processed_data);

  // Encode as `google.rpc.StreamBody`:
  //   field 1 = repeated bytes messages
  //   field 15 = repeated bytes noop (both zero-length ESF alignment padding
  //     `\x7a\x00` and non-empty keepalive payload; must be ignored cleanly)
  std::vector<uint8_t> stream_body;
  AppendBytesField(&stream_body, 1, progress_proto);
  AppendStringField(&stream_body, 15, "");
  AppendStringField(&stream_body, 15, "esf-keepalive-noop");
  AppendBytesField(&stream_body, 1, response_proto);
  return stream_body;
}

std::vector<uint8_t> BuildEsfProcessFileAttachmentErrorStream() {
  std::vector<uint8_t> status_proto;
  AppendVarintField(&status_proto, 1, 13);  // INTERNAL

  std::vector<uint8_t> attachment;
  AppendBytesField(&attachment, 5, status_proto);
  AppendStringField(&attachment, 6, "ref_ignored_on_error");

  std::vector<uint8_t> response_proto;
  AppendBytesField(&response_proto, 1, attachment);
  AppendVarintField(&response_proto, 3, 1);  // SUCCESS

  std::vector<uint8_t> stream_body;
  AppendBytesField(&stream_body, 1, response_proto);
  return stream_body;
}

std::vector<uint8_t> BuildEsfStreamBodyStatusOnly(uint64_t code,
                                                  std::string_view message) {
  std::vector<uint8_t> stream_body;
  AppendBytesField(&stream_body, 2, BuildGoogleRpcStatus(code, message));
  return stream_body;
}

std::vector<uint8_t> BuildEsfProcessFileMidStreamStatusError() {
  // Include a full SUCCESS message followed by a trailing non-zero
  // `StreamBody.status` (field 2) to verify mid-stream ESF errors on HTTP 200
  // are never treated as successful uploads.
  std::vector<uint8_t> body = BuildEsfProcessFileSuccessStream(
      "ref_ignored_midstream", "cache_ignored_midstream",
      "blob_ignored_midstream");
  std::vector<uint8_t> trailing_status =
      BuildEsfStreamBodyStatusOnly(13, "Internal mid-stream error");
  body.insert(body.end(), trailing_status.begin(), trailing_status.end());
  return body;
}

std::vector<uint8_t> BuildMalformedStatusField2() {
  // Field 1 varint = 16 (`UNAUTHENTICATED`), paired with a non-bytes varint on
  // field 2 (invalid for both `google.rpc.Status.message` and
  // `google.rpc.StreamBody.status`).
  std::vector<uint8_t> body;
  AppendVarintField(&body, 1, 16);
  AppendVarintField(&body, 2, 1);
  return body;
}

std::vector<uint8_t> BuildVarintOverflowTagStream() {
  // Valid terminal SUCCESS `WebProcessFileResponse` wrapped in a `StreamBody`
  // tag whose varint sets bit 32 (`(1ULL << 32) | ((1 << 3) | 2)`). Without
  // uint32 overflow validation, the tag would wrap modulo 2^32 to field 1
  // wireType 2 and parse as a valid upload.
  std::vector<uint8_t> attachment;
  AppendStringField(&attachment, 6, "ref_overflow_ignored");
  std::vector<uint8_t> response_proto;
  AppendBytesField(&response_proto, 1, attachment);
  AppendVarintField(&response_proto, 3, 1);  // SUCCESS

  std::vector<uint8_t> stream_body;
  AppendVarint(&stream_body, (uint64_t{1} << 32) | ((1u << 3) | 2u));
  AppendVarint(&stream_body, response_proto.size());
  stream_body.insert(stream_body.end(), response_proto.begin(),
                     response_proto.end());
  return stream_body;
}

std::string GetRequestHeader(const net::test_server::HttpRequest& request,
                             std::string_view key) {
  auto it = request.headers.find(key);
  return it != request.headers.end() ? it->second : std::string();
}

// Non-blocking `HttpResponse` that pauses completion until the test invokes
// the release callback passed to `on_received`. Safe on abort and server
// teardown because `delegate` is held as a `WeakPtr` and invoked on the
// server's IO sequence.
class PausedHttpResponse : public net::test_server::HttpResponse {
 public:
  PausedHttpResponse(std::string content_type,
                     std::string response_body,
                     base::OnceCallback<void(base::OnceClosure)> on_received)
      : content_type_(std::move(content_type)),
        response_body_(std::move(response_body)),
        on_received_(std::move(on_received)) {}

  void SendResponse(
      base::WeakPtr<net::test_server::HttpResponseDelegate> delegate) override {
    scoped_refptr<base::SequencedTaskRunner> io_runner =
        base::SequencedTaskRunner::GetCurrentDefault();
    auto finish_on_io = base::BindOnce(
        [](base::WeakPtr<net::test_server::HttpResponseDelegate> delegate,
           std::string content_type, std::string body) {
          if (!delegate) {
            return;
          }
          base::StringPairs headers = {{"Content-Type", content_type}};
          delegate->SendHeadersContentAndFinish(net::HTTP_OK, "OK", headers,
                                                body);
        },
        std::move(delegate), std::move(content_type_),
        std::move(response_body_));
    std::move(on_received_)
        .Run(base::BindOnce(
            [](scoped_refptr<base::SequencedTaskRunner> runner,
               base::OnceClosure task) {
              runner->PostTask(FROM_HERE, std::move(task));
            },
            std::move(io_runner), std::move(finish_on_io)));
  }

 private:
  std::string content_type_;
  std::string response_body_;
  base::OnceCallback<void(base::OnceClosure)> on_received_;
};

bool ParseEsfProcessFileRequest(const net::test_server::HttpRequest& request,
                                ParsedUploadRequest* out) {
  out->auth_header = GetRequestHeader(request, "Authorization");
  out->content_type = GetRequestHeader(request, "Content-Type");
  out->accept_header = GetRequestHeader(request, "Accept");
  out->grpc_web_header = GetRequestHeader(request, "X-Grpc-Web");
  out->user_agent_header = GetRequestHeader(request, "X-User-Agent");

  if (out->content_type != "application/x-protobuf" ||
      out->accept_header != "application/x-protobuf" ||
      !out->grpc_web_header.empty() || !out->user_agent_header.empty()) {
    return false;
  }

  base::span<const uint8_t> raw = base::as_byte_span(request.content);
  if (raw.empty()) {
    return false;
  }

  std::vector<RawProtoField> top_fields;
  if (!ParseProtoFields(raw, &top_fields)) {
    return false;
  }
  for (const auto& f : top_fields) {
    if (f.field_number != 1) {
      continue;
    }
    std::vector<RawProtoField> att_fields;
    if (!ParseProtoFields(f.bytes_value, &att_fields)) {
      return false;
    }
    for (const auto& af : att_fields) {
      if (af.field_number == 1) {
        std::vector<RawProtoField> blob_fields;
        if (!ParseProtoFields(af.bytes_value, &blob_fields)) {
          return false;
        }
        for (const auto& bf : blob_fields) {
          if (bf.field_number == 1) {
            out->scotty_blob_id.assign(bf.bytes_value.begin(),
                                       bf.bytes_value.end());
          } else if (bf.field_number == 2) {
            out->blob_file_type = bf.varint_value;
          } else if (bf.field_number == 3) {
            out->blob_file_source = bf.varint_value;
          } else if (bf.field_number == 4) {
            out->blob_mime_type.assign(bf.bytes_value.begin(),
                                       bf.bytes_value.end());
          }
        }
      } else if (af.field_number == 2) {
        out->attachment_name.assign(af.bytes_value.begin(),
                                    af.bytes_value.end());
      } else if (af.field_number == 10) {
        std::vector<RawProtoField> enc_fields;
        if (!ParseProtoFields(af.bytes_value, &enc_fields)) {
          return false;
        }
        for (const auto& ef : enc_fields) {
          if (ef.field_number == 1) {
            out->is_encrypted = (ef.varint_value == 1);
          } else if (ef.field_number == 2) {
            out->serialized_keyset = ef.bytes_value;
          }
        }
      } else if (af.field_number == 11) {
        out->used_inline_raw_contents = true;
      }
    }
  }
  return true;
}

}  // namespace

ParsedUploadRequest::ParsedUploadRequest() = default;
ParsedUploadRequest::ParsedUploadRequest(const ParsedUploadRequest&) = default;
ParsedUploadRequest& ParsedUploadRequest::operator=(
    const ParsedUploadRequest&) = default;
ParsedUploadRequest::ParsedUploadRequest(ParsedUploadRequest&&) = default;
ParsedUploadRequest& ParsedUploadRequest::operator=(ParsedUploadRequest&&) =
    default;
ParsedUploadRequest::~ParsedUploadRequest() = default;

std::optional<std::vector<uint8_t>> DecryptTinkAes256GcmPayload(
    base::span<const uint8_t> serialized_keyset,
    base::span<const uint8_t> encrypted_bytes) {
  std::vector<RawProtoField> keyset_fields;
  if (!ParseProtoFields(serialized_keyset, &keyset_fields)) {
    return std::nullopt;
  }
  uint32_t primary_key_id = 0;
  uint32_t entry_key_id = 0;
  uint64_t entry_status = 0;
  uint64_t output_prefix_type = 0;
  std::string type_url;
  uint64_t key_material_type = 0;
  std::vector<uint8_t> raw_aes_key;

  for (const auto& kf : keyset_fields) {
    if (kf.field_number == 1) {
      primary_key_id = static_cast<uint32_t>(kf.varint_value);
    } else if (kf.field_number == 2) {
      std::vector<RawProtoField> entry_fields;
      if (!ParseProtoFields(kf.bytes_value, &entry_fields)) {
        return std::nullopt;
      }
      for (const auto& ef : entry_fields) {
        if (ef.field_number == 1) {
          std::vector<RawProtoField> kd_fields;
          if (!ParseProtoFields(ef.bytes_value, &kd_fields)) {
            return std::nullopt;
          }
          for (const auto& kdf : kd_fields) {
            if (kdf.field_number == 1) {
              type_url.assign(kdf.bytes_value.begin(), kdf.bytes_value.end());
            } else if (kdf.field_number == 2) {
              std::vector<RawProtoField> aes_fields;
              if (!ParseProtoFields(kdf.bytes_value, &aes_fields)) {
                return std::nullopt;
              }
              for (const auto& af : aes_fields) {
                if (af.field_number == 3) {
                  raw_aes_key = af.bytes_value;
                }
              }
            } else if (kdf.field_number == 3) {
              key_material_type = kdf.varint_value;
            }
          }
        } else if (ef.field_number == 2) {
          entry_status = ef.varint_value;
        } else if (ef.field_number == 3) {
          entry_key_id = static_cast<uint32_t>(ef.varint_value);
        } else if (ef.field_number == 4) {
          output_prefix_type = ef.varint_value;
        }
      }
    }
  }

  if (primary_key_id == 0 || primary_key_id != entry_key_id ||
      entry_status != 1 || output_prefix_type != 1 ||
      type_url != kExpectedTinkTypeUrl || key_material_type != 1 ||
      raw_aes_key.size() != 32u || encrypted_bytes.size() < 5u + 12u + 16u) {
    return std::nullopt;
  }

  if (encrypted_bytes[0] != 0x01) {
    return std::nullopt;
  }
  const uint32_t wire_key_id =
      (static_cast<uint32_t>(encrypted_bytes[1]) << 24) |
      (static_cast<uint32_t>(encrypted_bytes[2]) << 16) |
      (static_cast<uint32_t>(encrypted_bytes[3]) << 8) |
      static_cast<uint32_t>(encrypted_bytes[4]);
  if (wire_key_id != primary_key_id) {
    return std::nullopt;
  }

  base::span<const uint8_t> iv = encrypted_bytes.subspan(5u, 12u);
  base::span<const uint8_t> ciphertext_and_tag = encrypted_bytes.subspan(17u);
  return crypto::aead::Open(crypto::aead::AES_256_GCM, raw_aes_key,
                            ciphertext_and_tag, iv, {});
}

void CollectApcTextNodes(const optimization_guide::proto::ContentNode& node,
                         std::string* out) {
  if (node.content_attributes().has_text_data()) {
    out->append(node.content_attributes().text_data().text_content());
    out->push_back(' ');
  }
  for (const auto& child : node.children_nodes()) {
    CollectApcTextNodes(child, out);
  }
}

FakeGlicContextUploadServer::FakeGlicContextUploadServer() = default;
FakeGlicContextUploadServer::~FakeGlicContextUploadServer() = default;

std::unique_ptr<net::test_server::HttpResponse>
FakeGlicContextUploadServer::HandleRequest(
    const net::test_server::HttpRequest& request) {
  const GURL req_url = request.GetURL();
  const GURL host_url(
      base::StrCat({"https://", GetRequestHeader(request, "Host")}));
  const GURL configured_grpc_url(
      extensions_features::kGlicTabSharingUploadGrpcUrlParam.Get());
  const GURL configured_scotty_url(
      extensions_features::kGlicTabSharingUploadScottyUrlParam.Get());

  if (host_url.host() == configured_grpc_url.host() &&
      req_url.path() == configured_grpc_url.path()) {
    // Deliberately omit Access-Control-Allow-Origin headers.
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    if (!GetRequestHeader(request, "Cookie").empty()) {
      response->set_code(net::HTTP_BAD_REQUEST);
      response->set_content_type("text/plain");
      response->set_content("Unexpected Cookie header on ProcessFile");
      return response;
    }
    base::AutoLock lock(lock_);
    process_file_attempts_++;
    switch (std::exchange(next_process_file_failure_,
                          NextProcessFileFailure::kNone)) {
      case NextProcessFileFailure::kNone:
        break;
      case NextProcessFileFailure::kHttp401:
        unauthorized_attempts_++;
        response->set_code(net::HTTP_UNAUTHORIZED);
        response->set_content_type("text/plain");
        response->set_content("Expired token");
        return response;
      case NextProcessFileFailure::kHttp200StreamBodyStatus16:
        unauthorized_attempts_++;
        // HTTP 200 OK with `StreamBody.status` code 16 (`UNAUTHENTICATED`),
        // matching OnePlatform ESF streaming auth failure wire form.
        response->set_code(net::HTTP_OK);
        response->set_content_type(
            "application/x-protobuf; type=google.rpc.streambody");
        response->set_content(base::as_string_view(
            BuildEsfStreamBodyStatusOnly(16, "Unauthenticated")));
        return response;
      case NextProcessFileFailure::kHttp403StreamBodyStatus16:
        unauthorized_attempts_++;
        response->set_code(net::HTTP_FORBIDDEN);
        response->set_content_type("application/x-protobuf; charset=utf-8");
        response->set_content(base::as_string_view(
            BuildEsfStreamBodyStatusOnly(16, "Token expired")));
        return response;
      case NextProcessFileFailure::kHttp403BareStatus16:
        unauthorized_attempts_++;
        // Early ESF error carrying a bare `google.rpc.Status` (field 1 varint).
        response->set_code(net::HTTP_FORBIDDEN);
        response->set_content_type("application/x-protobuf");
        response->set_content(
            base::as_string_view(BuildGoogleRpcStatus(16, "Unauthenticated")));
        return response;
      case NextProcessFileFailure::kHttp403PermissionDenied:
        response->set_code(net::HTTP_FORBIDDEN);
        response->set_content_type("application/x-protobuf");
        response->set_content(
            base::as_string_view(BuildGoogleRpcStatus(7, "Permission denied")));
        return response;
      case NextProcessFileFailure::kHttp403TextPlainWithStatus16Bytes:
        response->set_code(net::HTTP_FORBIDDEN);
        response->set_content_type("text/plain");
        response->set_content(base::as_string_view(
            BuildGoogleRpcStatus(16, "Not a protobuf header")));
        return response;
      case NextProcessFileFailure::kHttp403MalformedStatusField2:
        response->set_code(net::HTTP_FORBIDDEN);
        response->set_content_type("application/x-protobuf");
        response->set_content(
            base::as_string_view(BuildMalformedStatusField2()));
        return response;
      case NextProcessFileFailure::kHttp200MidStreamStatusError:
        response->set_code(net::HTTP_OK);
        response->set_content_type("application/x-protobuf");
        response->set_content(
            base::as_string_view(BuildEsfProcessFileMidStreamStatusError()));
        return response;
      case NextProcessFileFailure::kHttp200AttachmentStatusError:
        response->set_code(net::HTTP_OK);
        response->set_content_type("application/x-protobuf");
        response->set_content(
            base::as_string_view(BuildEsfProcessFileAttachmentErrorStream()));
        return response;
      case NextProcessFileFailure::kHttp200NonProtobufContentType:
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/html");
        response->set_content(
            base::as_string_view(BuildEsfProcessFileSuccessStream(
                "ref_ignored_html", "cache_ignored_html",
                "blob_ignored_html")));
        return response;
      case NextProcessFileFailure::kHttp200OversizedResponse: {
        // Start from a valid SUCCESS stream and append 1 MiB of field 15
        // padding so only the 1 MiB response-size cap rejects it.
        response->set_code(net::HTTP_OK);
        response->set_content_type("application/x-protobuf");
        std::vector<uint8_t> oversized = BuildEsfProcessFileSuccessStream(
            "ref_ignored_oversized", "cache_ignored_oversized",
            "blob_ignored_oversized");
        AppendStringField(&oversized, 15, std::string(1024 * 1024, 'x'));
        response->set_content(base::as_string_view(oversized));
        return response;
      }
      case NextProcessFileFailure::kHttp200VarintOverflowTag:
        response->set_code(net::HTTP_OK);
        response->set_content_type("application/x-protobuf");
        response->set_content(
            base::as_string_view(BuildVarintOverflowTagStream()));
        return response;
    }

    ParsedUploadRequest parsed;
    if (!ParseEsfProcessFileRequest(request, &parsed) ||
        parsed.used_inline_raw_contents || parsed.scotty_blob_id.empty()) {
      response->set_code(net::HTTP_BAD_REQUEST);
      response->set_content_type("text/plain");
      response->set_content(
          "Malformed or inline WebProcessFileRequest (Scotty blob_id "
          "required)");
      return response;
    }
    process_file_requests_.push_back(parsed);
    const int idx = static_cast<int>(process_file_requests_.size());
    const std::string ref_id = base::StringPrintf("ref_token_%d", idx);
    const std::string cache_key = base::StringPrintf("cache_key_%d", idx);
    const std::string blob_id = omit_process_file_response_blob_id_
                                    ? std::string()
                                    : parsed.scotty_blob_id;

    const std::vector<uint8_t> response_body =
        BuildEsfProcessFileSuccessStream(ref_id, cache_key, blob_id);
    if (hold_next_process_file_) {
      hold_next_process_file_ = false;
      return std::make_unique<PausedHttpResponse>(
          "application/x-protobuf",
          std::string(base::as_string_view(response_body)),
          base::BindOnce(
              [](FakeGlicContextUploadServer* self, base::OnceClosure release) {
                base::AutoLock lock(self->lock_);
                self->paused_process_file_release_ = std::move(release);
              },
              base::Unretained(this)));
    }

    response->set_code(net::HTTP_OK);
    response->set_content_type("application/x-protobuf");
    response->set_content(base::as_string_view(response_body));
    return response;
  }

  if (host_url.host() == configured_scotty_url.host() &&
      req_url.path() == configured_scotty_url.path()) {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    if (!GetRequestHeader(request, "Cookie").empty() ||
        !base::StartsWith(GetRequestHeader(request, "Authorization"),
                          "Bearer ") ||
        GetRequestHeader(request, "X-Goog-Upload-Protocol") != "raw" ||
        !GetRequestHeader(request, "X-Goog-Upload-Command").empty() ||
        GetRequestHeader(request, "Push-ID") != "feeds/mcudyrk2a4khkz" ||
        GetRequestHeader(request, "X-Tenant-Id") != "bard-storage") {
      response->set_code(net::HTTP_BAD_REQUEST);
      response->set_content_type("text/plain");
      response->set_content("Invalid Scotty raw protocol headers");
      return response;
    }
    base::AutoLock lock(lock_);
    scotty_attempts_++;
    switch (std::exchange(next_scotty_failure_, NextScottyFailure::kNone)) {
      case NextScottyFailure::kNone:
        break;
      case NextScottyFailure::kHttp401:
        scotty_unauthorized_attempts_++;
        response->set_code(net::HTTP_UNAUTHORIZED);
        response->set_content_type("text/plain");
        response->set_content("Expired Scotty token");
        return response;
      case NextScottyFailure::kHttp500:
        response->set_code(net::HTTP_INTERNAL_SERVER_ERROR);
        response->set_content_type("text/plain");
        response->set_content("Scotty server error");
        return response;
    }
    std::vector<uint8_t> body(request.content.begin(), request.content.end());
    const std::string blob_id = base::StringPrintf(
        "/contrib_service/ttl_1d/scotty_blob_%zu", scotty_blobs_.size() + 1);
    scotty_blobs_[blob_id] = std::move(body);
    if (hold_next_scotty_) {
      hold_next_scotty_ = false;
      return std::make_unique<PausedHttpResponse>(
          "text/plain", blob_id,
          base::BindOnce(
              [](FakeGlicContextUploadServer* self, base::OnceClosure release) {
                base::AutoLock lock(self->lock_);
                self->paused_scotty_release_ = std::move(release);
              },
              base::Unretained(this)));
    }
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/plain");
    response->set_content(blob_id);
    return response;
  }

  return nullptr;
}

void FakeGlicContextUploadServer::SetNextProcessFileFailure(
    NextProcessFileFailure failure) {
  base::AutoLock lock(lock_);
  next_process_file_failure_ = failure;
}

void FakeGlicContextUploadServer::SetNextScottyFailure(
    NextScottyFailure failure) {
  base::AutoLock lock(lock_);
  next_scotty_failure_ = failure;
}

void FakeGlicContextUploadServer::SetOmitProcessFileResponseBlobId(bool omit) {
  base::AutoLock lock(lock_);
  omit_process_file_response_blob_id_ = omit;
}

void FakeGlicContextUploadServer::SetHoldNextProcessFile(bool hold) {
  base::AutoLock lock(lock_);
  hold_next_process_file_ = hold;
  paused_process_file_release_.Reset();
}

bool FakeGlicContextUploadServer::HasPausedProcessFileRequest() {
  base::AutoLock lock(lock_);
  return !paused_process_file_release_.is_null();
}

void FakeGlicContextUploadServer::ReleasePausedProcessFileRequest() {
  base::OnceClosure release;
  {
    base::AutoLock lock(lock_);
    hold_next_process_file_ = false;
    release = std::move(paused_process_file_release_);
  }
  if (release) {
    std::move(release).Run();
  }
}

void FakeGlicContextUploadServer::SetHoldNextScotty(bool hold) {
  base::AutoLock lock(lock_);
  hold_next_scotty_ = hold;
  paused_scotty_release_.Reset();
}

bool FakeGlicContextUploadServer::HasPausedScottyRequest() {
  base::AutoLock lock(lock_);
  return !paused_scotty_release_.is_null();
}

void FakeGlicContextUploadServer::ReleasePausedScottyRequest() {
  base::OnceClosure release;
  {
    base::AutoLock lock(lock_);
    hold_next_scotty_ = false;
    release = std::move(paused_scotty_release_);
  }
  if (release) {
    std::move(release).Run();
  }
}

int FakeGlicContextUploadServer::GetProcessFileAttempts() {
  base::AutoLock lock(lock_);
  return process_file_attempts_;
}

int FakeGlicContextUploadServer::GetUnauthorizedAttempts() {
  base::AutoLock lock(lock_);
  return unauthorized_attempts_;
}

int FakeGlicContextUploadServer::GetScottyAttempts() {
  base::AutoLock lock(lock_);
  return scotty_attempts_;
}

int FakeGlicContextUploadServer::GetScottyUnauthorizedAttempts() {
  base::AutoLock lock(lock_);
  return scotty_unauthorized_attempts_;
}

std::vector<ParsedUploadRequest>
FakeGlicContextUploadServer::GetRecordedProcessFileRequests() {
  base::AutoLock lock(lock_);
  return process_file_requests_;
}

std::map<std::string, std::vector<uint8_t>>
FakeGlicContextUploadServer::GetScottyBlobs() {
  base::AutoLock lock(lock_);
  return scotty_blobs_;
}

}  // namespace extensions

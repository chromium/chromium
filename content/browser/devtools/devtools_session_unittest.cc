// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/devtools_session.h"

#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_view_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "content/browser/devtools/devtools_agent_host_impl.h"
#include "content/browser/devtools/protocol/network_handler.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "services/network/public/cpp/features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/devtools/devtools_agent.mojom.h"
#include "third_party/blink/public/mojom/devtools/devtools_network_event.mojom.h"
#include "third_party/inspector_protocol/crdtp/cbor.h"
#include "third_party/inspector_protocol/crdtp/json.h"
#include "third_party/inspector_protocol/crdtp/span.h"
#include "url/gurl.h"

namespace content {
namespace {

std::vector<uint8_t> ToVector(const std::string& str) {
  return std::vector<uint8_t>(str.begin(), str.end());
}

std::vector<uint8_t> JsonToCbor(const std::string& json) {
  std::vector<uint8_t> cbor;
  crdtp::Status status =
      crdtp::json::ConvertJSONToCBOR(crdtp::SpanFrom(json), &cbor);
  EXPECT_TRUE(status.ok()) << status.ToASCIIString();
  return cbor;
}

// Builds the CBOR message {"method": |method|}. The function writes |method|
// as a STRING8 value and does not change its bytes.
std::vector<uint8_t> CborMessageWithString8Method(const std::string& method) {
  const std::string key = "method";
  std::vector<uint8_t> cbor;
  crdtp::cbor::EnvelopeEncoder envelope;
  envelope.EncodeStart(&cbor);
  cbor.push_back(crdtp::cbor::EncodeIndefiniteLengthMapStart());
  crdtp::cbor::EncodeString8(crdtp::SpanFrom(key), &cbor);
  crdtp::cbor::EncodeString8(crdtp::SpanFrom(method), &cbor);
  cbor.push_back(crdtp::cbor::EncodeStop());
  EXPECT_TRUE(envelope.EncodeStop(&cbor));
  return cbor;
}

// Appends the entry "result": {} to the CBOR map in |cbor|.
void AppendEmptyResult(std::vector<uint8_t>* cbor) {
  crdtp::cbor::EncodeString8(crdtp::SpanFrom("result"), cbor);
  crdtp::cbor::EnvelopeEncoder envelope;
  envelope.EncodeStart(cbor);
  cbor->push_back(crdtp::cbor::EncodeIndefiniteLengthMapStart());
  cbor->push_back(crdtp::cbor::EncodeStop());
  EXPECT_TRUE(envelope.EncodeStop(cbor));
}

TEST(DevToolsSessionValidateMessageTest, MalformedJson) {
  std::vector<uint8_t> message = ToVector("{invalid cbor/json");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest, EmptyMessage) {
  std::vector<uint8_t> message;
  EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest,
     ValidJson_RootSession_NoIdExpected_Valid) {
  std::vector<uint8_t> message =
      ToVector("{\"method\": \"Page.loadEventFired\"}");
  EXPECT_TRUE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                               /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest,
     ValidCbor_RootSession_NoIdExpected_Valid) {
  std::vector<uint8_t> message =
      JsonToCbor("{\"method\": \"Page.loadEventFired\"}");
  EXPECT_TRUE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                               /*expect_cbor=*/true));
}

TEST(DevToolsSessionValidateMessageTest,
     RootSession_NoIdExpected_HasId_Invalid) {
  std::vector<uint8_t> message =
      ToVector("{\"id\": 1, \"method\": \"Page.loadEventFired\"}");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest, RootSession_IdExpected_HasId_Valid) {
  std::vector<uint8_t> message = ToVector("{\"id\": 1, \"result\": {}}");
  EXPECT_TRUE(DevToolsSession::ValidateMessage("", 1, message,
                                               /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest, RootSession_IdExpected_NoId_Invalid) {
  // A response must have a top-level `id`.
  const std::string json = "{\"result\": {}}";
  EXPECT_FALSE(DevToolsSession::ValidateMessage("", 1, ToVector(json),
                                                /*expect_cbor=*/false));
  EXPECT_FALSE(DevToolsSession::ValidateMessage("", 1, JsonToCbor(json),
                                                /*expect_cbor=*/true));
}

TEST(DevToolsSessionValidateMessageTest, ResponseIdEqualsCallId_Valid) {
  for (const int call_id : {0, 1, 42, -1, std::numeric_limits<int>::max(),
                            std::numeric_limits<int>::min()}) {
    const std::string json =
        "{\"id\": " + base::NumberToString(call_id) + ", \"result\": {}}";
    for (const bool expect_cbor : {false, true}) {
      std::vector<uint8_t> message =
          expect_cbor ? JsonToCbor(json) : ToVector(json);
      EXPECT_TRUE(
          DevToolsSession::ValidateMessage("", call_id, message, expect_cbor))
          << json << " expect_cbor=" << expect_cbor;
    }
  }
}

TEST(DevToolsSessionValidateMessageTest, ErrorResponseIdEqualsCallId_Valid) {
  const std::string root_json =
      "{\"id\": 1, \"error\": {\"code\": -32000, \"message\": \"m\"}}";
  const std::string child_json =
      "{\"id\": 1, \"error\": {\"code\": -32000, \"message\": \"m\"}, "
      "\"sessionId\": \"session1\"}";
  for (const bool expect_cbor : {false, true}) {
    EXPECT_TRUE(DevToolsSession::ValidateMessage(
        "", 1, expect_cbor ? JsonToCbor(root_json) : ToVector(root_json),
        expect_cbor))
        << "expect_cbor=" << expect_cbor;
    EXPECT_TRUE(DevToolsSession::ValidateMessage(
        "session1", 1,
        expect_cbor ? JsonToCbor(child_json) : ToVector(child_json),
        expect_cbor))
        << "expect_cbor=" << expect_cbor;
  }
}

TEST(DevToolsSessionValidateMessageTest, ResponseIdDiffersFromCallId_Invalid) {
  struct {
    int call_id;
    const char* json;
  } kCases[] = {
      {1, "{\"id\": 2, \"result\": {}}"},
      {2, "{\"id\": 1, \"result\": {}}"},
      {1, "{\"id\": 0, \"result\": {}}"},
      {0, "{\"id\": 1, \"result\": {}}"},
      {1, "{\"id\": -1, \"result\": {}}"},
      {1, "{\"id\": 2, \"error\": {\"code\": -32000, \"message\": \"m\"}}"},
  };
  for (const auto& test_case : kCases) {
    for (const bool expect_cbor : {false, true}) {
      std::vector<uint8_t> message =
          expect_cbor ? JsonToCbor(test_case.json) : ToVector(test_case.json);
      EXPECT_FALSE(DevToolsSession::ValidateMessage("", test_case.call_id,
                                                    message, expect_cbor))
          << test_case.json << " expect_cbor=" << expect_cbor;
    }
  }
}

TEST(DevToolsSessionValidateMessageTest,
     ChildSession_ResponseIdDiffersFromCallId_Invalid) {
  const std::string json =
      "{\"id\": 2, \"result\": {}, \"sessionId\": \"session1\"}";
  EXPECT_FALSE(DevToolsSession::ValidateMessage("session1", 1, ToVector(json),
                                                /*expect_cbor=*/false));
  EXPECT_FALSE(DevToolsSession::ValidateMessage("session1", 1, JsonToCbor(json),
                                                /*expect_cbor=*/true));
  // The same message is valid for the call id 2.
  EXPECT_TRUE(DevToolsSession::ValidateMessage("session1", 2, ToVector(json),
                                               /*expect_cbor=*/false));
  EXPECT_TRUE(DevToolsSession::ValidateMessage("session1", 2, JsonToCbor(json),
                                               /*expect_cbor=*/true));
}

TEST(DevToolsSessionValidateMessageTest, ResponseIdNotInt32_Invalid) {
  for (const char* json : {
           "{\"id\": \"1\", \"result\": {}}",
           "{\"id\": 1.5, \"result\": {}}",
           "{\"id\": null, \"result\": {}}",
           "{\"id\": true, \"result\": {}}",
           "{\"id\": {}, \"result\": {}}",
           "{\"id\": [1], \"result\": {}}",
           "{\"id\": {\"id\": 1}, \"result\": {}}",
           // 2^32 + 1. A client that keeps only the low 32 bits reads 1.
           "{\"id\": 4294967297, \"result\": {}}",
       }) {
    for (const bool expect_cbor : {false, true}) {
      std::vector<uint8_t> message =
          expect_cbor ? JsonToCbor(json) : ToVector(json);
      EXPECT_FALSE(
          DevToolsSession::ValidateMessage("", 1, message, expect_cbor))
          << json << " expect_cbor=" << expect_cbor;
    }
  }
}

TEST(DevToolsSessionValidateMessageTest, ResponseDuplicateId_Invalid) {
  // A client that uses the last duplicate key and a client that uses the first
  // duplicate key read different values.
  for (const char* json : {
           "{\"id\": 1, \"id\": 2, \"result\": {}}",
           "{\"id\": 2, \"id\": 1, \"result\": {}}",
           "{\"id\": 1, \"result\": {}, \"id\": 2}",
           "{\"id\": 1, \"id\": 1, \"result\": {}}",
           // The JSON parser decodes the escape, so this key is also `id`.
           "{\"id\": 1, \"\\u0069d\": 2, \"result\": {}}",
       }) {
    for (const bool expect_cbor : {false, true}) {
      std::vector<uint8_t> message =
          expect_cbor ? JsonToCbor(json) : ToVector(json);
      EXPECT_FALSE(
          DevToolsSession::ValidateMessage("", 1, message, expect_cbor))
          << json << " expect_cbor=" << expect_cbor;
    }
  }
}

TEST(DevToolsSessionValidateMessageTest, ResponseEscapedIdKey) {
  // The JSON parser decodes the escape, so the key is `id`.
  const std::string json = "{\"\\u0069d\": 2, \"result\": {}}";
  EXPECT_FALSE(DevToolsSession::ValidateMessage("", 1, ToVector(json),
                                                /*expect_cbor=*/false));
  EXPECT_TRUE(DevToolsSession::ValidateMessage("", 2, ToVector(json),
                                               /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest, ResponseIntegralNumberId_Valid) {
  // The JSON parser and a JSON client read these numbers as the integer 1.
  for (const char* json :
       {"{\"id\": 1.0, \"result\": {}}", "{\"id\": 1e0, \"result\": {}}"}) {
    EXPECT_TRUE(DevToolsSession::ValidateMessage("", 1, ToVector(json),
                                                 /*expect_cbor=*/false))
        << json;
    EXPECT_FALSE(DevToolsSession::ValidateMessage("", 2, ToVector(json),
                                                  /*expect_cbor=*/false))
        << json;
  }
}

TEST(DevToolsSessionValidateMessageTest, ResponseNestedId) {
  // An `id` in the result is not the id of the response.
  const std::string nested_only = "{\"result\": {\"id\": 1}}";
  const std::string nested_and_top_level =
      "{\"id\": 1, \"result\": {\"id\": 2}}";
  for (const bool expect_cbor : {false, true}) {
    EXPECT_FALSE(DevToolsSession::ValidateMessage(
        "", 1, expect_cbor ? JsonToCbor(nested_only) : ToVector(nested_only),
        expect_cbor))
        << "expect_cbor=" << expect_cbor;
    EXPECT_TRUE(DevToolsSession::ValidateMessage(
        "", 1,
        expect_cbor ? JsonToCbor(nested_and_top_level)
                    : ToVector(nested_and_top_level),
        expect_cbor))
        << "expect_cbor=" << expect_cbor;
    EXPECT_FALSE(DevToolsSession::ValidateMessage(
        "", 2,
        expect_cbor ? JsonToCbor(nested_and_top_level)
                    : ToVector(nested_and_top_level),
        expect_cbor))
        << "expect_cbor=" << expect_cbor;
  }
}

TEST(DevToolsSessionValidateMessageTest, CborResponseDoubleId_Invalid) {
  // {"id": 1.0, "result": {}} with `id` as a CBOR DOUBLE. A client that
  // converts the message to JSON reads the integer 1.
  std::vector<uint8_t> cbor;
  crdtp::cbor::EnvelopeEncoder envelope;
  envelope.EncodeStart(&cbor);
  cbor.push_back(crdtp::cbor::EncodeIndefiniteLengthMapStart());
  crdtp::cbor::EncodeString8(crdtp::SpanFrom("id"), &cbor);
  crdtp::cbor::EncodeDouble(1.0, &cbor);
  AppendEmptyResult(&cbor);
  cbor.push_back(crdtp::cbor::EncodeStop());
  EXPECT_TRUE(envelope.EncodeStop(&cbor));

  EXPECT_FALSE(
      DevToolsSession::ValidateMessage("", 1, cbor, /*expect_cbor=*/true));
}

TEST(DevToolsSessionValidateMessageTest, CborResponseString16IdKey_Invalid) {
  const uint16_t kId16[] = {'i', 'd'};

  // {u"id": 1, "result": {}}. The only `id` key is a STRING16.
  {
    std::vector<uint8_t> cbor;
    crdtp::cbor::EnvelopeEncoder envelope;
    envelope.EncodeStart(&cbor);
    cbor.push_back(crdtp::cbor::EncodeIndefiniteLengthMapStart());
    crdtp::cbor::EncodeString16(crdtp::span<uint16_t>(kId16, std::size(kId16)),
                                &cbor);
    crdtp::cbor::EncodeInt32(1, &cbor);
    AppendEmptyResult(&cbor);
    cbor.push_back(crdtp::cbor::EncodeStop());
    EXPECT_TRUE(envelope.EncodeStop(&cbor));

    EXPECT_FALSE(
        DevToolsSession::ValidateMessage("", 1, cbor, /*expect_cbor=*/true));
  }
  // {"id": 1, u"id": 2, "result": {}}. A client that reads STRING16 keys can
  // read 2.
  {
    std::vector<uint8_t> cbor;
    crdtp::cbor::EnvelopeEncoder envelope;
    envelope.EncodeStart(&cbor);
    cbor.push_back(crdtp::cbor::EncodeIndefiniteLengthMapStart());
    crdtp::cbor::EncodeString8(crdtp::SpanFrom("id"), &cbor);
    crdtp::cbor::EncodeInt32(1, &cbor);
    crdtp::cbor::EncodeString16(crdtp::span<uint16_t>(kId16, std::size(kId16)),
                                &cbor);
    crdtp::cbor::EncodeInt32(2, &cbor);
    AppendEmptyResult(&cbor);
    cbor.push_back(crdtp::cbor::EncodeStop());
    EXPECT_TRUE(envelope.EncodeStop(&cbor));

    EXPECT_FALSE(
        DevToolsSession::ValidateMessage("", 1, cbor, /*expect_cbor=*/true));
  }
}

TEST(DevToolsSessionValidateMessageTest, CborResponseInvalidUtf8IdKey_Invalid) {
  // {"id": 1, "\x80id": 2, "result": {}}. A client that drops the ill-formed
  // byte reads a second `id` key.
  std::vector<uint8_t> cbor;
  crdtp::cbor::EnvelopeEncoder envelope;
  envelope.EncodeStart(&cbor);
  cbor.push_back(crdtp::cbor::EncodeIndefiniteLengthMapStart());
  crdtp::cbor::EncodeString8(crdtp::SpanFrom("id"), &cbor);
  crdtp::cbor::EncodeInt32(1, &cbor);
  crdtp::cbor::EncodeString8(crdtp::SpanFrom("\x80id"), &cbor);
  crdtp::cbor::EncodeInt32(2, &cbor);
  AppendEmptyResult(&cbor);
  cbor.push_back(crdtp::cbor::EncodeStop());
  EXPECT_TRUE(envelope.EncodeStop(&cbor));

  EXPECT_FALSE(
      DevToolsSession::ValidateMessage("", 1, cbor, /*expect_cbor=*/true));
}

TEST(DevToolsSessionValidateMessageTest, RootSession_HasSessionId_Invalid) {
  std::vector<uint8_t> message =
      ToVector("{\"id\": 1, \"sessionId\": \"123\", \"result\": {}}");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("", 1, message,
                                                /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest,
     ChildSession_ValidMatchingSessionId_NoIdExpected) {
  std::vector<uint8_t> message = ToVector(
      "{\"method\": \"Page.loadEventFired\", \"sessionId\": \"session1\"}");
  EXPECT_TRUE(DevToolsSession::ValidateMessage("session1", std::nullopt,
                                               message,
                                               /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest,
     ChildSession_ValidMatchingSessionId_IdExpected) {
  std::vector<uint8_t> message =
      ToVector("{\"id\": 1, \"result\": {}, \"sessionId\": \"session1\"}");
  EXPECT_TRUE(DevToolsSession::ValidateMessage("session1", 1, message,
                                               /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest,
     ChildSession_MissingSessionId_Invalid) {
  std::vector<uint8_t> message = ToVector("{\"id\": 1, \"result\": {}}");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("session1", 1, message,
                                                /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest,
     ChildSession_MismatchingSessionId_Invalid) {
  std::vector<uint8_t> message =
      ToVector("{\"id\": 1, \"result\": {}, \"sessionId\": \"session2\"}");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("session1", 1, message,
                                                /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest,
     ChildSession_NoIdExpected_HasId_Invalid) {
  std::vector<uint8_t> message = ToVector(
      "{\"id\": 1, \"method\": \"Page.loadEventFired\", \"sessionId\": "
      "\"session1\"}");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("session1", std::nullopt,
                                                message,
                                                /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest,
     ChildSession_DuplicateSessionId_Invalid) {
  std::vector<uint8_t> message = ToVector(
      "{\"id\": 1, \"result\": {}, \"sessionId\": \"session1\", \"sessionId\": "
      "\"session1\"}");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("session1", 1, message,
                                                /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest,
     ChildSession_DuplicateMismatchingSessionId_Invalid) {
  std::vector<uint8_t> message = ToVector(
      "{\"id\": 1, \"result\": {}, \"sessionId\": \"session1\", \"sessionId\": "
      "\"session2\"}");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("session1", 1, message,
                                                /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest, CborMessage_ExpectCborFalse_Invalid) {
  std::vector<uint8_t> message =
      JsonToCbor("{\"method\": \"Page.loadEventFired\"}");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest, JsonMessage_ExpectCborTrue_Invalid) {
  std::vector<uint8_t> message =
      ToVector("{\"method\": \"Page.loadEventFired\"}");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                /*expect_cbor=*/true));
}

TEST(DevToolsSessionValidateMessageTest, BrowserOnlyDomainEvent_Invalid) {
  for (const char* method : {
           "Autofill.addressFormFilled",
           "BackgroundService.recordingStateChanged",
           "BluetoothEmulation.gattOperationReceived",
           "Browser.downloadWillBegin",
           "Cast.sinksUpdated",
           "DeviceAccess.deviceRequestPrompted",
           "DigitalCredentials.request",
           "Extensions.event",
           "FedCm.dialogShown",
           "Fetch.authRequired",
           "Fetch.requestPaused",
           "FindInPage.event",
           "Input.dragIntercepted",
           "NativeProfiling.event",
           "PWA.event",
           "Security.visibleSecurityStateChanged",
           "ServiceWorker.workerRegistrationUpdated",
           "SmartCardEmulation.statusRequested",
           "SystemInfo.event",
           "Target.attachedToTarget",
           "Tethering.accepted",
           "Tracing.tracingComplete",
           "VisualDebugger.frameResponse",
           "WebAuthn.credentialAdded",
           "WindowManager.event",
       }) {
    for (const bool expect_cbor : {false, true}) {
      const std::string json =
          std::string("{\"method\": \"") + method + "\", \"params\": {}}";
      std::vector<uint8_t> message =
          expect_cbor ? JsonToCbor(json) : ToVector(json);
      EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                    expect_cbor))
          << method << " expect_cbor=" << expect_cbor;
    }
  }
}

TEST(DevToolsSessionValidateMessageTest,
     ChildSession_BrowserOnlyDomainEvent_Invalid) {
  for (const char* method :
       {"Target.detachedFromTarget", "Fetch.requestPaused"}) {
    std::vector<uint8_t> message =
        ToVector(std::string("{\"method\": \"") + method +
                 "\", \"params\": {}, \"sessionId\": \"session1\"}");
    EXPECT_FALSE(DevToolsSession::ValidateMessage("session1", std::nullopt,
                                                  message,
                                                  /*expect_cbor=*/false))
        << method;
  }
}

TEST(DevToolsSessionValidateMessageTest,
     BrowserOnlyDomainMethodInResponse_Invalid) {
  std::vector<uint8_t> message = ToVector(
      "{\"id\": 1, \"method\": \"Target.attachedToTarget\", \"params\": {}}");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("", 1, message,
                                                /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest, EscapedBrowserOnlyDomain_Invalid) {
  std::vector<uint8_t> message =
      ToVector("{\"method\": \"\\u0054arget.attachedToTarget\"}");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest, DuplicateMethod_Invalid) {
  std::vector<uint8_t> message = ToVector(
      "{\"method\": \"Page.loadEventFired\", \"method\": "
      "\"Target.attachedToTarget\"}");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest, NonStringMethod_Invalid) {
  std::vector<uint8_t> message = ToVector("{\"method\": 1}");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                /*expect_cbor=*/false));
}

TEST(DevToolsSessionValidateMessageTest, NonAsciiMethod_Invalid) {
  // ConvertJSONToCBOR encodes a string with a non-ASCII character as STRING16.
  for (const char* json : {"{\"method\": \"Page.loadEventFired\\u0100\"}",
                           "{\"method\": \"Page.loadEventFired\\u00e9\"}"}) {
    for (const bool expect_cbor : {false, true}) {
      std::vector<uint8_t> message =
          expect_cbor ? JsonToCbor(json) : ToVector(json);
      EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                    expect_cbor))
          << json << " expect_cbor=" << expect_cbor;
    }
  }
}

TEST(DevToolsSessionValidateMessageTest, CborString8AsciiMethod_Valid) {
  std::vector<uint8_t> message =
      CborMessageWithString8Method("Page.loadEventFired");
  EXPECT_TRUE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                               /*expect_cbor=*/true));
}

TEST(DevToolsSessionValidateMessageTest, CborString8NonAsciiMethod_Invalid) {
  // The method is a STRING8 value with well-formed multi-byte UTF-8 (U+0100).
  std::vector<uint8_t> message =
      CborMessageWithString8Method("Page.loadEventFired\xc4\x80");
  EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                /*expect_cbor=*/true));
}

TEST(DevToolsSessionValidateMessageTest,
     BrowserOnlyEventInSharedDomain_Invalid) {
  for (const char* method : {
           "Emulation.screenOrientationLockChanged",
           "Inspector.detached",
           "Inspector.targetCrashed",
           "Inspector.targetReloadedAfterCrash",
           "Network.deviceBoundSessionEventOccurred",
           "Network.deviceBoundSessionsAdded",
           "Network.policyUpdated",
           "Network.reportingApiEndpointsChangedForOrigin",
           "Network.reportingApiReportAdded",
           "Network.reportingApiReportUpdated",
           "Network.requestIntercepted",
           "Network.requestWillBeSentExtraInfo",
           "Network.responseReceivedEarlyHints",
           "Network.responseReceivedExtraInfo",
           "Network.signedExchangeReceived",
           "Network.subresourceWebBundleInnerResponseError",
           "Network.subresourceWebBundleInnerResponseParsed",
           "Network.subresourceWebBundleMetadataError",
           "Network.subresourceWebBundleMetadataReceived",
           "Network.trustTokenOperationDone",
           "Overlay.inspectPanelShowRequested",
           "Overlay.inspectedElementWindowRestored",
           "Page.backForwardCacheNotUsed",
           "Page.colorPicked",
           "Page.downloadProgress",
           "Page.downloadWillBegin",
           "Page.frameStartedLoading",
           "Page.frameStartedNavigating",
           "Page.frameStoppedLoading",
           "Page.interstitialHidden",
           "Page.interstitialShown",
           "Page.javascriptDialogClosed",
           "Page.javascriptDialogOpening",
           "Page.navigationRequested",
           "Page.screencastFrame",
           "Page.screencastVisibilityChanged",
           "Preload.prefetchStatusUpdated",
           "Preload.preloadEnabledStateUpdated",
           "Preload.prerenderStatusUpdated",
       }) {
    for (const bool expect_cbor : {false, true}) {
      const std::string json =
          std::string("{\"method\": \"") + method + "\", \"params\": {}}";
      std::vector<uint8_t> message =
          expect_cbor ? JsonToCbor(json) : ToVector(json);
      EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                    expect_cbor))
          << method << " expect_cbor=" << expect_cbor;
    }
  }
}

TEST(DevToolsSessionValidateMessageTest,
     MissingOrMalformedMethodInNotification_Invalid) {
  for (const char* json : {
           "{\"params\": {}}",
           "{\"method\": \"\"}",
           "{\"method\": \"TargetLike.eventFired\"}",
           "{\"method\": \"Unknown.event\"}",
           "{\"method\": \"Storage.indexedDBContentUpdated\"}",
           "{\"method\": \"Page\"}",
           "{\"method\": \"Page.\"}",
           "{\"method\": \".loadEventFired\"}",
           "{\"method\": \"Page.unknownEvent\"}",
       }) {
    for (const bool expect_cbor : {false, true}) {
      std::vector<uint8_t> message =
          expect_cbor ? JsonToCbor(json) : ToVector(json);
      EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                    expect_cbor))
          << json << " expect_cbor=" << expect_cbor;
    }
  }
}

TEST(DevToolsSessionValidateMessageTest,
     NotificationWithResponseFields_Invalid) {
  for (const char* json :
       {"{\"method\": \"Page.loadEventFired\", \"result\": {}}",
        "{\"method\": \"Page.loadEventFired\", \"error\": {}}"}) {
    for (const bool expect_cbor : {false, true}) {
      std::vector<uint8_t> message =
          expect_cbor ? JsonToCbor(json) : ToVector(json);
      EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                    expect_cbor))
          << json << " expect_cbor=" << expect_cbor;
    }
  }
}

TEST(DevToolsSessionValidateMessageTest,
     ResponseWithNotificationFields_Invalid) {
  for (const char* json :
       {"{\"id\": 1, \"method\": \"Fetch.requestPaused\", \"result\": {}}",
        "{\"method\": \"Fetch.requestPaused\", \"params\": {}}",
        "{\"id\": 1, \"result\": {}, \"params\": {}}"}) {
    for (const bool expect_cbor : {false, true}) {
      std::vector<uint8_t> message =
          expect_cbor ? JsonToCbor(json) : ToVector(json);
      EXPECT_FALSE(
          DevToolsSession::ValidateMessage("", 1, message, expect_cbor))
          << json << " expect_cbor=" << expect_cbor;
    }
  }
}

TEST(DevToolsSessionValidateMessageTest, NestedMethodInResponseResult_Valid) {
  const std::string json = "{\"id\": 1, \"result\": {\"method\": \"GET\"}}";
  EXPECT_TRUE(DevToolsSession::ValidateMessage("", 1, ToVector(json),
                                               /*expect_cbor=*/false));
  EXPECT_TRUE(DevToolsSession::ValidateMessage("", 1, JsonToCbor(json),
                                               /*expect_cbor=*/true));
}

TEST(DevToolsSessionValidateMessageTest, String16TopLevelKeyInCbor_Invalid) {
  std::vector<uint8_t> cbor;
  crdtp::cbor::EnvelopeEncoder envelope;
  envelope.EncodeStart(&cbor);
  cbor.push_back(crdtp::cbor::EncodeIndefiniteLengthMapStart());
  crdtp::cbor::EncodeString8(crdtp::SpanFrom("method"), &cbor);
  crdtp::cbor::EncodeString8(crdtp::SpanFrom("Page.loadEventFired"), &cbor);
  const uint16_t kMethod16[] = {'m', 'e', 't', 'h', 'o', 'd'};
  crdtp::cbor::EncodeString16(
      crdtp::span<uint16_t>(kMethod16, std::size(kMethod16)), &cbor);
  crdtp::cbor::EncodeString8(crdtp::SpanFrom("Fetch.requestPaused"), &cbor);
  cbor.push_back(crdtp::cbor::EncodeStop());
  EXPECT_TRUE(envelope.EncodeStop(&cbor));

  EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, cbor,
                                                /*expect_cbor=*/true));
}

TEST(DevToolsSessionValidateMessageTest, AllowedRendererNotifications_Valid) {
  for (const char* method : {
           "Accessibility.loadComplete",
           "Animation.animationStarted",
           "Audits.issueAdded",
           "CSS.styleSheetAdded",
           "Console.messageAdded",
           "DOM.documentUpdated",
           "DOMStorage.domStorageItemsCleared",
           "Debugger.paused",
           "Emulation.virtualTimeBudgetExpired",
           "HeapProfiler.resetProfiles",
           "Inspector.workerScriptLoaded",
           "LayerTree.layerPainted",
           "Log.entryAdded",
           "Media.playerCreated",
           "Network.webSocketCreated",
           "Overlay.inspectNodeRequested",
           "Page.loadEventFired",
           "Performance.metrics",
           "PerformanceTimeline.timelineEventAdded",
           "Preload.ruleSetUpdated",
           "Profiler.consoleProfileStarted",
           "Runtime.consoleAPICalled",
           "WebAudio.contextCreated",
           "WebMCP.toolsAdded",
       }) {
    for (const bool expect_cbor : {false, true}) {
      const std::string json =
          std::string("{\"method\": \"") + method + "\", \"params\": {}}";
      std::vector<uint8_t> message =
          expect_cbor ? JsonToCbor(json) : ToVector(json);
      EXPECT_TRUE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                   expect_cbor))
          << method << " expect_cbor=" << expect_cbor;
    }
  }
}

// ---- Typed Network reports of a session without a NetworkHandler ----

class RecordingDevToolsClient : public DevToolsAgentHostClient {
 public:
  const std::vector<std::string>& messages() const { return messages_; }

  // DevToolsAgentHostClient:
  void DispatchProtocolMessage(DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override {
    messages_.emplace_back(base::as_string_view(message));
  }
  void AgentHostClosed(DevToolsAgentHost* agent_host) override {}

 private:
  std::vector<std::string> messages_;
};

blink::mojom::DevToolsNetworkEventPtr MakeResponseReceivedReport() {
  auto response = blink::mojom::DevToolsRendererResponse::New();
  response->url = GURL("https://a.test/module.js");
  response->status_code = 200;
  response->status_text = "OK";
  response->mime_type = "text/javascript";
  response->original_request_id = "other";
  auto report = blink::mojom::DevToolsRendererResponseReceived::New();
  report->request_id = "1";
  report->resource_type = blink::mojom::DevToolsRendererResourceType::kScript;
  report->response = std::move(response);
  return blink::mojom::DevToolsNetworkEvent::NewResponseReceived(
      std::move(report));
}

// A session without a NetworkHandler ignores ReportNetworkEvent().
TEST(DevToolsSessionReportNetworkEventTest,
     SessionWithoutNetworkHandlerIgnoresReport) {
  base::test::ScopedFeatureList feature_list(
      network::features::kDevToolsNetworkEventsInBrowser);
  RecordingDevToolsClient client;
  DevToolsSession session(&client,
                          DevToolsSession::Mode::kDoesNotSupportTabTarget);
  blink::mojom::DevToolsSessionHost& host = session;

  host.ReportNetworkEvent(MakeResponseReceivedReport());
  EXPECT_TRUE(client.messages().empty());
}

// A renderer sends the reports only when the feature is on. Without the
// feature, the session ignores a report.
TEST(DevToolsSessionReportNetworkEventTest, IgnoresReportWithoutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      network::features::kDevToolsNetworkEventsInBrowser);
  RecordingDevToolsClient client;
  DevToolsSession session(&client,
                          DevToolsSession::Mode::kDoesNotSupportTabTarget);
  blink::mojom::DevToolsSessionHost& host = session;

  host.ReportNetworkEvent(MakeResponseReceivedReport());
  EXPECT_TRUE(client.messages().empty());
}

// With kDevToolsNetworkEventsInBrowser enabled, ValidateMessage rejects
// renderer-sent Network lifecycle notifications and allows other Network
// notifications.
TEST(DevToolsSessionValidateMessageTest,
     RejectsNetworkLifecycleEventsWithFeature) {
  base::test::ScopedFeatureList feature_list(
      network::features::kDevToolsNetworkEventsInBrowser);
  for (const char* method :
       {"Network.requestWillBeSent", "Network.requestWillBeSentExtraInfo",
        "Network.responseReceived", "Network.responseReceivedExtraInfo",
        "Network.responseReceivedEarlyHints", "Network.dataReceived",
        "Network.loadingFinished", "Network.loadingFailed",
        "Network.resourceChangedPriority", "Network.requestServedFromCache"}) {
    for (const bool expect_cbor : {false, true}) {
      const std::string json =
          base::StrCat({"{\"method\": \"", method, "\", \"params\": {}}"});
      std::vector<uint8_t> message =
          expect_cbor ? JsonToCbor(json) : ToVector(json);
      EXPECT_FALSE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                    expect_cbor))
          << method << " expect_cbor=" << expect_cbor;
    }
  }
  for (const char* method :
       {"Network.webSocketCreated", "Network.eventSourceMessageReceived",
        "Page.loadEventFired", "Runtime.consoleAPICalled"}) {
    for (const bool expect_cbor : {false, true}) {
      const std::string json =
          base::StrCat({"{\"method\": \"", method, "\", \"params\": {}}"});
      std::vector<uint8_t> message =
          expect_cbor ? JsonToCbor(json) : ToVector(json);
      EXPECT_TRUE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                   expect_cbor))
          << method << " expect_cbor=" << expect_cbor;
    }
  }
}

// Without kDevToolsNetworkEventsInBrowser, ValidateMessage accepts renderer
// Network lifecycle notifications.
TEST(DevToolsSessionValidateMessageTest,
     AcceptsNetworkLifecycleEventsWithoutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      network::features::kDevToolsNetworkEventsInBrowser);
  for (const char* method :
       {"Network.requestWillBeSent", "Network.responseReceived",
        "Network.dataReceived", "Network.loadingFinished",
        "Network.loadingFailed", "Network.resourceChangedPriority",
        "Network.requestServedFromCache"}) {
    for (const bool expect_cbor : {false, true}) {
      const std::string json =
          base::StrCat({"{\"method\": \"", method, "\", \"params\": {}}"});
      std::vector<uint8_t> message =
          expect_cbor ? JsonToCbor(json) : ToVector(json);
      EXPECT_TRUE(DevToolsSession::ValidateMessage("", std::nullopt, message,
                                                   expect_cbor))
          << method << " expect_cbor=" << expect_cbor;
    }
  }
}

using DevToolsSessionRootClientTest = RenderViewHostImplTestHarness;

TEST_F(DevToolsSessionRootClientTest, FlattenedChildSession) {
  NavigateAndCommit(GURL("https://a.test/"));
  scoped_refptr<DevToolsAgentHost> page_host =
      DevToolsAgentHost::GetOrCreateFor(web_contents());
  scoped_refptr<DevToolsAgentHost> browser_host =
      DevToolsAgentHost::CreateForBrowser(
          /*tethering_task_runner=*/nullptr,
          DevToolsAgentHost::CreateServerSocketCallback());
  RecordingDevToolsClient client;
  ASSERT_TRUE(browser_host->AttachClient(&client));

  browser_host->DispatchProtocolMessage(
      &client, base::as_byte_span(base::StrCat(
                   {R"({"id": 1, "method": "Target.attachToTarget", )",
                    R"("params": {"flatten": true, "targetId": ")",
                    page_host->GetId(), R"("}})"})));
  ASSERT_FALSE(client.messages().empty());
  const std::optional<base::DictValue> response = base::JSONReader::ReadDict(
      client.messages().back(), base::JSON_PARSE_RFC);
  ASSERT_TRUE(response);
  const std::optional<std::string_view> session_id =
      response->FindStrByDottedPath("result.sessionId");
  ASSERT_TRUE(session_id) << client.messages().back();

  auto* browser_host_impl =
      static_cast<DevToolsAgentHostImpl*>(browser_host.get());
  DevToolsSession* root_session =
      browser_host_impl->GetSessionByIdForTesting(std::string());
  DevToolsSession* child_session =
      browser_host_impl->GetSessionByIdForTesting(std::string(*session_id));
  ASSERT_TRUE(root_session);
  ASSERT_TRUE(child_session);
  EXPECT_EQ(root_session->GetRootClient(), &client);
  EXPECT_NE(child_session->GetClient(), &client);
  EXPECT_EQ(child_session->GetRootClient(), &client);

  browser_host->DetachClient(&client);
}

// ---- Raw protocol notifications from a renderer ----

// A harness with a session of a frame target. The tests send protocol
// notifications to the session as the renderer of the frame does.
class DevToolsSessionRawNotificationTest
    : public RenderViewHostImplTestHarness {
 protected:
  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    NavigateAndCommit(GURL("https://a.test/"));
    agent_host_ = DevToolsAgentHost::GetOrCreateFor(web_contents());
    ASSERT_TRUE(agent_host_->AttachClient(&client_));
    session_ = static_cast<DevToolsAgentHostImpl*>(agent_host_.get())
                   ->GetSessionByIdForTesting(std::string());
    ASSERT_TRUE(session_);
  }

  void TearDown() override {
    session_ = nullptr;
    agent_host_->DetachClient(&client_);
    agent_host_ = nullptr;
    RenderViewHostImplTestHarness::TearDown();
  }

  // Sends `json` to the session as a protocol notification of the renderer.
  void SendNotification(const std::string& json) {
    auto message = blink::mojom::DevToolsMessage::New();
    message->data = mojo_base::BigBuffer(base::as_byte_span(json));
    static_cast<blink::mojom::DevToolsSessionHost*>(session_.get())
        ->DispatchProtocolNotification(std::move(message), nullptr);
  }

  void ReportNetworkEvent(blink::mojom::DevToolsNetworkEventPtr event) {
    static_cast<blink::mojom::DevToolsSessionHost*>(session_.get())
        ->ReportNetworkEvent(std::move(event));
  }

  protocol::NetworkHandler* network_handler() {
    std::vector<protocol::NetworkHandler*> handlers =
        protocol::NetworkHandler::ForAgentHost(
            static_cast<DevToolsAgentHostImpl*>(agent_host_.get()));
    return handlers.empty() ? nullptr : handlers.front();
  }

  // Returns the number of times that the browser terminated the renderer
  // for a bad message.
  int BadMessageCount() { return process()->bad_msg_count(); }

  const std::vector<std::string>& ClientMessages() {
    return client_.messages();
  }

 private:
  scoped_refptr<DevToolsAgentHost> agent_host_;
  RecordingDevToolsClient client_;
  raw_ptr<DevToolsSession> session_ = nullptr;
};

class DevToolsSessionRawNotificationFeatureOnTest
    : public DevToolsSessionRawNotificationTest {
 protected:
  DevToolsSessionRawNotificationFeatureOnTest() {
    feature_list_.InitAndEnableFeature(
        network::features::kDevToolsNetworkEventsInBrowser);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class DevToolsSessionRawNotificationFeatureOffTest
    : public DevToolsSessionRawNotificationTest {
 protected:
  DevToolsSessionRawNotificationFeatureOffTest() {
    feature_list_.InitAndDisableFeature(
        network::features::kDevToolsNetworkEventsInBrowser);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// With the feature, the browser process terminates a renderer that sends a
// Network lifecycle event as a protocol notification. The client does not
// get the event.
TEST_F(DevToolsSessionRawNotificationFeatureOnTest,
       KillsRendererForNetworkLifecycleEvent) {
  int expected_kills = 0;
  for (const char* method :
       {"Network.requestWillBeSent", "Network.requestWillBeSentExtraInfo",
        "Network.responseReceived", "Network.responseReceivedExtraInfo",
        "Network.responseReceivedEarlyHints", "Network.dataReceived",
        "Network.loadingFinished", "Network.loadingFailed",
        "Network.resourceChangedPriority", "Network.requestServedFromCache"}) {
    SendNotification(base::StrCat({"{\"method\": \"", method,
                                   "\", \"params\": {\"requestId\": \"1\"}}"}));
    EXPECT_EQ(++expected_kills, BadMessageCount()) << method;
  }
  EXPECT_TRUE(ClientMessages().empty());
}

// With the feature, a notification must have a method.
TEST_F(DevToolsSessionRawNotificationFeatureOnTest,
       KillsRendererForNotificationWithoutMethod) {
  SendNotification("{\"params\": {}}");
  EXPECT_EQ(1, BadMessageCount());
  EXPECT_TRUE(ClientMessages().empty());
}

TEST_F(DevToolsSessionRawNotificationFeatureOnTest,
       KillsRendererForDuplicateMethod) {
  SendNotification(
      "{\"method\": \"Page.loadEventFired\", \"method\": "
      "\"Network.responseReceived\"}");
  EXPECT_EQ(1, BadMessageCount());
  EXPECT_TRUE(ClientMessages().empty());
}

// The other notifications of a renderer go to the client, also the Network
// events that are not lifecycle events.
TEST_F(DevToolsSessionRawNotificationFeatureOnTest, ForwardsOtherEvents) {
  SendNotification("{\"method\": \"Page.loadEventFired\", \"params\": {}}");
  SendNotification(
      "{\"method\": \"Network.webSocketCreated\", \"params\": {}}");
  EXPECT_EQ(0, BadMessageCount());
  ASSERT_EQ(2u, ClientMessages().size());
  EXPECT_NE(std::string::npos, ClientMessages()[0].find("Page.loadEventFired"));
  EXPECT_NE(std::string::npos,
            ClientMessages()[1].find("Network.webSocketCreated"));
}

// Without the feature, the renderer sends the Network lifecycle events as
// protocol notifications.
TEST_F(DevToolsSessionRawNotificationFeatureOffTest,
       ForwardsNetworkLifecycleEvent) {
  SendNotification(
      "{\"method\": \"Network.responseReceived\", \"params\": {}}");
  EXPECT_EQ(0, BadMessageCount());
  EXPECT_EQ(1u, ClientMessages().size());
}

// With the feature, ReportNetworkEvent forwards to the attached NetworkHandler
// only when the Network domain is enabled.
TEST_F(DevToolsSessionRawNotificationFeatureOnTest,
       ForwardsReportNetworkEventToNetworkHandler) {
  protocol::NetworkHandler* handler = network_handler();
  ASSERT_TRUE(handler);

  // Ignored while Network is disabled.
  ReportNetworkEvent(MakeResponseReceivedReport());
  EXPECT_TRUE(ClientMessages().empty());

  // Forwarded once Network is enabled.
  handler->Enable(std::nullopt, std::nullopt, std::nullopt, std::nullopt,
                  std::nullopt);
  ReportNetworkEvent(MakeResponseReceivedReport());
  ASSERT_EQ(1u, ClientMessages().size());
  std::optional<base::DictValue> message =
      base::JSONReader::ReadDict(ClientMessages()[0], base::JSON_PARSE_RFC);
  ASSERT_TRUE(message);
  EXPECT_EQ("Network.responseReceived", *message->FindString("method"));
  EXPECT_EQ("1", *message->FindStringByDottedPath("params.requestId"));
  EXPECT_EQ("https://a.test/module.js",
            *message->FindStringByDottedPath("params.response.url"));
}

// Without the feature, ReportNetworkEvent is ignored even when NetworkHandler
// is attached and enabled.
TEST_F(DevToolsSessionRawNotificationFeatureOffTest,
       IgnoresReportNetworkEventWhenFeatureDisabled) {
  protocol::NetworkHandler* handler = network_handler();
  ASSERT_TRUE(handler);
  handler->Enable(std::nullopt, std::nullopt, std::nullopt, std::nullopt,
                  std::nullopt);
  ReportNetworkEvent(MakeResponseReceivedReport());
  EXPECT_TRUE(ClientMessages().empty());
}

}  // namespace
}  // namespace content

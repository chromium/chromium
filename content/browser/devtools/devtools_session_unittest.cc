// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/devtools_session.h"

#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/strings/string_number_conversions.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/inspector_protocol/crdtp/cbor.h"
#include "third_party/inspector_protocol/crdtp/json.h"
#include "third_party/inspector_protocol/crdtp/span.h"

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
           "Network.requestWillBeSent",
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

}  // namespace
}  // namespace content

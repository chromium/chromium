// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/indexeddb/inspector_indexed_db_agent.h"

#include <limits>
#include <memory>
#include <optional>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/indexeddb/indexeddb_key.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/inspector/inspected_frames.h"
#include "third_party/blink/renderer/core/inspector/protocol/indexed_db.h"
#include "third_party/blink/renderer/core/inspector/protocol/protocol.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"

namespace blink {
namespace {

class RecordingRequestDataCallback
    : public protocol::IndexedDB::Backend::RequestDataCallback {
 public:
  explicit RecordingRequestDataCallback(
      std::optional<protocol::Response>* response_out)
      : response_out_(response_out) {}

  void sendSuccess(
      std::unique_ptr<protocol::Array<protocol::IndexedDB::DataEntry>>,
      bool) override {
    *response_out_ = protocol::Response::Success();
  }

  void sendFailure(const protocol::Response& response) override {
    *response_out_ = response;
  }

  void fallThrough() override {}

 private:
  raw_ptr<std::optional<protocol::Response>> response_out_;
};

std::unique_ptr<protocol::IndexedDB::Key> MakeNumberKey(double value) {
  return protocol::IndexedDB::Key::create()
      .setType(protocol::IndexedDB::Key::TypeEnum::Number)
      .setNumber(value)
      .build();
}

std::unique_ptr<protocol::IndexedDB::Key> MakeDateKey(double value) {
  return protocol::IndexedDB::Key::create()
      .setType(protocol::IndexedDB::Key::TypeEnum::Date)
      .setDate(value)
      .build();
}

std::unique_ptr<protocol::IndexedDB::Key> MakeArrayKey(
    std::unique_ptr<protocol::IndexedDB::Key> elem) {
  auto array = std::make_unique<protocol::Array<protocol::IndexedDB::Key>>();
  array->emplace_back(std::move(elem));
  return protocol::IndexedDB::Key::create()
      .setType(protocol::IndexedDB::Key::TypeEnum::Array)
      .setArray(std::move(array))
      .build();
}

std::unique_ptr<protocol::IndexedDB::KeyRange> MakeLowerOnlyRange(
    std::unique_ptr<protocol::IndexedDB::Key> lower,
    bool lower_open = false,
    bool upper_open = true) {
  return protocol::IndexedDB::KeyRange::create()
      .setLower(std::move(lower))
      .setLowerOpen(lower_open)
      .setUpperOpen(upper_open)
      .build();
}

class InspectorIndexedDBAgentTest : public PageTestBase {
 protected:
  void SetUp() override {
    PageTestBase::SetUp();
    auto* inspected_frames = MakeGarbageCollected<InspectedFrames>(&GetFrame());
    agent_ = MakeGarbageCollected<InspectorIndexedDBAgent>(inspected_frames,
                                                           nullptr);
  }

  void TearDown() override {
    agent_ = nullptr;
    PageTestBase::TearDown();
  }

  protocol::Response CallRequestData(
      std::unique_ptr<protocol::IndexedDB::KeyRange> key_range) {
    std::optional<protocol::Response> response;
    agent_->requestData(
        /*security_origin=*/"https://nonexistent.example",
        /*storage_key=*/std::nullopt,
        /*storage_bucket=*/nullptr, "db", "store",
        /*index_name=*/std::nullopt, /*skip_count=*/0, /*page_size=*/10,
        std::move(key_range),
        std::make_unique<RecordingRequestDataCallback>(&response));
    EXPECT_TRUE(response.has_value());
    return *response;
  }

 private:
  Persistent<InspectorIndexedDBAgent> agent_;
};

TEST_F(InspectorIndexedDBAgentTest, ValidatesNumericAndDateKeysPerSpec) {
  const double kNaN = std::numeric_limits<double>::quiet_NaN();
  const double kInf = std::numeric_limits<double>::infinity();

  // NaN number keys and non-finite date keys are invalid.
  EXPECT_EQ(CallRequestData(MakeLowerOnlyRange(MakeNumberKey(kNaN))).Code(),
            crdtp::DispatchCode::INVALID_PARAMS);
  EXPECT_EQ(
      CallRequestData(MakeLowerOnlyRange(MakeArrayKey(MakeNumberKey(kNaN))))
          .Code(),
      crdtp::DispatchCode::INVALID_PARAMS);
  EXPECT_EQ(CallRequestData(MakeLowerOnlyRange(MakeDateKey(kNaN))).Code(),
            crdtp::DispatchCode::INVALID_PARAMS);
  EXPECT_EQ(CallRequestData(MakeLowerOnlyRange(MakeDateKey(kInf))).Code(),
            crdtp::DispatchCode::INVALID_PARAMS);
  EXPECT_EQ(CallRequestData(MakeLowerOnlyRange(MakeDateKey(-kInf))).Code(),
            crdtp::DispatchCode::INVALID_PARAMS);

  // +/-Infinity are valid IndexedDB number keys, so validation passes and the
  // call proceeds to frame lookup (which fails with SERVER_ERROR here).
  EXPECT_EQ(CallRequestData(MakeLowerOnlyRange(MakeNumberKey(kInf))).Code(),
            crdtp::DispatchCode::SERVER_ERROR);
  EXPECT_EQ(CallRequestData(MakeLowerOnlyRange(MakeNumberKey(-kInf))).Code(),
            crdtp::DispatchCode::SERVER_ERROR);
}

TEST_F(InspectorIndexedDBAgentTest, RejectsExcessiveArrayKeyDepth) {
  std::unique_ptr<protocol::IndexedDB::Key> key = MakeNumberKey(1.0);
  for (size_t i = 0; i < IndexedDBKey::kMaximumDepth; ++i) {
    key = MakeArrayKey(std::move(key));
  }
  // Depth == kMaximumDepth (2000 nested arrays) is valid.
  EXPECT_EQ(CallRequestData(MakeLowerOnlyRange(std::move(key))).Code(),
            crdtp::DispatchCode::SERVER_ERROR);

  std::unique_ptr<protocol::IndexedDB::Key> too_deep = MakeNumberKey(1.0);
  for (size_t i = 0; i < IndexedDBKey::kMaximumDepth + 1; ++i) {
    too_deep = MakeArrayKey(std::move(too_deep));
  }
  EXPECT_EQ(CallRequestData(MakeLowerOnlyRange(std::move(too_deep))).Code(),
            crdtp::DispatchCode::INVALID_PARAMS);
}

}  // namespace
}  // namespace blink

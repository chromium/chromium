// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/ttc/core/tool_serialization.h"

#include <utility>

#include "base/values.h"
#include "components/actor/public/mojom/actor_types.mojom-shared.h"
#include "components/ttc/app/public/tool_types.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {
namespace {

TEST(ToolSerializationTest, EmptySuccessGetsOkStatus) {
  EXPECT_EQ(SerializeToolResponseTextOnly(ToolResponse::Success()),
            base::DictValue().Set("status", "ok"));
}

TEST(ToolSerializationTest, SuccessWithFieldsGetsOkStatus) {
  EXPECT_EQ(SerializeToolResponseTextOnly(
                ToolResponse::Success(base::DictValue().Set("width", 2))),
            base::DictValue().Set("width", 2).Set("status", "ok"));
}

TEST(ToolSerializationTest, SuccessPreservesExistingStatus) {
  EXPECT_EQ(SerializeToolResponseTextOnly(ToolResponse::Success(
                base::DictValue().Set("status", "no_active_pointer"))),
            base::DictValue().Set("status", "no_active_pointer"));
}

TEST(ToolSerializationTest, SuccessOmitsVisualContent) {
  VisualContent visual_content;
  visual_content.image_data = {1, 2, 3};
  visual_content.mime_type = "image/jpeg";

  EXPECT_EQ(SerializeToolResponseTextOnly(ToolResponse::Success(
                base::DictValue().Set("width", 10), std::move(visual_content))),
            base::DictValue().Set("width", 10).Set("status", "ok"));
}

TEST(ToolSerializationTest, ErrorWithCodeAndMessage) {
  EXPECT_EQ(
      SerializeToolResponseTextOnly(ToolResponse::Error(
          actor::mojom::ActionResultCode::kElementOffscreen, "offscreen")),
      base::DictValue().Set(
          "error",
          base::DictValue()
              .Set("code",
                   static_cast<int>(
                       actor::mojom::ActionResultCode::kElementOffscreen))
              .Set("message", "offscreen")));
}

TEST(ToolSerializationTest, ErrorWithCodeOnly) {
  EXPECT_EQ(
      SerializeToolResponseTextOnly(
          ToolResponse::Error(actor::mojom::ActionResultCode::kToolUnknown)),
      base::DictValue().Set(
          "error",
          base::DictValue().Set(
              "code",
              static_cast<int>(actor::mojom::ActionResultCode::kToolUnknown))));
}

TEST(ToolSerializationTest, ErrorWithMessageOnly) {
  EXPECT_EQ(
      SerializeToolResponseTextOnly(ToolResponse::Error("something failed")),
      base::DictValue().Set(
          "error", base::DictValue().Set("message", "something failed")));
}

}  // namespace
}  // namespace ttc

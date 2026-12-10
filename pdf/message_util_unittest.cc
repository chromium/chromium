// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "pdf/message_util.h"

#include "base/test/values_test_util.h"
#include "base/values.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace chrome_pdf {

TEST(PrepareReplyMessageTest, BasicReply) {
  base::DictValue message;
  message.Set("type", "typeBasic");
  message.Set("messageId", "messageIdBasic");

  base::DictValue reply = PrepareReplyMessage(message);

  EXPECT_EQ("typeBasicReply", reply.FindStr("type"));

  EXPECT_EQ("messageIdBasic", reply.FindStr("messageId"));
}

}  // namespace chrome_pdf

// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "pdf/message_util.h"

#include <string_view>

#include "base/check_deref.h"
#include "base/strings/strcat.h"
#include "base/values.h"

namespace chrome_pdf {

base::DictValue PrepareReplyMessage(const base::DictValue& message) {
  std::string_view original_type = CHECK_DEREF(message.FindStr("type"));

  std::string_view message_id = CHECK_DEREF(message.FindStr("messageId"));

  base::DictValue reply;
  reply.Set("type", base::StrCat({original_type, "Reply"}));
  reply.Set("messageId", message_id);
  return reply;
}

}  // namespace chrome_pdf

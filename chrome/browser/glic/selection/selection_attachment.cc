// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/selection/selection_attachment.h"

#include <string>

#include "base/check.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/selection/selection_context.h"
#include "components/tabs/public/tab_interface.h"

namespace glic {

void AttachSelectedText(GlicInvokeOptions& options,
                        const tabs::TabInterface& tab,
                        const std::u16string& text,
                        const SelectionAttachOptions& attach_options) {
  CHECK(!text.empty());
  options.additional_context = AdditionalTabContext(
      CreateTextSelectionContext(tab.GetContents(), text,
                                 attach_options.text_length),
      attach_options.rfh_id, attach_options.policy_check);
}

}  // namespace glic

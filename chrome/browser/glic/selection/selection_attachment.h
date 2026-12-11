// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SELECTION_SELECTION_ATTACHMENT_H_
#define CHROME_BROWSER_GLIC_SELECTION_SELECTION_ATTACHMENT_H_

#include <string>

#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/selection/selection_context.h"
#include "content/public/browser/global_routing_id.h"

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace glic {

// How `AttachSelectedText()` attaches the text: elided or in full, the frame it
// came from, and which clipboard policy check the invocation runs on it.
struct SelectionAttachOptions {
  SelectionTextLength text_length = SelectionTextLength::kElided;
  content::GlobalRenderFrameHostId rfh_id;
  PolicyCheck policy_check = PolicyCheck::kNone;
};

// Puts `text`, which must not be empty, into `options` as the invocation's
// text selection. Entry points that invoke glic with selected text use this
// instead of building the context themselves.
void AttachSelectedText(GlicInvokeOptions& options,
                        const tabs::TabInterface& tab,
                        const std::u16string& text,
                        const SelectionAttachOptions& attach_options = {});

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SELECTION_SELECTION_ATTACHMENT_H_

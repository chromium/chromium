// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef EXTENSIONS_BROWSER_AGENT_PAGE_DATA_H_
#define EXTENSIONS_BROWSER_AGENT_PAGE_DATA_H_

#include "content/public/browser/document_user_data.h"
#include "extensions/common/extension_id.h"

namespace content {
class RenderProcessHost;
}  // namespace content

namespace extensions {

// Marks a document as an agent page: the main document of an isolated agent
// pane that shows the agent's website (see //chrome/browser/agents). It is part
// of the agent's UI, so it acts on behalf of the agent extension, although it
// has a web origin.
//
// These are not agent pages:
// - Subframes, because they can show content that the agent doesn't control.
// - Error pages and sandboxed documents, which have an opaque origin.
// - The same website anywhere else, such as in a tab that the user opened.
//   TODO(crbug.com/601536458): Revisit this if the website gets access to
//   extension APIs in ordinary tabs.
//
// Only the code that isolates the pane should create this, when the document
// commits. This also records the extension on the process, for
// `DidProcessHostAgentPage()`.
class AgentPageData : public content::DocumentUserData<AgentPageData> {
 public:
  AgentPageData(const AgentPageData&) = delete;
  AgentPageData& operator=(const AgentPageData&) = delete;
  ~AgentPageData() override;

  // Returns true if the current document of `frame` is an agent page of the
  // extension with `extension_id`.
  static bool IsAgentPageOf(const content::RenderFrameHost& frame,
                            const ExtensionId& extension_id);

  // Returns true if `process` has hosted an agent page of the extension with
  // `extension_id`. Only use this if the document isn't known, because the
  // process can also host other frames, such as same-origin subframes. This
  // stays true after the page is gone, so that its last messages are accepted.
  static bool DidProcessHostAgentPage(const content::RenderProcessHost& process,
                                      const ExtensionId& extension_id);

  const ExtensionId& extension_id() const { return extension_id_; }

 private:
  friend content::DocumentUserData<AgentPageData>;
  DOCUMENT_USER_DATA_KEY_DECL();

  AgentPageData(content::RenderFrameHost* render_frame_host,
                const ExtensionId& extension_id);

  const ExtensionId extension_id_;
};

}  // namespace extensions

#endif  // EXTENSIONS_BROWSER_AGENT_PAGE_DATA_H_

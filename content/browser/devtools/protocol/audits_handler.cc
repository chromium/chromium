// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/protocol/audits_handler.h"

#include <utility>

#include "base/check.h"
#include "content/browser/devtools/devtools_agent_host_impl.h"
#include "content/browser/devtools/devtools_issue_storage.h"
#include "content/browser/devtools/render_frame_devtools_agent_host.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/web_contents.h"
#include "third_party/inspector_protocol/crdtp/protocol_core.h"

namespace content {
namespace protocol {

AuditsHandler::AuditsHandler()
    : DevToolsDomainHandler(Audits::Metainfo::domainName) {}
AuditsHandler::~AuditsHandler() = default;

// static
std::vector<AuditsHandler*> AuditsHandler::ForAgentHost(
    DevToolsAgentHostImpl* host) {
  return host->HandlersByName<AuditsHandler>(Audits::Metainfo::domainName);
}

void AuditsHandler::SetRenderer(int process_host_id,
                                RenderFrameHostImpl* frame_host) {
  host_ = frame_host;
}

void AuditsHandler::Wire(UberDispatcher* dispatcher) {
  frontend_ = std::make_unique<Audits::Frontend>(dispatcher->channel());
  Audits::Dispatcher::wire(dispatcher, this);
}

DispatchResponse AuditsHandler::Disable() {
  enabled_ = false;
  return Response::FallThrough();
}

DispatchResponse AuditsHandler::Enable() {
  if (enabled_) {
    return Response::FallThrough();
  }

  enabled_ = true;
  if (host_) {
    auto* issue_storage = DevToolsIssueStorage::GetForPage(
        host_->GetOutermostMainFrame()->GetPage());
    if (issue_storage) {
      for (base::span<const uint8_t> bytes :
           issue_storage->FindIssuesForAgentOf(host_)) {
        // A client can disable Audits in response to a notification.
        if (!enabled_) {
          break;
        }
        OnStoredIssue(bytes);
      }
    }
  }

  return Response::FallThrough();
}

void AuditsHandler::OnStoredIssue(base::span<const uint8_t> bytes) {
  DCHECK(enabled_);
  auto issue = Audits::InspectorIssue::ReadFrom(
      *crdtp::DeferredMessage::FromSpan(crdtp::SpanFrom(bytes)));
  CHECK(issue.ok()) << issue.status().ToASCIIString();
  frontend_->IssueAdded(std::move(issue).value());
}

void AuditsHandler::OnIssueAdded(
    const protocol::Audits::InspectorIssue& issue) {
  if (enabled_) {
    frontend_->IssueAdded(issue.Clone());
  }
}

}  // namespace protocol
}  // namespace content

// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/devtools_manager_delegate.h"

#include "base/values.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/web_contents.h"

namespace content {

DevToolsManagerDelegate::DevToolsOptions::DevToolsOptions() = default;

DevToolsManagerDelegate::DevToolsOptions::DevToolsOptions(
    const DevToolsManagerDelegate::DevToolsOptions& other) = default;

DevToolsManagerDelegate::DevToolsOptions::DevToolsOptions(
    std::optional<std::string> panel_id)
    : panel_id(panel_id) {}

DevToolsManagerDelegate::DevToolsOptions::~DevToolsOptions() = default;

void DevToolsManagerDelegate::Inspect(DevToolsAgentHost* agent_host) {
}

scoped_refptr<DevToolsAgentHost> DevToolsManagerDelegate::GetDevToolsAgentHost(
    DevToolsAgentHost* agent_host) {
  return nullptr;
}

scoped_refptr<DevToolsAgentHost> DevToolsManagerDelegate::OpenDevTools(
    DevToolsAgentHost* agent_host,
    const DevToolsManagerDelegate::DevToolsOptions& devtools_options) {
  return nullptr;
}

void DevToolsManagerDelegate::Activate(DevToolsAgentHost* agent_host) {}

std::string DevToolsManagerDelegate::GetTargetType(WebContents* wc) {
  return std::string();
}

std::string DevToolsManagerDelegate::GetTargetTitle(WebContents* wc) {
  return std::string();
}

std::string DevToolsManagerDelegate::GetTargetDescription(WebContents* wc) {
  return std::string();
}

std::unique_ptr<base::DictValue> DevToolsManagerDelegate::GetTargetEmbedderData(
    DevToolsAgentHost* agent_host) {
  return nullptr;
}

bool DevToolsManagerDelegate::AllowInspectingRenderFrameHost(
    RenderFrameHost* rfh) {
  return true;
}

std::optional<bool> DevToolsManagerDelegate::ShouldReportAsTabTarget(
    WebContents* web_contents) {
  return std::nullopt;
}

DevToolsAgentHost::List DevToolsManagerDelegate::RemoteDebuggingTargets(
    DevToolsManagerDelegate::TargetType target_type) {
  return DevToolsAgentHost::GetOrCreateAll();
}

scoped_refptr<DevToolsAgentHost> DevToolsManagerDelegate::CreateNewTarget(
    const GURL& url,
    DevToolsManagerDelegate::TargetType target_type,
    bool new_window) {
  return nullptr;
}

std::vector<base::WeakPtr<BrowserContext>>
DevToolsManagerDelegate::GetBrowserContexts() {
  return std::vector<base::WeakPtr<BrowserContext>>();
}

BrowserContext* DevToolsManagerDelegate::GetDefaultBrowserContext() {
  return nullptr;
}

BrowserContext* DevToolsManagerDelegate::GetBrowserContext(
    const std::string& context_id) {
  return nullptr;
}

BrowserContext* DevToolsManagerDelegate::CreateBrowserContext() {
  return nullptr;
}

void DevToolsManagerDelegate::DisposeBrowserContext(BrowserContext*,
                                                    DisposeCallback callback) {
  std::move(callback).Run(false, "Browser Context disposal is not supported");
}

void DevToolsManagerDelegate::ClientAttached(
    DevToolsAgentHostClientChannel* channel) {}
void DevToolsManagerDelegate::ClientDetached(
    DevToolsAgentHostClientChannel* channel) {}
void DevToolsManagerDelegate::TargetCreatedFromHttpRequest(
    DevToolsAgentHost* agent_host,
    const net::IPEndPoint& remote_endpoint) {}

bool DevToolsManagerDelegate::AllowInspectingTarget(
    DevToolsAgentHost* agent_host) {
  return true;
}

void DevToolsManagerDelegate::HandleCommand(
    DevToolsAgentHostClientChannel* channel,
    base::span<const uint8_t> message,
    NotHandledCallback callback) {
  callback.Run(message);
}

std::string DevToolsManagerDelegate::GetDiscoveryPageHTML() {
  return std::string();
}

bool DevToolsManagerDelegate::HasBundledFrontendResources() {
  return false;
}

bool DevToolsManagerDelegate::IsBrowserTargetDiscoverable() {
  return false;
}

DevToolsManagerDelegate::BrowserWindowCaptureDevice::
    BrowserWindowCaptureDevice() = default;
DevToolsManagerDelegate::BrowserWindowCaptureDevice::BrowserWindowCaptureDevice(
    BrowserWindowCaptureDevice&& other) = default;
DevToolsManagerDelegate::BrowserWindowCaptureDevice&
DevToolsManagerDelegate::BrowserWindowCaptureDevice::operator=(
    BrowserWindowCaptureDevice&& other) = default;
DevToolsManagerDelegate::BrowserWindowCaptureDevice::
    ~BrowserWindowCaptureDevice() = default;

void DevToolsManagerDelegate::GetBrowserWindowCaptureDevice(
    WebContents* web_contents,
    BrowserWindowCaptureDeviceCallback callback) {
  std::move(callback).Run(
      base::unexpected(kBrowserWindowRecordingNotSupportedError));
}

void DevToolsManagerDelegate::AcceptDebugging(AcceptCallback callback) {
  std::move(callback).Run(
      content::DevToolsManagerDelegate::AcceptConnectionResult::kDeny);
}

bool DevToolsManagerDelegate::ShouldIssueDebuggingAuthTokens() const {
  return false;
}

void DevToolsManagerDelegate::SetActiveWebSocketConnections(size_t count) {}

DevToolsManagerDelegate::~DevToolsManagerDelegate() = default;
}  // namespace content

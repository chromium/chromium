// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/bidi_mapper/host/bidi_mapper_host_impl.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/json/string_escape.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_view_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/uuid.h"
#include "base/values.h"
#include "components/bidi_mapper/features.h"
#include "components/bidi_mapper/host/bidi_mapper_host.h"
#include "components/bidi_mapper/host/bidi_mapper_ui.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace bidi_mapper {

namespace {

// The name that the mapper expects its DevTools protocol connection to have
// in its document.
constexpr char kCdpBindingName[] = "cdp";

// Wraps the raw `cdp` Runtime.addBinding function in the `{send, onmessage}`
// object that the mapper's WindowCdpTransport expects.
constexpr char kInitCdpScript[] = R"(
  (() => {
    const send = window.cdp;
    delete window.cdp;
    if (typeof send !== 'function') {
      throw new Error('The CDP binding of the BiDi mapper host is missing');
    }
    window.cdp = {
      onmessage: () => {},
      send,
    };
  })();
)";

// What the host and the message filter in the mapper document use to talk to
// each other, see bidi_message_filter.js: the bindings that the filter calls,
// the session ID that the filter reports for `session.new`, and the function
// of the filter that takes the messages of the client.
constexpr char kSendMessageBindingName[] = "bidiHostSendMessage";
constexpr char kEndSessionBindingName[] = "bidiHostEndSession";
constexpr char kSessionIdPropertyName[] = "bidiHostSessionId";
constexpr char kOnMessageFunctionName[] = "bidiHostOnMessage";

// The binding that the mapper's `aclHandler` calls with an access request.
constexpr char kRequestAccessBindingName[] = "bidiHostRequestAccess";

// The names of the access levels shared by `AccessLevelToString()` and
// `ParseRequestedAccessLevels()`.
constexpr char kAccessLevelRead[] = "read";
constexpr char kAccessLevelWrite[] = "write";

std::string_view AccessLevelToString(TabAccessLevel level) {
  static constexpr char kAccessLevelNone[] = "none";
  switch (level) {
    case TabAccessLevel::kNone:
      return kAccessLevelNone;
    case TabAccessLevel::kRead:
      return kAccessLevelRead;
    case TabAccessLevel::kWrite:
      return kAccessLevelWrite;
  }
  NOTREACHED();
}

// Returns the access levels that the mapper requests, or std::nullopt if
// `navigables` is malformed. The mapper requests `read` or `write` only.
std::optional<NavigableAccessLevels> ParseRequestedAccessLevels(
    const base::DictValue& navigables) {
  NavigableAccessLevels levels;
  for (const auto [navigable_id, value] : navigables) {
    if (!value.is_string()) {
      return std::nullopt;
    }
    if (value.GetString() == kAccessLevelRead) {
      levels.emplace(navigable_id, TabAccessLevel::kRead);
    } else if (value.GetString() == kAccessLevelWrite) {
      levels.emplace(navigable_id, TabAccessLevel::kWrite);
    } else {
      return std::nullopt;
    }
  }
  return levels;
}

// Returns true if `result` is the result of a Runtime.evaluate command that
// completed without an exception. `result` is null if the command failed.
bool EvaluateSucceeded(const base::DictValue* result) {
  if (!result || !result->FindDict("result")) {
    LOG(ERROR) << "Failed to evaluate in the BiDi mapper document";
    return false;
  }
  const base::DictValue* exception = result->FindDict("exceptionDetails");
  if (!exception) {
    return true;
  }
  const std::string* description =
      exception->FindStringByDottedPath("exception.description");
  if (!description) {
    description = exception->FindString("text");
  }
  LOG(ERROR) << "Evaluation in the BiDi mapper document failed: "
             << (description ? *description : "unknown error");
  return false;
}

base::flat_set<const content::DevToolsAgentHostClient*>& ActiveMapperClients() {
  static base::NoDestructor<
      base::flat_set<const content::DevToolsAgentHostClient*>>
      clients;
  return *clients;
}

}  // namespace

// static
bool BidiMapperHost::IsEnabled() {
  return base::FeatureList::IsEnabled(features::kChromeDriverExtensionApi);
}

// static
bool BidiMapperHost::IsMapperClient(
    const content::DevToolsAgentHostClient* client) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  return client && ActiveMapperClients().contains(client);
}

// static
std::unique_ptr<BidiMapperHost> BidiMapperHost::Create(
    content::BrowserContext* browser_context,
    int32_t privileged_feature_id,
    Client* client) {
  if (!IsEnabled()) {
    return nullptr;
  }
  auto host = std::make_unique<BidiMapperHostImpl>(browser_context, client);
  host->Start(privileged_feature_id);
  return host;
}

// Client of `browser_host_` backing `window.cdp` in the mapper document.
// Separate from `BidiMapperHostImpl` (which attaches to the mapper's own
// privileged WebContents) so that it can forbid attaching to privileged
// WebContents.
class BidiMapperHostImpl::BrowserClient
    : public content::DevToolsAgentHostClient {
 public:
  explicit BrowserClient(BidiMapperHostImpl* host) : host_(host) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    ActiveMapperClients().insert(this);
  }
  BrowserClient(const BrowserClient&) = delete;
  BrowserClient& operator=(const BrowserClient&) = delete;
  ~BrowserClient() override {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    ActiveMapperClients().erase(this);
  }

  // content::DevToolsAgentHostClient:
  void DispatchProtocolMessage(content::DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override {
    host_->OnCdpMessageFromBrowser(base::as_string_view(message));
  }

  void AgentHostClosed(content::DevToolsAgentHost* agent_host) override {
    // Called e.g. when `content::DevToolsAgentHost::DetachAllClients()`
    // detaches `browser_host_` before `page_host_`.
    host_->OnBrowserAgentHostClosed(agent_host);
  }

  bool MayAttachToRenderFrameHost(
      content::RenderFrameHost* render_frame_host) override {
    content::WebContents* web_contents =
        content::WebContents::FromRenderFrameHost(render_frame_host);
    return web_contents && !web_contents->IsPrivileged();
  }

 private:
  const raw_ptr<BidiMapperHostImpl> host_;
};

BidiMapperHostImpl::BidiMapperHostImpl(content::BrowserContext* browser_context,
                                       Client* client)
    : browser_context_(browser_context),
      client_(client),
      session_id_(base::Uuid::GenerateRandomV4().AsLowercaseString()),
      browser_client_(std::make_unique<BrowserClient>(this)) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  CHECK(browser_context_);
  CHECK(client_);
}

BidiMapperHostImpl::~BidiMapperHostImpl() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  state_ = State::kClosed;
  DetachFromAgentHosts();
  Observe(nullptr);
  DestroyWebContents();
}

const content::DevToolsAgentHostClient*
BidiMapperHostImpl::GetBrowserClientForTesting() const {
  return browser_client_.get();
}

void BidiMapperHostImpl::Start(int32_t privileged_feature_id) {
  CHECK_EQ(state_, State::kNotStarted);
  state_ = State::kStarting;

  content::WebContents::CreateParams create_params(browser_context_);
  // The mapper has nothing to show, so set `is_never_composited` to `true` to
  // avoid allocating GPU and compositor resources. Leave `initially_hidden`
  // `false` (matching extension background pages and offscreen documents) so
  // Blink does not apply background timer throttling (1 Hz `setTimeout`
  // clamping on `input.performActions` pauses/durations), CPU throttling, or
  // background freezing, and the renderer stays at foreground priority.
  create_params.is_never_composited = true;
  // The mapper document has a DevTools protocol connection to the whole
  // browser, so the WebContents is a privileged one. Its renderer process is
  // never shared with an ordinary WebContents, the mappers of other hosts
  // cannot attach to it (see BrowserClient::MayAttachToRenderFrameHost()), and
  // the embedder knows to keep extensions away from it. The mapper uses neither
  // service workers nor shared workers.
  content::WebContents::PrivilegedParams privileged_params;
  privileged_params.feature_id = privileged_feature_id;
  privileged_params.disallow_service_worker_control = true;
  privileged_params.disallow_shared_workers = true;
  create_params.privileged_params = privileged_params;
  web_contents_ = content::WebContents::Create(create_params);

  web_contents_->SetDelegate(this);
  Observe(web_contents_.get());

  web_contents_->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(GURL(kBidiMapperUIURL)));
}

const std::string& BidiMapperHostImpl::GetSessionId() const {
  return session_id_;
}

void BidiMapperHostImpl::SendBidiMessage(std::string_view message) {
  // The host closes before its client is told, see Close(), so the client may
  // send a message to a host that is closed already. Drop it.
  if (state_ == State::kClosed) {
    return;
  }
  CHECK_EQ(state_, State::kRunning);
  // The message filter takes the message as a string.
  Evaluate(base::StrCat({kOnMessageFunctionName, "(",
                         base::GetQuotedJSONString(message), ")"}),
           /*await_promise=*/false, CommandCallback());
}

void BidiMapperHostImpl::DispatchProtocolMessage(
    content::DevToolsAgentHost* agent_host,
    base::span<const uint8_t> message) {
  CHECK_EQ(agent_host, page_host_.get());
  std::optional<base::DictValue> parsed = base::JSONReader::ReadDict(
      base::as_string_view(message),
      base::JSON_PARSE_RFC | base::JSON_REPLACE_INVALID_CHARACTERS);
  if (!parsed) {
    Fail(FROM_HERE);
    return;
  }

  if (std::optional<int> id = parsed->FindInt("id")) {
    auto it = pending_commands_.find(*id);
    if (it == pending_commands_.end()) {
      Fail(FROM_HERE);
      return;
    }
    CommandCallback callback = std::move(it->second);
    pending_commands_.erase(it);
    if (callback) {
      // A command that failed has an error instead of a result.
      std::move(callback).Run(parsed->FindDict("result"));
    }
    return;
  }

  const std::string* method = parsed->FindString("method");
  if (!method || *method != "Runtime.bindingCalled") {
    return;
  }
  base::DictValue* params = parsed->FindDict("params");
  if (!params) {
    Fail(FROM_HERE);
    return;
  }
  const std::string* name = params->FindString("name");
  if (!name) {
    Fail(FROM_HERE);
    return;
  }
  if (*name == kCdpBindingName) {
    std::string* payload = params->FindString("payload");
    if (!payload) {
      Fail(FROM_HERE);
      return;
    }
    OnCdpMessageFromMapper(*payload);
  } else if (*name == kSendMessageBindingName) {
    std::string* payload = params->FindString("payload");
    if (!payload) {
      Fail(FROM_HERE);
      return;
    }
    OnMessageForClient(std::move(*payload));
  } else if (*name == kRequestAccessBindingName) {
    std::optional<std::string_view> payload = params->FindStr("payload");
    if (!payload) {
      Fail(FROM_HERE);
      return;
    }
    OnAccessRequestFromMapper(*payload);
  } else if (*name == kEndSessionBindingName) {
    CloseOnSessionEnded();
  } else {
    Fail(FROM_HERE);
  }
}

void BidiMapperHostImpl::AgentHostClosed(
    content::DevToolsAgentHost* agent_host) {
  CHECK_EQ(agent_host, page_host_.get());
  // The agent host of the mapper document is detaching its clients. Do not
  // call DetachClient() on it from Close(), which the agent host does not
  // expect while iterating its clients.
  page_host_.reset();
  Fail(FROM_HERE);
}

void BidiMapperHostImpl::CloseContents(content::WebContents* source) {
  Fail(FROM_HERE);
}

void BidiMapperHostImpl::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  CHECK(navigation_handle->IsInPrimaryMainFrame());
  CHECK(!navigation_handle->IsSameDocument());
  if (!mapper_document_committed_) {
    if (navigation_handle->HasCommitted() &&
        !navigation_handle->IsErrorPage()) {
      mapper_document_committed_ = true;
    } else {
      LOG(ERROR) << "Failed to load the BiDi mapper document";
      Fail(FROM_HERE);
    }
    return;
  }
  // Another document replaced the one that the mapper runs in. The host closes
  // before that, in ReadyToCommitNavigation(). This is for a document that
  // commits without that notice.
  if (navigation_handle->HasCommitted()) {
    Fail(FROM_HERE);
  }
}

void BidiMapperHostImpl::DocumentOnLoadCompletedInPrimaryMainFrame() {
  CHECK_EQ(state_, State::kStarting);
  CHECK(mapper_document_committed_);
  CHECK(!page_host_);
  // The mapper gets a DevTools protocol connection to the whole browser. Only
  // the document that is meant to run it may get one.
  content::RenderFrameHost* frame = web_contents_->GetPrimaryMainFrame();
  if (frame->IsErrorDocument() ||
      frame->GetLastCommittedOrigin() !=
          url::Origin::Create(GURL(kBidiMapperUIURL))) {
    Fail(FROM_HERE);
    return;
  }
  AttachAndAddBindings();
}

void BidiMapperHostImpl::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus status) {
  Fail(FROM_HERE);
}

void BidiMapperHostImpl::ReadyToCommitNavigation(
    content::NavigationHandle* navigation_handle) {
  CHECK(navigation_handle->IsInPrimaryMainFrame());
  // Another document is about to replace the one that the mapper runs in.
  // Closing when it has committed would be too late: the document is created
  // before the host hears of the commit. The renderer is asked to commit after
  // this call.
  if (mapper_document_committed_) {
    Fail(FROM_HERE);
  }
}

void BidiMapperHostImpl::AttachAndAddBindings() {
  // The embedder decides whether DevTools clients may attach.
  scoped_refptr<content::DevToolsAgentHost> page_host =
      content::DevToolsAgentHost::GetOrCreateFor(web_contents_.get());
  if (!page_host->AttachClient(this)) {
    FailNotAllowed();
    return;
  }
  page_host_ = std::move(page_host);

  scoped_refptr<content::DevToolsAgentHost> browser_host =
      content::DevToolsAgentHost::CreateForDiscovery();
  if (!browser_host->AttachClient(browser_client_.get())) {
    FailNotAllowed();
    return;
  }
  browser_host_ = std::move(browser_host);

  // The commands are processed in order, and both the CDP initializer and the
  // message filter verify that their bindings exist, so it is enough to wait
  // for the last command. `Runtime.enable` is needed so that the bindings are
  // installed in the empty document, which has no V8 context yet in production.
  SendCommand("Runtime.enable", base::DictValue(), CommandCallback());
  AddBinding(kCdpBindingName, CommandCallback());
  AddBinding(kSendMessageBindingName, CommandCallback());
  AddBinding(kRequestAccessBindingName, CommandCallback());
  AddBinding(
      kEndSessionBindingName,
      base::BindOnce(&BidiMapperHostImpl::StartMapper, base::Unretained(this)));
}

void BidiMapperHostImpl::StartMapper(const base::DictValue* result) {
  if (!result) {
    LOG(ERROR) << "Failed to add bindings to the BiDi mapper document";
    Fail(FROM_HERE);
    return;
  }
  // Defines `aclHandler`, the `AclHandler` that the mapper gets, see
  // third_party/chromium-bidi/src/bidiMapper/modules/session/AclManager.ts. It
  // relays between the mapper and the host:
  //  - `requestAccess()` sends `{id, navigables}` as JSON through the binding,
  //    and resolves when the host calls `bidiHostOnAccessDecision(id, json)`.
  //  - `bidiHostOnAccessChanged(json)` runs the listener of the mapper with the
  //    `navigables` and the optional `reason` of the JSON object.
  // The binding is taken away from the document, so that only the handler can
  // send access requests.
  static constexpr char kInitAclHandlerScript[] = R"(
    const aclHandler = (() => {
      const sendAccessRequest = window.bidiHostRequestAccess;
      delete window.bidiHostRequestAccess;
      if (typeof sendAccessRequest !== 'function') {
        throw new Error(
            'The access binding of the BiDi mapper host is missing');
      }
      const pendingRequests = new Map();
      let lastRequestId = 0;
      let onAccessChanged = null;
      Object.defineProperty(window, 'bidiHostOnAccessDecision', {
        value(id, json) {
          const resolve = pendingRequests.get(id);
          if (!resolve) {
            return;
          }
          pendingRequests.delete(id);
          resolve(JSON.parse(json));
        },
        writable: false,
        configurable: false,
      });
      Object.defineProperty(window, 'bidiHostOnAccessChanged', {
        value(json) {
          const {navigables, reason} = JSON.parse(json);
          if (onAccessChanged) {
            onAccessChanged(navigables, reason);
          }
        },
        writable: false,
        configurable: false,
      });
      return {
        requestAccess(navigables) {
          return new Promise(resolve => {
            const id = ++lastRequestId;
            pendingRequests.set(id, resolve);
            sendAccessRequest(JSON.stringify({id, navigables}));
          });
        },
        setOnAccessChanged(listener) {
          onAccessChanged = listener;
        },
      };
    })();
  )";

  // The message filter has to be in place before the mapper, which it stands
  // in front of. Set the session ID before importing the filter so it captures
  // and deletes it before the mapper runs. The mapper needs the id of its own
  // target to tell it apart from the targets that it automates. Run the mapper
  // in restricted mode with `aclHandler` relaying access requests to the host,
  // and defaults for the `undefined` arguments.
  Evaluate(base::StrCat(
               {"(async () => {", kInitCdpScript, kInitAclHandlerScript,
                "window.", kSessionIdPropertyName, " = ",
                base::GetQuotedJSONString(session_id_), "; await import('./",
                kBidiMessageFilterScriptPath, "'); await import('./",
                kBidiMapperScriptPath, "'); await window.runMapperInstance(",
                base::GetQuotedJSONString(page_host_->GetId()),
                ", undefined, undefined, true, aclHandler);})()"}),
           /*await_promise=*/true,
           base::BindOnce(&BidiMapperHostImpl::OnMapperRunning,
                          base::Unretained(this)));
}

void BidiMapperHostImpl::OnMapperRunning(const base::DictValue* result) {
  if (!EvaluateSucceeded(result)) {
    Fail(FROM_HERE);
    return;
  }
  CHECK_EQ(state_, State::kStarting);
  state_ = State::kRunning;

  PostToClient(base::BindOnce(&Client::OnStarted, base::Unretained(client_)));
}

void BidiMapperHostImpl::SendCommand(std::string_view method,
                                     base::DictValue params,
                                     CommandCallback callback) {
  const int id = ++last_command_id_;
  pending_commands_.emplace(id, std::move(callback));
  base::DictValue command;
  command.Set("id", id);
  command.Set("method", method);
  command.Set("params", std::move(params));
  std::optional<std::string> json = base::WriteJson(command);
  // The commands of the host only hold strings and booleans.
  CHECK(json);
  page_host_->DispatchProtocolMessage(this, base::as_byte_span(*json));
}

void BidiMapperHostImpl::AddBinding(std::string_view name,
                                    CommandCallback callback) {
  base::DictValue params;
  params.Set("name", name);
  // Expose to the default execution context only.
  params.Set("executionContextName", "");
  SendCommand("Runtime.addBinding", std::move(params), std::move(callback));
}

void BidiMapperHostImpl::Evaluate(std::string expression,
                                  bool await_promise,
                                  CommandCallback callback) {
  base::DictValue params;
  params.Set("expression", std::move(expression));
  if (await_promise) {
    params.Set("awaitPromise", true);
  }
  // The mapper document does not allow code generation from strings. An
  // evaluation lifts that restriction while it runs unless told otherwise,
  // which would let the mapper find out that it can generate code, and fail
  // when it does so later.
  params.Set("allowUnsafeEvalBlockedByCSP", false);
  SendCommand("Runtime.evaluate", std::move(params), std::move(callback));
}

void BidiMapperHostImpl::OnCdpMessageFromMapper(std::string_view payload) {
  if (state_ == State::kClosed || !browser_host_) {
    return;
  }
  browser_host_->DispatchProtocolMessage(browser_client_.get(),
                                         base::as_byte_span(payload));
}

void BidiMapperHostImpl::OnCdpMessageFromBrowser(std::string_view message) {
  if (state_ == State::kClosed || !page_host_) {
    return;
  }
  Evaluate(base::StrCat({"try { window.", kCdpBindingName, ".onmessage(",
                         base::GetQuotedJSONString(message),
                         "); } catch (e) { console.error(e); }"}),
           /*await_promise=*/false, CommandCallback());
}

void BidiMapperHostImpl::OnBrowserAgentHostClosed(
    content::DevToolsAgentHost* agent_host) {
  CHECK_EQ(agent_host, browser_host_.get());
  // The browser agent host is detaching its clients (e.g. from
  // `content::DevToolsAgentHost::DetachAllClients()`). Do not call
  // DetachClient() on it from Close().
  browser_host_.reset();
  Fail(FROM_HERE);
}

void BidiMapperHostImpl::OnMessageForClient(std::string message) {
  if (state_ != State::kRunning) {
    Fail(FROM_HERE);
    return;
  }
  PostToClient(base::BindOnce(&Client::OnMessage, base::Unretained(client_),
                              std::move(message)));
}

void BidiMapperHostImpl::OnAccessRequestFromMapper(std::string_view payload) {
  // The mapper requests access only for a session, which needs a running
  // host.
  if (state_ != State::kRunning) {
    Fail(FROM_HERE);
    return;
  }
  std::optional<base::DictValue> request = base::JSONReader::ReadDict(
      payload, base::JSON_PARSE_RFC | base::JSON_REPLACE_INVALID_CHARACTERS);
  if (!request) {
    Fail(FROM_HERE);
    return;
  }
  const std::optional<int> request_id = request->FindInt("id");
  const base::DictValue* navigables = request->FindDict("navigables");
  if (!request_id || !navigables) {
    Fail(FROM_HERE);
    return;
  }
  std::optional<NavigableAccessLevels> levels =
      ParseRequestedAccessLevels(*navigables);
  if (!levels) {
    Fail(FROM_HERE);
    return;
  }
  // Resolve the mapper's pending request with a refusal if the client drops
  // the callback without running it (e.g. when a session is unregistered).
  base::ScopedClosureRunner fallback(base::BindOnce(
      &BidiMapperHostImpl::OnAccessDecision, weak_factory_.GetWeakPtr(),
      *request_id, RequestAccessResult{}));
  RequestAccessCallback callback = base::BindOnce(
      [](base::WeakPtr<BidiMapperHostImpl> host, int request_id,
         base::ScopedClosureRunner fallback, RequestAccessResult result) {
        fallback.ReplaceClosure(base::DoNothing());
        if (host) {
          host->OnAccessDecision(request_id, std::move(result));
        }
      },
      weak_factory_.GetWeakPtr(), *request_id, std::move(fallback));
  PostToClient(base::BindOnce(&Client::OnAccessRequested,
                              base::Unretained(client_), std::move(*levels),
                              std::move(callback)));
}

void BidiMapperHostImpl::OnAccessDecision(int request_id,
                                          RequestAccessResult result) {
  if (state_ != State::kRunning) {
    return;
  }
  base::DictValue decision;
  decision.Set("approved", result.approved);
  if (!result.approved && result.reason) {
    decision.Set("reason", std::move(*result.reason));
  }
  std::optional<std::string> json = base::WriteJson(decision);
  CHECK(json);
  static constexpr char kOnAccessDecisionFunctionName[] =
      "bidiHostOnAccessDecision";
  // The handler of the mapper takes the decision as a JSON string.
  Evaluate(base::StrCat({kOnAccessDecisionFunctionName, "(",
                         base::NumberToString(request_id), ", ",
                         base::GetQuotedJSONString(*json), ")"}),
           /*await_promise=*/false,
           base::BindOnce(&BidiMapperHostImpl::OnEvaluateResult,
                          base::Unretained(this)));
}

void BidiMapperHostImpl::OnEvaluateResult(const base::DictValue* result) {
  if (!EvaluateSucceeded(result)) {
    Fail(FROM_HERE);
  }
}

void BidiMapperHostImpl::NotifyAccessChanged(
    const NavigableAccessLevels& navigables,
    std::optional<std::string> reason) {
  if (state_ != State::kRunning) {
    return;
  }
  base::DictValue levels;
  for (const auto& [navigable_id, level] : navigables) {
    // Navigable IDs may contain dots, so do not set them by dotted path.
    levels.Set(navigable_id, AccessLevelToString(level));
  }
  base::DictValue change;
  change.Set("navigables", std::move(levels));
  if (reason) {
    change.Set("reason", std::move(*reason));
  }
  std::optional<std::string> json = base::WriteJson(change);
  CHECK(json);
  static constexpr char kOnAccessChangedFunctionName[] =
      "bidiHostOnAccessChanged";
  // The handler of the mapper takes the change as a JSON string.
  Evaluate(base::StrCat({kOnAccessChangedFunctionName, "(",
                         base::GetQuotedJSONString(*json), ")"}),
           /*await_promise=*/false,
           base::BindOnce(&BidiMapperHostImpl::OnEvaluateResult,
                          base::Unretained(this)));
}

void BidiMapperHostImpl::CloseOnSessionEnded() {
  if (state_ != State::kRunning) {
    Fail(FROM_HERE);
    return;
  }
  Close(std::nullopt);
}

void BidiMapperHostImpl::FailNotAllowed() {
  CHECK_EQ(state_, State::kStarting);
  Close(FailureReason::kNotAllowed);
}

void BidiMapperHostImpl::Fail(base::Location location) {
  if (state_ == State::kClosed) {
    return;
  }
  LOG(ERROR) << "Closing BiDi mapper host from " << location.ToString();
  Close(FailureReason::kFailed);
}

void BidiMapperHostImpl::Close(std::optional<FailureReason> failure_reason) {
  if (state_ == State::kClosed) {
    return;
  }
  const State previous_state = std::exchange(state_, State::kClosed);
  pending_commands_.clear();
  DetachFromAgentHosts();
  Observe(nullptr);

  // This may be called while the WebContents notifies its observers, when it
  // cannot be destroyed. Keep ownership in `web_contents_` so that destroying
  // the host before the task runs still destroys the WebContents before
  // `browser_context_`.
  if (web_contents_) {
    web_contents_->SetDelegate(nullptr);
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&BidiMapperHostImpl::DestroyWebContents,
                                  weak_factory_.GetWeakPtr()));
  }

  if (previous_state == State::kStarting) {
    PostToClient(base::BindOnce(&Client::OnFailed, base::Unretained(client_),
                                failure_reason.value()));
  } else if (previous_state == State::kRunning) {
    PostToClient(base::BindOnce(&Client::OnClosed, base::Unretained(client_),
                                failure_reason));
  }
}

void BidiMapperHostImpl::DetachFromAgentHosts() {
  if (browser_host_) {
    browser_host_->DetachClient(browser_client_.get());
    browser_host_.reset();
  }
  if (page_host_) {
    page_host_->DetachClient(this);
    page_host_.reset();
  }
}

void BidiMapperHostImpl::DestroyWebContents() {
  if (web_contents_) {
    web_contents_->SetDelegate(nullptr);
    web_contents_.reset();
  }
}

void BidiMapperHostImpl::PostToClient(base::OnceClosure task) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&BidiMapperHostImpl::RunClientTask,
                                weak_factory_.GetWeakPtr(), std::move(task)));
}

void BidiMapperHostImpl::RunClientTask(base::OnceClosure task) {
  std::move(task).Run();
  // The client may have destroyed the host.
}

}  // namespace bidi_mapper

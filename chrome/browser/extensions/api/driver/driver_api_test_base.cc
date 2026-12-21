// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/driver/driver_api_test_base.h"

#include <stddef.h>

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/test/values_test_util.h"
#include "base/values.h"
#include "chrome/browser/extensions/api/driver/driver_connection_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_switches.h"
#include "components/bidi_mapper/features.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_throttle_inserter.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/browser/lazy_context_id.h"
#include "extensions/browser/lazy_context_task_queue.h"
#include "extensions/browser/process_manager.h"
#include "extensions/browser/service_worker/worker_id.h"
#include "extensions/common/extension.h"
#include "extensions/test/test_extension_dir.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace extensions {

namespace {

// An extension page with the functions of `DriverApiTestBase::kScript`.
constexpr char kPage[] = R"(<script src="script.js"></script>)";

// Event name for BiDi browsing context creation notifications.
constexpr char kContextCreatedEvent[] = "browsingContext.contextCreated";

// Extracts non-empty `params.context` from a `browsingContext.contextCreated`
// event, recording a test failure if `message` is not a valid event.
std::optional<std::string_view> ExtractContextCreatedId(
    const base::DictValue& message LIFETIME_BOUND) {
  if (message.FindStr("method") != kContextCreatedEvent) {
    ADD_FAILURE() << "Unexpected message: " << message;
    return std::nullopt;
  }
  std::optional<std::string_view> event_context =
      message.FindStrByDottedPath("params.context");
  if (!event_context || event_context->empty()) {
    ADD_FAILURE() << "Missing context in event: " << message;
    return std::nullopt;
  }
  return event_context;
}

}  // namespace

const char DriverApiTestBase::kScript[] =
    R"(const ports = [];
       const received = [];
       const waiting = [];

       function openConnection() {
         try {
           const port = chrome.driver.connect();
           ports.push(port);
           received.push([]);
           waiting.push(null);
           return 'connected';
         } catch (e) {
           return e.message;
         }
       }

       function openAndListen() {
         const status = openConnection();
         if (status !== 'connected') {
           return status;
         }
         listen(ports.length - 1);
         return 'connected';
       }

       function record(index, entry) {
         const resolve = waiting[index];
         if (resolve) {
           waiting[index] = null;
           resolve(entry);
         } else {
           received[index].push(entry);
         }
       }

       function listen(index) {
         const port = ports[index];
         port.onMessage.addListener((message, senderPort) => {
           if (senderPort !== port) {
             record(index, 'wrong-port');
             return;
           }
           record(index, JSON.stringify(message));
         });
         port.onDisconnect.addListener(disconnectedPort => {
           if (disconnectedPort !== port) {
             record(index, 'wrong-disconnect-port');
             return;
           }
           const error = chrome.runtime.lastError;
           record(index,
                  error ? `disconnected:${error.message}` : 'disconnected');
         });
         return 'listening';
       }

       function takeNext(index) {
         if (received[index].length > 0) {
           return Promise.resolve(received[index].shift());
         }
         return new Promise(resolve => {
           waiting[index] = resolve;
         });
       }

       function countReceived(index) {
         return String(received[index].length);
       }

       function sendMessage(index, message) {
         try {
           ports[index].postMessage(message);
           return 'sent';
         } catch (e) {
           return e.message;
         }
       }

       function closeConnection(index) {
         try {
           ports[index].disconnect();
           return 'closed';
         } catch (e) {
           return e.message;
         }
       }

       async function getNavigableId(tabId) {
         try {
           return await chrome.driver.getNavigableId(tabId);
         } catch (e) {
           return `error:${e.message}`;
         }
       }

       async function getTabId(navigableId) {
         try {
           return String(await chrome.driver.getTabId(navigableId));
         } catch (e) {
           return `error:${e.message}`;
         }
       })";

DriverApiTestBase::DriverApiTestBase() = default;
DriverApiTestBase::~DriverApiTestBase() = default;

DriverApiTestBase::FakeMessagePort::FakeMessagePort() = default;
DriverApiTestBase::FakeMessagePort::~FakeMessagePort() = default;

mojo::PendingAssociatedRemote<mojom::MessagePort>
DriverApiTestBase::FakeMessagePort::BindNewRemote() {
  auto remote = receiver_.BindNewEndpointAndPassDedicatedRemote();
  receiver_.set_disconnect_handler(
      base::BindOnce(&FakeMessagePort::OnDisconnected, base::Unretained(this)));
  return remote;
}

std::string DriverApiTestBase::FakeMessagePort::WaitForDisconnect() {
  return disconnect_error_.Take();
}

bool DriverApiTestBase::FakeMessagePort::WaitForClose() {
  return closed_.Wait();
}

bool DriverApiTestBase::FakeMessagePort::HasDisconnectError() const {
  return disconnect_error_.IsReady();
}

void DriverApiTestBase::FakeMessagePort::DispatchDisconnect(
    const std::string& error) {
  if (!disconnect_error_.IsReady()) {
    disconnect_error_.SetValue(error);
  }
}

void DriverApiTestBase::FakeMessagePort::DeliverMessage(Message message) {}

void DriverApiTestBase::FakeMessagePort::OnDisconnected() {
  if (!closed_.IsReady()) {
    closed_.SetValue();
  }
}

class DriverApiTestBase::ScopedMapperNavigationBlocker::DeferringThrottle
    : public content::NavigationThrottle {
 public:
  explicit DeferringThrottle(content::NavigationThrottleRegistry& registry)
      : content::NavigationThrottle(registry) {}

  ThrottleCheckResult WillStartRequest() override { return DEFER; }
  const char* GetNameForLogging() override { return "MapperDeferThrottle"; }

  void ResumeNavigation() { Resume(); }

  base::WeakPtr<DeferringThrottle> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<DeferringThrottle> weak_factory_{this};
};

DriverApiTestBase::ScopedMapperNavigationBlocker::
    ScopedMapperNavigationBlocker()
    : subscription_(
          content::RegisterWebContentsCreationCallback(base::BindRepeating(
              &ScopedMapperNavigationBlocker::OnWebContentsCreated,
              base::Unretained(this)))) {}

DriverApiTestBase::ScopedMapperNavigationBlocker::
    ~ScopedMapperNavigationBlocker() = default;

void DriverApiTestBase::ScopedMapperNavigationBlocker::Resume() {
  resumed_ = true;
  for (base::WeakPtr<DeferringThrottle>& throttle : throttles_) {
    if (throttle) {
      throttle->ResumeNavigation();
    }
  }
  throttles_.clear();
}

void DriverApiTestBase::ScopedMapperNavigationBlocker::OnWebContentsCreated(
    content::WebContents* web_contents) {
  if (resumed_) {
    return;
  }
  inserters_.push_back(
      std::make_unique<content::TestNavigationThrottleInserter>(
          web_contents,
          base::BindRepeating(&ScopedMapperNavigationBlocker::MaybeAddThrottle,
                              base::Unretained(this))));
}

void DriverApiTestBase::ScopedMapperNavigationBlocker::MaybeAddThrottle(
    content::NavigationThrottleRegistry& registry) {
  if (resumed_ || registry.GetNavigationHandle().GetURL() != GURL(kMapperUrl)) {
    return;
  }
  auto throttle = std::make_unique<DeferringThrottle>(registry);
  throttles_.push_back(throttle->GetWeakPtr());
  registry.AddThrottle(std::move(throttle));
}

// static
std::string DriverApiTestBase::Command(int id,
                                       std::string_view method,
                                       std::string_view params) {
  base::DictValue command;
  command.Set("id", id);
  command.Set("method", method);
  command.Set("params", base::test::ParseJsonDict(params));
  return *base::WriteJson(command);
}

// static
std::string DriverApiTestBase::SendMessageExpression(
    int index,
    std::string_view json_literal) {
  return base::StrCat(
      {"sendMessage(", base::NumberToString(index), ", ", json_literal, ")"});
}

// static
bool DriverApiTestBase::Succeeded(const base::DictValue& response) {
  return response.FindStr("type") == "success";
}

// static
std::optional<std::string> DriverApiTestBase::GetErrorCode(
    const base::DictValue& response) {
  std::optional<std::string_view> error = response.FindStr("error");
  return error ? std::optional<std::string>(*error) : std::nullopt;
}

// static
bool DriverApiTestBase::WakeUpServiceWorker(const Extension& extension,
                                            Profile& profile) {
  const auto context_id = LazyContextId::ForExtension(&profile, &extension);
  if (!context_id.IsForServiceWorker()) {
    ADD_FAILURE() << "Expected a service worker context.";
    return false;
  }
  base::test::TestFuture<std::unique_ptr<LazyContextTaskQueue::ContextInfo>>
      future;
  context_id.GetTaskQueue()->AddPendingTask(context_id, future.GetCallback());
  return future.Wait() && future.Take() != nullptr;
}

// static
std::vector<content::WebContents*> DriverApiTestBase::GetPages(
    const GURL& url) {
  std::vector<content::WebContents*> pages;
  for (content::WebContents* web_contents : content::GetAllWebContents()) {
    if (web_contents->GetLastCommittedURL() == url) {
      pages.push_back(web_contents);
    }
  }
  return pages;
}

// static
size_t DriverApiTestBase::GetPageCount(const GURL& url) {
  return GetPages(url).size();
}

// static
size_t DriverApiTestBase::GetMapperCount() {
  return GetPageCount(GURL(kMapperUrl));
}

// static
content::RenderFrameHost* DriverApiTestBase::AddFrame(content::WebContents* tab,
                                                      const GURL& url,
                                                      size_t child_index) {
  constexpr char kAddFrame[] =
      R"(new Promise(resolve => {
           const frame = document.createElement('iframe');
           frame.onload = () => resolve('loaded');
           frame.src = $1;
           document.body.appendChild(frame);
         }))";
  if (content::EvalJs(tab, content::JsReplace(kAddFrame, url)) != "loaded") {
    return nullptr;
  }
  content::RenderFrameHost* frame = content::ChildFrameAt(tab, child_index);
  return frame && frame->GetLastCommittedURL() == url ? frame : nullptr;
}

const Extension* DriverApiTestBase::LoadTestExtension(
    const char* manifest,
    const LoadOptions& options) {
  auto dir = std::make_unique<TestExtensionDir>();
  dir->WriteManifest(manifest);
  dir->WriteFile(FILE_PATH_LITERAL("script.js"), kScript);
  dir->WriteFile(FILE_PATH_LITERAL("page.html"), kPage);
  const Extension* extension = LoadExtension(dir->UnpackedPath(), options);
  extension_dirs_.push_back(std::move(dir));
  return extension;
}

const Extension* DriverApiTestBase::LoadComponentTestExtension(
    const char* manifest) {
  auto dir = std::make_unique<TestExtensionDir>();
  dir->WriteManifest(manifest);
  dir->WriteFile(FILE_PATH_LITERAL("script.js"), kScript);
  dir->WriteFile(FILE_PATH_LITERAL("page.html"), kPage);
  const Extension* extension = LoadExtensionAsComponent(dir->UnpackedPath());
  extension_dirs_.push_back(std::move(dir));
  return extension;
}

std::string DriverApiTestBase::Evaluate(const Extension& extension,
                                        std::string_view expression,
                                        Profile* profile) {
  const base::Value result = BackgroundScriptExecutor::ExecuteScript(
      profile ? profile : this->profile(), extension.id(),
      base::StrCat({"Promise.resolve(", expression,
                    ").then(result => chrome.test.sendScriptResult(result));"}),
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  if (!result.is_string()) {
    ADD_FAILURE() << expression << " evaluated to " << result;
    return std::string();
  }
  return result.GetString();
}

std::string DriverApiTestBase::Send(const Extension& extension,
                                    int index,
                                    std::string_view json_literal) {
  return Evaluate(extension, SendMessageExpression(index, json_literal));
}

std::string DriverApiTestBase::TakeNext(const Extension& extension, int index) {
  return Evaluate(extension, base::StringPrintf("takeNext(%d)", index));
}

std::string DriverApiTestBase::CountReceived(const Extension& extension,
                                             int index) {
  return Evaluate(extension, base::StringPrintf("countReceived(%d)", index));
}

base::DictValue DriverApiTestBase::SendCommand(const Extension& extension,
                                               int index,
                                               std::string_view method,
                                               std::string_view params) {
  std::optional<int> id = SendCommandAsync(extension, index, method, params);
  if (!id) {
    return base::DictValue();
  }
  base::DictValue response =
      base::test::ParseJsonDict(TakeNext(extension, index));
  EXPECT_EQ(response.FindInt("id"), *id) << method << ": " << response;
  return response;
}

bool DriverApiTestBase::CreateSession(const Extension& extension, int index) {
  // Request a restricted session because `BidiMapperHost` runs in restricted
  // mode.
  if (!Succeeded(SendCommand(extension, index, "session.new",
                             kRestrictedCapabilities))) {
    return false;
  }
  // Restricted sessions start with an empty ACL; grant non-navigable commands.
  constexpr char kOverviewGrant[] =
      R"({"grants":[{"commands":["browsingContext.create",
                                 "browsingContext.getTree"],
                     "events":[]}]})";
  return Succeeded(SendCommand(extension, index, "goog:session.requestAccess",
                               kOverviewGrant));
}

bool DriverApiTestBase::GrantContextAccess(const Extension& extension,
                                           int index,
                                           std::string_view context) {
  // Grant navigable commands and events used by the driver API tests.
  base::DictValue grant;
  grant.Set("context", context);
  grant.Set("commands", base::ListValue().Append("browsingContext.navigate"));
  grant.Set("events", base::ListValue()
                          .Append("browsingContext.navigationCommitted")
                          .Append("browsingContext.userPromptOpened")
                          .Append("browsingContext.userPromptClosed"));
  base::DictValue params;
  params.Set("grants", base::ListValue().Append(std::move(grant)));
  return Succeeded(SendCommand(extension, index, "goog:session.requestAccess",
                               *base::WriteJson(params)));
}

bool DriverApiTestBase::WaitForContextCount(const Extension& extension,
                                            int index,
                                            std::string_view context,
                                            size_t expected_count) {
  const std::string queued = CountReceived(extension, index);
  if (queued != "0") {
    ADD_FAILURE() << "Unexpected queued messages before waiting: " << queued;
    return false;
  }

  // Restricted sessions filter events by per-navigable ACL grants, so request
  // a temporary read-only grant for `browsingContext.contextCreated` on
  // `context` and revoke it after unsubscribing.
  std::optional<std::string> grant_id =
      GrantContextCreatedAccess(extension, index, context);
  if (!grant_id) {
    return false;
  }

  std::optional<std::string> subscription_id;
  const bool waited = SubscribeAndWaitForContexts(
      extension, index, context, expected_count, subscription_id);
  if (!subscription_id) {
    return false;
  }

  if (!UnsubscribeAndDrainContextEvents(extension, index, *subscription_id)) {
    return false;
  }

  if (!RevokeAccess(extension, index, *grant_id)) {
    return false;
  }

  if (!waited) {
    return false;
  }

  const std::string remaining = CountReceived(extension, index);
  if (remaining != "0") {
    ADD_FAILURE() << "Unexpected queued messages after unsubscribe: "
                  << remaining;
    return false;
  }
  return true;
}

std::vector<uint64_t> DriverApiTestBase::GetConnectionIds() {
  DriverConnectionManager* manager =
      DriverConnectionManager::GetIfExists(profile());
  return manager ? manager->GetConnectionIdsForTesting()
                 : std::vector<uint64_t>();
}

size_t DriverApiTestBase::GetConnectionCount() {
  return GetConnectionIds().size();
}

bool DriverApiTestBase::WaitForConnectionCount(size_t count) {
  return base::test::RunUntil([&] {
    return GetConnectionCount() == count && GetMapperCount() == count;
  });
}

bool DriverApiTestBase::WaitForPendingConnectionCount(size_t count) {
  return base::test::RunUntil([&] { return GetConnectionCount() == count; });
}

content::RenderProcessHost* DriverApiTestBase::GetWorkerProcess(
    const Extension& extension) {
  const std::vector<WorkerId> workers =
      ProcessManager::Get(profile())->GetServiceWorkersForExtension(
          extension.id());
  if (workers.size() != 1u) {
    ADD_FAILURE() << "Expected one worker, got " << workers.size();
    return nullptr;
  }
  return content::RenderProcessHost::FromID(workers[0].render_process_id);
}

std::optional<int> DriverApiTestBase::SendCommandAsync(
    const Extension& extension,
    int index,
    std::string_view method,
    std::string_view params) {
  const int id = ++last_command_id_;
  const std::string result =
      Send(extension, index, Command(id, method, params));
  if (result != "sent") {
    ADD_FAILURE() << method << ": " << result;
    return std::nullopt;
  }
  return id;
}

std::optional<std::string> DriverApiTestBase::GrantContextCreatedAccess(
    const Extension& extension,
    int index,
    std::string_view context) {
  base::DictValue grant;
  grant.Set("context", context);
  grant.Set("commands", base::ListValue());
  grant.Set("events", base::ListValue().Append(kContextCreatedEvent));
  base::DictValue params;
  params.Set("grants", base::ListValue().Append(std::move(grant)));
  const base::DictValue response = SendCommand(
      extension, index, "goog:session.requestAccess", *base::WriteJson(params));
  const base::ListValue* grants =
      response.FindListByDottedPath("result.grants");
  if (!Succeeded(response) || !grants || grants->size() != 1u ||
      !(*grants)[0].is_dict()) {
    ADD_FAILURE() << "Unexpected requestAccess response: " << response;
    return std::nullopt;
  }
  std::optional<std::string_view> grant_id =
      (*grants)[0].GetDict().FindStr("grant");
  if (!grant_id || grant_id->empty()) {
    ADD_FAILURE() << "Missing grant id in requestAccess response: " << response;
    return std::nullopt;
  }
  return std::string(*grant_id);
}

bool DriverApiTestBase::RevokeAccess(const Extension& extension,
                                     int index,
                                     std::string_view grant_id) {
  base::DictValue params;
  params.Set("grants", base::ListValue().Append(grant_id));
  const base::DictValue response = SendCommand(
      extension, index, "goog:session.revokeAccess", *base::WriteJson(params));
  if (!Succeeded(response)) {
    ADD_FAILURE() << "Unexpected revokeAccess response: " << response;
    return false;
  }
  return true;
}

bool DriverApiTestBase::SubscribeAndWaitForContexts(
    const Extension& extension,
    int index,
    std::string_view context,
    size_t expected_count,
    std::optional<std::string>& subscription_id) {
  subscription_id.reset();

  base::DictValue params;
  params.Set("events", base::ListValue().Append(kContextCreatedEvent));
  params.Set("contexts", base::ListValue().Append(context));
  std::optional<int> subscribe_id = SendCommandAsync(
      extension, index, "session.subscribe", *base::WriteJson(params));
  if (!subscribe_id) {
    return false;
  }

  std::set<std::string> seen_contexts;
  while (!subscription_id || seen_contexts.size() < expected_count) {
    const base::DictValue message =
        base::test::ParseJsonDict(TakeNext(extension, index));
    if (std::optional<int> id = message.FindInt("id")) {
      std::optional<std::string_view> subscription =
          message.FindStrByDottedPath("result.subscription");
      if (subscription_id || *id != *subscribe_id || !Succeeded(message) ||
          !subscription || subscription->empty()) {
        ADD_FAILURE() << "Unexpected subscribe response: " << message;
        return false;
      }
      subscription_id.emplace(*subscription);
      continue;
    }
    std::optional<std::string_view> event_context =
        ExtractContextCreatedId(message);
    if (!event_context) {
      return false;
    }
    seen_contexts.emplace(*event_context);
  }
  return true;
}

bool DriverApiTestBase::UnsubscribeAndDrainContextEvents(
    const Extension& extension,
    int index,
    std::string_view subscription_id) {
  base::DictValue params;
  params.Set("subscriptions", base::ListValue().Append(subscription_id));
  std::optional<int> unsubscribe_id = SendCommandAsync(
      extension, index, "session.unsubscribe", *base::WriteJson(params));
  if (!unsubscribe_id) {
    return false;
  }

  while (true) {
    const base::DictValue message =
        base::test::ParseJsonDict(TakeNext(extension, index));
    if (std::optional<int> id = message.FindInt("id")) {
      if (*id != *unsubscribe_id || !Succeeded(message)) {
        ADD_FAILURE() << "Unexpected unsubscribe response: " << message;
        return false;
      }
      return true;
    }
    if (message.FindStr("method") != kContextCreatedEvent) {
      ADD_FAILURE() << "Unexpected message while unsubscribing: " << message;
      return false;
    }
  }
}

DriverApiTest::DriverApiTest() {
  feature_list_.InitAndEnableFeature(
      bidi_mapper::features::kChromeDriverExtensionApi);
}

DriverApiTest::~DriverApiTest() = default;

void DriverApiTest::SetUpCommandLine(base::CommandLine* command_line) {
  DriverApiTestBase::SetUpCommandLine(command_line);
  command_line->AppendSwitch(switches::kExtensionDriverApi);
}

void DriverApiTest::SetUpOnMainThread() {
  DriverApiTestBase::SetUpOnMainThread();
  host_resolver()->AddRule("*", "127.0.0.1");
}

}  // namespace extensions

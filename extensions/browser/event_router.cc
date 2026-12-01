// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/event_router.h"

#include <stddef.h>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/atomic_sequence_num.h"
#include "base/check_is_test.h"
#include "base/command_line.h"
#include "base/debug/crash_logging.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "components/crx_file/id_util.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/service_worker_context.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/common/child_process_id.h"
#include "extensions/browser/api_activity_monitor.h"
#include "extensions/browser/bad_message.h"
#include "extensions/browser/event_router_factory.h"
#include "extensions/browser/events/event_dispatch_helper.h"
#include "extensions/browser/extension_host.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_user_activation_service.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/extensions_browser_client.h"
#include "extensions/browser/lazy_context_id.h"
#include "extensions/browser/process_manager.h"
#include "extensions/browser/process_map.h"
#include "extensions/browser/script_injection_tracker.h"
#include "extensions/common/api/web_request/web_request_constants.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_api.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/extension_urls.h"
#include "extensions/common/features/feature.h"
#include "extensions/common/features/feature_provider.h"
#include "extensions/common/manifest_handlers/background_info.h"
#include "extensions/common/manifest_handlers/incognito_info.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/common/mojom/event_dispatcher.mojom.h"
#include "extensions/common/permissions/permissions_data.h"
#include "extensions/common/switches.h"
#include "extensions/common/utils/extension_utils.h"
#include "ipc/ipc_channel_proxy.h"
#include "services/preferences/public/cpp/dictionary_value_update.h"
#include "url/origin.h"

using content::BrowserContext;
using content::BrowserThread;
using content::RenderProcessHost;

namespace extensions {

base::TimeDelta kEventAckMetricTimeLimit = base::Minutes(5);

namespace {

using ListenerSet = ListenerRegistrationPhaseMap::ListenerSet;
using PhaseState = ListenerRegistrationPhaseMap::State;

// A message when mojom::EventRouter::AddListenerForMainThread() or
// RemoveListenerForMainThread() is called with an invalid param.
constexpr char kEventListenerWithInvalidParam[] =
    "Tried to manipulate an event listener without a valid extension ID nor "
    "listener URL";

// A message when mojom::EventRouter::AddListenerForServiceWorker() or
// RemoveListenerForServiceWorker() is called with an invalid worker scope URL.
constexpr char kEventListenerWithInvalidWorkerScopeURL[] =
    "Tried to manipulate an event listener for a service worker without a "
    "valid worker scope URL.";

// A message when mojom::EventRouter::AddListenerForServiceWorker() or
// RemoveListenerForServiceWorker() is called with an invalid extension ID.
constexpr char kEventListenerWithInvalidExtensionID[] =
    "Tried to manipulate an event listener for a service worker without a "
    "valid extension ID.";

// A message when mojom::EventRouter::AddListenerForMainThread() or
// AddListenerForServiceWorker() or their Remove counterparts is called with an
// unauthorized extension ID.
constexpr char kEventListenerWithUnauthorizedExtensionID[] =
    "Tried to manipulate an event listener for an unauthorized extension ID.";

// A message when mojom::EventRouter::AddListenerForMainThread() or
// RemoveListenerForMainThread() is called with an unauthorized listener URL.
constexpr char kEventListenerWithUnauthorizedListenerURL[] =
    "Tried to manipulate an event listener for an unauthorized listener URL.";

// A message when mojom::EventRouter::AddListenerForServiceWorker() or
// RemoveListenerForServiceWorker() is called with an unauthorized worker scope
// URL.
constexpr char kEventListenerWithUnauthorizedWorkerScopeURL[] =
    "Tried to manipulate an event listener for an unauthorized worker scope "
    "URL.";

// Sends a notification about an event to the API activity monitor and the
// ExtensionHost for |extension_id| on the UI thread. Can be called from any
// thread.
void NotifyEventDispatched(content::BrowserContext* browser_context,
                           const ExtensionId& extension_id,
                           const std::string& event_name,
                           const base::ListValue& args) {
  // Notify the ApiActivityMonitor about the event dispatch.
  activity_monitor::OnApiEventDispatched(browser_context, extension_id,
                                         event_name, args);
}

// A global identifier used to distinguish extension events.
base::AtomicSequenceNumber g_extension_event_id;

base::debug::CrashKeyString* GetEventNameCrashKey() {
  static auto* crash_key = base::debug::AllocateCrashKeyString(
      "ext_event_name", base::debug::CrashKeySize::Size256);
  return crash_key;
}

// Returns whether a persisted filtered registration for `event_name` matches
// the active webRequest dispatch mode.
//
// When per-context dispatch is enabled, listeners use parent event names
// (e.g. "webRequest.onBeforeRequest"). When disabled, they use sub-event
// names (e.g. "webRequest.onBeforeRequest/s1").
//
// Mismatched entries remain in prefs so a flag flip or rollback is lossless;
// they are cleaned up on the extension's next update.
bool EventMatchesDispatchMode(std::string_view event_name) {
  if (!event_name.starts_with(kWebRequestEventPrefix)) {
    // Only webRequest registrations depend on the dispatch mode.
    return true;
  }
  const bool parent_named = !event_name.contains('/');
  return parent_named ==
         base::FeatureList::IsEnabled(
             extensions_features::kWebRequestPerContextEventDispatch);
}

// Returns a copy of `filtered_events` containing only entries that match the
// active dispatch mode.
base::DictValue GetFilteredEventsMatchingDispatchMode(
    const base::DictValue& filtered_events) {
  base::DictValue matching_events;
  for (const auto [event_name, filters] : filtered_events) {
    if (EventMatchesDispatchMode(event_name)) {
      matching_events.Set(event_name, filters.Clone());
    }
  }
  return matching_events;
}

// Returns whether `filtered_events` contains any webRequest registration.
bool HasFilteredWebRequestEvents(const base::DictValue& filtered_events) {
  return std::ranges::any_of(filtered_events, [](const auto& entry) {
    return entry.first.starts_with(kWebRequestEventPrefix);
  });
}

// For a split-mode extension with incognito access, returns the counterpart
// BrowserContext (incognito if `browser_context` is regular and an OTR context
// exists, or regular if `browser_context` is incognito). Returns nullptr
// otherwise.
//
// Split-mode regular and incognito workers have separate registration phases
// but still share lazy listeners (which are keyed by extension ID). This is
// similar to `EventDispatchHelper::GetIncognitoContextIfAccessible()`, except
// it works in both directions.
// TODO(crbug.com/509627729): Remove once regular and incognito workers stop
// sharing lazy listeners.
content::BrowserContext* GetOtherWorkerContext(
    const ExtensionId& extension_id,
    content::BrowserContext& browser_context) {
  const Extension* extension = ExtensionRegistry::Get(&browser_context)
                                   ->enabled_extensions()
                                   .GetByID(extension_id);
  if (!extension || !IncognitoInfo::IsSplitMode(extension) ||
      !util::IsIncognitoEnabled(extension, &browser_context)) {
    return nullptr;
  }
  ExtensionsBrowserClient* browser_client = ExtensionsBrowserClient::Get();
  if (browser_context.IsOffTheRecord()) {
    return browser_client->GetOriginalContext(&browser_context);
  }
  return browser_client->HasOffTheRecordContext(&browser_context)
             ? browser_client->GetOffTheRecordContext(&browser_context)
             : nullptr;
}

}  // namespace

namespace debug {

// Helper for adding a crash keys for dispatching an extension event over mojom.
//
// It is created each time an event is sent from the browser to the renderer
// process via the EventDispatcher::DispatchEvent interface.
//
// All keys are logged every time this class is instantiated.
class ScopedOOMCrashKey {
 public:
  explicit ScopedOOMCrashKey(const std::string& event_name)
      : event_name_crash_key_(GetEventNameCrashKey(), event_name) {}
  ~ScopedOOMCrashKey() = default;

 private:
  // Extension API event name.
  base::debug::ScopedCrashKeyString event_name_crash_key_;
};

}  // namespace debug

void EventRouter::DispatchExtensionMessage(
    content::RenderProcessHost* rph,
    int worker_thread_id,
    content::BrowserContext* browser_context,
    const mojom::HostID& host_id,
    int event_id,
    const std::string& event_name,
    scoped_refptr<const EventArgs> event_args,
    UserGestureState user_gesture,
    mojom::EventFilteringInfoPtr info,
    mojom::EventDispatcher::DispatchEventCallback callback) {
  CHECK(event_args);
  CHECK(info);
  if (host_id.type == mojom::HostID::HostType::kExtensions) {
    NotifyEventDispatched(browser_context,
                          GenerateExtensionIdFromHostId(host_id), event_name,
                          event_args->data);
  }
  auto params = mojom::DispatchEventParams::New();
  params->worker_thread_id = worker_thread_id;
  params->host_id = host_id.Clone();
  params->event_name = event_name;
  params->event_id = event_id;
  params->is_user_gesture = user_gesture == UserGestureState::kEnabled;
  params->filtering_info = std::move(info);
  RouteDispatchEvent(rph, std::move(params), std::move(event_args),
                     std::move(callback));
}

void EventRouter::RouteDispatchEvent(
    content::RenderProcessHost* rph,
    mojom::DispatchEventParamsPtr params,
    scoped_refptr<const EventArgs> event_args,
    mojom::EventDispatcher::DispatchEventCallback callback) {
  CHECK(observed_process_set_.contains(rph));

  if (params->is_user_gesture &&
      params->host_id->type == mojom::HostID::HostType::kExtensions) {
    ExtensionUserActivationService::Get(browser_context_)
        ->NotifyUserActivation(params->host_id->id);
  }
  int worker_thread_id = params->worker_thread_id;
  mojo::AssociatedRemote<mojom::EventDispatcher>& dispatcher =
      rph_dispatcher_map_[rph][worker_thread_id];

  if (!dispatcher.is_bound()) {
    if (worker_thread_id == kMainThreadId) {
      IPC::ChannelProxy* channel = rph->GetChannel();
      if (!channel) {
        return;
      }
      channel->GetRemoteAssociatedInterface(
          dispatcher.BindNewEndpointAndPassReceiver());
    } else {
      // EventDispatcher for worker threads should be bound at
      // `BindServiceWorkerEventDispatcher`.
      return;
    }
  }

  // The RenderProcessHost might be dead, but if the RenderProcessHost
  // is alive then the dispatcher must be connected.
  CHECK(!rph->IsInitializedAndNotDead() || dispatcher.is_connected());
  debug::ScopedOOMCrashKey oom_crash_key(params->event_name);
  dispatcher->DispatchEvent(std::move(params), std::move(event_args),
                            std::move(callback));
}

// static
EventRouter* EventRouter::Get(content::BrowserContext* browser_context) {
  return EventRouterFactory::GetForBrowserContext(browser_context);
}

// static
std::string EventRouter::GetBaseEventName(const std::string& full_event_name) {
  size_t slash_sep = full_event_name.find('/');
  return full_event_name.substr(0, slash_sep);
}

// static
bool EventRouter::IsSubEventName(std::string_view event) {
  return (event.starts_with(kWebRequestEventPrefix) ||
          event.starts_with(kWebViewEventPrefix)) &&
         event.contains("/");
}

void EventRouter::DispatchEventToSender(
    content::RenderProcessHost* rph,
    content::BrowserContext* browser_context,
    const mojom::HostID& host_id,
    events::HistogramValue histogram_value,
    const std::string& event_name,
    int worker_thread_id,
    int64_t service_worker_version_id,
    scoped_refptr<const EventArgs> event_args,
    mojom::EventFilteringInfoPtr info) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK(event_args);
  CHECK(info);
  int event_id = g_extension_event_id.GetNext();

  auto* registry = ExtensionRegistry::Get(browser_context);
  CHECK(registry);
  const Extension* extension = nullptr;
  if (host_id.type == mojom::HostID::HostType::kExtensions) {
    extension = registry->enabled_extensions().GetByID(host_id.id);
  }

  if (!extension) {
    for (TestObserver& observer : test_observers_) {
      observer.OnNonExtensionEventDispatched(event_name);
    }

    ObserveProcess(rph);
    DispatchExtensionMessage(rph, worker_thread_id, browser_context, host_id,
                             event_id, event_name, std::move(event_args),
                             UserGestureState::kUnknown, std::move(info),
                             base::DoNothing());
    // In this case, we won't log the metric for dispatch_start_time. But this
    // means we aren't dispatching an event to an extension so the metric
    // wouldn't be relevant anyways (e.g. would go to a web page or webUI).
    return;
  }

  IncrementInFlightEvents(
      browser_context, rph, extension, event_id, event_name,
      // Currently `dispatch_start_time`, `lazy_background_active_on_dispatch`,
      // and `histogram_value` args are not used for metrics recording since we
      // do not include events from EventDispatchSource::kDispatchEventToSender.
      /*dispatch_start_time=*/base::TimeTicks::Now(), service_worker_version_id,
      worker_thread_id, EventDispatchSource::kDispatchEventToSender,
      // Background script is active/started at this point.
      /*lazy_background_active_on_dispatch=*/true,
      events::HistogramValue::UNKNOWN);
  ReportEvent(histogram_value, extension,
              /*did_enqueue=*/false);
  mojom::EventDispatcher::DispatchEventCallback callback;
  if (worker_thread_id != kMainThreadId) {
    callback = base::BindOnce(
        &EventRouter::DecrementInFlightEventsForServiceWorker,
        weak_factory_.GetWeakPtr(),
        WorkerId{GenerateExtensionIdFromHostId(host_id), rph->GetID(),
                 service_worker_version_id, worker_thread_id},
        event_id);
  } else if (BackgroundInfo::HasBackgroundPage(extension)) {
    // TODO(crbug.com/40909770): When creating dispatch time metrics for the
    // DispatchEventToSender event flow, ensure this also handles persistent
    // background pages.
    // Although it's unnecessary to decrement in-flight events for non-lazy
    // background pages, we use the logic for event tracking/metrics purposes.
    callback =
        base::BindOnce(&EventRouter::DecrementInFlightEventsForRenderFrameHost,
                       weak_factory_.GetWeakPtr(), rph->GetDeprecatedID(),
                       host_id.id, event_id);
  } else {
    callback = base::DoNothing();
  }
  ObserveProcess(rph);
  DispatchExtensionMessage(rph, worker_thread_id, browser_context, host_id,
                           event_id, event_name, std::move(event_args),
                           UserGestureState::kUnknown, std::move(info),
                           std::move(callback));
}

// static
void EventRouter::BindForRenderer(
    content::ChildProcessId render_process_id,
    mojo::PendingAssociatedReceiver<mojom::EventRouter> receiver) {
  auto* host = RenderProcessHost::FromID(render_process_id);
  if (!host) {
    return;
  }
  // EventRouter might be null for some irregular profile, e.g. the System
  // Profile.
  EventRouter* event_router = EventRouter::Get(host->GetBrowserContext());
  if (!event_router) {
    return;
  }

  event_router->receivers_.Add(event_router, std::move(receiver),
                               render_process_id);
}

void EventRouter::SwapReceiverForTesting(
    content::ChildProcessId render_process_id,
    mojom::EventRouter* new_impl) {
  // We don't have the ReceiverId for the receiver stored anywhere, so loop
  // through existing receivers to find the ReceiverId and use it to find the
  // correct receiver to swap for testing.
  for (auto& [receiver_id, render_process_id_ptr] :
       receivers_.GetAllContexts()) {
    if (render_process_id_ptr && *render_process_id_ptr == render_process_id) {
      std::ignore =
          receivers_.SwapImplForTesting(receiver_id, new_impl);  // IN-TEST
      return;
    }
  }

  // There was no receiver to swap, maybe it was destroyed before this method
  // was called?
  NOTREACHED();
}

EventRouter::EventRouter(BrowserContext* browser_context,
                         ExtensionPrefs* extension_prefs)
    : browser_context_(browser_context),
      extension_prefs_(extension_prefs),
      lazy_event_dispatch_util_(browser_context_),
      listener_registration_phases_(
          base::BindRepeating(&EventRouter::OnListenerRegistrationPhaseFinished,
                              base::Unretained(this))) {
  extension_registry_observation_.Observe(
      ExtensionRegistry::Get(browser_context_));
  process_manager_observation_.Observe(ProcessManager::Get(browser_context_));
}

EventRouter::~EventRouter() {
  for (content::RenderProcessHost* process : observed_process_set_) {
    process->RemoveObserver(this);
  }
}

content::RenderProcessHost*
EventRouter::GetRenderProcessHostForCurrentReceiver() const {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  auto* process = RenderProcessHost::FromID(receivers_.current_context());

  // process might be nullptr when IPC race with RenderProcessHost destruction.
  // This may only happen in scenarios that are already inherently racy, so
  // returning nullptr (and dropping the IPC) is okay and won't lead to any
  // additional risk of data loss.
  return process;
}

bool EventRouter::IsExtensionEnabled(const ExtensionId& extension_id) const {
  return ExtensionRegistry::Get(browser_context_)
      ->enabled_extensions()
      .Contains(extension_id);
}

bool EventRouter::ShouldIgnoreListenerMessageForUnloadedExtension(
    const ExtensionId& extension_id) const {
  return !extension_id.empty() && !IsExtensionEnabled(extension_id);
}

bool EventRouter::IsProcessAuthorizedForMainThreadExtensionListener(
    const ExtensionId& extension_id,
    RenderProcessHost& process) const {
  // The process must be authorized to host the extension. This includes regular
  // extension processes, but also processes that have had a content script or
  // user script injected into them (since those run in the web page's process).
  return IsProcessAuthorizedForExtensionProcessListener(extension_id,
                                                        process) ||
         ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
             process, extension_id) ||
         ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
             process, extension_id);
}

bool EventRouter::IsProcessAuthorizedForExtensionProcessListener(
    const ExtensionId& extension_id,
    RenderProcessHost& process) const {
  return ProcessMap::Get(browser_context_)
      ->Contains(extension_id, process.GetID());
}

bool EventRouter::CanProcessAccessOrigin(RenderProcessHost& process,
                                         const GURL& url) const {
  // NOTE: `url::Origin::Create()` loses any inherited parent origin (e.g. for
  // "about:blank"), but that's ok because `CanAccessDataForOrigin()` allows
  // opaque origins without precursors for a live renderer process.
  return content::ChildProcessSecurityPolicy::GetInstance()
      ->CanAccessDataForOrigin(process.GetDeprecatedID(),
                               url::Origin::Create(url));
}

void EventRouter::ReportUnauthorizedExtensionProcess(
    const ExtensionId& extension_id,
    std::string_view event_name,
    RenderProcessHost& process) {
  // TODO(crbug.com/531900625): Remove these crash keys (and the `event_name`
  // plumbing) once the cause of these renderer kills is understood.
  SCOPED_CRASH_KEY_STRING64("EventRouter", "extension_id", extension_id);
  SCOPED_CRASH_KEY_STRING64("EventRouter", "event_name", event_name);

  // How many extensions ScriptInjectionTracker believes have run content
  // scripts in `process`.
  SCOPED_CRASH_KEY_NUMBER(
      "EventRouter", "cs_ext_count",
      ScriptInjectionTracker::GetExtensionsThatRanContentScriptsInProcess(
          process)
          .size());

  SCOPED_CRASH_KEY_BOOL(
      "EventRouter", "cpsp_allows_origin",
      CanProcessAccessOrigin(
          process, Extension::GetBaseURLFromExtensionId(extension_id)));

  // The extension that `ProcessMap` currently associates with `process`.
  ProcessMap* process_map = ProcessMap::Get(browser_context_);
  SCOPED_CRASH_KEY_STRING64(
      "EventRouter", "process_map_entry",
      process_map ? process_map->GetExtensionIdForProcess(process.GetID())
                        .value_or("none")
                  : "none");

  // Whether ProcessManager tracks a worker for this extension in `process`.
  ProcessManager* process_manager = ProcessManager::Get(browser_context_);
  const std::vector<WorkerId> workers =
      process_manager
          ? process_manager->GetServiceWorkersForExtension(extension_id)
          : std::vector<WorkerId>();
  const bool worker_known =
      std::ranges::any_of(workers, [&process](const WorkerId& worker_id) {
        return worker_id.render_process_id == process.GetID();
      });
  SCOPED_CRASH_KEY_BOOL("EventRouter", "worker_known", worker_known);

  // How many workers ProcessManager tracks for this extension, in any process.
  SCOPED_CRASH_KEY_NUMBER("EventRouter", "worker_count", workers.size());

  // Whether ProcessMap associates this extension with any process. Unlike
  // `worker_count`, this includes processes whose worker hasn't finished
  // starting yet, since ProcessMap is updated when a process is assigned.
  SCOPED_CRASH_KEY_BOOL(
      "EventRouter", "ext_has_any_process",
      process_map && process_map->ExtensionHasProcess(extension_id));

  // Time since `process` was last (re)initialized.
  const base::TimeTicks last_init_time = process.GetLastInitTime();
  SCOPED_CRASH_KEY_NUMBER(
      "EventRouter", "process_age_ms",
      last_init_time.is_null()
          ? -1
          : (base::TimeTicks::Now() - last_init_time).InMilliseconds());

  receivers_.ReportBadMessage(kEventListenerWithUnauthorizedExtensionID);
}

bool EventRouter::ValidateMainThreadListenerOwner(
    const mojom::EventListenerOwner& listener_owner,
    std::string_view event_name,
    RenderProcessHost& process,
    bool require_extension_process) {
  if (listener_owner.is_extension_id()) {
    const ExtensionId& extension_id = listener_owner.get_extension_id();
    // Return false to indicate the message shouldn't be processed, but don't
    // report it as a bad message -- this scenario can legitimately happen.
    if (ShouldIgnoreListenerMessageForUnloadedExtension(extension_id)) {
      return false;
    }

    // Content and user script processes may add/remove active main-thread
    // listeners, but lazy listener state is extension-owned persisted state and
    // must only be changed by a process hosting that extension.
    const bool is_authorized =
        require_extension_process
            ? IsProcessAuthorizedForExtensionProcessListener(extension_id,
                                                             process)
            : IsProcessAuthorizedForMainThreadExtensionListener(extension_id,
                                                                process);
    if (!is_authorized) {
      ReportUnauthorizedExtensionProcess(extension_id, event_name, process);
      return false;
    }
    return true;
  }

  if (listener_owner.is_listener_url() &&
      listener_owner.get_listener_url().is_valid() &&
      !require_extension_process) {
    if (!CanProcessAccessOrigin(process, listener_owner.get_listener_url())) {
      receivers_.ReportBadMessage(kEventListenerWithUnauthorizedListenerURL);
      return false;
    }
    return true;
  }

  receivers_.ReportBadMessage(kEventListenerWithInvalidParam);
  return false;
}

bool EventRouter::ValidateServiceWorkerListenerForExtension(
    const ExtensionId& extension_id,
    std::string_view event_name,
    const GURL& worker_scope_url,
    RenderProcessHost& process) {
  if (!worker_scope_url.is_valid()) {
    receivers_.ReportBadMessage(kEventListenerWithInvalidWorkerScopeURL);
    return false;
  }

  if (ShouldIgnoreListenerMessageForUnloadedExtension(extension_id)) {
    return false;
  }

  if (!Extension::CreateOriginFromExtensionId(extension_id)
           .IsSameOriginWith(worker_scope_url)) {
    receivers_.ReportBadMessage(kEventListenerWithUnauthorizedWorkerScopeURL);
    return false;
  }

  // Service worker listener updates represent extension background-context
  // state. A process that merely ran an extension content or user script is not
  // authorized to mutate that state.
  if (!IsProcessAuthorizedForExtensionProcessListener(extension_id, process)) {
    ReportUnauthorizedExtensionProcess(extension_id, event_name, process);
    return false;
  }

  if (!CanProcessAccessOrigin(process, worker_scope_url)) {
    receivers_.ReportBadMessage(kEventListenerWithUnauthorizedWorkerScopeURL);
    return false;
  }

  return true;
}

void EventRouter::AddListenerForMainThread(
    mojom::EventListenerPtr event_listener) {
  auto* process = GetRenderProcessHostForCurrentReceiver();
  if (!process) {
    return;
  }

  const mojom::EventListenerOwner& listener_owner =
      *event_listener->listener_owner;
  if (!ValidateMainThreadListenerOwner(listener_owner,
                                       event_listener->event_name, *process,
                                       /*require_extension_process=*/false)) {
    return;
  }

  if (listener_owner.is_extension_id()) {
    AddEventListener(event_listener->event_name, process,
                     listener_owner.get_extension_id());
  } else {
    DCHECK(listener_owner.is_listener_url());
    AddEventListenerForURL(event_listener->event_name, process,
                           listener_owner.get_listener_url());
  }
}

void EventRouter::AddListenerForServiceWorker(
    mojom::EventListenerPtr event_listener,
    mojom::ServiceWorkerContextPtr service_worker_context) {
  auto* process = GetRenderProcessHostForCurrentReceiver();
  if (!process) {
    return;
  }

  const mojom::EventListenerOwner& listener_owner =
      *event_listener->listener_owner;
  if (!listener_owner.is_extension_id()) {
    receivers_.ReportBadMessage(kEventListenerWithInvalidExtensionID);
    return;
  }

  const ExtensionId& extension_id = listener_owner.get_extension_id();
  if (!ValidateServiceWorkerListenerForExtension(
          extension_id, event_listener->event_name,
          service_worker_context->scope_url, *process)) {
    return;
  }

  AddServiceWorkerEventListener(extension_id, event_listener->event_name,
                                *service_worker_context, process);
}

void EventRouter::AddLazyListenerForMainThread(const ExtensionId& extension_id,
                                               const std::string& event_name) {
  auto* process = GetRenderProcessHostForCurrentReceiver();
  if (!process) {
    return;
  }

  if (ShouldIgnoreListenerMessageForUnloadedExtension(extension_id)) {
    return;
  }

  if (!IsProcessAuthorizedForExtensionProcessListener(extension_id, *process)) {
    ReportUnauthorizedExtensionProcess(extension_id, event_name, *process);
    return;
  }

  AddLazyListenerForMainThreadImpl(extension_id, event_name);
}

void EventRouter::AddLazyListenerForMainThreadImpl(
    const ExtensionId& extension_id,
    const std::string& event_name) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  std::unique_ptr<EventListener> listener = EventListener::CreateLazyListener(
      event_name, extension_id, browser_context_, false, GURL(), std::nullopt);
  AddLazyEventListenerImpl(*browser_context_, std::move(listener));
}

void EventRouter::AddLazyListenerForServiceWorker(
    const ExtensionId& extension_id,
    const GURL& worker_scope_url,
    const std::string& event_name) {
  auto* process = GetRenderProcessHostForCurrentReceiver();
  if (!process) {
    return;
  }

  if (!ValidateServiceWorkerListenerForExtension(extension_id, event_name,
                                                 worker_scope_url, *process)) {
    return;
  }

  AddLazyListenerForServiceWorkerImpl(*process->GetBrowserContext(),
                                      extension_id, worker_scope_url,
                                      event_name);
}

void EventRouter::AddLazyListenerForServiceWorkerImpl(
    content::BrowserContext& browser_context,
    const ExtensionId& extension_id,
    const GURL& worker_scope_url,
    const std::string& event_name) {
  // TODO(richardzh): Passing in browser context from the process.
  // Browser context is added to listener object in order to separate lazy
  // listeners for regular and incognito(split) context. The first step adds
  // browser context member to EventListener object. The next step is to
  // assign correct browser context and use it to create both lazy
  // listeners.
  std::unique_ptr<EventListener> listener = EventListener::CreateLazyListener(
      event_name, extension_id, browser_context_,
      /*is_for_service_worker=*/true, worker_scope_url,
      /*filter=*/std::nullopt);
  AddLazyEventListenerImpl(browser_context, std::move(listener));
}

void EventRouter::AddFilteredListenerForMainThread(
    mojom::EventListenerOwnerPtr listener_owner,
    const std::string& event_name,
    base::DictValue filter,
    bool add_lazy_listener) {
  auto* process = GetRenderProcessHostForCurrentReceiver();
  if (!process) {
    return;
  }

  if (!ValidateMainThreadListenerOwner(
          *listener_owner, event_name, *process,
          /*require_extension_process=*/add_lazy_listener)) {
    return;
  }

  AddFilteredEventListener(event_name, process, std::move(listener_owner),
                           nullptr, std::move(filter), add_lazy_listener);
}

void EventRouter::AddFilteredListenerForServiceWorker(
    const ExtensionId& extension_id,
    const std::string& event_name,
    mojom::ServiceWorkerContextPtr service_worker_context,
    base::DictValue filter,
    bool add_lazy_listener) {
  auto* process = GetRenderProcessHostForCurrentReceiver();
  if (!process) {
    return;
  }

  if (!ValidateServiceWorkerListenerForExtension(
          extension_id, event_name, service_worker_context->scope_url,
          *process)) {
    return;
  }

  AddFilteredEventListener(
      event_name, process,
      mojom::EventListenerOwner::NewExtensionId(extension_id),
      service_worker_context.get(), std::move(filter), add_lazy_listener);
}

void EventRouter::RemoveListenerForMainThread(
    mojom::EventListenerPtr event_listener) {
  auto* process = GetRenderProcessHostForCurrentReceiver();
  if (!process) {
    return;
  }

  const mojom::EventListenerOwner& listener_owner =
      *event_listener->listener_owner;
  if (!ValidateMainThreadListenerOwner(listener_owner,
                                       event_listener->event_name, *process,
                                       /*require_extension_process=*/false)) {
    return;
  }

  if (listener_owner.is_extension_id()) {
    RemoveEventListener(event_listener->event_name, process,
                        listener_owner.get_extension_id());
  } else {
    DCHECK(listener_owner.is_listener_url());
    RemoveEventListenerForURL(event_listener->event_name, process,
                              listener_owner.get_listener_url());
  }
}

void EventRouter::RemoveListenerForServiceWorker(
    mojom::EventListenerPtr event_listener,
    mojom::ServiceWorkerContextPtr service_worker_context) {
  auto* process = GetRenderProcessHostForCurrentReceiver();
  if (!process) {
    return;
  }

  const mojom::EventListenerOwner& listener_owner =
      *event_listener->listener_owner;
  if (!listener_owner.is_extension_id()) {
    receivers_.ReportBadMessage(kEventListenerWithInvalidExtensionID);
    return;
  }

  const ExtensionId& extension_id = listener_owner.get_extension_id();
  if (!ValidateServiceWorkerListenerForExtension(
          extension_id, event_listener->event_name,
          service_worker_context->scope_url, *process)) {
    return;
  }

  RemoveServiceWorkerEventListener(extension_id, event_listener->event_name,
                                   *service_worker_context, process);
}

void EventRouter::RemoveLazyListenerForMainThread(
    const ExtensionId& extension_id,
    const std::string& event_name) {
  auto* process = GetRenderProcessHostForCurrentReceiver();
  if (!process) {
    return;
  }

  if (ShouldIgnoreListenerMessageForUnloadedExtension(extension_id)) {
    return;
  }

  if (!IsProcessAuthorizedForExtensionProcessListener(extension_id, *process)) {
    ReportUnauthorizedExtensionProcess(extension_id, event_name, *process);
    return;
  }

  RemoveLazyListenerForMainThreadImpl(extension_id, event_name);
}

void EventRouter::RemoveLazyListenerForMainThreadImpl(
    const ExtensionId& extension_id,
    const std::string& event_name) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  std::unique_ptr<EventListener> listener = EventListener::CreateLazyListener(
      event_name, extension_id, browser_context_, false, GURL(), std::nullopt);
  RemoveLazyEventListenerImpl(*browser_context_, std::move(listener));
}

void EventRouter::RemoveLazyListenerForServiceWorker(
    const ExtensionId& extension_id,
    const GURL& worker_scope_url,
    const std::string& event_name) {
  auto* process = GetRenderProcessHostForCurrentReceiver();
  if (!process) {
    return;
  }

  if (!ValidateServiceWorkerListenerForExtension(extension_id, event_name,
                                                 worker_scope_url, *process)) {
    return;
  }

  RemoveLazyListenerForServiceWorkerImpl(*process->GetBrowserContext(),
                                         extension_id, worker_scope_url,
                                         event_name);
}

void EventRouter::RemoveLazyListenerForServiceWorkerImpl(
    content::BrowserContext& browser_context,
    const ExtensionId& extension_id,
    const GURL& worker_scope_url,
    const std::string& event_name) {
  // TODO(richardzh): Passing in browser context from the process.
  // Browser context is added to listener object in order to separate lazy
  // listeners for regular and incognito(split) context. The first step adds
  // browser context member to EventListener object. The next step is to
  // assign correct browser context and use it to create both lazy
  // listeners.
  std::unique_ptr<EventListener> listener = EventListener::CreateLazyListener(
      event_name, extension_id, browser_context_,
      /*is_for_service_worker=*/true, worker_scope_url,
      /*filter=*/std::nullopt);
  RemoveLazyEventListenerImpl(browser_context, std::move(listener));
}

void EventRouter::RemoveFilteredListenerForMainThread(
    mojom::EventListenerOwnerPtr listener_owner,
    const std::string& event_name,
    base::DictValue filter,
    bool remove_lazy_listener) {
  auto* process = GetRenderProcessHostForCurrentReceiver();
  if (!process) {
    return;
  }

  if (!ValidateMainThreadListenerOwner(
          *listener_owner, event_name, *process,
          /*require_extension_process=*/remove_lazy_listener)) {
    return;
  }

  RemoveFilteredEventListener(event_name, process, std::move(listener_owner),
                              nullptr, std::move(filter), remove_lazy_listener);
}

void EventRouter::RemoveFilteredListenerForServiceWorker(
    const ExtensionId& extension_id,
    const std::string& event_name,
    mojom::ServiceWorkerContextPtr service_worker_context,
    base::DictValue filter,
    bool remove_lazy_listener) {
  auto* process = GetRenderProcessHostForCurrentReceiver();
  if (!process) {
    return;
  }

  if (!ValidateServiceWorkerListenerForExtension(
          extension_id, event_name, service_worker_context->scope_url,
          *process)) {
    return;
  }

  RemoveFilteredEventListener(
      event_name, process,
      mojom::EventListenerOwner::NewExtensionId(extension_id),
      service_worker_context.get(), std::move(filter), remove_lazy_listener);
}

void EventRouter::AddEventListener(const std::string& event_name,
                                   RenderProcessHost* process,
                                   const ExtensionId& extension_id) {
  listeners_.AddListener(EventListener::ForExtension(event_name, extension_id,
                                                     process, std::nullopt));
  CHECK(observed_process_set_.contains(process));
}

void EventRouter::AddServiceWorkerEventListener(
    const ExtensionId& extension_id,
    const std::string& event_name,
    const mojom::ServiceWorkerContext& service_worker_context,
    RenderProcessHost* process) {
  listeners_.AddListener(EventListener::ForExtensionServiceWorker(
      event_name, extension_id, process, process->GetBrowserContext(),
      service_worker_context.scope_url, service_worker_context.version_id,
      service_worker_context.thread_id, std::nullopt));
  CHECK(observed_process_set_.contains(process));
}

void EventRouter::RemoveEventListener(const std::string& event_name,
                                      RenderProcessHost* process,
                                      const ExtensionId& extension_id) {
  std::unique_ptr<EventListener> listener = EventListener::ForExtension(
      event_name, extension_id, process, std::nullopt);
  listeners_.RemoveListener(listener.get());
}

void EventRouter::RemoveServiceWorkerEventListener(
    const ExtensionId& extension_id,
    const std::string& event_name,
    const mojom::ServiceWorkerContext& service_worker_context,
    RenderProcessHost* process) {
  std::unique_ptr<EventListener> listener =
      EventListener::ForExtensionServiceWorker(
          event_name, extension_id, process, process->GetBrowserContext(),
          service_worker_context.scope_url, service_worker_context.version_id,
          service_worker_context.thread_id, std::nullopt);
  listeners_.RemoveListener(listener.get());
}

void EventRouter::AddEventListenerForURL(const std::string& event_name,
                                         RenderProcessHost* process,
                                         const GURL& listener_url) {
  listeners_.AddListener(
      EventListener::ForURL(event_name, listener_url, process, std::nullopt));
  CHECK(observed_process_set_.contains(process));
}

void EventRouter::RemoveEventListenerForURL(const std::string& event_name,
                                            RenderProcessHost* process,
                                            const GURL& listener_url) {
  std::unique_ptr<EventListener> listener =
      EventListener::ForURL(event_name, listener_url, process, std::nullopt);
  listeners_.RemoveListener(listener.get());
}

void EventRouter::RegisterObserver(Observer* observer,
                                   const std::string& event_name) {
  // Observing sub-event names like "foo.onBar/123" is not allowed.
  DCHECK(!event_name.contains('/'));
  auto& observers = observer_map_[event_name];
  if (!observers) {
    observers = std::make_unique<Observers>();
  }

  observers->AddObserver(observer);
}

void EventRouter::UnregisterObserver(Observer* observer) {
  for (auto& it : observer_map_) {
    it.second->RemoveObserver(observer);
  }
}

void EventRouter::AddObserverForTesting(TestObserver* observer) {
  test_observers_.AddObserver(observer);
}

void EventRouter::RemoveObserverForTesting(TestObserver* observer) {
  test_observers_.RemoveObserver(observer);
}

void EventRouter::OnListenerAdded(const EventListener* listener) {
  RenderProcessHost* process = listener->process();
  content::ChildProcessId render_process_id;
  if (process) {
    render_process_id = process->GetID();
    ObserveProcess(process);
  }

  const EventListenerInfo details(
      listener->event_name(), listener->extension_id(),
      listener->listener_url(), listener->filter(), listener->browser_context(),
      render_process_id, listener->worker_thread_id(),
      listener->service_worker_version_id(), listener->IsLazy());
  std::string base_event_name = GetBaseEventName(listener->event_name());
  auto it = observer_map_.find(base_event_name);
  if (it != observer_map_.end()) {
    for (auto& observer : *it->second) {
      observer.OnListenerAdded(details);
    }
  }
}

void EventRouter::OnListenerRemoved(const EventListener* listener) {
  auto render_process_id = listener->process() ? listener->process()->GetID()
                                               : content::ChildProcessId();
  const EventListenerInfo details(
      listener->event_name(), listener->extension_id(),
      listener->listener_url(), listener->filter(), listener->browser_context(),
      render_process_id, listener->worker_thread_id(),
      listener->service_worker_version_id(), listener->IsLazy());
  std::string base_event_name = GetBaseEventName(listener->event_name());
  auto it = observer_map_.find(base_event_name);
  if (it != observer_map_.end()) {
    for (auto& observer : *it->second) {
      observer.OnListenerRemoved(details);
    }
  }
}

void EventRouter::OnListenerUpdated(const EventListener* listener) {
  // `UpdateFilter()` only updates lazy listeners, which have no process.
  CHECK(listener->IsLazy());

  const EventListenerInfo details(
      listener->event_name(), listener->extension_id(),
      listener->listener_url(), listener->filter(), listener->browser_context(),
      content::ChildProcessId(), listener->worker_thread_id(),
      listener->service_worker_version_id(), listener->IsLazy());

  std::string base_event_name = GetBaseEventName(listener->event_name());
  auto it = observer_map_.find(base_event_name);
  if (it != observer_map_.end()) {
    for (auto& observer : *it->second) {
      observer.OnListenerUpdated(details);
    }
  }
}

void EventRouter::ObserveProcess(RenderProcessHost* process) {
  CHECK(process);
  bool inserted = observed_process_set_.insert(process).second;
  if (inserted) {
    process->AddObserver(this);
  }
}

void EventRouter::RenderProcessExited(
    RenderProcessHost* host,
    const content::ChildProcessTerminationInfo& info) {
  listeners_.RemoveListenersForProcess(host);
  event_ack_data_.ClearUnackedEventsForRenderProcess(host->GetDeprecatedID());
  observed_process_set_.erase(host);
  rph_dispatcher_map_.erase(host);
  host->RemoveObserver(this);
}

void EventRouter::RenderProcessHostDestroyed(RenderProcessHost* host) {
  listeners_.RemoveListenersForProcess(host);
  event_ack_data_.ClearUnackedEventsForRenderProcess(host->GetDeprecatedID());
  observed_process_set_.erase(host);
  rph_dispatcher_map_.erase(host);
  host->RemoveObserver(this);
}

void EventRouter::AddFilteredEventListener(
    const std::string& event_name,
    RenderProcessHost* process,
    mojom::EventListenerOwnerPtr listener_owner,
    mojom::ServiceWorkerContext* service_worker_context,
    const base::DictValue& filter,
    bool add_lazy_listener) {
  const bool is_for_service_worker = !!service_worker_context;
  std::unique_ptr<EventListener> regular_listener;
  std::unique_ptr<EventListener> lazy_listener;
  if (is_for_service_worker && listener_owner->is_extension_id()) {
    regular_listener = EventListener::ForExtensionServiceWorker(
        event_name, listener_owner->get_extension_id(), process,
        process->GetBrowserContext(), service_worker_context->scope_url,
        service_worker_context->version_id, service_worker_context->thread_id,
        filter.Clone());
    if (add_lazy_listener) {
      // TODO(richardzh): take browser context from the process instead of the
      // regular browser context attached to the event router. Browser context
      // is introduced to listener in order to separate lazy listeners for
      // regular and incognito(split) context. The first step is adding the
      // browser context as a member of EventListener object. The next step is
      // to assign correct browser context and use it to create both lazy
      // listeners.
      lazy_listener = EventListener::CreateLazyListener(
          event_name, listener_owner->get_extension_id(), browser_context_,
          true, service_worker_context->scope_url, filter.Clone());
    }
  } else if (listener_owner->is_extension_id()) {
    regular_listener = EventListener::ForExtension(
        event_name, listener_owner->get_extension_id(), process,
        filter.Clone());
    if (add_lazy_listener) {
      lazy_listener = EventListener::CreateLazyListener(
          event_name, listener_owner->get_extension_id(), browser_context_,
          false, GURL(), filter.Clone());
    }
  } else if (listener_owner->is_listener_url() && !add_lazy_listener) {
    regular_listener =
        EventListener::ForURL(event_name, listener_owner->get_listener_url(),
                              process, filter.Clone());
  } else {
    mojo::ReportBadMessage(kEventListenerWithInvalidParam);
    return;
  }

  // We don't want to add listeners if the owner is a disabled extension.
  // This can occur due to a race condition where an extension is unloaded
  // in the browser process before the renderer has fully shut down.
  bool should_add_listener = true;
  if (listener_owner->is_extension_id()) {
    const ExtensionId& extension_id = listener_owner->get_extension_id();
    should_add_listener =
        extension_id.empty() || IsExtensionEnabled(extension_id);
  }

  if (should_add_listener) {
    listeners_.AddListener(std::move(regular_listener));
    CHECK(observed_process_set_.contains(process));
  }

  DCHECK_EQ(add_lazy_listener, !!lazy_listener);
  if (lazy_listener) {
    AddLazyEventListenerImpl(*process->GetBrowserContext(),
                             std::move(lazy_listener));
  }
}

void EventRouter::RemoveFilteredEventListener(
    const std::string& event_name,
    RenderProcessHost* process,
    mojom::EventListenerOwnerPtr listener_owner,
    mojom::ServiceWorkerContext* service_worker_context,
    const base::DictValue& filter,
    bool remove_lazy_listener) {
  const bool is_for_service_worker = !!service_worker_context;
  std::unique_ptr<EventListener> listener;
  if (is_for_service_worker && listener_owner->is_extension_id()) {
    listener = EventListener::ForExtensionServiceWorker(
        event_name, listener_owner->get_extension_id(), process,
        process->GetBrowserContext(), service_worker_context->scope_url,
        service_worker_context->version_id, service_worker_context->thread_id,
        filter.Clone());
  } else if (listener_owner->is_extension_id()) {
    listener = EventListener::ForExtension(event_name,
                                           listener_owner->get_extension_id(),
                                           process, filter.Clone());

  } else if (listener_owner->is_listener_url() && !remove_lazy_listener) {
    listener =
        EventListener::ForURL(event_name, listener_owner->get_listener_url(),
                              process, filter.Clone());
  } else {
    mojo::ReportBadMessage(kEventListenerWithInvalidParam);
    return;
  }

  listeners_.RemoveListener(listener.get());

  if (remove_lazy_listener) {
    listener->MakeLazy();
    RemoveLazyEventListenerImpl(*process->GetBrowserContext(),
                                std::move(listener));
  }
}

bool EventRouter::HasEventListener(const std::string& event_name) const {
  return listeners_.HasListenerForEvent(event_name);
}

bool EventRouter::HasEventListenerOutsideProcess(
    const std::string& event_name,
    content::ChildProcessId process_id) const {
  return listeners_.HasListenerForEventOutsideProcess(browser_context_,
                                                      event_name, process_id);
}

void EventRouter::AddEventListenerForTesting(  // IN-TEST
    const std::string& event_name,
    content::RenderProcessHost* process,
    const ExtensionId& extension_id) {
  ObserveProcess(process);
  AddEventListener(event_name, process, extension_id);
}

bool EventRouter::ExtensionHasEventListener(
    const ExtensionId& extension_id,
    const std::string& event_name) const {
  return listeners_.HasListenerForExtension(extension_id, event_name);
}

bool EventRouter::URLHasEventListener(const GURL& url,
                                      const std::string& event_name) const {
  return listeners_.HasListenerForURL(url, event_name);
}

std::set<std::string> EventRouter::GetRegisteredEvents(
    const ExtensionId& extension_id,
    RegisteredEventType type) const {
  std::set<std::string> events;
  if (!extension_prefs_) {
    return events;
  }

  const char* pref_key = type == RegisteredEventType::kLazy
                             ? kRegisteredLazyEvents
                             : kRegisteredServiceWorkerEvents;
  const base::ListValue* events_value =
      extension_prefs_->ReadPrefAsList(extension_id, pref_key);
  if (!events_value) {
    return events;
  }

  for (const base::Value& event_val : *events_value) {
    const std::string* event = event_val.GetIfString();
    if (event) {
      events.insert(*event);
    }
  }
  return events;
}

void EventRouter::ClearRegisteredEventsForTest(
    const ExtensionId& extension_id) {
  SetRegisteredEvents(extension_id, std::set<std::string>(),
                      RegisteredEventType::kLazy);
  SetRegisteredEvents(extension_id, std::set<std::string>(),
                      RegisteredEventType::kServiceWorker);
}

bool EventRouter::HasLazyEventListenerForTesting(
    const std::string& event_name) {
  EventListenerMap::ListenerSpan listeners =
      listeners_.GetEventListenersByName(event_name);
  return std::ranges::any_of(
      listeners, [](const std::unique_ptr<EventListener>& listener) {
        return listener->IsLazy();
      });
}

bool EventRouter::HasNonLazyEventListenerForTesting(
    const std::string& event_name) {
  EventListenerMap::ListenerSpan listeners =
      listeners_.GetEventListenersByName(event_name);
  return std::ranges::any_of(
      listeners, [](const std::unique_ptr<EventListener>& listener) {
        return !listener->IsLazy();
      });
}

bool EventRouter::HasLazyEventListenerWithFilterForTesting(
    const std::string& event_name,
    const base::DictValue& filter) {
  EventListenerMap::ListenerSpan listeners =
      listeners_.GetEventListenersByName(event_name);
  return std::ranges::any_of(
      listeners, [&filter](const std::unique_ptr<EventListener>& listener) {
        return listener->IsLazy() && listener->filter() &&
               *listener->filter() == filter;
      });
}

void EventRouter::RemoveFilterFromEvent(const std::string& event_name,
                                        const ExtensionId& extension_id,
                                        bool is_for_service_worker,
                                        const base::DictValue& filter) {
  ExtensionPrefs::ScopedDictionaryUpdate update(
      extension_prefs_, extension_id,
      is_for_service_worker ? kFilteredServiceWorkerEvents : kFilteredEvents);
  // Use Get() instead of Create() so removals do not create the preference.
  auto filtered_events = update.Get();
  base::ListValue* filter_list = nullptr;
  if (!filtered_events ||
      !filtered_events->GetListWithoutPathExpansion(event_name, &filter_list)) {
    return;
  }
  const base::DictValue& (base::Value::*get_dict)() const =
      &base::Value::GetDict;
  auto it = std::ranges::find(*filter_list, filter, get_dict);
  if (it != filter_list->end()) {
    filter_list->erase(it);
  }
  // Erase the entry when its filter list is empty. Avoid path expansion because
  // event names can contain '.'.
  if (filter_list->empty()) {
    filtered_events->RemoveWithoutPathExpansion(event_name,
                                                /*out_value=*/nullptr);
  }
}

const base::DictValue* EventRouter::GetFilteredEvents(
    const ExtensionId& extension_id,
    RegisteredEventType type) {
  const char* pref_key = type == RegisteredEventType::kLazy
                             ? kFilteredEvents
                             : kFilteredServiceWorkerEvents;
  return extension_prefs_->ReadPrefAsDict(extension_id, pref_key);
}

void EventRouter::BroadcastEvent(std::unique_ptr<Event> event) {
  for (TestObserver& observer : test_observers_) {
    observer.OnWillBroadcastEvent(*event);
  }
  DispatchEventImpl(std::string(), GURL(), std::move(event));
}

void EventRouter::DispatchEventToExtension(const ExtensionId& extension_id,
                                           std::unique_ptr<Event> event) {
  DCHECK(!extension_id.empty());
  DispatchEventImpl(extension_id, GURL(), std::move(event));
}

void EventRouter::DispatchEventToURL(const GURL& url,
                                     std::unique_ptr<Event> event) {
  DCHECK(!url.is_empty());
  DispatchEventImpl(std::string(), url, std::move(event));
}

void EventRouter::DispatchEventWithLazyListener(const ExtensionId& extension_id,
                                                std::unique_ptr<Event> event) {
  CHECK(crx_file::id_util::IdIsValid(extension_id));
  const Extension* extension = ExtensionRegistry::Get(browser_context_)
                                   ->enabled_extensions()
                                   .GetByID(extension_id);
  if (!extension) {
    return;
  }

  if (ExtensionHasEventListener(extension_id, event->event_name)) {
    DispatchEventToExtension(extension_id, std::move(event));
    return;
  }

  // Add a temporary lazy listener so the event wakes the extension. The
  // extension didn't register it, so don't persist it or record it in a
  // registration phase.
  const bool is_for_service_worker =
      BackgroundInfo::IsServiceWorkerBased(extension);
  std::unique_ptr<EventListener> listener = EventListener::CreateLazyListener(
      event->event_name, extension_id, browser_context_, is_for_service_worker,
      is_for_service_worker ? extension->url() : GURL(),
      /*filter=*/std::nullopt);
  listeners_.AddListener(listener->Copy());
  DispatchEventToExtension(extension_id, std::move(event));
  listeners_.RemoveListener(listener.get());
}

void EventRouter::DispatchEventImpl(const std::string& restrict_to_extension_id,
                                    const GURL& restrict_to_url,
                                    std::unique_ptr<Event> event) {
  event->dispatch_start_time = base::TimeTicks::Now();
  DCHECK(event);
  // We don't expect to get events from a completely different browser context.
  DCHECK(!event->restrict_to_browser_context ||
         ExtensionsBrowserClient::Get()->IsSameContext(
             browser_context_, event->restrict_to_browser_context));

  // Don't dispatch events to observers if the browser is shutting down.
  if (browser_context_->ShutdownStarted()) {
    return;
  }

  for (TestObserver& observer : test_observers_) {
    observer.OnWillDispatchEvent(*event);
  }

  EventDispatchHelper::DispatchEvent(
      *browser_context_, listeners_, listener_registration_phases_,
      base::BindRepeating(&EventRouter::DispatchPendingEvent,
                          weak_factory_.GetWeakPtr()),
      base::BindRepeating(&EventRouter::DispatchEventToProcess,
                          weak_factory_.GetWeakPtr()),
      restrict_to_extension_id, restrict_to_url, std::move(event));
}

void EventRouter::DispatchEventToProcess(const ExtensionId& extension_id,
                                         const GURL& listener_url,
                                         RenderProcessHost* process,
                                         int64_t service_worker_version_id,
                                         int worker_thread_id,
                                         std::unique_ptr<Event> event,
                                         bool did_enqueue) {
  if (!event->exclude_process_id.is_null() &&
      event->exclude_process_id == process->GetID()) {
    return;
  }

  BrowserContext* listener_context = process->GetBrowserContext();
  ProcessMap* process_map = ProcessMap::Get(listener_context);

  // NOTE: |extension| being NULL does not necessarily imply that this event
  // shouldn't be dispatched. Events can be dispatched to WebUI and webviews as
  // well.  It all depends on what GetMostLikelyContextType returns.
  const Extension* extension = ExtensionRegistry::Get(browser_context_)
                                   ->enabled_extensions()
                                   .GetByID(extension_id);

  if (!extension && !extension_id.empty()) {
    // Trying to dispatch an event to an extension that doesn't exist. The
    // extension could have been removed, but we do not unregister it until the
    // extension process is unloaded.
    return;
  }

  // TODO(ortuno): |listener_url| is passed in from the renderer so it can't
  // fully be trusted. We should retrieve the URL from the browser process.
  const GURL* url =
      service_worker_version_id == blink::mojom::kInvalidServiceWorkerVersionId
          ? &listener_url
          : nullptr;
  mojom::ContextType target_context =
      process_map->GetMostLikelyContextType(extension, process->GetID(), url);

  // Feature availability must be checked here for lazy events (`did_enqueue ==
  // true`) because it requires the `RenderProcessHost`, which is unavailable at
  // queue time. For active events (`did_enqueue == false`), this check was
  // already performed in `EventDispatchHelper::DispatchEventToActiveListener`.
  if (did_enqueue && !EventDispatchHelper::CheckFeatureAvailability(
                         *event, extension, listener_url, *process,
                         *listener_context, target_context)) {
    return;
  }

  if (target_context == mojom::ContextType::kWebPage) {
    // |url| can only be null for service workers, so should never be null here.
    CHECK(url);
    bool is_new_webstore_origin =
        url::Origin::Create(extension_urls::GetNewWebstoreLaunchURL())
            .IsSameOriginWith(*url);
    const Feature* feature =
        ExtensionAPI::GetSharedInstance()->GetFeatureDependency(
            event->event_name);
    bool is_test_api_event = base::StartsWith(event->event_name, "test.",
                                              base::CompareCase::SENSITIVE);
    CHECK(
        feature->RequiresDelegatedAvailabilityCheck() ||
        is_new_webstore_origin ||
        // The `chrome.test` API can send events to web pages during tests.
        (is_test_api_event && base::CommandLine::ForCurrentProcess()->HasSwitch(
                                  switches::kExtensionTestApiOnWebPages)))
        << "Trying to dispatch event " << event->event_name << " to a webpage,"
        << " but this shouldn't be possible";
  }

  // The callback should have already been run (and cleared) by
  // `EventDispatchHelper` (either in `DispatchEventToActiveListener` or
  // `TryQueueEventDispatch`).
  CHECK(event->will_dispatch_callback.is_null());

  int event_id = g_extension_event_id.GetNext();

  const bool is_service_worker = worker_thread_id != kMainThreadId;

  // Events dispatched during the listener registration phase are queued in the
  // renderer and must not keep the worker alive: skip the keepalive and ignore
  // their ack. NOTE: Unlike normal service worker events, which extend
  // lifetime until acked, in-phase events do not prevent the worker from
  // stopping at the idle timeout.
  const bool in_listener_registration_phase =
      is_service_worker &&
      listener_registration_phases_.IsStarted(extension_id, *listener_context);

  mojom::EventDispatcher::DispatchEventCallback callback;
  // This mirrors the IncrementInFlightEvents below.
  if (!extension || in_listener_registration_phase) {
    callback = base::DoNothing();
  } else if (is_service_worker) {
    callback =
        base::BindOnce(&EventRouter::DecrementInFlightEventsForServiceWorker,
                       weak_factory_.GetWeakPtr(),
                       WorkerId{extension_id, process->GetID(),
                                service_worker_version_id, worker_thread_id},
                       event_id);
  } else if (BackgroundInfo::HasBackgroundPage(extension)) {
    // Although it's unnecessary to decrement in-flight events for non-lazy
    // background pages, we use the logic for event tracking/metrics purposes.
    callback =
        base::BindOnce(&EventRouter::DecrementInFlightEventsForRenderFrameHost,
                       weak_factory_.GetWeakPtr(), process->GetDeprecatedID(),
                       extension_id, event_id);
  } else {
    callback = base::DoNothing();
  }

  CHECK(event->args_ptr());
  CHECK(event->filter_info);
  DispatchExtensionMessage(
      process, worker_thread_id, listener_context,
      GenerateHostIdFromExtensionId(extension_id), event_id, event->event_name,
      event->args_ptr(), event->user_gesture,
      test_observers_.empty() ? std::move(event->filter_info)
                              : event->filter_info.Clone(),
      std::move(callback));

  if (!event->did_dispatch_callback.is_null()) {
    event->did_dispatch_callback.Run(
        EventTarget{extension_id, process->GetDeprecatedID(),
                    service_worker_version_id, worker_thread_id});
  }

  for (TestObserver& observer : test_observers_) {
    observer.OnDidDispatchEventToProcess(*event, process->GetDeprecatedID());
  }

  if (extension) {
    ReportEvent(event->histogram_value, extension, did_enqueue);

    if (!in_listener_registration_phase) {
      IncrementInFlightEvents(
          listener_context, process, extension, event_id, event->event_name,
          event->dispatch_start_time, service_worker_version_id,
          worker_thread_id, EventDispatchSource::kDispatchEventToProcess,
          event->lazy_background_active_on_dispatch, event->histogram_value);
    }
  }
}

void EventRouter::DecrementInFlightEventsForServiceWorker(
    const WorkerId& worker_id,
    int event_id,
    bool event_will_run_in_lazy_background_page_script) {
  auto* process = RenderProcessHost::FromID(worker_id.render_process_id);
  // Check to make sure the rendered process hasn't gone away by the time
  // we've gotten here. (It's possible it has crashed, etc.) If that's
  // happened, we don't want to track the expected ACK, since we'll never
  // get it.
  if (!process) {
    return;
  }

  if (event_will_run_in_lazy_background_page_script) {
    bad_message::ReceivedBadMessage(
        process, bad_message::ER_SW_INVALID_LAZY_BACKGROUND_PARAM);
    return;
  }

  const bool worker_stopped = !ProcessManager::Get(process->GetBrowserContext())
                                   ->HasServiceWorker(worker_id);
  content::ServiceWorkerContext* service_worker_context =
      process->GetStoragePartition()->GetServiceWorkerContext();
  event_ack_data_.DecrementInflightEvent(
      service_worker_context, process->GetDeprecatedID(), worker_id.version_id,
      worker_id.thread_id, event_id, worker_stopped,
      base::BindOnce(
          [](RenderProcessHost* process) {
            bad_message::ReceivedBadMessage(process,
                                            bad_message::ESWMF_BAD_EVENT_ACK);
          },
          base::Unretained(process)));
}

void EventRouter::DecrementInFlightEventsForRenderFrameHost(
    int render_process_host,
    const ExtensionId& extension_id,
    int event_id,
    bool event_will_run_in_background_page_script) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  auto* process = RenderProcessHost::FromID(render_process_host);
  if (!process) {
    return;
  }

  ProcessManager* pm = ProcessManager::Get(process->GetBrowserContext());
  ExtensionHost* host = pm->GetBackgroundHostForExtension(extension_id);
  if (host) {
    host->OnEventAck(event_id, event_will_run_in_background_page_script);
  }
}

void EventRouter::IncrementInFlightEvents(
    BrowserContext* context,
    RenderProcessHost* process,
    const Extension* extension,
    int event_id,
    const std::string& event_name,
    base::TimeTicks dispatch_start_time,
    int64_t service_worker_version_id,
    int worker_thread_id,
    EventDispatchSource dispatch_source,
    bool lazy_background_active_on_dispatch,
    events::HistogramValue histogram_value) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  if (BackgroundInfo::HasBackgroundPage(extension)) {
    ProcessManager* pm = ProcessManager::Get(context);
    ExtensionHost* host = pm->GetBackgroundHostForExtension(extension->id());
    // Confirm that the event is meant to be executed in the extension process.
    if (host && host->render_process_host() == process) {
      // Only increment in-flight events if the lazy background page is active.
      if (BackgroundInfo::HasLazyBackgroundPage(extension)) {
        pm->IncrementLazyKeepaliveCount(extension, Activity::EVENT, event_name);
      }
      host->OnBackgroundEventDispatched(event_name, dispatch_start_time,
                                        event_id, dispatch_source,
                                        lazy_background_active_on_dispatch);
    }
  } else if (service_worker_version_id !=
             blink::mojom::kInvalidServiceWorkerVersionId) {
    // Check to make sure the rendered process hasn't gone away by the time
    // we've gotten here. (It's possible it has crashed, etc.) If that's
    // happened, we don't want to track the expected ACK, since we'll never
    // get it.
    if (process) {
      content::ServiceWorkerContext* service_worker_context =
          process->GetStoragePartition()->GetServiceWorkerContext();
      event_ack_data_.IncrementInflightEvent(
          service_worker_context, process->GetDeprecatedID(),
          service_worker_version_id, worker_thread_id, event_id,
          dispatch_start_time, dispatch_source,
          lazy_background_active_on_dispatch, histogram_value);
    }
  }
}

void EventRouter::OnEventAck(BrowserContext* context,
                             const ExtensionId& extension_id,
                             const std::string& event_name) {
  ProcessManager* pm = ProcessManager::Get(context);
  ExtensionHost* host = pm->GetBackgroundHostForExtension(extension_id);
  // The event ACK is routed to the background host, so this should never be
  // NULL.
  CHECK(host);
  // TODO(mpcomplete): We should never get this message unless
  // HasLazyBackgroundPage is true. Find out why we're getting it anyway.
  if (host->extension() &&
      BackgroundInfo::HasLazyBackgroundPage(host->extension())) {
    pm->DecrementLazyKeepaliveCount(host->extension(), Activity::EVENT,
                                    event_name);
  }
}

bool EventRouter::HasRegisteredEvents(const ExtensionId& extension_id) const {
  return !GetRegisteredEvents(extension_id, RegisteredEventType::kLazy)
              .empty() ||
         !GetRegisteredEvents(extension_id, RegisteredEventType::kServiceWorker)
              .empty();
}

void EventRouter::ReportEvent(events::HistogramValue histogram_value,
                              const Extension* extension,
                              bool did_enqueue) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  // Record every event fired.
  UMA_HISTOGRAM_ENUMERATION("Extensions.Events.Dispatch", histogram_value,
                            events::ENUM_BOUNDARY);

  bool is_component = Manifest::IsComponentLocation(extension->location());

  // Record events for component extensions. These should be kept to a minimum,
  // especially if they wake its event page. Component extensions should use
  // declarative APIs as much as possible.
  if (is_component) {
    UMA_HISTOGRAM_ENUMERATION("Extensions.Events.DispatchToComponent",
                              histogram_value, events::ENUM_BOUNDARY);
  }

  // Record events for background pages, if any. The most important statistic
  // is DispatchWithSuspendedEventPage. Events reported there woke an event
  // page. Implementing either filtered or declarative versions of these events
  // should be prioritised.
  //
  // Note: all we know is that the extension *has* a persistent or event page,
  // not that the event is being dispatched *to* such a page. However, this is
  // academic, since extensions with any background page have that background
  // page running (or in the case of suspended event pages, must be started)
  // regardless of where the event is being dispatched. Events are dispatched
  // to a *process* not a *frame*.
  if (BackgroundInfo::HasPersistentBackgroundPage(extension)) {
    UMA_HISTOGRAM_ENUMERATION(
        "Extensions.Events.DispatchWithPersistentBackgroundPage",
        histogram_value, events::ENUM_BOUNDARY);
  } else if (BackgroundInfo::HasLazyBackgroundPage(extension)) {
    if (did_enqueue) {
      UMA_HISTOGRAM_ENUMERATION(
          "Extensions.Events.DispatchWithSuspendedEventPage", histogram_value,
          events::ENUM_BOUNDARY);
    } else {
      UMA_HISTOGRAM_ENUMERATION(
          "Extensions.Events.DispatchWithRunningEventPage", histogram_value,
          events::ENUM_BOUNDARY);
    }
  } else if (BackgroundInfo::IsServiceWorkerBased(extension)) {
    base::UmaHistogramEnumeration(
        "Extensions.Events.DispatchWithServiceWorkerBackground",
        histogram_value, events::ENUM_BOUNDARY);
  }
}

void EventRouter::DispatchPendingEvent(
    std::unique_ptr<Event> event,
    std::unique_ptr<LazyContextTaskQueue::ContextInfo> params) {
  DCHECK(event);

  if (!params) {
    if (event->cannot_dispatch_callback) {
      // The context failed to start, so there won't be any registered listener
      // associated with this event. In this case, notify the caller and drop
      // the event. Failure to do so can cause full navigation block if an
      // extension with webRequestBlocking permissions fails to start.
      // See crbug.com/484218883.
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, std::move(event->cannot_dispatch_callback));
    }
    return;
  }

  // TODO(crbug.com/40267088): We shouldn't dispatch events to processes
  // that don't have a listener for that event. Currently, we enforce this for
  // the webRequest API (since a bug there can result in a request hanging
  // indefinitely). We don't do this in all cases yet because extensions may be
  // unknowingly relying on this behavior for listeners registered
  // asynchronously (which is only supported with the
  // `background.async_listener_registration` opt-in, but may be happening
  // without it).
  const bool has_process_listener =
      base::StartsWith(event->event_name, "webRequest")
          ? listeners_.HasProcessListenerForEvent(
                params->render_process_host, params->worker_thread_id,
                params->extension_id, event->event_name)
          : listeners_.HasProcessListener(params->render_process_host,
                                          params->worker_thread_id,
                                          params->extension_id);

  // During the listener registration phase, dispatch without checking for
  // active process listeners. The renderer queues events until registration
  // completes and drops any that lack a registered listener.
  const bool dispatch_to_process =
      has_process_listener ||
      listener_registration_phases_.IsStarted(
          params->extension_id,
          *params->render_process_host->GetBrowserContext());

  if (dispatch_to_process) {
    DispatchEventToProcess(
        params->extension_id, params->url, params->render_process_host,
        params->service_worker_version_id, params->worker_thread_id,
        std::move(event), /*did_enqueue=*/true);
  } else if (event->cannot_dispatch_callback) {
    // Even after spinning up the lazy background context, there's no registered
    // event. This can happen if the extension asynchronously registers event
    // listeners (which is only supported with the
    // `background.async_listener_registration` opt-in, but may be happening
    // without it). In this case, notify the caller (if they subscribed via a
    // callback) and drop the event.
    // TODO(crbug.com/40954888): We should provide feedback to
    // developers (e.g. emit a warning) when an event has no listeners.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(event->cannot_dispatch_callback));
  }
}

void EventRouter::SetRegisteredEvents(const ExtensionId& extension_id,
                                      const std::set<std::string>& events,
                                      RegisteredEventType type) {
  base::ListValue events_list;
  for (const auto& event : events) {
    events_list.Append(event);
  }
  const char* pref_key = type == RegisteredEventType::kLazy
                             ? kRegisteredLazyEvents
                             : kRegisteredServiceWorkerEvents;
  extension_prefs_->UpdateExtensionPref(extension_id, pref_key,
                                        base::Value(std::move(events_list)));
}

void EventRouter::AddFilterToEvent(const std::string& event_name,
                                   const ExtensionId& extension_id,
                                   bool is_for_service_worker,
                                   const base::DictValue& filter) {
  ExtensionPrefs::ScopedDictionaryUpdate update(
      extension_prefs_, extension_id,
      is_for_service_worker ? kFilteredServiceWorkerEvents : kFilteredEvents);
  auto filtered_events = update.Create();

  // Sub-event-named listeners (e.g. "webRequest.onBeforeRequest/s0") encode
  // listener identity in the name itself, so each key should hold at most one
  // filter. Overwrite to keep stale filters from accumulating when a service
  // worker re-registers with a different filter across SW invocations.
  // See crbug.com/502402731.
  if (IsSubEventName(event_name)) {
    base::ListValue replacement;
    replacement.Append(filter.Clone());
    filtered_events->SetKey(event_name, base::Value(std::move(replacement)));
    return;
  }

  base::ListValue* filter_list = nullptr;
  if (!filtered_events->GetListWithoutPathExpansion(event_name, &filter_list)) {
    filtered_events->SetKey(event_name, base::Value(base::ListValue()));
    filtered_events->GetListWithoutPathExpansion(event_name, &filter_list);
  }

  filter_list->Append(filter.Clone());
}

// TODO(crbug.com/474558883): Remove this in M157.
void EventRouter::RemoveOrphanedWebRequestEvents(
    const ExtensionId& extension_id,
    std::set<std::string>& events,
    RegisteredEventType type) {
  // Before the webRequest persisted listeners feature was enabled, webRequest
  // events from service workers were stored as unfiltered listeners. Now that
  // they are stored as filtered listeners, we need to clean up the old,
  // orphaned unfiltered listener entries from preferences to prevent duplicate
  // listener entries.
  size_t removed_count = std::erase_if(events, IsSubEventName);

  if (removed_count > 0) {
    SetRegisteredEvents(extension_id, events, type);
  }
}

void EventRouter::OnExtensionLoaded(content::BrowserContext* browser_context,
                                    const Extension* extension) {
  // TODO(richardzh): revisit here once we create separate lazy listeners for
  // regular and incognito(split) context. How do we ensure lazy listeners and
  // regular listeners are loaded for both browser context.

  // Add all registered lazy listeners to our cache.
  std::set<std::string> registered_events =
      GetRegisteredEvents(extension->id(), RegisteredEventType::kLazy);
  RemoveOrphanedWebRequestEvents(extension->id(), registered_events,
                                 RegisteredEventType::kLazy);
  listeners_.LoadUnfilteredLazyListeners(browser_context, extension->id(),
                                         /*is_for_service_worker=*/false,
                                         registered_events);

  std::set<std::string> registered_worker_events =
      GetRegisteredEvents(extension->id(), RegisteredEventType::kServiceWorker);
  RemoveOrphanedWebRequestEvents(extension->id(), registered_worker_events,
                                 RegisteredEventType::kServiceWorker);
  listeners_.LoadUnfilteredLazyListeners(browser_context, extension->id(),
                                         /*is_for_service_worker=*/true,
                                         registered_worker_events);

  // Restore only the filtered registrations that match the active dispatch
  // mode; see `EventMatchesDispatchMode()`.
  // TODO(crbug.com/494684626): remove once the legacy path is gone.
  bool has_persisted_web_request_events = false;
  bool has_matching_web_request_events = false;
  const base::DictValue* filtered_events =
      GetFilteredEvents(extension->id(), RegisteredEventType::kLazy);
  if (filtered_events) {
    const base::DictValue matching_events =
        GetFilteredEventsMatchingDispatchMode(*filtered_events);
    has_persisted_web_request_events |=
        HasFilteredWebRequestEvents(*filtered_events);
    has_matching_web_request_events |=
        HasFilteredWebRequestEvents(matching_events);
    listeners_.LoadFilteredLazyListeners(browser_context, extension->id(),
                                         /*is_for_service_worker=*/false,
                                         matching_events);
  }

  const base::DictValue* filtered_worker_events =
      GetFilteredEvents(extension->id(), RegisteredEventType::kServiceWorker);
  if (filtered_worker_events) {
    const base::DictValue matching_events =
        GetFilteredEventsMatchingDispatchMode(*filtered_worker_events);
    has_persisted_web_request_events |=
        HasFilteredWebRequestEvents(*filtered_worker_events);
    has_matching_web_request_events |=
        HasFilteredWebRequestEvents(matching_events);
    listeners_.LoadFilteredLazyListeners(browser_context, extension->id(),
                                         /*is_for_service_worker=*/true,
                                         matching_events);
  }

  // If all persisted webRequest registrations were skipped due to a dispatch
  // mode mismatch, the extension would never wake for incoming requests. Wake
  // its lazy context once so it can re-register listeners under the active
  // dispatch mode; subsequent loads will find valid registrations and will not
  // wake the context again.
  if (has_persisted_web_request_events && !has_matching_web_request_events &&
      BackgroundInfo::HasLazyContext(extension)) {
    const auto context_id =
        LazyContextId::ForExtension(browser_context, extension);
    context_id.GetTaskQueue()->AddPendingTask(context_id, base::DoNothing());
  }
}

void EventRouter::OnExtensionUnloaded(content::BrowserContext* browser_context,
                                      const Extension* extension,
                                      UnloadedExtensionReason reason) {
  // Remove all registered listeners from our cache.
  listeners_.RemoveListenersForExtension(extension->id());

  // Drop registration phases across all contexts on unload.
  listener_registration_phases_.RemoveAllForExtension(extension->id());
}

void EventRouter::OnStoppedTrackingServiceWorkerInstance(
    content::BrowserContext& browser_context,
    const WorkerId& worker_id) {
  // Remove any active listeners since they are no longer guaranteed to be ready
  // to receive events.
  listeners_.RemoveActiveServiceWorkerListenersForExtension(worker_id);

  // Clear any un-acked events associated with this worker instance, as we won't
  // reliably receive an ack from a stopped worker.
  content::StoragePartition* storage_partition =
      util::GetStoragePartitionForExtensionId(
          worker_id.extension_id, browser_context_, /*can_create=*/false);
  content::ServiceWorkerContext* service_worker_context =
      storage_partition ? storage_partition->GetServiceWorkerContext()
                        : nullptr;
  event_ack_data_.ClearUnackedEventsForWorker(
      service_worker_context, worker_id.render_process_id.GetUnsafeValue(),
      worker_id.version_id, worker_id.thread_id);
}

void EventRouter::AddLazyEventListenerImpl(
    content::BrowserContext& browser_context,
    std::unique_ptr<EventListener> listener) {
  CHECK(listener->IsLazy());
  const ExtensionId& extension_id = listener->extension_id();
  const std::string& event_name = listener->event_name();
  const base::DictValue* filter = listener->filter();
  // `phase_listeners` is null for non-SW listeners, for extensions that don't
  // use `background.async_listener_registration`, or when no phase is currently
  // tracked for this context.
  ListenerSet* phase_listeners =
      listener->is_for_service_worker()
          ? listener_registration_phases_.GetListeners(extension_id,
                                                       browser_context)
          : nullptr;

  if (phase_listeners) {
    const std::optional<PhaseState> phase_state =
        listener_registration_phases_.GetState(extension_id, browser_context);
    // Ignore late additions from a worker whose phase aborted (e.g. it was
    // stopped while registering). Its listeners were already dropped, and the
    // next worker registers its own.
    if (phase_state == PhaseState::kAborted) {
      return;
    }
    // Record the listener in the phase. While the phase is still in progress,
    // prefs are left untouched; once committed, recompute the persisted set to
    // account for split-mode workers sharing lazy listeners.
    // TODO(crbug.com/509627729): Update just this listener in prefs once
    // regular and incognito workers stop sharing lazy listeners.
    phase_listeners->Add(event_name, filter);
    if (phase_state == PhaseState::kCommitted) {
      PersistCommittedListeners(extension_id, browser_context);
    }
  } else if (!listeners_.HasListener(listener.get())) {
    AddLazyListenerToPrefs(*listener);
  }

  // Don't add in-memory listeners for unloaded extensions. Note that prefs may
  // still have been updated above so we remember which events should wake the
  // extension if this arrived while the context was shutting down.
  if (extension_id.empty() || IsExtensionEnabled(extension_id)) {
    // Sub-event-named listeners encode identity in the name itself, so the
    // map holds at most one lazy listener per (event_name, extension_id,
    // is_for_service_worker). If one is already registered, update its
    // filter in place instead of keeping a stale entry alongside the new one,
    // matching the prefs overwrite in `AddFilterToEvent()`.
    //
    // Skip this for unfiltered listeners (`UpdateFilter()` requires a filter)
    // and when `phase_listeners` is set (async listener registration doesn't
    // support sub-event names, and `ListenerSet` doesn't enforce the
    // single-filter invariant `UpdateFilter()` expects).
    const bool updated_in_place = !phase_listeners && filter &&
                                  IsSubEventName(event_name) &&
                                  listeners_.UpdateFilter(*listener);
    if (!updated_in_place) {
      listeners_.AddListener(std::move(listener));
    }
  }
}

void EventRouter::RemoveLazyEventListenerImpl(
    content::BrowserContext& browser_context,
    std::unique_ptr<EventListener> listener) {
  CHECK(listener->IsLazy());
  const ExtensionId& extension_id = listener->extension_id();
  ListenerSet* phase_listeners =
      listener->is_for_service_worker()
          ? listener_registration_phases_.GetListeners(extension_id,
                                                       browser_context)
          : nullptr;

  if (phase_listeners) {
    // Only rewrite prefs once the phase has committed; see
    // `AddLazyEventListenerImpl()`.
    phase_listeners->Remove(listener->event_name(), listener->filter());
    if (listener_registration_phases_.GetState(extension_id, browser_context) ==
        PhaseState::kCommitted) {
      PersistCommittedListeners(extension_id, browser_context);
    }
    // Keep the in-memory listener if it's still in prefs (e.g. before commit,
    // or for the other split-mode worker) or in the other worker's in-progress
    // phase.
    if (IsLazyListenerPersistedOrPending(browser_context, *listener)) {
      return;
    }
  } else if (listeners_.HasListener(listener.get())) {
    RemoveLazyListenerFromPrefs(*listener);
  }

  listeners_.RemoveListener(listener.get());
}

void EventRouter::AddLazyListenerToPrefs(const EventListener& listener) {
  const ExtensionId& extension_id = listener.extension_id();
  const std::string& event_name = listener.event_name();
  const bool is_for_service_worker = listener.is_for_service_worker();
  if (const base::DictValue* filter = listener.filter()) {
    AddFilterToEvent(event_name, extension_id, is_for_service_worker, *filter);
    return;
  }

  const RegisteredEventType type = is_for_service_worker
                                       ? RegisteredEventType::kServiceWorker
                                       : RegisteredEventType::kLazy;
  std::set<std::string> events = GetRegisteredEvents(extension_id, type);
  bool prefs_is_new = events.insert(event_name).second;
  if (prefs_is_new) {
    SetRegisteredEvents(extension_id, events, type);
  }
}

void EventRouter::RemoveLazyListenerFromPrefs(const EventListener& listener) {
  const ExtensionId& extension_id = listener.extension_id();
  const std::string& event_name = listener.event_name();
  const bool is_for_service_worker = listener.is_for_service_worker();
  if (const base::DictValue* filter = listener.filter()) {
    RemoveFilterFromEvent(event_name, extension_id, is_for_service_worker,
                          *filter);
    return;
  }

  const RegisteredEventType type = is_for_service_worker
                                       ? RegisteredEventType::kServiceWorker
                                       : RegisteredEventType::kLazy;
  std::set<std::string> events = GetRegisteredEvents(extension_id, type);
  bool prefs_did_exist = events.erase(event_name) > 0;
  DCHECK(prefs_did_exist);
  SetRegisteredEvents(extension_id, events, type);
}

void EventRouter::OnListenerRegistrationPhaseFinished(
    const ExtensionId& extension_id,
    content::BrowserContext& browser_context,
    PhaseState state) {
  if (state == PhaseState::kCommitted) {
    PersistCommittedListeners(extension_id, browser_context);
  }
  // Reconcile in-memory lazy listeners now that the phase has finished (e.g.
  // dropping previous listeners that weren't re-registered on commit, or
  // listeners added during an aborted phase).
  ResetLazyServiceWorkerListeners(extension_id, browser_context);
}

bool EventRouter::IsLazyListenerPersistedOrPending(
    content::BrowserContext& browser_context,
    const EventListener& listener) {
  const ExtensionId& extension_id = listener.extension_id();
  const std::string& event_name = listener.event_name();
  const base::DictValue* filter = listener.filter();

  // Check if the other split-mode worker has an in-progress phase that
  // registered this listener.
  content::BrowserContext* other_context =
      GetOtherWorkerContext(extension_id, browser_context);
  if (other_context &&
      listener_registration_phases_.IsStarted(extension_id, *other_context) &&
      listener_registration_phases_.GetListeners(extension_id, *other_context)
          ->Has(event_name, filter)) {
    return true;
  }

  // Otherwise, check whether it's still stored in prefs.
  if (!filter) {
    const base::ListValue* events = extension_prefs_->ReadPrefAsList(
        extension_id, kRegisteredServiceWorkerEvents);
    return events && events->contains(event_name);
  }
  const base::DictValue* filtered_events =
      GetFilteredEvents(extension_id, RegisteredEventType::kServiceWorker);
  const base::ListValue* filters =
      filtered_events ? filtered_events->FindList(event_name) : nullptr;
  return filters && filters->contains(*filter);
}

void EventRouter::PersistCommittedListeners(
    const ExtensionId& extension_id,
    content::BrowserContext& browser_context) {
  const ListenerSet persisted = GetPersistedListeners(extension_id);
  ListenerSet to_persist =
      listener_registration_phases_.GetListeners(extension_id, browser_context)
          ->Clone();

  // In split mode, regular and incognito workers share the persisted listener
  // prefs, so while the other worker's context exists we persist the union of
  // both sets. If the other worker hasn't committed yet, we don't know its set,
  // so keep all currently persisted listeners (including any this worker
  // dropped or removed) until it commits. At worst, a stale entry wakes a
  // worker for an event it has no listener for, and the event is dropped.
  if (content::BrowserContext* other_context =
          GetOtherWorkerContext(extension_id, browser_context)) {
    if (listener_registration_phases_.GetState(extension_id, *other_context) ==
        PhaseState::kCommitted) {
      to_persist.AddAll(*listener_registration_phases_.GetListeners(
          extension_id, *other_context));
    } else {
      to_persist.AddAll(persisted);
    }
  }

  // Most worker runs re-register the same listeners; only write the prefs that
  // actually changed.
  if (to_persist.events != persisted.events) {
    SetRegisteredEvents(extension_id, to_persist.events,
                        RegisteredEventType::kServiceWorker);
  }
  if (to_persist.filtered_events != persisted.filtered_events) {
    extension_prefs_->UpdateExtensionPref(
        extension_id, kFilteredServiceWorkerEvents,
        base::Value(std::move(to_persist.filtered_events)));
  }
}

ListenerSet EventRouter::GetPersistedListeners(
    const ExtensionId& extension_id) {
  ListenerSet persisted;
  persisted.events =
      GetRegisteredEvents(extension_id, RegisteredEventType::kServiceWorker);
  if (const base::DictValue* filtered_events = GetFilteredEvents(
          extension_id, RegisteredEventType::kServiceWorker)) {
    persisted.filtered_events = filtered_events->Clone();
  }
  return persisted;
}

void EventRouter::ResetLazyServiceWorkerListeners(
    const ExtensionId& extension_id,
    content::BrowserContext& browser_context) {
  // Don't populate in-memory listeners if the extension is unloaded (e.g. if
  // stopping the worker during unload aborts its phase).
  if (!IsExtensionEnabled(extension_id)) {
    return;
  }

  ListenerSet to_keep = GetPersistedListeners(extension_id);

  // Include listeners from any in-progress registration phase so events keep
  // routing to that worker until it finishes.
  content::BrowserContext* other_context =
      GetOtherWorkerContext(extension_id, browser_context);
  for (content::BrowserContext* context : {&browser_context, other_context}) {
    if (context &&
        listener_registration_phases_.IsStarted(extension_id, *context)) {
      to_keep.AddAll(
          *listener_registration_phases_.GetListeners(extension_id, *context));
    }
  }

  // Filter `filtered_events` by active dispatch mode, matching
  // `OnExtensionLoaded()`.
  listeners_.ReplaceLazyServiceWorkerListeners(
      browser_context_, extension_id, to_keep.events,
      GetFilteredEventsMatchingDispatchMode(to_keep.filtered_events));
}

void EventRouter::BindServiceWorkerEventDispatcher(
    int render_process_id,
    int worker_thread_id,
    mojo::PendingAssociatedRemote<mojom::EventDispatcher> event_dispatcher) {
  auto* process = RenderProcessHost::FromID(render_process_id);
  if (!process) {
    return;
  }
  ObserveProcess(process);
  mojo::AssociatedRemote<mojom::EventDispatcher>& worker_dispatcher =
      rph_dispatcher_map_[process][worker_thread_id];
  CHECK(!worker_dispatcher);
  worker_dispatcher.Bind(std::move(event_dispatcher));
  worker_dispatcher.set_disconnect_handler(
      base::BindOnce(&EventRouter::UnbindServiceWorkerEventDispatcher,
                     weak_factory_.GetWeakPtr(), process, worker_thread_id));
}

void EventRouter::UnbindServiceWorkerEventDispatcher(RenderProcessHost* host,
                                                     int worker_thread_id) {
  auto map = rph_dispatcher_map_.find(host);
  if (map == rph_dispatcher_map_.end()) {
    return;
  }
  map->second.erase(worker_thread_id);
}

Event::Event(events::HistogramValue histogram_value,
             std::string_view event_name,
             scoped_refptr<const EventArgs> event_args)
    : Event(histogram_value, event_name, std::move(event_args), nullptr) {}

Event::Event(events::HistogramValue histogram_value,
             std::string_view event_name,
             scoped_refptr<const EventArgs> event_args,
             content::BrowserContext* restrict_to_browser_context,
             std::optional<mojom::ContextType> restrict_to_context_type)
    : Event(histogram_value,
            event_name,
            std::move(event_args),
            restrict_to_browser_context,
            restrict_to_context_type,
            GURL(),
            EventRouter::UserGestureState::kUnknown,
            mojom::EventFilteringInfo::New()) {}

Event::Event(events::HistogramValue histogram_value,
             std::string_view event_name,
             scoped_refptr<const EventArgs> event_args,
             content::BrowserContext* restrict_to_browser_context,
             std::optional<mojom::ContextType> restrict_to_context_type,
             const GURL& event_url,
             EventRouter::UserGestureState user_gesture,
             mojom::EventFilteringInfoPtr info,
             bool lazy_background_active_on_dispatch,
             base::TimeTicks dispatch_start_time)
    : histogram_value(histogram_value),
      event_name(event_name),
      restrict_to_browser_context(restrict_to_browser_context),
      restrict_to_context_type(restrict_to_context_type),
      event_url(event_url),
      dispatch_start_time(dispatch_start_time),
      lazy_background_active_on_dispatch(lazy_background_active_on_dispatch),
      user_gesture(user_gesture),
      filter_info(info ? std::move(info) : mojom::EventFilteringInfo::New()),
      event_args_(event_args ? std::move(event_args)
                             : base::MakeRefCounted<EventArgs>()) {
  DCHECK_NE(events::UNKNOWN, histogram_value)
      << "events::UNKNOWN cannot be used as a histogram value.\n"
      << "If this is a test, use events::FOR_TEST.\n"
      << "If this is production code, it is important that you use a realistic "
      << "value so that we can accurately track event usage. "
      << "See extension_event_histogram_value.h for inspiration.";
}

Event::~Event() = default;

std::unique_ptr<Event> Event::CopySelectively(
    std::optional<base::ListValue> modified_event_args,
    mojom::EventFilteringInfoPtr modified_filter_info) const {
  scoped_refptr<const EventArgs> copied_event_args;
  if (modified_event_args.has_value()) {
    copied_event_args =
        base::MakeRefCounted<EventArgs>(std::move(*modified_event_args));
  } else if (base::FeatureList::IsEnabled(
                 extensions_features::kShareEventArgsOnDispatch)) {
    copied_event_args = event_args_;
  } else {
    copied_event_args =
        base::MakeRefCounted<EventArgs>(event_args_->data.Clone());
  }

  mojom::EventFilteringInfoPtr copied_filter_info;
  if (modified_filter_info) {
    copied_filter_info = std::move(modified_filter_info);
  } else if (filter_info) {
    copied_filter_info = filter_info.Clone();
  } else {
    copied_filter_info = mojom::EventFilteringInfo::New();
  }

  auto copy = std::make_unique<Event>(
      histogram_value, event_name, std::move(copied_event_args),
      restrict_to_browser_context, restrict_to_context_type, event_url,
      user_gesture, std::move(copied_filter_info),
      lazy_background_active_on_dispatch, dispatch_start_time);

  copy->exclude_process_id = exclude_process_id;
  copy->will_dispatch_callback = will_dispatch_callback;
  copy->did_dispatch_callback = did_dispatch_callback;
  copy->cannot_dispatch_callback = cannot_dispatch_callback;
  copy->restrict_to_dispatch_target = restrict_to_dispatch_target;

  return copy;
}

std::unique_ptr<Event> Event::Clone() const {
  return CopySelectively();
}

// This constructor is only used by tests, for non-ServiceWorker context
// (background page, popup, tab, etc).
// is_lazy flag default to false.
EventListenerInfo::EventListenerInfo(const std::string& event_name,
                                     const ExtensionId& extension_id,
                                     const GURL& listener_url,
                                     const base::DictValue* filter,
                                     content::BrowserContext* browser_context)
    : event_name(event_name),
      extension_id(extension_id),
      listener_url(listener_url),
      filter(filter ? std::make_optional(filter->Clone()) : std::nullopt),
      browser_context(browser_context),
      worker_thread_id(kMainThreadId),
      service_worker_version_id(blink::mojom::kInvalidServiceWorkerVersionId),
      is_lazy(false) {}

EventListenerInfo::EventListenerInfo(const std::string& event_name,
                                     const ExtensionId& extension_id,
                                     const GURL& listener_url,
                                     const base::DictValue* filter,
                                     content::BrowserContext* browser_context,
                                     content::ChildProcessId render_process_id,
                                     int worker_thread_id,
                                     int64_t service_worker_version_id,
                                     bool is_lazy)
    : event_name(event_name),
      extension_id(extension_id),
      listener_url(listener_url),
      filter(filter ? std::make_optional(filter->Clone()) : std::nullopt),
      browser_context(browser_context),
      render_process_id(render_process_id),
      worker_thread_id(worker_thread_id),
      service_worker_version_id(service_worker_version_id),
      is_lazy(is_lazy) {}

EventListenerInfo::~EventListenerInfo() = default;

}  // namespace extensions

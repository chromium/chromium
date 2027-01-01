// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_keyed_service.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/trace_event/trace_event.h"
#include "base/types/expected.h"
#include "base/types/pass_key.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/browser/actor/actor_critical_action_logger.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_tab_data.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/chrome_actor_surface_registry_delegate.h"
#include "chrome/browser/actor/tools/file_picker_interceptor.h"
#include "components/actor/core/actor_surface.h"
#include "components/sessions/core/session_id.h"
#include "ui/base/page_transition_types.h"
#if BUILDFLAG(IS_ANDROID)
#include "base/android/application_status_listener.h"
#include "chrome/browser/actor/android/actor_keyed_service_android.h"
#endif
#include "chrome/browser/actor/actor_task_metadata.h"
#include "chrome/browser/actor/actor_user_request.h"
#include "chrome/browser/actor/actor_util.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/headless_web_contents_manager.h"
#include "chrome/browser/actor/tab_observation_strategy.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model_impl.h"
#include "chrome/browser/actor/task_ui/buildflags.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/transport/chrome_actuation_transport_handler_factory.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager.h"
#include "chrome/browser/actor/ui/event_dispatcher.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/page_content_annotations/multi_source_page_context_fetcher.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/stream_transport/transport_service_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/actor_switches.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/aggregated_journal_file_serializer.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/browser_actuator/public/features.h"
#include "components/download/content/public/all_download_item_notifier.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/origin_gating/core/task_policy_config_slot.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/stream_transport/public/transport_channel.h"
#include "components/stream_transport/public/transport_handler_factory_registry.h"
#include "components/stream_transport/public/transport_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/gurl.h"

namespace {

static constexpr int kNoTabFound = -1;

void RunLater(base::OnceClosure task) {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                              std::move(task));
}

void FailTabObservation(
    actor::AggregatedJournal* journal,
    actor::TaskId task_id,
    page_content_annotations::FetchPageContextError error_code,
    std::string_view message,
    base::OnceCallback<void(actor::ActorKeyedService::TabObservationResult)>
        callback) {
  if (journal) {
    journal->Log(GURL(), task_id, "RequestTabObservation",
                 actor::JournalDetailsBuilder().AddError(message).Build());
  }
  RunLater(base::BindOnce(
      std::move(callback),
      base::unexpected(page_content_annotations::FetchPageContextErrorDetails{
          .error_code = error_code, .message = std::string(message)})));
}

void OnCreateActorTabComplete(
    actor::ActorTask& task,
    actor::ActorKeyedService::CreateActorTabCallback callback,
    actor::AggregatedJournal& journal,
    tabs::TabInterface* tab) {
  if (base::FeatureList::IsEnabled(actor::kActorBindCreatedTabToTask) && tab) {
    task.AddActorSurface(
        actor::ActorSurfaceHandle::From(tab->GetHandle()),
        /*stop_task_on_detach=*/true,
        base::BindOnce(
            [](actor::ActorKeyedService::CreateActorTabCallback callback,
               tabs::TabHandle tab_handle, actor::TaskId task_id,
               base::WeakPtr<actor::AggregatedJournal> journal,
               actor::mojom::ActionResultPtr result) {
              if (journal) {
                journal->Log(
                    GURL(), task_id, "OnCreateActorTabComplete",
                    actor::JournalDetailsBuilder()
                        .Add("AddTab result", actor::ToDebugString(*result))
                        .Build());
              }
              std::move(callback).Run(tab_handle.Get());
            },
            std::move(callback), tab->GetHandle(), task.id(),
            journal.GetWeakPtr()));
  } else {
    std::move(callback).Run(tab);
  }
}

base::FilePath ResolveActorTraceFilePath(const base::FilePath& path) {
  if (base::DirectoryExists(path) || path.EndsWithSeparator()) {
    if (!base::CreateDirectory(path)) {
      return base::FilePath();
    }
    base::FilePath file_path = path.AppendASCII("actor_trace.pb");
    return base::GetUniquePathWithSuffixFormat(file_path,
                                               base::cstring_view("_%d"));
  }
  if (!base::CreateDirectory(path.DirName())) {
    return base::FilePath();
  }
  return base::GetUniquePathWithSuffixFormat(path, base::cstring_view("_%d"));
}

}  // namespace

namespace actor {

namespace {

// Returns true if `url` is an "empty" page (the NTP or about:blank) whose tab
// can be reused for actuation instead of opening a new one.
bool IsEmptyTabUrl(const GURL& url) {
  return search::IsNTPURL(url) || url.IsAboutBlank();
}

BASE_FEATURE(kGlicActorFixPageObservationCrash,
             base::FEATURE_ENABLED_BY_DEFAULT);
}  // namespace

std::optional<page_content_annotations::PaintPreviewOptions>
CreateOptionalPaintPreviewOptions() {
  if (!base::FeatureList::IsEnabled(kGlicTabScreenshotPaintPreviewBackend)) {
    return std::nullopt;
  }
  page_content_annotations::PaintPreviewOptions paint_preview_options;
  paint_preview_options.max_per_capture_bytes =
      kScreenshotMaxPerCaptureBytes.Get();
  paint_preview_options.iframe_redaction_scope =
      kScreenshotIframeRedaction.Get();
  return paint_preview_options;
}

using ui::ActorUiStateManagerInterface;

ScopedHeadlessActorSurface::ScopedHeadlessActorSurface(
    base::PassKey<ActorKeyedService>,
    ActorSurfaceHandle actor_surface_handle,
    base::OnceClosure destroyer)
    : actor_surface_handle_(actor_surface_handle),
      destroyer_(std::move(destroyer)) {}

ScopedHeadlessActorSurface::ScopedHeadlessActorSurface(
    ScopedHeadlessActorSurface&& other)
    : actor_surface_handle_(std::exchange(other.actor_surface_handle_,
                                          ActorSurfaceHandle::Null())),
      destroyer_(std::move(other.destroyer_)) {}

ScopedHeadlessActorSurface::~ScopedHeadlessActorSurface() = default;

ActorSurfaceHandle ScopedHeadlessActorSurface::ReleaseOwnership(
    base::PassKey<ActorKeyedService>) {
  std::ignore = destroyer_.Release();
  return std::exchange(actor_surface_handle_, ActorSurfaceHandle::Null());
}

// Kept out of actor_keyed_service.h to avoid pulling
// all_download_item_notifier.h and its transitive download headers into every
// includer.
class ActorKeyedService::DownloadObserver final
    : public download::AllDownloadItemNotifier::Observer {
 public:
  // `manager` and `owner` must be non-null, and `owner` must outlive `this`.
  DownloadObserver(content::DownloadManager* manager, ActorKeyedService* owner)
      : owner_(CHECK_DEREF(owner)), notifier_(manager, this) {}
  DownloadObserver(const DownloadObserver&) = delete;
  DownloadObserver& operator=(const DownloadObserver&) = delete;
  ~DownloadObserver() override = default;

  // download::AllDownloadItemNotifier::Observer:
  void OnDownloadCreated(content::DownloadManager* manager,
                         download::DownloadItem* item) override {
    owner_->OnDownloadCreated(manager, item);
  }

 private:
  const raw_ref<ActorKeyedService> owner_;
  download::AllDownloadItemNotifier notifier_;
};

ActorKeyedService::ActorKeyedService(Profile* profile) : profile_(profile) {
  actor_ui_state_manager_ = std::make_unique<ui::ActorUiStateManager>(*this);
  headless_web_contents_manager_ =
      std::make_unique<HeadlessWebContentsManager>(profile_);
  surface_registry_ = std::make_unique<ActorSurfaceRegistry>(
      std::make_unique<ChromeActorSurfaceRegistryDelegate>(
          *headless_web_contents_manager_));
  actor_task_ui_model_ = std::make_unique<ActorTaskUiModelImpl>(*this);
  profile_observation_.Observe(profile_);
  actor::InitActionBlocklist(profile_);
  if (profile_) {
    FilePickerInterceptor::CleanupOrphanedScanDirs(profile_->GetPath());
  }

  base::FilePath trace_path =
      base::CommandLine::ForCurrentProcess()->GetSwitchValuePath(
          switches::kActorTracePath);
  if (!trace_path.empty()) {
    InitializeTraceRecording(trace_path);
  }

  // TODO(crbug.com/572907956): Reconsider ownership of
  // ChromeActuationTransportHandlerFactory.
  if (base::FeatureList::IsEnabled(browser_actuator::kBrowserActuator)) {
    stream_transport::TransportService* transport_service =
        stream_transport::TransportServiceFactory::GetForProfile(profile_);
    if (transport_service && transport_service->GetChannel()) {
      actuation_transport_handler_factory_ =
          std::make_unique<ChromeActuationTransportHandlerFactory>(this);
      transport_service->GetChannel()
          ->GetHandlerFactoryRegistry()
          ->RegisterFactory(actuation_transport_handler_factory_.get());
    }
  }
}

void ActorKeyedService::InitializeTraceRecording(
    const base::FilePath& trace_path) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ResolveActorTraceFilePath, trace_path),
      base::BindOnce(&ActorKeyedService::OnTraceFilePathResolved,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ActorKeyedService::OnTraceFilePathResolved(
    const base::FilePath& resolved_path) {
  if (resolved_path.empty()) {
    LOG(ERROR) << "Failed to resolve a path for actor trace recording.";
    return;
  }
  VLOG(1) << "Actor trace recording to: " << resolved_path;
  trace_file_serializer_ =
      std::make_unique<AggregatedJournalFileSerializer>(journal_);
  trace_file_serializer_->Init(
      resolved_path, base::BindOnce(&ActorKeyedService::OnTraceFileInitDone,
                                    weak_ptr_factory_.GetWeakPtr()));
}

void ActorKeyedService::OnTraceFileInitDone(bool success) {
  if (!success) {
    LOG(ERROR) << "Failed to initialize actor trace file recording.";
    trace_file_serializer_.reset();
  }
}

void ActorKeyedService::OnProfileInitializationComplete(Profile* profile) {
  // `download_observer_` is set up after profile initialization because
  // `GetDownloadManager()` relies on other download services to be fully
  // initialized which may not be true until the profile is initialized.
  download_observer_ =
      std::make_unique<DownloadObserver>(profile_->GetDownloadManager(), this);
}

ScopedHeadlessActorSurface ActorKeyedService::CreateHeadlessActorSurface() {
  CHECK(surface_registry_);
  const ActorSurfaceHandle actor_surface_handle =
      surface_registry_
          ->CreateHeadlessActorSurface(base::PassKey<ActorKeyedService>())
          ->GetHandle();
  return ScopedHeadlessActorSurface(
      base::PassKey<ActorKeyedService>(), actor_surface_handle,
      base::BindOnce(&ActorKeyedService::DestroyHeadlessActorSurface,
                     weak_ptr_factory_.GetWeakPtr(), actor_surface_handle));
}

void ActorKeyedService::DestroyHeadlessActorSurface(
    ActorSurfaceHandle actor_surface_handle) {
  if (!surface_registry_) {
    // The registry is gone after Shutdown(), and with it every headless
    // surface.
    return;
  }
  ActorSurface* actor_surface = surface_registry_->Get(actor_surface_handle);
  if (!actor_surface) {
    // Already destroyed, e.g. destroyed explicitly before the scoper was
    // dropped.
    return;
  }
  // Only headless surfaces can be destroyed here.
  CHECK(!actor_surface->IsTab());
  if (!headless_actor_surfaces_being_destroyed_.insert(actor_surface_handle)
           .second) {
    // We probably reached here via reentrancy. Ignore it.
    return;
  }

  // Tell tasks first, while the surface and its page are still alive. This may
  // stop tasks.
  for (TaskId id : FindActiveTaskIdsForActorSurface(actor_surface_handle)) {
    if (ActorTask* task = GetTask(id)) {
      task->OnActorSurfaceWillDetach(actor_surface_handle);
    }
  }

  surface_registry_->DestroyHeadlessActorSurface(
      actor_surface_handle, base::PassKey<ActorKeyedService>());
  headless_actor_surfaces_being_destroyed_.erase(actor_surface_handle);
}

tabs::TabInterface* ActorKeyedService::PromoteHeadlessActorSurface(
    ScopedHeadlessActorSurface& owner,
    BrowserWindowInterface& window) {
  // Validate everything first; nothing changes if any of it fails.
  if (!surface_registry_ || window.GetProfile() != profile_.get()) {
    return nullptr;
  }
  // Popup, app and devtools windows can have a tab list too, but the page
  // only belongs in a normal tabbed window, and not in one that is closing.
  if (window.GetType() != BrowserWindowInterface::TYPE_NORMAL ||
      window.IsDeleteScheduled()) {
    return nullptr;
  }
  const ActorSurfaceHandle handle = owner.actor_surface_handle();
  ActorSurface* actor_surface =
      handle.is_null() ? nullptr : surface_registry_->Get(handle);
  if (!actor_surface || actor_surface->IsTab()) {
    return nullptr;
  }
  // A surface that is being destroyed can't be promoted.
  CHECK(!headless_actor_surfaces_being_destroyed_.contains(handle));
  TabListInterface* tab_list = TabListInterface::From(&window);
  if (!tab_list || tab_list->IsClosingAllTabs()) {
    return nullptr;
  }

  // The caller hands over responsibility for the surface; from here on the tab
  // strip owns the page.
  const ActorSurfaceHandle released =
      owner.ReleaseOwnership(base::PassKey<ActorKeyedService>());
  CHECK_EQ(released, handle);
  // Move the page from the headless container into the tab strip. Between
  // these two calls `contents` owns the page; the surface still refers to it.
  std::unique_ptr<content::WebContents> contents =
      headless_web_contents_manager_->TakeContents(
          actor_surface->GetWebContents());
  // On desktop, inserting can't fail: TabStripModel has no failure path and
  // CHECKs on misuse instead.
  // TODO(b/573589111): On Android, inserting can fail, and then the page has
  // already been destroyed.
  tabs::TabInterface* tab = tab_list->InsertWebContentsAt(
      /*index=*/-1, std::move(contents), /*should_pin=*/false,
      /*group=*/std::nullopt);
  CHECK(tab);
  const tabs::TabHandle tab_handle = tab->GetHandle();
  // Creating the tab ran ActorSurfaceTabHelper -> OnTabCreated(), which
  // switched this surface, with its handle, to the tab.
  CHECK_EQ(surface_registry_->GetForTab(tab_handle), actor_surface);

  base::WeakPtr<ActorKeyedService> weak_this = weak_ptr_factory_.GetWeakPtr();
  // Selects the tab in `window`, but doesn't bring `window` to the front.
  // Activate before notifying tasks so visibility and surface observers see the
  // promoted tab as active while `tab_list` and `tab_handle` are still valid.
  tab_list->ActivateTab(tab_handle);
  if (!weak_this || !tab_handle.Get()) {
    return nullptr;
  }

  // Tasks using the surface skipped their tab-only setup while it was
  // headless; run it now.
  for (TaskId id : FindActiveTaskIdsForActorSurface(handle)) {
    if (ActorTask* task = GetTask(id)) {
      task->OnActorSurfacePromoted(handle);
      if (!weak_this || !tab_handle.Get()) {
        return nullptr;
      }
    }
  }
  return tab_handle.Get();
}

bool ActorKeyedService::HasTaskOwnedHeadlessSurface(
    TaskId task_id,
    ActorSurfaceHandle actor_surface_handle) const {
  if (!surface_registry_ || actor_surface_handle.is_null()) {
    return false;
  }
  auto it = task_headless_surfaces_.find(task_id);
  if (it == task_headless_surfaces_.end() ||
      it->second.actor_surface_handle() != actor_surface_handle) {
    return false;
  }
  ActorSurface* surface = surface_registry_->Get(actor_surface_handle);
  return surface && !surface->IsTab();
}

tabs::TabInterface* ActorKeyedService::PromoteHeadlessActorSurfaceForTask(
    TaskId task_id,
    BrowserWindowInterface& window) {
  auto it = task_headless_surfaces_.find(task_id);
  if (it == task_headless_surfaces_.end()) {
    return nullptr;
  }
  auto surface_entry = task_headless_surfaces_.extract(it);
  base::WeakPtr<ActorKeyedService> weak_this = weak_ptr_factory_.GetWeakPtr();
  tabs::TabInterface* tab =
      PromoteHeadlessActorSurface(surface_entry.mapped(), window);
  if (weak_this && !surface_entry.mapped().actor_surface_handle().is_null()) {
    task_headless_surfaces_.insert(std::move(surface_entry));
  }
  return tab;
}

std::optional<ScopedHeadlessActorSurface>
ActorKeyedService::DemoteTabToHeadlessActorSurface(
    ActorSurfaceHandle actor_surface_handle) {
  // Early return for invalid flows, e.g. missing surface or tab, window type,
  // closing window, tab showing tab-modal UI, etc.
  if (!surface_registry_ || actor_surface_handle.is_null()) {
    return std::nullopt;
  }
  ActorSurface* actor_surface = surface_registry_->Get(actor_surface_handle);
  if (!actor_surface || !actor_surface->IsTab()) {
    return std::nullopt;
  }
  tabs::TabInterface* tab = actor_surface->GetTabHandle()->Get();
  CHECK(tab);
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
  if (!window || window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
      window->IsDeleteScheduled()) {
    return std::nullopt;
  }
  TabListInterface* tab_list = TabListInterface::From(window);
  if (!tab_list || tab_list->IsClosingAllTabs() ||
      tab_list->GetIndexOfTab(tab->GetHandle()) == kNoTabFound) {
    return std::nullopt;
  }
  // Don't demote while the tab is showing tab-modal UI (e.g. a permission
  // prompt); the UI belongs to the tab and would be torn down with it.
  if (!tab->CanShowModalUI()) {
    return std::nullopt;
  }

  // While the tab still exists, switch the surface, with its handle, from the
  // tab to the tab's page.
  surface_registry_->OnSurfaceWillBeDemoted(actor_surface_handle);
  // Take the page out of the tab strip, which destroys the tab. The removal
  // keeps the page alive, so ActorTabStripTrackerDesktop doesn't treat it as a
  // closed tab, and ActorSurfaceTabHelper finds no surface left for the tab.
  std::unique_ptr<content::WebContents> contents =
      tab_list->DetachWebContents(tab->GetHandle());
  CHECK(contents);
  CHECK(!tabs::TabInterface::MaybeGetFromContents(contents.get()));
  content::WebContents* const raw_contents = contents.get();
  headless_web_contents_manager_->AdoptContents(std::move(contents));
  CHECK_EQ(surface_registry_->GetForHeadless(raw_contents), actor_surface);
  // TODO(b/573589111): Tell tasks using the surface that it lost its tab (UI,
  // visibility, discard observation).
  // Pass ownership of the now-headless surface to the caller.
  return ScopedHeadlessActorSurface(
      base::PassKey<ActorKeyedService>(), actor_surface_handle,
      base::BindOnce(&ActorKeyedService::DestroyHeadlessActorSurface,
                     weak_ptr_factory_.GetWeakPtr(), actor_surface_handle));
}

ActorKeyedService::~ActorKeyedService() = default;

void ActorKeyedService::Shutdown() {
  shut_down_ = true;
  // Ensure all tasks are stopped here so we don't cause them to stop in the
  // dtor.
  GetJournal().Log(GURL(), TaskId(), "ActorKeyedService::Shutdown", {});
  for (auto [task_id, _] : GetActiveTasks()) {
    StopTask(task_id, ActorTask::StoppedReason::kShutdown);
  }

  external_trigger_expiry_.Stop();
  if (!pending_tasks_.empty()) {
    pending_tasks_.clear();
    NotifyPendingTaskCountChanged();
  }

  // Ensure tasks get deleted synchronously to avoid dangling refs.
  CHECK(active_tasks_.empty());
  pending_delete_tasks_.clear();
  fallback_policy_checker_.reset();
  if (actuation_transport_handler_factory_) {
    stream_transport::TransportService* transport_service =
        stream_transport::TransportServiceFactory::GetForProfile(profile_);
    if (transport_service && transport_service->GetChannel()) {
      transport_service->GetChannel()
          ->GetHandlerFactoryRegistry()
          ->UnregisterFactory(actuation_transport_handler_factory_.get());
    }
    actuation_transport_handler_factory_.reset();
  }
  actor_task_ui_model_.reset();
  surface_registry_.reset();
  headless_web_contents_manager_.reset();
  trace_file_serializer_.reset();
}

// static
ActorKeyedService* ActorKeyedService::Get(content::BrowserContext* context) {
  return ActorKeyedServiceFactory::GetActorKeyedService(context);
}

const ActorTask* ActorKeyedService::GetActingActorTaskForWebContents(
    content::WebContents* web_contents) {
  // ActorSurfaceHandle::From() is linear in the number of live surfaces
  // (roughly the number of open tabs), and this function is called on hot
  // paths such as navigations. Skip the lookup when there is no task it could
  // match.
  if (active_tasks_.empty()) {
    return nullptr;
  }

  const ActorSurfaceHandle actor_surface_handle =
      ActorSurfaceHandle::From(web_contents);
  if (!actor_surface_handle.is_null()) {
    // There should only be one active task per surface.
    for (const auto& [task_id, actor_task] : GetActiveTasks()) {
      if (actor_task->IsActingOnActorSurface(actor_surface_handle)) {
        return actor_task;
      }
    }
  }

  return nullptr;
}

void ActorKeyedService::CreateActorTab(TaskId task_id,
                                       bool open_in_background,
                                       tabs::TabHandle initiator_tab_handle,
                                       SessionID initiator_window_id,
                                       CreateActorTabCallback callback) {
  GetJournal().Log(
      GURL(), task_id, "CreateActorTab",
      JournalDetailsBuilder()
          .Add("task_id", task_id)
          .Add("open_in_background", open_in_background)
          .Add("initiator_tab_id", initiator_tab_handle.raw_value())
          .Add("initiator_window_id", initiator_window_id.id())
          .Build());
  ActorTask* task = GetTask(task_id);
  if (!task) {
    GetJournal().Log(GURL(), task_id, "CreateActorTab",
                     JournalDetailsBuilder().AddError("Invalid Task").Build());
    std::move(callback).Run(nullptr);
    return;
  }

  BrowserWindowInterface* window_for_new_tab = nullptr;
  tabs::TabInterface* initiator_tab = initiator_tab_handle.Get();
  if (initiator_tab && initiator_tab->GetProfile() != profile_.get()) {
    GetJournal().Log(
        GURL(), task_id, "CreateActorTab",
        JournalDetailsBuilder()
            .AddError("Initiator tab belongs to a different profile")
            .Build());
    std::move(callback).Run(nullptr);
    return;
  }

  // Special case: if the initiator tab is empty (the NTP or about:blank) and
  // isn't already owned by an active task, there's no need to create a new
  // tab, reuse it. Tabs owned by a task are not reused: newly created actor
  // tabs start out as about:blank, so a caller asking for another tab from one
  // of them expects a distinct tab, and a tab owned by a different task must
  // not be shared.
  if (initiator_tab &&
      !GetTaskFromActorSurface(
          ActorSurfaceHandle::From(initiator_tab_handle)) &&
      IsEmptyTabUrl(initiator_tab->GetContents()
                        ->GetPrimaryMainFrame()
                        ->GetLastCommittedURL())) {
    GetJournal().Log(GURL(), task_id, "CreateActorTab",
                     JournalDetailsBuilder()
                         .Add("Return", "Initiator is an empty tab")
                         .Build());

    if (!open_in_background) {
      BrowserWindowInterface* window =
          initiator_tab->GetBrowserWindowInterface();
      // TODO(b/482430429): figure out a way to activate a tab when there's no
      // BWI on Android.
      if (window) {
        TabListInterface* tab_list = TabListInterface::From(window);
        if (tab_list &&
            tab_list->GetIndexOfTab(initiator_tab_handle) != kNoTabFound) {
          tab_list->ActivateTab(initiator_tab_handle);
        }
      }
    }

    OnCreateActorTabComplete(*task, std::move(callback), journal_,
                             initiator_tab);
    return;
  }

#if BUILDFLAG(IS_ANDROID)
  if (!base::android::ApplicationStatusListener::HasVisibleActivities()) {
    CreateBackgroundTabForTask(
        profile_, task_id,
        base::BindOnce(
            [](base::WeakPtr<ActorKeyedService> service, TaskId task_id,
               CreateActorTabCallback callback, tabs::TabInterface* tab) {
              if (!service) {
                if (tab) {
                  tab->Close();
                }
                std::move(callback).Run(nullptr);
                return;
              }
              if (!tab) {
                service->GetJournal().Log(
                    GURL(), task_id, "CreateBackgroundTabForTask",
                    JournalDetailsBuilder()
                        .AddError("Background tab creation failed")
                        .Build());
              } else {
                service->GetJournal().Log(
                    GURL(), task_id, "CreateBackgroundTabForTask",
                    JournalDetailsBuilder().Add("Success", true).Build());
              }
              ActorTask* task = service->GetTask(task_id);
              if (!task) {
                if (tab) {
                  tab->Close();
                }
                std::move(callback).Run(nullptr);
                return;
              }
              OnCreateActorTabComplete(*task, std::move(callback),
                                       service->GetJournal(), tab);
            },
            weak_ptr_factory_.GetWeakPtr(), task_id, std::move(callback)));
    return;
  }
#endif

  // If the initiating tab is still live, create the new tab in the same window.
  // (Cross-profile initiator tabs were already rejected above.)
  if (initiator_tab && initiator_tab->IsInNormalWindow()) {
    window_for_new_tab = initiator_tab->GetBrowserWindowInterface();
    if (window_for_new_tab) {
      GetJournal().Log(GURL(), task_id, "CreateActorTab",
                       JournalDetailsBuilder()
                           .Add("Using initiator_tab's window",
                                window_for_new_tab->GetSessionID().id())
                           .Build());
    }
  } else if (!initiator_tab) {
    // TODO(b/482430429): Figure out how to proceed from just a window ID on
    // Android.
#if !BUILDFLAG(IS_ANDROID)
    // If the tab was closed, open it in the window it was in (at the time of
    // task initiation).
    window_for_new_tab =
        BrowserWindowInterface::FromSessionID(initiator_window_id);
    if (window_for_new_tab &&
        window_for_new_tab->GetProfile() != profile_.get()) {
      window_for_new_tab = nullptr;
    }
    if (window_for_new_tab) {
      GetJournal().Log(
          GURL(), task_id, "CreateActorTab",
          JournalDetailsBuilder()
              .Add("Using initiator_window", initiator_window_id.id())
              .Build());
    }
#endif
  }

  NavigateParams params(profile_.get(), GURL(url::kAboutBlankURL),
                        ::ui::PAGE_TRANSITION_AUTO_TOPLEVEL);

  if (window_for_new_tab) {
    params.disposition =
        open_in_background
            ? ::ui::mojom::WindowOpenDisposition::kNewBackgroundTab
            : ::ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    params.browser = window_for_new_tab;
    params.window_action = NavigateParams::WindowAction::kNoAction;

    if (initiator_tab) {
      TabListInterface* window_tab_list =
          TabListInterface::From(window_for_new_tab);
      if (window_tab_list) {
        int initiator_index =
            window_tab_list->GetIndexOfTab(initiator_tab_handle);
        if (initiator_index != kNoTabFound) {
          params.tabstrip_index = initiator_index + 1;
        }
      }
    }
#if BUILDFLAG(IS_ANDROID)
    if (open_in_background) {
      // Workaround for b/489440503. On Android we ignore
      // `::ui::mojom::WindowOpenDisposition::kNewBackgroundTab` when a
      // tabstrip_index is set, so revert the index to its default value.
      params.tabstrip_index = -1;
    }
#endif
  } else {
    GetJournal().Log(
        GURL(), task_id, "CreateActorTab",
        JournalDetailsBuilder().Add("Creating New Window", "").Build());
    // If window_for_new_tab is still null (e.g. the initiating window was
    // closed) the tab will be created in a new window.
    // TODO(b/454046200): Reconsider what should happen in this case.
    params.disposition = ::ui::mojom::WindowOpenDisposition::kNewWindow;
    params.window_action = NavigateParams::WindowAction::kShowWindow;
  }

  // TODO(b/490182433) Use async version of Navigate() when b/490180494 is
  // fixed. This is needed to support opening new windows on Android.
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  if (!handle) {
    GetJournal().Log(
        GURL(), task_id, "CreateActorTab",
        JournalDetailsBuilder().AddError("Failed creating navigation").Build());
    OnCreateActorTabComplete(*task, std::move(callback), journal_, nullptr);
    return;
  }

  content::WebContents* contents = handle->GetWebContents();
  if (!contents) {
    GetJournal().Log(GURL(), task_id, "CreateActorTab",
                     JournalDetailsBuilder()
                         .AddError("Navigation missing WebContents")
                         .Build());
    OnCreateActorTabComplete(*task, std::move(callback), journal_, nullptr);
    return;
  }

  // It might be good to wait for this navigation to finish but given we're
  // navigating to about:blank it probably doesn't matter in practice.
  OnCreateActorTabComplete(*task, std::move(callback), journal_,
                           tabs::TabInterface::GetFromContents(contents));
}

base::WeakPtr<ActorKeyedService> ActorKeyedService::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

const std::map<TaskId, const ActorTask*> ActorKeyedService::GetActiveTasks()
    const {
  std::map<TaskId, const ActorTask*> active_tasks;
  for (const auto& [id, task] : active_tasks_) {
    CHECK_NE(task->IsCompleted(), true);
    active_tasks[id] = task.get();
  }
  return active_tasks;
}

size_t ActorKeyedService::GetActiveTasksCount() const {
  return active_tasks_.size();
}

void ActorKeyedService::ResetForTesting() {
  for (auto it = active_tasks_.begin(); it != active_tasks_.end();) {
    if (!it->second->IsCompleted()) {
      StopTask((it++)->first, ActorTask::StoppedReason::kTaskComplete);
    } else {
      ++it;
    }
  }
  active_tasks_.clear();
  pending_delete_tasks_.clear();
  external_trigger_expiry_.Stop();
  pending_tasks_.clear();
}

TaskId ActorKeyedService::CreateTask(
    const TaskSourceInfo& source_info,
    const EnterprisePolicyChecker* policy_checker,
    AllowedSchemes allowed_schemes) {
  ActorTaskOptions options;
  options.allowed_schemes = allowed_schemes;
  return CreateTaskWithOptions(source_info, policy_checker,
                               actor_ui_state_manager_.get(),
                               std::move(options));
}

TaskId ActorKeyedService::CreateTaskWithOptions(
    const TaskSourceInfo& source_info,
    const EnterprisePolicyChecker* policy_checker,
    actor::ui::ActorUiStateManagerInterface* ui_state_manager,
    ActorTaskOptions options) {
  CHECK(ui_state_manager);
  return CreateTaskImpl(ui::NewUiEventDispatcher(ui_state_manager), source_info,
                        policy_checker, ui_state_manager, std::move(options));
}

TaskId ActorKeyedService::CreateTaskForTesting(
    std::unique_ptr<actor::ui::UiEventDispatcher> ui_event_dispatcher,
    const TaskSourceInfo& source_info,
    const EnterprisePolicyChecker* policy_checker,
    ActorTaskOptions options) {
  return CreateTaskImpl(std::move(ui_event_dispatcher), source_info,
                        policy_checker, actor_ui_state_manager_.get(),
                        std::move(options));
}

TaskId ActorKeyedService::CreateTaskWithOptionsForTesting(
    const TaskSourceInfo& source_info,
    const EnterprisePolicyChecker* policy_checker,
    ActorTaskOptions options) {
  return CreateTaskWithOptions(source_info, policy_checker,
                               actor_ui_state_manager_.get(),
                               std::move(options));
}

TaskId ActorKeyedService::CreateTaskImpl(
    std::unique_ptr<actor::ui::UiEventDispatcher> ui_event_dispatcher,
    const TaskSourceInfo& source_info,
    const EnterprisePolicyChecker* policy_checker,
    actor::ui::ActorUiStateManagerInterface* ui_state_manager,
    ActorTaskOptions options) {
  TRACE_EVENT0("actor", "ActorKeyedService::CreateTask");
  GetJournal().Log(GURL(), TaskId(), "ActorKeyedService::CreateTask", {});

  const TaskId task_id = next_task_id_.GenerateNextId();
  ActorSurfaceHandle initial_actor_surface;
  if (options.webui_task_options &&
      options.webui_task_options->actuation_tab_id.has_value()) {
    initial_actor_surface = ActorSurfaceHandle::FromRawValue(
        options.webui_task_options->actuation_tab_id.value());
  }
  if (initial_actor_surface.is_null() &&
      std::ranges::all_of(options.initial_actor_surfaces,
                          &ActorSurfaceHandle::is_null) &&
      options.execution_mode == proto::TargetSurface::HEADLESS &&
      SupportsHeadlessSurfaceCreation()) {
    ScopedHeadlessActorSurface headless_surface = CreateHeadlessActorSurface();
    initial_actor_surface = headless_surface.actor_surface_handle();
    task_headless_surfaces_.emplace(task_id, std::move(headless_surface));
  }

  CHECK(ui_state_manager);
  auto actor_task = std::make_unique<ActorTask>(
      base::PassKey<ActorKeyedService>(), *this, task_id,
      std::move(ui_event_dispatcher), source_info, policy_checker, options);

  if (options.agent_container_config.has_value()) {
    AssignAgentContainerConfig(*actor_task, *options.agent_container_config);
  }

  ActorTask& task = *(active_tasks_[task_id] = std::move(actor_task));
  if (!initial_actor_surface.is_null()) {
    task.AddActorSurface(initial_actor_surface,
                         /*stop_task_on_detach=*/true, base::DoNothing());
  }
  for (ActorSurfaceHandle actor_surface_handle :
       options.initial_actor_surfaces) {
    if (!actor_surface_handle.is_null()) {
      task.AddActorSurface(actor_surface_handle,
                           /*stop_task_on_detach=*/true, base::DoNothing());
    }
  }

#if !BUILDFLAG(IS_ANDROID)
  ui_state_manager->LazyInitTabTracker();
#endif
  active_tasks_[task_id]->SetNavigationDelegate(
      ui_state_manager->GetNavigationDelegate());

  NotifyTaskStateChanged(*active_tasks_[task_id]);

  RemoveExternalTriggerPendingTask();

  return task_id;
}

base::CallbackListSubscription ActorKeyedService::AddTaskStateChangedCallback(
    TaskStateChangedCallback callback) {
  return task_state_change_callback_list_.Add(std::move(callback));
}

UserRequestId ActorKeyedService::GenerateNextUserRequestId(
    base::PassKey<ActorTask>) {
  return user_request_id_generator_.GenerateNextId();
}

void ActorKeyedService::NotifyTaskStateChanged(ActorTask& task) {
  if (task.IsCompleted()) {
    // Remove a stopped task from the active_tasks_ list. Post this since this
    // call comes from the ActorTask so we don't want to delete it while it's on
    // the stack.
    auto node = active_tasks_.extract(task.id());
    if (!node.empty()) {
      pending_delete_tasks_.insert(std::move(node));

      RunLater(base::BindOnce(
          [](base::WeakPtr<ActorKeyedService> self, TaskId task_id) {
            if (!self) {
              return;
            }
            self->pending_delete_tasks_.erase(task_id);
          },
          GetWeakPtr(), task.id()));
    }
  }

  task_state_change_callback_list_.Notify(task);

  if (task.IsCompleted()) {
    // ActorTask::Stop() has already detached the task from its surfaces, so its
    // headless surface is safe to destroy. Destroying it can stop another task
    // that acts on the same surface, and stopping that task calls this method
    // again from inside erase(). This is safe because libc++ removes the entry
    // from the map before it destroys the ScopedHeadlessActorSurface.
    task_headless_surfaces_.erase(task.id());
  }
}

base::CallbackListSubscription
ActorKeyedService::AddTaskVisibilityChangedCallback(
    TaskVisibilityChangedCallback callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  return task_visibility_change_callback_list_.Add(std::move(callback));
}

void ActorKeyedService::NotifyTaskVisibilityChanged(ActorTask& task) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  task_visibility_change_callback_list_.Notify(task);
}

base::CallbackListSubscription
ActorKeyedService::AddTaskStepProgressChangedCallback(
    TaskStepProgressChangedCallback callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  return task_step_progress_change_callback_list_.Add(std::move(callback));
}

void ActorKeyedService::NotifyTaskStepProgressChanged(
    ActorTask& task,
    const std::string& step_progress) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  task_step_progress_change_callback_list_.Notify(task, step_progress);
}

base::CallbackListSubscription
ActorKeyedService::AddTaskSurfacesChangedCallback(
    TaskSurfacesChangedCallback callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  return task_surfaces_changed_callback_list_.Add(std::move(callback));
}

void ActorKeyedService::NotifyTaskSurfacesChanged(ActorTask& task) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  task_surfaces_changed_callback_list_.Notify(task);
}

const EnterprisePolicyChecker*
ActorKeyedService::GetPolicyCheckerForObservation(TaskId task_id) {
  if (shut_down_) {
    return nullptr;
  }
  if (!task_id.is_null()) {
    if (const ActorTask* task = GetTask(task_id)) {
      return &task->policy_checker();
    }
  }
  if (glic::GlicKeyedService* glic_service =
          glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile_)) {
    if (const EnterprisePolicyChecker* checker =
            glic_service->GetEnterprisePolicyChecker()) {
      return checker;
    }
  }
  if (!fallback_policy_checker_) {
    fallback_policy_checker_ =
        std::make_unique<ActorEnterprisePolicyChecker>(profile_);
  }
  return fallback_policy_checker_.get();
}

void ActorKeyedService::RequestActorSurfaceObservation(
    ActorSurfaceHandle actor_surface_handle,
    TaskId task_id,
    std::optional<page_content_annotations::ScreenshotOptions::
                      ScreenshotCollectionOptions>
        screenshot_collection_options,
    base::OnceCallback<void(TabObservationResult)> callback) {
  TRACE_EVENT0("actor", "ActorKeyedService::RequestTabObservation");
  ActorSurface* actor_surface = actor_surface_handle.Get();
  if (!actor_surface) {
    FailTabObservation(
        &journal_, task_id,
        page_content_annotations::FetchPageContextError::kWebContentsWentAway,
        "Tab went away", std::move(callback));
    return;
  }
  if (!GetSurfaceRegistry().Get(actor_surface_handle)) {
    FailTabObservation(&journal_, task_id,
                       page_content_annotations::FetchPageContextError::
                           kPageContextNotEligible,
                       "Cross-profile tab observation denied",
                       std::move(callback));
    return;
  }
  content::WebContents* web_contents =
      GetWebContentsIfSurfaceAlive(actor_surface);
  if (!web_contents || web_contents->IsBeingDestroyed()) {
    FailTabObservation(
        &journal_, task_id,
        page_content_annotations::FetchPageContextError::kWebContentsWentAway,
        "Tab went away", std::move(callback));
    return;
  }
  page_content_annotations::FetchPageContextOptions options;
  if (base::FeatureList::IsEnabled(
          kGlicActorWithholdEnterpriseBlockedObservations)) {
    const EnterprisePolicyChecker* policy_checker =
        GetPolicyCheckerForObservation(task_id);
    if (!policy_checker) {
      FailTabObservation(&journal_, task_id,
                         page_content_annotations::FetchPageContextError::
                             kPageContextNotEligible,
                         "Enterprise policy checker unavailable",
                         std::move(callback));
      return;
    }
    if (IsWebContentsBlockedByEnterprisePolicy(*policy_checker,
                                               *web_contents)) {
      FailTabObservation(&journal_, task_id,
                         page_content_annotations::FetchPageContextError::
                             kPageContextNotEligible,
                         "Tab observation blocked by enterprise policy",
                         std::move(callback));
      return;
    }
    options.fail_on_same_document_url_change = policy_checker->HasUrlPolicy();
  }
  const GURL& last_committed_url = web_contents->GetLastCommittedURL();
  auto journal_entry = journal_.CreatePendingAsyncEntry(
      last_committed_url, task_id, MakeBrowserTrackUUID(task_id),
      "RequestTabObservation", {});

  if (!base::FeatureList::IsEnabled(actor::kGlicActorSkipScreenshot)) {
    options.screenshot_options =
        kFullPageScreenshot.Get()
            // It's safe to dereference the optional here because
            // kFullPageScreenshot being true implies
            // kGlicTabScreenshotPaintPreviewBackend is enabled.
            ? page_content_annotations::ScreenshotOptions::FullPage(
                  CreateOptionalPaintPreviewOptions().value(),
                  std::move(screenshot_collection_options))
            : page_content_annotations::ScreenshotOptions::ViewportOnly(
                  CreateOptionalPaintPreviewOptions(),
                  std::move(screenshot_collection_options));
  }

  options.annotated_page_content_options =
      optimization_guide::ActionableAIPageContentOptions(
          /* on_critical_path =*/true);
  // The maximum number of meta tags to extract from the page. This is a fairly
  // generous limit that should be sufficient for the metadata we expect to see.
  // 32 is the value specified in the TabObservation proto comment.
  options.annotated_page_content_options->max_meta_elements = 32;
  page_content_annotations::FetchPageContext(
      *web_contents, options,
      CreateActorJournalFetchPageProgressListener(journal_.GetSafeRef(),
                                                  last_committed_url, task_id),
      base::BindOnce(
          [](base::WeakPtr<ActorKeyedService> service, TaskId task_id,
             ActorSurfaceHandle actor_surface_handle,
             base::OnceCallback<void(TabObservationResult)> callback,
             std::unique_ptr<AggregatedJournal::PendingAsyncEntry>
                 pending_journal_entry,
             const GURL& last_committed_url,
             page_content_annotations::FetchPageContextResultCallbackArg
                 result) {
            if (base::FeatureList::IsEnabled(
                    kGlicActorWithholdEnterpriseBlockedObservations) &&
                !ValidateFetchedTabObservation(
                    service.get(), task_id, actor_surface_handle, result,
                    *pending_journal_entry, callback)) {
              return;
            }
            if (base::FeatureList::IsEnabled(
                    kGlicActorFixPageObservationCrash)) {
              if (!result.has_value()) {
                std::move(callback).Run(base::unexpected(result.error()));
                return;
              }
            }

            if (result.has_value() &&
                result.value()->annotated_page_content_result.has_value()) {
              auto& fetch_result = **result;
              size_t size = fetch_result.annotated_page_content_result->proto
                                .ByteSizeLong();
              std::vector<uint8_t> buffer(size);
              fetch_result.annotated_page_content_result->proto
                  .SerializeToArray(buffer.data(), size);
              pending_journal_entry->GetJournal().LogAnnotatedPageContent(
                  last_committed_url, pending_journal_entry->GetTaskId(),
                  buffer);

              if (fetch_result.screenshot_result.has_value()) {
                auto& data = fetch_result.screenshot_result->screenshot_data;
                std::optional<std::vector<uint8_t>> iframe_data = std::nullopt;
                if (fetch_result.annotated_page_content_result->proto
                        .gemini_in_chrome_page_metadata()
                        .screenshot_info()
                        .iframe_info_size() > 0) {
                  iframe_data = actor::GetScreenshotWithIframeBoundingBoxes(
                      data, fetch_result.screenshot_result->mime_type,
                      fetch_result.annotated_page_content_result->proto
                          .gemini_in_chrome_page_metadata()
                          .screenshot_info());
                }
                pending_journal_entry->GetJournal().LogScreenshot(
                    last_committed_url, pending_journal_entry->GetTaskId(),
                    fetch_result.screenshot_result->mime_type,
                    base::as_byte_span(data), iframe_data);
              }

              if (ActorTabData* tab_data =
                      ActorTabData::From(actor_surface_handle)) {
                tab_data->DidObserveContent(
                    *fetch_result.annotated_page_content_result,
                    actor::ApcSource::kActor);
              }
            }

            std::move(callback).Run(std::move(result).value());
          },
          weak_ptr_factory_.GetWeakPtr(), task_id, actor_surface_handle,
          std::move(callback), std::move(journal_entry), last_committed_url));
}

// static
bool ActorKeyedService::ValidateFetchedTabObservation(
    ActorKeyedService* service,
    TaskId task_id,
    ActorSurfaceHandle actor_surface_handle,
    const page_content_annotations::FetchPageContextResultCallbackArg& result,
    AggregatedJournal::PendingAsyncEntry& pending_journal_entry,
    base::OnceCallback<void(TabObservationResult)>& callback) {
  using page_content_annotations::FetchPageContextError;
  if (!service) {
    // `journal_` inside `ActorKeyedService` may already be destroyed.
    pending_journal_entry.mark_as_terminated();
    std::move(callback).Run(
        base::unexpected(page_content_annotations::FetchPageContextErrorDetails{
            .error_code = FetchPageContextError::kPageContextNotEligible,
            .message = "Actor service destroyed"}));
    return false;
  }
  auto fail_pending = [&](FetchPageContextError error_code,
                          std::string_view message) {
    pending_journal_entry.EndEntry(
        JournalDetailsBuilder().AddError(message).Build());
    std::move(callback).Run(
        base::unexpected(page_content_annotations::FetchPageContextErrorDetails{
            .error_code = error_code, .message = std::string(message)}));
    return false;
  };
  content::WebContents* current_contents =
      GetWebContentsIfSurfaceAlive(actor_surface_handle.Get());
  if (!current_contents || current_contents->IsBeingDestroyed()) {
    return fail_pending(
        result.has_value() ? FetchPageContextError::kWebContentsWentAway
                           : result.error().error_code,
        result.has_value() ? "Tab went away" : result.error().message);
  }
  const EnterprisePolicyChecker* policy_checker =
      service->GetPolicyCheckerForObservation(task_id);
  if (!policy_checker) {
    return fail_pending(FetchPageContextError::kPageContextNotEligible,
                        "Enterprise policy checker unavailable");
  }
  if (IsWebContentsBlockedByEnterprisePolicy(*policy_checker,
                                             *current_contents)) {
    return fail_pending(FetchPageContextError::kPageContextNotEligible,
                        "Tab observation blocked by enterprise policy");
  }
  if (!result.has_value()) {
    return fail_pending(result.error().error_code, result.error().message);
  }
  return true;
}

//  static
std::optional<std::string> ActorKeyedService::ExtractErrorMessageIfFailed(
    const TabObservationResult& result) {
  if (!result.has_value()) {
    return absl::StrFormat(
        "Failed Observation: code[%s] message[%s]",
        page_content_annotations::ToString(result.error().error_code),
        result.error().message);
  }

  page_content_annotations::FetchPageContextResult& fetch_result = **result;

  // Context for actor observations should always have an APC. It should also
  // have a screenshot unless it was skipped.
  bool has_apc = fetch_result.annotated_page_content_result.has_value();
  bool has_screenshot = fetch_result.screenshot_result.has_value();
  bool screenshot_required =
      !base::FeatureList::IsEnabled(actor::kGlicActorSkipScreenshot);
  if (!has_apc || (screenshot_required && !has_screenshot)) {
    return absl::StrFormat(
        "Fetch Error: APC[%s] screenshot[%s]",
        has_apc ? std::string("OK")
                : fetch_result.annotated_page_content_result.error().message,
        has_screenshot ? std::string("OK")
                       : fetch_result.screenshot_result.error().message);
  }

  return std::nullopt;
}

void ActorKeyedService::PerformActions(
    TaskId task_id,
    std::vector<std::unique_ptr<ToolRequest>>&& actions,
    ActorTaskMetadata task_metadata,
    PerformActionsCallback callback) {
  PerformActions(task_id, std::move(actions), std::move(task_metadata),
                 /*on_actions_accepted=*/base::OnceClosure(),
                 std::move(callback));
}

void ActorKeyedService::PerformActions(
    TaskId task_id,
    std::vector<std::unique_ptr<ToolRequest>>&& actions,
    ActorTaskMetadata task_metadata,
    base::OnceClosure on_actions_accepted,
    PerformActionsCallback callback) {
  TRACE_EVENT0("actor", "ActorKeyedService::PerformActions");
  auto* task = GetTask(task_id);
  if (!task) {
    GetJournal().Log(GURL(), task_id, "ActorKeyedService::PerformActions",
                     JournalDetailsBuilder()
                         .Add("task_id", task_id)
                         .AddError("Invalid Task")
                         .Build());
    RunLater(
        base::BindOnce(std::move(callback),
                       MakeResultVector(mojom::ActionResultCode::kTaskWentAway),
                       TabObservationStrategy()));
    return;
  }

  if (actions.empty()) {
    GetJournal().Log(
        GURL(), task_id, "ActorKeyedService::PerformActions",
        JournalDetailsBuilder().AddError("Empty Actions List").Build());
    RunLater(base::BindOnce(
        std::move(callback),
        MakeResultVector(mojom::ActionResultCode::kEmptyActionSequence),
        TabObservationStrategy()));
    return;
  }

  task->GetExecutionEngine().AddWritableMainframeOrigins(
      task_metadata.added_writable_mainframe_origins());
  if (task_metadata.agent_container_config().has_value()) {
    AssignAgentContainerConfig(*task,
                               task_metadata.agent_container_config().value());
  }

  task->Act(
      std::move(actions), std::move(on_actions_accepted),
      base::BindOnce(&ActorKeyedService::OnActionsFinished,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void ActorKeyedService::AssignAgentContainerConfig(
    ActorTask& task,
    const optimization_guide::proto::AgentContainerConfig&
        agent_container_config) {
  JournalDetailsBuilder builder;
  origin_gating::TaskPolicyConfigSlot& config_slot =
      task.GetExecutionEngine()
          .GetOriginGatingChecker()
          .task_policy_config_slot();
  if (!config_slot.has_value()) {
    origin_gating::TaskPolicyConfig config =
        ConvertAgentContainerConfig(agent_container_config);
    builder.Add("status", "assigned")
        .Add("active config", config.ToDebugValue());
    config_slot.Assign(std::move(config));
  } else {
    builder.Add("status", "ignored config");
  }
  GetJournal().Log(GURL(), task.id(), "TaskPolicyConfigSlot::Assign",
                   std::move(builder).Build());
}

void ActorKeyedService::OnActionsFinished(
    PerformActionsCallback callback,
    std::vector<ToolResultWithLatencyInfo> action_results,
    TabObservationStrategy observation_strategy) {
  TRACE_EVENT0("actor", "ActorKeyedService::OnActionsFinished");

  if (base::FeatureList::IsEnabled(
          actor::kGlicPerformActionsReturnsBeforeStateChange)) {
    std::move(callback).Run(std::move(action_results),
                            std::move(observation_strategy));
  } else {
    // RunLater is load bearing. See:
    // https://chromium-review.googlesource.com/c/chromium/src/+/7552225/comment/b0b7f011_71da3233/
    RunLater(base::BindOnce(std::move(callback), std::move(action_results),
                            std::move(observation_strategy)));
  }
}

void ActorKeyedService::StopTask(TaskId task_id,
                                 ActorTask::StoppedReason stop_reason) {
  TRACE_EVENT0("actor", "ActorKeyedService::StopTask");
  GetJournal().Log(GURL(), task_id, "ActorKeyedService::StopTask",
                   JournalDetailsBuilder()
                       .Add("task_id", task_id)
                       .Add("stop_reason", stop_reason)
                       .Build());

  auto task_itr = active_tasks_.find(task_id);
  if (task_itr == active_tasks_.end()) {
    return;
  }

  task_itr->second->Stop(stop_reason);
}

ActorTask* ActorKeyedService::GetTask(TaskId task_id) {
  auto task = active_tasks_.find(task_id);
  if (task != active_tasks_.end()) {
    return task->second.get();
  }
  return nullptr;
}

ActorSurfaceRegistry& ActorKeyedService::GetSurfaceRegistry() {
  CHECK(surface_registry_);
  return *surface_registry_;
}

HeadlessWebContentsManager&
ActorKeyedService::GetHeadlessWebContentsManagerForTesting() {
  CHECK(headless_web_contents_manager_);
  return *headless_web_contents_manager_;
}

ui::ActorUiStateManager* ActorKeyedService::GetActorUiStateManager(
    base::PassKey<ui::ActorUiStateManager>) {
  return actor_ui_state_manager_.get();
}

ActorTaskUiModel* ActorKeyedService::GetActorTaskUiModel() {
  return actor_task_ui_model_.get();
}

void ActorKeyedService::SetActorTaskUiModelForTesting(
    std::unique_ptr<ActorTaskUiModel> model) {
  CHECK(model);
  actor_task_ui_model_ = std::move(model);
}

#if BUILDFLAG(ENABLE_ACTOR_TASK_UI_FAKE_SCENARIO)
void ActorKeyedService::SetActorTaskUiModel(
    base::PassKey<ActorKeyedServiceFactory>,
    std::unique_ptr<ActorTaskUiModel> model) {
  actor_task_ui_model_ = std::move(model);
}
#endif

bool ActorKeyedService::IsActiveOnTab(const tabs::TabInterface& tab) const {
  ActorSurfaceHandle actor_surface_handle =
      ActorSurfaceHandle::From(tab.GetHandle());
  if (actor_surface_handle.is_null()) {
    return false;
  }
  for (auto [task_id, task] : GetActiveTasks()) {
    if (task->IsActingOnActorSurface(actor_surface_handle)) {
      return true;
    }
  }

  return false;
}

ActorTask* ActorKeyedService::GetTaskFromActorSurface(
    ActorSurfaceHandle actor_surface_handle) const {
  if (actor_surface_handle.is_null()) {
    return nullptr;
  }
  for (const auto& [task_id, task] : active_tasks_) {
    if (task->HasActorSurface(actor_surface_handle)) {
      return task.get();
    }
  }

  return nullptr;
}

Profile* ActorKeyedService::GetProfile() {
  return profile_;
}

std::vector<TaskId> ActorKeyedService::FindTaskIdsInActive(
    base::FunctionRef<bool(const ActorTask&)> predicate) const {
  std::vector<TaskId> result;
  for (const auto& [id, task] : active_tasks_) {
    if (predicate(*task)) {
      result.push_back(id);
    }
  }
  return result;
}

std::vector<TaskId> ActorKeyedService::FindActiveTaskIdsForActorSurface(
    ActorSurfaceHandle actor_surface_handle) const {
  return FindTaskIdsInActive([actor_surface_handle](const ActorTask& task) {
    return task.IsTrackingActorSurface(actor_surface_handle);
  });
}

void ActorKeyedService::OnDownloadCreated(content::DownloadManager* manager,
                                          download::DownloadItem* item) {
  if (content::WebContents* web_contents =
          content::DownloadItemUtils::GetWebContents(item)) {
    if (const ActorTask* task =
            GetActingActorTaskForWebContents(web_contents)) {
      RecordDirectDownloadTriggered(true);
      int64_t navigation_id =
          web_contents->GetPrimaryMainFrame()
              ? web_contents->GetPrimaryMainFrame()->GetNavigationId()
              : 0;
      ActorCriticalActionLogger::LogAgentSelfReportedAction(
          profile_, *task, critical_actions::ActionType::kDownload,
          navigation_id);
    }
  }
}

void ActorKeyedService::AddObserver(BackgroundActuationObserver* observer) {
  observers_.AddObserver(observer);
}

void ActorKeyedService::RemoveObserver(BackgroundActuationObserver* observer) {
  observers_.RemoveObserver(observer);
}

void ActorKeyedService::NotifyBackgroundTabReady(
    tabs::TabInterface* tab,
    const std::string& glic_trigger_message_id) {
  for (auto& observer : observers_) {
    observer.OnBackgroundTabPrepared(tab, glic_trigger_message_id);
  }
}

void ActorKeyedService::NotifyBackgroundSetupFailed(
    const std::string& glic_trigger_message_id) {
  RemovePendingTask(glic_trigger_message_id);
  for (auto& observer : observers_) {
    observer.OnBackgroundSetupFailed(glic_trigger_message_id);
  }
}

base::CallbackListSubscription
ActorKeyedService::AddMessageTriggerTaskStoppedCallback(
    MessageTriggerTaskStoppedCallback callback) {
  return message_trigger_task_stopped_callbacks_.Add(std::move(callback));
}

void ActorKeyedService::OnMessageTriggerTaskStopped(
    const std::string& message_id) {
  RemovePendingTask(message_id);
  message_trigger_task_stopped_callbacks_.Notify(message_id);
}

// static
ActorKeyedService::PendingTaskKey ActorKeyedService::ExternalTriggerKey() {
  return PendingTaskKey(ExternalTriggerToken());
}

void ActorKeyedService::AddExternalTriggerPendingTask(base::TimeDelta timeout) {
  external_trigger_expiry_.Start(
      FROM_HERE, timeout,
      base::BindOnce(&ActorKeyedService::RemoveExternalTriggerPendingTask,
                     base::Unretained(this)));
  if (pending_tasks_.insert(ExternalTriggerKey()).second) {
    NotifyPendingTaskCountChanged();
  }
}

bool ActorKeyedService::HasExternalTriggerPendingTaskForTesting() const {
  return pending_tasks_.contains(ExternalTriggerKey());
}

void ActorKeyedService::AddPendingTask(
    const std::string& triggering_context_id) {
  AddPendingTaskInternal(triggering_context_id, /*notify_task_added=*/true);
}

void ActorKeyedService::AddPendingTaskWithoutBackgroundSetup(
    const std::string& triggering_context_id) {
  AddPendingTaskInternal(triggering_context_id, /*notify_task_added=*/false);
}

void ActorKeyedService::AddPendingTaskInternal(
    const std::string& triggering_context_id,
    bool notify_task_added) {
  CHECK(!triggering_context_id.empty());
  auto [_, inserted] =
      pending_tasks_.insert(PendingTaskKey(triggering_context_id));
  if (inserted) {
    // The FCM pending task replaces the external trigger pending task, so the
    // pending count does not drop to zero during the handoff.
    external_trigger_expiry_.Stop();
    if (pending_tasks_.erase(ExternalTriggerKey()) == 0) {
      NotifyPendingTaskCountChanged();
    }
    if (notify_task_added) {
      pending_task_added_callback_list_.Notify(triggering_context_id);
    }
  }
}

void ActorKeyedService::RemovePendingTask(
    const std::string& triggering_context_id) {
  if (pending_tasks_.erase(PendingTaskKey(triggering_context_id)) > 0) {
    NotifyPendingTaskCountChanged();
  }
}

size_t ActorKeyedService::GetPendingTasksCount() const {
  return pending_tasks_.size();
}

bool ActorKeyedService::HasPendingTask(
    const std::string& triggering_context_id) const {
  return pending_tasks_.contains(PendingTaskKey(triggering_context_id));
}

base::CallbackListSubscription
ActorKeyedService::AddPendingTaskCountChangedCallback(
    PendingTaskCountChangedCallback callback) {
  return pending_task_count_change_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription ActorKeyedService::AddPendingTaskAddedCallback(
    PendingTaskAddedCallback callback) {
  return pending_task_added_callback_list_.Add(std::move(callback));
}

void ActorKeyedService::NotifyPendingTaskCountChanged() {
  pending_task_count_change_callback_list_.Notify(GetPendingTasksCount());
}

void ActorKeyedService::RemoveExternalTriggerPendingTask() {
  external_trigger_expiry_.Stop();
  if (pending_tasks_.erase(ExternalTriggerKey()) > 0) {
    NotifyPendingTaskCountChanged();
  }
}

}  // namespace actor

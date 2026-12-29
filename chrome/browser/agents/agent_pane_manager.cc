// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_pane_manager.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_set.h"
#include "base/containers/map_util.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/notreached.h"
#include "base/numerics/clamped_math.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "chrome/browser/agents/agent_pane_host.h"
#include "chrome/browser/devtools/devtools_ui_bindings.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/pwc/privileged_web_contents.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "chrome/browser/tab_list/tab_removed_reason.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "chrome/common/chrome_features.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "extensions/browser/agent_page_data.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/manifest.h"
#include "extensions/common/mojom/view_type.mojom.h"
#include "net/base/url_util.h"
#include "ui/base/base_window.h"
#include "ui/base/page_transition_types.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace agents {

namespace {

bool IsHostedTabMode(AgentPaneMode mode) {
  return mode == AgentPaneMode::kTab || mode == AgentPaneMode::kPip;
}

BrowserWindowInterface* CreateDefaultFloatingWindow(Profile* profile,
                                                    const gfx::Rect& bounds) {
  static constexpr int kDefaultPipWidth = 400;
  static constexpr int kDefaultPipHeight = 640;
  CHECK(profile);
  BrowserWindowCreateParams params(BrowserWindowInterface::TYPE_FLOATING,
                                   profile, /*from_user_gesture=*/true);
  if (bounds.IsEmpty()) {
    params.initial_bounds = gfx::Rect(kDefaultPipWidth, kDefaultPipHeight);
  } else {
    params.initial_bounds = bounds;
    if (!bounds.origin().IsOrigin()) {
      params.initial_origin_specified =
          BrowserWindowCreateParams::ValueSpecified::kSpecified;
    }
  }
  params.can_maximize = false;
  params.can_fullscreen = false;
  params.omit_from_session_restore = true;
  params.should_trigger_session_restore = false;
  return CreateBrowserWindow(std::move(params));
}

bool IsEligibleWindowOfType(const Profile* profile,
                            const BrowserWindowInterface* window,
                            BrowserWindowInterface::Type expected_type) {
  if (!window || window->GetProfile() != profile ||
      window->GetType() != expected_type || window->IsDeleteScheduled()) {
    return false;
  }
  const TabStripModel* tab_strip = window->GetTabStripModel();
  if (!tab_strip || tab_strip->closing_all()) {
    return false;
  }
  return tab_strip->delegate() && tab_strip->delegate()->IsTabStripEditable();
}

std::optional<SessionID> GetValidSessionId(
    const BrowserWindowInterface* window) {
  if (!window) {
    return std::nullopt;
  }
  const SessionID& session_id = window->GetSessionID();
  if (!session_id.is_valid()) {
    return std::nullopt;
  }
  return session_id;
}

void PruneNavigationHistoryOnDock(content::WebContents* web_contents) {
  CHECK(web_contents);
  content::NavigationController& controller = web_contents->GetController();
  if (controller.CanPruneAllButLastCommitted()) {
    controller.PruneAllButLastCommitted();
  }
}

void CloseDevToolsForWebContents(content::WebContents* web_contents) {
  CHECK(web_contents);
  if (DevToolsUIBindings::Delegate* devtools =
          DevToolsWindow::GetInstanceForInspectedWebContents(web_contents)) {
    devtools->CloseWindow();
  }
}

GURL ResolveLiveUrl(content::WebContents* web_contents,
                    const GURL& fallback_url) {
  if (web_contents) {
    const GURL& visible_url = web_contents->GetVisibleURL();
    if (visible_url.is_valid()) {
      return visible_url;
    }
    const GURL& committed_url = web_contents->GetLastCommittedURL();
    if (committed_url.is_valid()) {
      return committed_url;
    }
  }
  return fallback_url;
}

bool IsExtensionUrlForAgent(const extensions::ExtensionId& agent_id,
                            const GURL& url) {
  return url.is_valid() && url.SchemeIs(extensions::kExtensionScheme) &&
         url.host() == agent_id;
}

// Maximum lifetime of an unconsumed user-CTA (`chat_about_tab`) authorization
// grant before it expires.
constexpr base::TimeDelta kPendingTabAuthorizationTtl = base::Seconds(30);

std::optional<url::Origin> GetEligibleHttpOrigin(tabs::TabHandle handle) {
  tabs::TabInterface* tab = handle.Get();
  if (!tab || !tab->GetContents()) {
    return std::nullopt;
  }
  content::RenderFrameHost* main_frame =
      tab->GetContents()->GetPrimaryMainFrame();
  if (!main_frame || !main_frame->GetLastCommittedURL().SchemeIsHTTPOrHTTPS() ||
      main_frame->GetLastCommittedOrigin().opaque()) {
    return std::nullopt;
  }
  return main_frame->GetLastCommittedOrigin();
}

base::flat_set<tabs::TabHandle> SnapshotActiveTargetTabs(
    const std::vector<tabs::TabHandle>& target_tabs) {
  base::flat_set<tabs::TabHandle> active_tabs;
  for (tabs::TabHandle handle : target_tabs) {
    if (tabs::TabInterface* tab = handle.Get(); tab && tab->IsActivated()) {
      active_tabs.insert(handle);
    }
  }
  return active_tabs;
}

bool HasActiveTargetTabInWindow(const std::vector<tabs::TabHandle>& target_tabs,
                                BrowserWindowInterface* window) {
  tabs::TabInterface* active_tab =
      window ? window->GetTabStripModel()->GetActiveTab() : nullptr;
  return active_tab &&
         std::ranges::contains(target_tabs, active_tab->GetHandle());
}

bool IsConversationValidForAgent(
    const Agent& agent,
    const std::optional<std::string>& conversation_id) {
  if (!conversation_id.has_value()) {
    return true;
  }
  return !conversation_id->empty() &&
         std::ranges::contains(agent.conversations, *conversation_id,
                               &Agent::Conversation::id);
}

bool IsWebContentsUrlAllowedForAgent(const Agent& agent,
                                     content::WebContents* web_contents) {
  CHECK(web_contents);
  const GURL& committed_url = web_contents->GetLastCommittedURL();
  const GURL& visible_url = web_contents->GetVisibleURL();
  if (!committed_url.is_valid()) {
    return AgentPaneManager::IsUrlAllowedForAgent(agent, visible_url);
  }
  return AgentPaneManager::IsUrlAllowedForAgent(agent, committed_url) &&
         (!visible_url.is_valid() ||
          AgentPaneManager::IsUrlAllowedForAgent(agent, visible_url));
}

// Returns true if `url` is an HTTP server on this machine and `agent_id` is an
// unpacked extension. Loading the agent unpacked is the developer opt-in for
// HTTP on localhost.
bool IsLocalDevUrl(Profile* profile,
                   const extensions::ExtensionId& agent_id,
                   const GURL& url) {
  if (!url.SchemeIs(url::kHttpScheme) || !net::IsLocalhost(url)) {
    return false;
  }
  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(profile)->enabled_extensions().GetByID(
          agent_id);
  return extension &&
         extensions::Manifest::IsUnpackedLocation(extension->location());
}

// Returns true if a new pane of `agent_id` showing `url` should be hosted in a
// `PrivilegedWebContents`, which isolates it from other extensions.
bool ShouldHostInPwc(Profile* profile,
                     const extensions::ExtensionId& agent_id,
                     const GURL& url) {
  // Extension pages don't need this, because other extensions already can't
  // script or observe them.
  return base::FeatureList::IsEnabled(features::kAgentsPwcPanes) &&
         (url.SchemeIs(url::kHttpsScheme) ||
          IsLocalDevUrl(profile, agent_id, url));
}

// Creates a `PrivilegedWebContents` locked to the origin of `url`, which must
// be allowed for `agent_id`. A fixed origin is enough: an agent's homepage only
// changes when its extension reloads, which closes its panes. Panes of
// different agents never share a renderer process.
// TODO(crbug.com/593046030): Support sign-in flows that leave this origin or
// use a popup, and add a `PwcPermissionDelegate` for permissions such as the
// microphone.
std::unique_ptr<pwc::PrivilegedWebContents> CreatePwc(
    Profile* profile,
    const extensions::ExtensionId& agent_id,
    const GURL& url,
    bool initially_hidden) {
  const url::Origin origin = url::Origin::Create(url);
  std::vector<url::Origin> insecure_localhost_allowlist;
  if (IsLocalDevUrl(profile, agent_id, url)) {
    insecure_localhost_allowlist.push_back(origin);
  }
  return pwc::PrivilegedWebContents::Create(
      pwc::PrivilegedComponent::kAgent, profile,
      std::make_unique<pwc::FixedPwcPolicyDelegate>(
          /*navigation_allowlist=*/std::vector{origin},
          /*capability_allowlist=*/std::vector<url::Origin>(),
          std::move(insecure_localhost_allowlist)),
      {.initially_hidden = initially_hidden, .isolation_key = agent_id});
}

tabs::TabInterface* InsertWebContentsAsTab(
    BrowserWindowInterface* target_window,
    std::unique_ptr<content::WebContents> web_contents,
    std::optional<int> index,
    bool active) {
  TabStripModel* target_strip = target_window->GetTabStripModel();
  const int insert_index = index.has_value()
                               ? std::clamp(*index, 0, target_strip->count())
                               : target_strip->count();
  const int add_types = active ? ADD_ACTIVE : ADD_NONE;
  const int inserted_index = target_strip->InsertWebContentsAt(
      insert_index, std::move(web_contents), add_types);
  tabs::TabInterface* new_tab = target_strip->GetTabAtIndex(inserted_index);
  CHECK(new_tab);
  return new_tab;
}

AgentPanePresentationChange MakePresentationChange(
    AgentPaneInfo pane,
    AgentPaneMode previous_mode,
    AgentPaneChangeReason reason) {
  AgentPanePresentationChange change;
  change.pane_id = pane.pane_id;
  change.agent_id = pane.agent_id;
  change.previous_mode = previous_mode;
  change.new_mode = pane.mode;
  change.reason = reason;
  change.pane = std::move(pane);
  return change;
}

}  // namespace

AgentPaneInfo::AgentPaneInfo() = default;
AgentPaneInfo::AgentPaneInfo(const AgentPaneInfo&) = default;
AgentPaneInfo& AgentPaneInfo::operator=(const AgentPaneInfo&) = default;
AgentPaneInfo::AgentPaneInfo(AgentPaneInfo&&) = default;
AgentPaneInfo& AgentPaneInfo::operator=(AgentPaneInfo&&) = default;
AgentPaneInfo::~AgentPaneInfo() = default;

AgentPanePresentationChange::AgentPanePresentationChange() = default;
AgentPanePresentationChange::AgentPanePresentationChange(
    const AgentPanePresentationChange&) = default;
AgentPanePresentationChange& AgentPanePresentationChange::operator=(
    const AgentPanePresentationChange&) = default;
AgentPanePresentationChange::AgentPanePresentationChange(
    AgentPanePresentationChange&&) = default;
AgentPanePresentationChange& AgentPanePresentationChange::operator=(
    AgentPanePresentationChange&&) = default;
AgentPanePresentationChange::~AgentPanePresentationChange() = default;

CreatePaneOptions::CreatePaneOptions() = default;
CreatePaneOptions::CreatePaneOptions(const CreatePaneOptions&) = default;
CreatePaneOptions& CreatePaneOptions::operator=(const CreatePaneOptions&) =
    default;
CreatePaneOptions::CreatePaneOptions(CreatePaneOptions&&) = default;
CreatePaneOptions& CreatePaneOptions::operator=(CreatePaneOptions&&) = default;
CreatePaneOptions::~CreatePaneOptions() = default;

CreatePaneFromTabOptions::CreatePaneFromTabOptions() = default;
CreatePaneFromTabOptions::CreatePaneFromTabOptions(
    const CreatePaneFromTabOptions&) = default;
CreatePaneFromTabOptions& CreatePaneFromTabOptions::operator=(
    const CreatePaneFromTabOptions&) = default;
CreatePaneFromTabOptions::CreatePaneFromTabOptions(
    CreatePaneFromTabOptions&&) noexcept = default;
CreatePaneFromTabOptions& CreatePaneFromTabOptions::operator=(
    CreatePaneFromTabOptions&&) noexcept = default;
CreatePaneFromTabOptions::~CreatePaneFromTabOptions() = default;

ShowAsTabOptions::ShowAsTabOptions() = default;
ShowAsTabOptions::ShowAsTabOptions(const ShowAsTabOptions&) = default;
ShowAsTabOptions& ShowAsTabOptions::operator=(const ShowAsTabOptions&) =
    default;
ShowAsTabOptions::~ShowAsTabOptions() = default;

PaneFilter::PaneFilter() = default;
PaneFilter::PaneFilter(const PaneFilter&) = default;
PaneFilter& PaneFilter::operator=(const PaneFilter&) = default;
PaneFilter::PaneFilter(PaneFilter&&) = default;
PaneFilter& PaneFilter::operator=(PaneFilter&&) = default;
PaneFilter::~PaneFilter() = default;

class AgentPaneManager::PaneWebContentsObserver
    : public content::WebContentsObserver {
 public:
  PaneWebContentsObserver(AgentPaneManager& manager,
                          std::string pane_id,
                          content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents),
        manager_(manager),
        pane_id_(std::move(pane_id)) {}
  PaneWebContentsObserver(const PaneWebContentsObserver&) = delete;
  PaneWebContentsObserver& operator=(const PaneWebContentsObserver&) = delete;
  ~PaneWebContentsObserver() override = default;

  void Reobserve(content::WebContents* web_contents) { Observe(web_contents); }

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override {
    manager_->OnPaneNavigationCommitted(pane_id_);
  }

  void WebContentsDestroyed() override {
    // Handles externally owned (`kTab` / `kPip`) `WebContents` destroyed
    // without `TabInterface::WillDetach(kDelete)` (e.g., a detached `TabModel`
    // destroyed on a cancelled cross-window drag).
    manager_->OnHostedTabClosed(pane_id_);
  }

 private:
  const raw_ref<AgentPaneManager> manager_;
  const std::string pane_id_;
};

struct AgentPaneManager::PendingTabAuthorization {
  url::Origin origin;
  base::TimeTicks granted_at;
  base::CallbackListSubscription will_detach_subscription;
};

struct AgentPaneManager::PaneEntry {
  PaneEntry() = default;
  PaneEntry(const PaneEntry&) = delete;
  PaneEntry& operator=(const PaneEntry&) = delete;
  ~PaneEntry() = default;

  uint64_t creation_seq = 0;
  std::string pane_id;
  extensions::ExtensionId agent_id;
  std::optional<std::string> conversation_id;
  GURL initial_url;
  AgentPaneMode mode = AgentPaneMode::kHidden;
  std::optional<SessionID> window_id;
  tabs::TabHandle hosted_tab;
  std::vector<tabs::TabHandle> target_tabs;

  // Set while `mode` is `kCobrowse`; cleared via `RegisterBrowserDidClose()`
  // before the window is destroyed.
  raw_ptr<BrowserWindowInterface> cobrowse_window = nullptr;
  base::CallbackListSubscription cobrowse_window_did_close_subscription;

  // Returns true while `AgentPaneManager` owns the `WebContents` (`kCobrowse`
  // or `kHidden`), and false in `kTab` and `kPip` modes, where `TabStripModel`
  // owns it.
  bool owns_web_contents() const { return owned_web_contents || owned_pwc; }

  // Gives up ownership of the `WebContents`, so that it can be inserted into a
  // tab strip.
  std::unique_ptr<content::WebContents> ReleaseToTab() {
    CHECK(owns_web_contents());
    if (owned_pwc) {
      return pwc::PrivilegedWebContents::ReleaseToTab(std::move(owned_pwc));
    }
    return std::move(owned_web_contents);
  }

  // Takes ownership of `web_contents` after removing it from a tab strip.
  void TakeFromTab(std::unique_ptr<content::WebContents> contents) {
    CHECK(!owns_web_contents());
    CHECK_EQ(contents.get(), web_contents);
    if (pwc::PrivilegedWebContents::FromWebContents(contents.get())) {
      owned_pwc = pwc::PrivilegedWebContents::TakeFromTab(std::move(contents));
    } else {
      owned_web_contents = std::move(contents);
    }
  }

  // Destroys the owned `WebContents`, if any. `web_contents` must be cleared
  // first.
  void ResetOwnedWebContents() {
    CHECK(!web_contents);
    owned_web_contents.reset();
    owned_pwc.reset();
  }

  // At most one of these is set. Declared before `web_contents`,
  // `active_task_keep_alive`, and `web_contents_observer` so that the
  // `WebContents` is destroyed last.
  std::unique_ptr<content::WebContents> owned_web_contents;
  // Owns the `WebContents` of a pane hosted in a `PrivilegedWebContents`.
  std::unique_ptr<pwc::PrivilegedWebContents> owned_pwc;
  // Raw pointer to the pane's live `WebContents`.
  raw_ptr<content::WebContents> web_contents = nullptr;
  base::ScopedClosureRunner active_task_keep_alive;
  std::unique_ptr<PaneWebContentsObserver> web_contents_observer;

  base::flat_map<tabs::TabHandle, base::CallbackListSubscription>
      bound_tab_subscriptions;
  base::flat_map<tabs::TabHandle, url::Origin> authorized_target_tabs;
  base::CallbackListSubscription hosted_tab_will_detach_subscription;
  base::CallbackListSubscription hosted_tab_did_insert_subscription;
  base::CallbackListSubscription hosted_tab_will_discard_subscription;
};

AgentPaneManager::AgentPaneManager(
    Profile* profile,
    AgentLookup agent_lookup,
    FloatingWindowFactory floating_window_factory)
    : profile_(profile),
      agent_lookup_(std::move(agent_lookup)),
      floating_window_factory_(
          floating_window_factory
              ? std::move(floating_window_factory)
              : base::BindRepeating(&CreateDefaultFloatingWindow)) {
  CHECK(profile_);
  CHECK(agent_lookup_);
  profile_observation_.Observe(profile_);
}

AgentPaneManager::~AgentPaneManager() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  profile_observation_.Reset();
  ClearAllPanes();
}

void AgentPaneManager::OnProfileWillBeDestroyed(Profile* profile) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  profile_observation_.Reset();
  ClearAllPanes();
}

void AgentPaneManager::ClearAllPanes() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  pending_tab_authorizations_.clear();
  tab_to_pane_id_.clear();
  web_contents_to_pane_id_.clear();

  base::flat_map<std::string, std::unique_ptr<PaneEntry>, std::less<>>
      local_panes = std::move(panes_);
  panes_.clear();

  for (auto& [pane_id, entry] : local_panes) {
    BrowserWindowInterface* cobrowse_window = entry->cobrowse_window;
    ClearCobrowseWindow(*entry);
    entry->bound_tab_subscriptions.clear();
    ClearHostedTab(*entry);
    entry->active_task_keep_alive.RunAndReset();
    entry->web_contents_observer.reset();
    if (entry->owns_web_contents()) {
      DetachFromHost(cobrowse_window, entry->web_contents);
      entry->web_contents = nullptr;
      entry->ResetOwnedWebContents();
    } else {
      entry->web_contents = nullptr;
    }
  }
}

base::expected<AgentPaneInfo, std::string> AgentPaneManager::CreatePane(
    const extensions::ExtensionId& agent_id,
    CreatePaneOptions options) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const Agent* agent = agent_lookup_.Run(agent_id);
  if (!agent) {
    return base::unexpected("Unknown agent.");
  }
  if (!IsUrlAllowedForAgent(*agent, options.url)) {
    return base::unexpected(
        "URL must belong to the agent's extension or declared origin.");
  }
  if (!IsConversationValidForAgent(*agent, options.conversation_id)) {
    return base::unexpected("Unknown conversation.");
  }

  BrowserWindowInterface* target_window = nullptr;
  std::vector<tabs::TabHandle> validated_target_tabs;
  switch (options.mode) {
    case AgentPaneMode::kCobrowse: {
      if (options.target_tabs.empty()) {
        return base::unexpected(
            "Creating a cobrowse pane requires at least one target tab.");
      }
      auto validated =
          ValidateTargetTabs(options.target_tabs, tabs::TabHandle::Null());
      if (!validated.has_value()) {
        return base::unexpected(std::move(validated.error()));
      }
      target_window = validated->first;
      validated_target_tabs = std::move(validated->second);
      break;
    }
    case AgentPaneMode::kTab: {
      if (!options.target_tabs.empty()) {
        return base::unexpected(
            "targetTabs cannot be specified when creating a tab pane.");
      }
      if (!IsEligibleWindow(options.window)) {
        return base::unexpected(
            "Creating a tab pane requires a valid normal browser window.");
      }
      target_window = options.window;
      break;
    }
    case AgentPaneMode::kPip: {
      if (!options.target_tabs.empty()) {
        return base::unexpected(
            "targetTabs cannot be specified when creating a pip pane.");
      }
      base::expected<BrowserWindowInterface*, std::string> floating_window =
          CreateFloatingWindow(options.pip_bounds);
      if (!floating_window.has_value()) {
        return base::unexpected(std::move(floating_window.error()));
      }
      target_window = *floating_window;
      break;
    }
    case AgentPaneMode::kHidden: {
      if (!options.target_tabs.empty()) {
        return base::unexpected(
            "targetTabs cannot be specified when creating a hidden pane.");
      }
      break;
    }
    case AgentPaneMode::kClosed:
      return base::unexpected("Cannot create a closed pane.");
  }

  auto entry = std::make_unique<PaneEntry>();
  const bool initially_hidden = !IsHostedTabMode(options.mode);
  if (ShouldHostInPwc(profile_, agent_id, options.url)) {
    entry->owned_pwc =
        CreatePwc(profile_, agent_id, options.url, initially_hidden);
    entry->web_contents = entry->owned_pwc->web_contents();
  } else {
    content::WebContents::CreateParams create_params(profile_);
    create_params.initially_hidden = initially_hidden;
    entry->owned_web_contents = content::WebContents::Create(create_params);
    entry->web_contents = entry->owned_web_contents.get();
  }
  content::WebContents* raw_web_contents = entry->web_contents;
  if (initially_hidden) {
    raw_web_contents->WasHidden();
  }
  extensions::SetViewType(raw_web_contents,
                          extensions::mojom::ViewType::kTabContents);

  content::NavigationController::LoadURLParams load_params(options.url);
  load_params.transition_type = ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
  raw_web_contents->GetController().LoadURLWithParams(load_params);

  entry->creation_seq = next_creation_seq_++;
  entry->pane_id = base::UnguessableToken::Create().ToString();
  entry->agent_id = agent_id;
  entry->conversation_id = std::move(options.conversation_id);
  entry->initial_url = options.url;
  entry->mode = options.mode;

  std::vector<AgentPanePresentationChange> displaced_changes;
  base::flat_set<BrowserWindowInterface*> affected_windows;
  const std::string pane_id = entry->pane_id;

  switch (options.mode) {
    case AgentPaneMode::kCobrowse: {
      const base::flat_set<tabs::TabHandle> gesture_active_tabs =
          options.initiated_by_user_gesture
              ? SnapshotActiveTargetTabs(validated_target_tabs)
              : base::flat_set<tabs::TabHandle>();
      DisplaceExistingBindings(validated_target_tabs, pane_id,
                               displaced_changes, affected_windows);
      entry->window_id = GetValidSessionId(target_window);
      SetCobrowseWindow(*entry, target_window);
      InstallBoundTabs(*entry, validated_target_tabs);
      MaybeAuthorizeTargetTabs(*entry, validated_target_tabs,
                               gesture_active_tabs);
      affected_windows.insert(target_window);
      break;
    }
    case AgentPaneMode::kTab: {
      tabs::TabInterface* new_tab = InsertWebContentsAsTab(
          target_window, entry->ReleaseToTab(), std::nullopt, options.active);
      entry->window_id = GetValidSessionId(target_window);
      ObserveHostedTab(*entry, new_tab);
      break;
    }
    case AgentPaneMode::kPip: {
      AttachToFloatingWindow(*entry, target_window, entry->ReleaseToTab());
      break;
    }
    case AgentPaneMode::kHidden:
      break;
    case AgentPaneMode::kClosed:
      NOTREACHED();
  }

  entry->web_contents_observer = std::make_unique<PaneWebContentsObserver>(
      *this, pane_id, raw_web_contents);
  UpdateActiveTaskKeepAlive(*entry);
  AgentPaneInfo info = BuildPaneInfo(*entry);
  web_contents_to_pane_id_.emplace(raw_web_contents, pane_id);
  panes_.emplace(pane_id, std::move(entry));

  const bool focus_target_window =
      HasActiveTargetTabInWindow(validated_target_tabs, target_window);
  for (BrowserWindowInterface* window : affected_windows) {
    SyncHost(window, focus_target_window && window == target_window
                         ? AgentPaneFocusBehavior::kFocus
                         : AgentPaneFocusBehavior::kPreserve);
  }

  for (AgentPanePresentationChange& change : displaced_changes) {
    PostPanePresentationChanged(std::move(change));
  }
  PostPaneCreated(info);
  return info;
}

base::expected<AgentPaneInfo, std::string> AgentPaneManager::CreatePaneFromTab(
    const extensions::ExtensionId& agent_id,
    tabs::TabHandle source_tab,
    CreatePaneFromTabOptions options) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const Agent* agent = agent_lookup_.Run(agent_id);
  if (!agent) {
    return base::unexpected("Unknown agent.");
  }

  tabs::TabInterface* tab = source_tab.Get();
  if (!tab) {
    return base::unexpected("Tab does not exist.");
  }
  BrowserWindowInterface* source_window = tab->GetBrowserWindowInterface();
  if (!IsEligibleWindow(source_window)) {
    return base::unexpected("Tab is not in an eligible browser window.");
  }
  TabStripModel* source_strip = source_window->GetTabStripModel();
  content::WebContents* tab_contents = tab->GetContents();
  CHECK(tab_contents);
  if (web_contents_to_pane_id_.contains(tab_contents)) {
    return base::unexpected("Tab is already managed as an agent pane.");
  }
  if (!IsWebContentsUrlAllowedForAgent(*agent, tab_contents)) {
    return base::unexpected(
        "Source tab URL must belong to the agent's extension or declared "
        "origin.");
  }
  if (!IsConversationValidForAgent(*agent, options.conversation_id)) {
    return base::unexpected("Unknown conversation.");
  }

  if (options.target_tabs.empty()) {
    return base::unexpected(
        "Creating a pane from a tab requires at least one target tab.");
  }
  auto validated = ValidateTargetTabs(options.target_tabs, source_tab);
  if (!validated.has_value()) {
    return base::unexpected(std::move(validated.error()));
  }
  BrowserWindowInterface* target_window = validated->first;
  std::vector<tabs::TabHandle> validated_target_tabs =
      std::move(validated->second);

  // Snapshot active target tabs before `DetachTabForDocking()` so detaching an
  // active `source_tab` (which synchronously activates an adjacent tab in
  // `TabStripModel`) cannot implicitly authorize a tab the user wasn't viewing.
  const base::flat_set<tabs::TabHandle> gesture_active_tabs =
      options.initiated_by_user_gesture
          ? SnapshotActiveTargetTabs(validated_target_tabs)
          : base::flat_set<tabs::TabHandle>();

  // TODO(crbug.com/593046030): With `kAgentsPwcPanes`, reload HTTPS pages into
  // a `PrivilegedWebContents`. An existing `WebContents` can't become
  // privileged.
  const GURL initial_url = ResolveLiveUrl(tab_contents, GURL());
  std::unique_ptr<content::WebContents> detached_contents =
      DetachTabForDocking(*source_strip, source_tab);

  auto entry = std::make_unique<PaneEntry>();
  entry->creation_seq = next_creation_seq_++;
  entry->pane_id = base::UnguessableToken::Create().ToString();
  entry->agent_id = agent_id;
  entry->conversation_id = std::move(options.conversation_id);
  entry->initial_url = initial_url;
  entry->mode = AgentPaneMode::kCobrowse;
  entry->window_id = GetValidSessionId(target_window);
  entry->web_contents = detached_contents.get();
  entry->TakeFromTab(std::move(detached_contents));
  entry->web_contents_observer = std::make_unique<PaneWebContentsObserver>(
      *this, entry->pane_id, entry->web_contents);

  std::vector<AgentPanePresentationChange> displaced_changes;
  base::flat_set<BrowserWindowInterface*> affected_windows;
  const std::string pane_id = entry->pane_id;
  DisplaceExistingBindings(validated_target_tabs, pane_id, displaced_changes,
                           affected_windows);
  SetCobrowseWindow(*entry, target_window);
  InstallBoundTabs(*entry, validated_target_tabs);
  MaybeAuthorizeTargetTabs(*entry, validated_target_tabs, gesture_active_tabs);
  affected_windows.insert(target_window);
  UpdateActiveTaskKeepAlive(*entry);

  AgentPaneInfo info = BuildPaneInfo(*entry);
  web_contents_to_pane_id_.emplace(entry->web_contents, pane_id);
  panes_.emplace(pane_id, std::move(entry));

  const bool focus_target_window =
      HasActiveTargetTabInWindow(validated_target_tabs, target_window);
  for (BrowserWindowInterface* window : affected_windows) {
    SyncHost(window, focus_target_window && window == target_window
                         ? AgentPaneFocusBehavior::kFocus
                         : AgentPaneFocusBehavior::kPreserve);
  }

  for (AgentPanePresentationChange& change : displaced_changes) {
    PostPanePresentationChanged(std::move(change));
  }
  PostPaneCreated(info);
  return info;
}

base::expected<AgentPaneInfo, std::string> AgentPaneManager::BindToTabs(
    const extensions::ExtensionId& agent_id,
    std::string_view pane_id,
    std::vector<tabs::TabHandle> target_tabs) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const std::string owned_pane_id(pane_id);
  auto it = panes_.find(owned_pane_id);
  if (it == panes_.end() || it->second->agent_id != agent_id) {
    return base::unexpected("Pane not found.");
  }
  PaneEntry* entry = it->second.get();

  BrowserWindowInterface* target_window = nullptr;
  std::vector<tabs::TabHandle> validated_target_tabs;
  if (!target_tabs.empty() || IsHostedTabMode(entry->mode)) {
    const Agent* agent = agent_lookup_.Run(agent_id);
    if (!agent ||
        !IsWebContentsUrlAllowedForAgent(*agent, entry->web_contents)) {
      return base::unexpected(
          "Pane URL must belong to the agent's extension or declared origin.");
    }
  }
  if (!target_tabs.empty()) {
    auto validated = ValidateTargetTabs(target_tabs, entry->hosted_tab);
    if (!validated.has_value()) {
      return base::unexpected(std::move(validated.error()));
    }
    target_window = validated->first;
    validated_target_tabs = std::move(validated->second);
  }

  const AgentPaneMode previous_mode = entry->mode;
  const AgentPaneMode new_mode = validated_target_tabs.empty()
                                     ? AgentPaneMode::kHidden
                                     : AgentPaneMode::kCobrowse;
  const std::optional<SessionID> new_window_id =
      GetValidSessionId(target_window);

  // Skip binding mutation and presentation events when mode, window, and bound
  // tabs are unchanged, while still consuming pending CTA grants and
  // re-surfacing/focusing an active cobrowse pane (matching `ShowAsTab()` and
  // `ShowAsPip()`).
  if (previous_mode == new_mode &&
      entry->target_tabs == validated_target_tabs &&
      entry->window_id == new_window_id) {
    if (!validated_target_tabs.empty()) {
      MaybeAuthorizeTargetTabs(*entry, validated_target_tabs, {});
      AgentPaneInfo info = BuildPaneInfo(*entry);
      if (HasActiveTargetTabInWindow(validated_target_tabs, target_window)) {
        SyncHost(target_window, AgentPaneFocusBehavior::kFocus);
      }
      return info;
    }
    return BuildPaneInfo(*entry);
  }

  BrowserWindowInterface* old_window = entry->cobrowse_window;
  AgentPaneHost* target_host =
      target_window ? AgentPaneHost::From(target_window) : nullptr;
  const bool already_displayed_on_active_tab =
      previous_mode == AgentPaneMode::kCobrowse &&
      old_window == target_window &&
      HasActiveTargetTabInWindow(entry->target_tabs, target_window) &&
      target_host && target_host->IsDisplayingPane(owned_pane_id);
  base::flat_set<BrowserWindowInterface*> affected_windows;
  if (old_window) {
    affected_windows.insert(old_window);
  }

  base::flat_map<tabs::TabHandle, url::Origin> previous_authorized;
  if (IsHostedTabMode(previous_mode)) {
    base::expected<BrowserWindowInterface*, std::string> hosted_window =
        ValidateHostedTabWindow(*entry);
    if (!hosted_window.has_value()) {
      return base::unexpected(std::move(hosted_window.error()));
    }
    const tabs::TabHandle hosted_handle = entry->hosted_tab;
    // Clear subscriptions before detaching so `OnHostedTabWillDetach` does not
    // treat this intentional dock as a user-initiated tab closure.
    ClearHostedTab(*entry);
    entry->TakeFromTab(DetachTabForDocking(
        *(*hosted_window)->GetTabStripModel(), hosted_handle));
    entry->mode = AgentPaneMode::kHidden;
    entry->window_id.reset();
  } else if (previous_mode == AgentPaneMode::kCobrowse) {
    previous_authorized = std::move(entry->authorized_target_tabs);
    if (new_mode != AgentPaneMode::kCobrowse || old_window != target_window) {
      LeaveCobrowse(*entry);
    } else {
      ClearBoundTabs(*entry);
    }
  }

  std::vector<AgentPanePresentationChange> displaced_changes;
  if (!validated_target_tabs.empty()) {
    DisplaceExistingBindings(validated_target_tabs, owned_pane_id,
                             displaced_changes, affected_windows);
    entry->mode = AgentPaneMode::kCobrowse;
    entry->window_id = new_window_id;
    SetCobrowseWindow(*entry, target_window);
    InstallBoundTabs(*entry, validated_target_tabs);
    for (tabs::TabHandle handle : validated_target_tabs) {
      if (auto auth_it = previous_authorized.find(handle);
          auth_it != previous_authorized.end()) {
        entry->authorized_target_tabs.emplace(handle, auth_it->second);
      }
    }
    MaybeAuthorizeTargetTabs(*entry, validated_target_tabs, {});
    affected_windows.insert(target_window);
  }

  AgentPaneInfo info = BuildPaneInfo(*entry);
  AgentPanePresentationChange change =
      MakePresentationChange(info, previous_mode, AgentPaneChangeReason::kApi);

  const bool focus_target_window =
      !already_displayed_on_active_tab &&
      HasActiveTargetTabInWindow(validated_target_tabs, target_window);
  for (BrowserWindowInterface* window : affected_windows) {
    SyncHost(window, focus_target_window && window == target_window
                         ? AgentPaneFocusBehavior::kFocus
                         : AgentPaneFocusBehavior::kPreserve);
  }

  for (AgentPanePresentationChange& displaced : displaced_changes) {
    PostPanePresentationChanged(std::move(displaced));
  }
  PostPanePresentationChanged(std::move(change));
  return info;
}

base::expected<AgentPaneInfo, std::string> AgentPaneManager::ShowAsTab(
    const extensions::ExtensionId& agent_id,
    std::string_view pane_id,
    ShowAsTabOptions options) {
  return ShowAsTabInternal(agent_id, pane_id, std::move(options),
                           AgentPaneChangeReason::kApi);
}

base::expected<AgentPaneInfo, std::string>
AgentPaneManager::ShowAsTabFromUserAction(
    const extensions::ExtensionId& agent_id,
    std::string_view pane_id,
    ShowAsTabOptions options) {
  return ShowAsTabInternal(agent_id, pane_id, std::move(options),
                           AgentPaneChangeReason::kUserAction);
}

base::expected<AgentPaneInfo, std::string> AgentPaneManager::ShowAsTabInternal(
    const extensions::ExtensionId& agent_id,
    std::string_view pane_id,
    ShowAsTabOptions options,
    AgentPaneChangeReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const std::string owned_pane_id(pane_id);
  auto it = panes_.find(owned_pane_id);
  if (it == panes_.end() || it->second->agent_id != agent_id) {
    return base::unexpected("Pane not found.");
  }
  PaneEntry* entry = it->second.get();
  const Agent* agent = agent_lookup_.Run(agent_id);
  if (!agent || !IsWebContentsUrlAllowedForAgent(*agent, entry->web_contents)) {
    return base::unexpected(
        "Pane URL must belong to the agent's extension or declared origin.");
  }

  BrowserWindowInterface* target_window = options.window;
  if (!target_window) {
    if (entry->mode == AgentPaneMode::kTab) {
      if (tabs::TabInterface* hosted = entry->hosted_tab.Get()) {
        target_window = hosted->GetBrowserWindowInterface();
      }
    } else if (entry->mode == AgentPaneMode::kCobrowse) {
      target_window = entry->cobrowse_window;
    }
  }
  if (!IsEligibleWindow(target_window)) {
    return base::unexpected(
        "A valid normal browser window is required to show a pane as a tab.");
  }

  if (entry->mode == AgentPaneMode::kTab) {
    return UpdateOrMoveHostedTab(*entry, target_window, options, reason);
  }

  // Promote from `kPip`, `kCobrowse`, or `kHidden` to `kTab`. Moving across
  // `TYPE_FLOATING` -> `TYPE_NORMAL` must transfer the `WebContents` (not
  // `TabModel`) so `TabFeatures` re-initialize for a normal browser window.
  const AgentPaneMode previous_mode = entry->mode;
  if (previous_mode == AgentPaneMode::kPip) {
    base::expected<BrowserWindowInterface*, std::string> hosted_window =
        ValidateHostedTabWindow(*entry);
    if (!hosted_window.has_value()) {
      return base::unexpected(std::move(hosted_window.error()));
    }
  }
  BrowserWindowInterface* old_window = entry->cobrowse_window;
  std::unique_ptr<content::WebContents> web_contents =
      TakeWebContentsForTransfer(*entry);

  tabs::TabInterface* new_tab = InsertWebContentsAsTab(
      target_window, std::move(web_contents), options.index, options.active);
  CHECK_EQ(new_tab->GetContents(), entry->web_contents);

  entry->mode = AgentPaneMode::kTab;
  entry->window_id = GetValidSessionId(target_window);
  ObserveHostedTab(*entry, new_tab);

  SyncHost(old_window);

  AgentPaneInfo info = BuildPaneInfo(*entry);
  PostPanePresentationChanged(
      MakePresentationChange(info, previous_mode, reason));
  return info;
}

base::expected<AgentPaneInfo, std::string> AgentPaneManager::ShowAsPip(
    const extensions::ExtensionId& agent_id,
    std::string_view pane_id,
    ShowAsPipOptions options) {
  return ShowAsPipInternal(agent_id, pane_id, options,
                           AgentPaneChangeReason::kApi);
}

base::expected<AgentPaneInfo, std::string>
AgentPaneManager::ShowAsPipFromUserAction(
    const extensions::ExtensionId& agent_id,
    std::string_view pane_id) {
  return ShowAsPipInternal(agent_id, pane_id, ShowAsPipOptions(),
                           AgentPaneChangeReason::kUserAction);
}

base::expected<AgentPaneInfo, std::string> AgentPaneManager::ShowAsPipInternal(
    const extensions::ExtensionId& agent_id,
    std::string_view pane_id,
    ShowAsPipOptions options,
    AgentPaneChangeReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = panes_.find(pane_id);
  if (it == panes_.end() || it->second->agent_id != agent_id) {
    return base::unexpected("Pane not found.");
  }
  PaneEntry* entry = it->second.get();
  const Agent* agent = agent_lookup_.Run(agent_id);
  if (!agent || !IsWebContentsUrlAllowedForAgent(*agent, entry->web_contents)) {
    return base::unexpected(
        "Pane URL must belong to the agent's extension or declared origin.");
  }

  const AgentPaneMode previous_mode = entry->mode;
  if (previous_mode == AgentPaneMode::kPip) {
    return UpdateFloatingWindow(*entry, options);
  }

  // Validate `kTab` source before creating a new floating window.
  if (previous_mode == AgentPaneMode::kTab) {
    base::expected<BrowserWindowInterface*, std::string> hosted_window =
        ValidateHostedTabWindow(*entry);
    if (!hosted_window.has_value()) {
      return base::unexpected(std::move(hosted_window.error()));
    }
  } else {
    CHECK(entry->owns_web_contents());
  }

  base::expected<BrowserWindowInterface*, std::string> floating_window =
      CreateFloatingWindow(options.bounds);
  if (!floating_window.has_value()) {
    return base::unexpected(std::move(floating_window.error()));
  }

  // Transfer `WebContents` (not `TabModel`) when moving `TYPE_NORMAL` ->
  // `TYPE_FLOATING` so `TabFeatures` initialize cleanly for the floating
  // window type. Finish attaching `entry` and snapshot `info` before calling
  // `SyncHost(old_window)` (so `entry` is never half-transferred or referenced
  // across a host callback), and defer `Show()` until after `SyncHost()` so
  // closing the side panel restores focus in `old_window` before the floating
  // window takes activation.
  BrowserWindowInterface* old_window = entry->cobrowse_window;
  std::unique_ptr<content::WebContents> web_contents =
      TakeWebContentsForTransfer(*entry);
  AttachToFloatingWindow(*entry, *floating_window, std::move(web_contents),
                         /*show_window=*/false);
  AgentPaneInfo info = BuildPaneInfo(*entry);

  SyncHost(old_window);
  if (ui::BaseWindow* base_window = (*floating_window)->GetWindow()) {
    base_window->Show();
  }

  PostPanePresentationChanged(
      MakePresentationChange(info, previous_mode, reason));
  return info;
}

base::expected<AgentPaneInfo, std::string>
AgentPaneManager::UpdateFloatingWindow(const PaneEntry& entry,
                                       const ShowAsPipOptions& options) const {
  base::expected<BrowserWindowInterface*, std::string> current_window =
      ValidateHostedTabWindow(entry);
  if (!current_window.has_value()) {
    return base::unexpected(std::move(current_window.error()));
  }
  if (ui::BaseWindow* base_window = (*current_window)->GetWindow()) {
    if (!options.bounds.IsEmpty()) {
      const gfx::Rect current_bounds = base_window->GetBounds();
      gfx::Rect target_bounds = options.bounds;
      const bool origin_specified = !target_bounds.origin().IsOrigin();
      if (!origin_specified) {
        target_bounds.set_origin(current_bounds.origin());
      }

      // `options.bounds.size()` specifies inner content size (matching
      // `CreateDefaultFloatingWindow()` / `PictureInPictureBrowserFrameView`).
      // Add the window's live frame/top-bar chrome margin to compute outer
      // bounds for `BaseWindow::SetBounds()`.
      const gfx::Size content_size =
          entry.web_contents->GetContainerBounds().size();
      if (!content_size.IsEmpty() && !current_bounds.IsEmpty()) {
        const int frame_width =
            std::max(0, current_bounds.width() - content_size.width());
        const int frame_height =
            std::max(0, current_bounds.height() - content_size.height());
        target_bounds.set_size(gfx::Size(
            int{base::ClampAdd(target_bounds.width(), frame_width)},
            int{base::ClampAdd(target_bounds.height(), frame_height)}));
      }

      if (display::Screen* screen = display::Screen::Get()) {
        const display::Display display =
            origin_specified
                ? screen->GetDisplayMatching(target_bounds)
                : (base_window->GetNativeWindow()
                       ? screen->GetDisplayNearestWindow(
                             base_window->GetNativeWindow())
                       : screen->GetDisplayMatching(current_bounds));
        const gfx::Rect work_area = display.work_area();
        if (!work_area.IsEmpty()) {
          target_bounds.AdjustToFit(work_area);
        }
      }
      base_window->SetBounds(target_bounds);
    }
    base_window->Show();
  }
  return BuildPaneInfo(entry);
}

base::expected<AgentPaneInfo, std::string>
AgentPaneManager::SetPaneConversation(
    const extensions::ExtensionId& agent_id,
    std::string_view pane_id,
    std::optional<std::string> conversation_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = panes_.find(pane_id);
  if (it == panes_.end() || it->second->agent_id != agent_id) {
    return base::unexpected("Pane not found.");
  }
  const Agent* agent = agent_lookup_.Run(agent_id);
  if (!agent) {
    return base::unexpected("Unknown agent.");
  }
  if (!IsConversationValidForAgent(*agent, conversation_id)) {
    return base::unexpected("Unknown conversation.");
  }

  PaneEntry& entry = *it->second;
  if (entry.conversation_id == conversation_id) {
    return BuildPaneInfo(entry);
  }

  entry.conversation_id = std::move(conversation_id);
  UpdateActiveTaskKeepAlive(entry);
  SyncHost(entry.cobrowse_window);

  AgentPaneInfo info = BuildPaneInfo(entry);
  PostPaneConversationChanged(info);
  return info;
}

void AgentPaneManager::PruneStaleConversations(
    const extensions::ExtensionId& agent_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const Agent* agent = agent_lookup_.Run(agent_id);
  std::vector<PaneEntry*> stale_entries;
  for (const auto& [pane_id, entry] : panes_) {
    if (entry->agent_id != agent_id || !entry->conversation_id) {
      continue;
    }
    if (agent && IsConversationValidForAgent(*agent, entry->conversation_id)) {
      continue;
    }
    stale_entries.push_back(entry.get());
  }
  if (stale_entries.empty()) {
    return;
  }

  std::ranges::sort(stale_entries, {}, &PaneEntry::creation_seq);
  base::flat_set<BrowserWindowInterface*> affected_windows;
  std::vector<AgentPaneInfo> updated_panes;
  updated_panes.reserve(stale_entries.size());
  for (PaneEntry* entry : stale_entries) {
    entry->conversation_id.reset();
    UpdateActiveTaskKeepAlive(*entry);
    if (entry->cobrowse_window) {
      affected_windows.insert(entry->cobrowse_window);
    }
    updated_panes.push_back(BuildPaneInfo(*entry));
  }

  for (BrowserWindowInterface* window : affected_windows) {
    SyncHost(window);
  }
  for (AgentPaneInfo& info : updated_panes) {
    PostPaneConversationChanged(std::move(info));
  }
}

base::expected<void, std::string> AgentPaneManager::ClosePane(
    const extensions::ExtensionId& agent_id,
    std::string_view pane_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = panes_.find(pane_id);
  if (it == panes_.end() || it->second->agent_id != agent_id) {
    return base::unexpected("Pane not found.");
  }
  ClosePaneInternal(pane_id, AgentPaneChangeReason::kApi,
                    /*close_hosted_tab=*/true);
  return base::ok();
}

bool AgentPaneManager::ClosePaneFromUserAction(std::string_view pane_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return ClosePaneInternal(pane_id, AgentPaneChangeReason::kUserAction,
                           /*close_hosted_tab=*/true);
}

std::vector<AgentPaneInfo> AgentPaneManager::GetPanes(
    const PaneFilter& filter) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<const PaneEntry*> matching;
  matching.reserve(panes_.size());
  for (const auto& [id, entry] : panes_) {
    if (filter.agent_id && entry->agent_id != *filter.agent_id) {
      continue;
    }
    if (filter.mode && entry->mode != *filter.mode) {
      continue;
    }
    if (filter.conversation_id &&
        entry->conversation_id != *filter.conversation_id) {
      continue;
    }
    if (filter.window_id && entry->window_id != *filter.window_id) {
      continue;
    }
    if (filter.target_tab != tabs::TabHandle::Null() &&
        !std::ranges::contains(entry->target_tabs, filter.target_tab)) {
      continue;
    }
    matching.push_back(entry.get());
  }
  std::ranges::sort(matching, {}, &PaneEntry::creation_seq);

  std::vector<AgentPaneInfo> result;
  result.reserve(matching.size());
  for (const PaneEntry* entry : matching) {
    result.push_back(BuildPaneInfo(*entry));
  }
  return result;
}

std::optional<AgentPaneInfo> AgentPaneManager::GetPane(
    std::string_view pane_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = panes_.find(pane_id);
  if (it == panes_.end()) {
    return std::nullopt;
  }
  return BuildPaneInfo(*it->second);
}

std::optional<AgentPaneInfo> AgentPaneManager::GetPaneForWebContents(
    const content::WebContents* web_contents) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!web_contents) {
    return std::nullopt;
  }
  const std::string* pane_id =
      base::FindOrNull(web_contents_to_pane_id_, web_contents);
  if (!pane_id) {
    return std::nullopt;
  }
  return GetPane(*pane_id);
}

std::optional<AgentPaneInfo> AgentPaneManager::GetBoundPaneForTab(
    tabs::TabHandle tab) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (tab == tabs::TabHandle::Null()) {
    return std::nullopt;
  }
  const std::string* pane_id = base::FindOrNull(tab_to_pane_id_, tab);
  if (!pane_id) {
    return std::nullopt;
  }
  return GetPane(*pane_id);
}

void AgentPaneManager::GrantPendingTabAuthorization(
    const extensions::ExtensionId& agent_id,
    tabs::TabHandle tab) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const base::TimeTicks now = base::TimeTicks::Now();
  PruneExpiredPendingTabAuthorizations(now);
  if (tab == tabs::TabHandle::Null()) {
    return;
  }
  tabs::TabInterface* tab_interface = tab.Get();
  if (!tab_interface) {
    return;
  }
  std::optional<url::Origin> origin = GetEligibleHttpOrigin(tab);
  if (!origin) {
    return;
  }
  PendingTabAuthorizationKey key(agent_id, tab);
  auto pending = std::make_unique<PendingTabAuthorization>();
  pending->origin = std::move(*origin);
  pending->granted_at = now;
  pending->will_detach_subscription = tab_interface->RegisterWillDetach(
      base::BindRepeating(&AgentPaneManager::OnPendingAuthorizedTabWillDetach,
                          base::Unretained(this), key));
  pending_tab_authorizations_.insert_or_assign(std::move(key),
                                               std::move(pending));
}

bool AgentPaneManager::IsTabImplicitlyAuthorized(
    const extensions::ExtensionId& agent_id,
    tabs::TabHandle tab) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (tab == tabs::TabHandle::Null()) {
    return false;
  }
  const std::string* pane_id = base::FindOrNull(tab_to_pane_id_, tab);
  if (!pane_id) {
    return false;
  }
  auto pane_it = panes_.find(*pane_id);
  if (pane_it == panes_.end()) {
    return false;
  }
  const PaneEntry& entry = *pane_it->second;
  if (entry.agent_id != agent_id || entry.mode != AgentPaneMode::kCobrowse) {
    return false;
  }
  const url::Origin* authorized_origin =
      base::FindOrNull(entry.authorized_target_tabs, tab);
  if (!authorized_origin) {
    return false;
  }
  std::optional<url::Origin> current_origin = GetEligibleHttpOrigin(tab);
  return current_origin.has_value() && *current_origin == *authorized_origin;
}

std::optional<std::string> AgentPaneManager::GetUserAuthorizedCobrowsePaneId(
    const extensions::ExtensionId& agent_id,
    tabs::TabHandle tab) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (tab == tabs::TabHandle::Null()) {
    return std::nullopt;
  }
  const std::string* pane_id = base::FindOrNull(tab_to_pane_id_, tab);
  if (!pane_id) {
    return std::nullopt;
  }
  auto pane_it = panes_.find(*pane_id);
  if (pane_it == panes_.end()) {
    return std::nullopt;
  }
  const PaneEntry& entry = *pane_it->second;
  if (entry.agent_id != agent_id || entry.mode != AgentPaneMode::kCobrowse ||
      !entry.authorized_target_tabs.contains(tab)) {
    return std::nullopt;
  }
  return entry.pane_id;
}

content::WebContents* AgentPaneManager::GetWebContents(
    std::string_view pane_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = panes_.find(pane_id);
  if (it == panes_.end()) {
    return nullptr;
  }
  return it->second->web_contents;
}

void AgentPaneManager::RemovePanesForAgent(
    const extensions::ExtensionId& agent_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::EraseIf(pending_tab_authorizations_,
                [&](const auto& item) { return item.first.first == agent_id; });
  std::vector<std::pair<std::string, bool>> panes_to_remove;
  for (const auto& [id, entry] : panes_) {
    if (entry->agent_id == agent_id) {
      // Preserve user-facing web tabs (e.g., an adopted `https://claude.ai`
      // full-screen tab) on extension reload/unload by untracking them rather
      // than closing them. Owned panes and extension-URL tabs are closed, and
      // so are `PrivilegedWebContents` (see `ClosePaneInternal()`).
      const bool close_hosted_tab =
          entry->mode != AgentPaneMode::kTab ||
          IsExtensionUrlForAgent(agent_id, ResolveLiveUrl(entry->web_contents,
                                                          entry->initial_url));
      panes_to_remove.emplace_back(id, close_hosted_tab);
    }
  }
  for (const auto& [pane_id, close_hosted_tab] : panes_to_remove) {
    ClosePaneInternal(pane_id, AgentPaneChangeReason::kApi, close_hosted_tab);
  }
}

void AgentPaneManager::AddObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.AddObserver(observer);
}

void AgentPaneManager::RemoveObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.RemoveObserver(observer);
}

void AgentPaneManager::SyncActiveTaskProtection() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (auto& [pane_id, entry] : panes_) {
    UpdateActiveTaskKeepAlive(*entry);
  }
}

// static
bool AgentPaneManager::IsUrlAllowedForAgent(const Agent& agent,
                                            const GURL& url) {
  if (!url.is_valid()) {
    return false;
  }
  if (IsExtensionUrlForAgent(agent.extension_id, url)) {
    return true;
  }
  if (url.SchemeIsHTTPOrHTTPS() && agent.website_url.is_valid() &&
      agent.website_url.SchemeIsHTTPOrHTTPS() &&
      url::IsSameOriginWith(url, agent.website_url)) {
    return true;
  }
  return false;
}

base::expected<std::pair<BrowserWindowInterface*, std::vector<tabs::TabHandle>>,
               std::string>
AgentPaneManager::ValidateTargetTabs(
    const std::vector<tabs::TabHandle>& target_tabs,
    tabs::TabHandle excluded_tab) const {
  BrowserWindowInterface* common_window = nullptr;
  base::flat_set<tabs::TabHandle> seen;
  std::vector<tabs::TabHandle> deduplicated;
  deduplicated.reserve(target_tabs.size());

  for (tabs::TabHandle handle : target_tabs) {
    if (handle == tabs::TabHandle::Null()) {
      return base::unexpected("Invalid target tab handle.");
    }
    if (excluded_tab != tabs::TabHandle::Null() && handle == excluded_tab) {
      return base::unexpected("Cannot bind a pane to itself.");
    }
    tabs::TabInterface* tab = handle.Get();
    if (!tab) {
      return base::unexpected("Target tab does not exist.");
    }
    BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
    if (!IsEligibleWindow(window)) {
      return base::unexpected(
          "Target tab is not in an eligible browser window.");
    }
    if (!common_window) {
      common_window = window;
    } else if (common_window != window) {
      return base::unexpected(
          "All target tabs must belong to the same browser window.");
    }
    if (seen.insert(handle).second) {
      deduplicated.push_back(handle);
    }
  }

  return std::make_pair(common_window, std::move(deduplicated));
}

bool AgentPaneManager::IsEligibleWindow(
    const BrowserWindowInterface* window) const {
  return IsEligibleWindowOfType(profile_, window,
                                BrowserWindowInterface::TYPE_NORMAL);
}

base::expected<BrowserWindowInterface*, std::string>
AgentPaneManager::ValidateHostedTabWindow(const PaneEntry& entry) const {
  tabs::TabInterface* hosted_tab = entry.hosted_tab.Get();
  if (!hosted_tab) {
    return base::unexpected("Hosted tab is no longer available.");
  }
  BrowserWindowInterface* hosted_window =
      hosted_tab->GetBrowserWindowInterface();
  const BrowserWindowInterface::Type expected_type =
      entry.mode == AgentPaneMode::kPip ? BrowserWindowInterface::TYPE_FLOATING
                                        : BrowserWindowInterface::TYPE_NORMAL;
  if (!IsEligibleWindowOfType(profile_, hosted_window, expected_type)) {
    return base::unexpected(
        "Hosted tab is not in an eligible browser window.");
  }
  return hosted_window;
}

base::expected<BrowserWindowInterface*, std::string>
AgentPaneManager::CreateFloatingWindow(const gfx::Rect& bounds) {
  BrowserWindowInterface* window =
      floating_window_factory_.Run(profile_, bounds);
  if (!IsEligibleWindowOfType(profile_, window,
                              BrowserWindowInterface::TYPE_FLOATING)) {
    return base::unexpected("Failed to create a floating browser window.");
  }
  return window;
}

void AgentPaneManager::AttachToFloatingWindow(
    PaneEntry& entry,
    BrowserWindowInterface* window,
    std::unique_ptr<content::WebContents> web_contents,
    bool show_window) {
  tabs::TabInterface* new_tab = InsertWebContentsAsTab(
      window, std::move(web_contents), std::nullopt, /*active=*/true);
  CHECK_EQ(new_tab->GetContents(), entry.web_contents);
  if (show_window) {
    if (ui::BaseWindow* base_window = window->GetWindow()) {
      base_window->Show();
    }
  }
  entry.mode = AgentPaneMode::kPip;
  entry.window_id = GetValidSessionId(window);
  ObserveHostedTab(entry, new_tab);
}

std::unique_ptr<content::WebContents>
AgentPaneManager::TakeWebContentsForTransfer(PaneEntry& entry) {
  if (IsHostedTabMode(entry.mode)) {
    tabs::TabInterface* hosted = entry.hosted_tab.Get();
    CHECK(hosted);
    TabStripModel* source_strip =
        hosted->GetBrowserWindowInterface()->GetTabStripModel();
    const tabs::TabHandle hosted_handle = entry.hosted_tab;
    ClearHostedTab(entry);
    std::unique_ptr<content::WebContents> web_contents =
        source_strip->DetachWebContentsForInsertion(hosted_handle);
    CHECK(web_contents);
    CHECK_EQ(web_contents.get(), entry.web_contents);
    return web_contents;
  }
  if (entry.mode == AgentPaneMode::kCobrowse) {
    LeaveCobrowse(entry);
  }
  return entry.ReleaseToTab();
}

void AgentPaneManager::SetCobrowseWindow(PaneEntry& entry,
                                         BrowserWindowInterface* window) {
  CHECK(window);
  if (entry.cobrowse_window == window) {
    return;
  }
  entry.cobrowse_window = window;
  entry.cobrowse_window_did_close_subscription =
      window->RegisterBrowserDidClose(
          base::BindRepeating(&AgentPaneManager::OnCobrowseWindowDidClose,
                              base::Unretained(this), entry.pane_id));
}

void AgentPaneManager::ClearCobrowseWindow(PaneEntry& entry) {
  entry.cobrowse_window_did_close_subscription = {};
  entry.cobrowse_window = nullptr;
}

void AgentPaneManager::OnCobrowseWindowDidClose(
    const std::string& pane_id,
    BrowserWindowInterface* browser) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = panes_.find(pane_id);
  CHECK(it != panes_.end());
  PaneEntry& entry = *it->second;
  CHECK_EQ(entry.cobrowse_window, browser);

  const AgentPaneMode previous_mode = entry.mode;
  LeaveCobrowse(entry);

  PostPanePresentationChanged(MakePresentationChange(
      BuildPaneInfo(entry), previous_mode, AgentPaneChangeReason::kUserAction));
}

void AgentPaneManager::DetachFromHost(BrowserWindowInterface* window,
                                      content::WebContents* web_contents) {
  CHECK(web_contents);
  if (!window) {
    return;
  }
  if (AgentPaneHost* host = AgentPaneHost::From(window)) {
    host->DetachPaneWebContents(web_contents);
  }
}

void AgentPaneManager::SyncHost(BrowserWindowInterface* window,
                                AgentPaneFocusBehavior focus_behavior) {
  if (!window) {
    return;
  }
  if (AgentPaneHost* host = AgentPaneHost::From(window)) {
    host->SyncSidePanelToActiveTab(focus_behavior);
  }
}

void AgentPaneManager::PostPaneCreated(AgentPaneInfo info) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&AgentPaneManager::NotifyPaneCreated,
                     weak_ptr_factory_.GetWeakPtr(), std::move(info)));
}

void AgentPaneManager::PostPanePresentationChanged(
    AgentPanePresentationChange change) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&AgentPaneManager::NotifyPanePresentationChanged,
                     weak_ptr_factory_.GetWeakPtr(), std::move(change)));
}

void AgentPaneManager::PostPaneConversationChanged(AgentPaneInfo info) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&AgentPaneManager::NotifyPaneConversationChanged,
                     weak_ptr_factory_.GetWeakPtr(), std::move(info)));
}

void AgentPaneManager::NotifyPaneCreated(AgentPaneInfo info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.Notify(&Observer::OnPaneCreated, info);
}

void AgentPaneManager::NotifyPanePresentationChanged(
    AgentPanePresentationChange change) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.Notify(&Observer::OnPanePresentationChanged, change);
}

void AgentPaneManager::NotifyPaneConversationChanged(AgentPaneInfo info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.Notify(&Observer::OnPaneConversationChanged, info);
}

std::unique_ptr<content::WebContents> AgentPaneManager::DetachTabForDocking(
    TabStripModel& source_strip,
    tabs::TabHandle tab) {
  std::unique_ptr<content::WebContents> detached_contents =
      source_strip.DetachWebContentsForInsertion(
          tab, TabRemovedReason::kInsertedIntoSidePanel);
  CHECK(detached_contents);
  CloseDevToolsForWebContents(detached_contents.get());
  PruneNavigationHistoryOnDock(detached_contents.get());
  extensions::SetViewType(detached_contents.get(),
                          extensions::mojom::ViewType::kTabContents);
  // Mirror `CreatePane()`: start hidden after detaching and let `SyncHost()`
  // call `WasShown()` if docked to an active target tab.
  detached_contents->WasHidden();
  return detached_contents;
}

void AgentPaneManager::LeaveCobrowse(PaneEntry& entry) {
  BrowserWindowInterface* old_window = entry.cobrowse_window;
  ClearBoundTabs(entry);
  ClearCobrowseWindow(entry);
  entry.mode = AgentPaneMode::kHidden;
  entry.window_id.reset();
  DetachFromHost(old_window, entry.web_contents);
  if (entry.web_contents) {
    entry.web_contents->WasHidden();
  }
}

base::expected<AgentPaneInfo, std::string>
AgentPaneManager::UpdateOrMoveHostedTab(PaneEntry& entry,
                                        BrowserWindowInterface* target_window,
                                        const ShowAsTabOptions& options,
                                        AgentPaneChangeReason reason) {
  tabs::TabInterface* hosted = entry.hosted_tab.Get();
  if (!hosted) {
    return base::unexpected("Hosted tab is no longer available.");
  }
  BrowserWindowInterface* current_window = hosted->GetBrowserWindowInterface();
  if (!IsEligibleWindow(current_window)) {
    return base::unexpected("Hosted tab is not in an eligible browser window.");
  }
  TabStripModel* current_strip = current_window->GetTabStripModel();
  const int current_index = current_strip->GetIndexOfTab(hosted);
  CHECK_NE(current_index, TabStripModel::kNoTab);

  if (current_window == target_window) {
    if (options.index.has_value()) {
      const int target_index =
          std::clamp(*options.index, 0, current_strip->count() - 1);
      current_strip->MoveWebContentsAt(current_index, target_index,
                                       options.active);
    }
    if (options.active && current_strip->GetActiveTab() != hosted) {
      current_strip->ActivateTab(hosted->GetHandle());
    }
    return BuildPaneInfo(entry);
  }

  // Move the tab to `target_window`.
  const std::optional<SessionID> previous_window_id = entry.window_id;
  const tabs::TabHandle hosted_handle = entry.hosted_tab;
  ClearHostedTab(entry);
  std::unique_ptr<tabs::TabModel> detached_tab =
      current_strip->DetachTabForInsertion(hosted_handle);

  TabStripModel* target_strip = target_window->GetTabStripModel();
  const int insert_index =
      options.index.has_value()
          ? std::clamp(*options.index, 0, target_strip->count())
          : target_strip->count();
  const int add_types = options.active ? ADD_ACTIVE : ADD_NONE;
  const int inserted_index = target_strip->InsertDetachedTabAt(
      insert_index, std::move(detached_tab), add_types);
  tabs::TabInterface* moved_tab = target_strip->GetTabAtIndex(inserted_index);
  CHECK(moved_tab);

  entry.window_id = GetValidSessionId(target_window);
  ObserveHostedTab(entry, moved_tab);

  AgentPaneInfo info = BuildPaneInfo(entry);
  if (entry.window_id != previous_window_id) {
    PostPanePresentationChanged(
        MakePresentationChange(info, AgentPaneMode::kTab, reason));
  }
  return info;
}

AgentPaneInfo AgentPaneManager::BuildPaneInfo(const PaneEntry& entry) const {
  AgentPaneInfo info;
  info.pane_id = entry.pane_id;
  info.agent_id = entry.agent_id;
  info.conversation_id = entry.conversation_id;
  info.url = ResolveLiveUrl(entry.web_contents, entry.initial_url);
  info.mode = entry.mode;
  info.window_id = entry.window_id;
  info.tab = entry.mode == AgentPaneMode::kTab ? entry.hosted_tab
                                               : tabs::TabHandle::Null();
  info.target_tabs = entry.target_tabs;
  return info;
}

AgentPaneInfo AgentPaneManager::BuildClosedPaneInfo(const PaneEntry& entry,
                                                    const GURL& url) const {
  AgentPaneInfo info;
  info.pane_id = entry.pane_id;
  info.agent_id = entry.agent_id;
  info.conversation_id = entry.conversation_id;
  info.url = url;
  info.mode = AgentPaneMode::kClosed;
  return info;
}

void AgentPaneManager::DisplaceExistingBindings(
    const std::vector<tabs::TabHandle>& target_tabs,
    std::string_view skip_pane_id,
    std::vector<AgentPanePresentationChange>& out_changes,
    base::flat_set<BrowserWindowInterface*>& out_affected_windows) {
  base::flat_map<std::string, std::vector<tabs::TabHandle>> affected_panes;
  for (tabs::TabHandle tab : target_tabs) {
    auto it = tab_to_pane_id_.find(tab);
    if (it != tab_to_pane_id_.end() && it->second != skip_pane_id) {
      affected_panes[it->second].push_back(tab);
    }
  }

  for (const auto& [displaced_pane_id, displaced_tabs] : affected_panes) {
    auto pane_it = panes_.find(displaced_pane_id);
    CHECK(pane_it != panes_.end());
    PaneEntry& displaced = *pane_it->second;
    CHECK_EQ(displaced.mode, AgentPaneMode::kCobrowse);
    CHECK(displaced.cobrowse_window);
    const AgentPaneMode previous_mode = displaced.mode;
    BrowserWindowInterface* displaced_window = displaced.cobrowse_window;
    out_affected_windows.insert(displaced_window);

    for (tabs::TabHandle tab : displaced_tabs) {
      RemoveBoundTab(displaced, tab);
    }

    if (displaced.target_tabs.empty()) {
      LeaveCobrowse(displaced);
    }

    out_changes.push_back(
        MakePresentationChange(BuildPaneInfo(displaced), previous_mode,
                               AgentPaneChangeReason::kBindingReplaced));
  }
}

void AgentPaneManager::RemoveBoundTab(PaneEntry& entry, tabs::TabHandle tab) {
  std::erase(entry.target_tabs, tab);
  entry.bound_tab_subscriptions.erase(tab);
  entry.authorized_target_tabs.erase(tab);
  auto reverse_it = tab_to_pane_id_.find(tab);
  if (reverse_it != tab_to_pane_id_.end() &&
      reverse_it->second == entry.pane_id) {
    tab_to_pane_id_.erase(reverse_it);
  }
}

void AgentPaneManager::ClearBoundTabs(PaneEntry& entry) {
  for (tabs::TabHandle tab : entry.target_tabs) {
    auto it = tab_to_pane_id_.find(tab);
    if (it != tab_to_pane_id_.end() && it->second == entry.pane_id) {
      tab_to_pane_id_.erase(it);
    }
  }
  entry.target_tabs.clear();
  entry.bound_tab_subscriptions.clear();
  entry.authorized_target_tabs.clear();
}

void AgentPaneManager::InstallBoundTabs(
    PaneEntry& entry,
    const std::vector<tabs::TabHandle>& target_tabs) {
  entry.target_tabs = target_tabs;
  for (tabs::TabHandle handle : target_tabs) {
    tabs::TabInterface* tab = handle.Get();
    CHECK(tab);
    tab_to_pane_id_[handle] = entry.pane_id;
    entry.bound_tab_subscriptions.emplace(
        handle, tab->RegisterWillDetach(base::BindRepeating(
                    &AgentPaneManager::OnBoundTabWillDetach,
                    base::Unretained(this), entry.pane_id)));
  }
}

void AgentPaneManager::MaybeAuthorizeTargetTabs(
    PaneEntry& entry,
    const std::vector<tabs::TabHandle>& target_tabs,
    const base::flat_set<tabs::TabHandle>& gesture_active_tabs) {
  const base::TimeTicks now = base::TimeTicks::Now();
  PruneExpiredPendingTabAuthorizations(now);

  for (tabs::TabHandle handle : target_tabs) {
    auto pending_it = pending_tab_authorizations_.find(
        std::make_pair(entry.agent_id, handle));
    if (pending_it != pending_tab_authorizations_.end()) {
      const url::Origin granted_origin = std::move(pending_it->second->origin);
      pending_tab_authorizations_.erase(pending_it);
      std::optional<url::Origin> current_origin = GetEligibleHttpOrigin(handle);
      if (current_origin.has_value() && *current_origin == granted_origin) {
        entry.authorized_target_tabs.insert_or_assign(handle, granted_origin);
        continue;
      }
    }

    if (!gesture_active_tabs.contains(handle)) {
      continue;
    }
    if (std::optional<url::Origin> current_origin =
            GetEligibleHttpOrigin(handle)) {
      entry.authorized_target_tabs.insert_or_assign(handle,
                                                    std::move(*current_origin));
    }
  }
}

void AgentPaneManager::PruneExpiredPendingTabAuthorizations(
    base::TimeTicks now) {
  base::EraseIf(pending_tab_authorizations_, [&](const auto& item) {
    return !item.first.second.Get() ||
           now - item.second->granted_at > kPendingTabAuthorizationTtl;
  });
}

void AgentPaneManager::OnPendingAuthorizedTabWillDetach(
    PendingTabAuthorizationKey key,
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  pending_tab_authorizations_.erase(key);
}

void AgentPaneManager::ObserveHostedTab(PaneEntry& entry,
                                        tabs::TabInterface* hosted_tab) {
  CHECK(hosted_tab);
  entry.hosted_tab = hosted_tab->GetHandle();
  entry.hosted_tab_did_insert_subscription = {};
  entry.hosted_tab_will_detach_subscription = hosted_tab->RegisterWillDetach(
      base::BindRepeating(&AgentPaneManager::OnHostedTabWillDetach,
                          base::Unretained(this), entry.pane_id));
  entry.hosted_tab_will_discard_subscription =
      hosted_tab->RegisterWillDiscardContents(
          base::BindRepeating(&AgentPaneManager::OnHostedTabWillDiscardContents,
                              base::Unretained(this), entry.pane_id));
}

void AgentPaneManager::ClearHostedTab(PaneEntry& entry) {
  entry.hosted_tab = tabs::TabHandle::Null();
  entry.hosted_tab_will_detach_subscription = {};
  entry.hosted_tab_did_insert_subscription = {};
  entry.hosted_tab_will_discard_subscription = {};
}

bool AgentPaneManager::HasActiveTask(const PaneEntry& entry) const {
  if (!entry.conversation_id.has_value()) {
    return false;
  }
  const Agent* agent = agent_lookup_.Run(entry.agent_id);
  if (!agent) {
    return false;
  }
  for (const Agent::Conversation& conversation : agent->conversations) {
    if (conversation.id == *entry.conversation_id) {
      return conversation.active_task.has_value();
    }
  }
  return false;
}

void AgentPaneManager::UpdateActiveTaskKeepAlive(PaneEntry& entry) {
  const bool should_protect = entry.web_contents && HasActiveTask(entry);
  if (should_protect && !entry.active_task_keep_alive) {
    entry.active_task_keep_alive = entry.web_contents->IncrementCapturerCount(
        gfx::Size(), /*stay_hidden=*/true, /*stay_awake=*/false,
        /*is_activity=*/true);
  } else if (!should_protect && entry.active_task_keep_alive) {
    entry.active_task_keep_alive.RunAndReset();
  }
}

bool AgentPaneManager::ClosePaneInternal(std::string_view pane_id,
                                         AgentPaneChangeReason reason,
                                         bool close_hosted_tab) {
  auto it = panes_.find(pane_id);
  if (it == panes_.end()) {
    return false;
  }

  std::unique_ptr<PaneEntry> entry = std::move(it->second);
  panes_.erase(it);

  const AgentPaneMode previous_mode = entry->mode;
  const GURL last_url =
      reason == AgentPaneChangeReason::kNavigatedAway
          ? GURL()
          : ResolveLiveUrl(entry->web_contents, entry->initial_url);
  BrowserWindowInterface* old_window = entry->cobrowse_window;
  const tabs::TabHandle hosted_tab = entry->hosted_tab;
  // A `PrivilegedWebContents` only exists as an agent pane, so it never
  // outlives it as a regular tab.
  const bool is_pwc =
      pwc::PrivilegedWebContents::FromWebContents(entry->web_contents);
  const bool promote_to_regular_tab =
      reason == AgentPaneChangeReason::kNavigatedAway &&
      previous_mode == AgentPaneMode::kCobrowse && !is_pwc &&
      IsEligibleWindow(old_window);
  const bool was_active_cobrowse_tab =
      promote_to_regular_tab &&
      HasActiveTargetTabInWindow(entry->target_tabs, old_window);

  ClearBoundTabs(*entry);
  ClearCobrowseWindow(*entry);
  ClearHostedTab(*entry);
  entry->active_task_keep_alive.RunAndReset();
  entry->web_contents_observer.reset();
  web_contents_to_pane_id_.erase(entry->web_contents);

  if (entry->owns_web_contents()) {
    DetachFromHost(old_window, entry->web_contents);
    entry->web_contents = nullptr;
    if (promote_to_regular_tab) {
      InsertWebContentsAsTab(old_window, std::move(entry->owned_web_contents),
                             std::nullopt, was_active_cobrowse_tab);
    } else {
      entry->ResetOwnedWebContents();
    }
  } else if ((close_hosted_tab || is_pwc) &&
             hosted_tab != tabs::TabHandle::Null()) {
    entry->web_contents = nullptr;
    if (tabs::TabInterface* tab = hosted_tab.Get()) {
      BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
      TabStripModel* tab_strip = window ? window->GetTabStripModel() : nullptr;
      if (tab_strip && !tab_strip->closing_all()) {
        if (is_pwc) {
          // `CloseTab()` would let a `beforeunload` handler keep the tab.
          tab_strip->DetachAndDeleteWebContents(hosted_tab);
        } else {
          tab_strip->CloseTab(hosted_tab, TabCloseTypes::CLOSE_NONE);
        }
      }
    }
  } else {
    entry->web_contents = nullptr;
  }

  SyncHost(old_window);

  PostPanePresentationChanged(MakePresentationChange(
      BuildClosedPaneInfo(*entry, last_url), previous_mode, reason));
  return true;
}

void AgentPaneManager::OnBoundTabWillDetach(
    const std::string& pane_id,
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = panes_.find(pane_id);
  CHECK(it != panes_.end());
  PaneEntry& entry = *it->second;
  CHECK_EQ(entry.mode, AgentPaneMode::kCobrowse);
  BrowserWindowInterface* old_window = entry.cobrowse_window;
  CHECK(old_window);
  const tabs::TabHandle detached_handle = tab->GetHandle();
  const AgentPaneMode previous_mode = entry.mode;

  RemoveBoundTab(entry, detached_handle);

  if (entry.target_tabs.empty()) {
    LeaveCobrowse(entry);
    if (!old_window->IsDeleteScheduled() &&
        !old_window->GetTabStripModel()->closing_all()) {
      SyncHost(old_window);
    }
  }

  const bool moved_to_other_window =
      reason == tabs::TabInterface::DetachReason::kInsertIntoOtherWindow;
  AgentPanePresentationChange change = MakePresentationChange(
      BuildPaneInfo(entry), previous_mode,
      moved_to_other_window ? AgentPaneChangeReason::kTabDetachedToOtherWindow
                            : AgentPaneChangeReason::kTabClosed);
  if (moved_to_other_window) {
    change.detached_tab = detached_handle;
  }
  PostPanePresentationChanged(std::move(change));
}

void AgentPaneManager::OnHostedTabWillDetach(
    const std::string& pane_id,
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = panes_.find(pane_id);
  CHECK(it != panes_.end());

  if (reason == tabs::TabInterface::DetachReason::kInsertIntoOtherWindow) {
    it->second->hosted_tab_did_insert_subscription = tab->RegisterDidInsert(
        base::BindRepeating(&AgentPaneManager::OnHostedTabDidInsert,
                            base::Unretained(this), pane_id));
    return;
  }

  OnHostedTabClosed(pane_id);
}

void AgentPaneManager::OnHostedTabDidInsert(const std::string& pane_id,
                                            tabs::TabInterface* tab) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = panes_.find(pane_id);
  CHECK(it != panes_.end());
  PaneEntry& entry = *it->second;
  entry.hosted_tab_did_insert_subscription = {};

  const std::optional<SessionID> new_window_id =
      GetValidSessionId(tab->GetBrowserWindowInterface());
  if (entry.window_id == new_window_id) {
    return;
  }
  entry.window_id = new_window_id;

  PostPanePresentationChanged(MakePresentationChange(
      BuildPaneInfo(entry), entry.mode, AgentPaneChangeReason::kUserAction));
}

void AgentPaneManager::OnHostedTabWillDiscardContents(
    const std::string& pane_id,
    tabs::TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(old_contents);
  CHECK(new_contents);
  auto it = panes_.find(pane_id);
  CHECK(it != panes_.end());
  PaneEntry& entry = *it->second;
  CHECK_EQ(entry.web_contents, old_contents);
  entry.active_task_keep_alive.RunAndReset();
  web_contents_to_pane_id_.erase(old_contents);
  entry.web_contents = new_contents;
  web_contents_to_pane_id_[new_contents] = entry.pane_id;
  entry.web_contents_observer->Reobserve(new_contents);
  UpdateActiveTaskKeepAlive(entry);
}

void AgentPaneManager::OnHostedTabClosed(const std::string& pane_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = panes_.find(pane_id);
  CHECK(it != panes_.end());
  CHECK(!it->second->owns_web_contents());

  std::unique_ptr<PaneEntry> entry = std::move(it->second);
  panes_.erase(it);

  const AgentPaneMode previous_mode = entry->mode;
  const GURL last_url = ResolveLiveUrl(entry->web_contents, entry->initial_url);
  ClearHostedTab(*entry);
  entry->active_task_keep_alive.RunAndReset();
  entry->web_contents_observer.reset();
  web_contents_to_pane_id_.erase(entry->web_contents);
  entry->web_contents = nullptr;

  PostPanePresentationChanged(MakePresentationChange(
      BuildClosedPaneInfo(*entry, last_url), previous_mode,
      AgentPaneChangeReason::kUserAction));
}

void AgentPaneManager::OnPaneNavigationCommitted(const std::string& pane_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = panes_.find(pane_id);
  CHECK(it != panes_.end());
  const PaneEntry& entry = *it->second;

  content::RenderFrameHost* main_frame =
      entry.web_contents->GetPrimaryMainFrame();
  const url::Origin& origin = main_frame->GetLastCommittedOrigin();
  // The main document of an isolated pane is an agent page, unless it is an
  // error page or a sandboxed document. Those have an opaque origin.
  if (entry.web_contents->IsPrivileged() && !origin.opaque()) {
    // `CreatePwc()` locks the main frame to the origin of the initial URL.
    CHECK(origin.IsSameOriginWith(entry.initial_url));
    extensions::AgentPageData::CreateForCurrentDocument(main_frame,
                                                        entry.agent_id);
  }

  const Agent* agent = agent_lookup_.Run(entry.agent_id);
  const GURL& committed_url = entry.web_contents->GetLastCommittedURL();
  if (agent && IsUrlAllowedForAgent(*agent, committed_url)) {
    return;
  }

  // Defer detaching or closing the `WebContents` until after
  // `PrimaryPageChanged()` unwinds.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&AgentPaneManager::HandlePaneNavigatedAway,
                                weak_ptr_factory_.GetWeakPtr(), pane_id));
}

void AgentPaneManager::HandlePaneNavigatedAway(const std::string& pane_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = panes_.find(pane_id);
  if (it == panes_.end()) {
    return;
  }
  const PaneEntry& entry = *it->second;
  const Agent* agent = agent_lookup_.Run(entry.agent_id);
  if (agent &&
      IsUrlAllowedForAgent(*agent, entry.web_contents->GetLastCommittedURL())) {
    return;
  }

  ClosePaneInternal(pane_id, AgentPaneChangeReason::kNavigatedAway,
                    /*close_hosted_tab=*/false);
}

}  // namespace agents

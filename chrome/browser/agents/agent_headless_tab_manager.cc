// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_headless_tab_manager.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/map_util.h"
#include "base/memory/raw_ref.h"
#include "base/sequence_checker.h"
#include "base/types/expected.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_tab_helper_factory.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/blink/public/mojom/favicon/favicon_url.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace agents {

namespace {

constexpr size_t kMaxHeadlessTabsPerTask = 10;
constexpr size_t kMaxHeadlessTabsPerAgent = 20;
constexpr gfx::Rect kDefaultHeadlessViewport(0, 0, 1280, 800);

int EnsureDetachedSessionTabId(content::WebContents* web_contents) {
  CHECK(web_contents);
  // Install the real `SessionTabHelper` delegate (so promoted tabs participate
  // in session restore), while clearing the window ID to `InvalidValue()` so
  // `SessionService` ignores navigations while the tab is headless.
  // TODO(crbug.com/593046030): `SessionTabHelper` still exposes this tab ID to
  // other extensions via `GetTabAndWindowIdForWebContents()` (e.g. webRequest)
  // and content-script `sender.tab` (URL/title). Isolate headless tabs so
  // non-owning extensions see `tabId: -1` and cannot inject scripts.
  CreateSessionServiceTabHelper(web_contents);
  sessions::SessionTabHelper* helper =
      sessions::SessionTabHelper::FromWebContents(web_contents);
  CHECK(helper);
  helper->SetWindowID(SessionID::InvalidValue());
  const SessionID id = helper->session_id();
  CHECK(id.is_valid());
  return id.id();
}

GURL ResolveLiveUrl(content::WebContents* web_contents) {
  if (!web_contents) {
    return GURL();
  }
  const GURL& committed = web_contents->GetLastCommittedURL();
  return committed.is_valid() ? committed : GURL(url::kAboutBlankURL);
}

std::string GetNavigableIdForContents(content::WebContents* web_contents) {
  CHECK(web_contents);
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  CHECK(main_frame);
  return main_frame->GetDevToolsFrameToken().ToString();
}

}  // namespace

AgentHeadlessTabInfo::AgentHeadlessTabInfo() = default;
AgentHeadlessTabInfo::AgentHeadlessTabInfo(const AgentHeadlessTabInfo&) =
    default;
AgentHeadlessTabInfo& AgentHeadlessTabInfo::operator=(
    const AgentHeadlessTabInfo&) = default;
AgentHeadlessTabInfo::AgentHeadlessTabInfo(AgentHeadlessTabInfo&&) noexcept =
    default;
AgentHeadlessTabInfo& AgentHeadlessTabInfo::operator=(
    AgentHeadlessTabInfo&&) noexcept = default;
AgentHeadlessTabInfo::~AgentHeadlessTabInfo() = default;

// Per-headless-tab `WebContentsDelegate` and `WebContentsObserver` handling
// headless UI triggers (spawning `window.open()` as sibling headless tabs,
// suppressing orphan dialogs/media/file pickers) and emitting metadata updates.
class AgentHeadlessTabManager::HeadlessTabHost
    : public content::WebContentsDelegate,
      public content::WebContentsObserver {
 public:
  HeadlessTabHost(AgentHeadlessTabManager& manager,
                  int tab_id,
                  content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents),
        manager_(manager),
        tab_id_(tab_id) {
    web_contents->SetDelegate(this);
  }
  HeadlessTabHost(const HeadlessTabHost&) = delete;
  HeadlessTabHost& operator=(const HeadlessTabHost&) = delete;
  ~HeadlessTabHost() override { Detach(); }

  void Detach() {
    if (content::WebContents* contents = web_contents()) {
      if (contents->GetDelegate() == this) {
        contents->SetDelegate(nullptr);
      }
    }
    Observe(nullptr);
  }

  // content::WebContentsDelegate:
  void CloseContents(content::WebContents* source) override {
    manager_->HandleCloseRequested(tab_id_);
  }

  // `GetJavaScriptDialogManager()` and `ShouldSuppressDialogs()` are
  // intentionally left at their defaults so JS dialogs are auto-dismissed with
  // no UI when no handler is attached, while still allowing DevTools/BiDi to
  // intercept `browsingContext.userPromptOpened` and `beforeunload`.
  // TODO(crbug.com/593046030): Also suppress remaining interactive modals and
  // side effects in headless tabs: override `CanDownload()` (avoid Save As
  // prompt), bail out of external protocols in
  // `ChromeContentBrowserClient::HandleExternalProtocol()`, and fail WebAuthn
  // `get()` requests instead of hanging without a dialog manager.
  void RunFileChooser(content::RenderFrameHost* render_frame_host,
                      scoped_refptr<content::FileSelectListener> listener,
                      const blink::mojom::FileChooserParams& params) override {
    listener->FileSelectionCanceled();
  }

  void RequestMediaAccessPermission(
      content::WebContents* web_contents,
      const content::MediaStreamRequest& request,
      content::MediaResponseCallback callback) override {
    std::move(callback).Run(
        blink::mojom::StreamDevicesSet(),
        blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED,
        std::unique_ptr<content::MediaStreamUI>());
  }

  // content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (!navigation_handle->IsInPrimaryMainFrame() ||
        !navigation_handle->HasCommitted()) {
      return;
    }
    manager_->HandleTabUpdated(tab_id_, navigation_handle->IsSameDocument()
                                            ? std::nullopt
                                            : std::make_optional(GURL()));
  }

  void TitleWasSet(content::NavigationEntry* entry) override {
    manager_->HandleTabUpdated(tab_id_, std::nullopt);
  }

  void DidUpdateFaviconURL(
      content::RenderFrameHost* render_frame_host,
      const std::vector<blink::mojom::FaviconURLPtr>& candidates,
      blink::mojom::FaviconUpdateReason reason) override {
    if (!render_frame_host || !render_frame_host->IsInPrimaryMainFrame()) {
      return;
    }
    GURL icon_url = candidates.empty() ? GURL() : candidates.front()->icon_url;
    manager_->HandleTabUpdated(tab_id_, std::move(icon_url));
  }

 private:
  const raw_ref<AgentHeadlessTabManager> manager_;
  const int tab_id_;
};

struct AgentHeadlessTabManager::Entry {
  uint64_t creation_seq = 0;
  int id = -1;
  extensions::ExtensionId agent_id;
  std::string task_id;
  GURL fav_icon_url;
  std::unique_ptr<content::WebContents> web_contents;
  // Declared after `web_contents` so the host detaches its delegate/observer
  // before `web_contents` is destroyed.
  std::unique_ptr<HeadlessTabHost> host;
};

AgentHeadlessTabManager::AgentHeadlessTabManager(
    Profile* profile,
    ActiveTaskValidator active_task_validator)
    : profile_(profile),
      active_task_validator_(std::move(active_task_validator)) {
  CHECK(profile_);
  CHECK(active_task_validator_);
  profile_observation_.Observe(profile_);
}

AgentHeadlessTabManager::~AgentHeadlessTabManager() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ClearAllTabs();
}

void AgentHeadlessTabManager::OnProfileWillBeDestroyed(Profile* profile) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(profile, profile_.get());
  profile_observation_.Reset();
  ClearAllTabs();
}

base::expected<AgentHeadlessTabInfo, std::string>
AgentHeadlessTabManager::Create(const extensions::ExtensionId& agent_id,
                                std::string_view task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!profile_observation_.IsObserving()) {
    return base::unexpected("Profile is shutting down.");
  }
  if (agent_id.empty() || task_id.empty() ||
      !active_task_validator_.Run(agent_id, task_id)) {
    return base::unexpected("Active task not found.");
  }
  if (auto capacity = CheckCapacity(agent_id, task_id); !capacity.has_value()) {
    return base::unexpected(std::move(capacity.error()));
  }

  content::WebContents::CreateParams create_params(profile_);
  create_params.initially_hidden = true;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(create_params);
  // TODO(crbug.com/593046030): Attach `PrefsTabHelper` and
  // `SafeBrowsingNavigationObserver` before the first load (including for
  // newly created `window.open()` / `OpenURLFromTab()` contents).
  const GURL about_blank(url::kAboutBlankURL);
  content::NavigationController::LoadURLParams load_params(about_blank);
  load_params.transition_type = ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
  web_contents->GetController().LoadURLWithParams(load_params);

  return AdoptWebContentsInternal(agent_id, task_id, std::move(web_contents));
}

base::expected<void, std::string> AgentHeadlessTabManager::Close(
    const extensions::ExtensionId& agent_id,
    int headless_tab_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tabs_.find(headless_tab_id);
  if (it == tabs_.end() || it->second->agent_id != agent_id) {
    return base::unexpected("Headless tab not found.");
  }
  DestroyEntry(headless_tab_id);
  return base::ok();
}

std::optional<AgentHeadlessTabInfo> AgentHeadlessTabManager::Get(
    const extensions::ExtensionId& agent_id,
    int headless_tab_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const Entry* entry = base::FindPtrOrNull(tabs_, headless_tab_id);
  if (!entry || entry->agent_id != agent_id) {
    return std::nullopt;
  }
  return BuildInfo(*entry);
}

std::vector<AgentHeadlessTabInfo> AgentHeadlessTabManager::Query(
    const extensions::ExtensionId& agent_id,
    std::optional<std::string_view> task_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<const Entry*> matching;
  for (const auto& [id, entry] : tabs_) {
    if (entry->agent_id != agent_id) {
      continue;
    }
    if (task_id.has_value() && entry->task_id != *task_id) {
      continue;
    }
    matching.push_back(entry.get());
  }
  std::ranges::sort(matching, {}, &Entry::creation_seq);

  std::vector<AgentHeadlessTabInfo> result;
  result.reserve(matching.size());
  for (const Entry* entry : matching) {
    result.push_back(BuildInfo(*entry));
  }
  return result;
}

void AgentHeadlessTabManager::CloseTabsForTask(
    const extensions::ExtensionId& agent_id,
    std::string_view task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<int> to_close;
  for (const auto& [id, entry] : tabs_) {
    if (entry->agent_id == agent_id && entry->task_id == task_id) {
      to_close.push_back(id);
    }
  }
  for (int id : to_close) {
    DestroyEntry(id);
  }
}

void AgentHeadlessTabManager::HandleAgentUnloaded(
    const extensions::ExtensionId& agent_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<int> agent_tab_ids;
  for (const auto& [id, entry] : tabs_) {
    if (entry->agent_id == agent_id) {
      agent_tab_ids.push_back(id);
    }
  }
  for (int id : agent_tab_ids) {
    DestroyEntry(id);
  }
}

content::WebContents* AgentHeadlessTabManager::GetWebContents(
    int headless_tab_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const Entry* entry = base::FindPtrOrNull(tabs_, headless_tab_id);
  return entry ? entry->web_contents.get() : nullptr;
}

std::optional<AgentHeadlessTabInfo> AgentHeadlessTabManager::GetByWebContents(
    const content::WebContents* web_contents) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!web_contents) {
    return std::nullopt;
  }
  const SessionID id = sessions::SessionTabHelper::IdForTab(web_contents);
  if (!id.is_valid()) {
    return std::nullopt;
  }
  const Entry* entry = base::FindPtrOrNull(tabs_, id.id());
  if (!entry || entry->web_contents.get() != web_contents) {
    return std::nullopt;
  }
  return BuildInfo(*entry);
}

std::optional<AgentHeadlessTabInfo> AgentHeadlessTabManager::GetByNavigableId(
    std::string_view navigable_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (navigable_id.empty()) {
    return std::nullopt;
  }
  for (const auto& [id, entry] : tabs_) {
    if (GetNavigableIdForContents(entry->web_contents.get()) == navigable_id) {
      return BuildInfo(*entry);
    }
  }
  return std::nullopt;
}

bool AgentHeadlessTabManager::HasHeadlessTabsForAgent(
    const extensions::ExtensionId& agent_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return std::ranges::any_of(tabs_, [&](const auto& pair) {
    return pair.second->agent_id == agent_id;
  });
}

void AgentHeadlessTabManager::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void AgentHeadlessTabManager::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void AgentHeadlessTabManager::ClearAllTabs() {
  auto tabs = std::move(tabs_);
  tabs_.clear();
}

base::expected<void, std::string> AgentHeadlessTabManager::CheckCapacity(
    const extensions::ExtensionId& agent_id,
    std::string_view task_id) const {
  size_t agent_count = 0;
  size_t task_count = 0;
  for (const auto& [id, entry] : tabs_) {
    if (entry->agent_id == agent_id) {
      ++agent_count;
      if (entry->task_id == task_id) {
        ++task_count;
      }
    }
  }
  if (task_count >= kMaxHeadlessTabsPerTask) {
    return base::unexpected(
        "Maximum number of headless tabs per task reached.");
  }
  if (agent_count >= kMaxHeadlessTabsPerAgent) {
    return base::unexpected(
        "Maximum number of headless tabs per agent reached.");
  }
  return base::ok();
}

AgentHeadlessTabInfo AgentHeadlessTabManager::BuildInfo(
    const Entry& entry) const {
  AgentHeadlessTabInfo info;
  info.id = entry.id;
  info.navigable_id = GetNavigableIdForContents(entry.web_contents.get());
  info.agent_id = entry.agent_id;
  info.task_id = entry.task_id;
  info.url = ResolveLiveUrl(entry.web_contents.get());
  info.title = entry.web_contents->GetTitle();
  info.fav_icon_url = entry.fav_icon_url;
  return info;
}

base::expected<AgentHeadlessTabInfo, std::string>
AgentHeadlessTabManager::AdoptWebContentsInternal(
    const extensions::ExtensionId& agent_id,
    std::string_view task_id,
    std::unique_ptr<content::WebContents> web_contents) {
  CHECK(web_contents);
  const int tab_id = EnsureDetachedSessionTabId(web_contents.get());
  web_contents->SetAudioMuted(true);
  // TODO(crbug.com/593046030): On Aura, a hidden `WebContents` only draws
  // frames while attached to a window tree with an active capturer (needed for
  // BiDi screenshots, rAF, and input). Host it in a hidden widget and acquire
  // a capturer handle (see `actor::HeadlessPageHost`).
  web_contents->Resize(kDefaultHeadlessViewport);
  web_contents->WasHidden();

  auto entry = std::make_unique<Entry>();
  entry->creation_seq = next_creation_seq_++;
  entry->id = tab_id;
  entry->agent_id = agent_id;
  entry->task_id = std::string(task_id);
  if (content::NavigationEntry* nav_entry =
          web_contents->GetController().GetLastCommittedEntry();
      nav_entry && nav_entry->GetFavicon().valid &&
      nav_entry->GetFavicon().url.is_valid()) {
    entry->fav_icon_url = nav_entry->GetFavicon().url;
  }
  entry->web_contents = std::move(web_contents);
  entry->host = std::make_unique<HeadlessTabHost>(*this, tab_id,
                                                  entry->web_contents.get());

  AgentHeadlessTabInfo info = BuildInfo(*entry);
  tabs_.emplace(tab_id, std::move(entry));

  observers_.Notify(&Observer::OnHeadlessTabCreated, info);
  return info;
}

void AgentHeadlessTabManager::HandleCloseRequested(int headless_tab_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DestroyEntry(headless_tab_id);
}

void AgentHeadlessTabManager::HandleTabUpdated(
    int headless_tab_id,
    std::optional<GURL> fav_icon_url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Entry* entry = base::FindPtrOrNull(tabs_, headless_tab_id);
  if (!entry) {
    return;
  }
  if (fav_icon_url.has_value()) {
    entry->fav_icon_url =
        fav_icon_url->is_valid() ? std::move(*fav_icon_url) : GURL();
  }
  observers_.Notify(&Observer::OnHeadlessTabUpdated, headless_tab_id,
                    BuildInfo(*entry));
}

void AgentHeadlessTabManager::DestroyEntry(int headless_tab_id) {
  auto it = tabs_.find(headless_tab_id);
  if (it == tabs_.end()) {
    return;
  }
  std::unique_ptr<Entry> entry = std::move(it->second);
  tabs_.erase(it);
  const extensions::ExtensionId agent_id = entry->agent_id;
  entry.reset();
  observers_.Notify(&Observer::OnHeadlessTabRemoved, agent_id, headless_tab_id,
                    AgentHeadlessTabRemoveReason::kClosed);
}

}  // namespace agents

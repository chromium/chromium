// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/performance_manager/decorators/page_load_tracker_decorator.h"

#include <algorithm>
#include <optional>
#include <vector>

#include "base/compiler_specific.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "build/build_config.h"
#include "components/performance_manager/graph/frame_node_impl.h"
#include "components/performance_manager/graph/graph_impl.h"
#include "components/performance_manager/graph/page_node_impl.h"
#include "components/performance_manager/graph/process_node_impl.h"
#include "components/performance_manager/public/graph/node_attached_data.h"
#include "components/performance_manager/public/graph/node_data_describer_registry.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"

#if BUILDFLAG(IS_ANDROID)
#include "content/public/common/url_constants.h"
#endif

namespace performance_manager {

namespace {

using LoadIdleState = PageLoadTrackerDecorator::Data::LoadIdleState;

const char kDescriberName[] = "PageLoadTrackerDecorator";

// Returns true if `navigation_handle` loads a new document in the primary main
// frame, i.e. a navigation that makes the page load.
bool IsPrimaryMainFrameCrossDocument(
    content::NavigationHandle* navigation_handle) {
  return navigation_handle->IsInPrimaryMainFrame() &&
         !navigation_handle->IsSameDocument();
}

// Returns true if `navigation_handle` was initiated by the browser (omnibox,
// bookmarks, session restore, extension APIs, ...) or by a renderer with
// transient user activation (e.g. a link click). `HasUserGesture()` isn't used
// because it is filtered for navigations that go through a frame proxy.
bool IsUserOrBrowserInitiated(content::NavigationHandle* navigation_handle) {
  return !navigation_handle->IsRendererInitiated() ||
         navigation_handle->StartedWithTransientActivation();
}

// A navigation that isn't user- or browser-initiated and starts within this
// delay of the current document's commit is considered a client redirect that
// continues the current load. This is based on the client redirect heuristic
// of `content::RedirectChainDetector` (in
// content/browser/btm/btm_bounce_detector.cc), which isn't exposed outside of
// content, and matches the default of
// `features::kBtmClientBounceDetectionTimeout`.
//
// Like RedirectChainDetector, the window restarts on each hop, so slow redirect
// chains keep inheriting the value. As a consequence, a page that reloads
// itself more often than this window also keeps inheriting it. Unlike
// RedirectChainDetector, which restarts the window whenever a navigation
// finishes, only commits restart it here.
constexpr base::TimeDelta kClientRedirectInheritanceWindow = base::Seconds(10);

const base::TickClock* g_tick_clock_for_testing = nullptr;

base::TimeTicks NowTicks() {
  return g_tick_clock_for_testing ? g_tick_clock_for_testing->NowTicks()
                                  : base::TimeTicks::Now();
}

struct NavigationDetails {
  int64_t navigation_id = 0;
  // Computed when the navigation started, including client redirect
  // inheritance. Defaults to true to match the PageNode default.
  bool is_user_or_browser_initiated = true;
#if BUILDFLAG(IS_ANDROID)
  // Whether the navigation is to a chrome-native:// URL. Defaults to false to
  // match the PageNode default.
  bool is_native_page = false;
#endif
};

NavigationDetails CreateNavigationDetails(
    content::NavigationHandle* navigation_handle) {
  return {
      .navigation_id = navigation_handle->GetNavigationId(),
      .is_user_or_browser_initiated =
          IsUserOrBrowserInitiated(navigation_handle),
#if BUILDFLAG(IS_ANDROID)
      .is_native_page =
          navigation_handle->GetURL().SchemeIs(content::kChromeNativeScheme),
#endif
  };
}

}  // namespace

// Listens to content::WebContentsObserver notifications for a given WebContents
// and updates the PageLoadTrackerDecoratorData of its PageNode accordingly.
class PageLoadTrackerDecorator::WebContentsObserver
    : public content::WebContentsObserver,
      public NodeAttachedDataImpl<WebContentsObserver> {
 public:
  explicit WebContentsObserver(const PageNode* page_node)
      : content::WebContentsObserver(page_node->GetWebContents().get()),
        page_node_(PageNodeImpl::FromNode(page_node)) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    CHECK(web_contents());

    // `WebContents` must not be loading when it starts being tracked by this
    // observer. Otherwise, loading state wouldn't be tracked correctly.
    DCHECK(!web_contents()->ShouldShowLoadingUI());
  }

  WebContentsObserver(const WebContentsObserver&) = delete;
  WebContentsObserver& operator=(const WebContentsObserver&) = delete;

  ~WebContentsObserver() override {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  }

  // content::WebContentsObserver:
  void DidStartLoading() override {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    DCHECK(web_contents()->IsLoading());

    // May be called spuriously when the `WebContents` is already loading.
    if (loading_state_ != LoadingState::kNotLoading) {
      return;
    }

    // Only observe top-level navigation to a different document.
    if (!web_contents()->ShouldShowLoadingUI()) {
      return;
    }

    loading_state_ = LoadingState::kWaitingForNavigation;
    StartLoading();
  }

  void PrimaryPageChanged(content::Page& page) override {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

    // Only observe top-level navigation that will show navigation UI.
    if (!web_contents()->ShouldShowLoadingUI()) {
      return;
    }

    DCHECK(web_contents()->IsLoading());

    // Return if the state is already updated, since it can be called multiple
    // times between DidStartLoading() and DidStopLoading().
    if (loading_state_ == LoadingState::kLoading) {
      return;
    }

    // There are a few cases where an ongoing navigation will get upgraded to
    // show loading ui without a DidStartLoading (e.g., if an iframe navigates,
    // then the top-level frame begins navigating before the iframe navigation
    // completes). If that happened, emulate the DidStartLoading now before
    // updating did_commit_.
    if (loading_state_ != LoadingState::kWaitingForNavigation) {
      StartLoading();
    }

    loading_state_ = LoadingState::kLoading;

    Data& data = Data::Get(page_node_.get());
    DCHECK(data.is_loading_);
    DCHECK(!data.did_commit_);
    data.did_commit_ = true;

    PageLoadTrackerDecorator::UpdateLoadIdleStatePage(page_node_);
  }

  void DidStopLoading() override {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

    // The state can be `kNotLoading` if this isn't a top-level navigation to a
    // different document.
    if (loading_state_ == LoadingState::kNotLoading) {
      return;
    }

    loading_state_ = LoadingState::kNotLoading;

    Data& data = Data::Get(page_node_.get());
    DCHECK(data.is_loading_);
    data.is_loading_ = false;
    data.did_commit_ = false;

    PageLoadTrackerDecorator::UpdateLoadIdleStatePage(page_node_);
  }

  // The page node's IsUserOrBrowserInitiatedLoad() property (and, on Android,
  // IsNativePageLoad()) is set when a navigation starts, so that the new
  // renderer process gets the right priority before commit. Each becomes the
  // value of the current document when the navigation commits, and reverts to
  // it when the navigation doesn't commit. When navigations overlap, the page
  // follows the most recently started pending one (see
  // UpdateNavigationProperties()).
  //
  // A navigation that isn't user- or browser-initiated but starts shortly after
  // the current document committed is a client redirect (e.g. link shorteners,
  // SSO, meta-refresh) and inherits the current document's
  // IsUserOrBrowserInitiatedLoad() value (see
  // kClientRedirectInheritanceWindow).
  //
  // Known gap, acceptable because it is short and at worst briefly gives a load
  // the wrong boost (or withholds it briefly): between
  // WebContentsObserver::DidStartLoading() and DidStartNavigation(), the page
  // is loading but still has the previous value. This window includes waiting
  // for a beforeunload handler, if the current document has one. A page without
  // a beforeunload handler (such as a new page's initial empty document or a
  // native page) isn't delayed: the navigation starts in the same task that
  // begins loading.
  //
  // Known limitation: the synchronous about:blank commit of `window.open()` is
  // renderer-initiated without transient activation, so it isn't
  // user-initiated. As a result, a navigation that follows it (e.g.
  // `popup.location = url` from the opener, whose transient activation was
  // consumed by `window.open()`) isn't user-initiated either.
  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

    if (!IsPrimaryMainFrameCrossDocument(navigation_handle)) {
      return;
    }
    NavigationDetails details = CreateNavigationDetails(navigation_handle);
    details.is_user_or_browser_initiated |=
        IsClientRedirectOfUserOrBrowserInitiatedDocument();
    pending_navigations_.push_back(details);
    UpdateNavigationProperties();
  }

  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

    if (!IsPrimaryMainFrameCrossDocument(navigation_handle)) {
      return;
    }
    NavigationDetails details;
    auto it = std::ranges::find(pending_navigations_,
                                navigation_handle->GetNavigationId(),
                                &NavigationDetails::navigation_id);
    if (it != pending_navigations_.end()) {
      details = *it;
      pending_navigations_.erase(it);
    } else {
      // The navigation started before this observer observed it. Its start time
      // is unknown, so client redirect inheritance can't be evaluated. At
      // worst, a client redirect isn't boosted.
      details = CreateNavigationDetails(navigation_handle);
    }
    if (navigation_handle->HasCommitted()) {
      current_navigation_ = details;
      current_document_commit_time_ = NowTicks();
    }
    UpdateNavigationProperties();
  }

 private:
  void StartLoading()
      VALID_BROWSER_THREAD_REQUIRED(content::BrowserThread::UI) {
    if (!Data::Exists(page_node_.get())) {
      Data::Create(page_node_.get());
    }

    Data& data = Data::Get(page_node_.get());

    // Typically, `data` is a newly created PageLoadTrackerDecoratorData.
    // However, if a load starts before the page reaches an idle state
    // following the previous load, `data` may indicate that the page is
    // `kLoadedNotIdling` or `kLoadedAndIdling`. In all cases, restart the state
    // machine at `kWaitingForNavigation` and clear the `loading_started_`
    // timestamp.
    DCHECK_NE(data.load_idle_state(),
              LoadIdleState::kWaitingForNavigationTimedOut);
    DCHECK_NE(data.load_idle_state(), LoadIdleState::kLoading);
    DCHECK_NE(data.load_idle_state(), LoadIdleState::kLoadedAndIdle);
    DCHECK(!data.is_loading_);
    DCHECK(!data.did_commit_);
    data.is_loading_ = true;
    data.SetLoadIdleState(page_node_, LoadIdleState::kWaitingForNavigation);
    data.loading_started_ = base::TimeTicks();
    PageLoadTrackerDecorator::UpdateLoadIdleStatePage(page_node_);
  }

  // Returns true if a navigation that isn't user- or browser-initiated,
  // starting now, is a client redirect of a current document that was user- or
  // browser-initiated, i.e. it starts shortly after that document committed.
  bool IsClientRedirectOfUserOrBrowserInitiatedDocument() const
      VALID_BROWSER_THREAD_REQUIRED(content::BrowserThread::UI) {
    return current_navigation_.is_user_or_browser_initiated &&
           current_document_commit_time_.has_value() &&
           NowTicks() - *current_document_commit_time_ <=
               kClientRedirectInheritanceWindow;
  }

  // Sets the page node's navigation-derived properties
  // (IsUserOrBrowserInitiatedLoad() and, on Android, IsNativePageLoad()) to the
  // values of the most recently started pending navigation, or of the current
  // document if no navigation is pending.
  void UpdateNavigationProperties()
      VALID_BROWSER_THREAD_REQUIRED(content::BrowserThread::UI) {
    const NavigationDetails& details = pending_navigations_.empty()
                                           ? current_navigation_
                                           : pending_navigations_.back();
    page_node_->SetIsUserOrBrowserInitiatedLoad(
        details.is_user_or_browser_initiated);
#if BUILDFLAG(IS_ANDROID)
    page_node_->SetIsNativePageLoad(details.is_native_page);
#endif
  }

  const raw_ptr<PageNodeImpl> page_node_;

  enum class LoadingState {
    // Initial state.
    // DidStartLoading():     Transition to kWaitingForNavigation.
    // PrimaryPageChanged():  Invalid from this state.
    // DidStopLoading():      Invalid from this state.
    kNotLoading,
    // DidStartLoading():     Invalid from this state.
    // PrimaryPageChanged():  Transition to kLoading.
    // DidStopLoading():      Transition to kNotLoading.
    kWaitingForNavigation,
    // DidStartLoading():     Invalid from this state.
    // PrimaryPageChanged():  Invalid from this state.
    // DidStopLoading():      Transition to kNotLoading.
    kLoading,
  };

  LoadingState loading_state_ GUARDED_BY_BROWSER_THREAD(
      content::BrowserThread::UI) = LoadingState::kNotLoading;

  // Details of the navigation that committed the current document of the
  // primary main frame. Reflected on the page node while no navigation is
  // pending.
  NavigationDetails current_navigation_
      GUARDED_BY_BROWSER_THREAD(content::BrowserThread::UI);

  // When the current document of the primary main frame committed. Used to
  // detect client redirects. Unset until the first commit.
  std::optional<base::TimeTicks> current_document_commit_time_
      GUARDED_BY_BROWSER_THREAD(content::BrowserThread::UI);

  // Pending primary main frame cross-document navigations, in the order they
  // started. The page node reflects the most recently started one.
  std::vector<NavigationDetails> pending_navigations_
      GUARDED_BY_BROWSER_THREAD(content::BrowserThread::UI);
};

// static
constexpr base::TimeDelta
    PageLoadTrackerDecorator::kWaitingForNavigationTimeout;
constexpr base::TimeDelta PageLoadTrackerDecorator::kLoadedAndIdlingTimeout;
constexpr base::TimeDelta PageLoadTrackerDecorator::kWaitingForIdleTimeout;

PageLoadTrackerDecorator::PageLoadTrackerDecorator() {
  // Ensure the timeouts make sense relative to each other.
  static_assert(kWaitingForIdleTimeout > kLoadedAndIdlingTimeout,
                "timeouts must be well ordered");
}

PageLoadTrackerDecorator::~PageLoadTrackerDecorator() = default;

void PageLoadTrackerDecorator::OnNetworkAlmostIdleChanged(
    const FrameNode* frame_node) {
  UpdateLoadIdleStateFrame(FrameNodeImpl::FromNode(frame_node));
}

void PageLoadTrackerDecorator::OnPassedToGraph(Graph* graph) {
  RegisterObservers(graph);
  graph->GetNodeDataDescriberRegistry()->RegisterDescriber(this,
                                                           kDescriberName);
}

void PageLoadTrackerDecorator::OnTakenFromGraph(Graph* graph) {
  CHECK(graph->GetAllPageNodes().empty());
  graph->GetNodeDataDescriberRegistry()->UnregisterDescriber(this);
  UnregisterObservers(graph);
}

base::DictValue PageLoadTrackerDecorator::DescribePageNodeData(
    const PageNode* page_node) const {
  base::DictValue ret;

  PageNodeImpl* page_node_impl = PageNodeImpl::FromNode(page_node);
  if (!Data::Exists(page_node_impl)) {
    return ret;
  }

  Data& data = Data::Get(page_node_impl);
  data.Describe(&ret);

  return ret;
}

void PageLoadTrackerDecorator::OnPageNodeAdded(const PageNode* page_node) {
  WebContentsObserver::GetOrCreate(page_node);
}

void PageLoadTrackerDecorator::OnMainThreadTaskLoadIsLow(
    const ProcessNode* process_node) {
  UpdateLoadIdleStateProcess(ProcessNodeImpl::FromNode(process_node));
}

// static
void PageLoadTrackerDecorator::SetTickClockForTesting(
    const base::TickClock* tick_clock) {
  g_tick_clock_for_testing = tick_clock;
}

void PageLoadTrackerDecorator::RegisterObservers(Graph* graph) {
  // This observer presumes that it's been added before any nodes exist in the
  // graph.
  // TODO(chrisha): Add graph introspection functions to Graph.
  DCHECK(graph->HasOnlySystemNode());
  graph->AddFrameNodeObserver(this);
  graph->AddPageNodeObserver(this);
  graph->AddProcessNodeObserver(this);
}

void PageLoadTrackerDecorator::UnregisterObservers(Graph* graph) {
  graph->RemoveFrameNodeObserver(this);
  graph->RemovePageNodeObserver(this);
  graph->RemoveProcessNodeObserver(this);
}

void PageLoadTrackerDecorator::UpdateLoadIdleStateFrame(
    FrameNodeImpl* frame_node) {
  // Only main frames are relevant in the load idle state.
  if (!frame_node->IsMainFrame())
    return;

  // Update the load idle state of the page associated with this frame.
  auto* page_node = frame_node->page_node();
  if (!page_node)
    return;
  UpdateLoadIdleStatePage(page_node);
}

// static
void PageLoadTrackerDecorator::UpdateLoadIdleStatePage(
    PageNodeImpl* page_node) {
  // Once the cycle is complete state transitions are no longer tracked for this
  // page. When this occurs the backing data store is deleted.
  if (!Data::Exists(page_node)) {
    return;
  }

  Data& data = Data::Get(page_node);

  // Cancel any ongoing timers. A new timer will be set if necessary.
  data.timer_.Stop();
  const base::TimeTicks now = base::TimeTicks::Now();

  // If this is a new load, set the start time.
  if (data.loading_started_.is_null()) {
    DCHECK_EQ(data.load_idle_state(), LoadIdleState::kWaitingForNavigation);
    data.loading_started_ = now;
  }

  // Determine if the overall timeout has fired.
  if ((data.load_idle_state() == LoadIdleState::kLoadedNotIdling ||
       data.load_idle_state() == LoadIdleState::kLoadedAndIdling) &&
      (now - data.loading_stopped_) >= kWaitingForIdleTimeout) {
    TransitionToLoadedAndIdle(page_node);
    return;
  }

  // Otherwise do normal state transitions.
  switch (data.load_idle_state()) {
    case LoadIdleState::kWaitingForNavigation: {
      if (now - data.loading_started_ >= kWaitingForNavigationTimeout) {
        data.SetLoadIdleState(page_node,
                              LoadIdleState::kWaitingForNavigationTimedOut);
      }

      [[fallthrough]];
    }

    case LoadIdleState::kWaitingForNavigationTimedOut: {
      if (data.did_commit_) {
        data.SetLoadIdleState(page_node, LoadIdleState::kLoading);
        return;
      }

      if (!data.is_loading_) {
        // Transition to kLoadedAndIdle when load stops without committing a
        // page change.
        TransitionToLoadedAndIdle(page_node);
        return;
      }

      // Schedule a state update to transition to
      // |kWaitingForNavigationTimedOut| when the page has been waiting for the
      // page change commit for too long.
      if (data.load_idle_state() == LoadIdleState::kWaitingForNavigation) {
        ScheduleDelayedUpdateLoadIdleStatePage(
            page_node, now,
            data.loading_started_ + kWaitingForNavigationTimeout);
      }

      return;
    }

    case LoadIdleState::kLoading: {
      if (data.is_loading_) {
        // DidStopLoading() was not invoked yet.
        return;
      }
      // DidStartLoading() -> PrimaryPageChanged() -> DidStopLoading() were all
      // invoked. Wait for the page to become idle.
      data.SetLoadIdleState(page_node, LoadIdleState::kLoadedNotIdling);
      data.loading_stopped_ = now;
      // Let the kLoadedNotIdling state transition evaluate, allowing an
      // immediate transition to kLoadedAndIdling if the page is already idling.
      [[fallthrough]];
    }

    case LoadIdleState::kLoadedNotIdling: {
      if (!IsIdling(page_node)) {
        // Schedule a state update to transition to |kLoadedAndIdle| when the
        // page has been loaded but not idling for too long.
        ScheduleDelayedUpdateLoadIdleStatePage(
            page_node, now, data.loading_stopped_ + kWaitingForIdleTimeout);
        return;
      }

      data.SetLoadIdleState(page_node, LoadIdleState::kLoadedAndIdling);
      data.idling_started_ = now;
      [[fallthrough]];
    }

    case LoadIdleState::kLoadedAndIdling: {
      if (!IsIdling(page_node)) {
        // If the page is not still idling then transition back a state.
        data.SetLoadIdleState(page_node, LoadIdleState::kLoadedNotIdling);
        // Schedule a state update to transition to |kLoadedAndIdle| when the
        // page has been loaded but not idling for too long.
        ScheduleDelayedUpdateLoadIdleStatePage(
            page_node, now, data.loading_stopped_ + kWaitingForIdleTimeout);
        return;
      }

      if (now - data.idling_started_ >= kLoadedAndIdlingTimeout) {
        // Idling has been happening long enough so make the last state
        // transition.
        TransitionToLoadedAndIdle(page_node);
        return;
      }

      // Schedule a state update to transition to |kLoadedAndIdle| when the page
      // has been idling long enough to be considered "loaded and idle".
      ScheduleDelayedUpdateLoadIdleStatePage(
          page_node, now, data.idling_started_ + kLoadedAndIdlingTimeout);
      return;
    }

    // This should never occur.
    case LoadIdleState::kLoadedAndIdle:
      NOTREACHED();
  }

  // All paths of the switch statement return.
  NOTREACHED();
}

// static
void PageLoadTrackerDecorator::ScheduleDelayedUpdateLoadIdleStatePage(
    PageNodeImpl* page_node,
    base::TimeTicks now,
    base::TimeTicks delayed_run_time) {
  DCHECK_GE(delayed_run_time, now);

  // |timer| is owned by |page_node| indirectly through |data|. Because of that,
  // the |timer| will be canceled if |page_node| is deleted, making the use of
  // Unretained() safe.
  Data& data = Data::Get(page_node);
  data.timer_.Start(
      FROM_HERE, delayed_run_time - now,
      base::BindRepeating(&PageLoadTrackerDecorator::UpdateLoadIdleStatePage,
                          base::Unretained(page_node)));
}

void PageLoadTrackerDecorator::UpdateLoadIdleStateProcess(
    ProcessNodeImpl* process_node) {
  for (FrameNodeImpl* frame_node : process_node->frame_nodes()) {
    UpdateLoadIdleStateFrame(frame_node);
  }
}

// static
void PageLoadTrackerDecorator::TransitionToLoadedAndIdle(
    PageNodeImpl* page_node) {
  Data& data = Data::Get(page_node);
  data.SetLoadIdleState(page_node, LoadIdleState::kLoadedAndIdle);
  // Destroy the metadata as there are no more transitions possible. The
  // machinery will start up again if a navigation occurs.
  Data::Destroy(page_node);
}

// static
bool PageLoadTrackerDecorator::IsIdling(const PageNodeImpl* page_node) {
  // Get the frame node for the main frame associated with this page.
  const FrameNodeImpl* main_frame_node = page_node->primary_main_frame_node();
  if (!main_frame_node)
    return false;

  // Get the process node associated with this main frame.
  const auto* process_node = main_frame_node->process_node();
  if (!process_node)
    return false;

  // Note that it's possible for one misbehaving frame hosted in the same
  // process as this page's main frame to keep the main thread task low high.
  // In this case the IsIdling signal will be delayed, despite the task load
  // associated with this page's main frame actually being low. In the case
  // of session restore this is mitigated by having a timeout while waiting for
  // this signal.
  return main_frame_node->GetNetworkAlmostIdle() &&
         process_node->GetMainThreadTaskLoadIsLow();
}

}  // namespace performance_manager

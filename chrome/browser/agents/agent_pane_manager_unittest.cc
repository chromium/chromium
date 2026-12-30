// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_pane_manager.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_pane_host.h"
#include "chrome/browser/pwc/privileged_web_contents.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/mojom/manifest.mojom.h"
#include "extensions/common/mojom/view_type.mojom.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/display/test/test_screen.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace agents {
namespace {

using ::testing::_;
using ::testing::ElementsAre;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;

class ConfigurableTabStripModelDelegate : public TestTabStripModelDelegate {
 public:
  void set_editable(bool editable) { editable_ = editable; }

  bool IsTabStripEditable() override { return editable_; }

 private:
  bool editable_ = true;
};

class FakeAgentPaneHost : public AgentPaneHost {
 public:
  struct Event {
    enum class Kind { kDetach, kSync };
    Kind kind;
    uintptr_t web_contents_addr = 0;
    size_t sequence_index = 0;
    AgentPaneFocusBehavior focus_behavior = AgentPaneFocusBehavior::kPreserve;
  };

  FakeAgentPaneHost(ui::UnownedUserDataHost& host, size_t* next_seq)
      : AgentPaneHost(host), next_seq_(next_seq) {}
  ~FakeAgentPaneHost() override = default;

  void DetachPaneWebContents(content::WebContents* web_contents) override {
    events.push_back(
        {.kind = Event::Kind::kDetach,
         .web_contents_addr = reinterpret_cast<uintptr_t>(web_contents),
         .sequence_index = (*next_seq_)++});
  }

  void SyncSidePanelToActiveTab(
      AgentPaneFocusBehavior focus_behavior) override {
    events.push_back({.kind = Event::Kind::kSync,
                      .sequence_index = (*next_seq_)++,
                      .focus_behavior = focus_behavior});
  }

  bool IsDisplayingPane(std::string_view pane_id) const override {
    return displayed_pane_id == pane_id;
  }

  bool IsPaneShadowed(std::string_view pane_id) const override { return false; }

  void Clear() { events.clear(); }

  std::string displayed_pane_id;
  std::vector<Event> events;

 private:
  const raw_ptr<size_t> next_seq_;
};

class ScopedTestScreen : public display::test::TestScreen {
 public:
  explicit ScopedTestScreen(const gfx::Rect& work_area)
      : display::test::TestScreen(/*create_display=*/false,
                                  /*register_screen=*/false) {
    display::Display display(1, work_area);
    display.set_work_area(work_area);
    ProcessDisplayChanged(display, /*is_primary=*/true);
    previous_screen_ = display::Screen::SetScreenInstance(nullptr);
    display::Screen::SetScreenInstance(this);
  }

  ~ScopedTestScreen() override {
    display::Screen::SetScreenInstance(nullptr);
    if (previous_screen_) {
      display::Screen::SetScreenInstance(previous_screen_);
    }
  }

 private:
  raw_ptr<display::Screen> previous_screen_ = nullptr;
};

class FakeBaseWindow : public ui::BaseWindow {
 public:
  FakeBaseWindow() = default;
  ~FakeBaseWindow() = default;

  bool IsActive() const override { return shown_; }
  bool IsMaximized() const override { return false; }
  bool IsMinimized() const override { return false; }
  bool IsFullscreen() const override { return false; }
  gfx::NativeWindow GetNativeWindow() const override {
    return gfx::NativeWindow();
  }
  gfx::Rect GetRestoredBounds() const override { return bounds_; }
  ui::mojom::WindowShowState GetRestoredState() const override {
    return ui::mojom::WindowShowState::kNormal;
  }
  gfx::Rect GetBounds() const override { return bounds_; }
  void Show() override {
    shown_ = true;
    ++show_count_;
  }
  void ShowInactive() override { shown_ = true; }
  void Hide() override { shown_ = false; }
  bool IsVisible() const override { return shown_; }
  void SetBounds(const gfx::Rect& bounds) override { bounds_ = bounds; }
  void Close() override { shown_ = false; }
  void Activate() override { shown_ = true; }
  void Deactivate() override {}
  void Maximize() override {}
  void Minimize() override {}
  void Restore() override {}
  void FlashFrame(bool flash) override {}
  ui::ZOrderLevel GetZOrderLevel() const override {
    return ui::ZOrderLevel::kFloatingWindow;
  }
  void SetZOrderLevel(ui::ZOrderLevel order) override {}

  int show_count() const { return show_count_; }

 private:
  bool shown_ = false;
  int show_count_ = 0;
  gfx::Rect bounds_;
};

struct TestWindow {
  explicit TestWindow(
      Profile* profile,
      size_t* next_seq,
      BrowserWindowInterface::Type type = BrowserWindowInterface::TYPE_NORMAL)
      : session_id(SessionID::NewUnique()),
        tab_strip_model(&delegate, profile),
        pane_host(browser.GetUnownedUserDataHost(), next_seq) {
    ON_CALL(browser, GetProfile()).WillByDefault(Return(profile));
    ON_CALL(std::as_const(browser), GetProfile())
        .WillByDefault(Return(profile));
    ON_CALL(browser, GetType()).WillByDefault(Return(type));
    ON_CALL(browser, GetSessionID()).WillByDefault(ReturnRef(session_id));
    ON_CALL(browser, GetWindow()).WillByDefault(Return(&base_window));
    ON_CALL(std::as_const(browser), GetWindow())
        .WillByDefault(Return(&base_window));
    ON_CALL(browser, GetTabStripModel())
        .WillByDefault(Return(&tab_strip_model));
    ON_CALL(std::as_const(browser), GetTabStripModel())
        .WillByDefault(Return(&tab_strip_model));
    ON_CALL(browser, RegisterBrowserDidClose(_))
        .WillByDefault(
            [this](BrowserWindowInterface::BrowserDidCloseCallback callback) {
              return did_close_callbacks_.Add(std::move(callback));
            });
    delegate.SetBrowserWindowInterface(&browser);
  }

  ~TestWindow() {
    tab_strip_model.CloseAllTabs();
    CloseBrowser();
  }

  void CloseBrowser() {
    if (browser_closed_) {
      return;
    }
    browser_closed_ = true;
    did_close_callbacks_.Notify(&browser);
  }

  tabs::TabInterface* AppendTab(Profile* profile) {
    auto tab = std::make_unique<tabs::TabModel>(
        content::WebContents::Create(
            content::WebContents::CreateParams(profile)),
        &tab_strip_model);
    tabs::TabInterface* raw_tab = tab.get();
    tab_strip_model.AppendTab(std::move(tab), /*foreground=*/true);
    return raw_tab;
  }

  SessionID session_id;
  FakeBaseWindow base_window;
  NiceMock<MockBrowserWindowInterface> browser;
  ConfigurableTabStripModelDelegate delegate;
  TabStripModel tab_strip_model;
  // Declared after `browser` so `ScopedUnownedUserData` unregisters before
  // `browser`'s `UnownedUserDataHost` is destroyed.
  FakeAgentPaneHost pane_host;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)>
      did_close_callbacks_;
  bool browser_closed_ = false;
};

class RecordingObserver : public AgentPaneManager::Observer {
 public:
  explicit RecordingObserver(size_t* next_seq) : next_seq_(next_seq) {}

  void OnPaneCreated(const AgentPaneInfo& pane) override {
    created_panes.push_back(pane);
    created_sequence_indices.push_back((*next_seq_)++);
  }

  void OnPanePresentationChanged(
      const AgentPanePresentationChange& change) override {
    changes.push_back(change);
    change_sequence_indices.push_back((*next_seq_)++);
  }

  void OnPaneConversationChanged(const AgentPaneInfo& pane) override {
    conversation_changes.push_back(pane);
    conversation_change_sequence_indices.push_back((*next_seq_)++);
  }

  void Clear() {
    created_panes.clear();
    created_sequence_indices.clear();
    changes.clear();
    change_sequence_indices.clear();
    conversation_changes.clear();
    conversation_change_sequence_indices.clear();
  }

  std::vector<AgentPaneInfo> created_panes;
  std::vector<size_t> created_sequence_indices;
  std::vector<AgentPanePresentationChange> changes;
  std::vector<size_t> change_sequence_indices;
  std::vector<AgentPaneInfo> conversation_changes;
  std::vector<size_t> conversation_change_sequence_indices;

 private:
  const raw_ptr<size_t> next_seq_;
};

class AgentPaneManagerTest : public testing::Test {
 protected:
  AgentPaneManagerTest()
      : AgentPaneManagerTest(base::test::TaskEnvironment::TimeSource::DEFAULT) {
  }

  explicit AgentPaneManagerTest(
      base::test::TaskEnvironment::TimeSource time_source)
      : task_environment_(time_source),
        profile_(std::make_unique<TestingProfile>()),
        observer_(&next_seq_) {
    AddAgent(kAgentA, GURL("https://agent-a.example/home"));
    AddAgent(kAgentB, GURL("https://agent-b.example/"));
    manager_ = std::make_unique<AgentPaneManager>(
        profile_.get(),
        base::BindRepeating(&AgentPaneManagerTest::LookupAgent,
                            base::Unretained(this)),
        base::BindRepeating(&AgentPaneManagerTest::CreateFakeFloatingWindow,
                            base::Unretained(this)));
    manager_->AddObserver(&observer_);
  }

  ~AgentPaneManagerTest() override {
    ResetManager();
    floating_windows_.clear();
  }

  void ResetManager() {
    if (manager_) {
      manager_->RemoveObserver(&observer_);
      manager_.reset();
    }
  }

  void FlushObserverNotifications() {
    base::test::TestFuture<void> flushed;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, flushed.GetCallback());
    ASSERT_TRUE(flushed.Wait());
  }

  void FlushAndClearObserver() {
    FlushObserverNotifications();
    observer_.Clear();
  }

  void AddAgent(const extensions::ExtensionId& id, const GURL& website_url) {
    Agent agent(id);
    agent.website_url = website_url;
    agents_.insert_or_assign(id, std::move(agent));
  }

  void SetAgentConversations(const extensions::ExtensionId& id,
                             std::vector<std::string> conversation_ids) {
    auto it = agents_.find(id);
    ASSERT_NE(it, agents_.end());
    it->second.conversations.clear();
    for (std::string& conversation_id : conversation_ids) {
      Agent::Conversation conversation;
      conversation.id = std::move(conversation_id);
      it->second.conversations.push_back(std::move(conversation));
    }
  }

  void SetConversationTaskActive(const extensions::ExtensionId& id,
                                 const std::string& conv_id,
                                 bool active) {
    auto it = agents_.find(id);
    ASSERT_NE(it, agents_.end());
    Agent& agent = it->second;
    auto conv_it = std::ranges::find(agent.conversations, conv_id,
                                     &Agent::Conversation::id);
    if (conv_it == agent.conversations.end()) {
      Agent::Conversation conv;
      conv.id = conv_id;
      agent.conversations.push_back(std::move(conv));
      conv_it = std::prev(agent.conversations.end());
    }
    if (active) {
      Agent::Conversation::Task task;
      task.title = u"Active task";
      conv_it->active_task = std::move(task);
    } else {
      conv_it->active_task.reset();
    }
  }

  const Agent* LookupAgent(const extensions::ExtensionId& id) const {
    auto it = agents_.find(id);
    return it == agents_.end() ? nullptr : &it->second;
  }

  BrowserWindowInterface* CreateFakeFloatingWindow(Profile* profile,
                                                   const gfx::Rect& bounds) {
    last_pip_bounds_requested_ = bounds;
    if (fail_next_floating_window_) {
      fail_next_floating_window_ = false;
      return nullptr;
    }
    auto window = std::make_unique<TestWindow>(
        profile, &next_seq_, BrowserWindowInterface::TYPE_FLOATING);
    if (!bounds.IsEmpty()) {
      window->base_window.SetBounds(bounds);
    }
    BrowserWindowInterface* raw = &window->browser;
    floating_windows_.push_back(std::move(window));
    return raw;
  }

  void set_fail_next_floating_window(bool fail) {
    fail_next_floating_window_ = fail;
  }
  const std::vector<std::unique_ptr<TestWindow>>& floating_windows() const {
    return floating_windows_;
  }
  const gfx::Rect& last_pip_bounds_requested() const {
    return last_pip_bounds_requested_;
  }

  void FastForwardBy(base::TimeDelta delta) {
    task_environment_.FastForwardBy(delta);
  }

  TestingProfile* profile() { return profile_.get(); }
  AgentPaneManager* manager() { return manager_.get(); }
  RecordingObserver& observer() { return observer_; }
  size_t* next_seq() { return &next_seq_; }

  const extensions::ExtensionId kAgentA = std::string(32, 'a');
  const extensions::ExtensionId kAgentB = std::string(32, 'b');

 private:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
  std::unique_ptr<TestingProfile> profile_;
  base::flat_map<extensions::ExtensionId, Agent> agents_;
  size_t next_seq_ = 0;
  bool fail_next_floating_window_ = false;
  gfx::Rect last_pip_bounds_requested_;
  std::vector<std::unique_ptr<TestWindow>> floating_windows_;
  RecordingObserver observer_;
  std::unique_ptr<AgentPaneManager> manager_;
};

TEST_F(AgentPaneManagerTest, CreatePaneCobrowseExtensionAndDeclaredOrigin) {
  SetAgentConversations(kAgentA, {"conv-1"});
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  tabs::TabInterface* tab2 = window.AppendTab(profile());

  CreatePaneOptions ext_options;
  ext_options.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
  ext_options.mode = AgentPaneMode::kCobrowse;
  ext_options.target_tabs = {tab1->GetHandle(), tab1->GetHandle()};
  ext_options.conversation_id = "conv-1";

  auto result = manager()->CreatePane(kAgentA, std::move(ext_options));
  ASSERT_TRUE(result.has_value()) << result.error();
  const AgentPaneInfo& pane = *result;

  EXPECT_FALSE(pane.pane_id.empty());
  EXPECT_EQ(kAgentA, pane.agent_id);
  EXPECT_EQ("conv-1", pane.conversation_id);
  EXPECT_EQ(GURL("chrome-extension://" + kAgentA + "/panel.html"), pane.url);
  EXPECT_EQ(AgentPaneMode::kCobrowse, pane.mode);
  EXPECT_EQ(window.session_id, pane.window_id);
  EXPECT_THAT(pane.target_tabs, ElementsAre(tab1->GetHandle()));

  content::WebContents* wc = manager()->GetWebContents(pane.pane_id);
  ASSERT_NE(nullptr, wc);
  EXPECT_EQ(extensions::mojom::ViewType::kTabContents,
            extensions::GetViewType(wc));
  EXPECT_EQ(pane, manager()->GetPane(pane.pane_id));
  EXPECT_EQ(pane, manager()->GetPaneForWebContents(wc));
  EXPECT_EQ(pane, manager()->GetBoundPaneForTab(tab1->GetHandle()));
  EXPECT_EQ(std::nullopt, manager()->GetBoundPaneForTab(tab2->GetHandle()));

  // Host sync occurs synchronously; pure `OnPaneCreated` observation is posted
  // asynchronously so observers cannot re-enter `AgentPaneManager`.
  ASSERT_EQ(1u, window.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window.pane_host.events[0].kind);
  EXPECT_TRUE(observer().created_panes.empty());
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().created_panes.size());
  EXPECT_EQ(pane, observer().created_panes[0]);
  EXPECT_LT(window.pane_host.events[0].sequence_index,
            observer().created_sequence_indices[0]);

  // Same-origin HTTPS URL matching `website_url` is also allowed.
  CreatePaneOptions web_options;
  web_options.url = GURL("https://agent-a.example/chat/42");
  web_options.mode = AgentPaneMode::kCobrowse;
  web_options.target_tabs = {tab2->GetHandle()};
  auto web_result = manager()->CreatePane(kAgentA, std::move(web_options));
  ASSERT_TRUE(web_result.has_value()) << web_result.error();
  EXPECT_EQ(AgentPaneMode::kCobrowse, web_result->mode);
  EXPECT_EQ(web_result.value(),
            manager()->GetBoundPaneForTab(tab2->GetHandle()));
}

TEST_F(AgentPaneManagerTest, CreatePaneHiddenAndRejectsInvalidInputs) {
  TestWindow window1(profile(), next_seq());
  TestWindow window2(profile(), next_seq());
  TestWindow popup_window(profile(), next_seq(),
                          BrowserWindowInterface::TYPE_POPUP);
  tabs::TabInterface* w1_tab = window1.AppendTab(profile());
  tabs::TabInterface* w2_tab = window2.AppendTab(profile());
  tabs::TabInterface* popup_tab = popup_window.AppendTab(profile());

  // Hidden pane succeeds with no window or target tabs.
  CreatePaneOptions hidden_options;
  hidden_options.url = GURL("chrome-extension://" + kAgentA + "/hidden.html");
  hidden_options.mode = AgentPaneMode::kHidden;
  auto hidden_result =
      manager()->CreatePane(kAgentA, std::move(hidden_options));
  ASSERT_TRUE(hidden_result.has_value()) << hidden_result.error();
  EXPECT_EQ(AgentPaneMode::kHidden, hidden_result->mode);
  EXPECT_EQ(std::nullopt, hidden_result->window_id);
  EXPECT_TRUE(hidden_result->target_tabs.empty());
  EXPECT_NE(nullptr, manager()->GetWebContents(hidden_result->pane_id));

  // Unknown agent.
  {
    CreatePaneOptions opts;
    opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
    opts.mode = AgentPaneMode::kHidden;
    EXPECT_FALSE(
        manager()->CreatePane("unknown-agent", std::move(opts)).has_value());
  }

  // Disallowed URLs (other extension, other HTTPS origin, javascript:).
  for (const GURL& bad_url :
       {GURL("chrome-extension://" + kAgentB + "/panel.html"),
        GURL("https://evil.example/"), GURL("javascript:alert(1)")}) {
    CreatePaneOptions opts;
    opts.url = bad_url;
    opts.mode = AgentPaneMode::kHidden;
    EXPECT_FALSE(manager()->CreatePane(kAgentA, std::move(opts)).has_value())
        << bad_url;
  }

  // Cobrowse without target tabs, across windows, popup, or non-editable.
  {
    CreatePaneOptions opts;
    opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
    opts.mode = AgentPaneMode::kCobrowse;
    EXPECT_FALSE(manager()->CreatePane(kAgentA, std::move(opts)).has_value());
  }
  {
    CreatePaneOptions opts;
    opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
    opts.mode = AgentPaneMode::kCobrowse;
    opts.target_tabs = {w1_tab->GetHandle(), w2_tab->GetHandle()};
    EXPECT_FALSE(manager()->CreatePane(kAgentA, std::move(opts)).has_value());
  }
  {
    CreatePaneOptions opts;
    opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
    opts.mode = AgentPaneMode::kCobrowse;
    opts.target_tabs = {popup_tab->GetHandle()};
    EXPECT_FALSE(manager()->CreatePane(kAgentA, std::move(opts)).has_value());
  }
  {
    CreatePaneOptions opts;
    opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
    opts.mode = AgentPaneMode::kHidden;
    opts.target_tabs = {w1_tab->GetHandle()};
    EXPECT_FALSE(manager()->CreatePane(kAgentA, std::move(opts)).has_value());
  }
  {
    window1.delegate.set_editable(false);
    CreatePaneOptions opts;
    opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
    opts.mode = AgentPaneMode::kCobrowse;
    opts.target_tabs = {w1_tab->GetHandle()};
    EXPECT_FALSE(manager()->CreatePane(kAgentA, std::move(opts)).has_value());
    window1.delegate.set_editable(true);
  }
}

TEST_F(AgentPaneManagerTest, BindToTabsDisplacesAndSequencesHostCalls) {
  TestWindow window1(profile(), next_seq());
  TestWindow window2(profile(), next_seq());
  tabs::TabInterface* tab1 = window1.AppendTab(profile());
  tabs::TabInterface* tab2 = window1.AppendTab(profile());
  tabs::TabInterface* tab3 = window2.AppendTab(profile());

  CreatePaneOptions opts_a;
  opts_a.url = GURL("chrome-extension://" + kAgentA + "/a.html");
  opts_a.mode = AgentPaneMode::kCobrowse;
  opts_a.target_tabs = {tab1->GetHandle(), tab2->GetHandle()};
  auto pane_a = manager()->CreatePane(kAgentA, std::move(opts_a));
  ASSERT_TRUE(pane_a.has_value());
  content::WebContents* wc_a = manager()->GetWebContents(pane_a->pane_id);
  ASSERT_NE(nullptr, wc_a);

  FlushAndClearObserver();
  window1.pane_host.Clear();

  // Agent B claims `tab1` — pane A keeps `tab2` (so no detach) and gets
  // `kBindingReplaced`, while `window1`'s host syncs before observers fire.
  CreatePaneOptions opts_b;
  opts_b.url = GURL("chrome-extension://" + kAgentB + "/b.html");
  opts_b.mode = AgentPaneMode::kCobrowse;
  opts_b.target_tabs = {tab1->GetHandle()};
  auto pane_b = manager()->CreatePane(kAgentB, std::move(opts_b));
  ASSERT_TRUE(pane_b.has_value());

  ASSERT_EQ(1u, window1.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window1.pane_host.events[0].kind);
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_LT(window1.pane_host.events[0].sequence_index,
            observer().change_sequence_indices[0]);
  EXPECT_EQ(pane_a->pane_id, observer().changes[0].pane_id);
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kBindingReplaced,
            observer().changes[0].reason);
  EXPECT_THAT(observer().changes[0].pane.target_tabs,
              ElementsAre(tab2->GetHandle()));

  // Agent B rebinds to `[tab1, tab2]` — pane A loses its last tab and becomes
  // `kHidden`: host detaches `wc_a`, then syncs, then observers fire.
  FlushAndClearObserver();
  window1.pane_host.Clear();
  auto rebind_b = manager()->BindToTabs(kAgentB, pane_b->pane_id,
                                        {tab1->GetHandle(), tab2->GetHandle()});
  ASSERT_TRUE(rebind_b.has_value()) << rebind_b.error();
  EXPECT_THAT(rebind_b->target_tabs,
              ElementsAre(tab1->GetHandle(), tab2->GetHandle()));

  ASSERT_EQ(2u, window1.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kDetach,
            window1.pane_host.events[0].kind);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(wc_a),
            window1.pane_host.events[0].web_contents_addr);
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window1.pane_host.events[1].kind);
  FlushObserverNotifications();
  ASSERT_EQ(2u, observer().changes.size());
  EXPECT_LT(window1.pane_host.events[1].sequence_index,
            observer().change_sequence_indices[0]);
  EXPECT_EQ(pane_a->pane_id, observer().changes[0].pane_id);
  EXPECT_EQ(AgentPaneMode::kHidden, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kBindingReplaced,
            observer().changes[0].reason);
  EXPECT_EQ(std::nullopt, observer().changes[0].pane.window_id);
  EXPECT_EQ(wc_a, manager()->GetWebContents(pane_a->pane_id));
  EXPECT_EQ(pane_b->pane_id, observer().changes[1].pane_id);
  EXPECT_EQ(AgentPaneChangeReason::kApi, observer().changes[1].reason);

  // Migrating pane B to `window2` detaches from `window1`, then syncs both
  // windows without reloading `wc_b`.
  FlushAndClearObserver();
  window1.pane_host.Clear();
  window2.pane_host.Clear();
  content::WebContents* wc_b = manager()->GetWebContents(pane_b->pane_id);
  auto migrate_b =
      manager()->BindToTabs(kAgentB, pane_b->pane_id, {tab3->GetHandle()});
  ASSERT_TRUE(migrate_b.has_value()) << migrate_b.error();
  EXPECT_EQ(window2.session_id, migrate_b->window_id);
  EXPECT_EQ(wc_b, manager()->GetWebContents(pane_b->pane_id));
  ASSERT_EQ(2u, window1.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kDetach,
            window1.pane_host.events[0].kind);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(wc_b),
            window1.pane_host.events[0].web_contents_addr);
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window1.pane_host.events[1].kind);
  ASSERT_EQ(1u, window2.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window2.pane_host.events[0].kind);
  EXPECT_LT(window1.pane_host.events[0].sequence_index,
            window2.pane_host.events[0].sequence_index);

  // Passing empty target tabs detaches from `window2`, syncs, and hides.
  FlushAndClearObserver();
  window2.pane_host.Clear();
  auto hide_b = manager()->BindToTabs(kAgentB, pane_b->pane_id, {});
  ASSERT_TRUE(hide_b.has_value());
  EXPECT_EQ(AgentPaneMode::kHidden, hide_b->mode);
  EXPECT_EQ(std::nullopt, hide_b->window_id);
  EXPECT_EQ(wc_b, manager()->GetWebContents(pane_b->pane_id));
  ASSERT_EQ(2u, window2.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kDetach,
            window2.pane_host.events[0].kind);
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window2.pane_host.events[1].kind);

  // Cross-agent binding is rejected.
  EXPECT_FALSE(manager()
                   ->BindToTabs(kAgentA, pane_b->pane_id, {tab3->GetHandle()})
                   .has_value());
}

TEST_F(AgentPaneManagerTest, ClosePaneGetPanesFilteringAndRemovePanesForAgent) {
  SetAgentConversations(kAgentA, {"conv-a", "conv-b"});
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  tabs::TabInterface* tab2 = window.AppendTab(profile());

  CreatePaneOptions opts_a1;
  opts_a1.url = GURL("chrome-extension://" + kAgentA + "/1.html");
  opts_a1.mode = AgentPaneMode::kCobrowse;
  opts_a1.target_tabs = {tab1->GetHandle()};
  opts_a1.conversation_id = "conv-a";
  auto pane_a1 = manager()->CreatePane(kAgentA, std::move(opts_a1));
  ASSERT_TRUE(pane_a1.has_value());
  content::WebContents* wc_a1 = manager()->GetWebContents(pane_a1->pane_id);

  CreatePaneOptions opts_a2;
  opts_a2.url = GURL("chrome-extension://" + kAgentA + "/2.html");
  opts_a2.mode = AgentPaneMode::kHidden;
  opts_a2.conversation_id = "conv-b";
  auto pane_a2 = manager()->CreatePane(kAgentA, std::move(opts_a2));
  ASSERT_TRUE(pane_a2.has_value());

  CreatePaneOptions opts_b1;
  opts_b1.url = GURL("chrome-extension://" + kAgentB + "/1.html");
  opts_b1.mode = AgentPaneMode::kCobrowse;
  opts_b1.target_tabs = {tab2->GetHandle()};
  auto pane_b1 = manager()->CreatePane(kAgentB, std::move(opts_b1));
  ASSERT_TRUE(pane_b1.has_value());

  PaneFilter by_agent;
  by_agent.agent_id = kAgentA;
  auto agent_a_panes = manager()->GetPanes(by_agent);
  ASSERT_EQ(2u, agent_a_panes.size());
  EXPECT_EQ(pane_a1->pane_id, agent_a_panes[0].pane_id);
  EXPECT_EQ(pane_a2->pane_id, agent_a_panes[1].pane_id);

  PaneFilter by_conv;
  by_conv.conversation_id = "conv-b";
  auto conv_panes = manager()->GetPanes(by_conv);
  ASSERT_EQ(1u, conv_panes.size());
  EXPECT_EQ(pane_a2->pane_id, conv_panes[0].pane_id);

  PaneFilter by_tab;
  by_tab.target_tab = tab1->GetHandle();
  auto tab_panes = manager()->GetPanes(by_tab);
  ASSERT_EQ(1u, tab_panes.size());
  EXPECT_EQ(pane_a1->pane_id, tab_panes[0].pane_id);

  // Closing a docked pane detaches from host, destroys contents, syncs host,
  // then posts observer notification.
  EXPECT_FALSE(manager()->ClosePane(kAgentB, pane_a1->pane_id).has_value());
  FlushAndClearObserver();
  window.pane_host.Clear();
  EXPECT_TRUE(manager()->ClosePaneFromUserAction(pane_a1->pane_id));
  EXPECT_FALSE(manager()->ClosePaneFromUserAction(pane_a1->pane_id));
  EXPECT_EQ(std::nullopt, manager()->GetPane(pane_a1->pane_id));
  ASSERT_EQ(2u, window.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kDetach,
            window.pane_host.events[0].kind);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(wc_a1),
            window.pane_host.events[0].web_contents_addr);
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window.pane_host.events[1].kind);
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_LT(window.pane_host.events[1].sequence_index,
            observer().change_sequence_indices[0]);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kUserAction, observer().changes[0].reason);

  // Removing agent A closes its remaining hidden pane while preserving agent B.
  FlushAndClearObserver();
  manager()->RemovePanesForAgent(kAgentA);
  EXPECT_TRUE(manager()->GetPanes(by_agent).empty());
  EXPECT_EQ(1u, manager()->GetPanes(PaneFilter()).size());
  EXPECT_TRUE(manager()->GetPane(pane_b1->pane_id).has_value());
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(pane_a2->pane_id, observer().changes[0].pane_id);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kApi, observer().changes[0].reason);

  // Closing agent B via API emits `kApi`.
  FlushAndClearObserver();
  EXPECT_TRUE(manager()->ClosePane(kAgentB, pane_b1->pane_id).has_value());
  EXPECT_TRUE(manager()->GetPanes(PaneFilter()).empty());
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneChangeReason::kApi, observer().changes[0].reason);
}

TEST_F(AgentPaneManagerTest,
       DestructionDetachesFromHostAndCancelsQueuedNotifications) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* tab1 = window.AppendTab(profile());

  CreatePaneOptions opts;
  opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab1->GetHandle()};
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());
  content::WebContents* wc = manager()->GetWebContents(pane->pane_id);

  // `OnPaneCreated` is queued on the task runner; destroying the manager before
  // it runs detaches from the host and cancels pending observer callbacks.
  EXPECT_TRUE(observer().created_panes.empty());
  window.pane_host.Clear();
  ResetManager();
  ASSERT_EQ(1u, window.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kDetach,
            window.pane_host.events[0].kind);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(wc),
            window.pane_host.events[0].web_contents_addr);

  FlushObserverNotifications();
  EXPECT_TRUE(observer().created_panes.empty());
  EXPECT_TRUE(observer().changes.empty());
}

TEST_F(AgentPaneManagerTest,
       CobrowseWindowTracksHostIndependentlyOfBoundTabsAndClearsOnClose) {
  auto window = std::make_unique<TestWindow>(profile(), next_seq());
  tabs::TabInterface* tab1 = window->AppendTab(profile());
  tabs::TabInterface* tab2 = window->AppendTab(profile());

  CreatePaneOptions opts1;
  opts1.url = GURL("chrome-extension://" + kAgentA + "/panel1.html");
  opts1.mode = AgentPaneMode::kCobrowse;
  opts1.target_tabs = {tab1->GetHandle()};
  auto pane1 = manager()->CreatePane(kAgentA, std::move(opts1));
  ASSERT_TRUE(pane1.has_value());
  content::WebContents* wc1 = manager()->GetWebContents(pane1->pane_id);

  CreatePaneOptions opts2;
  opts2.url = GURL("chrome-extension://" + kAgentB + "/panel2.html");
  opts2.mode = AgentPaneMode::kCobrowse;
  opts2.target_tabs = {tab2->GetHandle()};
  auto pane2 = manager()->CreatePane(kAgentB, std::move(opts2));
  ASSERT_TRUE(pane2.has_value());
  content::WebContents* wc2 = manager()->GetWebContents(pane2->pane_id);

  // Closing `tab1` unbinds `pane1` and detaches `wc1` immediately, leaving
  // `pane1` hidden so subsequent `ClosePane()` succeeds without touching the
  // window host again.
  FlushAndClearObserver();
  window->pane_host.Clear();
  window->tab_strip_model.CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);
  ASSERT_EQ(2u, window->pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kDetach,
            window->pane_host.events[0].kind);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(wc1),
            window->pane_host.events[0].web_contents_addr);
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window->pane_host.events[1].kind);
  EXPECT_EQ(AgentPaneMode::kHidden, manager()->GetPane(pane1->pane_id)->mode);
  window->pane_host.Clear();
  ASSERT_TRUE(manager()->ClosePane(kAgentA, pane1->pane_id).has_value());
  EXPECT_TRUE(window->pane_host.events.empty());

  // Closing the window detaches `pane2` from the host, clears the window
  // pointer via `RegisterBrowserDidClose()`, and transitions it to `kHidden`.
  FlushAndClearObserver();
  window->pane_host.Clear();
  window->CloseBrowser();
  ASSERT_EQ(1u, window->pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kDetach,
            window->pane_host.events[0].kind);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(wc2),
            window->pane_host.events[0].web_contents_addr);
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(pane2->pane_id, observer().changes[0].pane_id);
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kHidden, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kUserAction, observer().changes[0].reason);
  EXPECT_EQ(std::nullopt, observer().changes[0].pane.window_id);
  EXPECT_TRUE(observer().changes[0].pane.target_tabs.empty());
  EXPECT_EQ(wc2, manager()->GetWebContents(pane2->pane_id));

  // Destroying the closed window leaves no dangling pointer in `pane2`.
  window.reset();
  EXPECT_TRUE(manager()->ClosePane(kAgentB, pane2->pane_id).has_value());
}

TEST_F(AgentPaneManagerTest, CreatePaneTabAndValidation) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* existing_tab = window.AppendTab(profile());

  CreatePaneOptions tab_options;
  tab_options.url = GURL("https://agent-a.example/full");
  tab_options.mode = AgentPaneMode::kTab;
  tab_options.window = &window.browser;
  tab_options.active = true;

  auto tab_result = manager()->CreatePane(kAgentA, std::move(tab_options));
  ASSERT_TRUE(tab_result.has_value()) << tab_result.error();
  EXPECT_EQ(AgentPaneMode::kTab, tab_result->mode);
  EXPECT_EQ(window.session_id, tab_result->window_id);
  EXPECT_NE(tabs::TabHandle::Null(), tab_result->tab);
  EXPECT_TRUE(tab_result->target_tabs.empty());
  EXPECT_EQ(2, window.tab_strip_model.count());
  EXPECT_EQ(tab_result->tab.Get(), window.tab_strip_model.GetActiveTab());
  EXPECT_EQ(tab_result->tab.Get()->GetContents(),
            manager()->GetWebContents(tab_result->pane_id));

  {
    CreatePaneOptions opts;
    opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
    opts.mode = AgentPaneMode::kTab;
    EXPECT_FALSE(manager()->CreatePane(kAgentA, std::move(opts)).has_value());
  }
  {
    CreatePaneOptions opts;
    opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
    opts.mode = AgentPaneMode::kTab;
    opts.window = &window.browser;
    opts.target_tabs = {existing_tab->GetHandle()};
    EXPECT_FALSE(manager()->CreatePane(kAgentA, std::move(opts)).has_value());
  }
}

TEST_F(AgentPaneManagerTest, ShowAsTabAndDockBackPreservesWebContents) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* tab1 = window.AppendTab(profile());

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/chat");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab1->GetHandle()};
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());
  content::WebContents* wc = manager()->GetWebContents(pane->pane_id);
  ASSERT_NE(nullptr, wc);

  FlushAndClearObserver();
  window.pane_host.Clear();
  ShowAsTabOptions show_opts;
  show_opts.active = true;
  auto promoted = manager()->ShowAsTab(kAgentA, pane->pane_id, show_opts);
  ASSERT_TRUE(promoted.has_value()) << promoted.error();

  EXPECT_EQ(pane->pane_id, promoted->pane_id);
  EXPECT_EQ(AgentPaneMode::kTab, promoted->mode);
  EXPECT_EQ(window.session_id, promoted->window_id);
  EXPECT_NE(tabs::TabHandle::Null(), promoted->tab);
  EXPECT_TRUE(promoted->target_tabs.empty());
  EXPECT_EQ(2, window.tab_strip_model.count());
  EXPECT_EQ(wc, promoted->tab.Get()->GetContents());
  EXPECT_EQ(wc, manager()->GetWebContents(pane->pane_id));
  EXPECT_EQ(std::nullopt, manager()->GetBoundPaneForTab(tab1->GetHandle()));
  // Host detaches `wc`, then syncs side panel, then pure observers fire.
  ASSERT_EQ(2u, window.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kDetach,
            window.pane_host.events[0].kind);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(wc),
            window.pane_host.events[0].web_contents_addr);
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window.pane_host.events[1].kind);
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_LT(window.pane_host.events[1].sequence_index,
            observer().change_sequence_indices[0]);
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kTab, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kApi, observer().changes[0].reason);

  // Calling `ShowAsTab` on an already-`kTab` pane in the same window activates
  // it without reloading or emitting a presentation change.
  window.tab_strip_model.ActivateTab(tab1->GetHandle());
  FlushAndClearObserver();
  ShowAsTabOptions reactivate_opts;
  reactivate_opts.active = true;
  auto reactivated =
      manager()->ShowAsTab(kAgentA, pane->pane_id, reactivate_opts);
  ASSERT_TRUE(reactivated.has_value());
  EXPECT_EQ(promoted->tab.Get(), window.tab_strip_model.GetActiveTab());
  FlushObserverNotifications();
  EXPECT_TRUE(observer().changes.empty());

  // Build multi-entry navigation history on the tab so we can verify pruning.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc, GURL("https://agent-a.example/step1"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc, GURL("https://agent-a.example/step2"));
  ASSERT_EQ(2, wc->GetController().GetEntryCount());

  // Cannot bind a `kTab` pane to itself.
  EXPECT_FALSE(manager()
                   ->BindToTabs(kAgentA, pane->pane_id, {promoted->tab})
                   .has_value());

  FlushAndClearObserver();
  window.pane_host.Clear();
  auto docked =
      manager()->BindToTabs(kAgentA, pane->pane_id, {tab1->GetHandle()});
  ASSERT_TRUE(docked.has_value()) << docked.error();
  EXPECT_EQ(AgentPaneMode::kCobrowse, docked->mode);
  EXPECT_EQ(tabs::TabHandle::Null(), docked->tab);
  EXPECT_THAT(docked->target_tabs, ElementsAre(tab1->GetHandle()));
  EXPECT_EQ(1, window.tab_strip_model.count());
  EXPECT_EQ(wc, manager()->GetWebContents(pane->pane_id));
  EXPECT_EQ(1, wc->GetController().GetEntryCount());
  EXPECT_EQ(extensions::mojom::ViewType::kTabContents,
            extensions::GetViewType(wc));
  ASSERT_EQ(1u, window.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window.pane_host.events[0].kind);
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kTab, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].new_mode);

  // Docking or hiding a `kTab` pane whose URL is outside the agent's allowed
  // origins (e.g., mid-OAuth) is rejected until it returns to an allowed URL.
  auto promoted_again =
      manager()->ShowAsTab(kAgentA, pane->pane_id, ShowAsTabOptions());
  ASSERT_TRUE(promoted_again.has_value());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc, GURL("https://accounts.example/oauth"));
  EXPECT_FALSE(manager()
                   ->BindToTabs(kAgentA, pane->pane_id, {tab1->GetHandle()})
                   .has_value());
  EXPECT_FALSE(manager()->BindToTabs(kAgentA, pane->pane_id, {}).has_value());
  EXPECT_EQ(AgentPaneMode::kTab, manager()->GetPane(pane->pane_id)->mode);
}

TEST_F(AgentPaneManagerTest, ShowAsTabHandlesHiddenAndCrossWindowMove) {
  TestWindow window1(profile(), next_seq());
  TestWindow window2(profile(), next_seq());
  window1.AppendTab(profile());
  window2.AppendTab(profile());

  CreatePaneOptions opts;
  opts.url = GURL("chrome-extension://" + kAgentA + "/hidden.html");
  opts.mode = AgentPaneMode::kHidden;
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());
  content::WebContents* wc = manager()->GetWebContents(pane->pane_id);

  // Promoting a hidden pane requires an explicit target window.
  EXPECT_FALSE(manager()
                   ->ShowAsTab(kAgentA, pane->pane_id, ShowAsTabOptions())
                   .has_value());

  ShowAsTabOptions to_w1;
  to_w1.window = &window1.browser;
  auto in_w1 = manager()->ShowAsTab(kAgentA, pane->pane_id, to_w1);
  ASSERT_TRUE(in_w1.has_value()) << in_w1.error();
  EXPECT_EQ(window1.session_id, in_w1->window_id);
  EXPECT_EQ(2, window1.tab_strip_model.count());
  EXPECT_EQ(wc, in_w1->tab.Get()->GetContents());

  // When index 0 is pinned, requesting `index = 0` with `active = true` clamps
  // the unpinned tab back to index 1 yet still activates it.
  window1.tab_strip_model.SetTabPinned(0, true);
  window1.tab_strip_model.ActivateTabAt(0);
  ASSERT_NE(in_w1->tab.Get(), window1.tab_strip_model.GetActiveTab());
  ShowAsTabOptions pinned_clamped;
  pinned_clamped.window = &window1.browser;
  pinned_clamped.index = 0;
  pinned_clamped.active = true;
  auto activated = manager()->ShowAsTab(kAgentA, pane->pane_id, pinned_clamped);
  ASSERT_TRUE(activated.has_value()) << activated.error();
  EXPECT_EQ(in_w1->tab.Get(), window1.tab_strip_model.GetActiveTab());

  // Move the `kTab` pane from `window1` to `window2`.
  FlushAndClearObserver();
  ShowAsTabOptions to_w2;
  to_w2.window = &window2.browser;
  to_w2.index = 0;
  auto in_w2 = manager()->ShowAsTab(kAgentA, pane->pane_id, to_w2);
  ASSERT_TRUE(in_w2.has_value()) << in_w2.error();
  EXPECT_EQ(window2.session_id, in_w2->window_id);
  EXPECT_EQ(1, window1.tab_strip_model.count());
  EXPECT_EQ(2, window2.tab_strip_model.count());
  EXPECT_EQ(in_w2->tab.Get(), window2.tab_strip_model.GetTabAtIndex(0));
  EXPECT_EQ(wc, in_w2->tab.Get()->GetContents());
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kTab, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kTab, observer().changes[0].new_mode);
  EXPECT_EQ(window2.session_id, observer().changes[0].pane.window_id);
}

TEST_F(AgentPaneManagerTest,
       CreatePaneFromTabPreservesWebContentsAndValidates) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* user_tab = window.AppendTab(profile());
  tabs::TabInterface* agent_tab = window.AppendTab(profile());
  tabs::TabInterface* third_party_tab = window.AppendTab(profile());

  // User browsing tab is on an arbitrary third-party URL — allowed as a
  // `target_tabs` co-browse target.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      user_tab->GetContents(), GURL("https://shopping.example/cart"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      agent_tab->GetContents(), GURL("https://agent-a.example/step1"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      agent_tab->GetContents(), GURL("https://agent-a.example/chat/99"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      third_party_tab->GetContents(), GURL("https://other.example/"));
  content::WebContents* agent_wc = agent_tab->GetContents();

  {
    CreatePaneFromTabOptions opts;
    opts.target_tabs = {user_tab->GetHandle()};
    EXPECT_FALSE(manager()
                     ->CreatePaneFromTab(kAgentA, third_party_tab->GetHandle(),
                                         std::move(opts))
                     .has_value());
  }
  {
    CreatePaneFromTabOptions opts;
    EXPECT_FALSE(manager()
                     ->CreatePaneFromTab(kAgentA, agent_tab->GetHandle(),
                                         std::move(opts))
                     .has_value());
  }
  {
    CreatePaneFromTabOptions opts;
    opts.target_tabs = {agent_tab->GetHandle()};
    EXPECT_FALSE(manager()
                     ->CreatePaneFromTab(kAgentA, agent_tab->GetHandle(),
                                         std::move(opts))
                     .has_value());
  }

  SetAgentConversations(kAgentA, {"conv-claimed"});
  window.pane_host.Clear();
  CreatePaneFromTabOptions valid_opts;
  valid_opts.target_tabs = {user_tab->GetHandle()};
  valid_opts.conversation_id = "conv-claimed";
  auto claimed = manager()->CreatePaneFromTab(kAgentA, agent_tab->GetHandle(),
                                              std::move(valid_opts));
  ASSERT_TRUE(claimed.has_value()) << claimed.error();
  EXPECT_EQ(AgentPaneMode::kCobrowse, claimed->mode);
  EXPECT_EQ("conv-claimed", claimed->conversation_id);
  EXPECT_EQ(GURL("https://agent-a.example/chat/99"), claimed->url);
  EXPECT_THAT(claimed->target_tabs, ElementsAre(user_tab->GetHandle()));
  EXPECT_EQ(2, window.tab_strip_model.count());
  EXPECT_EQ(agent_wc, manager()->GetWebContents(claimed->pane_id));
  EXPECT_EQ(1, agent_wc->GetController().GetEntryCount());
  EXPECT_EQ(claimed.value(),
            manager()->GetBoundPaneForTab(user_tab->GetHandle()));
  ASSERT_EQ(1u, window.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window.pane_host.events[0].kind);
}

TEST_F(AgentPaneManagerTest,
       RemovePanesForAgentUntracksHttpsTabWithoutClosing) {
  TestWindow window(profile(), next_seq());
  window.AppendTab(profile());

  CreatePaneOptions https_opts;
  https_opts.url = GURL("https://agent-a.example/chat");
  https_opts.mode = AgentPaneMode::kTab;
  https_opts.window = &window.browser;
  auto https_pane = manager()->CreatePane(kAgentA, std::move(https_opts));
  ASSERT_TRUE(https_pane.has_value());
  content::WebContents* https_wc =
      manager()->GetWebContents(https_pane->pane_id);
  ASSERT_NE(nullptr, https_wc);

  CreatePaneOptions ext_opts;
  ext_opts.url = GURL("chrome-extension://" + kAgentA + "/full.html");
  ext_opts.mode = AgentPaneMode::kTab;
  ext_opts.window = &window.browser;
  auto ext_pane = manager()->CreatePane(kAgentA, std::move(ext_opts));
  ASSERT_TRUE(ext_pane.has_value());
  ASSERT_EQ(3, window.tab_strip_model.count());

  FlushAndClearObserver();
  manager()->RemovePanesForAgent(kAgentA);
  EXPECT_TRUE(manager()->GetPanes(PaneFilter()).empty());
  EXPECT_EQ(2, window.tab_strip_model.count());
  EXPECT_NE(TabStripModel::kNoTab,
            window.tab_strip_model.GetIndexOfWebContents(https_wc));
  FlushObserverNotifications();
  EXPECT_EQ(2u, observer().changes.size());

  CreatePaneOptions close_opts;
  close_opts.url = GURL("https://agent-a.example/chat2");
  close_opts.mode = AgentPaneMode::kTab;
  close_opts.window = &window.browser;
  auto close_pane = manager()->CreatePane(kAgentA, std::move(close_opts));
  ASSERT_TRUE(close_pane.has_value());
  ASSERT_EQ(3, window.tab_strip_model.count());
  EXPECT_TRUE(manager()->ClosePane(kAgentA, close_pane->pane_id).has_value());
  EXPECT_EQ(2, window.tab_strip_model.count());
}

TEST_F(AgentPaneManagerTest, ClosingHostedTabDirectlyUntracksPaneAndNotifies) {
  TestWindow window(profile(), next_seq());
  window.AppendTab(profile());

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/tab");
  opts.mode = AgentPaneMode::kTab;
  opts.window = &window.browser;
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());
  ASSERT_EQ(2, window.tab_strip_model.count());

  FlushAndClearObserver();
  window.tab_strip_model.CloseTab(pane->tab, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(1, window.tab_strip_model.count());
  EXPECT_FALSE(manager()->GetPane(pane->pane_id).has_value());
  EXPECT_TRUE(manager()->GetPanes(PaneFilter()).empty());
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(pane->pane_id, observer().changes[0].pane_id);
  EXPECT_EQ(AgentPaneMode::kTab, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kUserAction, observer().changes[0].reason);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].pane.mode);
  EXPECT_EQ(GURL("https://agent-a.example/tab"),
            observer().changes[0].pane.url);
}

TEST_F(AgentPaneManagerTest, BoundTabClosedDetachesAndTransitionsToHidden) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  tabs::TabInterface* tab2 = window.AppendTab(profile());

  CreatePaneOptions opts;
  opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab1->GetHandle(), tab2->GetHandle()};
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());
  content::WebContents* wc = manager()->GetWebContents(pane->pane_id);

  // Closing one of two bound tabs keeps the pane in `kCobrowse` on `tab2`.
  FlushAndClearObserver();
  window.pane_host.Clear();
  window.tab_strip_model.CloseTab(tab1->GetHandle(), TabCloseTypes::CLOSE_NONE);
  EXPECT_TRUE(window.pane_host.events.empty());
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kTabClosed, observer().changes[0].reason);
  EXPECT_THAT(observer().changes[0].pane.target_tabs,
              ElementsAre(tab2->GetHandle()));

  // Closing the last bound tab detaches from `AgentPaneHost`, syncs the host,
  // and emits `kTabClosed` while keeping `WebContents` alive.
  FlushAndClearObserver();
  window.pane_host.Clear();
  window.tab_strip_model.CloseTab(tab2->GetHandle(), TabCloseTypes::CLOSE_NONE);

  ASSERT_EQ(2u, window.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kDetach,
            window.pane_host.events[0].kind);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(wc),
            window.pane_host.events[0].web_contents_addr);
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window.pane_host.events[1].kind);
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_LT(window.pane_host.events[1].sequence_index,
            observer().change_sequence_indices[0]);
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kHidden, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kTabClosed, observer().changes[0].reason);
  EXPECT_EQ(wc, manager()->GetWebContents(pane->pane_id));
}

TEST_F(AgentPaneManagerTest, BoundTabCloseAllTabsSkipsHostSync) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* tab1 = window.AppendTab(profile());

  CreatePaneOptions opts;
  opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab1->GetHandle()};
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());
  content::WebContents* wc = manager()->GetWebContents(pane->pane_id);

  FlushAndClearObserver();
  window.pane_host.Clear();
  window.tab_strip_model.CloseAllTabs();

  // Detaches `wc` from the host but skips `SyncHost` while `closing_all()`.
  ASSERT_EQ(1u, window.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kDetach,
            window.pane_host.events[0].kind);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(wc),
            window.pane_host.events[0].web_contents_addr);
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kHidden, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kTabClosed, observer().changes[0].reason);
}

TEST_F(AgentPaneManagerTest, BoundTabDraggedToOtherWindowUnbindsAndNotifies) {
  TestWindow window1(profile(), next_seq());
  TestWindow window2(profile(), next_seq());
  tabs::TabInterface* tab1 = window1.AppendTab(profile());
  tabs::TabInterface* tab2 = window1.AppendTab(profile());
  window2.AppendTab(profile());

  CreatePaneOptions opts;
  opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab1->GetHandle()};
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());

  // Reordering within the same window is a no-op and emits no event.
  FlushAndClearObserver();
  window1.tab_strip_model.MoveWebContentsAt(0, 1, /*select_after_move=*/false);
  FlushObserverNotifications();
  EXPECT_TRUE(observer().changes.empty());
  EXPECT_EQ(pane->pane_id,
            manager()->GetBoundPaneForTab(tab1->GetHandle())->pane_id);

  // Dragging `tab1` into `window2` unbinds it, detaches & syncs `window1`'s
  // host, and posts `kTabDetachedToOtherWindow` with `detached_tab`.
  FlushAndClearObserver();
  window1.pane_host.Clear();
  const tabs::TabHandle dragged_handle = tab1->GetHandle();
  std::unique_ptr<tabs::TabModel> detached =
      window1.tab_strip_model.DetachTabForInsertion(dragged_handle);
  EXPECT_EQ(AgentPaneMode::kHidden, manager()->GetPane(pane->pane_id)->mode);
  ASSERT_EQ(2u, window1.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kDetach,
            window1.pane_host.events[0].kind);
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window1.pane_host.events[1].kind);
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kHidden, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kTabDetachedToOtherWindow,
            observer().changes[0].reason);
  EXPECT_EQ(dragged_handle, observer().changes[0].detached_tab);
  EXPECT_EQ(std::nullopt, manager()->GetBoundPaneForTab(dragged_handle));

  window2.tab_strip_model.InsertDetachedTabAt(1, std::move(detached),
                                              ADD_ACTIVE);
  FlushObserverNotifications();
  EXPECT_EQ(1u, observer().changes.size());
  EXPECT_EQ(1, window1.tab_strip_model.count());
  EXPECT_EQ(tab2, window1.tab_strip_model.GetTabAtIndex(0));
}

TEST_F(AgentPaneManagerTest, MultiTabCrossWindowDragEmitsMonotonicTransitions) {
  TestWindow window1(profile(), next_seq());
  TestWindow window2(profile(), next_seq());
  tabs::TabInterface* tab1 = window1.AppendTab(profile());
  tabs::TabInterface* tab2 = window1.AppendTab(profile());
  window1.AppendTab(profile());
  window2.AppendTab(profile());

  CreatePaneOptions opts;
  opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab1->GetHandle(), tab2->GetHandle()};
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());

  // Multi-tab drags detach both tabs before inserting either into `window2`.
  FlushAndClearObserver();
  const tabs::TabHandle handle1 = tab1->GetHandle();
  const tabs::TabHandle handle2 = tab2->GetHandle();
  std::unique_ptr<tabs::TabModel> detached1 =
      window1.tab_strip_model.DetachTabForInsertion(handle1);
  std::unique_ptr<tabs::TabModel> detached2 =
      window1.tab_strip_model.DetachTabForInsertion(handle2);
  window2.tab_strip_model.InsertDetachedTabAt(1, std::move(detached1),
                                              ADD_NONE);
  window2.tab_strip_model.InsertDetachedTabAt(2, std::move(detached2),
                                              ADD_ACTIVE);

  FlushObserverNotifications();
  ASSERT_EQ(2u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kTabDetachedToOtherWindow,
            observer().changes[0].reason);
  EXPECT_EQ(handle1, observer().changes[0].detached_tab);
  EXPECT_THAT(observer().changes[0].pane.target_tabs, ElementsAre(handle2));

  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[1].previous_mode);
  EXPECT_EQ(AgentPaneMode::kHidden, observer().changes[1].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kTabDetachedToOtherWindow,
            observer().changes[1].reason);
  EXPECT_EQ(handle2, observer().changes[1].detached_tab);
  EXPECT_TRUE(observer().changes[1].pane.target_tabs.empty());
}

TEST_F(AgentPaneManagerTest, HostedTabUserCloseDragAndDiscard) {
  TestWindow window1(profile(), next_seq());
  TestWindow window2(profile(), next_seq());
  window1.AppendTab(profile());
  window2.AppendTab(profile());

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/tab");
  opts.mode = AgentPaneMode::kTab;
  opts.window = &window1.browser;
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());

  // User drags the hosted `kTab` pane into `window2`.
  FlushAndClearObserver();
  std::unique_ptr<tabs::TabModel> detached =
      window1.tab_strip_model.DetachTabForInsertion(pane->tab);
  window2.tab_strip_model.InsertDetachedTabAt(1, std::move(detached),
                                              ADD_ACTIVE);
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kTab, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kTab, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kUserAction, observer().changes[0].reason);
  EXPECT_EQ(window2.session_id, observer().changes[0].pane.window_id);

  // Discarding the hosted tab's `WebContents` updates manager tracking without
  // closing the pane.
  content::WebContents* old_wc = manager()->GetWebContents(pane->pane_id);
  auto replacement = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  content::WebContents* new_wc = replacement.get();
  FlushAndClearObserver();
  std::unique_ptr<content::WebContents> discarded =
      window2.tab_strip_model.DiscardWebContents(old_wc,
                                                 std::move(replacement));
  discarded.reset();
  FlushObserverNotifications();
  EXPECT_TRUE(observer().changes.empty());
  EXPECT_EQ(new_wc, manager()->GetWebContents(pane->pane_id));
  EXPECT_EQ(std::nullopt, manager()->GetPaneForWebContents(old_wc));
  ASSERT_TRUE(manager()->GetPaneForWebContents(new_wc).has_value());
  EXPECT_EQ(pane->pane_id, manager()->GetPaneForWebContents(new_wc)->pane_id);

  // User closing the hosted tab emits `kClosed` with `kUserAction`.
  FlushAndClearObserver();
  window2.tab_strip_model.CloseTab(pane->tab, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(std::nullopt, manager()->GetPane(pane->pane_id));
  EXPECT_EQ(std::nullopt, manager()->GetPaneForWebContents(new_wc));
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kTab, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kUserAction, observer().changes[0].reason);
}

TEST_F(AgentPaneManagerTest,
       DetachedHostedTabDestroyedWithoutDeleteCleansUpWithoutDangling) {
  TestWindow window(profile(), next_seq());
  window.AppendTab(profile());

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/tab");
  opts.mode = AgentPaneMode::kTab;
  opts.window = &window.browser;
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());
  content::WebContents* wc = manager()->GetWebContents(pane->pane_id);
  ASSERT_NE(nullptr, wc);

  // Simulate an aborted drag of a `kTab` pane: detach for cross-window
  // insertion and destroy the `TabModel` directly without
  // `WillDetach(kDelete)`.
  FlushAndClearObserver();
  std::unique_ptr<tabs::TabModel> detached =
      window.tab_strip_model.DetachTabForInsertion(pane->tab);
  FlushObserverNotifications();
  EXPECT_TRUE(observer().changes.empty());
  EXPECT_TRUE(manager()->GetPane(pane->pane_id).has_value());

  detached.reset();
  EXPECT_EQ(std::nullopt, manager()->GetPane(pane->pane_id));
  EXPECT_EQ(std::nullopt, manager()->GetPaneForWebContents(wc));
  EXPECT_EQ(nullptr, manager()->GetWebContents(pane->pane_id));
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kTab, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kUserAction, observer().changes[0].reason);
}

TEST_F(AgentPaneManagerTest,
       NavigatedAwayMovesCobrowseToRegularTabAndUntracks) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* tab1 = window.AppendTab(profile());

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/chat");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab1->GetHandle()};
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());
  content::WebContents* wc = manager()->GetWebContents(pane->pane_id);
  ASSERT_NE(nullptr, wc);

  // Same-origin navigations, same-document navigations, cross-origin subframes,
  // and same-origin error pages keep the pane docked.
  FlushAndClearObserver();
  window.pane_host.Clear();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc, GURL("https://agent-a.example/chat/2"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc, GURL("https://agent-a.example/chat/2#section"));
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(wc->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://third-party.example/embed"), subframe);
  content::NavigationSimulator::NavigateAndFailFromBrowser(
      wc, GURL("https://agent-a.example/missing"), net::ERR_CONNECTION_REFUSED);

  // Flush both the `HandlePaneNavigatedAway` hop and the posted observer hop.
  FlushObserverNotifications();
  FlushObserverNotifications();
  EXPECT_TRUE(observer().changes.empty());
  EXPECT_EQ(AgentPaneMode::kCobrowse, manager()->GetPane(pane->pane_id)->mode);

  // Committing a cross-origin navigation (e.g., OAuth redirect) while the bound
  // tab is active detaches from `AgentPaneHost`, moves the `WebContents` into a
  // regular active unmanaged tab, untracks the pane, syncs the host, and
  // notifies pure observers with `kClosed` + `kNavigatedAway` (with redacted
  // URL).
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc, GURL("https://accounts.example/oauth"));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !observer().changes.empty(); }));

  ASSERT_EQ(2u, window.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kDetach,
            window.pane_host.events[0].kind);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(wc),
            window.pane_host.events[0].web_contents_addr);
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window.pane_host.events[1].kind);
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_LT(window.pane_host.events[1].sequence_index,
            observer().change_sequence_indices[0]);
  EXPECT_EQ(pane->pane_id, observer().changes[0].pane_id);
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kNavigatedAway,
            observer().changes[0].reason);
  EXPECT_TRUE(observer().changes[0].pane.url.is_empty());
  EXPECT_EQ(std::nullopt, observer().changes[0].pane.window_id);
  EXPECT_EQ(tabs::TabHandle::Null(), observer().changes[0].pane.tab);
  EXPECT_EQ(2, window.tab_strip_model.count());
  EXPECT_EQ(wc, window.tab_strip_model.GetActiveWebContents());
  EXPECT_EQ(std::nullopt, manager()->GetPane(pane->pane_id));
  EXPECT_EQ(std::nullopt, manager()->GetPaneForWebContents(wc));
  EXPECT_EQ(nullptr, manager()->GetWebContents(pane->pane_id));
  EXPECT_EQ(std::nullopt, manager()->GetBoundPaneForTab(tab1->GetHandle()));

  // Once the regular tab returns to the agent's origin (e.g., after OAuth), the
  // agent can re-claim it into a co-browse pane via `CreatePaneFromTab()`.
  tabs::TabInterface* regular_tab = window.tab_strip_model.GetActiveTab();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc, GURL("https://agent-a.example/oauth/callback"));
  CreatePaneFromTabOptions reclaim_opts;
  reclaim_opts.target_tabs = {tab1->GetHandle()};
  auto reclaimed = manager()->CreatePaneFromTab(
      kAgentA, regular_tab->GetHandle(), std::move(reclaim_opts));
  ASSERT_TRUE(reclaimed.has_value()) << reclaimed.error();
  EXPECT_EQ(AgentPaneMode::kCobrowse, reclaimed->mode);
  EXPECT_EQ(wc, manager()->GetWebContents(reclaimed->pane_id));
  EXPECT_EQ(1, window.tab_strip_model.count());
}

TEST_F(AgentPaneManagerTest,
       NavigatedAwayBackgroundCobrowseAndErrorPageDoNotStealFocus) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* bound_tab = window.AppendTab(profile());
  tabs::TabInterface* active_tab = window.AppendTab(profile());
  window.tab_strip_model.ActivateTab(active_tab->GetHandle());
  ASSERT_EQ(active_tab, window.tab_strip_model.GetActiveTab());

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/chat");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {bound_tab->GetHandle()};
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());
  content::WebContents* wc = manager()->GetWebContents(pane->pane_id);
  ASSERT_NE(nullptr, wc);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc, GURL("https://agent-a.example/chat"));

  // A cross-origin error page on a background co-browse pane still untracks and
  // moves into a regular tab without stealing focus from `active_tab`.
  FlushAndClearObserver();
  content::NavigationSimulator::NavigateAndFailFromBrowser(
      wc, GURL("https://accounts.example/error"),
      net::ERR_CERT_AUTHORITY_INVALID);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !observer().changes.empty(); }));

  EXPECT_EQ(3, window.tab_strip_model.count());
  EXPECT_NE(TabStripModel::kNoTab,
            window.tab_strip_model.GetIndexOfWebContents(wc));
  EXPECT_EQ(active_tab, window.tab_strip_model.GetActiveTab());
  EXPECT_EQ(std::nullopt, manager()->GetPane(pane->pane_id));
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kNavigatedAway,
            observer().changes[0].reason);
  EXPECT_TRUE(observer().changes[0].pane.url.is_empty());
}

TEST_F(AgentPaneManagerTest,
       NavigatedAwayUntracksTabClosesHiddenAndIneligibleCobrowse) {
  TestWindow window(profile(), next_seq());
  window.AppendTab(profile());

  CreatePaneOptions tab_opts;
  tab_opts.url = GURL("https://agent-a.example/tab");
  tab_opts.mode = AgentPaneMode::kTab;
  tab_opts.window = &window.browser;
  auto tab_pane = manager()->CreatePane(kAgentA, std::move(tab_opts));
  ASSERT_TRUE(tab_pane.has_value());
  content::WebContents* tab_wc = manager()->GetWebContents(tab_pane->pane_id);

  CreatePaneOptions hidden_opts;
  hidden_opts.url = GURL("https://agent-a.example/hidden");
  hidden_opts.mode = AgentPaneMode::kHidden;
  auto hidden_pane = manager()->CreatePane(kAgentA, std::move(hidden_opts));
  ASSERT_TRUE(hidden_pane.has_value());
  content::WebContents* hidden_wc =
      manager()->GetWebContents(hidden_pane->pane_id);

  TestWindow ineligible_window(profile(), next_seq());
  tabs::TabInterface* ineligible_tab = ineligible_window.AppendTab(profile());
  CreatePaneOptions ineligible_opts;
  ineligible_opts.url = GURL("https://agent-a.example/cobrowse");
  ineligible_opts.mode = AgentPaneMode::kCobrowse;
  ineligible_opts.target_tabs = {ineligible_tab->GetHandle()};
  auto ineligible_pane =
      manager()->CreatePane(kAgentA, std::move(ineligible_opts));
  ASSERT_TRUE(ineligible_pane.has_value());
  content::WebContents* ineligible_wc =
      manager()->GetWebContents(ineligible_pane->pane_id);
  ineligible_window.delegate.set_editable(false);

  FlushAndClearObserver();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab_wc, GURL("https://accounts.example/sso"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      hidden_wc, GURL("https://accounts.example/login"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      ineligible_wc, GURL("https://accounts.example/redirect"));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer().changes.size() == 3u; }));

  // `kTab` pane is untracked without closing the user's open tab.
  EXPECT_EQ(std::nullopt, manager()->GetPane(tab_pane->pane_id));
  EXPECT_EQ(std::nullopt, manager()->GetPaneForWebContents(tab_wc));
  EXPECT_EQ(2, window.tab_strip_model.count());
  EXPECT_NE(TabStripModel::kNoTab,
            window.tab_strip_model.GetIndexOfWebContents(tab_wc));

  // `kHidden` pane and ineligible-window `kCobrowse` pane are closed cleanly.
  EXPECT_EQ(std::nullopt, manager()->GetPane(hidden_pane->pane_id));
  EXPECT_EQ(nullptr, manager()->GetWebContents(hidden_pane->pane_id));
  EXPECT_EQ(std::nullopt, manager()->GetPane(ineligible_pane->pane_id));
  EXPECT_EQ(nullptr, manager()->GetWebContents(ineligible_pane->pane_id));
  EXPECT_EQ(1, ineligible_window.tab_strip_model.count());

  EXPECT_EQ(tab_pane->pane_id, observer().changes[0].pane_id);
  EXPECT_EQ(AgentPaneMode::kTab, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kNavigatedAway,
            observer().changes[0].reason);
  EXPECT_TRUE(observer().changes[0].pane.url.is_empty());

  EXPECT_EQ(hidden_pane->pane_id, observer().changes[1].pane_id);
  EXPECT_EQ(AgentPaneMode::kHidden, observer().changes[1].previous_mode);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[1].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kNavigatedAway,
            observer().changes[1].reason);
  EXPECT_TRUE(observer().changes[1].pane.url.is_empty());

  EXPECT_EQ(ineligible_pane->pane_id, observer().changes[2].pane_id);
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[2].previous_mode);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[2].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kNavigatedAway,
            observer().changes[2].reason);
  EXPECT_TRUE(observer().changes[2].pane.url.is_empty());
}

TEST_F(AgentPaneManagerTest, CreatePanePipLifecycleAndValidation) {
  TestWindow normal_window(profile(), next_seq());
  tabs::TabInterface* normal_tab = normal_window.AppendTab(profile());

  // Rejects target_tabs on `kPip`.
  CreatePaneOptions bad_opts;
  bad_opts.url = GURL("https://agent-a.example/pip");
  bad_opts.mode = AgentPaneMode::kPip;
  bad_opts.target_tabs = {normal_tab->GetHandle()};
  EXPECT_FALSE(manager()->CreatePane(kAgentA, std::move(bad_opts)).has_value());
  EXPECT_TRUE(floating_windows().empty());

  // Handles floating window creation failure cleanly.
  set_fail_next_floating_window(true);
  CreatePaneOptions fail_opts;
  fail_opts.url = GURL("https://agent-a.example/pip");
  fail_opts.mode = AgentPaneMode::kPip;
  EXPECT_FALSE(
      manager()->CreatePane(kAgentA, std::move(fail_opts)).has_value());
  EXPECT_TRUE(manager()->GetPanes({}).empty());

  // Creates a live `kPip` pane in a `TYPE_FLOATING` window.
  SetAgentConversations(kAgentA, {"conv-pip"});
  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/pip");
  opts.mode = AgentPaneMode::kPip;
  opts.pip_bounds = gfx::Rect(100, 120, 420, 680);
  opts.conversation_id = "conv-pip";
  auto created = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(created.has_value()) << created.error();
  ASSERT_EQ(1u, floating_windows().size());

  const TestWindow& pip_window = *floating_windows()[0];
  EXPECT_EQ(gfx::Rect(100, 120, 420, 680), last_pip_bounds_requested());
  EXPECT_EQ(1, pip_window.base_window.show_count());
  EXPECT_EQ(1, pip_window.tab_strip_model.count());
  EXPECT_EQ(AgentPaneMode::kPip, created->mode);
  EXPECT_EQ(pip_window.session_id, created->window_id);
  EXPECT_EQ(tabs::TabHandle::Null(), created->tab);
  EXPECT_TRUE(created->target_tabs.empty());

  content::WebContents* wc = manager()->GetWebContents(created->pane_id);
  ASSERT_NE(nullptr, wc);
  EXPECT_EQ(wc, pip_window.tab_strip_model.GetActiveWebContents());
  EXPECT_EQ(created.value(), manager()->GetPaneForWebContents(wc));

  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().created_panes.size());
  EXPECT_EQ(created.value(), observer().created_panes[0]);

  // Re-docking `kPip` -> `kCobrowse` via `BindToTabs()` preserves the live
  // `WebContents` and empties the floating window without emitting `kClosed`.
  FlushAndClearObserver();
  auto redocked = manager()->BindToTabs(kAgentA, created->pane_id,
                                        {normal_tab->GetHandle()});
  ASSERT_TRUE(redocked.has_value()) << redocked.error();
  EXPECT_EQ(AgentPaneMode::kCobrowse, redocked->mode);
  EXPECT_EQ(wc, manager()->GetWebContents(created->pane_id));
  EXPECT_EQ(0, pip_window.tab_strip_model.count());
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kPip, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].new_mode);

  // Unbinding a second `kPip` pane to `kHidden` via `BindToTabs({})` also
  // preserves the live `WebContents`.
  CreatePaneOptions opts2;
  opts2.url = GURL("https://agent-a.example/pip-hide");
  opts2.mode = AgentPaneMode::kPip;
  auto created2 = manager()->CreatePane(kAgentA, std::move(opts2));
  ASSERT_TRUE(created2.has_value()) << created2.error();
  content::WebContents* wc2 = manager()->GetWebContents(created2->pane_id);
  FlushAndClearObserver();
  auto hidden = manager()->BindToTabs(kAgentA, created2->pane_id, {});
  ASSERT_TRUE(hidden.has_value()) << hidden.error();
  EXPECT_EQ(AgentPaneMode::kHidden, hidden->mode);
  EXPECT_EQ(std::nullopt, hidden->window_id);
  EXPECT_EQ(wc2, manager()->GetWebContents(created2->pane_id));
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kPip, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kHidden, observer().changes[0].new_mode);
}

TEST_F(AgentPaneManagerTest, ShowAsPipTransitionsAndNoOp) {
  ScopedTestScreen screen(gfx::Rect(0, 0, 1280, 1024));
  TestWindow normal_window(profile(), next_seq());
  tabs::TabInterface* target_tab = normal_window.AppendTab(profile());

  // 1. `kCobrowse` -> `kPip` preserves live `WebContents`, detaches and syncs
  //    side panel host.
  CreatePaneOptions cobrowse_opts;
  cobrowse_opts.url = GURL("https://agent-a.example/chat");
  cobrowse_opts.mode = AgentPaneMode::kCobrowse;
  cobrowse_opts.target_tabs = {target_tab->GetHandle()};
  auto pane = manager()->CreatePane(kAgentA, std::move(cobrowse_opts));
  ASSERT_TRUE(pane.has_value());
  content::WebContents* wc = manager()->GetWebContents(pane->pane_id);
  ASSERT_NE(nullptr, wc);
  FlushAndClearObserver();
  normal_window.pane_host.Clear();

  ShowAsPipOptions pip_opts;
  pip_opts.bounds = gfx::Rect(50, 60, 400, 600);
  auto popped = manager()->ShowAsPip(kAgentA, pane->pane_id, pip_opts);
  ASSERT_TRUE(popped.has_value()) << popped.error();
  ASSERT_EQ(1u, floating_windows().size());
  const TestWindow& pip1 = *floating_windows()[0];

  EXPECT_EQ(AgentPaneMode::kPip, popped->mode);
  EXPECT_EQ(pip1.session_id, popped->window_id);
  EXPECT_EQ(tabs::TabHandle::Null(), popped->tab);
  EXPECT_TRUE(popped->target_tabs.empty());
  EXPECT_EQ(wc, manager()->GetWebContents(pane->pane_id));
  EXPECT_EQ(wc, pip1.tab_strip_model.GetActiveWebContents());
  EXPECT_EQ(1, pip1.base_window.show_count());
  EXPECT_EQ(std::nullopt,
            manager()->GetBoundPaneForTab(target_tab->GetHandle()));

  // Host detached and synced before observer fired.
  ASSERT_EQ(2u, normal_window.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kDetach,
            normal_window.pane_host.events[0].kind);
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            normal_window.pane_host.events[1].kind);
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kPip, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kApi, observer().changes[0].reason);

  // 2. Calling `ShowAsPip` when already `kPip` focuses & updates bounds with no
  //    new window and no duplicate presentation event. Size-only bounds
  //    preserve the existing window origin.
  FlushAndClearObserver();
  ShowAsPipOptions resize_opts;
  resize_opts.bounds = gfx::Rect(200, 220, 450, 700);
  auto refocused = manager()->ShowAsPip(kAgentA, pane->pane_id, resize_opts);
  ASSERT_TRUE(refocused.has_value());
  EXPECT_EQ(1u, floating_windows().size());
  EXPECT_EQ(2, pip1.base_window.show_count());
  EXPECT_EQ(gfx::Rect(200, 220, 450, 700), pip1.base_window.GetBounds());

  ShowAsPipOptions size_only_opts;
  size_only_opts.bounds = gfx::Rect(480, 720);
  ASSERT_TRUE(
      manager()->ShowAsPip(kAgentA, pane->pane_id, size_only_opts).has_value());
  EXPECT_EQ(3, pip1.base_window.show_count());
  EXPECT_EQ(gfx::Rect(200, 220, 480, 720), pip1.base_window.GetBounds());

  // Growing near the bottom-right edge with a size-only rect clamps bounds to
  // the target display's work area.
  ShowAsPipOptions bottom_right_opts;
  bottom_right_opts.bounds = gfx::Rect(900, 600, 350, 400);
  ASSERT_TRUE(manager()
                  ->ShowAsPip(kAgentA, pane->pane_id, bottom_right_opts)
                  .has_value());
  EXPECT_EQ(gfx::Rect(900, 600, 350, 400), pip1.base_window.GetBounds());

  ShowAsPipOptions grow_overflow_opts;
  grow_overflow_opts.bounds = gfx::Rect(500, 600);
  ASSERT_TRUE(manager()
                  ->ShowAsPip(kAgentA, pane->pane_id, grow_overflow_opts)
                  .has_value());
  EXPECT_EQ(gfx::Rect(780, 424, 500, 600), pip1.base_window.GetBounds());

  // Empty bounds focuses without modifying existing bounds.
  ASSERT_TRUE(manager()->ShowAsPip(kAgentA, pane->pane_id).has_value());
  EXPECT_EQ(6, pip1.base_window.show_count());
  EXPECT_EQ(gfx::Rect(780, 424, 500, 600), pip1.base_window.GetBounds());
  FlushObserverNotifications();
  EXPECT_TRUE(observer().changes.empty());

  // 3. `kPip` -> `kTab` requires an eligible `TYPE_NORMAL` window and
  //    transfers zero-reload.
  ShowAsTabOptions bad_tab_opts;
  EXPECT_FALSE(
      manager()->ShowAsTab(kAgentA, pane->pane_id, bad_tab_opts).has_value());
  ShowAsTabOptions floating_target_opts;
  floating_target_opts.window = &floating_windows()[0]->browser;
  EXPECT_FALSE(manager()
                   ->ShowAsTab(kAgentA, pane->pane_id, floating_target_opts)
                   .has_value());

  ShowAsTabOptions tab_opts;
  tab_opts.window = &normal_window.browser;
  tab_opts.active = true;
  auto as_tab = manager()->ShowAsTab(kAgentA, pane->pane_id, tab_opts);
  ASSERT_TRUE(as_tab.has_value()) << as_tab.error();
  EXPECT_EQ(AgentPaneMode::kTab, as_tab->mode);
  EXPECT_EQ(normal_window.session_id, as_tab->window_id);
  EXPECT_NE(tabs::TabHandle::Null(), as_tab->tab);
  EXPECT_EQ(wc, normal_window.tab_strip_model.GetActiveWebContents());
  EXPECT_EQ(0, pip1.tab_strip_model.count());
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kPip, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kTab, observer().changes[0].new_mode);

  // 4. `kTab` -> `kPip` transfers zero-reload into a new floating window.
  FlushAndClearObserver();
  auto back_to_pip = manager()->ShowAsPip(kAgentA, pane->pane_id);
  ASSERT_TRUE(back_to_pip.has_value()) << back_to_pip.error();
  ASSERT_EQ(2u, floating_windows().size());
  const TestWindow& pip2 = *floating_windows()[1];
  EXPECT_EQ(AgentPaneMode::kPip, back_to_pip->mode);
  EXPECT_EQ(pip2.session_id, back_to_pip->window_id);
  EXPECT_EQ(tabs::TabHandle::Null(), back_to_pip->tab);
  EXPECT_EQ(wc, pip2.tab_strip_model.GetActiveWebContents());
  EXPECT_EQ(1, normal_window.tab_strip_model.count());
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kTab, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kPip, observer().changes[0].new_mode);

  // 5. `kHidden` -> `kPip` transfers zero-reload into a new floating window.
  ASSERT_TRUE(manager()->BindToTabs(kAgentA, pane->pane_id, {}).has_value());
  FlushAndClearObserver();
  auto from_hidden = manager()->ShowAsPip(kAgentA, pane->pane_id);
  ASSERT_TRUE(from_hidden.has_value()) << from_hidden.error();
  EXPECT_EQ(AgentPaneMode::kPip, from_hidden->mode);
  EXPECT_EQ(wc, manager()->GetWebContents(pane->pane_id));
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kHidden, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kPip, observer().changes[0].new_mode);
}

TEST_F(AgentPaneManagerTest, ShowAsPipErrorsAndOffOriginGuard) {
  TestWindow normal_window(profile(), next_seq());
  tabs::TabInterface* target_tab = normal_window.AppendTab(profile());

  // Unknown pane and wrong agent are rejected.
  EXPECT_FALSE(manager()->ShowAsPip(kAgentA, "missing").has_value());

  CreatePaneOptions cobrowse_opts;
  cobrowse_opts.url = GURL("https://agent-a.example/chat");
  cobrowse_opts.mode = AgentPaneMode::kCobrowse;
  cobrowse_opts.target_tabs = {target_tab->GetHandle()};
  auto pane = manager()->CreatePane(kAgentA, std::move(cobrowse_opts));
  ASSERT_TRUE(pane.has_value());
  EXPECT_FALSE(manager()->ShowAsPip(kAgentB, pane->pane_id).has_value());

  // Floating-window creation failure leaves the `kCobrowse` pane bound and
  // attached.
  FlushAndClearObserver();
  normal_window.pane_host.Clear();
  set_fail_next_floating_window(true);
  EXPECT_FALSE(manager()->ShowAsPip(kAgentA, pane->pane_id).has_value());
  EXPECT_EQ(AgentPaneMode::kCobrowse, manager()->GetPane(pane->pane_id)->mode);
  EXPECT_EQ(pane.value(),
            manager()->GetBoundPaneForTab(target_tab->GetHandle()));
  EXPECT_TRUE(normal_window.pane_host.events.empty());

  // An off-origin `kHidden` pane cannot be popped out via `ShowAsPip()` or
  // promoted via `ShowAsTab()` before the deferred `HandlePaneNavigatedAway()`
  // cleanup runs.
  CreatePaneOptions hidden_opts;
  hidden_opts.url = GURL("https://agent-a.example/hidden");
  hidden_opts.mode = AgentPaneMode::kHidden;
  auto hidden = manager()->CreatePane(kAgentA, std::move(hidden_opts));
  ASSERT_TRUE(hidden.has_value());
  content::WebContents* hidden_wc = manager()->GetWebContents(hidden->pane_id);
  ASSERT_NE(nullptr, hidden_wc);
  FlushAndClearObserver();

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      hidden_wc, GURL("https://evil.example/redirect"));
  EXPECT_FALSE(manager()->ShowAsPip(kAgentA, hidden->pane_id).has_value());
  ShowAsTabOptions hidden_tab_opts;
  hidden_tab_opts.window = &normal_window.browser;
  EXPECT_FALSE(manager()
                   ->ShowAsTab(kAgentA, hidden->pane_id, hidden_tab_opts)
                   .has_value());
  EXPECT_TRUE(floating_windows().empty());
  EXPECT_EQ(1, normal_window.tab_strip_model.count());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer().changes.size() == 1u; }));
  EXPECT_EQ(std::nullopt, manager()->GetPane(hidden->pane_id));
  EXPECT_EQ(AgentPaneChangeReason::kNavigatedAway,
            observer().changes[0].reason);
  EXPECT_TRUE(observer().changes[0].pane.url.is_empty());
}

TEST_F(AgentPaneManagerTest, PipUserCloseRemoveAndNavigatedAway) {
  // 1. User closing the floating window tab emits `kPip` -> `kClosed` with
  //    `kUserAction`.
  CreatePaneOptions opts1;
  opts1.url = GURL("https://agent-a.example/pip1");
  opts1.mode = AgentPaneMode::kPip;
  auto pane1 = manager()->CreatePane(kAgentA, std::move(opts1));
  ASSERT_TRUE(pane1.has_value());
  FlushAndClearObserver();

  floating_windows()[0]->tab_strip_model.CloseWebContentsAt(
      0, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(std::nullopt, manager()->GetPane(pane1->pane_id));
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kPip, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kUserAction, observer().changes[0].reason);

  // 2. `RemovePanesForAgent()` closes `kPip` floating tabs (even web URLs).
  CreatePaneOptions opts2;
  opts2.url = GURL("https://agent-a.example/pip2");
  opts2.mode = AgentPaneMode::kPip;
  auto pane2 = manager()->CreatePane(kAgentA, std::move(opts2));
  ASSERT_TRUE(pane2.has_value());
  FlushAndClearObserver();

  manager()->RemovePanesForAgent(kAgentA);
  EXPECT_EQ(std::nullopt, manager()->GetPane(pane2->pane_id));
  EXPECT_EQ(0, floating_windows()[1]->tab_strip_model.count());
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kPip, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kApi, observer().changes[0].reason);

  // 3. Cross-origin navigation untracks `kPip` without closing the floating
  //    window (it has an origin bar for OAuth/SSO) and leaves `pane.url` empty.
  TestWindow normal_window(profile(), next_seq());
  CreatePaneOptions opts3;
  opts3.url = GURL("https://agent-a.example/pip3");
  opts3.mode = AgentPaneMode::kPip;
  auto pane3 = manager()->CreatePane(kAgentA, std::move(opts3));
  ASSERT_TRUE(pane3.has_value());
  content::WebContents* wc3 = manager()->GetWebContents(pane3->pane_id);
  FlushAndClearObserver();

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc3, GURL("https://accounts.example/oauth"));
  // Even before the posted `HandlePaneNavigatedAway` task runs, attempting to
  // pull an off-origin `kPip` pane into `kHidden` or promote it via
  // `ShowAsTab()` is rejected.
  EXPECT_FALSE(manager()->BindToTabs(kAgentA, pane3->pane_id, {}).has_value());
  ShowAsTabOptions pip_to_tab_opts;
  pip_to_tab_opts.window = &normal_window.browser;
  EXPECT_FALSE(manager()
                   ->ShowAsTab(kAgentA, pane3->pane_id, pip_to_tab_opts)
                   .has_value());
  EXPECT_EQ(0, normal_window.tab_strip_model.count());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer().changes.size() == 1u; }));
  EXPECT_EQ(std::nullopt, manager()->GetPane(pane3->pane_id));
  EXPECT_EQ(1, floating_windows()[2]->tab_strip_model.count());
  EXPECT_EQ(0, normal_window.tab_strip_model.count());
  EXPECT_EQ(AgentPaneMode::kPip, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kNavigatedAway,
            observer().changes[0].reason);
  EXPECT_TRUE(observer().changes[0].pane.url.is_empty());
}

TEST_F(AgentPaneManagerTest, ConversationValidationSetAndPrune) {
  SetAgentConversations(kAgentA, {"conv-1", "conv-2"});
  SetAgentConversations(kAgentB, {"conv-b"});

  TestWindow window(profile(), next_seq());
  tabs::TabInterface* user_tab = window.AppendTab(profile());
  tabs::TabInterface* agent_tab = window.AppendTab(profile());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      agent_tab->GetContents(), GURL("https://agent-a.example/chat"));

  // `CreatePane()` rejects empty, unknown, and cross-agent conversation IDs
  // before creating any floating windows or panes.
  for (const std::string& bad_id : {"", "missing", "conv-b"}) {
    CreatePaneOptions bad_opts;
    bad_opts.url = GURL("https://agent-a.example/chat");
    bad_opts.mode = AgentPaneMode::kPip;
    bad_opts.conversation_id = bad_id;
    EXPECT_FALSE(
        manager()->CreatePane(kAgentA, std::move(bad_opts)).has_value());
  }
  EXPECT_TRUE(floating_windows().empty());
  EXPECT_TRUE(manager()->GetPanes({}).empty());

  // `CreatePaneFromTab()` rejects unknown conversation IDs without detaching
  // the source tab.
  {
    CreatePaneFromTabOptions bad_opts;
    bad_opts.target_tabs = {user_tab->GetHandle()};
    bad_opts.conversation_id = "missing";
    EXPECT_FALSE(manager()
                     ->CreatePaneFromTab(kAgentA, agent_tab->GetHandle(),
                                         std::move(bad_opts))
                     .has_value());
  }
  EXPECT_EQ(2, window.tab_strip_model.count());

  // Create a `kCobrowse` pane with no initial conversation, plus a `kHidden`
  // pane and a pane for `kAgentB`.
  CreatePaneOptions opts_a1;
  opts_a1.url = GURL("https://agent-a.example/1");
  opts_a1.mode = AgentPaneMode::kCobrowse;
  opts_a1.target_tabs = {user_tab->GetHandle()};
  auto pane_a1 = manager()->CreatePane(kAgentA, std::move(opts_a1));
  ASSERT_TRUE(pane_a1.has_value()) << pane_a1.error();
  EXPECT_EQ(std::nullopt, pane_a1->conversation_id);

  CreatePaneOptions opts_a2;
  opts_a2.url = GURL("https://agent-a.example/2");
  opts_a2.mode = AgentPaneMode::kHidden;
  opts_a2.conversation_id = "conv-2";
  auto pane_a2 = manager()->CreatePane(kAgentA, std::move(opts_a2));
  ASSERT_TRUE(pane_a2.has_value()) << pane_a2.error();

  CreatePaneOptions opts_b1;
  opts_b1.url = GURL("https://agent-b.example/1");
  opts_b1.mode = AgentPaneMode::kHidden;
  opts_b1.conversation_id = "conv-b";
  auto pane_b1 = manager()->CreatePane(kAgentB, std::move(opts_b1));
  ASSERT_TRUE(pane_b1.has_value()) << pane_b1.error();

  FlushAndClearObserver();
  window.pane_host.Clear();

  // `SetPaneConversation()` rejects unknown panes, cross-agent panes, and
  // unknown/empty conversation IDs.
  EXPECT_FALSE(manager()
                   ->SetPaneConversation(kAgentA, "no-such-pane", "conv-1")
                   .has_value());
  EXPECT_FALSE(manager()
                   ->SetPaneConversation(kAgentB, pane_a1->pane_id, "conv-b")
                   .has_value());
  EXPECT_FALSE(manager()
                   ->SetPaneConversation(kAgentA, pane_a1->pane_id, "")
                   .has_value());
  EXPECT_FALSE(manager()
                   ->SetPaneConversation(kAgentA, pane_a1->pane_id, "conv-b")
                   .has_value());
  EXPECT_TRUE(window.pane_host.events.empty());

  // Setting a valid conversation syncs the host synchronously and posts
  // `OnPaneConversationChanged` asynchronously.
  auto assigned =
      manager()->SetPaneConversation(kAgentA, pane_a1->pane_id, "conv-1");
  ASSERT_TRUE(assigned.has_value()) << assigned.error();
  EXPECT_EQ("conv-1", assigned->conversation_id);
  EXPECT_EQ(
      "conv-1",
      manager()->GetBoundPaneForTab(user_tab->GetHandle())->conversation_id);
  ASSERT_EQ(1u, window.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window.pane_host.events[0].kind);
  EXPECT_TRUE(observer().conversation_changes.empty());

  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().conversation_changes.size());
  EXPECT_EQ(assigned.value(), observer().conversation_changes[0]);
  EXPECT_LT(window.pane_host.events[0].sequence_index,
            observer().conversation_change_sequence_indices[0]);

  // Setting the same conversation again is a no-op.
  FlushAndClearObserver();
  window.pane_host.Clear();
  auto unchanged =
      manager()->SetPaneConversation(kAgentA, pane_a1->pane_id, "conv-1");
  ASSERT_TRUE(unchanged.has_value());
  EXPECT_TRUE(window.pane_host.events.empty());
  FlushObserverNotifications();
  EXPECT_TRUE(observer().conversation_changes.empty());

  // Clearing a conversation with `std::nullopt` succeeds and notifies.
  auto cleared =
      manager()->SetPaneConversation(kAgentA, pane_a1->pane_id, std::nullopt);
  ASSERT_TRUE(cleared.has_value()) << cleared.error();
  EXPECT_EQ(std::nullopt, cleared->conversation_id);
  ASSERT_EQ(1u, window.pane_host.events.size());
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().conversation_changes.size());
  EXPECT_EQ(std::nullopt, observer().conversation_changes[0].conversation_id);

  // Reassign `pane_a1` to `conv-1`, then drop `conv-1` from `kAgentA` and prune
  // stale conversations. `pane_a1` is cleared and its window host is synced;
  // `pane_a2` (`conv-2`) and `pane_b1` (`conv-b`) are untouched.
  ASSERT_TRUE(manager()
                  ->SetPaneConversation(kAgentA, pane_a1->pane_id, "conv-1")
                  .has_value());
  FlushAndClearObserver();
  window.pane_host.Clear();

  SetAgentConversations(kAgentA, {"conv-2"});
  manager()->PruneStaleConversations(kAgentA);

  EXPECT_EQ(std::nullopt,
            manager()->GetPane(pane_a1->pane_id)->conversation_id);
  EXPECT_EQ("conv-2", manager()->GetPane(pane_a2->pane_id)->conversation_id);
  EXPECT_EQ("conv-b", manager()->GetPane(pane_b1->pane_id)->conversation_id);
  ASSERT_EQ(1u, window.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window.pane_host.events[0].kind);

  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().conversation_changes.size());
  EXPECT_EQ(pane_a1->pane_id, observer().conversation_changes[0].pane_id);
  EXPECT_EQ(std::nullopt, observer().conversation_changes[0].conversation_id);
}

TEST_F(AgentPaneManagerTest, ImplicitTabAuthorizationLifecycle) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  tabs::TabInterface* tab2 = window.AppendTab(profile());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab1->GetContents(), GURL("https://site-a.example/page"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab2->GetContents(), GURL("https://site-b.example/page"));
  window.tab_strip_model.ActivateTabAt(0);
  ASSERT_TRUE(tab1->IsActivated());
  ASSERT_FALSE(tab2->IsActivated());

  // 1) Programmatic CreatePane without user gesture or pending CTA grant does
  // not authorize any tab.
  CreatePaneOptions opts_no_gesture;
  opts_no_gesture.url = GURL("https://agent-a.example/chat");
  opts_no_gesture.mode = AgentPaneMode::kCobrowse;
  opts_no_gesture.target_tabs = {tab1->GetHandle()};
  auto pane1 = manager()->CreatePane(kAgentA, std::move(opts_no_gesture));
  ASSERT_TRUE(pane1.has_value());
  EXPECT_FALSE(
      manager()->IsTabImplicitlyAuthorized(kAgentA, tab1->GetHandle()));
  ASSERT_TRUE(manager()->ClosePane(kAgentA, pane1->pane_id).has_value());

  // 2) User-gestured CreatePane authorizes ONLY the active HTTP(S) tab, not
  // inactive tabs in the same target_tabs list.
  CreatePaneOptions opts_gesture;
  opts_gesture.url = GURL("https://agent-a.example/chat");
  opts_gesture.mode = AgentPaneMode::kCobrowse;
  opts_gesture.target_tabs = {tab1->GetHandle(), tab2->GetHandle()};
  opts_gesture.initiated_by_user_gesture = true;
  auto pane2 = manager()->CreatePane(kAgentA, std::move(opts_gesture));
  ASSERT_TRUE(pane2.has_value());
  EXPECT_TRUE(manager()->IsTabImplicitlyAuthorized(kAgentA, tab1->GetHandle()));
  EXPECT_FALSE(
      manager()->IsTabImplicitlyAuthorized(kAgentA, tab2->GetHandle()));
  EXPECT_FALSE(
      manager()->IsTabImplicitlyAuthorized(kAgentB, tab1->GetHandle()));

  // 3) Cross-origin navigation on the target tab invalidates origin-pinned
  // implicit task authorization while retaining the user-authorized co-browse
  // binding for origin-gating exemption until the pane closes or unbinds.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab1->GetContents(), GURL("https://bank.example/account"));
  EXPECT_FALSE(
      manager()->IsTabImplicitlyAuthorized(kAgentA, tab1->GetHandle()));
  EXPECT_EQ(pane2->pane_id, manager()->GetUserAuthorizedCobrowsePaneId(
                                kAgentA, tab1->GetHandle()));
  EXPECT_EQ(std::nullopt, manager()->GetUserAuthorizedCobrowsePaneId(
                              kAgentB, tab1->GetHandle()));
  EXPECT_EQ(std::nullopt, manager()->GetUserAuthorizedCobrowsePaneId(
                              kAgentA, tab2->GetHandle()));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab1->GetContents(), GURL("https://site-a.example/other"));
  EXPECT_TRUE(manager()->IsTabImplicitlyAuthorized(kAgentA, tab1->GetHandle()));

  // 4) BindToTabs retains existing authorization on tab1 and does not
  // auto-authorize newly added tab2.
  ASSERT_TRUE(manager()
                  ->BindToTabs(kAgentA, pane2->pane_id, {tab1->GetHandle()})
                  .has_value());
  EXPECT_TRUE(manager()->IsTabImplicitlyAuthorized(kAgentA, tab1->GetHandle()));
  ASSERT_TRUE(manager()
                  ->BindToTabs(kAgentA, pane2->pane_id,
                               {tab1->GetHandle(), tab2->GetHandle()})
                  .has_value());
  EXPECT_TRUE(manager()->IsTabImplicitlyAuthorized(kAgentA, tab1->GetHandle()));
  EXPECT_FALSE(
      manager()->IsTabImplicitlyAuthorized(kAgentA, tab2->GetHandle()));

  // 5) Pending CTA grant authorizes tab2 even without a user gesture, and
  // closing the pane revokes all authorizations.
  manager()->GrantPendingTabAuthorization(kAgentA, tab2->GetHandle());
  ASSERT_TRUE(manager()
                  ->BindToTabs(kAgentA, pane2->pane_id,
                               {tab1->GetHandle(), tab2->GetHandle()})
                  .has_value());
  EXPECT_TRUE(manager()->IsTabImplicitlyAuthorized(kAgentA, tab2->GetHandle()));

  ASSERT_TRUE(manager()->ClosePane(kAgentA, pane2->pane_id).has_value());
  EXPECT_FALSE(
      manager()->IsTabImplicitlyAuthorized(kAgentA, tab1->GetHandle()));
  EXPECT_FALSE(
      manager()->IsTabImplicitlyAuthorized(kAgentA, tab2->GetHandle()));
  EXPECT_EQ(std::nullopt, manager()->GetUserAuthorizedCobrowsePaneId(
                              kAgentA, tab1->GetHandle()));
  EXPECT_EQ(std::nullopt, manager()->GetUserAuthorizedCobrowsePaneId(
                              kAgentA, tab2->GetHandle()));
}

TEST_F(AgentPaneManagerTest, CreatePaneFromTabSnapshotsActiveTabBeforeDetach) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* target_tab = window.AppendTab(profile());
  tabs::TabInterface* active_source_tab = window.AppendTab(profile());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      target_tab->GetContents(), GURL("https://bank.example/account"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      active_source_tab->GetContents(), GURL("https://agent-a.example/chat"));
  window.tab_strip_model.ActivateTabAt(1);
  ASSERT_FALSE(target_tab->IsActivated());
  ASSERT_TRUE(active_source_tab->IsActivated());

  // Detaching the active source tab synchronously activates `target_tab` in
  // `TabStripModel`, but `target_tab` was not active when the user clicked and
  // must not be implicitly authorized.
  CreatePaneFromTabOptions opts_from_active_source;
  opts_from_active_source.target_tabs = {target_tab->GetHandle()};
  opts_from_active_source.initiated_by_user_gesture = true;
  auto pane1 =
      manager()->CreatePaneFromTab(kAgentA, active_source_tab->GetHandle(),
                                   std::move(opts_from_active_source));
  ASSERT_TRUE(pane1.has_value()) << pane1.error();
  EXPECT_TRUE(target_tab->IsActivated());
  EXPECT_FALSE(
      manager()->IsTabImplicitlyAuthorized(kAgentA, target_tab->GetHandle()));
  ASSERT_TRUE(manager()->ClosePane(kAgentA, pane1->pane_id).has_value());

  // Conversely, when `target_tab` was already active before detaching an
  // inactive source tab on a user gesture, `target_tab` is authorized.
  tabs::TabInterface* inactive_source_tab = window.AppendTab(profile());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      inactive_source_tab->GetContents(),
      GURL("https://agent-a.example/chat2"));
  window.tab_strip_model.ActivateTabAt(0);
  ASSERT_TRUE(target_tab->IsActivated());
  ASSERT_FALSE(inactive_source_tab->IsActivated());

  CreatePaneFromTabOptions opts_from_inactive_source;
  opts_from_inactive_source.target_tabs = {target_tab->GetHandle()};
  opts_from_inactive_source.initiated_by_user_gesture = true;
  auto pane2 =
      manager()->CreatePaneFromTab(kAgentA, inactive_source_tab->GetHandle(),
                                   std::move(opts_from_inactive_source));
  ASSERT_TRUE(pane2.has_value()) << pane2.error();
  EXPECT_TRUE(
      manager()->IsTabImplicitlyAuthorized(kAgentA, target_tab->GetHandle()));
}

class AgentPaneManagerMockTimeTest : public AgentPaneManagerTest {
 protected:
  AgentPaneManagerMockTimeTest()
      : AgentPaneManagerTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

TEST_F(AgentPaneManagerMockTimeTest,
       PendingTabAuthorizationExpiresPrunesOnDetachAndFallsThrough) {
  TestWindow window1(profile(), next_seq());
  TestWindow window2(profile(), next_seq());
  tabs::TabInterface* tab1 = window1.AppendTab(profile());
  window1.AppendTab(profile());
  window2.AppendTab(profile());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab1->GetContents(), GURL("https://site-a.example/page"));
  window1.tab_strip_model.ActivateTabAt(0);
  ASSERT_TRUE(tab1->IsActivated());

  // 1) A stale origin-mismatched pending grant is discarded and does not block
  // a fresh user-gestured `CreatePane()` on the new origin.
  manager()->GrantPendingTabAuthorization(kAgentA, tab1->GetHandle());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      tab1->GetContents(), GURL("https://site-b.example/page"));
  CreatePaneOptions gesture_opts;
  gesture_opts.url = GURL("https://agent-a.example/chat");
  gesture_opts.mode = AgentPaneMode::kCobrowse;
  gesture_opts.target_tabs = {tab1->GetHandle()};
  gesture_opts.initiated_by_user_gesture = true;
  auto pane1 = manager()->CreatePane(kAgentA, std::move(gesture_opts));
  ASSERT_TRUE(pane1.has_value()) << pane1.error();
  EXPECT_TRUE(manager()->IsTabImplicitlyAuthorized(kAgentA, tab1->GetHandle()));
  ASSERT_TRUE(manager()->ClosePane(kAgentA, pane1->pane_id).has_value());

  // 2) An unconsumed pending grant expires after its TTL.
  manager()->GrantPendingTabAuthorization(kAgentA, tab1->GetHandle());
  FastForwardBy(base::Seconds(31));
  CreatePaneOptions expired_opts;
  expired_opts.url = GURL("https://agent-a.example/chat");
  expired_opts.mode = AgentPaneMode::kCobrowse;
  expired_opts.target_tabs = {tab1->GetHandle()};
  auto pane2 = manager()->CreatePane(kAgentA, std::move(expired_opts));
  ASSERT_TRUE(pane2.has_value()) << pane2.error();
  EXPECT_FALSE(
      manager()->IsTabImplicitlyAuthorized(kAgentA, tab1->GetHandle()));
  ASSERT_TRUE(manager()->ClosePane(kAgentA, pane2->pane_id).has_value());

  // 3) Detaching a tab immediately prunes its pending grant even if the tab is
  // re-inserted into another window on the same origin.
  const tabs::TabHandle moved_handle = tab1->GetHandle();
  manager()->GrantPendingTabAuthorization(kAgentA, moved_handle);
  std::unique_ptr<tabs::TabModel> detached =
      window1.tab_strip_model.DetachTabForInsertion(moved_handle);
  window2.tab_strip_model.InsertDetachedTabAt(1, std::move(detached),
                                              ADD_ACTIVE);
  CreatePaneOptions detached_opts;
  detached_opts.url = GURL("https://agent-a.example/chat");
  detached_opts.mode = AgentPaneMode::kCobrowse;
  detached_opts.target_tabs = {moved_handle};
  auto pane3 = manager()->CreatePane(kAgentA, std::move(detached_opts));
  ASSERT_TRUE(pane3.has_value()) << pane3.error();
  EXPECT_FALSE(manager()->IsTabImplicitlyAuthorized(kAgentA, moved_handle));
}

TEST_F(AgentPaneManagerTest, ShowAsTabFromUserActionEmitsUserActionReason) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* target_tab = window.AppendTab(profile());

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/chat");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {target_tab->GetHandle()};
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());
  FlushAndClearObserver();

  ShowAsTabOptions show_opts;
  show_opts.window = &window.browser;
  auto promoted =
      manager()->ShowAsTabFromUserAction(kAgentA, pane->pane_id, show_opts);
  ASSERT_TRUE(promoted.has_value());
  EXPECT_EQ(AgentPaneMode::kTab, promoted->mode);
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneChangeReason::kUserAction, observer().changes[0].reason);
}

TEST_F(AgentPaneManagerTest, HiddenPanesStartAndTransitionHidden) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* target_tab = window.AppendTab(profile());

  CreatePaneOptions hidden_opts;
  hidden_opts.url = GURL("https://agent-a.example/chat");
  hidden_opts.mode = AgentPaneMode::kHidden;
  auto hidden_pane = manager()->CreatePane(kAgentA, std::move(hidden_opts));
  ASSERT_TRUE(hidden_pane.has_value());
  content::WebContents* hidden_wc =
      manager()->GetWebContents(hidden_pane->pane_id);
  ASSERT_NE(nullptr, hidden_wc);
  EXPECT_EQ(content::Visibility::HIDDEN, hidden_wc->GetVisibility());

  // Transitioning from `kCobrowse` to `kHidden` hides the pane's WebContents.
  CreatePaneOptions cobrowse_opts;
  cobrowse_opts.url = GURL("https://agent-a.example/chat");
  cobrowse_opts.mode = AgentPaneMode::kCobrowse;
  cobrowse_opts.target_tabs = {target_tab->GetHandle()};
  auto cobrowse_pane = manager()->CreatePane(kAgentA, std::move(cobrowse_opts));
  ASSERT_TRUE(cobrowse_pane.has_value());
  content::WebContents* cobrowse_wc =
      manager()->GetWebContents(cobrowse_pane->pane_id);
  ASSERT_NE(nullptr, cobrowse_wc);
  cobrowse_wc->WasShown();
  EXPECT_EQ(content::Visibility::VISIBLE, cobrowse_wc->GetVisibility());

  auto unbound = manager()->BindToTabs(kAgentA, cobrowse_pane->pane_id, {});
  ASSERT_TRUE(unbound.has_value());
  EXPECT_EQ(AgentPaneMode::kHidden, unbound->mode);
  EXPECT_EQ(content::Visibility::HIDDEN, cobrowse_wc->GetVisibility());

  // Docking a live tab via `CreatePaneFromTab()` hides the detached
  // `WebContents` upfront until a host displays it on an active tab.
  tabs::TabInterface* source_tab = window.AppendTab(profile());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      source_tab->GetContents(), GURL("https://agent-a.example/tab"));
  source_tab->GetContents()->WasShown();
  EXPECT_EQ(content::Visibility::VISIBLE,
            source_tab->GetContents()->GetVisibility());
  CreatePaneFromTabOptions from_tab_opts;
  from_tab_opts.target_tabs = {target_tab->GetHandle()};
  auto from_tab_pane = manager()->CreatePaneFromTab(
      kAgentA, source_tab->GetHandle(), std::move(from_tab_opts));
  ASSERT_TRUE(from_tab_pane.has_value());
  content::WebContents* from_tab_wc =
      manager()->GetWebContents(from_tab_pane->pane_id);
  ASSERT_NE(nullptr, from_tab_wc);
  EXPECT_EQ(content::Visibility::HIDDEN, from_tab_wc->GetVisibility());
}

TEST_F(AgentPaneManagerTest, ShowAsPipFromUserActionEmitsUserActionReason) {
  TestWindow normal_window(profile(), next_seq());
  tabs::TabInterface* target_tab = normal_window.AppendTab(profile());

  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/chat");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {target_tab->GetHandle()};
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());
  content::WebContents* wc = manager()->GetWebContents(pane->pane_id);
  ASSERT_NE(nullptr, wc);
  FlushAndClearObserver();

  auto popped = manager()->ShowAsPipFromUserAction(kAgentA, pane->pane_id);
  ASSERT_TRUE(popped.has_value()) << popped.error();
  EXPECT_EQ(AgentPaneMode::kPip, popped->mode);
  EXPECT_EQ(wc, manager()->GetWebContents(pane->pane_id));
  FlushObserverNotifications();
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kCobrowse, observer().changes[0].previous_mode);
  EXPECT_EQ(AgentPaneMode::kPip, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kUserAction, observer().changes[0].reason);
}

TEST_F(AgentPaneManagerTest, ActiveTaskProtectsPaneFromFreezingAndEviction) {
  SetAgentConversations(kAgentA, {"conv-1", "conv-2"});
  CreatePaneOptions opts;
  opts.url = GURL("https://agent-a.example/chat");
  opts.mode = AgentPaneMode::kHidden;
  opts.conversation_id = "conv-1";
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  content::WebContents* wc = manager()->GetWebContents(pane->pane_id);
  ASSERT_NE(nullptr, wc);
  wc->WasHidden();
  EXPECT_FALSE(wc->IsBeingCaptured());
  EXPECT_EQ(content::Visibility::HIDDEN, wc->GetVisibility());

  // Starting an active task on the linked conversation acquires a hidden
  // capturer handle (`stay_hidden=true, stay_awake=false`).
  SetConversationTaskActive(kAgentA, "conv-1", /*active=*/true);
  manager()->SyncActiveTaskProtection();
  EXPECT_TRUE(wc->IsBeingCaptured());
  EXPECT_EQ(content::Visibility::HIDDEN, wc->GetVisibility());

  // Reassigning the pane to an idle conversation releases the capturer handle;
  // reassigning back to the active conversation re-acquires it.
  ASSERT_TRUE(manager()
                  ->SetPaneConversation(kAgentA, pane->pane_id, "conv-2")
                  .has_value());
  EXPECT_FALSE(wc->IsBeingCaptured());
  ASSERT_TRUE(manager()
                  ->SetPaneConversation(kAgentA, pane->pane_id, "conv-1")
                  .has_value());
  EXPECT_TRUE(wc->IsBeingCaptured());

  // Stopping the task releases the capturer handle.
  SetConversationTaskActive(kAgentA, "conv-1", /*active=*/false);
  manager()->SyncActiveTaskProtection();
  EXPECT_FALSE(wc->IsBeingCaptured());
}

// Tests panes with `features::kAgentsPwcPanes`, which hosts panes that show an
// HTTPS page (or HTTP on localhost, for unpacked extensions) in a
// `pwc::PrivilegedWebContents`.
class AgentPaneManagerPwcTest : public AgentPaneManagerTest {
 protected:
  pwc::PrivilegedWebContents* GetPwc(const AgentPaneInfo& pane) {
    return pwc::PrivilegedWebContents::FromWebContents(
        manager()->GetWebContents(pane.pane_id));
  }

  int32_t GetFeatureId(const AgentPaneInfo& pane) {
    return GetPwc(pane)->policy().content_feature_id();
  }

  AgentPaneInfo CreatePaneOrDie(AgentPaneMode mode,
                                const GURL& url,
                                std::vector<tabs::TabHandle> target_tabs = {},
                                BrowserWindowInterface* window = nullptr) {
    CreatePaneOptions options;
    options.url = url;
    options.mode = mode;
    options.target_tabs = std::move(target_tabs);
    options.window = window;
    auto pane = manager()->CreatePane(kAgentA, std::move(options));
    CHECK(pane.has_value()) << pane.error();
    return *pane;
  }

 private:
  base::test::ScopedFeatureList feature_list_{features::kAgentsPwcPanes};
};

TEST_F(AgentPaneManagerPwcTest, HostsHttpsPanesInEveryMode) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* tab = window.AppendTab(profile());
  const GURL https_url("https://agent-a.example/chat");
  const GURL extension_url("chrome-extension://" + kAgentA + "/panel.html");

  const AgentPaneInfo docked =
      CreatePaneOrDie(AgentPaneMode::kCobrowse, https_url, {tab->GetHandle()});
  const AgentPaneInfo hidden =
      CreatePaneOrDie(AgentPaneMode::kHidden, https_url);
  const AgentPaneInfo in_tab =
      CreatePaneOrDie(AgentPaneMode::kTab, https_url, {}, &window.browser);
  const AgentPaneInfo floating =
      CreatePaneOrDie(AgentPaneMode::kPip, https_url);
  for (const AgentPaneInfo& pane : {docked, hidden, in_tab, floating}) {
    SCOPED_TRACE(static_cast<int>(pane.mode));
    pwc::PrivilegedWebContents* pwc = GetPwc(pane);
    ASSERT_NE(nullptr, pwc);
    EXPECT_EQ(pwc::PrivilegedComponent::kAgent, pwc->component());
    const bool initially_visible =
        pane.mode == AgentPaneMode::kTab || pane.mode == AgentPaneMode::kPip;
    EXPECT_EQ(initially_visible ? content::Visibility::VISIBLE
                                : content::Visibility::HIDDEN,
              pwc->web_contents()->GetVisibility());
    // The pane is locked to the agent's origin, which gets no capabilities.
    const url::Origin origin = url::Origin::Create(https_url);
    EXPECT_TRUE(pwc->policy().IsNavigationAllowed(origin));
    EXPECT_FALSE(pwc->policy().IsCapabilityOrigin(origin));
    EXPECT_FALSE(pwc->policy().IsNavigationAllowed(
        url::Origin::Create(GURL("https://agent-b.example"))));
  }

  // Panes showing other URLs are ordinary `WebContents`.
  EXPECT_EQ(nullptr,
            GetPwc(CreatePaneOrDie(AgentPaneMode::kHidden, extension_url)));

  // So are HTTP pages that aren't on localhost.
  AddAgent(kAgentA, GURL("http://agent-a.example/home"));
  EXPECT_EQ(nullptr,
            GetPwc(CreatePaneOrDie(AgentPaneMode::kHidden,
                                   GURL("http://agent-a.example/chat"))));
}

// Unpacked extensions can use an HTTP server on localhost for development.
TEST_F(AgentPaneManagerPwcTest, HostsLocalhostPanesOfUnpackedExtensions) {
  using extensions::mojom::ManifestLocation;
  static constexpr struct {
    ManifestLocation location;
    const char* url;
    bool expect_pwc;
  } kTestCases[] = {
      {ManifestLocation::kUnpacked, "http://localhost:8080/chat", true},
      {ManifestLocation::kUnpacked, "http://127.0.0.1:8080/chat", true},
      {ManifestLocation::kCommandLine, "http://localhost:8080/chat", true},
      {ManifestLocation::kUnpacked, "http://agent-a.example/chat", false},
      {ManifestLocation::kInternal, "http://localhost:8080/chat", false},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message()
                 << test_case.url << " " << test_case.location);
    extensions::ExtensionRegistry::Get(profile())->AddEnabled(
        extensions::ExtensionBuilder("Agent A")
            .SetID(kAgentA)
            .SetLocation(test_case.location)
            .Build());
    const GURL url(test_case.url);
    AddAgent(kAgentA, url);

    pwc::PrivilegedWebContents* pwc =
        GetPwc(CreatePaneOrDie(AgentPaneMode::kHidden, url));
    ASSERT_EQ(test_case.expect_pwc, pwc != nullptr);
    if (pwc) {
      EXPECT_TRUE(pwc->policy().IsNavigationAllowed(url::Origin::Create(url)));
      EXPECT_FALSE(pwc->policy().IsCapabilityOrigin(url::Origin::Create(url)));
      EXPECT_FALSE(pwc->policy().IsNavigationAllowed(
          url::Origin::Create(GURL("http://localhost:9090"))));
    }
  }
}

// Panes of different agents are isolated from each other, even if both agents
// have the same homepage.
TEST_F(AgentPaneManagerPwcTest, EachAgentHasItsOwnFeatureId) {
  const GURL url("https://agent-a.example/chat");
  AddAgent(kAgentB, url);
  CreatePaneOptions options;
  options.url = url;
  auto pane_b = manager()->CreatePane(kAgentB, std::move(options));
  ASSERT_TRUE(pane_b.has_value()) << pane_b.error();

  const AgentPaneInfo pane_a1 = CreatePaneOrDie(AgentPaneMode::kHidden, url);
  const AgentPaneInfo pane_a2 = CreatePaneOrDie(AgentPaneMode::kHidden, url);
  EXPECT_EQ(GetFeatureId(pane_a1), GetFeatureId(pane_a2));
  EXPECT_NE(GetFeatureId(pane_a1), GetFeatureId(*pane_b));
}

// Moving a pane, in any direction, never replaces its `WebContents`.
TEST_F(AgentPaneManagerPwcTest, MovingBetweenModesKeepsPwc) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  tabs::TabInterface* tab2 = window.AppendTab(profile());
  const AgentPaneInfo pane = CreatePaneOrDie(
      AgentPaneMode::kCobrowse, GURL("https://agent-a.example/chat"),
      {tab1->GetHandle()});
  content::WebContents* web_contents = manager()->GetWebContents(pane.pane_id);
  pwc::PrivilegedWebContents* pwc = GetPwc(pane);
  ASSERT_NE(nullptr, pwc);

  const auto dock = [&](std::vector<tabs::TabHandle> target_tabs) {
    return manager()->BindToTabs(kAgentA, pane.pane_id, target_tabs);
  };
  const auto show_as_tab = [&]() {
    ShowAsTabOptions options;
    options.window = &window.browser;
    return manager()->ShowAsTab(kAgentA, pane.pane_id, options);
  };
  const auto show_as_pip = [&]() {
    return manager()->ShowAsPip(kAgentA, pane.pane_id);
  };
  const auto expect_moved =
      [&](const base::expected<AgentPaneInfo, std::string>& moved,
          AgentPaneMode mode) {
        ASSERT_TRUE(moved.has_value()) << moved.error();
        EXPECT_EQ(mode, moved->mode);
        EXPECT_EQ(web_contents, manager()->GetWebContents(pane.pane_id));
        EXPECT_EQ(pwc, GetPwc(pane));
      };

  expect_moved(dock({tab2->GetHandle()}), AgentPaneMode::kCobrowse);
  expect_moved(show_as_tab(), AgentPaneMode::kTab);
  expect_moved(show_as_pip(), AgentPaneMode::kPip);
  expect_moved(show_as_tab(), AgentPaneMode::kTab);
  expect_moved(dock({}), AgentPaneMode::kHidden);
  expect_moved(show_as_pip(), AgentPaneMode::kPip);
  expect_moved(dock({tab1->GetHandle()}), AgentPaneMode::kCobrowse);
  EXPECT_EQ(2, window.tab_strip_model.count());
}

// Unlike an ordinary tab showing the agent's website, a privileged one doesn't
// outlive the agent.
TEST_F(AgentPaneManagerPwcTest, RemovingAgentClosesPwcTab) {
  TestWindow window(profile(), next_seq());
  window.AppendTab(profile());
  CreatePaneOrDie(AgentPaneMode::kTab, GURL("https://agent-a.example/chat"), {},
                  &window.browser);
  ASSERT_EQ(2, window.tab_strip_model.count());

  manager()->RemovePanesForAgent(kAgentA);
  EXPECT_TRUE(manager()->GetPanes(PaneFilter()).empty());
  EXPECT_EQ(1, window.tab_strip_model.count());
}

TEST_F(AgentPaneManagerPwcTest, CannotDockPageThatOutlivedItsPane) {
  const GURL url("https://agent-a.example/chat");
  AddAgent(kAgentB, url);
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* target_tab = window.AppendTab(profile());
  const AgentPaneInfo pane =
      CreatePaneOrDie(AgentPaneMode::kTab, url, {}, &window.browser);
  content::WebContents* web_contents = manager()->GetWebContents(pane.pane_id);

  // Moving the `WebContents` to a new tab closes the pane, but not the page.
  TabStripModel& tab_strip = window.tab_strip_model;
  tab_strip.AppendWebContents(
      tab_strip.DetachWebContentsAtForInsertion(
          tab_strip.GetIndexOfWebContents(web_contents)),
      /*foreground=*/true);
  ASSERT_TRUE(manager()->GetPanes(PaneFilter()).empty());

  CreatePaneFromTabOptions options;
  options.target_tabs = {target_tab->GetHandle()};
  auto docked = manager()->CreatePaneFromTab(
      kAgentB, tabs::TabInterface::GetFromContents(web_contents)->GetHandle(),
      std::move(options));
  ASSERT_FALSE(docked.has_value());
  EXPECT_EQ("Tab is already isolated for an agent.", docked.error());
}

TEST_F(AgentPaneManagerPwcTest, DisallowedPageClosesPane) {
  TestWindow window(profile(), next_seq());
  tabs::TabInterface* tab = window.AppendTab(profile());
  const AgentPaneInfo pane =
      CreatePaneOrDie(AgentPaneMode::kCobrowse,
                      GURL("https://agent-a.example/chat"), {tab->GetHandle()});
  ASSERT_NE(nullptr, GetPwc(pane));

  AddAgent(kAgentA, GURL("https://new-home.example/"));
  FlushAndClearObserver();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      manager()->GetWebContents(pane.pane_id),
      GURL("https://agent-a.example/chat/2"));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !observer().changes.empty(); }));

  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kNavigatedAway,
            observer().changes[0].reason);
  EXPECT_EQ(std::nullopt, manager()->GetPane(pane.pane_id));
  EXPECT_EQ(1, window.tab_strip_model.count());
}

TEST_F(AgentPaneManagerTest, SyncHostFocusBehavior) {
  TestWindow window1(profile(), next_seq());
  TestWindow window2(profile(), next_seq());
  tabs::TabInterface* tab1 = window1.AppendTab(profile());
  tabs::TabInterface* bg_tab = window1.AppendTab(profile());
  tabs::TabInterface* agent_tab = window1.AppendTab(profile());
  tabs::TabInterface* bg_agent_tab = window1.AppendTab(profile());
  tabs::TabInterface* tab2 = window2.AppendTab(profile());
  window1.tab_strip_model.ActivateTabAt(0);
  ASSERT_EQ(tab1, window1.tab_strip_model.GetActiveTab());
  ASSERT_TRUE(tab1->IsActivated());
  ASSERT_FALSE(bg_tab->IsActivated());
  ASSERT_EQ(tab2, window2.tab_strip_model.GetActiveTab());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      agent_tab->GetContents(), GURL("chrome-extension://" + kAgentA + "/a"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      bg_agent_tab->GetContents(),
      GURL("chrome-extension://" + kAgentA + "/b"));

  // CreatePane in cobrowse mode targeting the active tab focuses target_window.
  CreatePaneOptions opts;
  opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
  opts.mode = AgentPaneMode::kCobrowse;
  opts.target_tabs = {tab1->GetHandle()};
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  ASSERT_EQ(1u, window1.pane_host.events.size());
  EXPECT_EQ(AgentPaneFocusBehavior::kFocus,
            window1.pane_host.events[0].focus_behavior);

  // Background-only bindings in window1 preserve focus while active tab1
  // already hosts a cobrowse pane, and identical-tab re-binds skip SyncHost.
  window1.pane_host.Clear();
  CreatePaneOptions bg_opts;
  bg_opts.url = GURL("chrome-extension://" + kAgentA + "/bg.html");
  bg_opts.mode = AgentPaneMode::kCobrowse;
  bg_opts.target_tabs = {bg_tab->GetHandle()};
  auto bg_pane = manager()->CreatePane(kAgentA, std::move(bg_opts));
  ASSERT_TRUE(bg_pane.has_value()) << bg_pane.error();
  ASSERT_EQ(1u, window1.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window1.pane_host.events[0].kind);
  EXPECT_EQ(AgentPaneFocusBehavior::kPreserve,
            window1.pane_host.events[0].focus_behavior);

  window1.pane_host.Clear();
  ASSERT_TRUE(manager()
                  ->BindToTabs(kAgentA, bg_pane->pane_id, {bg_tab->GetHandle()})
                  .has_value());
  EXPECT_TRUE(window1.pane_host.events.empty());

  window1.pane_host.Clear();
  ASSERT_TRUE(manager()->BindToTabs(kAgentA, bg_pane->pane_id, {}).has_value());
  window1.pane_host.Clear();
  ASSERT_TRUE(manager()
                  ->BindToTabs(kAgentA, bg_pane->pane_id, {bg_tab->GetHandle()})
                  .has_value());
  ASSERT_EQ(1u, window1.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window1.pane_host.events[0].kind);
  EXPECT_EQ(AgentPaneFocusBehavior::kPreserve,
            window1.pane_host.events[0].focus_behavior);

  window1.pane_host.Clear();
  CreatePaneFromTabOptions bg_from_tab_opts;
  bg_from_tab_opts.target_tabs = {bg_tab->GetHandle()};
  ASSERT_TRUE(manager()
                  ->CreatePaneFromTab(kAgentA, bg_agent_tab->GetHandle(),
                                      std::move(bg_from_tab_opts))
                  .has_value());
  ASSERT_EQ(2u, window1.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window1.pane_host.events[1].kind);
  EXPECT_EQ(AgentPaneFocusBehavior::kPreserve,
            window1.pane_host.events[1].focus_behavior);

  // Re-binding to the exact same active tabs focuses without emitting a
  // presentation change event.
  FlushAndClearObserver();
  window1.pane_host.Clear();
  ASSERT_TRUE(manager()
                  ->BindToTabs(kAgentA, pane->pane_id, {tab1->GetHandle()})
                  .has_value());
  FlushObserverNotifications();
  EXPECT_TRUE(observer().changes.empty());
  ASSERT_EQ(1u, window1.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window1.pane_host.events[0].kind);
  EXPECT_EQ(AgentPaneFocusBehavior::kFocus,
            window1.pane_host.events[0].focus_behavior);

  // Adding or dropping a background tab while already displayed on the active
  // tab preserves focus; when shadowed (`IsDisplayingPane` is false), it still
  // focuses.
  window1.pane_host.displayed_pane_id = pane->pane_id;
  window1.pane_host.Clear();
  ASSERT_TRUE(manager()
                  ->BindToTabs(kAgentA, pane->pane_id,
                               {tab1->GetHandle(), bg_tab->GetHandle()})
                  .has_value());
  ASSERT_EQ(2u, window1.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window1.pane_host.events[1].kind);
  EXPECT_EQ(AgentPaneFocusBehavior::kPreserve,
            window1.pane_host.events[1].focus_behavior);

  window1.pane_host.Clear();
  ASSERT_TRUE(manager()
                  ->BindToTabs(kAgentA, pane->pane_id, {tab1->GetHandle()})
                  .has_value());
  ASSERT_EQ(1u, window1.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window1.pane_host.events[0].kind);
  EXPECT_EQ(AgentPaneFocusBehavior::kPreserve,
            window1.pane_host.events[0].focus_behavior);

  window1.pane_host.displayed_pane_id.clear();
  window1.pane_host.Clear();
  ASSERT_TRUE(manager()
                  ->BindToTabs(kAgentA, pane->pane_id,
                               {tab1->GetHandle(), bg_tab->GetHandle()})
                  .has_value());
  ASSERT_EQ(1u, window1.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window1.pane_host.events[0].kind);
  EXPECT_EQ(AgentPaneFocusBehavior::kFocus,
            window1.pane_host.events[0].focus_behavior);

  // Moving the binding to another window preserves focus on the old window and
  // focuses the new target window.
  window1.pane_host.Clear();
  window2.pane_host.Clear();
  ASSERT_TRUE(manager()
                  ->BindToTabs(kAgentA, pane->pane_id, {tab2->GetHandle()})
                  .has_value());
  ASSERT_EQ(2u, window1.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window1.pane_host.events[1].kind);
  EXPECT_EQ(AgentPaneFocusBehavior::kPreserve,
            window1.pane_host.events[1].focus_behavior);
  ASSERT_EQ(1u, window2.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window2.pane_host.events[0].kind);
  EXPECT_EQ(AgentPaneFocusBehavior::kFocus,
            window2.pane_host.events[0].focus_behavior);

  // Conversation updates and pruning preserve focus.
  SetAgentConversations(kAgentA, {"conv-1"});
  window2.pane_host.Clear();
  ASSERT_TRUE(manager()
                  ->SetPaneConversation(kAgentA, pane->pane_id, "conv-1")
                  .has_value());
  ASSERT_EQ(1u, window2.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window2.pane_host.events[0].kind);
  EXPECT_EQ(AgentPaneFocusBehavior::kPreserve,
            window2.pane_host.events[0].focus_behavior);

  window2.pane_host.Clear();
  SetAgentConversations(kAgentA, {});
  manager()->PruneStaleConversations(kAgentA);
  ASSERT_EQ(1u, window2.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window2.pane_host.events[0].kind);
  EXPECT_EQ(AgentPaneFocusBehavior::kPreserve,
            window2.pane_host.events[0].focus_behavior);

  // Unbinding to hidden preserves focus.
  window2.pane_host.Clear();
  ASSERT_TRUE(manager()->BindToTabs(kAgentA, pane->pane_id, {}).has_value());
  ASSERT_EQ(2u, window2.pane_host.events.size());
  EXPECT_EQ(FakeAgentPaneHost::Event::Kind::kSync,
            window2.pane_host.events[1].kind);
  EXPECT_EQ(AgentPaneFocusBehavior::kPreserve,
            window2.pane_host.events[1].focus_behavior);

  // CreatePaneFromTab focuses the target window.
  window1.pane_host.Clear();
  CreatePaneFromTabOptions from_tab_opts;
  from_tab_opts.target_tabs = {tab1->GetHandle()};
  ASSERT_TRUE(manager()
                  ->CreatePaneFromTab(kAgentA, agent_tab->GetHandle(),
                                      std::move(from_tab_opts))
                  .has_value());
  ASSERT_EQ(1u, window1.pane_host.events.size());
  EXPECT_EQ(AgentPaneFocusBehavior::kFocus,
            window1.pane_host.events[0].focus_behavior);
}

}  // namespace
}  // namespace agents

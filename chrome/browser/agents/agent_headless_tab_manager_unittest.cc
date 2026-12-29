// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_headless_tab_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/scoped_observation.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_muted_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/test/base/testing_profile.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/referrer.h"
#include "content/public/common/window_container_type.mojom.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/favicon/favicon_url.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace agents {
namespace {

using ::base::test::ErrorIs;
using ::testing::AtLeast;
using ::testing::HasSubstr;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;
using ::testing::SaveArg;
using ::testing::StrictMock;
using ::testing::_;

constexpr char kAgentA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kAgentB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

class TestFileSelectListener : public content::FileSelectListener {
 public:
  bool canceled() const { return canceled_; }

  void FileSelected(std::vector<blink::mojom::FileChooserFileInfoPtr> files,
                    const base::FilePath& base_dir,
                    blink::mojom::FileChooserParams::Mode mode) override {
    ADD_FAILURE() << "Unexpected FileSelected call";
  }

  void FileSelectionCanceled() override { canceled_ = true; }

 protected:
  ~TestFileSelectListener() override = default;

 private:
  bool canceled_ = false;
};

class MockObserver : public AgentHeadlessTabManager::Observer {
 public:
  MOCK_METHOD(void,
              OnHeadlessTabCreated,
              (const AgentHeadlessTabInfo& tab),
              (override));
  MOCK_METHOD(void,
              OnHeadlessTabUpdated,
              (int headless_tab_id, const AgentHeadlessTabInfo& tab),
              (override));
  MOCK_METHOD(void,
              OnHeadlessTabRemoved,
              (const extensions::ExtensionId& agent_id,
               int headless_tab_id,
               AgentHeadlessTabRemoveReason reason),
              (override));
};

}  // namespace

class AgentHeadlessTabManagerTest : public testing::Test {
 protected:
  AgentHeadlessTabManagerTest()
      : tab_strip_model_(&tab_strip_delegate_, &profile_),
        window_session_id_(SessionID::NewUnique()),
        manager_(
            &profile_,
            base::BindRepeating(&AgentHeadlessTabManagerTest::IsActiveTask,
                                base::Unretained(this)),
            base::BindRepeating(&AgentHeadlessTabManagerTest::HasWriteAccess,
                                base::Unretained(this)),
            base::BindRepeating(&AgentHeadlessTabManagerTest::OnWillAdopt,
                                base::Unretained(this)),
            base::BindRepeating(&AgentHeadlessTabManagerTest::OnDidAdopt,
                                base::Unretained(this)),
            base::BindRepeating(&AgentHeadlessTabManagerTest::OnDidPromote,
                                base::Unretained(this))) {
    ON_CALL(browser_, GetProfile()).WillByDefault(Return(&profile_));
    ON_CALL(std::as_const(browser_), GetProfile())
        .WillByDefault(Return(&profile_));
    ON_CALL(browser_, GetType())
        .WillByDefault(Return(BrowserWindowInterface::TYPE_NORMAL));
    ON_CALL(browser_, IsDeleteScheduled()).WillByDefault(Return(false));
    ON_CALL(browser_, GetTabStripModel())
        .WillByDefault(Return(&tab_strip_model_));
    ON_CALL(std::as_const(browser_), GetTabStripModel())
        .WillByDefault(Return(&tab_strip_model_));
    ON_CALL(browser_, GetSessionID())
        .WillByDefault(ReturnRef(window_session_id_));
    tab_strip_delegate_.SetBrowserWindowInterface(&browser_);
  }

  ~AgentHeadlessTabManagerTest() override { tab_strip_model_.CloseAllTabs(); }

  tabs::TabHandle AddNormalTab(const GURL& url) {
    std::unique_ptr<content::WebContents> wc =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    content::WebContentsTester::For(wc.get())->NavigateAndCommit(url);
    sessions::SessionTabHelper::CreateForWebContents(
        wc.get(),
        base::BindRepeating(
            [](content::WebContents*) -> sessions::SessionTabHelperDelegate* {
              return nullptr;
            }));
    const int index = tab_strip_model_.InsertWebContentsAt(
        tab_strip_model_.count(), std::move(wc), ADD_NONE);
    return tab_strip_model_.GetTabAtIndex(index)->GetHandle();
  }

  bool IsActiveTask(const extensions::ExtensionId& agent_id,
                    std::string_view task_id) {
    return active_tasks_.contains(
        std::make_pair(agent_id, std::string(task_id)));
  }

  base::expected<AgentHeadlessTabInfo, std::string> AdoptTestWebContents(
      std::string_view agent_id,
      std::string_view task_id) {
    return manager_.AdoptWebContentsInternal(
        std::string(agent_id), task_id,
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr));
  }

  bool HasWriteAccess(const extensions::ExtensionId& agent_id,
                      std::string_view task_id,
                      tabs::TabHandle tab) {
    return write_tabs_.contains(
        std::make_tuple(agent_id, std::string(task_id), tab));
  }

  void OnWillAdopt(tabs::TabHandle tab) { will_adopt_count_++; }
  void OnDidAdopt(const extensions::ExtensionId& agent_id,
                  std::string_view task_id,
                  tabs::TabHandle tab) {
    did_adopt_count_++;
  }
  void OnDidPromote(const extensions::ExtensionId& agent_id,
                    std::string_view task_id,
                    tabs::TabHandle tab) {
    did_promote_count_++;
  }

  std::unique_ptr<content::MediaStreamUI> StartUserMediaCapture(
      content::WebContents* web_contents,
      blink::mojom::MediaStreamType stream_type) {
    scoped_refptr<MediaStreamCaptureIndicator> indicator =
        MediaCaptureDevicesDispatcher::GetInstance()
            ->GetMediaStreamCaptureIndicator();
    blink::mojom::StreamDevices devices;
    const blink::MediaStreamDevice device(stream_type, "id", "name");
    if (stream_type == blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE) {
      devices.audio_device = device;
    } else {
      devices.video_device = device;
    }
    std::unique_ptr<content::MediaStreamUI> stream =
        indicator->RegisterMediaStream(web_contents, devices);
    stream->OnStarted(base::DoNothing(),
                      content::MediaStreamUI::SourceCallback(), std::string(),
                      {}, content::MediaStreamUI::StateChangeCallback());
    return stream;
  }

  int will_adopt_count_ = 0;
  int did_adopt_count_ = 0;
  int did_promote_count_ = 0;

  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  tabs::TabModel::PreventFeatureInitializationForTesting prevent_feature_init_;
  TestingProfile profile_;
  TestTabStripModelDelegate tab_strip_delegate_;
  NiceMock<MockBrowserWindowInterface> browser_;
  TabStripModel tab_strip_model_;
  SessionID window_session_id_;
  base::flat_set<std::pair<extensions::ExtensionId, std::string>> active_tasks_;
  base::flat_set<
      std::tuple<extensions::ExtensionId, std::string, tabs::TabHandle>>
      write_tabs_;
  AgentHeadlessTabManager manager_;
};

TEST_F(AgentHeadlessTabManagerTest, CreateRequiresActiveTaskAndEnforcesCaps) {
  EXPECT_THAT(manager_.Create(kAgentA, "t1"),
              ErrorIs(HasSubstr("Active task")));
  EXPECT_FALSE(manager_.HasHeadlessTabsForAgent(kAgentA));

  active_tasks_.insert({kAgentA, "t1"});
  active_tasks_.insert({kAgentA, "t2"});
  active_tasks_.insert({kAgentA, "t3"});

  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentHeadlessTabManager,
                          AgentHeadlessTabManager::Observer>
      obs(&observer);
  obs.Observe(&manager_);

  EXPECT_CALL(observer, OnHeadlessTabCreated(_)).Times(10);
  for (int i = 0; i < 10; ++i) {
    auto created = manager_.Create(kAgentA, "t1");
    ASSERT_TRUE(created.has_value());
    EXPECT_GT(created->id, 0);
    EXPECT_FALSE(created->navigable_id.empty());
    EXPECT_EQ(kAgentA, created->agent_id);
    EXPECT_EQ("t1", created->task_id);
    EXPECT_EQ(GURL("about:blank"), created->url);
    content::WebContents* wc = manager_.GetWebContents(created->id);
    ASSERT_NE(nullptr, wc);
    EXPECT_TRUE(wc->IsAudioMuted());
  }
  EXPECT_TRUE(manager_.HasHeadlessTabsForAgent(kAgentA));
  EXPECT_FALSE(manager_.HasHeadlessTabsForAgent(kAgentB));
  testing::Mock::VerifyAndClearExpectations(&observer);

  // 11th tab in same task hits per-task cap (10).
  EXPECT_THAT(manager_.Create(kAgentA, "t1"), ErrorIs(HasSubstr("per task")));

  // 10 more in t2 hits per-agent cap (20).
  EXPECT_CALL(observer, OnHeadlessTabCreated(_)).Times(10);
  for (int i = 0; i < 10; ++i) {
    ASSERT_TRUE(manager_.Create(kAgentA, "t2").has_value());
  }
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_THAT(manager_.Create(kAgentA, "t3"), ErrorIs(HasSubstr("per agent")));
}

TEST_F(AgentHeadlessTabManagerTest, QueryLookupAndAgentIsolation) {
  active_tasks_.insert({kAgentA, "t1"});
  active_tasks_.insert({kAgentA, "t2"});

  auto t1 = manager_.Create(kAgentA, "t1");
  ASSERT_TRUE(t1.has_value());
  auto t2 = manager_.Create(kAgentA, "t2");
  ASSERT_TRUE(t2.has_value());

  EXPECT_EQ(1u, manager_.Query(kAgentA, "t1").size());
  EXPECT_EQ(2u, manager_.Query(kAgentA, std::nullopt).size());
  EXPECT_TRUE(manager_.Query(kAgentB, std::nullopt).empty());

  content::WebContents* wc1 = manager_.GetWebContents(t1->id);
  ASSERT_NE(nullptr, wc1);
  ASSERT_TRUE(manager_.GetByWebContents(wc1).has_value());
  EXPECT_EQ(t1->id, manager_.GetByWebContents(wc1)->id);
  ASSERT_TRUE(manager_.GetByNavigableId(t1->navigable_id).has_value());
  EXPECT_EQ(t1->id, manager_.GetByNavigableId(t1->navigable_id)->id);

  std::unique_ptr<content::WebContents> unmanaged =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  EXPECT_FALSE(manager_.GetByWebContents(unmanaged.get()).has_value());
  EXPECT_FALSE(manager_.GetByWebContents(nullptr).has_value());

  // Cross-agent isolation on Get and Close.
  EXPECT_FALSE(manager_.Get(kAgentB, t1->id).has_value());
  EXPECT_THAT(manager_.Close(kAgentB, t1->id), ErrorIs(HasSubstr("not found")));
}

TEST_F(AgentHeadlessTabManagerTest, CloseCloseTabsForTaskAndAgentUnload) {
  active_tasks_.insert({kAgentA, "t1"});
  active_tasks_.insert({kAgentA, "t2"});
  active_tasks_.insert({kAgentB, "t1"});

  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentHeadlessTabManager,
                          AgentHeadlessTabManager::Observer>
      obs(&observer);
  obs.Observe(&manager_);

  EXPECT_CALL(observer, OnHeadlessTabCreated(_)).Times(4);
  auto a1 = manager_.Create(kAgentA, "t1");
  auto a2 = manager_.Create(kAgentA, "t1");
  auto a3 = manager_.Create(kAgentA, "t2");
  auto b1 = manager_.Create(kAgentB, "t1");
  ASSERT_TRUE(a1.has_value() && a2.has_value() && a3.has_value() &&
              b1.has_value());
  testing::Mock::VerifyAndClearExpectations(&observer);

  EXPECT_CALL(observer,
              OnHeadlessTabRemoved(kAgentA, a1->id,
                                   AgentHeadlessTabRemoveReason::kClosed));
  ASSERT_TRUE(manager_.Close(kAgentA, a1->id).has_value());
  EXPECT_THAT(manager_.Close(kAgentA, a1->id), ErrorIs(HasSubstr("not found")));
  testing::Mock::VerifyAndClearExpectations(&observer);

  EXPECT_CALL(observer,
              OnHeadlessTabRemoved(kAgentA, a2->id,
                                   AgentHeadlessTabRemoveReason::kClosed));
  manager_.CloseTabsForTask(kAgentA, "t1");
  EXPECT_TRUE(manager_.Query(kAgentA, "t1").empty());
  testing::Mock::VerifyAndClearExpectations(&observer);

  EXPECT_CALL(observer,
              OnHeadlessTabRemoved(kAgentA, a3->id,
                                   AgentHeadlessTabRemoveReason::kClosed));
  manager_.HandleAgentUnloaded(kAgentA);
  EXPECT_FALSE(manager_.HasHeadlessTabsForAgent(kAgentA));
  EXPECT_TRUE(manager_.HasHeadlessTabsForAgent(kAgentB));
}

TEST_F(AgentHeadlessTabManagerTest,
       ObserverReceivesNavigationTitleAndFaviconUpdates) {
  active_tasks_.insert({kAgentA, "t1"});

  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentHeadlessTabManager,
                          AgentHeadlessTabManager::Observer>
      obs(&observer);
  obs.Observe(&manager_);

  // Adopt a `TestWebContents` (instead of calling `Create()`, which allocates a
  // production `WebContentsImpl`) so `WebContentsTester` can drive commits and
  // favicon updates.
  EXPECT_CALL(observer, OnHeadlessTabCreated(_));
  auto created = AdoptTestWebContents(kAgentA, "t1");
  ASSERT_TRUE(created.has_value());
  content::WebContents* wc = manager_.GetWebContents(created->id);
  ASSERT_NE(nullptr, wc);
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Committing a navigation emits OnHeadlessTabUpdated with the committed URL.
  const GURL first_url("https://example.com/start");
  AgentHeadlessTabInfo last_info;
  EXPECT_CALL(observer, OnHeadlessTabUpdated(created->id, _))
      .Times(AtLeast(1))
      .WillRepeatedly(SaveArg<1>(&last_info));
  content::WebContentsTester::For(wc)->NavigateAndCommit(first_url);
  EXPECT_EQ(first_url, last_info.url);
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Title updates emit OnHeadlessTabUpdated with the new title.
  EXPECT_CALL(observer, OnHeadlessTabUpdated(created->id, _))
      .WillOnce(SaveArg<1>(&last_info));
  wc->UpdateTitleForEntry(wc->GetController().GetLastCommittedEntry(),
                          u"Example Title");
  EXPECT_EQ(u"Example Title", last_info.title);
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Favicon updates emit OnHeadlessTabUpdated with the primary candidate URL.
  const GURL icon_url("https://example.com/favicon.ico");
  std::vector<blink::mojom::FaviconURLPtr> icons;
  auto icon = blink::mojom::FaviconURL::New();
  icon->icon_url = icon_url;
  icon->icon_type = blink::mojom::FaviconIconType::kFavicon;
  icons.push_back(std::move(icon));
  EXPECT_CALL(observer, OnHeadlessTabUpdated(created->id, _))
      .WillOnce(SaveArg<1>(&last_info));
  content::WebContentsTester::For(wc)->TestUpdateFaviconURL(icons);
  EXPECT_EQ(icon_url, last_info.fav_icon_url);
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Cross-document commit resets `fav_icon_url`.
  const GURL second_url("https://example.com/next");
  EXPECT_CALL(observer, OnHeadlessTabUpdated(created->id, _))
      .Times(AtLeast(1))
      .WillRepeatedly(SaveArg<1>(&last_info));
  content::WebContentsTester::For(wc)->NavigateAndCommit(second_url);
  EXPECT_EQ(second_url, last_info.url);
  EXPECT_TRUE(last_info.fav_icon_url.is_empty());
  testing::Mock::VerifyAndClearExpectations(&observer);

  // An uncommitted pending navigation does not emit or replace `url`.
  wc->GetController().LoadURL(GURL("https://pending.example/"),
                              content::Referrer(), ui::PAGE_TRANSITION_LINK,
                              std::string());
  ASSERT_TRUE(manager_.Get(kAgentA, created->id).has_value());
  EXPECT_EQ(second_url, manager_.Get(kAgentA, created->id)->url);
}

TEST_F(AgentHeadlessTabManagerTest, WindowCloseDestroysTabAndNotifies) {
  active_tasks_.insert({kAgentA, "t1"});

  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentHeadlessTabManager,
                          AgentHeadlessTabManager::Observer>
      obs(&observer);
  obs.Observe(&manager_);

  EXPECT_CALL(observer, OnHeadlessTabCreated(_));
  auto created = manager_.Create(kAgentA, "t1");
  ASSERT_TRUE(created.has_value());
  content::WebContents* wc = manager_.GetWebContents(created->id);
  ASSERT_NE(nullptr, wc);
  ASSERT_NE(nullptr, wc->GetDelegate());
  testing::Mock::VerifyAndClearExpectations(&observer);

  EXPECT_CALL(observer,
              OnHeadlessTabRemoved(kAgentA, created->id,
                                   AgentHeadlessTabRemoveReason::kClosed));
  wc->GetDelegate()->CloseContents(wc);
  EXPECT_FALSE(manager_.Get(kAgentA, created->id).has_value());
  EXPECT_FALSE(manager_.HasHeadlessTabsForAgent(kAgentA));
}

TEST_F(AgentHeadlessTabManagerTest, DeniesFileChooserAndMediaAccess) {
  active_tasks_.insert({kAgentA, "t1"});
  auto created = manager_.Create(kAgentA, "t1");
  ASSERT_TRUE(created.has_value());
  content::WebContents* wc = manager_.GetWebContents(created->id);
  ASSERT_NE(nullptr, wc);
  content::WebContentsDelegate* delegate = wc->GetDelegate();
  ASSERT_NE(nullptr, delegate);

  auto listener = base::MakeRefCounted<TestFileSelectListener>();
  delegate->RunFileChooser(wc->GetPrimaryMainFrame(), listener,
                           blink::mojom::FileChooserParams());
  EXPECT_TRUE(listener->canceled());

  content::MediaStreamRequest request(
      wc->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
      wc->GetPrimaryMainFrame()->GetRoutingID(), /*page_request_id=*/0,
      url::Origin::Create(GURL("https://example.com")), /*user_gesture=*/true,
      blink::MEDIA_GENERATE_STREAM, /*requested_audio_device_ids=*/{},
      /*requested_video_device_ids=*/{},
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE,
      /*disable_local_echo=*/false, /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);
  base::test::TestFuture<blink::mojom::MediaStreamRequestResult, bool>
      media_future;
  delegate->RequestMediaAccessPermission(
      wc, request,
      base::BindOnce(
          [](base::OnceCallback<void(blink::mojom::MediaStreamRequestResult,
                                     bool)> cb,
             const blink::mojom::StreamDevicesSet&,
             blink::mojom::MediaStreamRequestResult result,
             std::unique_ptr<content::MediaStreamUI> ui) {
            std::move(cb).Run(result, ui == nullptr);
          },
          media_future.GetCallback()));
  EXPECT_EQ(blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED,
            media_future.Get<0>());
  EXPECT_TRUE(media_future.Get<1>());
}

TEST_F(AgentHeadlessTabManagerTest, OnProfileWillBeDestroyedClearsSilently) {
  active_tasks_.insert({kAgentA, "t1"});

  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentHeadlessTabManager,
                          AgentHeadlessTabManager::Observer>
      obs(&observer);
  obs.Observe(&manager_);

  EXPECT_CALL(observer, OnHeadlessTabCreated(_));
  ASSERT_TRUE(manager_.Create(kAgentA, "t1").has_value());
  ASSERT_TRUE(manager_.HasHeadlessTabsForAgent(kAgentA));
  testing::Mock::VerifyAndClearExpectations(&observer);

  manager_.OnProfileWillBeDestroyed(&profile_);
  EXPECT_FALSE(manager_.HasHeadlessTabsForAgent(kAgentA));
  EXPECT_THAT(manager_.Create(kAgentA, "t1"),
              ErrorIs(HasSubstr("shutting down")));
}

TEST_F(AgentHeadlessTabManagerTest, AdoptFromTabRejectsIneligibleTabs) {
  active_tasks_.insert({kAgentA, "t1"});
  tabs::TabHandle tab1 = AddNormalTab(GURL("https://one.example/"));
  ASSERT_EQ(1, tab_strip_model_.count());

  // Rejects adopting without write permission.
  EXPECT_THAT(manager_.AdoptFromTab(kAgentA, "t1", tab1),
              ErrorIs(HasSubstr("write permission")));

  // Rejects sole remaining tab in the window.
  write_tabs_.insert({kAgentA, "t1", tab1});
  EXPECT_THAT(manager_.AdoptFromTab(kAgentA, "t1", tab1),
              ErrorIs(HasSubstr("sole remaining")));

  AddNormalTab(GURL("https://two.example/"));
  ASSERT_EQ(2, tab_strip_model_.count());

  // Rejects pinned tab.
  tab_strip_model_.SetTabPinned(0, true);
  EXPECT_THAT(manager_.AdoptFromTab(kAgentA, "t1", tab1),
              ErrorIs(HasSubstr("pinned")));
  tab_strip_model_.SetTabPinned(0, false);

  // Rejects tab capturing microphone or camera.
  {
    auto audio_stream = StartUserMediaCapture(
        tab1.Get()->GetContents(),
        blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE);
    EXPECT_THAT(manager_.AdoptFromTab(kAgentA, "t1", tab1),
                ErrorIs(HasSubstr("camera or microphone")));
  }
  {
    auto video_stream = StartUserMediaCapture(
        tab1.Get()->GetContents(),
        blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE);
    EXPECT_THAT(manager_.AdoptFromTab(kAgentA, "t1", tab1),
                ErrorIs(HasSubstr("camera or microphone")));
  }

  // Rejects split tab.
  tab_strip_model_.ActivateTabAt(0);
  tab_strip_model_.AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  EXPECT_THAT(manager_.AdoptFromTab(kAgentA, "t1", tab1),
              ErrorIs(HasSubstr("split")));
}

TEST_F(AgentHeadlessTabManagerTest, AdoptFromTabRejectsIneligibleSourceWindow) {
  active_tasks_.insert({kAgentA, "t1"});
  tabs::TabHandle tab1 = AddNormalTab(GURL("https://one.example/"));
  AddNormalTab(GURL("https://two.example/"));
  write_tabs_.insert({kAgentA, "t1", tab1});

  ON_CALL(browser_, GetType())
      .WillByDefault(Return(BrowserWindowInterface::TYPE_POPUP));
  EXPECT_THAT(manager_.AdoptFromTab(kAgentA, "t1", tab1),
              ErrorIs(HasSubstr("eligible normal")));
  ON_CALL(browser_, GetType())
      .WillByDefault(Return(BrowserWindowInterface::TYPE_NORMAL));

  ON_CALL(browser_, IsDeleteScheduled()).WillByDefault(Return(true));
  EXPECT_THAT(manager_.AdoptFromTab(kAgentA, "t1", tab1),
              ErrorIs(HasSubstr("eligible normal")));
  ON_CALL(browser_, IsDeleteScheduled()).WillByDefault(Return(false));

  ON_CALL(browser_, GetProfile()).WillByDefault(Return(nullptr));
  ON_CALL(std::as_const(browser_), GetProfile()).WillByDefault(Return(nullptr));
  EXPECT_THAT(manager_.AdoptFromTab(kAgentA, "t1", tab1),
              ErrorIs(HasSubstr("eligible normal")));
  ON_CALL(browser_, GetProfile()).WillByDefault(Return(&profile_));
  ON_CALL(std::as_const(browser_), GetProfile())
      .WillByDefault(Return(&profile_));
}

TEST_F(AgentHeadlessTabManagerTest,
       AdoptFromTabPreservesIdMutesRemovesModalManagerAndCloses) {
  active_tasks_.insert({kAgentA, "t1"});
  tabs::TabHandle tab1 = AddNormalTab(GURL("https://one.example/"));
  AddNormalTab(GURL("https://two.example/"));
  write_tabs_.insert({kAgentA, "t1", tab1});
  content::WebContents* wc = tab1.Get()->GetContents();
  web_modal::WebContentsModalDialogManager::CreateForWebContents(wc);
  ASSERT_NE(nullptr,
            web_modal::WebContentsModalDialogManager::FromWebContents(wc));
  const int original_id = sessions::SessionTabHelper::IdForTab(wc).id();

  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentHeadlessTabManager,
                          AgentHeadlessTabManager::Observer>
      obs(&observer);
  obs.Observe(&manager_);

  EXPECT_CALL(observer, OnHeadlessTabCreated(_));
  auto adopted = manager_.AdoptFromTab(kAgentA, "t1", tab1);
  ASSERT_TRUE(adopted.has_value());
  EXPECT_EQ(original_id, adopted->id);
  EXPECT_EQ(1, tab_strip_model_.count());
  EXPECT_TRUE(wc->IsAudioMuted());
  EXPECT_EQ(TabMutedReason::kExtension, GetTabAudioMutedReason(wc));
  ASSERT_NE(nullptr, LastMuteMetadata::FromWebContents(wc));
  EXPECT_EQ(kAgentA, LastMuteMetadata::FromWebContents(wc)->extension_id);
  EXPECT_EQ(nullptr,
            web_modal::WebContentsModalDialogManager::FromWebContents(wc));
  EXPECT_EQ(1, will_adopt_count_);
  EXPECT_EQ(1, did_adopt_count_);
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Close() on an adopted tab destroys it instead of restoring it to the tab
  // strip.
  EXPECT_CALL(observer,
              OnHeadlessTabRemoved(kAgentA, adopted->id,
                                   AgentHeadlessTabRemoveReason::kClosed));
  ASSERT_TRUE(manager_.Close(kAgentA, adopted->id).has_value());
  EXPECT_EQ(1, tab_strip_model_.count());
  EXPECT_FALSE(manager_.HasHeadlessTabsForAgent(kAgentA));
}

TEST_F(AgentHeadlessTabManagerTest,
       ToTabRejectsMissingGestureAndIneligibleWindow) {
  active_tasks_.insert({kAgentA, "t1"});
  auto created = manager_.Create(kAgentA, "t1");
  ASSERT_TRUE(created.has_value());

  PromoteHeadlessTabOptions active_opts;
  active_opts.window = &browser_;
  active_opts.active = true;
  EXPECT_THAT(manager_.ToTab(kAgentA, created->id, active_opts),
              ErrorIs(HasSubstr("user gesture")));

  PromoteHeadlessTabOptions unmute_opts;
  unmute_opts.window = &browser_;
  unmute_opts.unmute = true;
  EXPECT_THAT(manager_.ToTab(kAgentA, created->id, unmute_opts),
              ErrorIs(HasSubstr("user gesture")));

  PromoteHeadlessTabOptions null_window_opts;
  EXPECT_THAT(manager_.ToTab(kAgentA, created->id, null_window_opts),
              ErrorIs(HasSubstr("normal regular-profile window")));

  NiceMock<MockBrowserWindowInterface> other_window;
  ON_CALL(other_window, GetProfile()).WillByDefault(Return(&profile_));
  ON_CALL(std::as_const(other_window), GetProfile())
      .WillByDefault(Return(&profile_));
  ON_CALL(other_window, GetType())
      .WillByDefault(Return(BrowserWindowInterface::TYPE_POPUP));
  ON_CALL(other_window, IsDeleteScheduled()).WillByDefault(Return(false));
  ON_CALL(other_window, GetTabStripModel())
      .WillByDefault(Return(&tab_strip_model_));
  ON_CALL(std::as_const(other_window), GetTabStripModel())
      .WillByDefault(Return(&tab_strip_model_));

  PromoteHeadlessTabOptions bad_window_opts;
  bad_window_opts.window = &other_window;
  EXPECT_THAT(manager_.ToTab(kAgentA, created->id, bad_window_opts),
              ErrorIs(HasSubstr("normal regular-profile window")));

  ON_CALL(other_window, GetType())
      .WillByDefault(Return(BrowserWindowInterface::TYPE_NORMAL));
  ON_CALL(other_window, IsDeleteScheduled()).WillByDefault(Return(true));
  EXPECT_THAT(manager_.ToTab(kAgentA, created->id, bad_window_opts),
              ErrorIs(HasSubstr("normal regular-profile window")));

  ON_CALL(other_window, IsDeleteScheduled()).WillByDefault(Return(false));
  ON_CALL(other_window, GetProfile()).WillByDefault(Return(nullptr));
  ON_CALL(std::as_const(other_window), GetProfile())
      .WillByDefault(Return(nullptr));
  EXPECT_THAT(manager_.ToTab(kAgentA, created->id, bad_window_opts),
              ErrorIs(HasSubstr("normal regular-profile window")));
}

TEST_F(AgentHeadlessTabManagerTest,
       ToTabPromotesMutedByDefaultAndUnmutesWithGesture) {
  active_tasks_.insert({kAgentA, "t1"});
  tabs::TabHandle tab1 = AddNormalTab(GURL("https://one.example/"));
  tabs::TabHandle tab2 = AddNormalTab(GURL("https://two.example/"));
  tab_strip_model_.ActivateTabAt(1);
  write_tabs_.insert({kAgentA, "t1", tab1});
  const int original_id =
      sessions::SessionTabHelper::IdForTab(tab1.Get()->GetContents()).id();

  auto adopted = manager_.AdoptFromTab(kAgentA, "t1", tab1);
  ASSERT_TRUE(adopted.has_value());

  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentHeadlessTabManager,
                          AgentHeadlessTabManager::Observer>
      obs(&observer);
  obs.Observe(&manager_);

  // Default options keep the tab inactive and muted with extension reason.
  PromoteHeadlessTabOptions default_opts;
  default_opts.window = &browser_;
  EXPECT_CALL(observer,
              OnHeadlessTabRemoved(kAgentA, original_id,
                                   AgentHeadlessTabRemoveReason::kPromoted));
  auto promoted_default = manager_.ToTab(kAgentA, adopted->id, default_opts);
  ASSERT_TRUE(promoted_default.has_value());
  EXPECT_EQ(original_id, promoted_default->tab_id);
  EXPECT_EQ(2, tab_strip_model_.count());
  EXPECT_EQ(tab2.Get(), tab_strip_model_.GetActiveTab());
  content::WebContents* promoted_wc =
      promoted_default->tab.Get()->GetContents();
  EXPECT_TRUE(promoted_wc->IsAudioMuted());
  EXPECT_EQ(TabMutedReason::kExtension, GetTabAudioMutedReason(promoted_wc));
  ASSERT_NE(nullptr, LastMuteMetadata::FromWebContents(promoted_wc));
  EXPECT_EQ(kAgentA,
            LastMuteMetadata::FromWebContents(promoted_wc)->extension_id);
  EXPECT_FALSE(manager_.Get(kAgentA, original_id).has_value());
  EXPECT_EQ(1, did_promote_count_);
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Promoting with a user gesture activates and unmutes the tab.
  write_tabs_.insert({kAgentA, "t1", promoted_default->tab});
  EXPECT_CALL(observer, OnHeadlessTabCreated(_));
  auto adopted_again =
      manager_.AdoptFromTab(kAgentA, "t1", promoted_default->tab);
  ASSERT_TRUE(adopted_again.has_value());
  testing::Mock::VerifyAndClearExpectations(&observer);

  PromoteHeadlessTabOptions gesture_opts;
  gesture_opts.window = &browser_;
  gesture_opts.active = true;
  gesture_opts.unmute = true;
  gesture_opts.has_user_gesture = true;
  EXPECT_CALL(observer,
              OnHeadlessTabRemoved(kAgentA, original_id,
                                   AgentHeadlessTabRemoveReason::kPromoted));
  auto promoted_gesture =
      manager_.ToTab(kAgentA, adopted_again->id, gesture_opts);
  ASSERT_TRUE(promoted_gesture.has_value());
  EXPECT_EQ(original_id, promoted_gesture->tab_id);
  EXPECT_EQ(promoted_gesture->tab.Get(), tab_strip_model_.GetActiveTab());
  EXPECT_FALSE(promoted_gesture->tab.Get()->GetContents()->IsAudioMuted());
  EXPECT_FALSE(manager_.Get(kAgentA, original_id).has_value());
  EXPECT_EQ(2, did_promote_count_);
}

TEST_F(AgentHeadlessTabManagerTest, WindowOpenSpawnsSiblingAndUnloadClosesAll) {
  active_tasks_.insert({kAgentA, "t1"});
  auto parent = manager_.Create(kAgentA, "t1");
  ASSERT_TRUE(parent.has_value());

  // window.open() defers resuming requests until after adoption and spawns a
  // sibling headless tab under the same task when user-gestured.
  content::WebContents* parent_wc = manager_.GetWebContents(parent->id);
  ASSERT_NE(nullptr, parent_wc);
  content::WebContentsDelegate* delegate = parent_wc->GetDelegate();
  ASSERT_NE(nullptr, delegate);
  EXPECT_FALSE(delegate->ShouldResumeRequestsForCreatedWindow());
  EXPECT_FALSE(delegate->IsWebContentsCreationOverridden(
      nullptr, nullptr, content::mojom::WindowContainerType::NORMAL, GURL(), "",
      GURL("https://popup.example/")));

  // Non-gestured popups and unsupported dispositions (e.g. PiP) are blocked.
  {
    bool blocked = false;
    EXPECT_EQ(nullptr, delegate->AddNewContents(
                           parent_wc,
                           content::WebContentsTester::CreateTestWebContents(
                               &profile_, nullptr),
                           GURL("https://popup.example/"),
                           ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                           blink::mojom::WindowFeatures(),
                           /*user_gesture=*/false, &blocked));
    EXPECT_TRUE(blocked);
  }
  {
    bool blocked = false;
    EXPECT_EQ(
        nullptr,
        delegate->AddNewContents(
            parent_wc,
            content::WebContentsTester::CreateTestWebContents(&profile_,
                                                              nullptr),
            GURL("https://popup.example/"),
            ui::mojom::WindowOpenDisposition::kNewPictureInPicture,
            blink::mojom::WindowFeatures(), /*user_gesture=*/true, &blocked));
    EXPECT_TRUE(blocked);
  }

  std::unique_ptr<content::WebContents> popup_wc =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  bool was_blocked = false;
  content::WebContents* adopted_popup = delegate->AddNewContents(
      parent_wc, std::move(popup_wc), GURL("https://popup.example/"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      blink::mojom::WindowFeatures(), /*user_gesture=*/true, &was_blocked);
  EXPECT_FALSE(was_blocked);
  EXPECT_NE(nullptr, adopted_popup);
  EXPECT_EQ(2u, manager_.Query(kAgentA, "t1").size());

  // OpenURLFromTab handles kCurrentTab and user-gestured new-tab dispositions,
  // rejecting ungestured new-tab opens.
  const url::Origin initiator_origin =
      url::Origin::Create(GURL("https://parent.example/"));
  bool nav_cb_called = false;
  content::OpenURLParams same_tab_params(
      GURL("https://same.example/"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kCurrentTab, ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  same_tab_params.initiator_origin = initiator_origin;
  EXPECT_EQ(
      parent_wc,
      delegate->OpenURLFromTab(
          parent_wc, same_tab_params,
          base::BindOnce(
              [](bool* called, content::NavigationHandle&) { *called = true; },
              &nav_cb_called)));
  EXPECT_TRUE(nav_cb_called);
  content::OpenURLParams blocked_params(
      GURL("https://blocked.example/"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/true);
  blocked_params.initiator_origin = initiator_origin;
  EXPECT_EQ(nullptr, delegate->OpenURLFromTab(parent_wc, blocked_params,
                                              base::NullCallback()));
  content::OpenURLParams new_tab_params(
      GURL("https://sibling.example/"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/true);
  new_tab_params.initiator_origin = initiator_origin;
  new_tab_params.user_gesture = true;
  EXPECT_NE(nullptr, delegate->OpenURLFromTab(parent_wc, new_tab_params,
                                              base::NullCallback()));
  EXPECT_EQ(3u, manager_.Query(kAgentA, "t1").size());

  // All headless tabs (both adopted and agent-created) are closed on unload.
  tabs::TabHandle keep_tab = AddNormalTab(GURL("https://keep.example/"));
  tabs::TabHandle adopt_tab = AddNormalTab(GURL("https://adopt.example/"));
  (void)keep_tab;
  write_tabs_.insert({kAgentA, "t1", adopt_tab});
  ASSERT_TRUE(manager_.AdoptFromTab(kAgentA, "t1", adopt_tab).has_value());
  EXPECT_EQ(1, will_adopt_count_);
  EXPECT_EQ(1, did_adopt_count_);
  ASSERT_EQ(1, tab_strip_model_.count());

  // Reaching the per-task cap (10) causes IsWebContentsCreationOverridden() to
  // reject creation up front.
  while (manager_.Query(kAgentA, "t1").size() < 10u) {
    ASSERT_TRUE(manager_.Create(kAgentA, "t1").has_value());
  }
  EXPECT_TRUE(delegate->IsWebContentsCreationOverridden(
      nullptr, nullptr, content::mojom::WindowContainerType::NORMAL, GURL(), "",
      GURL("https://over-cap.example/")));

  manager_.HandleAgentUnloaded(kAgentA);
  EXPECT_FALSE(manager_.HasHeadlessTabsForAgent(kAgentA));
  EXPECT_EQ(1, tab_strip_model_.count());
}

}  // namespace agents

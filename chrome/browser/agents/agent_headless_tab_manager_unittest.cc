// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_headless_tab_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/scoped_observation.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/favicon/favicon_url.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace agents {
namespace {

using ::base::test::ErrorIs;
using ::testing::_;
using ::testing::AtLeast;
using ::testing::HasSubstr;
using ::testing::SaveArg;
using ::testing::StrictMock;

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
      : manager_(&profile_,
                 base::BindRepeating(&AgentHeadlessTabManagerTest::IsActiveTask,
                                     base::Unretained(this))) {}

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

  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  base::flat_set<std::pair<extensions::ExtensionId, std::string>> active_tasks_;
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

}  // namespace agents

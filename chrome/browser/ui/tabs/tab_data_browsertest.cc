// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_data.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/favicon/favicon_utils.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_performance_tuning_manager.h"
#include "chrome/browser/ui/performance_controls/tab_resource_usage_tab_helper.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/collaboration_messaging_tab_data.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/thumbnails/thumbnail_image.h"
#include "chrome/browser/ui/thumbnails/thumbnail_tab_helper.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/data_sharing/public/features.h"
#include "components/javascript_dialogs/app_modal_dialog_controller.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/buildflags/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/gfx/image/image_skia.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "base/test/bind.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/common/chrome_features.h"
#include "components/prefs/pref_service.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

namespace tabs {

class TabDataObserverBrowserTest : public InProcessBrowserTest {
 public:
  TabDataObserverBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        data_sharing::features::kDataSharingFeature);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  void UpdateTitleForEntry(content::WebContents* contents,
                           const std::u16string& title) {
    content::NavigationEntry* entry =
        contents->GetController().GetLastCommittedEntry();
    ASSERT_NE(nullptr, entry);
    contents->UpdateTitleForEntry(entry, title);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest, DefaultTabData) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(0);
  auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
  const TabData& data = tab_data_observer->tab_data();

  EXPECT_FALSE(data.pinned);
  EXPECT_TRUE(data.should_display_favicon);
  EXPECT_EQ(data.network_state, tabs::TabNetworkState::kNone);
  EXPECT_FALSE(data.alert_state.has_value());
  EXPECT_EQ(data.visible_url, GURL(url::kAboutBlankURL));
  EXPECT_EQ(data.title, TabUIHelper::From(tab_interface)->GetTitle());
  EXPECT_FALSE(data.blocked);
  EXPECT_FALSE(data.should_hide_throbber);
  EXPECT_FALSE(data.should_show_discard_status);
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest, PinnedStateChange) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  TabStripModel* tab_strip_model = browser()->tab_strip_model();
  TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(0);
  auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
  const TabData& data = tab_data_observer->tab_data();
  EXPECT_FALSE(data.pinned);

  tab_strip_model->SetTabPinned(0, true);
  EXPECT_TRUE(data.pinned);

  tab_strip_model->SetTabPinned(0, false);
  EXPECT_FALSE(data.pinned);
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest, TitleChange) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  TabStripModel* tab_strip_model = browser()->tab_strip_model();
  content::WebContents* const web_contents =
      tab_strip_model->GetWebContentsAt(0);

  UpdateTitleForEntry(web_contents, u"First Tab");
  TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(0);
  auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
  const TabData& data = tab_data_observer->tab_data();
  EXPECT_EQ(data.title, u"First Tab");

  UpdateTitleForEntry(web_contents, u"First Tab Updated");
  EXPECT_EQ(data.title, u"First Tab Updated");
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest, BlockedState) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  TabStripModel* tab_strip_model = browser()->tab_strip_model();
  TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(0);
  // Initially not blocked
  auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
  const TabData& data = tab_data_observer->tab_data();
  EXPECT_FALSE(data.blocked);

  // Block the tab and verify
  tab_strip_model->SetTabBlocked(0, true);
  EXPECT_TRUE(data.blocked);
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest, FaviconAndIconFlags) {
  TabStripModel* tab_strip_model = browser()->tab_strip_model();
  {  // Initial favicon data matches default
    TabInterface* const tab_interface = tab_strip_model->GetTabAtIndex(0);
    ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
        browser(), GURL(url::kAboutBlankURL),
        ui::mojom::WindowOpenDisposition::kCurrentTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
    auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
    const TabData& data = tab_data_observer->tab_data();
    EXPECT_EQ(data.favicon, TabUIHelper::From(tab_interface)->GetFavicon());
    EXPECT_FALSE(data.should_themify_favicon);
    EXPECT_FALSE(data.is_monochrome_favicon);
    EXPECT_TRUE(data.should_display_favicon);
  }

  {  // Themeable by virtual URL only.
    ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
        browser(), GURL(url::kAboutBlankURL),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
    TabInterface* const tab_interface = tab_strip_model->GetTabAtIndex(1);
    content::WebContents* const wc_virtual = tab_interface->GetContents();
    auto* entry_virtual = wc_virtual->GetController().GetLastCommittedEntry();
    ASSERT_NE(nullptr, entry_virtual);
    const GURL themeable_virtual_url("chrome://feedback/");
    entry_virtual->SetVirtualURL(themeable_virtual_url);
    auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
    const TabData& virtual_data = tab_data_observer->tab_data();
    EXPECT_TRUE(virtual_data.should_themify_favicon);
  }

  {  // Themeable by actual URL only.
    ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
        browser(), GURL(url::kAboutBlankURL),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
    TabInterface* const tab_interface = tab_strip_model->GetTabAtIndex(2);
    content::WebContents* const wc_actual = tab_interface->GetContents();
    auto* entry_actual = wc_actual->GetController().GetLastCommittedEntry();
    ASSERT_NE(nullptr, entry_actual);
    const GURL themeable_url("chrome://new-tab-page/");
    entry_actual->SetURL(themeable_url);
    auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
    const TabData& actual_data = tab_data_observer->tab_data();
    EXPECT_TRUE(actual_data.should_themify_favicon);
  }
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest, Urls) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(0);
  content::WebContents* wc = tab_interface->GetContents();
  auto* entry = wc->GetController().GetLastCommittedEntry();
  ASSERT_NE(nullptr, entry);
  const GURL kUrl("http://example.com/");
  entry->SetURL(kUrl);
  auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
  const TabData& data = tab_data_observer->tab_data();
  EXPECT_EQ(data.visible_url, kUrl);
  EXPECT_TRUE(data.should_display_url);
  EXPECT_FALSE(data.should_render_loading_title);
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest,
                       DomainUrlHiddenForNtpAndTabSearch) {
  struct TestCase {
    GURL url;
    bool expected_domain_visible;
  };

  TestCase test_cases[] = {
      {GURL("https://example.com"), true},
      {GURL(chrome::kChromeUIVersionURL), true},
      {chrome::ChromeUINewTabURLAsGURL(), false},
      {chrome::ChromeUINewTabPageURLAsGURL(), false},
      {GURL(chrome::kChromeUITabSearchURL), false},
  };

  for (const auto& test_case : test_cases) {
    ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
        browser(), test_case.url, ui::mojom::WindowOpenDisposition::kCurrentTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
    TabInterface* const tab_interface =
        browser()->GetTabStripModel()->GetTabAtIndex(0);
    auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
    const TabData& data = tab_data_observer->tab_data();
    EXPECT_EQ(data.should_display_url, test_case.expected_domain_visible)
        << test_case.url;
  }
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest, UncomittedNavigationUrl) {
  // The /nocontent navigation won't commit so it reverts back to the initial
  // navigation.
  GURL uncommitted_url = embedded_test_server()->GetURL("c.test", "/nocontent");
  ASSERT_FALSE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), uncommitted_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_TAB));

  TabStripModel* tab_strip_model = browser()->tab_strip_model();
  content::WebContents* wc = tab_strip_model->GetWebContentsAt(1);
  auto* entry = wc->GetController().GetLastCommittedEntry();
  ASSERT_TRUE(entry->IsInitialEntry());
  TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(0);
  auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
  const TabData& data = tab_data_observer->tab_data();
  EXPECT_EQ(data.visible_url, GURL(url::kAboutBlankURL));
  EXPECT_TRUE(data.should_display_url);
  EXPECT_FALSE(data.should_render_loading_title);
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest, ShouldRenderLoadingTitle) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(0);
  content::WebContents* wc = tab_interface->GetContents();
  UpdateTitleForEntry(wc, u"");

  auto* entry = wc->GetController().GetLastCommittedEntry();
  ASSERT_NE(nullptr, entry);
  const GURL kUntrustedUrl("chrome-untrusted://test/");
  entry->SetURL(kUntrustedUrl);
  auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
  const TabData& data = tab_data_observer->tab_data();
  EXPECT_FALSE(data.should_render_loading_title);
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest, CrashedStatus) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(0);
  content::WebContents* wc = tab_interface->GetContents();
  auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
  const TabData& data = tab_data_observer->tab_data();
  EXPECT_FALSE(data.is_crashed);
  content::CrashTab(wc);
  EXPECT_TRUE(data.is_crashed);

  // The tab should not be crashed after navigating to another site.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  EXPECT_FALSE(data.is_crashed);
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest, NetworkState) {
  const GURL kUrl("http://example.com/");
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), kUrl, ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  tabs::TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(0);

  tabs::TabData data_loading = tabs::TabData::FromTabInterface(tab_interface);
  EXPECT_NE(data_loading.network_state, tabs::TabNetworkState::kNone);

  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  tabs::TabData data_committed = tabs::TabData::FromTabInterface(tab_interface);
  EXPECT_EQ(data_committed.network_state, tabs::TabNetworkState::kNone);
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest, AlertStateAudioPlaying) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(0);
  content::WebContents* wc = tab_interface->GetContents();
  base::ScopedClosureRunner scoped_closure_runner = wc->MarkAudible();
  auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
  const TabData& data = tab_data_observer->tab_data();
  EXPECT_TRUE(data.alert_state.has_value());
  EXPECT_EQ(data.alert_state.value(), tabs::TabAlert::kAudioPlaying);
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest, ShouldHideThrobber) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(1);
  TabUIHelper* const helper = TabUIHelper::From(tab_interface);
  ASSERT_NE(nullptr, helper);
  helper->SetCreatedBySessionRestore(true);
  auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
  const TabData& data = tab_data_observer->tab_data();
  EXPECT_TRUE(helper->ShouldHideThrobber());
  EXPECT_TRUE(data.should_hide_throbber);
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest, Thumbnail) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  tabs::TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(0);
  auto* thumbnail_tab_helper = ThumbnailTabHelper::From(tab_interface);
  ASSERT_NE(nullptr, thumbnail_tab_helper);

  // Initial data should reference the helper's thumbnail and have no data.
  tabs::TabData data_initial = tabs::TabData::FromTabInterface(tab_interface);
  EXPECT_EQ(data_initial.thumbnail.get(),
            thumbnail_tab_helper->thumbnail().get());
  EXPECT_FALSE(data_initial.thumbnail->has_data());

  base::RunLoop run_loop;
  std::unique_ptr<ThumbnailImage::Subscription> subscription =
      thumbnail_tab_helper->thumbnail()->Subscribe();
  subscription->SetUncompressedImageCallback(
      base::IgnoreArgs<gfx::ImageSkia>(run_loop.QuitClosure()));

  // Assign a dummy bitmap to trigger thumbnail image change.
  SkBitmap bitmap;
  bitmap.allocN32Pixels(10, 10);
  thumbnail_tab_helper->thumbnail()->AssignSkBitmap(bitmap, /*frame_id=*/0);
  run_loop.Run();

  // After assignment, thumbnail has data and FromTabInterface reflects it.
  EXPECT_TRUE(thumbnail_tab_helper->thumbnail()->has_data());
  tabs::TabData data_updated = tabs::TabData::FromTabInterface(tab_interface);
  EXPECT_TRUE(data_updated.thumbnail->has_data());
  EXPECT_EQ(data_updated.thumbnail.get(),
            thumbnail_tab_helper->thumbnail().get());
  EXPECT_EQ(data_initial, data_updated);
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest, TabLifecycleManagement) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  tabs::TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(0);

  tabs::TabData data_default = tabs::TabData::FromTabInterface(tab_interface);
  EXPECT_FALSE(data_default.is_tab_discarded);
  EXPECT_FALSE(data_default.should_show_discard_status);
  EXPECT_FALSE(data_default.discarded_memory_savings.has_value());
  EXPECT_TRUE(data_default.tab_resource_usage);
  TabResourceUsageTabHelper::From(tab_interface)
      ->SetMemoryUsage(base::ByteSize(1234));
  tabs::TabData data_usage = tabs::TabData::FromTabInterface(tab_interface);
  ASSERT_TRUE(data_usage.tab_resource_usage);
  EXPECT_EQ(data_usage.tab_resource_usage->memory_usage(),
            base::ByteSize(1234));
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest,
                       CollaborationMessagingTabDataInvalidatedOnTabClosure) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  TabStripModel* const tab_strip_model = browser()->tab_strip_model();

  tabs::TabData data1 =
      tabs::TabData::FromTabInterface(tab_strip_model->GetTabAtIndex(0));

  EXPECT_TRUE(data1.collaboration_messaging);

  {
    ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
        browser(), GURL(url::kAboutBlankURL),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

    ASSERT_EQ(2, tab_strip_model->count());

    tabs::TabData data2 =
        tabs::TabData::FromTabInterface(tab_strip_model->GetTabAtIndex(1));
    EXPECT_TRUE(data2.collaboration_messaging);

    // Before adding the message.
    EXPECT_FALSE(data2.collaboration_messaging->HasMessage());

    // Creating the message.
    tab_groups::PersistentMessage message;
    message.type = collaboration::messaging::PersistentNotificationType::CHIP;
    message.collaboration_event = tab_groups::CollaborationEvent::TAB_ADDED;
    message.attribution.triggering_user = data_sharing::GroupMember();
    message.attribution.triggering_user->given_name = "User";

    // After adding the message.
    data2.collaboration_messaging->set_mocked_avatar_for_testing(
        favicon::GetDefaultFavicon());
    data2.collaboration_messaging->SetMessage(message);
    EXPECT_TRUE(data2.collaboration_messaging->HasMessage());

    tab_strip_model->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
    ASSERT_EQ(1, tab_strip_model->count());

    EXPECT_FALSE(data2.collaboration_messaging);
  }

  EXPECT_TRUE(data1.collaboration_messaging);
}

IN_PROC_BROWSER_TEST_F(TabDataObserverBrowserTest,
                       AlertStateUpdatesAfterCancelledBeforeUnload) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("/title1.html"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  TabInterface* const tab_interface = tab_strip_model->GetTabAtIndex(0);
  content::WebContents* const wc = tab_interface->GetContents();

  ASSERT_TRUE(content::ExecJs(wc,
                              "window.onbeforeunload = e => {"
                              "  e.preventDefault();"
                              "  e.returnValue = '';"
                              "};"));
  content::PrepContentsForBeforeUnloadTest(wc);

  const auto get_tab_data = [&]() -> const tabs::TabData& {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->tab_strip_view()
        ->GetTabData(tab_interface->GetHandle());
  };
  auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
  scoped_refptr<MediaStreamCaptureIndicator> indicator =
      MediaCaptureDevicesDispatcher::GetInstance()
          ->GetMediaStreamCaptureIndicator();
  blink::mojom::StreamDevices devices;
  devices.video_device = blink::MediaStreamDevice(
      blink::mojom::MediaStreamType::GUM_TAB_VIDEO_CAPTURE, "fake_media_device",
      "fake_media_device");
  std::unique_ptr<content::MediaStreamUI> video_stream_ui =
      indicator->RegisterMediaStream(wc, devices);
  video_stream_ui->OnStarted(base::RepeatingClosure(),
                             content::MediaStreamUI::SourceCallback(),
                             /*label=*/std::string(), /*screen_capture_ids=*/{},
                             content::MediaStreamUI::StateChangeCallback());
  EXPECT_EQ(tab_data_observer->tab_data().alert_state,
            tabs::TabAlert::kTabCapturing);
  EXPECT_EQ(get_tab_data().alert_state, tabs::TabAlert::kTabCapturing);

  // Attempt to close the tab and cancel the beforeunload confirmation dialog.
  tab_strip_model->CloseWebContentsAt(0, TabCloseTypes::CLOSE_USER_GESTURE);
  javascript_dialogs::AppModalDialogController* dialog =
      ui_test_utils::WaitForAppModalDialog();
  ASSERT_NE(dialog, nullptr);
  ASSERT_TRUE(dialog->is_before_unload_dialog());
  dialog->view()->CancelAppModalDialog();

  // Stopping tab capture after cancelling beforeunload should clear the alert
  // state in both TabDataObserver and the Tab view.
  video_stream_ui.reset();
  EXPECT_EQ(tab_data_observer->tab_data().alert_state, std::nullopt);
  EXPECT_EQ(get_tab_data().alert_state, std::nullopt);

  ASSERT_TRUE(content::ExecJs(wc, "window.onbeforeunload = null;"));
}

class TabDataObserverDiscardBrowserTest
    : public InProcessBrowserTest,
      public ::testing::WithParamInterface<bool> {
 public:
  TabDataObserverDiscardBrowserTest() {
    std::vector<base::test::FeatureRef> enabled_features{
        data_sharing::features::kDataSharingFeature};
    std::vector<base::test::FeatureRef> disabled_features;
    if (GetParam()) {
      enabled_features.push_back(features::kWebContentsDiscard);
    } else {
      disabled_features.push_back(features::kWebContentsDiscard);
    }
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(WebContentsDiscard,
                         TabDataObserverDiscardBrowserTest,
                         ::testing::Bool());

IN_PROC_BROWSER_TEST_P(TabDataObserverDiscardBrowserTest,
                       ThumbnailRefreshesOnTabDiscard) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("example.com", "/title1.html"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  tabs::TabInterface* const tab_interface =
      browser()->GetTabStripModel()->GetTabAtIndex(0);
  auto tab_data_observer = std::make_unique<TabDataObserver>(tab_interface);
  scoped_refptr<ThumbnailImage> original_thumbnail =
      tab_data_observer->tab_data().thumbnail;

  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  auto* user_performance_tuning_manager = performance_manager::user_tuning::
      UserPerformanceTuningManager::GetInstance();
  user_performance_tuning_manager->DiscardPageForTesting(
      tab_interface->GetContents());
  // When WebContentsDiscard is disabled, the thumbnail should be updated after
  // discard because the original ThumbnailTabHelper is destroyed and a new one
  // is created.
  EXPECT_EQ(original_thumbnail == tab_data_observer->tab_data().thumbnail,
            base::FeatureList::IsEnabled(features::kWebContentsDiscard));
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
class TabDataObserverAgentActivityBrowserTest
    : public InProcessBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  TabDataObserverAgentActivityBrowserTest() {
    if (GetParam()) {
      scoped_feature_list_.InitWithFeatures({features::kAgents},
                                            {tabs::kTabStripUnification});
    } else {
      scoped_feature_list_.InitAndDisableFeature(features::kAgents);
    }
  }

  agents::AgentService* SetUpAgentWithConversation(
      const std::string& extension_id,
      const std::string& conversation_id) {
    agents::AgentService* service =
        agents::AgentServiceFactory::GetForProfile(browser()->GetProfile());
    if (!service) {
      return nullptr;
    }
    agents::Agent agent(extension_id);
    agents::Agent::Conversation conversation;
    conversation.id = conversation_id;
    agent.conversations.push_back(std::move(conversation));
    service->SetAgentsForTesting({std::move(agent)});
    return service;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         TabDataObserverAgentActivityBrowserTest,
                         testing::Bool());

IN_PROC_BROWSER_TEST_P(TabDataObserverAgentActivityBrowserTest,
                       MapsAndDeduplicatesAgentTabActivityStates) {
  using TabState = agents::Agent::Conversation::Task::TabState;

  tabs::TabInterface* const tab =
      browser()->GetTabStripModel()->GetTabAtIndex(0);
  ASSERT_NE(nullptr, tab);
  TabDataObserver observer(tab);
  EXPECT_EQ(observer.tab_data().agent_activity_state,
            AgentActivityState::kNone);

  constexpr char kExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  agents::AgentService* service =
      SetUpAgentWithConversation(kExtensionId, "c1");
  if (!GetParam()) {
    EXPECT_EQ(service, nullptr);
    EXPECT_EQ(TabData::FromTabInterface(tab).agent_activity_state,
              AgentActivityState::kNone);
    return;
  }
  ASSERT_NE(nullptr, service);

  // Verify TabData::operator== detects agent_activity_state differences.
  TabData idle_data = observer.tab_data();
  TabData working_data = idle_data;
  working_data.agent_activity_state = AgentActivityState::kWorking;
  EXPECT_NE(idle_data, working_data);

  using ObservedUpdate = std::pair<AgentActivityState, std::optional<TabAlert>>;
  std::vector<ObservedUpdate> observed_updates;
  base::CallbackListSubscription sub = observer.RegisterTabDataChangedCallback(
      base::BindLambdaForTesting([&](TabChangeType, const TabData& data) {
        observed_updates.emplace_back(data.agent_activity_state,
                                      data.alert_state);
      }));

  const tabs::TabHandle tab_handle = tab->GetHandle();
  agents::Agent::Conversation::Task task;
  task.title = u"Task";
  task.permissions.allowed_write_tabs = {tab_handle};
  ASSERT_TRUE(service->StartTask(kExtensionId, "c1", std::move(task)));
  EXPECT_EQ(observer.tab_data().agent_activity_state,
            AgentActivityState::kWorking);
  EXPECT_EQ(observer.tab_data().alert_state, TabAlert::kAgentWorking);
  EXPECT_EQ(TabData::FromTabInterface(tab).agent_activity_state,
            AgentActivityState::kWorking);

  ASSERT_TRUE(service->SetTabStates(kExtensionId, "c1",
                                    {{tab_handle, TabState::kReading}}));
  EXPECT_EQ(observer.tab_data().agent_activity_state,
            AgentActivityState::kViewing);

  // SetTabStates(kPaused) while user-paused must not emit a duplicate
  // notification; ResumeTabActuation transitions kPausedByUser ->
  // kPausedByAgent, keeping AgentActivityState::kPaused while updating
  // alert_state from kAgentNeedsAttention to kAgentWorking.
  ASSERT_TRUE(service->SetTabStates(kExtensionId, "c1",
                                    {{tab_handle, TabState::kWorking}}));
  EXPECT_EQ(observer.tab_data().agent_activity_state,
            AgentActivityState::kWorking);
  ASSERT_TRUE(service->PauseTabActuation(tab_handle));
  EXPECT_EQ(observer.tab_data().agent_activity_state,
            AgentActivityState::kPaused);
  EXPECT_EQ(observer.tab_data().alert_state, TabAlert::kAgentNeedsAttention);
  ASSERT_TRUE(service->SetTabStates(kExtensionId, "c1",
                                    {{tab_handle, TabState::kPaused}}));
  ASSERT_TRUE(service->ResumeTabActuation(tab_handle));
  EXPECT_EQ(observer.tab_data().agent_activity_state,
            AgentActivityState::kPaused);
  EXPECT_EQ(observer.tab_data().alert_state, TabAlert::kAgentWorking);

  ASSERT_TRUE(service->SetTabStates(kExtensionId, "c1",
                                    {{tab_handle, TabState::kWorking}}));
  EXPECT_EQ(observer.tab_data().agent_activity_state,
            AgentActivityState::kWorking);

  ASSERT_TRUE(service->StopTask(kExtensionId, "c1"));
  EXPECT_EQ(observer.tab_data().agent_activity_state,
            AgentActivityState::kNone);
  EXPECT_EQ(observer.tab_data().alert_state, std::nullopt);
  EXPECT_EQ(TabData::FromTabInterface(tab).agent_activity_state,
            AgentActivityState::kNone);

  EXPECT_EQ(observed_updates,
            (std::vector<ObservedUpdate>{
                {AgentActivityState::kWorking, TabAlert::kAgentWorking},
                {AgentActivityState::kViewing, TabAlert::kAgentWorking},
                {AgentActivityState::kWorking, TabAlert::kAgentWorking},
                {AgentActivityState::kPaused, TabAlert::kAgentNeedsAttention},
                {AgentActivityState::kPaused, TabAlert::kAgentWorking},
                {AgentActivityState::kWorking, TabAlert::kAgentWorking},
                {AgentActivityState::kNone, std::nullopt},
            }));

  // Switching kAgentsTabIndicatorStyle pref updates TabData style while
  // keeping TabData::alert_state unfiltered for accessibility, hover cards,
  // and tooltips; GetAlertStateForIndicator() filters out TabAlert::kAgent*
  // for non-right styles and falls back to lower-priority active alerts.
  agents::Agent::Conversation::Task style_task;
  style_task.title = u"Style Task";
  style_task.permissions.allowed_write_tabs = {tab_handle};
  ASSERT_TRUE(service->StartTask(kExtensionId, "c1", std::move(style_task)));
  EXPECT_EQ(observer.tab_data().agent_indicator_state,
            AgentIndicatorState::kWorking);
  EXPECT_EQ(observer.tab_data().agent_tab_indicator_style,
            AgentTabIndicatorStyle::kRightOfTab);
  EXPECT_EQ(observer.tab_data().alert_state, TabAlert::kAgentWorking);
  EXPECT_EQ(observer.tab_data().GetAlertStateForIndicator(),
            TabAlert::kAgentWorking);

  browser()->GetProfile()->GetPrefs()->SetInteger(
      agents::prefs::kAgentsTabIndicatorStyle,
      static_cast<int>(agents::prefs::TabIndicatorStyle::kLeftOfFavicon));
  EXPECT_EQ(observer.tab_data().agent_tab_indicator_style,
            AgentTabIndicatorStyle::kLeftOfFavicon);
  EXPECT_EQ(observer.tab_data().agent_indicator_state,
            AgentIndicatorState::kWorking);
  EXPECT_EQ(observer.tab_data().alert_state, TabAlert::kAgentWorking);
  EXPECT_EQ(observer.tab_data().GetAlertStateForIndicator(), std::nullopt);

  // A lower-priority alert (kPipPlaying) starting underneath kAgentWorking
  // updates TabDataObserver and surfaces in GetAlertStateForIndicator() while
  // alert_state remains kAgentWorking.
  TabAlertController* const alert_controller = TabAlertController::From(tab);
  ASSERT_NE(nullptr, alert_controller);
  alert_controller->MediaPictureInPictureChanged(true);
  EXPECT_EQ(observer.tab_data().alert_state, TabAlert::kAgentWorking);
  EXPECT_EQ(observer.tab_data().GetAlertStateForIndicator(),
            TabAlert::kPipPlaying);

  browser()->GetProfile()->GetPrefs()->SetInteger(
      agents::prefs::kAgentsTabIndicatorStyle,
      static_cast<int>(agents::prefs::TabIndicatorStyle::kAroundFavicon));
  EXPECT_EQ(observer.tab_data().agent_tab_indicator_style,
            AgentTabIndicatorStyle::kAroundFavicon);
  EXPECT_EQ(observer.tab_data().alert_state, TabAlert::kAgentWorking);
  EXPECT_EQ(observer.tab_data().GetAlertStateForIndicator(),
            TabAlert::kPipPlaying);

  // Under classic horizontal tabs (kTabStripUnification disabled and
  // kVerticalTabsEnabled false), kAroundTab falls back to kRightOfTab so
  // classic Tab keeps rendering the right-side agent badge. Enabling vertical
  // tabs immediately activates kAroundTab and surfaces kPipPlaying instead.
  browser()->GetProfile()->GetPrefs()->SetInteger(
      agents::prefs::kAgentsTabIndicatorStyle,
      static_cast<int>(agents::prefs::TabIndicatorStyle::kAroundTab));
  EXPECT_EQ(observer.tab_data().agent_tab_indicator_style,
            AgentTabIndicatorStyle::kRightOfTab);
  EXPECT_EQ(observer.tab_data().alert_state, TabAlert::kAgentWorking);
  EXPECT_EQ(observer.tab_data().GetAlertStateForIndicator(),
            TabAlert::kAgentWorking);

  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kVerticalTabsEnabled,
                                                  true);
  EXPECT_EQ(observer.tab_data().agent_tab_indicator_style,
            AgentTabIndicatorStyle::kAroundTab);
  EXPECT_EQ(observer.tab_data().alert_state, TabAlert::kAgentWorking);
  EXPECT_EQ(observer.tab_data().GetAlertStateForIndicator(),
            TabAlert::kPipPlaying);

  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kVerticalTabsEnabled,
                                                  false);
  EXPECT_EQ(observer.tab_data().agent_tab_indicator_style,
            AgentTabIndicatorStyle::kRightOfTab);
  EXPECT_EQ(observer.tab_data().GetAlertStateForIndicator(),
            TabAlert::kAgentWorking);

  browser()->GetProfile()->GetPrefs()->SetInteger(
      agents::prefs::kAgentsTabIndicatorStyle,
      static_cast<int>(agents::prefs::TabIndicatorStyle::kRightOfTab));
  EXPECT_EQ(observer.tab_data().agent_tab_indicator_style,
            AgentTabIndicatorStyle::kRightOfTab);
  EXPECT_EQ(observer.tab_data().alert_state, TabAlert::kAgentWorking);
  EXPECT_EQ(observer.tab_data().GetAlertStateForIndicator(),
            TabAlert::kAgentWorking);

  alert_controller->MediaPictureInPictureChanged(false);
  EXPECT_EQ(observer.tab_data().non_agent_alert_state, std::nullopt);
  ASSERT_TRUE(service->StopTask(kExtensionId, "c1"));

  // Closing a tab with an active task cleanly detaches the agent subscription
  // and pref observer when TabDataObserver outlives detachment.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  tabs::TabInterface* const closing_tab =
      browser()->GetTabStripModel()->GetTabAtIndex(1);
  ASSERT_NE(nullptr, closing_tab);
  TabDataObserver closing_observer(closing_tab);
  agents::Agent::Conversation::Task closing_task;
  closing_task.title = u"Task";
  closing_task.permissions.allowed_write_tabs = {closing_tab->GetHandle()};
  ASSERT_TRUE(service->StartTask(kExtensionId, "c1", std::move(closing_task)));
  EXPECT_EQ(closing_observer.tab_data().agent_activity_state,
            AgentActivityState::kWorking);

  browser()->GetTabStripModel()->CloseWebContentsAt(1,
                                                    TabCloseTypes::CLOSE_NONE);
  browser()->GetProfile()->GetPrefs()->SetInteger(
      agents::prefs::kAgentsTabIndicatorStyle,
      static_cast<int>(agents::prefs::TabIndicatorStyle::kLeftOfFavicon));
  ASSERT_TRUE(service->StopTask(kExtensionId, "c1"));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

}  // namespace tabs

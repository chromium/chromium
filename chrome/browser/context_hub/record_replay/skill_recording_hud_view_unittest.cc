// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/record_replay/skill_recording_hud_view.h"

#include <limits>
#include <memory>
#include <utility>

#include "base/callback_list.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/context_hub/record_replay/skill_recording_hud.h"
#include "chrome/browser/context_hub/record_replay/skill_recording_service.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"
#include "chrome/browser/speech/fake_speech_recognition_service.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_manager_service.h"
#include "chrome/browser/ui/browser_manager_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/non_client_view.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"  // nogncheck
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/speech/cros_speech_recognition_service_factory.h"  // nogncheck
#include "components/soda/mock_soda_installer.h"  // nogncheck
#else
#include "chrome/browser/speech/speech_recognition_service_factory.h"
#endif

namespace context_hub {
namespace {

using ::base::test::TestFuture;
using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;

void DisableSpeechRecognitionForTest(TestingProfile& profile) {
#if BUILDFLAG(IS_CHROMEOS)
  CrosSpeechRecognitionServiceFactory::GetInstanceForTest()->SetTestingFactory(
      &profile, ProfileKeyedServiceFactory::TestingFactory());
#else
  SpeechRecognitionServiceFactory::GetInstanceForTest()->SetTestingFactory(
      &profile, ProfileKeyedServiceFactory::TestingFactory());
#endif
}

speech::FakeSpeechRecognitionService* EnableFakeSpeechRecognitionForTest(
    TestingProfile& profile) {
  ProfileKeyedServiceFactory* factory =
#if BUILDFLAG(IS_CHROMEOS)
      CrosSpeechRecognitionServiceFactory::GetInstanceForTest();
#else
      SpeechRecognitionServiceFactory::GetInstanceForTest();
#endif
  return factory
      ->SetTestingSubclassFactoryAndUse<speech::FakeSpeechRecognitionService>(
          &profile, base::BindOnce([](content::BrowserContext*) {
            return std::make_unique<speech::FakeSpeechRecognitionService>();
          }));
}

class TestBrowserElementsViews : public BrowserElementsViews {
 public:
  // `browser` must be non-null and must outlive this
  // `TestBrowserElementsViews`.
  TestBrowserElementsViews(BrowserWindowInterface* browser,
                           ui::ElementContext context)
      : BrowserElementsViews(CHECK_DEREF(browser)), context_(context) {}
  TestBrowserElementsViews(const TestBrowserElementsViews&) = delete;
  TestBrowserElementsViews& operator=(const TestBrowserElementsViews&) = delete;
  ~TestBrowserElementsViews() override = default;

  // BrowserElementsViews:
  ui::ElementContext GetContext() override { return context_; }

 private:
  bool IsInitialized() const override { return true; }

  ui::ElementContext context_;
};

class TestHudBrowserInstance {
 public:
  // `profile` must be non-null and must outlive this `TestHudBrowserInstance`.
  // `widget` may be `nullptr`; if non-null, its `ui::ElementContext` is
  // registered for `BrowserElementsViews` lookup.
  TestHudBrowserInstance(Profile* profile,
                         BrowserWindowInterface::Type type,
                         views::Widget* widget)
      : profile_(CHECK_DEREF(profile)),
        tab_strip_model_(&tab_strip_model_delegate_, profile) {
    ON_CALL(mock_bwi_, GetProfile()).WillByDefault(Return(&profile_.get()));
    ON_CALL(mock_bwi_, GetType()).WillByDefault(Return(type));
    ON_CALL(mock_bwi_, GetTabStripModel())
        .WillByDefault(Return(&tab_strip_model_));
    ON_CALL(mock_bwi_, GetWindow()).WillByDefault(Return(&mock_base_window_));
    ON_CALL(std::as_const(mock_bwi_), GetWindow())
        .WillByDefault(Return(&mock_base_window_));
    ON_CALL(mock_bwi_, RegisterDidBecomeActive(_))
        .WillByDefault(
            [this](BrowserWindowInterface::DidBecomeActiveCallback cb) {
              return active_callbacks_.Add(std::move(cb));
            });
    ON_CALL(mock_bwi_, RegisterBrowserDidClose(_))
        .WillByDefault(
            [this](BrowserWindowInterface::BrowserDidCloseCallback cb) {
              return close_callbacks_.Add(std::move(cb));
            });

    if (widget) {
      browser_elements_ = std::make_unique<TestBrowserElementsViews>(
          &mock_bwi_, views::ElementTrackerViews::GetContextForWidget(widget));
    }

    BrowserManagerServiceFactory::GetForProfile(&profile_.get())
        ->AddBrowserForTesting(&mock_bwi_);
  }
  TestHudBrowserInstance(const TestHudBrowserInstance&) = delete;
  TestHudBrowserInstance& operator=(const TestHudBrowserInstance&) = delete;
  ~TestHudBrowserInstance() {
    browser_elements_.reset();
    tab_strip_model_.CloseAllTabs();
    close_callbacks_.Notify(&mock_bwi_);
  }

  void Activate() { active_callbacks_.Notify(&mock_bwi_); }
  MockBrowserWindowInterface& mock_bwi() { return mock_bwi_; }

 private:
  const raw_ref<Profile> profile_;
  TestTabStripModelDelegate tab_strip_model_delegate_;
  TabStripModel tab_strip_model_;
  NiceMock<ui::MockBaseWindow> mock_base_window_;
  NiceMock<MockBrowserWindowInterface> mock_bwi_;
  std::unique_ptr<TestBrowserElementsViews> browser_elements_;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)> active_callbacks_;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)> close_callbacks_;
};

views::View* AddMultiContentsAnchor(views::Widget* widget) {
  views::View* multi_contents =
      widget->GetContentsView()->AddChildView(std::make_unique<views::View>());
  multi_contents->SetProperty(views::kElementIdentifierKey,
                              kMultiContentsViewElementId);
  multi_contents->SetBounds(0, 80, widget->GetWindowBoundsInScreen().width(),
                            widget->GetWindowBoundsInScreen().height() - 80);
  return multi_contents;
}

class RecordingStoppedObserver : public SkillRecordingService::Observer {
 public:
  explicit RecordingStoppedObserver(SkillRecordingService* service) {
    observation_.Observe(service);
  }
  ~RecordingStoppedObserver() override = default;

  void OnRecordingStopped(const RecordingArtifacts& artifacts) override {
    ++stopped_count_;
  }

  int stopped_count() const { return stopped_count_; }

 private:
  base::ScopedObservation<SkillRecordingService,
                          SkillRecordingService::Observer>
      observation_{this};
  int stopped_count_ = 0;
};

#if BUILDFLAG(IS_CHROMEOS)
struct ScopedSpeechFeatureForTest {
  base::test::ScopedFeatureList scoped_feature_list{
      ash::features::kOnDeviceSpeechRecognition};
};
#endif

class SkillRecordingHudViewTest :
#if BUILDFLAG(IS_CHROMEOS)
    private ScopedSpeechFeatureForTest,
#endif
    public ChromeViewsTestBase {
};

TEST_F(SkillRecordingHudViewTest,
       CreatesFloatingPillAnchoredTopCenterAndInvokesDoneCallback) {
  std::unique_ptr<views::Widget> parent_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW);
  parent_widget->SetBounds(gfx::Rect(20, 20, 500, 400));
  parent_widget->Show();

  views::View* anchor_view = parent_widget->GetContentsView();
  TestFuture<void> done_future;
  std::unique_ptr<SkillRecordingHud> hud =
      SkillRecordingHud::Create(anchor_view, done_future.GetRepeatingCallback());
  ASSERT_TRUE(hud);
  hud->Show();
  views::Widget* hud_widget = hud->widget_for_testing();
  ASSERT_TRUE(hud_widget);
  EXPECT_TRUE(hud_widget->IsVisible());
  EXPECT_FALSE(hud_widget->CanActivate());
  EXPECT_EQ(hud->anchor_view(), anchor_view);

  SkillRecordingHudView* hud_view = hud->view_for_testing();
  ASSERT_TRUE(hud_view);
  ASSERT_TRUE(hud_view->done_button_for_testing());
  ASSERT_TRUE(hud_view->mic_button_for_testing());
  ASSERT_TRUE(hud_view->waveform_for_testing());
  EXPECT_EQ(hud_view->done_button_for_testing()->GetPreferredSize(),
            gfx::Size(52, 36));
  EXPECT_EQ(hud_view->mic_button_for_testing()->GetPreferredSize(),
            gfx::Size(24, 24));

  auto* frame_view = views::AsViewClass<views::BubbleFrameView>(
      hud_widget->non_client_view()->frame_view());
  ASSERT_TRUE(frame_view);
  ASSERT_TRUE(frame_view->bubble_border());
  EXPECT_EQ(frame_view->bubble_border()->rounded_corners(),
            gfx::RoundedCornersF(24.0f));

  // Verify the floating pill is anchored at top-center and tracks resizes.
  EXPECT_NEAR(hud_widget->GetWindowBoundsInScreen().CenterPoint().x(),
              anchor_view->GetBoundsInScreen().CenterPoint().x(), 1);
  EXPECT_LT(hud_widget->GetWindowBoundsInScreen().CenterPoint().y(),
            anchor_view->GetBoundsInScreen().CenterPoint().y());

  parent_widget->SetBounds(gfx::Rect(20, 20, 600, 450));
  EXPECT_NEAR(hud_widget->GetWindowBoundsInScreen().CenterPoint().x(),
              anchor_view->GetBoundsInScreen().CenterPoint().x(), 1);

  // Moving the parent window partially off the right edge of the display clamps
  // the visible HUD pill within the display work area.
  const gfx::Rect work_area =
      display::Screen::Get()
          ->GetDisplayMatching(parent_widget->GetWindowBoundsInScreen())
          .work_area();
  parent_widget->SetBounds(
      gfx::Rect(work_area.right() - 300, work_area.y() + 50, 700, 500));
  EXPECT_LE(hud_view->GetBoundsInScreen().right(), work_area.right());

  views::test::ButtonTestApi(hud_view->done_button_for_testing())
      .NotifyDefaultMouseClick();
  EXPECT_TRUE(done_future.IsReady());
}

TEST_F(SkillRecordingHudViewTest, UnclampedVerticalPositionOverlapsTopBy36Px) {
  std::unique_ptr<views::Widget> parent_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW);
  parent_widget->SetBounds(gfx::Rect(20, 20, 600, 500));
  views::View* viewport =
      parent_widget->GetContentsView()->AddChildView(std::make_unique<views::View>());
  viewport->SetBounds(0, 120, 600, 380);
  parent_widget->Show();

  TestFuture<void> done_future;
  std::unique_ptr<SkillRecordingHud> hud =
      SkillRecordingHud::Create(viewport, done_future.GetRepeatingCallback());
  ASSERT_TRUE(hud);
  hud->Show();
  views::Widget* hud_widget = hud->widget_for_testing();
  ASSERT_TRUE(hud_widget);
  auto* frame_view = views::AsViewClass<views::BubbleFrameView>(
      hud_widget->non_client_view()->frame_view());
  ASSERT_TRUE(frame_view);

  // The visible pill top (widget y + frame top inset) sits 36px above the
  // viewport top edge when unclamped.
  const int visible_pill_top =
      hud_widget->GetWindowBoundsInScreen().y() + frame_view->GetInsets().top();
  EXPECT_EQ(visible_pill_top, viewport->GetBoundsInScreen().y() - 36);
}

TEST_F(SkillRecordingHudViewTest, GetAnchorViewForBrowserFallbackOrder) {
  TestingProfile profile;
  std::unique_ptr<views::Widget> window =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW);
  window->SetBounds(gfx::Rect(20, 20, 500, 400));
  window->Show();

  TestHudBrowserInstance browser(&profile,
                                 BrowserWindowInterface::Type::TYPE_NORMAL,
                                 window.get());
  EXPECT_EQ(SkillRecordingHud::GetAnchorViewForBrowser(&browser.mock_bwi()),
            nullptr);

  views::View* browser_view =
      window->GetContentsView()->AddChildView(std::make_unique<views::View>());
  browser_view->SetProperty(views::kElementIdentifierKey,
                            kBrowserViewElementId);
  EXPECT_EQ(SkillRecordingHud::GetAnchorViewForBrowser(&browser.mock_bwi()),
            browser_view);

  views::View* contents_container =
      window->GetContentsView()->AddChildView(std::make_unique<views::View>());
  contents_container->SetProperty(views::kElementIdentifierKey,
                                  kContentsContainerViewElementId);
  EXPECT_EQ(SkillRecordingHud::GetAnchorViewForBrowser(&browser.mock_bwi()),
            contents_container);

  views::View* multi_contents = AddMultiContentsAnchor(window.get());
  EXPECT_EQ(SkillRecordingHud::GetAnchorViewForBrowser(&browser.mock_bwi()),
            multi_contents);
}

TEST_F(SkillRecordingHudViewTest, UpdatesVoiceWaveformAndMicToggleButton) {
#if BUILDFLAG(IS_CHROMEOS)
  speech::MockSodaInstaller soda_installer;
#endif
  TestingProfile profile;
  EnableFakeSpeechRecognitionForTest(profile);
  std::unique_ptr<views::Widget> parent_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW);
  parent_widget->SetBounds(gfx::Rect(20, 20, 500, 400));
  AddMultiContentsAnchor(parent_widget.get());
  parent_widget->Show();

  TestHudBrowserInstance browser(&profile,
                                 BrowserWindowInterface::Type::TYPE_NORMAL,
                                 parent_widget.get());
  browser.Activate();

  SkillRecordingService service(&profile, /*model_executor=*/nullptr);
  service.StartRecording();
  EXPECT_TRUE(service.is_audio_available());
  ASSERT_NE(service.hud_for_testing(), nullptr);

  SkillRecordingHudView* hud_view =
      service.hud_for_testing()->view_for_testing();
  ASSERT_TRUE(hud_view);
  ASSERT_TRUE(hud_view->mic_button_for_testing());
  EXPECT_FALSE(hud_view->is_waving_for_testing());
  EXPECT_FLOAT_EQ(hud_view->audio_level_for_testing(), 0.0f);

  // `NaN` and non-finite audio levels are sanitized to `0.0f`.
  service.OnAudioLevelChangedForTesting(
      std::numeric_limits<float>::quiet_NaN());
  EXPECT_FLOAT_EQ(hud_view->audio_level_for_testing(), 0.0f);
  EXPECT_FALSE(hud_view->is_waving_for_testing());

  // Muting while silent (`!is_waving_`) still updates the mic state cleanly and
  // unmuting restores it.
  views::test::ButtonTestApi(hud_view->mic_button_for_testing())
      .NotifyDefaultMouseClick();
  EXPECT_TRUE(service.is_muted());
  EXPECT_EQ(hud_view->mic_button_for_testing()->GetTooltipText(),
            u"Unmute microphone");
  views::test::ButtonTestApi(hud_view->mic_button_for_testing())
      .NotifyDefaultMouseClick();
  EXPECT_FALSE(service.is_muted());
  EXPECT_EQ(hud_view->mic_button_for_testing()->GetTooltipText(),
            u"Mute microphone");

  // Audio level activates the symmetrical waveform and decays after silence
  // (even if callbacks stop arriving without a trailing `0.0f`).
  service.OnAudioLevelChangedForTesting(0.6f);
  EXPECT_FLOAT_EQ(hud_view->audio_level_for_testing(), 0.6f);
  EXPECT_TRUE(hud_view->is_waving_for_testing());

  task_environment()->FastForwardBy(base::Milliseconds(1200));
  EXPECT_FALSE(hud_view->is_waving_for_testing());

  // Clicking the mic button toggles mute directly and stops waving, and
  // clicking again unmutes so audio resumes waving.
  service.OnAudioLevelChangedForTesting(0.7f);
  EXPECT_TRUE(hud_view->is_waving_for_testing());
  EXPECT_TRUE(hud_view->mic_button_for_testing()->GetEnabled());
  EXPECT_EQ(hud_view->mic_button_for_testing()->GetTooltipText(),
            u"Mute microphone");
  views::test::ButtonTestApi(hud_view->mic_button_for_testing())
      .NotifyDefaultMouseClick();
  EXPECT_TRUE(service.is_muted());
  EXPECT_FALSE(hud_view->is_waving_for_testing());
  EXPECT_EQ(hud_view->mic_button_for_testing()->GetTooltipText(),
            u"Unmute microphone");

  views::test::ButtonTestApi(hud_view->mic_button_for_testing())
      .NotifyDefaultMouseClick();
  EXPECT_FALSE(service.is_muted());
  EXPECT_EQ(hud_view->mic_button_for_testing()->GetTooltipText(),
            u"Mute microphone");
  service.OnAudioLevelChangedForTesting(0.5f);
  EXPECT_TRUE(hud_view->is_waving_for_testing());

  // Mid-session async audio capture failure disables `mic_button_` with the
  // unavailable label.
  service.OnAudioCaptureStoppedForTesting();
  EXPECT_FALSE(service.is_audio_available());
  EXPECT_FALSE(hud_view->mic_button_for_testing()->GetEnabled());
  EXPECT_EQ(hud_view->mic_button_for_testing()->GetTooltipText(),
            u"Microphone unavailable");

  {
    views::test::WidgetDestroyedWaiter destroyed_waiter(
        service.hud_for_testing()->widget_for_testing());
    service.StopRecording();
    destroyed_waiter.Wait();
  }
  EXPECT_EQ(service.hud_for_testing(), nullptr);

  // When speech recognition is unavailable at start, the mic button is
  // disabled.
  DisableSpeechRecognitionForTest(profile);
  service.StartRecording();
  EXPECT_FALSE(service.is_audio_available());
  ASSERT_NE(service.hud_for_testing(), nullptr);
  SkillRecordingHudView* unavailable_hud_view =
      service.hud_for_testing()->view_for_testing();
  ASSERT_TRUE(unavailable_hud_view);
  ASSERT_TRUE(unavailable_hud_view->mic_button_for_testing());
  EXPECT_FALSE(unavailable_hud_view->mic_button_for_testing()->GetEnabled());
  EXPECT_EQ(unavailable_hud_view->mic_button_for_testing()->GetTooltipText(),
            u"Microphone unavailable");
  {
    views::test::WidgetDestroyedWaiter destroyed_waiter(
        service.hud_for_testing()->widget_for_testing());
    service.StopRecording();
    destroyed_waiter.Wait();
  }
}

TEST_F(SkillRecordingHudViewTest,
       ScopesHudToSameProfileNormalBrowsersAndStopsOnDoneOrClose) {
  TestingProfile profile;
  TestingProfile other_profile;
  DisableSpeechRecognitionForTest(profile);
  DisableSpeechRecognitionForTest(other_profile);

  std::unique_ptr<views::Widget> window_1 =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW);
  window_1->SetBounds(gfx::Rect(50, 50, 800, 600));
  views::View* multi_contents_1 = AddMultiContentsAnchor(window_1.get());
  window_1->Show();

  std::unique_ptr<views::Widget> window_2 =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW);
  window_2->SetBounds(gfx::Rect(200, 80, 800, 600));
  views::View* multi_contents_2 = AddMultiContentsAnchor(window_2.get());
  window_2->Show();

  std::unique_ptr<views::Widget> popup_window =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW);
  popup_window->SetBounds(gfx::Rect(300, 120, 400, 300));
  AddMultiContentsAnchor(popup_window.get());
  popup_window->Show();

  std::unique_ptr<views::Widget> other_profile_window =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW);
  other_profile_window->SetBounds(gfx::Rect(400, 140, 800, 600));
  AddMultiContentsAnchor(other_profile_window.get());
  other_profile_window->Show();

  auto browser_1 = std::make_unique<TestHudBrowserInstance>(
      &profile, BrowserWindowInterface::Type::TYPE_NORMAL, window_1.get());
  browser_1->Activate();

  auto browser_2 = std::make_unique<TestHudBrowserInstance>(
      &profile, BrowserWindowInterface::Type::TYPE_NORMAL, window_2.get());

  auto popup_browser = std::make_unique<TestHudBrowserInstance>(
      &profile, BrowserWindowInterface::Type::TYPE_POPUP, popup_window.get());

  TestHudBrowserInstance other_browser(
      &other_profile, BrowserWindowInterface::Type::TYPE_NORMAL,
      other_profile_window.get());

  SkillRecordingService service(&profile, /*model_executor=*/nullptr);
  RecordingStoppedObserver observer(&service);
  service.StartRecording();
  ASSERT_NE(service.hud_for_testing(), nullptr);
  EXPECT_EQ(service.hud_for_testing()->widget_for_testing()->parent(),
            window_1.get());
  EXPECT_NEAR(service.hud_for_testing()
                  ->widget_for_testing()
                  ->GetWindowBoundsInScreen()
                  .CenterPoint()
                  .x(),
              multi_contents_1->GetBoundsInScreen().CenterPoint().x(), 1);

  // Activating a popup window or another profile's browser must not steal the
  // HUD pill from `browser_1`.
  popup_browser->Activate();
  other_browser.Activate();
  ASSERT_NE(service.hud_for_testing(), nullptr);
  EXPECT_EQ(service.hud_for_testing()->widget_for_testing()->parent(),
            window_1.get());

  // Activating a closing browser (`IsDeleteScheduled()`) must not drop the HUD.
  ON_CALL(browser_2->mock_bwi(), IsDeleteScheduled()).WillByDefault(Return(true));
  browser_2->Activate();
  ASSERT_NE(service.hud_for_testing(), nullptr);
  EXPECT_EQ(service.hud_for_testing()->widget_for_testing()->parent(),
            window_1.get());
  ON_CALL(browser_2->mock_bwi(), IsDeleteScheduled())
      .WillByDefault(Return(false));

  // Activating `browser_2` (same profile, `TYPE_NORMAL`) moves the HUD to
  // `window_2`.
  {
    views::test::WidgetDestroyedWaiter destroyed_waiter(
        service.hud_for_testing()->widget_for_testing());
    browser_2->Activate();
    destroyed_waiter.Wait();
  }
  ASSERT_NE(service.hud_for_testing(), nullptr);
  EXPECT_EQ(service.hud_for_testing()->widget_for_testing()->parent(),
            window_2.get());
  EXPECT_NEAR(service.hud_for_testing()
                  ->widget_for_testing()
                  ->GetWindowBoundsInScreen()
                  .CenterPoint()
                  .x(),
              multi_contents_2->GetBoundsInScreen().CenterPoint().x(), 1);

  // Clicking the primary Done button stops recording and closes the HUD.
  {
    views::test::WidgetDestroyedWaiter destroyed_waiter(
        service.hud_for_testing()->widget_for_testing());
    views::test::ButtonTestApi(service.hud_for_testing()
                                   ->view_for_testing()
                                   ->done_button_for_testing())
        .NotifyDefaultMouseClick();
    destroyed_waiter.Wait();
  }
  EXPECT_FALSE(service.is_recording());
  EXPECT_EQ(service.hud_for_testing(), nullptr);
  EXPECT_EQ(observer.stopped_count(), 1);

  // Closing the HUD widget directly stops recording rather than leaving capture
  // active without an indicator.
  service.StartRecording();
  ASSERT_NE(service.hud_for_testing(), nullptr);
  {
    views::test::WidgetDestroyedWaiter destroyed_waiter(
        service.hud_for_testing()->widget_for_testing());
    service.hud_for_testing()->widget_for_testing()->Close();
    destroyed_waiter.Wait();
  }
  EXPECT_FALSE(service.is_recording());
  EXPECT_EQ(service.hud_for_testing(), nullptr);
  EXPECT_EQ(observer.stopped_count(), 2);

  // Restart recording: destroying `window_2` natively (`OnWidgetDestroying()`
  // before `OnBrowserClosed()`) invokes `OnHudWidgetClosed()`, skips the dying
  // widget, and moves the HUD back to `browser_1` before `browser_2` closes.
  service.StartRecording();
  EXPECT_TRUE(service.is_recording());
  ASSERT_NE(service.hud_for_testing(), nullptr);
  {
    views::test::WidgetDestroyedWaiter destroyed_waiter(
        service.hud_for_testing()->widget_for_testing());
    SimulateNativeDestroy(window_2.get());
    destroyed_waiter.Wait();
  }
  EXPECT_TRUE(service.is_recording());
  ASSERT_NE(service.hud_for_testing(), nullptr);
  EXPECT_EQ(service.hud_for_testing()->widget_for_testing()->parent(),
            window_1.get());

  browser_2.reset();
  window_2.reset();
  EXPECT_TRUE(service.is_recording());
  ASSERT_NE(service.hud_for_testing(), nullptr);
  EXPECT_EQ(service.hud_for_testing()->widget_for_testing()->parent(),
            window_1.get());

  {
    views::test::WidgetDestroyedWaiter destroyed_waiter(
        service.hud_for_testing()->widget_for_testing());
    browser_1.reset();
    destroyed_waiter.Wait();
  }
  EXPECT_FALSE(service.is_recording());
  EXPECT_EQ(service.hud_for_testing(), nullptr);
  EXPECT_EQ(observer.stopped_count(), 3);
}

TEST_F(SkillRecordingHudViewTest, AttachesHudWhenNormalBrowserIsCreatedLater) {
  TestingProfile profile;
  DisableSpeechRecognitionForTest(profile);

  SkillRecordingService service(&profile, /*model_executor=*/nullptr);
  service.StartRecording();
  EXPECT_TRUE(service.is_recording());
  EXPECT_EQ(service.hud_for_testing(), nullptr);

  std::unique_ptr<views::Widget> popup_window =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW);
  popup_window->SetBounds(gfx::Rect(100, 100, 400, 300));
  AddMultiContentsAnchor(popup_window.get());
  popup_window->Show();
  auto popup_browser = std::make_unique<TestHudBrowserInstance>(
      &profile, BrowserWindowInterface::Type::TYPE_POPUP, popup_window.get());
  EXPECT_EQ(service.hud_for_testing(), nullptr);

  // An unshown `TYPE_NORMAL` browser does not attach the HUD until shown and
  // activated.
  std::unique_ptr<views::Widget> normal_window =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW);
  normal_window->SetBounds(gfx::Rect(120, 120, 800, 600));
  AddMultiContentsAnchor(normal_window.get());
  auto normal_browser = std::make_unique<TestHudBrowserInstance>(
      &profile, BrowserWindowInterface::Type::TYPE_NORMAL, normal_window.get());
  EXPECT_EQ(service.hud_for_testing(), nullptr);

  normal_window->Show();
  normal_browser->Activate();
  ASSERT_NE(service.hud_for_testing(), nullptr);
  EXPECT_EQ(service.hud_for_testing()->widget_for_testing()->parent(),
            normal_window.get());
}

}  // namespace
}  // namespace context_hub

// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/glic_selection_observer.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/icu_test_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/selection/quick_answers_tool.h"
#include "chrome/browser/glic/selection/selection_context.h"
#include "chrome/browser/glic/selection/selection_context_sender.h"
#include "chrome/browser/glic/selection/wiggle_detector_factory.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_service_factory.h"
#include "chrome/browser/glic/test_support/fake_glic_side_panel_coordinator.h"
#include "chrome/browser/glic/test_support/mock_glic_instance.h"
#include "chrome/browser/glic/test_support/mock_glic_instance_coordinator.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/selection/page_selection.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/text_selection/browser/manual_surrounding_text_local_frame.h"
#include "chrome/browser/text_selection/browser/selection_action_presenter.h"
#include "chrome/browser/text_selection/browser/text_selection_action_tab_helper.h"
#include "chrome/browser/text_selection/features.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/common/glic_enums.mojom-shared.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/optimization_guide/core/hints/optimization_guide_decision.h"
#include "components/optimization_guide/core/hints/optimization_metadata.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/optimization_guide/proto/quick_answers_metadata.pb.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/input/web_pointer_properties.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace glic {

namespace {

using ::base::test::RunOnceCallback;
using ::testing::_;
using ::testing::AllOf;
using ::testing::An;
using ::testing::AnyNumber;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::Mock;
using ::testing::NiceMock;
using ::testing::Property;
using ::testing::Return;
using ::testing::ReturnRef;

class TestGlicSelectionObserver : public GlicSelectionObserver {
 public:
  explicit TestGlicSelectionObserver(tabs::TabInterface& tab)
      : GlicSelectionObserver(tab) {}

  using GlicSelectionObserver::PrimaryMainFrameWasResized;

  void UpdateSelectionState(const std::u16string& text,
                            bool is_pending_selection,
                            SelectionSource source) override {
    last_processed_text_ = text;
    update_count_++;
    if (call_base_update_selection_state_) {
      GlicSelectionObserver::UpdateSelectionState(text, is_pending_selection,
                                                  source);
    }
  }

  void DismissUI(DismissReason reason) override {
    dismiss_ui_called_ = true;
    dismiss_ui_reason_ = reason;
    GlicSelectionObserver::DismissUI(reason);
  }

  const std::optional<std::u16string>& last_processed_text() const {
    return last_processed_text_;
  }

  int update_count() const { return update_count_; }

  bool dismiss_ui_called() const { return dismiss_ui_called_; }
  std::optional<DismissReason> dismiss_ui_reason() const {
    return dismiss_ui_reason_;
  }

  void Reset() {
    last_processed_text_.reset();
    update_count_ = 0;
    dismiss_ui_called_ = false;
    dismiss_ui_reason_ = std::nullopt;
    call_base_update_selection_state_ = false;
    call_base_show_selection_affordance_ = false;
    show_selection_affordance_called_ = false;
    close_selection_affordance_count_ = 0;
    last_affordance_text_.reset();
    mock_side_panel_open_ = true;
  }

  // Expose methods for testing.
  using GlicSelectionObserver::IsSidePanelOpen;
  using GlicSelectionObserver::OnInputEvent;
  using GlicSelectionObserver::OnVisibilityChanged;
  using GlicSelectionObserver::RenderFrameCreated;
  using GlicSelectionObserver::RenderFrameDeleted;

  void set_call_base_update_selection_state(bool value) {
    call_base_update_selection_state_ = value;
  }

  void set_call_base_show_selection_affordance(bool value) {
    call_base_show_selection_affordance_ = value;
  }

  bool BaseIsSidePanelOpen() const {
    return GlicSelectionObserver::IsSidePanelOpen();
  }

  bool show_selection_affordance_called() const {
    return show_selection_affordance_called_;
  }
  const std::optional<std::u16string>& last_affordance_text() const {
    return last_affordance_text_;
  }
  int close_selection_affordance_count() const {
    return close_selection_affordance_count_;
  }

 protected:
  bool IsTextSelectionSharingEnabled() const override { return true; }

  // Mirrors production: the inline cue is controlled by the provider spec.
  bool IsInlineCueEnabled() const override {
    return GetGlicProviderSpec(/*profile=*/nullptr)
        .SupportsFeature(GlicFeature::kSelectionInlineCue);
  }

  void ShowSelectionAffordance(const std::u16string& selected_text) override {
    show_selection_affordance_called_ = true;
    last_affordance_text_ = selected_text;
    if (call_base_show_selection_affordance_) {
      GlicSelectionObserver::ShowSelectionAffordance(selected_text);
    }
  }

  void CloseSelectionAffordance() override {
    close_selection_affordance_count_++;
    GlicSelectionObserver::CloseSelectionAffordance();
  }

  bool IsSidePanelOpen() const override { return mock_side_panel_open_; }

 private:
  std::optional<std::u16string> last_processed_text_;
  int update_count_ = 0;
  bool dismiss_ui_called_ = false;
  std::optional<DismissReason> dismiss_ui_reason_;

  bool call_base_update_selection_state_ = false;
  bool call_base_show_selection_affordance_ = false;
  bool mock_side_panel_open_ = true;
  bool show_selection_affordance_called_ = false;
  int close_selection_affordance_count_ = 0;
  std::optional<std::u16string> last_affordance_text_;
};

class FakePageContextEligibilityHelper
    : public tabs::PageContextEligibilityHelper {
 public:
  explicit FakePageContextEligibilityHelper(tabs::TabInterface& tab)
      : tabs::PageContextEligibilityHelper(tab) {}

  optimization_guide::PageContextEligibilityStatus IsPageContextEligible()
      const override {
    return optimization_guide::PageContextEligibilityStatus::kEligible;
  }
};

// Attaches a real SelectionContextSender and MockGlicInstance to a mock tab
// and records the text pushed via SendAdditionalContext.
class ScopedTestSender {
 public:
  ScopedTestSender(tabs::MockTabInterface& tab,
                   MockBrowserWindowInterface& bwi,
                   MockGlicKeyedService* service,
                   bool panel_showing,
                   BrowserWindowInterface::Type bwi_type =
                       BrowserWindowInterface::TYPE_NORMAL)
      : tab_(tab), bwi_(bwi), service_(service) {
    ON_CALL(*bwi_, GetType()).WillByDefault(Return(bwi_type));
    Init(panel_showing);
  }

  ~ScopedTestSender() {
    sender_.reset();
    side_panel_coordinator_.reset();
    eligibility_helper_.reset();
  }

  bool send_called() const { return send_count_ > 0; }
  int send_count() const { return send_count_; }
  const std::optional<std::u16string>& last_sent_text() const {
    return last_sent_text_;
  }

 private:
  void Init(bool panel_showing) {
    ON_CALL(instance_, IsShowing()).WillByDefault(Return(panel_showing));
    ON_CALL(instance_, IsLiveMode()).WillByDefault(Return(false));
    ON_CALL(instance_, SendAdditionalContext)
        .WillByDefault([this](mojom::AdditionalContextPtr context) {
          send_count_++;
          if (!context || context->parts.empty() ||
              !context->parts[0]->is_data()) {
            last_sent_text_ = u"";
          } else {
            const auto& bytes = context->parts[0]->get_data()->data;
            last_sent_text_ = base::UTF8ToUTF16(std::string(
                reinterpret_cast<const char*>(bytes.data()), bytes.size()));
          }
        });
    ON_CALL(*service_, GetInstanceForTab(&*tab_))
        .WillByDefault(Return(&instance_));

    eligibility_helper_ =
        std::make_unique<FakePageContextEligibilityHelper>(*tab_);
    side_panel_coordinator_ =
        std::make_unique<FakeGlicSidePanelCoordinator>(&*tab_, panel_showing);
    sender_ = std::make_unique<SelectionContextSender>(*tab_);
  }

  raw_ref<tabs::MockTabInterface> tab_;
  raw_ref<MockBrowserWindowInterface> bwi_;
  raw_ptr<MockGlicKeyedService> service_;
  NiceMock<MockGlicInstance> instance_;
  std::unique_ptr<FakePageContextEligibilityHelper> eligibility_helper_;
  std::unique_ptr<FakeGlicSidePanelCoordinator> side_panel_coordinator_;
  std::unique_ptr<SelectionContextSender> sender_;
  int send_count_ = 0;
  std::optional<std::u16string> last_sent_text_;
};

}  // namespace

class GlicSelectionObserverTest : public ChromeRenderViewHostTestHarness {
 public:
  GlicSelectionObserverTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return IdentityTestEnvironmentProfileAdaptor::
        GetIdentityTestEnvironmentFactories();
  }

  void SetUp() override {
    TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
        /*profile_manager=*/true);
    ChromeRenderViewHostTestHarness::SetUp();

    GlicKeyedServiceFactory::GetInstance()->SetTestingFactory(
        profile(),
        base::BindRepeating(&GlicSelectionObserverTest::CreateService,
                            base::Unretained(this)));
    GlicKeyedServiceFactory::GetGlicKeyedService(profile(), /*create=*/true);
    ON_CALL(mock_service_->mock_coordinator(), AddGlobalShowHideCallback(_))
        .WillByDefault([this](base::RepeatingClosure cb) {
          return global_show_hide_callbacks_.Add(std::move(cb));
        });

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(
            Profile::FromBrowserContext(web_contents()->GetBrowserContext()));

    ON_CALL(mock_tab_, GetContents()).WillByDefault(Return(web_contents()));
    ON_CALL(mock_tab_, GetProfile()).WillByDefault(Return(profile()));
    ON_CALL(mock_tab_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(user_data_host_));
    ON_CALL(mock_tab_, GetBrowserWindowInterface())
        .WillByDefault(Return(&mock_bwi_));
    ON_CALL(mock_tab_, RegisterWillDiscardContents(_))
        .WillByDefault(
            [this](tabs::TabInterface::WillDiscardContentsCallback cb) {
              return will_discard_contents_callbacks_.Add(std::move(cb));
            });
    ON_CALL(mock_bwi_, GetType())
        .WillByDefault(Return(BrowserWindowInterface::TYPE_NORMAL));
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                         &mock_tab_);

    // Create our test observer.
    observer_ = std::make_unique<TestGlicSelectionObserver>(mock_tab_);
    task_environment()->RunUntilIdle();
  }

  void TearDown() override {
    observer_.reset();
    identity_test_env_adaptor_.reset();
    mock_service_ = nullptr;
    ChromeRenderViewHostTestHarness::TearDown();
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  MockGlicKeyedService* mock_glic_service() { return mock_service_; }
  tabs::MockTabInterface& mock_tab() { return mock_tab_; }
  MockBrowserWindowInterface& mock_bwi() { return mock_bwi_; }

  // To simulate creating the observer AFTER mock identity state is set.
  void RecreateObserver() {
    // Destroy first so `ScopedUnownedUserData` unregisters before re-adding.
    observer_.reset();
    observer_ = std::make_unique<TestGlicSelectionObserver>(mock_tab_);
    task_environment()->RunUntilIdle();
  }

  static bool HasEntityClassificationSubscription(
      const GlicSelectionObserver& observer) {
    return static_cast<bool>(observer.entity_classification_subscription_);
  }

  static int GetBoundsRetryCount(const GlicSelectionObserver& observer) {
    return observer.bounds_retry_count_;
  }

 protected:
  std::unique_ptr<KeyedService> CreateService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    auto service = std::make_unique<NiceMock<MockGlicKeyedService>>(
        context, IdentityManagerFactory::GetForProfile(profile),
        TestingBrowserProcess::GetGlobal()->profile_manager(),
        &glic_profile_manager_,
        ContextualCueingServiceFactory::GetForProfile(profile),
        actor::ActorKeyedServiceFactory::GetActorKeyedService(profile));
    mock_service_ = service.get();
    return service;
  }

  TestGlicSelectionObserver* GetObserver() { return observer_.get(); }

  // Runs what the glic panel's global show/hide would notify.
  void NotifyGlobalShowHide() { global_show_hide_callbacks_.Notify(); }

  content::RenderWidgetHost* GetRenderWidgetHost() {
    return web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost();
  }

  size_t GetObservedFramesCount() const {
    return observer_->observed_frames_.size();
  }

  bool IsSelecting() const { return observer_->is_selecting_; }

  bool HasFollowUpSelection() const {
    return observer_->follow_up_selection_hash_.has_value();
  }

  // Processes `text` again, like a widget bounds retry does.
  void ReprocessPendingSelection(const std::u16string& text) {
    observer_->pending_selection_ = GlicSelectionObserver::SelectionState{
        .text = text,
        .frame_token = observer_->last_selection_.frame_token,
        .eligible_for_display = true};
    observer_->ProcessPendingSelection();
  }

  void SimulateKeyEvent(blink::WebInputEvent::Type type,
                        int modifiers,
                        ui::KeyboardCode key_code) {
    blink::WebKeyboardEvent event(
        type, modifiers, blink::WebInputEvent::GetStaticTimeStampForTests());
    event.windows_key_code = key_code;
    observer_->OnInputEvent(*GetRenderWidgetHost(), event,
                            content::RenderWidgetHost::InputEventObserver::
                                InputEventSource::kUnknown);
  }

  // Recreates the observer with the shake trigger counting wiggles.
  void EnableWiggleCounting(base::test::ScopedFeatureList& feature_list) {
    feature_list.InitAndEnableFeatureWithParameters(
        features::kGlicShakeTrigger,
        {{"should_trigger", "false"},
         {"should_count", "true"},
         // Pin the timing so the tests don't depend on the defaults.
         {"cooldown", "0s"},
         {"ignore_after_click", "0s"},
         {"ignore_after_pause", "0s"}});
    RecreateObserver();
    NavigateAndCommit(GURL("https://example.com/"));
  }

  void SimulateMouseMove(float x, float y) {
    blink::WebMouseEvent event(
        blink::WebInputEvent::Type::kMouseMove,
        blink::WebInputEvent::kNoModifiers,
        blink::WebInputEvent::GetStaticTimeStampForTests());
    event.SetPositionInWidget(x, y);
    observer_->OnInputEvent(*GetRenderWidgetHost(), event,
                            content::RenderWidgetHost::InputEventObserver::
                                InputEventSource::kUnknown);
    task_environment()->RunUntilIdle();
  }

  void SimulateMouseShake() {
    SimulateMouseMove(0.0f, 0.0f);
    SimulateMouseMove(20.0f, 0.0f);
    SimulateMouseMove(0.0f, 0.0f);
    SimulateMouseMove(20.0f, 0.0f);
    SimulateMouseMove(0.0f, 0.0f);
    SimulateMouseMove(20.0f, 0.0f);
  }

  GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass_;
  GlicProfileManager glic_profile_manager_;
  raw_ptr<MockGlicKeyedService> mock_service_ = nullptr;
  base::RepeatingClosureList global_show_hide_callbacks_;
  base::RepeatingCallbackList<
      void(tabs::TabInterface*, content::WebContents*, content::WebContents*)>
      will_discard_contents_callbacks_;
  ui::UnownedUserDataHost user_data_host_;
  tabs::MockTabInterface mock_tab_;
  NiceMock<MockBrowserWindowInterface> mock_bwi_;
  std::unique_ptr<TestGlicSelectionObserver> observer_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
};

TEST_F(GlicSelectionObserverTest, ObserverDeduplicatesRenderWidgetHosts) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  NavigateAndCommit(GURL("http://example.com"));
  content::RenderFrameHost* main_rfh = web_contents()->GetPrimaryMainFrame();

  // Create a child frame. It should share the RenderWidgetHost with the main
  // frame.
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh)->AppendChild("child");
  ASSERT_TRUE(child_rfh);
  ASSERT_EQ(main_rfh->GetRenderWidgetHost(), child_rfh->GetRenderWidgetHost());

  // Trigger RenderFrameCreated for both.
  observer->RenderFrameCreated(main_rfh);
  observer->RenderFrameCreated(child_rfh);

  EXPECT_EQ(2u, GetObservedFramesCount());

  // Removing the child frame should remove it from the map, but not the main
  // frame.
  observer->RenderFrameDeleted(child_rfh);
  EXPECT_EQ(1u, GetObservedFramesCount());

  // We can't directly check the internal observer list of RenderWidgetHost
  // without exposing it in test headers, but we can verify our observer's map
  // handles the duplicate RenderWidgetHost correctly.

  observer->RenderFrameDeleted(main_rfh);
  EXPECT_EQ(0u, GetObservedFramesCount());
}

TEST_F(GlicSelectionObserverTest, SelectionClearsInstantly) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  // Set initial selection (processed instantly when not selecting).
  observer->OnTextSelectionChanged(nullptr, u"Initial");
  EXPECT_EQ(1, observer->update_count());
  observer->Reset();

  // Clear selection.
  observer->OnTextSelectionChanged(nullptr, u"");

  // Clearing is also processed instantly.
  EXPECT_EQ(1, observer->update_count());
  ASSERT_TRUE(observer->last_processed_text().has_value());
  EXPECT_EQ(u"", *observer->last_processed_text());
}

TEST_F(GlicSelectionObserverTest, TooLongSelectionIgnored) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  // kMaxSelectionLength is 1000.
  std::u16string huge_text(1001, 'a');
  observer->OnTextSelectionChanged(nullptr, huge_text);

  // Should be treated as clearing (empty text) instantly.
  EXPECT_EQ(1, observer->update_count());
  ASSERT_TRUE(observer->last_processed_text().has_value());
  EXPECT_EQ(u"", *observer->last_processed_text());
}

TEST_F(GlicSelectionObserverTest, TooShortSelectionIgnored) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  // kMinSelectionLength is 3.
  std::u16string short_text(2, 'a');
  observer->OnTextSelectionChanged(nullptr, short_text);

  // Should be treated as clearing (empty text) instantly.
  EXPECT_EQ(1, observer->update_count());
  ASSERT_TRUE(observer->last_processed_text().has_value());
  EXPECT_EQ(u"", *observer->last_processed_text());
}

TEST_F(GlicSelectionObserverTest, WhitespaceIgnoredInLengthCheck) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  // "a b " has 2 non-whitespace characters.
  std::u16string text = u"a b ";
  observer->OnTextSelectionChanged(nullptr, text);
  task_environment()->FastForwardBy(base::Milliseconds(300));

  // Should be treated as clearing (empty text) because it has < 3
  // non-whitespace chars.
  EXPECT_EQ(1, observer->update_count());
  ASSERT_TRUE(observer->last_processed_text().has_value());
  EXPECT_EQ(u"", *observer->last_processed_text());

  observer->Reset();

  // "a b c" has 3 non-whitespace characters.
  text = u"a b c";
  observer->OnTextSelectionChanged(nullptr, text);
  task_environment()->FastForwardBy(base::Milliseconds(300));

  // Should be accepted.
  EXPECT_EQ(1, observer->update_count());
  ASSERT_TRUE(observer->last_processed_text().has_value());
  EXPECT_EQ(text, *observer->last_processed_text());
}

TEST_F(GlicSelectionObserverTest, SelectionTrimmed) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  // "  abc  " should be trimmed to "abc".
  std::u16string text = u"  abc  ";
  observer->OnTextSelectionChanged(nullptr, text);
  task_environment()->FastForwardBy(base::Milliseconds(300));

  // Should be accepted and trimmed.
  EXPECT_EQ(1, observer->update_count());
  ASSERT_TRUE(observer->last_processed_text().has_value());
  EXPECT_EQ(u"abc", *observer->last_processed_text());
}

TEST_F(GlicSelectionObserverTest,
       SkippedSelectionClearsDisplayStateAndDoesNotReseedOnKeySelection) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGlicSelectionPrompt);

  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/false);
  observer->set_call_base_update_selection_state(true);
  NavigateAndCommit(GURL("https://example.com"));

  observer->OnTextSelectionChanged(main_rfh(), u"normal");
  EXPECT_EQ(u"normal", observer->GetSelectedText());
  EXPECT_EQ(main_rfh(), observer->GetSelectedFrame());
  EXPECT_TRUE(observer->IsSelectionEligibleForDisplay());
  ASSERT_TRUE(::selection::PageSelection::From(&mock_tab()));
  EXPECT_EQ(u"normal",
            ::selection::PageSelection::From(&mock_tab())->GetText());

  observer->Reset();
  observer->set_call_base_update_selection_state(true);

  // Selections skipped by Inline Cue and Text Selection in Glic filters keep
  // the elided text/frame for overlay pre-selection while clearing
  // `PageSelection` and Inline Cue.
  const std::u16string long_text(1200, 'a');
  observer->OnTextSelectionChanged(main_rfh(), long_text);
  EXPECT_EQ(ElideSelectedText(long_text), observer->GetSelectedText());
  EXPECT_EQ(main_rfh(), observer->GetSelectedFrame());
  EXPECT_FALSE(observer->IsSelectionEligibleForDisplay());
  EXPECT_FALSE(observer->show_selection_affordance_called());
  EXPECT_TRUE(::selection::PageSelection::From(&mock_tab())->GetText().empty());

  observer->OnTextSelectionChanged(main_rfh(), u"ab");
  EXPECT_EQ(u"ab", observer->GetSelectedText());
  EXPECT_EQ(main_rfh(), observer->GetSelectedFrame());
  EXPECT_FALSE(observer->IsSelectionEligibleForDisplay());
  EXPECT_FALSE(observer->show_selection_affordance_called());
  EXPECT_TRUE(::selection::PageSelection::From(&mock_tab())->GetText().empty());

  // Shift+Arrow at a selection boundary must not re-seed the skipped text into
  // Inline Cue or Text Selection in Glic.
  const int update_count = observer->update_count();
  SimulateKeyEvent(blink::WebInputEvent::Type::kKeyDown,
                   blink::WebInputEvent::Modifiers::kShiftKey, ui::VKEY_RIGHT);
  ASSERT_TRUE(base::test::RunUntil([this]() { return IsSelecting(); }));
  SimulateKeyEvent(blink::WebInputEvent::Type::kKeyUp,
                   blink::WebInputEvent::Modifiers::kShiftKey, ui::VKEY_RIGHT);
  ASSERT_TRUE(base::test::RunUntil([this]() { return !IsSelecting(); }));
  EXPECT_EQ(observer->update_count(), update_count);
  EXPECT_FALSE(observer->IsSelectionEligibleForDisplay());
  EXPECT_FALSE(observer->show_selection_affordance_called());
  EXPECT_TRUE(::selection::PageSelection::From(&mock_tab())->GetText().empty());
}

TEST_F(GlicSelectionObserverTest, GetScopedSelectionContextLifecycle) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGlicSelectionPrompt);

  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/true);
  observer->set_call_base_update_selection_state(true);
  NavigateAndCommit(GURL("https://example.com"));

  // Empty and display-eligible selections return an empty runner.
  EXPECT_FALSE(observer->GetScopedSelectionContext());
  observer->OnTextSelectionChanged(main_rfh(), u"normal");
  EXPECT_FALSE(observer->GetScopedSelectionContext());

  // Skipped selections return a runner that immediately exposes the elided text
  // and clears it on `RunAndReset()` or destruction without clobbering a newer
  // selection.
  const std::u16string long_text(1200, 'a');
  const std::u16string expected_elided = ElideSelectedText(long_text);
  observer->OnTextSelectionChanged(main_rfh(), long_text);
  ASSERT_TRUE(::selection::PageSelection::From(&mock_tab()));
  EXPECT_TRUE(::selection::PageSelection::From(&mock_tab())->GetText().empty());

  base::ScopedClosureRunner runner = observer->GetScopedSelectionContext();
  ASSERT_TRUE(runner);
  EXPECT_EQ(expected_elided,
            ::selection::PageSelection::From(&mock_tab())->GetText());
  EXPECT_EQ(expected_elided, sender.last_sent_text());

  runner.RunAndReset();
  EXPECT_TRUE(::selection::PageSelection::From(&mock_tab())->GetText().empty());

  runner = observer->GetScopedSelectionContext();
  ASSERT_TRUE(runner);
  EXPECT_EQ(expected_elided,
            ::selection::PageSelection::From(&mock_tab())->GetText());
  observer->OnTextSelectionChanged(main_rfh(), u"newer");
  runner.RunAndReset();
  EXPECT_EQ(u"newer", ::selection::PageSelection::From(&mock_tab())->GetText());

  // Replacing a skipped selection with another skipped selection (with its own
  // runner) must not let the old runner clear the newer text.
  observer->OnTextSelectionChanged(main_rfh(), long_text);
  runner = observer->GetScopedSelectionContext();
  ASSERT_TRUE(runner);
  observer->OnTextSelectionChanged(main_rfh(), u"xy");
  base::ScopedClosureRunner newer_runner =
      observer->GetScopedSelectionContext();
  ASSERT_TRUE(newer_runner);
  EXPECT_EQ(u"xy", ::selection::PageSelection::From(&mock_tab())->GetText());
  runner.RunAndReset();
  EXPECT_EQ(u"xy", ::selection::PageSelection::From(&mock_tab())->GetText());
  newer_runner.RunAndReset();
  EXPECT_TRUE(::selection::PageSelection::From(&mock_tab())->GetText().empty());

  // Destroying a runner clears the skipped text.
  observer->OnTextSelectionChanged(main_rfh(), u"ab");
  {
    base::ScopedClosureRunner scoped_runner =
        observer->GetScopedSelectionContext();
    ASSERT_TRUE(scoped_runner);
    EXPECT_EQ(u"ab", ::selection::PageSelection::From(&mock_tab())->GetText());
  }
  EXPECT_TRUE(::selection::PageSelection::From(&mock_tab())->GetText().empty());

  // Promoting the same text to display-eligible while the runner is alive must
  // prevent cleanup from clearing it.
  {
    base::ScopedClosureRunner scoped_runner =
        observer->GetScopedSelectionContext();
    ASSERT_TRUE(scoped_runner);
    EXPECT_EQ(u"ab", ::selection::PageSelection::From(&mock_tab())->GetText());
    observer->UpdateSelectionStateFromContextMenu(
        main_rfh(), u"ab",
        GlicSelectionObserver::SelectionSource::kContextMenu);
    ASSERT_TRUE(observer->IsSelectionEligibleForDisplay());
    EXPECT_EQ(u"ab", ::selection::PageSelection::From(&mock_tab())->GetText());
  }
  EXPECT_EQ(u"ab", ::selection::PageSelection::From(&mock_tab())->GetText());

  // Reset to a skipped selection for the remaining lifecycle checks.
  observer->OnTextSelectionChanged(main_rfh(), u"ab");
  EXPECT_FALSE(observer->IsSelectionEligibleForDisplay());

  // Disarming cleanup with `ReplaceClosure(base::NullCallback())` keeps the
  // text after destruction.
  {
    base::ScopedClosureRunner scoped_runner =
        observer->GetScopedSelectionContext();
    ASSERT_TRUE(scoped_runner);
    EXPECT_EQ(u"ab", ::selection::PageSelection::From(&mock_tab())->GetText());
    scoped_runner.ReplaceClosure(base::NullCallback());
  }
  EXPECT_EQ(u"ab", ::selection::PageSelection::From(&mock_tab())->GetText());

  // Destroying a runner after the observer is gone must safely no-op.
  {
    base::ScopedClosureRunner scoped_runner =
        observer->GetScopedSelectionContext();
    ASSERT_TRUE(scoped_runner);
    observer_.reset();
  }
}

TEST_F(GlicSelectionObserverTest, MultipleSelectionUpdatesDuringDrag) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  content::RenderWidgetHost* rwh = GetRenderWidgetHost();
  ASSERT_TRUE(rwh);

  // Simulate MouseDown to start drag.
  blink::WebMouseEvent mouse_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down.button = blink::WebPointerProperties::Button::kLeft;
  observer->OnInputEvent(*rwh, mouse_down,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // First selection update during drag.
  observer->OnTextSelectionChanged(nullptr, u"First");
  EXPECT_EQ(0, observer->update_count());

  // Second selection update during drag.
  observer->OnTextSelectionChanged(nullptr, u"Second");
  EXPECT_EQ(0, observer->update_count());

  // Simulate MouseUp to complete drag.
  blink::WebMouseEvent mouse_up(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up.button = blink::WebPointerProperties::Button::kLeft;
  observer->OnInputEvent(*rwh, mouse_up,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // Verify that only the last selection is processed instantly.
  EXPECT_EQ(1, observer->update_count());
  ASSERT_TRUE(observer->last_processed_text().has_value());
  EXPECT_EQ(u"Second", *observer->last_processed_text());
}

TEST_F(GlicSelectionObserverTest, KeyboardSelectionIgnored) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  // Simulate a keyboard event.
  blink::WebKeyboardEvent key_event(
      blink::WebInputEvent::Type::kKeyDown, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());

  // Simulate a keyboard event using the WebContents RenderWidgetHost.
  content::RenderWidgetHost* rwh =
      web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost();
  ASSERT_TRUE(rwh);

  observer->OnInputEvent(*rwh, key_event,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // Send a text selection event representing a collapsed selection.
  observer->OnTextSelectionChanged(nullptr, u"");

  // It should clear the selection immediately.
  EXPECT_EQ(1, observer->update_count());
  ASSERT_TRUE(observer->last_processed_text().has_value());
  EXPECT_EQ(u"", *observer->last_processed_text());

  observer->Reset();

  // Now simulate a mouse down event to clear the keyboard state.
  blink::WebMouseEvent mouse_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.button = blink::WebPointerProperties::Button::kLeft;
  observer->OnInputEvent(*rwh, mouse_event,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  observer->OnTextSelectionChanged(nullptr, u"Mouse Selection");
  // Should be ignored during selection drag.
  EXPECT_EQ(0, observer->update_count());

  // Simulate a MouseUp event.
  blink::WebMouseEvent mouse_up(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up.button = blink::WebPointerProperties::Button::kLeft;
  observer->OnInputEvent(*rwh, mouse_up,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // Should be processed instantly on MouseUp.
  EXPECT_EQ(1, observer->update_count());
  ASSERT_TRUE(observer->last_processed_text().has_value());
  EXPECT_EQ(u"Mouse Selection", *observer->last_processed_text());
}

TEST_F(GlicSelectionObserverTest, InlineKeyboardSelectionByShiftAndArrowKeys) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  content::RenderWidgetHost* rwh =
      web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost();
  ASSERT_TRUE(rwh);

  // Simulate a Shift and Arrow Right keydown event.
  blink::WebKeyboardEvent key_event(
      blink::WebInputEvent::Type::kKeyDown, blink::WebInputEvent::kShiftKey,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  key_event.windows_key_code = ui::VKEY_RIGHT;

  observer->OnInputEvent(*rwh, key_event,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // Send a text selection event representing the expanding selection.
  observer->OnTextSelectionChanged(nullptr, u"Keyboard Selection");

  // The selection update should be deferred while actively selecting.
  EXPECT_EQ(0, observer->update_count());

  // Simulate a KeyUp event to complete the inline selection.
  blink::WebKeyboardEvent key_up(
      blink::WebInputEvent::Type::kKeyUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  observer->OnInputEvent(*rwh, key_up,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // The final selection should be processed instantly on KeyUp.
  EXPECT_EQ(1, observer->update_count());
  ASSERT_TRUE(observer->last_processed_text().has_value());
  EXPECT_EQ(u"Keyboard Selection", *observer->last_processed_text());
}

TEST_F(GlicSelectionObserverTest, SelectAllCommandDebouncedProperly) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  content::RenderWidgetHost* rwh =
      web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost();
  ASSERT_TRUE(rwh);

  // Simulate a Ctrl+A keydown event.
#if BUILDFLAG(IS_MAC)
  int modifier = blink::WebInputEvent::Modifiers::kMetaKey;
#else
  int modifier = blink::WebInputEvent::Modifiers::kControlKey;
#endif
  blink::WebKeyboardEvent key_event(
      blink::WebInputEvent::Type::kKeyDown, modifier,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  key_event.windows_key_code = ui::VKEY_A;

  observer->OnInputEvent(*rwh, key_event,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // Send a text selection event representing the entire selected page.
  observer->OnTextSelectionChanged(nullptr, u"Entire Page Selected Text");

  // The UI update should be deferred mid-selection command execution.
  EXPECT_EQ(0, observer->update_count());

  // Simulate a KeyUp event to finalize command evaluation.
  blink::WebKeyboardEvent key_up(
      blink::WebInputEvent::Type::kKeyUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  observer->OnInputEvent(*rwh, key_up,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // The selected page text should be processed instantly on KeyUp.
  EXPECT_EQ(1, observer->update_count());
  ASSERT_TRUE(observer->last_processed_text().has_value());
  EXPECT_EQ(u"Entire Page Selected Text", *observer->last_processed_text());
}

TEST_F(GlicSelectionObserverTest, InputEventsDismissUI) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  content::RenderWidgetHost* rwh = GetRenderWidgetHost();
  ASSERT_TRUE(rwh);

  // Keyboard events should dismiss UI with DismissReason::kExternal.
  EXPECT_CALL(mock_tab(), GetBrowserWindowInterface())
      .WillRepeatedly(Return(nullptr));
  blink::WebKeyboardEvent key_event(
      blink::WebInputEvent::Type::kKeyDown, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  observer->OnInputEvent(*rwh, key_event,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();
  EXPECT_TRUE(observer->dismiss_ui_called());
  EXPECT_EQ(observer->dismiss_ui_reason(),
            GlicSelectionObserver::DismissReason::kExternal);
  Mock::VerifyAndClearExpectations(&mock_tab());
  observer->Reset();

  // Mouse clicks should dismiss UI with DismissReason::kExternal.
  EXPECT_CALL(mock_tab(), GetBrowserWindowInterface())
      .WillRepeatedly(Return(nullptr));
  blink::WebMouseEvent mouse_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.button = blink::WebPointerProperties::Button::kLeft;
  observer->OnInputEvent(*rwh, mouse_event,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();
  EXPECT_TRUE(observer->dismiss_ui_called());
  EXPECT_EQ(observer->dismiss_ui_reason(),
            GlicSelectionObserver::DismissReason::kExternal);
  Mock::VerifyAndClearExpectations(&mock_tab());
  observer->Reset();

  // Scroll events should dismiss UI with DismissReason::kExternal.
  EXPECT_CALL(mock_tab(), GetBrowserWindowInterface()).Times(0);
  blink::WebMouseWheelEvent scroll_event(
      blink::WebInputEvent::Type::kMouseWheel,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  observer->OnInputEvent(*rwh, scroll_event,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();
  EXPECT_TRUE(observer->dismiss_ui_called());
  EXPECT_EQ(observer->dismiss_ui_reason(),
            GlicSelectionObserver::DismissReason::kExternal);
  Mock::VerifyAndClearExpectations(&mock_tab());
  observer->Reset();
}

TEST_F(GlicSelectionObserverTest, PrimaryMainFrameResizedDismissesUI) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  const gfx::Size current_size = web_contents()->GetSize();
  web_contents()->Resize(
      gfx::Rect(current_size.width() + 10, current_size.height() + 10));
  observer->PrimaryMainFrameWasResized(/*width_changed=*/true);
  EXPECT_TRUE(observer->dismiss_ui_called());
  EXPECT_EQ(observer->dismiss_ui_reason(),
            GlicSelectionObserver::DismissReason::kExternal);
}

TEST_F(GlicSelectionObserverTest,
       PrimaryMainFrameResizeIgnoredWhenSizeUnchanged) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  observer->PrimaryMainFrameWasResized(/*width_changed=*/false);
  EXPECT_FALSE(observer->dismiss_ui_called());
}

TEST_F(GlicSelectionObserverTest,
       PrimaryMainFrameResizedAfterSelectionDuringPendingResizeDismissesUI) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  // Resize WebContents before PrimaryMainFrameWasResized fires (e.g. when a
  // visual properties ack is pending), then select text before the resize
  // notification arrives.
  const gfx::Size current_size = web_contents()->GetSize();
  web_contents()->Resize(
      gfx::Rect(current_size.width() + 10, current_size.height() + 10));
  observer->OnTextSelectionChanged(nullptr, u"Selected Text");
  ASSERT_FALSE(observer->dismiss_ui_called());

  observer->PrimaryMainFrameWasResized(/*width_changed=*/true);
  EXPECT_TRUE(observer->dismiss_ui_called());
  EXPECT_EQ(observer->dismiss_ui_reason(),
            GlicSelectionObserver::DismissReason::kExternal);
}

TEST_F(GlicSelectionObserverTest, SelectionShowOnlyAfterMouseUp) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  content::RenderWidgetHost* rwh = GetRenderWidgetHost();
  ASSERT_TRUE(rwh);

  // Simulate MouseDown.
  blink::WebMouseEvent mouse_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down_event.button = blink::WebPointerProperties::Button::kLeft;
  observer->OnInputEvent(*rwh, mouse_down_event,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // Selection changes during drag.
  observer->OnTextSelectionChanged(nullptr, u"Drag Selection");

  // Verify no update has been processed yet.
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_EQ(0, observer->update_count());

  // Simulate MouseUp.
  blink::WebMouseEvent mouse_up_event(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up_event.button = blink::WebPointerProperties::Button::kLeft;
  observer->OnInputEvent(*rwh, mouse_up_event,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // Verify the update has been processed immediately.
  EXPECT_EQ(1, observer->update_count());
  ASSERT_TRUE(observer->last_processed_text().has_value());
  EXPECT_EQ(u"Drag Selection", *observer->last_processed_text());
}

TEST_F(GlicSelectionObserverTest, SelectionShowOnTripleClick) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  content::RenderWidgetHost* rwh = GetRenderWidgetHost();
  ASSERT_TRUE(rwh);

  // Simulate one click.
  blink::WebMouseEvent mouse_down1(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down1.button = blink::WebPointerProperties::Button::kLeft;
  mouse_down1.click_count = 1;
  observer->OnInputEvent(*rwh, mouse_down1,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  blink::WebMouseEvent mouse_up1(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up1.button = blink::WebPointerProperties::Button::kLeft;
  mouse_up1.click_count = 1;
  observer->OnInputEvent(*rwh, mouse_up1,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // Simulate a double click.
  blink::WebMouseEvent mouse_down2(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down2.button = blink::WebPointerProperties::Button::kLeft;
  mouse_down2.click_count = 2;
  observer->OnInputEvent(*rwh, mouse_down2,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  observer->OnTextSelectionChanged(nullptr, u"Word");

  blink::WebMouseEvent mouse_up2(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up2.button = blink::WebPointerProperties::Button::kLeft;
  mouse_up2.click_count = 2;
  observer->OnInputEvent(*rwh, mouse_up2,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // Verify widget shown for Word.
  EXPECT_EQ(1, observer->update_count());
  EXPECT_EQ(u"Word", *observer->last_processed_text());

  observer->Reset();

  // Simulate a triple click.
  blink::WebMouseEvent mouse_down3(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down3.button = blink::WebPointerProperties::Button::kLeft;
  mouse_down3.click_count = 3;
  observer->OnInputEvent(*rwh, mouse_down3,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  observer->OnTextSelectionChanged(nullptr, u"Entire Paragraph");

  blink::WebMouseEvent mouse_up3(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up3.button = blink::WebPointerProperties::Button::kLeft;
  mouse_up3.click_count = 3;
  observer->OnInputEvent(*rwh, mouse_up3,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // Verify widget shown for Entire Paragraph.
  EXPECT_EQ(1, observer->update_count());
  EXPECT_EQ(u"Entire Paragraph", *observer->last_processed_text());
}

TEST_F(GlicSelectionObserverTest, SelectionShowOnShiftClick) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  content::RenderWidgetHost* rwh = GetRenderWidgetHost();
  ASSERT_TRUE(rwh);

  // Initial mouse selection.
  observer->OnTextSelectionChanged(nullptr, u"Initial Text");
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_EQ(1, observer->update_count());
  EXPECT_EQ(u"Initial Text", *observer->last_processed_text());
  observer->Reset();

  // Hold Shift (KeyDown).
  blink::WebKeyboardEvent shift_down(
      blink::WebInputEvent::Type::kKeyDown, blink::WebInputEvent::kShiftKey,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  observer->OnInputEvent(*rwh, shift_down,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // Expect UI to be dismissed.
  EXPECT_TRUE(observer->dismiss_ui_called());
  EXPECT_EQ(observer->dismiss_ui_reason(),
            GlicSelectionObserver::DismissReason::kExternal);
  observer->Reset();

  // Simulate MouseDown with Shift modifier.
  blink::WebMouseEvent mouse_down(
      blink::WebInputEvent::Type::kMouseDown, blink::WebInputEvent::kShiftKey,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down.button = blink::WebPointerProperties::Button::kLeft;
  observer->OnInputEvent(*rwh, mouse_down,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // Selection extended.
  observer->OnTextSelectionChanged(nullptr, u"Initial Text Extended");

  // Simulate MouseUp.
  blink::WebMouseEvent mouse_up(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kShiftKey,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up.button = blink::WebPointerProperties::Button::kLeft;
  observer->OnInputEvent(*rwh, mouse_up,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  task_environment()->RunUntilIdle();

  // Verify widget shown for extended text.
  EXPECT_EQ(1, observer->update_count());
  EXPECT_EQ(u"Initial Text Extended", *observer->last_processed_text());
}

TEST_F(GlicSelectionObserverTest, UpdateSelectionStatePanelShowing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGlicSelectionPrompt);

  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/true);

  observer->set_call_base_update_selection_state(true);

  observer->OnTextSelectionChanged(nullptr, u"Selected Text");
  task_environment()->FastForwardBy(base::Milliseconds(300));

  EXPECT_TRUE(observer->show_selection_affordance_called());
  EXPECT_EQ(u"Selected Text", *observer->last_affordance_text());
  EXPECT_TRUE(sender.send_called());
  EXPECT_EQ(u"Selected Text", *sender.last_sent_text());
}

// Only normal browser windows show the widget. The panel still gets the
// selection.
TEST_F(GlicSelectionObserverTest, UpdateSelectionStateNoWidgetInPopup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGlicSelectionPrompt);

  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/true,
                          BrowserWindowInterface::TYPE_POPUP);

  observer->set_call_base_update_selection_state(true);

  observer->OnTextSelectionChanged(nullptr, u"Selected Text");
  task_environment()->FastForwardBy(base::Milliseconds(300));

  EXPECT_FALSE(observer->show_selection_affordance_called());
  EXPECT_TRUE(sender.send_called());
  EXPECT_EQ(u"Selected Text", *sender.last_sent_text());
}

// Sharing the text selection with the panel does not depend on the inline cue
// feature, which only controls the selection affordance.
TEST_F(GlicSelectionObserverTest,
       UpdateSelectionStatePanelShowingWithoutSelectionPrompt) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {features::kGlicSelectionPrompt, features::kSmartSelectionInlineCue});

  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/true);

  observer->set_call_base_update_selection_state(true);

  observer->OnTextSelectionChanged(nullptr, u"Selected Text");
  task_environment()->FastForwardBy(base::Milliseconds(300));

  EXPECT_FALSE(observer->show_selection_affordance_called());
  EXPECT_TRUE(sender.send_called());
  EXPECT_EQ(u"Selected Text", *sender.last_sent_text());
}

TEST_F(GlicSelectionObserverTest,
       UpdateSelectionStatePanelNotShowingGlobalShowHide) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/false);

  observer->set_call_base_update_selection_state(true);

  // Call UpdateSelectionState directly with is_pending_selection = false,
  // simulating a non-pending update when the panel is not opened.
  observer->UpdateSelectionState(
      u"Selected Text",
      /*is_pending_selection=*/false,
      GlicSelectionObserver::SelectionSource::kAutomatic);

  EXPECT_FALSE(observer->show_selection_affordance_called());
  EXPECT_FALSE(sender.send_called());
}

TEST_F(GlicSelectionObserverTest, GlobalShowHideClosesCueWhenPanelShows) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/true);

  NotifyGlobalShowHide();

  EXPECT_EQ(observer->close_selection_affordance_count(), 1);
}

TEST_F(GlicSelectionObserverTest, GlobalShowHideKeepsCueWhenPanelHidden) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/false);

  NotifyGlobalShowHide();

  EXPECT_EQ(observer->close_selection_affordance_count(), 0);
}

// The global show/hide hook fires before the side panel is shown, so showing
// this tab's side panel closes the cue too, even when wiggles aren't counted.
TEST_F(GlicSelectionObserverTest, ShowingThisTabsSidePanelClosesCue) {
  FakeGlicSidePanelCoordinator side_panel_coordinator(&mock_tab());
  RecreateObserver();
  auto* observer = GetObserver();

  side_panel_coordinator.SetState(GlicSidePanelCoordinator::State::kClosed);
  EXPECT_EQ(observer->close_selection_affordance_count(), 0);

  side_panel_coordinator.SetState(GlicSidePanelCoordinator::State::kShown);
  EXPECT_EQ(observer->close_selection_affordance_count(), 1);
}

TEST_F(GlicSelectionObserverTest, WiggleFollowedUpBySelection) {
  base::test::ScopedFeatureList feature_list;
  EnableWiggleCounting(feature_list);
  base::HistogramTester histogram_tester;

  SimulateMouseShake();
  // The levels also run, so only check the legacy shake.
  histogram_tester.ExpectBucketCount("Glic.Wiggle.Detected",
                                     WiggleDetectorType::kLegacyShake, 1);

  // Too short to count.
  GetObserver()->OnTextSelectionChanged(nullptr, u"ab");
  histogram_tester.ExpectTotalCount("Glic.Wiggle.FollowedUp.LegacyShake", 0);

  // Counts even though it's too long for the inline cue.
  GetObserver()->OnTextSelectionChanged(nullptr, std::u16string(1200, u'a'));
  histogram_tester.ExpectUniqueSample("Glic.Wiggle.FollowedUp.LegacyShake",
                                      true, 1);
}

TEST_F(GlicSelectionObserverTest, WiggleNotFollowedUpBySameSelection) {
  base::test::ScopedFeatureList feature_list;
  EnableWiggleCounting(feature_list);
  base::HistogramTester histogram_tester;

  GetObserver()->OnTextSelectionChanged(nullptr, u"Selected Text");
  SimulateMouseShake();

  // The same selection reported again isn't a new action.
  GetObserver()->OnTextSelectionChanged(nullptr, u"Selected Text");
  task_environment()->FastForwardBy(base::Seconds(10));
  histogram_tester.ExpectUniqueSample("Glic.Wiggle.FollowedUp.LegacyShake",
                                      false, 1);
}

TEST_F(GlicSelectionObserverTest, WiggleFollowedUpByEditableSelection) {
  base::test::ScopedFeatureList feature_list;
  EnableWiggleCounting(feature_list);
  FocusWebContentsOnMainFrame();
  content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
      ->SimulateFocusedElementChanged(/*is_editable_element=*/true,
                                      /*is_richly_editable_element=*/false);
  ASSERT_TRUE(web_contents()->IsFocusedElementEditable());
  base::HistogramTester histogram_tester;

  SimulateMouseShake();
  // Counts even though the inline cue ignores editable selections.
  GetObserver()->OnTextSelectionChanged(nullptr, u"Editable Text");
  histogram_tester.ExpectUniqueSample("Glic.Wiggle.FollowedUp.LegacyShake",
                                      true, 1);
}

TEST_F(GlicSelectionObserverTest, WiggleFollowedUpByReselectingSameText) {
  base::test::ScopedFeatureList feature_list;
  EnableWiggleCounting(feature_list);
  base::HistogramTester histogram_tester;

  GetObserver()->OnTextSelectionChanged(nullptr, u"Selected Text");
  SimulateMouseShake();
  GetObserver()->OnTextSelectionChanged(nullptr, u"");
  GetObserver()->OnTextSelectionChanged(nullptr, u"Selected Text");
  histogram_tester.ExpectUniqueSample("Glic.Wiggle.FollowedUp.LegacyShake",
                                      true, 1);
}

TEST_F(GlicSelectionObserverTest, WiggleNotFollowedUpByReprocessedSelection) {
  base::test::ScopedFeatureList feature_list;
  EnableWiggleCounting(feature_list);
  GetObserver()->set_call_base_update_selection_state(true);
  base::HistogramTester histogram_tester;

  GetObserver()->OnTextSelectionChanged(nullptr, u"Selected Text");
  SimulateMouseShake();

  // A widget bounds retry processes the same selection again.
  ReprocessPendingSelection(u"Selected Text");
  // So does Shift+Arrow when the selection doesn't change.
  SimulateKeyEvent(blink::WebInputEvent::Type::kKeyDown,
                   blink::WebInputEvent::kShiftKey, ui::VKEY_RIGHT);
  ASSERT_TRUE(base::test::RunUntil([&]() { return IsSelecting(); }));
  SimulateKeyEvent(blink::WebInputEvent::Type::kKeyUp,
                   blink::WebInputEvent::kNoModifiers, ui::VKEY_RIGHT);
  ASSERT_TRUE(base::test::RunUntil([&]() { return !IsSelecting(); }));

  task_environment()->FastForwardBy(base::Seconds(10));
  histogram_tester.ExpectUniqueSample("Glic.Wiggle.FollowedUp.LegacyShake",
                                      false, 1);
}

TEST_F(GlicSelectionObserverTest, NoFollowUpTrackingWithoutWiggleCounting) {
  // Counting is off by default, so selections aren't hashed.
  GetObserver()->OnTextSelectionChanged(nullptr, u"Selected Text");
  EXPECT_FALSE(HasFollowUpSelection());
}

TEST_F(GlicSelectionObserverTest, WiggleFollowedUpByOpeningThisTabsPanel) {
  base::test::ScopedFeatureList feature_list;
  EnableWiggleCounting(feature_list);

  FakeGlicSidePanelCoordinator side_panel_coordinator(&mock_tab());
  base::HistogramTester histogram_tester;

  SimulateMouseShake();

  // Closing or backgrounding doesn't count.
  side_panel_coordinator.SetState(GlicSidePanelCoordinator::State::kClosed);
  histogram_tester.ExpectTotalCount("Glic.Wiggle.FollowedUp.LegacyShake", 0);

  // Opening this tab's side panel counts.
  side_panel_coordinator.SetState(GlicSidePanelCoordinator::State::kShown);
  histogram_tester.ExpectUniqueSample("Glic.Wiggle.FollowedUp.LegacyShake",
                                      true, 1);

  // Re-showing an already-open panel after a tab switch doesn't count.
  SimulateMouseShake();
  side_panel_coordinator.SetState(
      GlicSidePanelCoordinator::State::kBackgrounded);
  side_panel_coordinator.SetState(GlicSidePanelCoordinator::State::kShown);
  task_environment()->FastForwardBy(base::Seconds(10));
  histogram_tester.ExpectBucketCount("Glic.Wiggle.FollowedUp.LegacyShake",
                                     false, 1);
}

TEST_F(GlicSelectionObserverTest,
       BaseIsSidePanelOpenReturnsFalseWithoutCoordinator) {
  EXPECT_FALSE(observer_->BaseIsSidePanelOpen());
}

TEST_F(GlicSelectionObserverTest, ShakeInvokesRegionCapture) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGlicShakeTrigger);
  profile()->GetPrefs()->SetBoolean(prefs::kGlicShakeTriggerEnabled, true);
  NavigateAndCommit(GURL("https://example.com/"));

  EXPECT_CALL(
      *mock_glic_service(),
      Invoke(AllOf(Property(&GlicInvokeOptions::GetInvocationSource,
                            mojom::InvocationSource::kCaptureRegionHotkey),
                   Field(&GlicInvokeOptions::wait_for_panel_open, true))))
      .Times(1);

  SimulateMouseShake();
}

TEST_F(GlicSelectionObserverTest,
       WillDiscardContentsRebindsWebContentsAndStaysRegistered) {
  auto* observer = GetObserver();
  ASSERT_EQ(GlicSelectionObserver::From(&mock_tab()), observer);

  observer->set_call_base_update_selection_state(true);
  observer->OnTextSelectionChanged(main_rfh(), u"Before discard");
  EXPECT_EQ(observer->GetSelectedFrame(), main_rfh());
  EXPECT_EQ(observer->GetSelectedText(), u"Before discard");

  // Queue an input event before discard to verify stale tasks are cancelled.
  blink::WebMouseEvent mouse_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down.button = blink::WebPointerProperties::Button::kLeft;
  observer->OnInputEvent(*GetRenderWidgetHost(), mouse_down,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);

  std::unique_ptr<content::WebContents> new_contents = CreateTestWebContents();
  content::WebContents* old_contents = web_contents();
  // Match `TabModel::DiscardContents()`: notify while `tab->GetContents()`
  // still returns `old_contents`, then swap `GetContents()`.
  will_discard_contents_callbacks_.Notify(&mock_tab(), old_contents,
                                          new_contents.get());
  ON_CALL(mock_tab(), GetContents()).WillByDefault(Return(new_contents.get()));
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_EQ(GlicSelectionObserver::From(&mock_tab()), observer);
  EXPECT_EQ(observer->web_contents(), new_contents.get());
  EXPECT_EQ(observer->GetSelectedFrame(), nullptr);
  EXPECT_TRUE(observer->GetSelectedText().empty());
  EXPECT_FALSE(IsSelecting());

  observer->OnTextSelectionChanged(new_contents->GetPrimaryMainFrame(),
                                   u"After discard");
  EXPECT_EQ(observer->GetSelectedFrame(), new_contents->GetPrimaryMainFrame());
  EXPECT_EQ(observer->GetSelectedText(), u"After discard");

  // Rebind back before `new_contents` is destroyed.
  will_discard_contents_callbacks_.Notify(&mock_tab(), new_contents.get(),
                                          old_contents);
  ON_CALL(mock_tab(), GetContents()).WillByDefault(Return(old_contents));
}

TEST_F(GlicSelectionObserverTest,
       SetHasSentSelectionContextClearedOnClickAway) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/true);

  observer->set_call_base_update_selection_state(true);

  content::RenderWidgetHost* rwh = GetRenderWidgetHost();
  ASSERT_TRUE(rwh);

  // Set selection context sent (e.g. from context menu invocation in editable
  // or non-editable field).
  observer->UpdateSelectionStateFromContextMenu(
      main_rfh(), u"Selected text context",
      GlicSelectionObserver::SelectionSource::kContextMenu);
  EXPECT_TRUE(observer->has_sent_selection_context());
  EXPECT_EQ(main_rfh(), observer->GetSelectedFrame());

  // Simulate left click down on the page (clicking away).
  blink::WebMouseEvent mouse_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down.button = blink::WebPointerProperties::Button::kLeft;
  mouse_down.click_count = 1;
  observer->OnInputEvent(*rwh, mouse_down,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  EXPECT_TRUE(base::test::RunUntil(
      [observer]() { return !observer->has_sent_selection_context(); }));

  // Verify that the selection context has been cleared and empty context sent.
  EXPECT_EQ(nullptr, observer->GetSelectedFrame());
  EXPECT_TRUE(sender.send_called());
  EXPECT_EQ(u"", *sender.last_sent_text());
}

TEST_F(GlicSelectionObserverTest,
       SetHasSentSelectionContextClearedOnTextSelectionChanged) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/true);

  observer->set_call_base_update_selection_state(true);

  observer->UpdateSelectionStateFromContextMenu(
      main_rfh(), u"Selected text context",
      GlicSelectionObserver::SelectionSource::kContextMenu);
  EXPECT_TRUE(observer->has_sent_selection_context());

  // Simulate keyboard/programmatic deselection.
  observer->OnTextSelectionChanged(nullptr, u"");

  // Verify that the selection context has been cleared and empty context sent.
  EXPECT_FALSE(observer->has_sent_selection_context());
  EXPECT_TRUE(sender.send_called());
  EXPECT_EQ(u"", *sender.last_sent_text());
}

TEST_F(GlicSelectionObserverTest,
       SetHasSentSelectionContextClearedOnUnshareablePageDeselection) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/true);

  observer->set_call_base_update_selection_state(true);

  // Navigate to an unshareable chrome:// URL.
  NavigateAndCommit(GURL("chrome://version"));

  observer->UpdateSelectionStateFromContextMenu(
      main_rfh(), u"Selected text context",
      GlicSelectionObserver::SelectionSource::kContextMenu);
  EXPECT_TRUE(observer->has_sent_selection_context());

  // Simulate deselection on unshareable page.
  observer->OnTextSelectionChanged(nullptr, u"");

  EXPECT_FALSE(observer->has_sent_selection_context());
  EXPECT_TRUE(sender.send_called());
  EXPECT_EQ(u"", *sender.last_sent_text());
}

TEST_F(GlicSelectionObserverTest,
       SetHasSentSelectionContextClearedOnPrimaryPageChanged) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/true);

  observer->set_call_base_update_selection_state(true);

  observer->UpdateSelectionStateFromContextMenu(
      main_rfh(), u"Selected text context",
      GlicSelectionObserver::SelectionSource::kContextMenu);
  EXPECT_TRUE(observer->has_sent_selection_context());

  // Navigate to a new primary page.
  NavigateAndCommit(GURL("https://example.com/page2"));

  // Verify that navigating cleared the selection context and notified the
  // panel.
  EXPECT_FALSE(observer->has_sent_selection_context());
  EXPECT_EQ(nullptr, observer->GetSelectedFrame());
  EXPECT_TRUE(sender.send_called());
  EXPECT_EQ(u"", *sender.last_sent_text());
}

TEST_F(GlicSelectionObserverTest,
       AutomaticContextMenuSelectionSyncsDedupesAndUpdatesFrame) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/true);
  observer->set_call_base_update_selection_state(true);

  NavigateAndCommit(GURL("https://example.com"));
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("child");
  ASSERT_TRUE(child_rfh);

  observer->UpdateSelectionStateFromContextMenu(
      main_rfh(), u"pressure",
      GlicSelectionObserver::SelectionSource::kAutomatic);
  EXPECT_EQ(main_rfh(), observer->GetSelectedFrame());
  EXPECT_EQ(u"pressure", observer->GetSelectedText());
  EXPECT_EQ(1, sender.send_count());
  EXPECT_EQ(u"pressure", *sender.last_sent_text());
  EXPECT_FALSE(observer->show_selection_affordance_called());

  // Selecting the same text in a different frame skips re-sending to the panel
  // while still refreshing the tracked frame token.
  observer->UpdateSelectionStateFromContextMenu(
      child_rfh, u"pressure",
      GlicSelectionObserver::SelectionSource::kAutomatic);
  EXPECT_EQ(child_rfh, observer->GetSelectedFrame());
  EXPECT_EQ(1, sender.send_count());

  observer->UpdateSelectionStateFromContextMenu(
      nullptr, u"pressure",
      GlicSelectionObserver::SelectionSource::kContextMenu);
  EXPECT_EQ(nullptr, observer->GetSelectedFrame());
}

TEST_F(GlicSelectionObserverTest,
       AutomaticContextMenuSelectionPromotesSkippedSentSelection) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/true);
  observer->set_call_base_update_selection_state(true);
  NavigateAndCommit(GURL("https://example.com"));

  observer->OnTextSelectionChanged(main_rfh(), u"ab");
  EXPECT_FALSE(observer->IsSelectionEligibleForDisplay());
  EXPECT_FALSE(observer->has_sent_selection_context());

  base::ScopedClosureRunner runner = observer->GetScopedSelectionContext();
  ASSERT_TRUE(runner);
  EXPECT_TRUE(observer->has_sent_selection_context());

  // Promoting the same skipped text via `kAutomatic` must not dedupe against
  // the scoped context, and must keep the selection eligible afterward.
  observer->UpdateSelectionStateFromContextMenu(
      main_rfh(), u"ab", GlicSelectionObserver::SelectionSource::kAutomatic);
  EXPECT_TRUE(observer->IsSelectionEligibleForDisplay());
  EXPECT_EQ(u"ab", ::selection::PageSelection::From(&mock_tab())->GetText());

  runner.RunAndReset();
  EXPECT_TRUE(observer->IsSelectionEligibleForDisplay());
  EXPECT_EQ(u"ab", ::selection::PageSelection::From(&mock_tab())->GetText());
}

TEST_F(GlicSelectionObserverTest, DismissUIClearsPendingSelection) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  content::RenderWidgetHost* rwh = GetRenderWidgetHost();
  ASSERT_TRUE(rwh);

  // Simulate MouseDown to start drag.
  blink::WebMouseEvent mouse_down_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down_event.button = blink::WebPointerProperties::Button::kLeft;
  observer->OnInputEvent(*rwh, mouse_down_event,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  ASSERT_TRUE(base::test::RunUntil([&]() { return IsSelecting(); }));

  // Selection changes during drag.
  observer->OnTextSelectionChanged(main_rfh(), u"Drag Selection");
  EXPECT_EQ(0, observer->update_count());
  EXPECT_EQ(nullptr, observer->GetSelectedFrame());

  // Dismiss UI (e.g. when a context menu opens).
  observer->DismissUI(GlicSelectionObserver::DismissReason::kExternal);

  // Simulate MouseUp. The pending selection should have been cleared.
  blink::WebMouseEvent mouse_up_event(
      blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_up_event.button = blink::WebPointerProperties::Button::kLeft;
  observer->OnInputEvent(*rwh, mouse_up_event,
                         content::RenderWidgetHost::InputEventObserver::
                             InputEventSource::kUnknown);
  ASSERT_TRUE(base::test::RunUntil([&]() { return !IsSelecting(); }));

  EXPECT_EQ(0, observer->update_count());
  EXPECT_EQ(nullptr, observer->GetSelectedFrame());
}

namespace {

optimization_guide::OptimizationMetadata MakeQuickAnswersMetadata(
    bool is_eligible) {
  optimization_guide::proto::QuickAnswersMetadata quick_answers_metadata;
  quick_answers_metadata.set_is_eligible(is_eligible);
  optimization_guide::OptimizationMetadata metadata;
  metadata.set_any_metadata(
      optimization_guide::AnyWrapProto(quick_answers_metadata));
  return metadata;
}

}  // namespace

class GlicSelectionObserverQuickAnswersTest : public GlicSelectionObserverTest {
 public:
  explicit GlicSelectionObserverQuickAnswersTest(
      bool enable_quick_answers_feature = true,
      bool create_optimization_guide_service = true)
      : enable_quick_answers_feature_(enable_quick_answers_feature),
        create_optimization_guide_service_(create_optimization_guide_service) {
    if (enable_quick_answers_feature_) {
      quick_answers_feature_list_.InitWithFeatures(
          {features::kGlicSelectionPrompt,
           features::kQuickAnswersSelectionSuggestions},
          {features::kSmartSelectionInlineCue});
    } else {
      quick_answers_feature_list_.InitWithFeatures(
          {features::kGlicSelectionPrompt},
          {features::kQuickAnswersSelectionSuggestions,
           features::kSmartSelectionInlineCue});
    }
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    auto factories = GlicSelectionObserverTest::GetTestingFactories();
    factories.emplace_back(
        OptimizationGuideKeyedServiceFactory::GetInstance(),
        base::BindRepeating(
            [](bool enable_quick_answers_feature,
               bool create_optimization_guide_service,
               content::BrowserContext* context)
                -> std::unique_ptr<KeyedService> {
              if (!create_optimization_guide_service) {
                return nullptr;
              }
              auto service = std::make_unique<
                  NiceMock<MockOptimizationGuideKeyedService>>();
              EXPECT_CALL(*service, RegisterOptimizationTypes(_))
                  .Times(AnyNumber());
              EXPECT_CALL(*service, RegisterOptimizationTypes(ElementsAre(
                                        optimization_guide::proto::
                                            OptimizationType::QUICK_ANSWERS)))
                  .Times(enable_quick_answers_feature ? 1 : 0);
              return service;
            },
            enable_quick_answers_feature_, create_optimization_guide_service_));
    return factories;
  }

  void SetUp() override {
    GlicSelectionObserverTest::SetUp();

    if (enable_quick_answers_feature_) {
      quick_answers_tool_ = std::make_unique<QuickAnswersTool>(mock_tab());
    }
    RecreateObserver();

    if (create_optimization_guide_service_) {
      ASSERT_TRUE(mock_optimization_guide());
      Mock::VerifyAndClearExpectations(mock_optimization_guide());
    } else {
      EXPECT_FALSE(mock_optimization_guide());
    }
  }

  void TearDown() override {
    observer_.reset();
    quick_answers_tool_.reset();
    GlicSelectionObserverTest::TearDown();
  }

 protected:
  MockOptimizationGuideKeyedService* mock_optimization_guide() {
    return static_cast<MockOptimizationGuideKeyedService*>(
        OptimizationGuideKeyedServiceFactory::GetForProfile(profile()));
  }

  void RecreateQuickAnswersToolAndObserver() {
    observer_.reset();
    quick_answers_tool_.reset();
    if (enable_quick_answers_feature_) {
      quick_answers_tool_ = std::make_unique<QuickAnswersTool>(mock_tab());
    }
    RecreateObserver();
  }

 private:
  bool enable_quick_answers_feature_;
  bool create_optimization_guide_service_;
  base::test::ScopedFeatureList quick_answers_feature_list_;
  std::unique_ptr<QuickAnswersTool> quick_answers_tool_;
};

class GlicSelectionObserverQuickAnswersDisabledTest
    : public GlicSelectionObserverQuickAnswersTest {
 public:
  GlicSelectionObserverQuickAnswersDisabledTest()
      : GlicSelectionObserverQuickAnswersTest(
            /*enable_quick_answers_feature=*/false) {}
};

class GlicSelectionObserverQuickAnswersNoServiceTest
    : public GlicSelectionObserverQuickAnswersTest {
 public:
  GlicSelectionObserverQuickAnswersNoServiceTest()
      : GlicSelectionObserverQuickAnswersTest(
            /*enable_quick_answers_feature=*/true,
            /*create_optimization_guide_service=*/false) {}
};

TEST_F(GlicSelectionObserverQuickAnswersDisabledTest,
       DoesNotQueryOptimizationGuideWhenFeatureDisabled) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  observer->set_call_base_update_selection_state(true);

  EXPECT_CALL(*mock_optimization_guide(),
              CanApplyOptimization(
                  _, optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
                  An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(0);

  NavigateAndCommit(GURL("https://example.com/page1"));

  observer->OnTextSelectionChanged(nullptr, u"Selected Text");
  task_environment()->FastForwardBy(base::Milliseconds(300));

  EXPECT_TRUE(observer->show_selection_affordance_called());
  EXPECT_EQ(u"Selected Text", *observer->last_affordance_text());
}

TEST_F(GlicSelectionObserverQuickAnswersTest,
       ShowsInlineCueWhenQuickAnswersEligible) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  observer->set_call_base_update_selection_state(true);

  const GURL url("https://example.com/eligible");
  EXPECT_CALL(
      *mock_optimization_guide(),
      CanApplyOptimization(
          url, optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
          An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(RunOnceCallback<2>(
          optimization_guide::OptimizationGuideDecision::kTrue,
          MakeQuickAnswersMetadata(/*is_eligible=*/true)));

  NavigateAndCommit(url);

  observer->OnTextSelectionChanged(nullptr, u"Selected Text");
  task_environment()->FastForwardBy(base::Milliseconds(300));

  EXPECT_TRUE(observer->show_selection_affordance_called());
  EXPECT_EQ(u"Selected Text", *observer->last_affordance_text());
}

TEST_F(GlicSelectionObserverQuickAnswersTest,
       SuppressesInlineCueWhenQuickAnswersIneligibleButSharesWithPanel) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  ScopedTestSender sender(mock_tab(), mock_bwi(), mock_glic_service(),
                          /*panel_showing=*/true);

  observer->set_call_base_update_selection_state(true);

  const GURL url("https://example.com/ineligible");
  EXPECT_CALL(
      *mock_optimization_guide(),
      CanApplyOptimization(
          url, optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
          An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(RunOnceCallback<2>(
          optimization_guide::OptimizationGuideDecision::kTrue,
          MakeQuickAnswersMetadata(/*is_eligible=*/false)));

  NavigateAndCommit(url);

  observer->OnTextSelectionChanged(nullptr, u"Selected Text");
  task_environment()->FastForwardBy(base::Milliseconds(300));

  EXPECT_FALSE(observer->show_selection_affordance_called());
  EXPECT_TRUE(sender.send_called());
  EXPECT_EQ(u"Selected Text", *sender.last_sent_text());
}

TEST_F(GlicSelectionObserverQuickAnswersTest,
       SuppressesInlineCueWhenDecisionIsFalseUnknownOrMissingMetadata) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  observer->set_call_base_update_selection_state(true);

  // Case 1: kFalse -> fail closed.
  const GURL url_false("https://example.com/false");
  EXPECT_CALL(
      *mock_optimization_guide(),
      CanApplyOptimization(
          url_false, optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
          An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(RunOnceCallback<2>(
          optimization_guide::OptimizationGuideDecision::kFalse,
          optimization_guide::OptimizationMetadata()));
  NavigateAndCommit(url_false);
  observer->OnTextSelectionChanged(nullptr, u"Text False");
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_FALSE(observer->show_selection_affordance_called());
  observer->Reset();
  observer->set_call_base_update_selection_state(true);

  // Case 2: kUnknown -> fail closed.
  const GURL url_unknown("https://example.com/unknown");
  EXPECT_CALL(*mock_optimization_guide(),
              CanApplyOptimization(
                  url_unknown,
                  optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
                  An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(RunOnceCallback<2>(
          optimization_guide::OptimizationGuideDecision::kUnknown,
          optimization_guide::OptimizationMetadata()));
  NavigateAndCommit(url_unknown);
  observer->OnTextSelectionChanged(nullptr, u"Text Unknown");
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_FALSE(observer->show_selection_affordance_called());
  observer->Reset();
  observer->set_call_base_update_selection_state(true);

  // Case 3: kTrue with absent QuickAnswersMetadata -> fail closed.
  const GURL url_missing_meta("https://example.com/missing-meta");
  EXPECT_CALL(*mock_optimization_guide(),
              CanApplyOptimization(
                  url_missing_meta,
                  optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
                  An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(RunOnceCallback<2>(
          optimization_guide::OptimizationGuideDecision::kTrue,
          optimization_guide::OptimizationMetadata()));
  NavigateAndCommit(url_missing_meta);
  observer->OnTextSelectionChanged(nullptr, u"Text Missing Meta");
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_FALSE(observer->show_selection_affordance_called());
}

TEST_F(GlicSelectionObserverQuickAnswersNoServiceTest,
       SuppressesInlineCueWhenOptimizationGuideServiceUnavailable) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  observer->set_call_base_update_selection_state(true);

  // Before any navigation commits -> fail closed.
  observer->OnTextSelectionChanged(nullptr, u"Before Nav");
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_FALSE(observer->show_selection_affordance_called());

  // After navigation commits without an OptimizationGuideKeyedService -> fail
  // closed.
  NavigateAndCommit(GURL("https://example.com/no-service"));
  observer->OnTextSelectionChanged(nullptr, u"After Nav");
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_FALSE(observer->show_selection_affordance_called());
}

TEST_F(GlicSelectionObserverQuickAnswersTest,
       SuppressesInlineCueWhileDecisionInFlightAndDoesNotShowWhenResolved) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  observer->set_call_base_update_selection_state(true);

  const GURL url("https://example.com/inflight-eligible");
  optimization_guide::OptimizationGuideDecisionCallback saved_callback;
  EXPECT_CALL(
      *mock_optimization_guide(),
      CanApplyOptimization(
          url, optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
          An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(MoveArg<2>(&saved_callback));

  NavigateAndCommit(url);
  ASSERT_TRUE(saved_callback);

  // Select text while decision is in-flight: cue should not be shown.
  observer->OnTextSelectionChanged(nullptr, u"Inflight Text");
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_FALSE(observer->show_selection_affordance_called());

  // Resolve decision as eligible: cue is not retroactively shown for the prior
  // selection, but subsequent selections on the page do show it.
  std::move(saved_callback)
      .Run(optimization_guide::OptimizationGuideDecision::kTrue,
           MakeQuickAnswersMetadata(/*is_eligible=*/true));
  EXPECT_FALSE(observer->show_selection_affordance_called());

  observer->OnTextSelectionChanged(nullptr, u"Subsequent Text");
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_TRUE(observer->show_selection_affordance_called());
  EXPECT_EQ(u"Subsequent Text", *observer->last_affordance_text());
}

TEST_F(GlicSelectionObserverQuickAnswersTest,
       SkipsFragmentNavigationAndRequeriesOnSameDocNavigation) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  observer->set_call_base_update_selection_state(true);

  const GURL url1("https://example.com/page1");
  const GURL url2("https://example.com/page2");

  EXPECT_CALL(
      *mock_optimization_guide(),
      CanApplyOptimization(
          url1, optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
          An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(RunOnceCallback<2>(
          optimization_guide::OptimizationGuideDecision::kTrue,
          MakeQuickAnswersMetadata(/*is_eligible=*/true)));

  NavigateAndCommit(url1);

  // Fragment-only same-document navigation should NOT trigger a new query.
  EXPECT_CALL(*mock_optimization_guide(),
              CanApplyOptimization(
                  _, optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
                  An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(0);
  auto fragment_nav = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com/page1#section"), main_rfh());
  fragment_nav->CommitSameDocument();
  Mock::VerifyAndClearExpectations(mock_optimization_guide());

  // Show the inline cue on /page1#section.
  observer->OnTextSelectionChanged(nullptr, u"Shown Selection");
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_TRUE(observer->show_selection_affordance_called());
  observer->Reset();
  observer->set_call_base_update_selection_state(true);

  // Same-document pushState navigation to /page2 DOES re-query and updates
  // eligibility for subsequent selections.
  EXPECT_CALL(
      *mock_optimization_guide(),
      CanApplyOptimization(
          url2, optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
          An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(RunOnceCallback<2>(
          optimization_guide::OptimizationGuideDecision::kTrue,
          MakeQuickAnswersMetadata(/*is_eligible=*/false)));

  auto push_state_nav =
      content::NavigationSimulator::CreateRendererInitiated(url2, main_rfh());
  push_state_nav->CommitSameDocument();

  observer->OnTextSelectionChanged(nullptr, u"Selection On Page 2");
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_FALSE(observer->show_selection_affordance_called());
}

TEST_F(GlicSelectionObserverQuickAnswersTest,
       IgnoresStaleCallbackAfterNavigationAndQueriesExistingUrlOnCreation) {
  auto* observer = GetObserver();
  ASSERT_TRUE(observer);

  observer->set_call_base_update_selection_state(true);

  const GURL url1("https://example.com/stale");
  const GURL url2("https://example.com/fresh");
  optimization_guide::OptimizationGuideDecisionCallback stale_callback;
  optimization_guide::OptimizationGuideDecisionCallback fresh_callback;

  EXPECT_CALL(
      *mock_optimization_guide(),
      CanApplyOptimization(
          url1, optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
          An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(MoveArg<2>(&stale_callback));
  EXPECT_CALL(
      *mock_optimization_guide(),
      CanApplyOptimization(
          url2, optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
          An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(MoveArg<2>(&fresh_callback));

  NavigateAndCommit(url1);
  NavigateAndCommit(url2);
  ASSERT_TRUE(stale_callback);
  ASSERT_TRUE(fresh_callback);

  // Fresh navigation resolves to eligible; stale navigation resolves to
  // ineligible afterwards and must be ignored.
  std::move(fresh_callback)
      .Run(optimization_guide::OptimizationGuideDecision::kTrue,
           MakeQuickAnswersMetadata(/*is_eligible=*/true));
  std::move(stale_callback)
      .Run(optimization_guide::OptimizationGuideDecision::kTrue,
           MakeQuickAnswersMetadata(/*is_eligible=*/false));

  observer->OnTextSelectionChanged(nullptr, u"Fresh Selection");
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_TRUE(observer->show_selection_affordance_called());
  EXPECT_EQ(u"Fresh Selection", *observer->last_affordance_text());

  // Recreating the tool and observer on a WebContents that already has a
  // committed URL should register QUICK_ANSWERS and query CanApplyOptimization
  // immediately.
  EXPECT_CALL(*mock_optimization_guide(),
              RegisterOptimizationTypes(ElementsAre(
                  optimization_guide::proto::OptimizationType::QUICK_ANSWERS)))
      .Times(1);
  EXPECT_CALL(
      *mock_optimization_guide(),
      CanApplyOptimization(
          url2, optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
          An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(RunOnceCallback<2>(
          optimization_guide::OptimizationGuideDecision::kTrue,
          MakeQuickAnswersMetadata(/*is_eligible=*/false)));

  RecreateQuickAnswersToolAndObserver();
  GetObserver()->set_call_base_update_selection_state(true);

  GetObserver()->OnTextSelectionChanged(nullptr, u"Recreated Selection");
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_FALSE(GetObserver()->show_selection_affordance_called());

  observer_.reset();
}

TEST_F(GlicSelectionObserverQuickAnswersTest,
       SmartSelectionInlineCueIgnoresQuickAnswersIneligibility) {
  base::test::ScopedFeatureList smart_selection_feature_list;
  smart_selection_feature_list.InitWithFeatures(
      {features::kSmartSelectionInlineCue}, {features::kGlicSelectionPrompt});

  auto* observer = GetObserver();
  ASSERT_TRUE(observer);
  observer->set_call_base_update_selection_state(true);

  const GURL url("https://example.com/msbb-off");
  EXPECT_CALL(
      *mock_optimization_guide(),
      CanApplyOptimization(
          url, optimization_guide::proto::OptimizationType::QUICK_ANSWERS,
          An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(RunOnceCallback<2>(
          optimization_guide::OptimizationGuideDecision::kUnknown,
          optimization_guide::OptimizationMetadata()));

  NavigateAndCommit(url);
  ASSERT_FALSE(QuickAnswersTool::From(&mock_tab())->IsEligible());

  observer->OnTextSelectionChanged(nullptr, u"Selected Text");

  EXPECT_TRUE(observer->show_selection_affordance_called());
  ASSERT_TRUE(observer->last_affordance_text().has_value());
  EXPECT_EQ(u"Selected Text", *observer->last_affordance_text());
}

namespace {

class StubSelectionActionPresenter
    : public text_selection::SelectionActionPresenter {
 public:
  void Show(tabs::TabInterface& tab,
            content::RenderFrameHost& source_frame,
            const gfx::Rect& anchor_rect_in_screen,
            const text_selection::SelectionAction& primary_action,
            const text_selection::ClassifiedSelection& selection) override {}
  void Hide() override {}
};

}  // namespace

// Initialized before `GlicSelectionObserverTest` constructs
// `content::BrowserTaskEnvironment` (and destroyed after it) to avoid TSan
// races with ThreadPool reads of `base::FeatureList` or the ICU timezone.
class ScopedEntityActionTestState {
 protected:
  ScopedEntityActionTestState() {
    scoped_feature_list_.InitWithFeatures(
        {text_selection::features::kTextSelectionActions,
         features::kGlicSelectionPrompt},
        {features::kQuickAnswersSelectionSuggestions,
         features::kSmartSelectionInlineCue});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::ScopedRestoreDefaultTimezone scoped_tz_{"America/Los_Angeles"};
};

class GlicSelectionObserverEntityActionTest
    : private ScopedEntityActionTestState,
      public GlicSelectionObserverTest {
 public:
  void SetUp() override {
    GlicSelectionObserverTest::SetUp();
    identity_test_env()->MakePrimaryAccountAvailable(
        "user@example.com", signin::ConsentLevel::kSignin);
    NavigateAndCommit(GURL("https://example.com/"));
    FocusWebContentsOnMainFrame();
    AttachFakeLocalFrame(main_rfh());
    helper_ = std::make_unique<text_selection::TextSelectionActionTabHelper>(
        mock_tab(), web_contents(), base::DoNothing(),
        std::make_unique<StubSelectionActionPresenter>());
    // Mirror `TabFeatures::Init()` ordering: helper before observer.
    RecreateObserver();
    ResetObserverSpy();
  }

  void TearDown() override {
    observer_.reset();
    helper_.reset();
    // Reply to any unanswered surrounding-text callbacks before tearing down
    // the Mojo pipes and fake receivers while `BrowserTaskEnvironment` is still
    // alive so `dcheck_always_on=true` builds see zero dropped responders.
    for (auto& fake_frame : fake_frames_) {
      while (fake_frame->has_pending_callback()) {
        fake_frame->Reply(u"", 0, 0);
      }
    }
    DeleteContents();
    fake_frames_.clear();
    GlicSelectionObserverTest::TearDown();
  }

  void NotifyWillDiscardContents(content::WebContents* old_contents,
                                 content::WebContents* new_contents) {
    will_discard_contents_callbacks_.Notify(&mock_tab(), old_contents,
                                            new_contents);
  }

 protected:
  text_selection::ManualSurroundingTextLocalFrame& AttachFakeLocalFrame(
      content::RenderFrameHost* rfh) {
    content::RenderFrameHostTester::For(rfh)->ResetLocalFrame();
    fake_frames_.push_back(
        std::make_unique<text_selection::ManualSurroundingTextLocalFrame>());
    fake_frames_.back()->Init(rfh->GetRemoteAssociatedInterfaces());
    return *fake_frames_.back();
  }

  text_selection::ManualSurroundingTextLocalFrame& main_fake_frame() {
    return *fake_frames_.front();
  }

  void ResetObserverSpy() {
    GetObserver()->Reset();
    GetObserver()->set_call_base_update_selection_state(true);
    GetObserver()->set_call_base_show_selection_affordance(true);
  }

  void NotifyHelperSelection(content::RenderFrameHost* rfh,
                             std::u16string_view text) {
    static_cast<content::WebContentsObserver*>(helper_.get())
        ->OnTextSelectionChanged(rfh, text);
  }

  void StartDeferredSelection(
      content::RenderFrameHost* rfh,
      text_selection::ManualSurroundingTextLocalFrame& fake_frame,
      const std::u16string& text) {
    ResetObserverSpy();
    NotifyHelperSelection(rfh, text);
    ASSERT_TRUE(helper_->IsClassificationInFlightForSelection(text));
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return fake_frame.has_pending_callback(); }));
    GetObserver()->OnTextSelectionChanged(rfh, text);
    ASSERT_TRUE(HasEntityClassificationSubscription(*GetObserver()));
    ASSERT_EQ(0, GetBoundsRetryCount(*GetObserver()));
    ResetObserverSpy();
  }

  void WaitForClassificationComplete(base::FunctionRef<void()> trigger) {
    base::RunLoop run_loop;
    base::CallbackListSubscription sub =
        helper_->RegisterClassificationCompleteCallback(run_loop.QuitClosure());
    trigger();
    // Quit right after the completion task finishes so `MOCK_TIME` does not
    // advance through delayed 100 ms `kNoBounds` retries before assertions run.
    run_loop.Run();
  }

  void CompleteClassification(const std::u16string& selected_text,
                              const std::u16string& surrounding_text,
                              uint32_t start,
                              uint32_t end) {
    ASSERT_TRUE(helper_->IsClassificationInFlightForSelection(selected_text));
    WaitForClassificationComplete(
        [&]() { main_fake_frame().Reply(surrounding_text, start, end); });
    ASSERT_FALSE(helper_->IsClassificationInFlightForSelection(selected_text));
  }

  std::unique_ptr<text_selection::TextSelectionActionTabHelper> helper_;
  std::vector<std::unique_ptr<text_selection::ManualSurroundingTextLocalFrame>>
      fake_frames_;
};

TEST_F(GlicSelectionObserverEntityActionTest,
       SuppressAffordanceClosesWithoutDismissalAndCancelsRetry) {
  ASSERT_NO_FATAL_FAILURE(
      StartDeferredSelection(main_rfh(), main_fake_frame(), u"hello world"));

  GetObserver()->SuppressAffordanceForEntityAction();
  EXPECT_EQ(1, GetObserver()->close_selection_affordance_count());
  EXPECT_FALSE(GetObserver()->dismiss_ui_called());
  EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));

  // A pending 100 ms `kNoBounds` retry is also canceled and does not re-enter
  // `UpdateSelectionState()` after suppression.
  helper_->SetPresenterForTesting(nullptr);
  ResetObserverSpy();
  GetObserver()->OnTextSelectionChanged(main_rfh(), u"hello world");
  ASSERT_EQ(1, GetBoundsRetryCount(*GetObserver()));
  const int updates_before = GetObserver()->update_count();

  GetObserver()->SuppressAffordanceForEntityAction();
  EXPECT_EQ(0, GetBoundsRetryCount(*GetObserver()));
  task_environment()->FastForwardBy(base::Milliseconds(200));
  EXPECT_EQ(updates_before, GetObserver()->update_count());
}

TEST_F(GlicSelectionObserverEntityActionTest,
       DefersNonEntityUntilClassificationCompletesAndResumes) {
  ASSERT_NO_FATAL_FAILURE(
      StartDeferredSelection(main_rfh(), main_fake_frame(), u"hello world"));

  // Restarting classification for the same text posts a completion notification
  // for the superseded sequence while the new request is still in flight; the
  // observer must retain its subscription until the active sequence finishes.
  WaitForClassificationComplete(
      [&]() { NotifyHelperSelection(main_rfh(), u"hello world"); });
  EXPECT_TRUE(HasEntityClassificationSubscription(*GetObserver()));
  EXPECT_FALSE(GetObserver()->show_selection_affordance_called());
  EXPECT_EQ(0, GetBoundsRetryCount(*GetObserver()));

  // Drain the superseded reply, then complete the active non-entity lookup.
  main_fake_frame().Reply(u"hello world", 0, 11);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return main_fake_frame().has_pending_callback(); }));
  ASSERT_NO_FATAL_FAILURE(
      CompleteClassification(u"hello world", u"hello world", 0, 11));
  EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));
  EXPECT_TRUE(GetObserver()->show_selection_affordance_called());
  EXPECT_EQ(u"hello world", GetObserver()->last_affordance_text());
  EXPECT_EQ(1, GetBoundsRetryCount(*GetObserver()));
}

TEST_F(GlicSelectionObserverEntityActionTest,
       AsyncResumeRespectsWindowTypeGate) {
  ASSERT_NO_FATAL_FAILURE(
      StartDeferredSelection(main_rfh(), main_fake_frame(), u"popup text"));
  ON_CALL(mock_bwi(), GetType())
      .WillByDefault(Return(BrowserWindowInterface::TYPE_POPUP));

  ASSERT_NO_FATAL_FAILURE(
      CompleteClassification(u"popup text", u"popup text", 0, 10));
  EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));
  EXPECT_FALSE(GetObserver()->show_selection_affordance_called());
  EXPECT_EQ(0, GetBoundsRetryCount(*GetObserver()));
}

TEST_F(GlicSelectionObserverEntityActionTest,
       EntityMatchSuppressesAndUsesCachedMatchFastPath) {
  ASSERT_NO_FATAL_FAILURE(
      StartDeferredSelection(main_rfh(), main_fake_frame(), u"3:00 PM CET"));

  ASSERT_NO_FATAL_FAILURE(CompleteClassification(
      u"3:00 PM CET", u"Join at 3:00 PM CET tomorrow.", 8, 19));
  EXPECT_TRUE(helper_->HasActiveEntityForSelection(u"3:00 PM CET"));
  EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));
  EXPECT_FALSE(GetObserver()->show_selection_affordance_called());
  EXPECT_EQ(0, GetBoundsRetryCount(*GetObserver()));

  // Cached-match fast path suppresses Glic immediately without subscribing or
  // calling `widget_controller_->Show()`.
  GetObserver()->OnTextSelectionChanged(main_rfh(), u"3:00 PM CET");
  EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));
  EXPECT_EQ(0, GetBoundsRetryCount(*GetObserver()));
}

TEST_F(GlicSelectionObserverEntityActionTest,
       DismissingInputCancelsDeferredShowBeforeCompletion) {
  ASSERT_NO_FATAL_FAILURE(
      StartDeferredSelection(main_rfh(), main_fake_frame(), u"3:00 PM CET"));

  // Dispatch in `TabFeatures` order: `helper_` resets to idle and posts
  // `NotifyClassificationComplete()` before `observer_` posts
  // `ProcessInputEvent()`.
  content::RenderWidgetHost* rwh = GetRenderWidgetHost();
  blink::WebMouseEvent mouse_down(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_down.button = blink::WebPointerProperties::Button::kLeft;
  const auto source =
      content::RenderWidgetHost::InputEventObserver::InputEventSource::kUnknown;
  bool classification_notified = false;
  base::CallbackListSubscription sub =
      helper_->RegisterClassificationCompleteCallback(
          base::BindRepeating([](bool* notified) { *notified = true; },
                              base::Unretained(&classification_notified)));
  static_cast<content::RenderWidgetHost::InputEventObserver*>(helper_.get())
      ->OnInputEvent(*rwh, mouse_down, source);
  GetObserver()->OnInputEvent(*rwh, mouse_down, source);
  EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return classification_notified && GetObserver()->dismiss_ui_called();
  }));
  EXPECT_FALSE(GetObserver()->show_selection_affordance_called());
  EXPECT_EQ(0, GetBoundsRetryCount(*GetObserver()));
}

TEST_F(GlicSelectionObserverEntityActionTest,
       VisibilityHideAndOccludeCancelDeferredShow) {
  for (content::Visibility visibility :
       {content::Visibility::HIDDEN, content::Visibility::OCCLUDED}) {
    ASSERT_NO_FATAL_FAILURE(
        StartDeferredSelection(main_rfh(), main_fake_frame(), u"plain text"));
    GetObserver()->OnVisibilityChanged(visibility);
    EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));

    ASSERT_NO_FATAL_FAILURE(
        CompleteClassification(u"plain text", u"plain text", 0, 10));
    EXPECT_FALSE(GetObserver()->show_selection_affordance_called());
    GetObserver()->OnVisibilityChanged(content::Visibility::VISIBLE);
  }
}

TEST_F(GlicSelectionObserverEntityActionTest,
       DismissUIContextMenuAndSelectionClearCancelDeferredShow) {
  ASSERT_NO_FATAL_FAILURE(
      StartDeferredSelection(main_rfh(), main_fake_frame(), u"dismiss text"));
  GetObserver()->DismissUI(GlicSelectionObserver::DismissReason::kExternal);
  EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));
  ASSERT_NO_FATAL_FAILURE(
      CompleteClassification(u"dismiss text", u"dismiss text", 0, 12));
  EXPECT_FALSE(GetObserver()->show_selection_affordance_called());

  ASSERT_NO_FATAL_FAILURE(
      StartDeferredSelection(main_rfh(), main_fake_frame(), u"menu text"));
  GetObserver()->UpdateSelectionStateFromContextMenu(
      main_rfh(), u"menu text",
      GlicSelectionObserver::SelectionSource::kContextMenu);
  EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));
  ASSERT_NO_FATAL_FAILURE(
      CompleteClassification(u"menu text", u"menu text", 0, 9));
  EXPECT_FALSE(GetObserver()->show_selection_affordance_called());

  ASSERT_NO_FATAL_FAILURE(
      StartDeferredSelection(main_rfh(), main_fake_frame(), u"clear text"));
  GetObserver()->OnTextSelectionChanged(main_rfh(), u"");
  EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));
  ASSERT_NO_FATAL_FAILURE(
      CompleteClassification(u"clear text", u"clear text", 0, 10));
  EXPECT_FALSE(GetObserver()->show_selection_affordance_called());
}

TEST_F(GlicSelectionObserverEntityActionTest,
       SubframeNavigationAndEditableFocusCancelDeferredShow) {
  ASSERT_NO_FATAL_FAILURE(
      StartDeferredSelection(main_rfh(), main_fake_frame(), u"editable text"));
  content::RenderFrameHostTester::For(main_rfh())
      ->SimulateFocusedElementChanged(/*is_editable_element=*/true,
                                      /*is_richly_editable_element=*/false);
  ASSERT_NO_FATAL_FAILURE(
      CompleteClassification(u"editable text", u"editable text", 0, 13));
  EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));
  EXPECT_FALSE(GetObserver()->show_selection_affordance_called());
  content::RenderFrameHostTester::For(main_rfh())
      ->SimulateFocusedElementChanged(/*is_editable_element=*/false,
                                      /*is_richly_editable_element=*/false);

  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://example.com/frame1"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("child"));
  ASSERT_NE(subframe, nullptr);
  FocusWebContentsOnFrame(subframe);
  text_selection::ManualSurroundingTextLocalFrame& sub_fake_frame =
      AttachFakeLocalFrame(subframe);
  ASSERT_NO_FATAL_FAILURE(
      StartDeferredSelection(subframe, sub_fake_frame, u"subframe text"));

  // A same-site subframe navigation does not trigger `PrimaryPageChanged()`, so
  // `OnEntityClassificationComplete()` must reject the stale document.
  WaitForClassificationComplete([&]() {
    EXPECT_NE(content::NavigationSimulator::NavigateAndCommitFromDocument(
                  GURL("https://example.com/frame2"), subframe),
              nullptr);
  });
  EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));
  EXPECT_FALSE(GetObserver()->show_selection_affordance_called());
  EXPECT_EQ(0, GetBoundsRetryCount(*GetObserver()));
}

TEST_F(GlicSelectionObserverEntityActionTest,
       WillDiscardContentsCancelsDeferredShow) {
  ASSERT_NO_FATAL_FAILURE(
      StartDeferredSelection(main_rfh(), main_fake_frame(), u"discard text"));

  content::WebContents* old_contents = web_contents();
  std::unique_ptr<content::WebContents> new_contents = CreateTestWebContents();
  base::ScopedClosureRunner restore_contents(base::BindOnce(
      [](GlicSelectionObserverEntityActionTest* test,
         content::WebContents* new_wc, content::WebContents* old_wc) {
        test->NotifyWillDiscardContents(new_wc, old_wc);
        ON_CALL(test->mock_tab(), GetContents()).WillByDefault(Return(old_wc));
      },
      base::Unretained(this), new_contents.get(), old_contents));
  NotifyWillDiscardContents(old_contents, new_contents.get());
  ON_CALL(mock_tab(), GetContents()).WillByDefault(Return(new_contents.get()));
  EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));

  ASSERT_NO_FATAL_FAILURE(
      CompleteClassification(u"discard text", u"discard text", 0, 12));
  EXPECT_FALSE(GetObserver()->show_selection_affordance_called());
}

TEST_F(GlicSelectionObserverEntityActionTest,
       NoPresenterSkipsDeferralAndDetachingPresenterResumes) {
  ASSERT_NO_FATAL_FAILURE(
      StartDeferredSelection(main_rfh(), main_fake_frame(), u"3:00 PM CET"));
  helper_->SetPresenterForTesting(nullptr);
  ASSERT_NO_FATAL_FAILURE(
      CompleteClassification(u"3:00 PM CET", u"Meet 3:00 PM CET", 5, 16));
  EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));
  EXPECT_TRUE(GetObserver()->show_selection_affordance_called());
  EXPECT_EQ(1, GetBoundsRetryCount(*GetObserver()));

  // Without a presenter attached, a new selection proceeds directly into
  // `widget_controller_->Show()` without subscribing.
  ResetObserverSpy();
  NotifyHelperSelection(main_rfh(), u"other text");
  ASSERT_TRUE(helper_->IsClassificationInFlightForSelection(u"other text"));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return main_fake_frame().has_pending_callback(); }));
  GetObserver()->OnTextSelectionChanged(main_rfh(), u"other text");
  EXPECT_FALSE(HasEntityClassificationSubscription(*GetObserver()));
  EXPECT_EQ(1, GetBoundsRetryCount(*GetObserver()));
}

}  // namespace glic

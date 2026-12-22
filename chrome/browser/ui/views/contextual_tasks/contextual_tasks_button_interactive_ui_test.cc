// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "base/location.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/test_mock_time_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/autocomplete/chrome_aim_eligibility_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_interface.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_ui_service_delegate.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/lens/lens_overlay_controller.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/contextual_tasks/contextual_tasks_close_tab_button.h"
#include "chrome/browser/ui/views/contextual_tasks/contextual_tasks_ephemeral_button_controller.h"
#include "chrome/browser/ui/views/contextual_tasks/contextual_tasks_ephemeral_button_utils.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/immersive_mode_tester.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_test_accessor.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_toolbar_button_menu_model.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions_container.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_pinned_toolbar_actions.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_tasks/public/contextual_task.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/host_override.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/lens/lens_overlay_dismissal_source.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/lens/lens_overlay_permission_utils.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/user_education/common/user_education_data.h"
#include "components/user_education/views/help_bubble_view.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/base/url_util.h"
#include "net/dns/mock_host_resolver.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/actions/action_id.h"
#include "ui/base/interaction/polling_state_observer.h"
#include "ui/base/interaction/state_observer.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/color/color_variant.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_animator.h"
#include "ui/compositor/layer_solid_color.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_state.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_separator.h"
#include "ui/views/layout/animating_layout_manager.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_MAC)
#include "ui/views/controls/menu/menu_cocoa_watcher_mac.h"
#endif

namespace {
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFirstTab);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSecondTab);

// Returns the per-action pinned toolbar button activation user action recorded
// for the Contextual Tasks button.
std::string GetContextualTasksPinnedActivationActionName() {
  return base::StrCat({"Actions.PinnedToolbarButtonActivation.",
                       actions::ActionIdMap::ActionIdToString(
                           kActionSidePanelShowContextualTasks)
                           .value()});
}

class TestingAimEligibilityService : public ChromeAimEligibilityService {
 public:
  explicit TestingAimEligibilityService(
      PrefService& pref_service,
      TemplateURLService* template_url_service)
      : ChromeAimEligibilityService(pref_service,
                                    template_url_service,
                                    /*url_loader_factory=*/nullptr,
                                    /*identity_manager=*/nullptr,
                                    /*configuration=*/{}),
        pref_service_(pref_service) {}

  ~TestingAimEligibilityService() override = default;

  bool IsAimEligible() const override {
    return is_aim_eligible_ &&
           ChromeAimEligibilityService::IsAimAllowedByPolicy(
               &pref_service_.get());
  }

  void SetIsAimEligible(bool eligible) {
    if (is_aim_eligible_ == eligible) {
      return;
    }
    is_aim_eligible_ = eligible;
    OnEligibilityResponseChanged();
  }

  bool IsFuseboxEligible() const override {
    return is_fusebox_eligible_ && IsAimEligible();
  }

  void SetIsFuseboxEligible(bool eligible) {
    if (is_fusebox_eligible_ == eligible) {
      return;
    }
    is_fusebox_eligible_ = eligible;
    OnEligibilityResponseChanged();
  }

  variations::VariationsService* GetVariationsService() const override {
    return nullptr;
  }

 private:
  bool is_aim_eligible_ = true;
  bool is_fusebox_eligible_ = true;
  const base::raw_ref<PrefService> pref_service_;
};

class FakeContextualTasksEligibilityManager
    : public contextual_tasks::ContextualTasksEligibilityManager {
 public:
  FakeContextualTasksEligibilityManager(
      PrefService* pref_service,
      signin::IdentityManager* identity_manager,
      AimEligibilityService* aim_eligibility_service)
      : ContextualTasksEligibilityManager(pref_service,
                                          identity_manager,
                                          aim_eligibility_service) {
    MaybeNotifyEligibilityChanged();
  }
  ~FakeContextualTasksEligibilityManager() override = default;

  void SetIsEligible(bool eligible) {
    if (mock_identity_eligible_ == eligible) {
      return;
    }
    mock_identity_eligible_ = eligible;
    MaybeNotifyEligibilityChanged();
  }

  bool IsEligibleWithoutIdentity() const override {
    if (aim_eligibility_service_ &&
        !aim_eligibility_service_->IsAimEligible()) {
      return false;
    }
    return true;
  }

  bool IsSidePanelAvailable() const override {
    return contextual_tasks::IsContextualTasksUIEnabled();
  }

 protected:
  bool CalculateEligibility() const override {
    if (aim_eligibility_service_ &&
        !aim_eligibility_service_->IsAimEligible()) {
      return false;
    }
    return mock_identity_eligible_;
  }

 private:
  bool mock_identity_eligible_ = false;
};

class TestingContextualTasksUiService
    : public contextual_tasks::ContextualTasksUiService {
 public:
  TestingContextualTasksUiService(
      Profile* profile,
      contextual_tasks::ContextualTasksService* contextual_tasks_service,
      signin::IdentityManager* identity_manager,
      AimEligibilityService* aim_eligibility_service)
      : ContextualTasksUiService(
            profile,
            std::make_unique<
                contextual_tasks::MockContextualTasksUiServiceDelegate>(),
            contextual_tasks_service,
            identity_manager,
            aim_eligibility_service,
            std::make_unique<FakeContextualTasksEligibilityManager>(
                profile->GetPrefs(),
                identity_manager,
                aim_eligibility_service),
            /*cookie_synchronizer=*/nullptr) {}
  ~TestingContextualTasksUiService() override = default;

  FakeContextualTasksEligibilityManager* GetFakeEligibilityManager() {
    return static_cast<FakeContextualTasksEligibilityManager*>(
        GetEligibilityManager());
  }
};
}  // namespace

template <typename T>
  requires std::derived_from<T, InProcessBrowserTest>
class ContextualTasksButtonInteractiveTestMixin : public T {
 public:
  template <typename... Args>
  explicit ContextualTasksButtonInteractiveTestMixin(Args&&... args)
      : T(std::forward<Args>(args)...) {}
  ~ContextualTasksButtonInteractiveTestMixin() override = default;

  void SetUpInProcessBrowserTestFixture() override {
    subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating([](content::BrowserContext* context) {
                  IdentityTestEnvironmentProfileAdaptor::
                      SetIdentityTestEnvironmentFactoriesOnBrowserContext(
                          context);

                  AimEligibilityServiceFactory::GetInstance()
                      ->SetTestingFactory(
                          context,
                          base::BindLambdaForTesting([](content::BrowserContext*
                                                            context) {
                            Profile* const profile =
                                Profile::FromBrowserContext(context);
                            return static_cast<std::unique_ptr<KeyedService>>(
                                std::make_unique<TestingAimEligibilityService>(
                                    *profile->GetPrefs(),
                                    TemplateURLServiceFactory::GetForProfile(
                                        profile)));
                          }));

                  contextual_tasks::ContextualTasksUiServiceFactory::
                      GetInstance()
                          ->SetTestingFactory(
                              context,
                              base::BindLambdaForTesting(
                                  [](content::BrowserContext* context) {
                                    Profile* profile =
                                        Profile::FromBrowserContext(context);
                                    return static_cast<
                                        std::unique_ptr<KeyedService>>(
                                        std::make_unique<
                                            TestingContextualTasksUiService>(
                                            profile,
                                            contextual_tasks::
                                                ContextualTasksServiceFactory::
                                                    GetForProfile(profile),
                                            IdentityManagerFactory::
                                                GetForProfile(profile),
                                            AimEligibilityServiceFactory::
                                                GetForProfile(profile)));
                                  }));
                }));
    T::SetUpInProcessBrowserTestFixture();
  }

  void SetUpOnMainThread() override {
    T::SetUpOnMainThread();
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(
            this->browser()->GetProfile());
    // These tests expect the contextual tasks button to start docked on the
    // leading edge of the toolbar, so align the contextual tasks side panel to
    // the left instead of relying on its default alignment.
    ScopedDictPrefUpdate(this->browser()->GetProfile()->GetPrefs(),
                         prefs::kSidePanelAlignmentOverrides)
        ->Set(SidePanelEntryIdToString(SidePanelEntryId::kContextualTasks),
              false);
  }

  void TearDownOnMainThread() override {
    identity_test_env_adaptor_.reset();
    T::TearDownOnMainThread();
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  PrefService* GetPrefService() {
    return this->browser()->GetProfile()->GetPrefs();
  }

  TestingContextualTasksUiService* GetTestingService() {
    return static_cast<TestingContextualTasksUiService*>(
        contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
            this->browser()->GetProfile()));
  }

  auto SignIntoEligibleAccount() {
    return this->Do([&]() {
      gfx::ScopedAnimationDurationScaleMode zero_duration(
          gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);
      if (!identity_test_env()->identity_manager()->HasPrimaryAccount(
              signin::ConsentLevel::kSignin)) {
        identity_test_env()->MakePrimaryAccountAvailable(
            "primary@example.com", signin::ConsentLevel::kSignin);
      }
      if (auto* toolbar_button_provider =
              ToolbarButtonProvider::From(this->browser())) {
        if (auto* avatar_button =
                toolbar_button_provider->GetAvatarToolbarButtonInterface()) {
          avatar_button->ClearActiveStateForTesting();
        }
      }
      GetTestingService()->GetFakeEligibilityManager()->SetIsEligible(true);
    });
  }

  auto SetMockCookieJarContainsPrimaryAccount(bool contains) {
    return this->Do([&, contains]() {
      GetTestingService()->GetFakeEligibilityManager()->SetIsEligible(contains);
    });
  }

  auto ClearPrimaryAccount() {
    return this->Do([&]() {
#if !BUILDFLAG(IS_CHROMEOS)
      identity_test_env()->ClearPrimaryAccount();
#endif
      GetTestingService()->GetFakeEligibilityManager()->SetIsEligible(false);
    });
  }

  content::WebContents* GetSidePanelWebContents() {
    auto* controller =
        contextual_tasks::ContextualTasksPanelController::From(this->browser());
    return controller->GetActiveWebContents();
  }

  contextual_tasks::ContextualTasksUiService* GetUiService() {
    return contextual_tasks::ContextualTasksUiServiceFactory::
        GetForBrowserContext(this->browser()->GetProfile());
  }

  auto SetIsAimEligible(bool eligible) {
    return this->Do([&, eligible]() {
      auto* service = static_cast<TestingAimEligibilityService*>(
          AimEligibilityServiceFactory::GetForProfile(
              this->browser()->GetProfile()));
      service->SetIsAimEligible(eligible);
      GetTestingService()->GetFakeEligibilityManager()->SetIsEligible(eligible);
    });
  }

  auto SetIsFuseboxEligible(bool eligible) {
    return this->Do([&, eligible]() {
      auto* service = static_cast<TestingAimEligibilityService*>(
          AimEligibilityServiceFactory::GetForProfile(
              this->browser()->GetProfile()));
      service->SetIsFuseboxEligible(eligible);
    });
  }

  GURL GetTestURL() {
    return this->embedded_test_server()->GetURL("example.com", "/title1.html");
  }

  contextual_tasks::ContextualTasksService* GetContextualTasksService() {
    return contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
        this->browser()->GetProfile());
  }

  template <typename SampleType>
  auto ExpectUniqueSample(
      std::string_view name,
      SampleType sample,
      base::HistogramBase::Count32 expected_bucket_count = 1,
      const base::Location& location = FROM_HERE) {
    return this
        ->Do([this, name = std::string(name), sample, expected_bucket_count,
              location]() {
          histogram_tester_.ExpectUniqueSample(
              name, sample, expected_bucket_count, location);
        })
        .SetDescription(base::StrCat({"ExpectUniqueSample(", name, ")"}));
  }

  auto ExpectTotalCount(std::string_view name,
                        base::HistogramBase::Count32 expected_count,
                        const base::Location& location = FROM_HERE) {
    return this
        ->Do([this, name = std::string(name), expected_count, location]() {
          histogram_tester_.ExpectTotalCount(name, expected_count, location);
        })
        .SetDescription(base::StrCat({"ExpectTotalCount(", name, ")"}));
  }

  // Checks whether the button's accessible node data reflects the expected
  // checked state.
  auto CheckButtonCheckedState(ui::ElementIdentifier button_id,
                               ax::mojom::CheckedState expected) {
    return this->CheckElement(
        button_id,
        [this](ui::TrackedElement* el) {
          if (auto* views_el = el->AsA<views::TrackedElementViews>()) {
            ui::AXNodeData data;
            views_el->view()->GetViewAccessibility().GetAccessibleNodeData(
                &data);
            return data.GetCheckedState();
          }
          // In WebUI toolbar mode, `ariaPressed` reflects
          // `IsActionHighlighted`.
          return PinnedActionTestAccessor(this->browser(),
                                          kActionSidePanelShowContextualTasks)
                         .IsHighlighted()
                     ? ax::mojom::CheckedState::kTrue
                     : ax::mojom::CheckedState::kFalse;
        },
        expected);
  }

 protected:
  base::HistogramTester histogram_tester_;

 private:
  base::CallbackListSubscription subscription_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
};

using ContextualTasksButtonInteractiveTestBase =
    ContextualTasksButtonInteractiveTestMixin<InteractiveBrowserTest>;

template <typename T>
  requires std::derived_from<T, InProcessBrowserTest>
class ContextualTasksEphemeralButtonInteractiveTestMixin
    : public ContextualTasksButtonInteractiveTestMixin<T> {
 public:
  using Base = ContextualTasksButtonInteractiveTestMixin<T>;

  template <typename... Args>
  explicit ContextualTasksEphemeralButtonInteractiveTestMixin(Args&&... args)
      : Base(std::forward<Args>(args)...) {}
  ~ContextualTasksEphemeralButtonInteractiveTestMixin() override = default;

  void SetUp() override {
    scoped_feature_list_.InitWithFeaturesAndParameters(GetEnabledFeatures(),
                                                       GetDisabledFeatures());
    Base::SetUp();
  }

  virtual std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() {
    return {
        {contextual_tasks::kContextualTasks,
         {{"ContextualTasksExpandButtonOptions", "toolbar-close-button"}}},
        {contextual_tasks::kContextualTasksEphemeralBrandedEntryPoint,
         {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}},
        {contextual_tasks::kContextualTasksHideCloseButtonInVerticalTabs, {}},
        {contextual_tasks::kEnableContextualTasksPinButtonInToolbar, {}},
        {contextual_tasks::kContextualTasksPinningV2, {}},
        {contextual_tasks::kContextualTasksEphemeralPinButtonRefactor, {}},
        {contextual_tasks::kContextualTasksPinnedButtonActiveIndicator, {}},
        {contextual_tasks::kContextualTasksEphemeralButtonContextMenu, {}}};
  }

  virtual std::vector<base::test::FeatureRef> GetDisabledFeatures() {
    return {contextual_tasks::kContextualTasksRearchitecture,
            contextual_tasks::kContextualTasksSidePanelRearchitecture};
  }

  // Side panel animations hide the timing windows that rapid clicks expose, so
  // tests that exercise those windows have to keep animations on.
  virtual bool ShouldDisableSidePanelAnimations() const { return true; }

  void SetUpOnMainThread() override {
    Base::SetUpOnMainThread();
#if BUILDFLAG(IS_MAC)
    views::MenuCocoaWatcherMac::SetNotificationFilterForTesting(
        views::MacNotificationFilter::IgnoreAllNotifications);
#endif
    this->host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(this->embedded_test_server()->Start());
    ui_test_utils::SetAndWaitForBounds(*this->browser(),
                                       gfx::Rect(0, 0, 1280, 800));
    BrowserView::GetBrowserViewForBrowser(this->browser())
        ->GetWidget()
        ->LayoutRootViewIfNecessary();
    if (auto* pinned_actions = ToolbarButtonProvider::From(this->browser())
                                   ->GetPinnedToolbarActions()) {
      if (auto* container = views::AsViewClass<PinnedToolbarActionsContainer>(
              pinned_actions->GetContainerView())) {
        container->GetAnimatingLayoutManager()->SetAnimationDuration(
            base::TimeDelta());
      }
    }
    if (ShouldDisableSidePanelAnimations()) {
      SidePanelUI::From(this->browser())->DisableAnimationsForTesting();
    }
  }

  void TearDownOnMainThread() override {
#if BUILDFLAG(IS_MAC)
    views::MenuCocoaWatcherMac::SetNotificationFilterForTesting(
        views::MacNotificationFilter::DontIgnoreNotifications);
#endif
    Base::TearDownOnMainThread();
  }

  auto ShowToolbarButtonContextMenu(ui::ElementIdentifier button_id) {
    return this->WithElement(button_id, [this](ui::TrackedElement* el) {
      if (auto* views_el = el->AsA<views::TrackedElementViews>()) {
        views::View* view = views_el->view();
        if (auto* container = views::AsViewClass<PinnedToolbarActionsContainer>(
                view->parent())) {
          container->GetAnimatingLayoutManager()->ResetLayout();
        }
        view->GetWidget()->LayoutRootViewIfNecessary();
        view->ShowContextMenu(view->GetBoundsInScreen().CenterPoint(),
                              ui::mojom::MenuSourceType::kMouse);
        return;
      }
      auto* pinned_actions = ToolbarButtonProvider::From(this->browser())
                                 ->GetPinnedToolbarActions();
      ASSERT_NE(pinned_actions, nullptr);
      static_cast<WebUIPinnedToolbarActions*>(pinned_actions)
          ->HandleContextMenu(toolbar_ui_api::mojom::ContextMenuType::
                                  kPinnedActionSidePanelShowContextualTasks,
                              el->GetScreenBounds(),
                              ui::mojom::MenuSourceType::kMouse);
    });
  }

  // Checks whether the ephemeral button shows its "side panel open" highlight.
  auto CheckEphemeralButtonHighlighted(bool expected) {
    return this->CheckResult(
        [this]() {
          return PinnedActionTestAccessor(this->browser(),
                                          kActionSidePanelShowContextualTasks)
              .IsHighlighted();
        },
        expected);
  }

  // Checks the ephemeral button's tooltip text.
  auto CheckEphemeralButtonTooltip(const std::u16string& expected) {
    return this->CheckResult(
        [this]() {
          return PinnedActionTestAccessor(this->browser(),
                                          kActionSidePanelShowContextualTasks)
              .GetTooltipText();
        },
        expected);
  }

  PinnedActionToolbarButton* GetViewsPinnedButton(actions::ActionId action_id) {
    auto* pinned_actions =
        ToolbarButtonProvider::From(this->browser())->GetPinnedToolbarActions();
    if (!pinned_actions) {
      return nullptr;
    }
    auto* container = views::AsViewClass<PinnedToolbarActionsContainer>(
        pinned_actions->GetContainerView());
    return container ? container->GetButtonFor(action_id) : nullptr;
  }

  auto CreateTaskForTab(int tab_index) {
    return this->Do([&, tab_index] {
      contextual_tasks::ContextualTask task =
          this->GetContextualTasksService()->CreateTask();
      content::WebContents* const web_contents =
          this->browser()->GetTabStripModel()->GetWebContentsAt(tab_index);
      SessionID session_id = sessions::SessionTabHelper::IdForTab(web_contents);
      this->GetContextualTasksService()->AssociateTabWithTask(task.GetTaskId(),
                                                              session_id);
      this->GetContextualTasksService()->UpdateThreadForTask(
          task.GetTaskId(), contextual_tasks::ThreadType::kAiMode,
          "test_server_id", std::nullopt, "Test Title");
    });
  }

  auto RemoveTaskFromTab(int tab_index) {
    return this->Do([&, tab_index] {
      content::WebContents* const web_contents =
          this->browser()->GetTabStripModel()->GetWebContentsAt(tab_index);
      SessionID session_id = sessions::SessionTabHelper::IdForTab(web_contents);
      std::optional<contextual_tasks::ContextualTask> task =
          this->GetContextualTasksService()->GetContextualTaskForTab(
              session_id);
      if (task.has_value()) {
        this->GetContextualTasksService()->DisassociateTabFromTask(
            task.value().GetTaskId(), session_id);
      }
    });
  }

  void ResetPinnedToolbarActionsLayoutIfAnimationsDisabled() {
    if (!ShouldDisableSidePanelAnimations()) {
      return;
    }
    if (auto* container = views::AsViewClass<PinnedToolbarActionsContainer>(
            ToolbarButtonProvider::From(this->browser())
                ->GetPinnedToolbarActions()
                ->GetContainerView())) {
      container->GetAnimatingLayoutManager()->ResetLayout();
    }
  }

  auto SimulateOpeningContextualTaskSidePanel() {
    return this->Do([&] {
      contextual_tasks::ContextualTasksPanelController::From(this->browser())
          ->Show();
      content::WebContents* side_panel_contents =
          contextual_tasks::ContextualTasksPanelController::From(
              this->browser())
              ->GetActiveWebContents();
      if (side_panel_contents) {
        contextual_tasks::GetWebUiInterface(side_panel_contents)
            ->SetIsAiPage(true);
      }
      ResetPinnedToolbarActionsLayoutIfAnimationsDisabled();
    });
  }

  auto SimulateClosingContextualTaskSidePanel() {
    return this->Do([&] {
      contextual_tasks::ContextualTasksPanelController::From(this->browser())
          ->Close();
      ResetPinnedToolbarActionsLayoutIfAnimationsDisabled();
    });
  }

  auto SimulateNavigateToAiPage() {
    return this->Do([&]() {
      auto* panel_controller =
          contextual_tasks::ContextualTasksPanelController::From(
              this->browser());
      if (std::optional<contextual_tasks::ContextualTask> task =
              panel_controller->GetCurrentTask()) {
        this->GetContextualTasksService()->UpdateThreadForTask(
            task->GetTaskId(), contextual_tasks::ThreadType::kAiMode,
            "test_server_id", std::nullopt, "Test Title");
      }
      content::WebContents* side_panel_contents =
          panel_controller->GetActiveWebContents();
      contextual_tasks::GetWebUiInterface(side_panel_contents)
          ->SetIsAiPage(true);
    });
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

using ContextualTasksEphemeralButtonInteractiveTest =
    ContextualTasksEphemeralButtonInteractiveTestMixin<InteractiveBrowserTest>;

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       ButtonShowsAfterSidePanelWasClosed) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CheckButtonCheckedState(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId,
          ax::mojom::CheckedState::kFalse));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       RightClickRemoveHidesEphemeralButtonUntilNextAdded) {
  base::UserActionTester user_action_tester;

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      // Open the ephemeral toolbar button's context menu and select
      // Unpin/Remove.
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SelectMenuItem(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "OpenContextMenu"));
        histogram_tester_.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.UserAction.OpenContextMenu",
            true, 1);
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "OpenContextMenu.CloseSidePanelOptionVisible"));
        histogram_tester_.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.UserAction."
            "OpenContextMenu.CloseSidePanelOptionVisible",
            true, 1);
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "OpenContextMenu.CloseSidePanelOptionHidden"));
        histogram_tester_.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.UserAction."
            "OpenContextMenu.CloseSidePanelOptionHidden",
            0);
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "RemoveByContextMenu"));
        histogram_tester_.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.UserAction."
            "RemoveByContextMenu",
            true, 1);
        histogram_tester_.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.ShownDuration", 1);
        histogram_tester_.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.ShownDuration."
            "RemovedByContextMenu",
            1);
      }),
      ExpectUniqueSample(
          "ContextualTasks.EphemeralToolbarButton."
          "OpenSidePanelCountPerSession",
          0, 1),
      ExpectUniqueSample(
          "ContextualTasks.ToolbarButton.OpenSidePanelCountPerSession", 0, 1),
      ExpectTotalCount(
          "ContextualTasks.PermanentToolbarButton."
          "OpenSidePanelCountPerSession",
          0),
      // Switching away and back keeps the ephemeral button removed.
      SelectTab(kTabStripElementId, 1), SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      // Starting a new task and opening/closing the side panel again adds the
      // next ephemeral button.
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CheckButtonCheckedState(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId,
          ax::mojom::CheckedState::kFalse));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       ButtonShowsWhenSignedOutAndFuseboxIneligible) {
  RunTestSequence(
      SetIsFuseboxEligible(false), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CheckButtonCheckedState(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId,
          ax::mojom::CheckedState::kFalse));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       ButtonVisibilityIsTiedToTab) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SelectTab(kTabStripElementId, 1),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       ButtonDoesNotShowOnNewTabOpenedFromClosedPanelTab) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        chrome::AddSelectedTabWithURL(browser(), GetTestURL(),
                                      ui::PAGE_TRANSITION_LINK);
      }),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SelectTab(kTabStripElementId, 0),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       RapidTabSwitchDuringButtonAnimationDoesNotCrash) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      // Switch tabs back and forth to ensure layer animations tear down cleanly
      // across active tab changes.
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SelectTab(kTabStripElementId, 1),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SelectTab(kTabStripElementId, 0),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SelectTab(kTabStripElementId, 1),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       HideButtonWhenNotAssociatedToTask) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      RemoveTaskFromTab(0),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      ExpectTotalCount("ContextualTasks.EphemeralToolbarButton.ShownDuration",
                       1),
      ExpectTotalCount(
          "ContextualTasks.EphemeralToolbarButton.ShownDuration."
          "TaskDisassociated",
          1),
      ExpectUniqueSample(
          "ContextualTasks.EphemeralToolbarButton."
          "OpenSidePanelCountPerSession",
          0, 1),
      ExpectUniqueSample(
          "ContextualTasks.ToolbarButton.OpenSidePanelCountPerSession", 0, 1),
      ExpectTotalCount(
          "ContextualTasks.PermanentToolbarButton."
          "OpenSidePanelCountPerSession",
          0));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       ButtonVisibilityNotTiedToAimEligibility) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SetIsFuseboxEligible(false),
      EnsurePresent(kPinnedToolbarActionShowSidePanelContextualTasksElementId));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       CloseButtonHiddenInVerticalTabs) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), CreateTaskForTab(0),
      SimulateOpeningContextualTaskSidePanel(), SimulateNavigateToAiPage(),
      // Ensure close button is visible in horizontal mode.
      EnsurePresent(
          ContextualTasksCloseTabButton::kContextualTasksCloseTabButton),
      // Switch to vertical tabs.
      Do([&]() {
        auto* controller =
            tabs::VerticalTabStripStateController::From(browser());
        CHECK(controller);
        controller->SetVerticalTabsEnabled(true);
      }),
      // Verify close button is hidden.
      EnsureNotPresent(
          ContextualTasksCloseTabButton::kContextualTasksCloseTabButton));
}

// Immersive fullscreen mode is only supported on ChromeOS and macOS.
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       CloseButtonHiddenInImmersiveMode) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), CreateTaskForTab(0),
      SimulateOpeningContextualTaskSidePanel(), SimulateNavigateToAiPage(),
      // Ensure close button is visible in non-immersive mode.
      EnsurePresent(
          ContextualTasksCloseTabButton::kContextualTasksCloseTabButton),
      // Switch to immersive mode.
      Do([&]() {
        auto* controller = ImmersiveModeController::From(browser());
        controller->SetEnabled(true);
      }),
      // Verify close button is hidden.
      EnsureNotPresent(
          ContextualTasksCloseTabButton::kContextualTasksCloseTabButton));
}
#endif

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       HideButtonWhenPinned) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      Check([&]() {
        return !ContextualTasksEphemeralButtonController::From(browser())
                    ->ShouldShowEphemeralButton();
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       ButtonDoesNotShowWhenActiveTaskInZeroState) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      // Create a task without a thread (zero state) for tab 0.
      Do([&] {
        contextual_tasks::ContextualTask task =
            GetContextualTasksService()->CreateTask();
        content::WebContents* const web_contents =
            browser()->GetTabStripModel()->GetWebContentsAt(0);
        SessionID session_id =
            sessions::SessionTabHelper::IdForTab(web_contents);
        GetContextualTasksService()->AssociateTabWithTask(task.GetTaskId(),
                                                          session_id);
      }),
      SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SimulateClosingContextualTaskSidePanel(),
      // Button should hide when the side panel is closed if the active task is
      // still in zero state (not showing results).
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       PinnedButtonVisibilityUpdatesOnEligibilityChange) {
  RunTestSequence(
      SignIntoEligibleAccount(), Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
        actions::ActionItem* action_item =
            actions::ActionManager::Get().FindAction(
                kActionSidePanelShowContextualTasks,
                BrowserActions::From(browser())->root_action_item());
        ASSERT_NE(action_item, nullptr);
        EXPECT_TRUE(action_item->GetVisible());
      }),
      SetIsFuseboxEligible(false), Do([&]() {
        actions::ActionItem* action_item =
            actions::ActionManager::Get().FindAction(
                kActionSidePanelShowContextualTasks,
                BrowserActions::From(browser())->root_action_item());
        ASSERT_NE(action_item, nullptr);
        EXPECT_FALSE(action_item->GetVisible());
      }),
      SetIsFuseboxEligible(true), Do([&]() {
        actions::ActionItem* action_item =
            actions::ActionManager::Get().FindAction(
                kActionSidePanelShowContextualTasks,
                BrowserActions::From(browser())->root_action_item());
        ASSERT_NE(action_item, nullptr);
        EXPECT_TRUE(action_item->GetVisible());
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       PressingEphemeralButtonFocusesSidePanel) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), CreateTaskForTab(0),
      SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(kSidePanelElementId), Check([&]() {
        auto* controller =
            contextual_tasks::ContextualTasksPanelController::From(browser());
        return controller && controller->IsPanelOpenForContextualTask();
      }),
      Check([&]() {
        content::WebContents* wc = GetSidePanelWebContents();
        return wc && wc->GetRenderWidgetHostView() &&
               wc->GetRenderWidgetHostView()->HasFocus();
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       PressingPinnedButtonFocusesSidePanel) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(kSidePanelElementId), Check([&]() {
        auto* controller =
            contextual_tasks::ContextualTasksPanelController::From(browser());
        return controller && controller->IsPanelOpenForContextualTask();
      }),
      Check([&]() {
        content::WebContents* wc = GetSidePanelWebContents();
        return wc && wc->GetRenderWidgetHostView() &&
               wc->GetRenderWidgetHostView()->HasFocus();
      }));
}

using ContextualTasksEphemeralButtonPromoInteractiveTestBase =
    ContextualTasksEphemeralButtonInteractiveTestMixin<
        InteractiveFeaturePromoTest>;

class ContextualTasksEphemeralButtonPinningV2PromoInteractiveTest
    : public ContextualTasksEphemeralButtonPromoInteractiveTestBase {
 public:
  ContextualTasksEphemeralButtonPinningV2PromoInteractiveTest()
      : ContextualTasksEphemeralButtonPromoInteractiveTestBase(
            UseDefaultTrackerAllowingPromos(
                {feature_engagement::
                     kIPHContextualTasksEphemeralToolbarButtonFeature,
                 feature_engagement::
                     kIPHSidePanelContextualTasksPinnableFeature})) {}
  ~ContextualTasksEphemeralButtonPinningV2PromoInteractiveTest() override =
      default;

  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksEphemeralButtonPromoInteractiveTestBase::
            GetEnabledFeatures();
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksPinningV2, {}});
    // The promos are anchored to the pinned toolbar action, so they only run
    // against the refactored button.
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksEphemeralPinButtonRefactor, {}});
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksPinnedButtonActiveIndicator, {}});
    return enabled_features;
  }

  void SetUpOnMainThread() override {
    ContextualTasksEphemeralButtonPromoInteractiveTestBase::SetUpOnMainThread();
    // Keep the pinned actions container wide enough to never overflow and skip
    // its layout animation so popped-out buttons show synchronously.
    ui_test_utils::SetAndWaitForBounds(*browser(), gfx::Rect(0, 0, 1280, 800));
    BrowserView::GetBrowserViewForBrowser(browser())
        ->GetWidget()
        ->LayoutRootViewIfNecessary();
    if (auto* pinned_actions =
            ToolbarButtonProvider::From(browser())->GetPinnedToolbarActions()) {
      if (auto* container = views::AsViewClass<PinnedToolbarActionsContainer>(
              pinned_actions->GetContainerView())) {
        container->GetAnimatingLayoutManager()->SetAnimationDuration(
            base::TimeDelta());
      }
    }
  }

  // Checks that the Lens overlay is covering the active tab, or is about to.
  auto CheckLensOverlayShowingOrInitializing() {
    return Check(
        [this]() {
          LensOverlayController* const overlay_controller =
              LensSearchController::From(browser()->GetActiveTabInterface())
                  ->lens_overlay_controller();
          return overlay_controller->IsOverlayShowing() ||
                 overlay_controller->IsOverlayInitializing();
        },
        "Lens overlay is showing or initializing");
  }
};

// Runs Pinning V2 scenarios against the pinned action popped out via
// kContextualTasksEphemeralPinButtonRefactor.
template <typename T>
class ContextualTasksPinningV2RefactorMixin : public T {
 public:
  using T::T;
  ~ContextualTasksPinningV2RefactorMixin() override = default;

  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        T::GetEnabledFeatures();
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksEphemeralPinButtonRefactor, {}});
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksPinnedButtonActiveIndicator, {}});
    return enabled_features;
  }

  std::vector<base::test::FeatureRef> GetDisabledFeatures() override {
    std::vector<base::test::FeatureRef> disabled_features =
        T::GetDisabledFeatures();
    std::erase(disabled_features,
               contextual_tasks::kContextualTasksEphemeralPinButtonRefactor);
    return disabled_features;
  }

  void SetUpOnMainThread() override {
    T::SetUpOnMainThread();
    // Keep the pinned actions container wide enough to never overflow and skip
    // its layout animation so popped-out buttons show synchronously.
    ui_test_utils::SetAndWaitForBounds(*this->browser(),
                                       gfx::Rect(0, 0, 1280, 800));
    BrowserView::GetBrowserViewForBrowser(this->browser())
        ->GetWidget()
        ->LayoutRootViewIfNecessary();
    if (auto* pinned_actions = ToolbarButtonProvider::From(this->browser())
                                   ->GetPinnedToolbarActions()) {
      if (auto* container = views::AsViewClass<PinnedToolbarActionsContainer>(
              pinned_actions->GetContainerView())) {
        container->GetAnimatingLayoutManager()->SetAnimationDuration(
            base::TimeDelta());
      }
    }
  }

  // The element acting as the ephemeral toolbar button.
  ui::ElementIdentifier EphemeralButtonId() const {
    return kPinnedToolbarActionShowSidePanelContextualTasksElementId;
  }

  // Checks whether the ephemeral button's accessible node data reflects the
  // expected checked state.
  auto CheckEphemeralButtonCheckedState(ax::mojom::CheckedState expected) {
    return this->CheckButtonCheckedState(EphemeralButtonId(), expected);
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonPinningV2PromoInteractiveTest,
    ShowsPromoOnSidePanelCloseNotOpen) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      // Finish the button's show animation while the side panel is still open
      // and verify the ephemeral promo is not requested on open.
      WithElement(kPinnedToolbarActionShowSidePanelContextualTasksElementId,
                  [](ui::TrackedElement* el) {
                    if (auto* views_el =
                            el->AsA<views::TrackedElementViews>()) {
                      views::View* view = views_el->view();
                      if (view->layer() && view->layer()->GetAnimator()) {
                        view->layer()->GetAnimator()->StopAnimating();
                      }
                    }
                  }),
      CheckPromoRequested(
          feature_engagement::kIPHContextualTasksEphemeralToolbarButtonFeature,
          false),
      EnsureNotPresent(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      // Closing the side panel transitions the button into the ephemeral state
      // and triggers the promo.
      SimulateClosingContextualTaskSidePanel(),
      WaitForPromo(
          feature_engagement::kIPHContextualTasksEphemeralToolbarButtonFeature),
      CheckView(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting,
          [](user_education::HelpBubbleView* bubble) {
            return bubble->arrow();
          },
          views::BubbleBorder::TOP_RIGHT),
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting));
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonPinningV2PromoInteractiveTest,
    AbortsPinningPromoWhenSidePanelCloses) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([this]() {
        BrowserUserEducationInterface::From(browser())->MaybeShowFeaturePromo(
            feature_engagement::kIPHSidePanelContextualTasksPinnableFeature);
      }),
      WaitForPromo(
          feature_engagement::kIPHSidePanelContextualTasksPinnableFeature),
      SimulateClosingContextualTaskSidePanel(),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      CheckPromoActive(
          feature_engagement::kIPHSidePanelContextualTasksPinnableFeature,
          false));
}

// When a task is active, the ephemeral button stays in the toolbar after the
// side panel closes, so the promo anchor remains. The promo must still be
// dismissed because it is only meaningful while the panel is showing.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonPinningV2PromoInteractiveTest,
    AbortsPinningPromoWhenSidePanelClosesAndButtonRemains) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([this]() {
        BrowserUserEducationInterface::From(browser())->MaybeShowFeaturePromo(
            feature_engagement::kIPHSidePanelContextualTasksPinnableFeature);
      }),
      WaitForPromo(
          feature_engagement::kIPHSidePanelContextualTasksPinnableFeature),
      SimulateClosingContextualTaskSidePanel(),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      CheckPromoActive(
          feature_engagement::kIPHSidePanelContextualTasksPinnableFeature,
          false),
      // The button itself should remain since the task is still active.
      EnsurePresent(kPinnedToolbarActionShowSidePanelContextualTasksElementId));
}

// Switching to another tab backgrounds the side panel entry; the pinning promo
// should be dismissed in that case too.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonPinningV2PromoInteractiveTest,
    AbortsPinningPromoWhenSidePanelIsBackgrounded) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([this]() {
        BrowserUserEducationInterface::From(browser())->MaybeShowFeaturePromo(
            feature_engagement::kIPHSidePanelContextualTasksPinnableFeature);
      }),
      WaitForPromo(
          feature_engagement::kIPHSidePanelContextualTasksPinnableFeature),
      SelectTab(kTabStripElementId, 1),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      CheckPromoActive(
          feature_engagement::kIPHSidePanelContextualTasksPinnableFeature,
          false));
}

// Reopening the side panel from any entry point while the collapsed ephemeral
// button's toast is showing dismisses the toast: the button is no longer in the
// state the toast describes. A click on the button itself is covered by
// ShowsPromoOnSidePanelCloseNotOpen.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonPinningV2PromoInteractiveTest,
    AbortsEphemeralPromoWhenSidePanelReopens) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), CreateTaskForTab(0),
      SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForPromo(
          feature_engagement::kIPHContextualTasksEphemeralToolbarButtonFeature),
      // Reopen through the panel controller rather than the button.
      SimulateOpeningContextualTaskSidePanel(),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      CheckPromoActive(
          feature_engagement::kIPHContextualTasksEphemeralToolbarButtonFeature,
          false),
      EnsurePresent(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CheckEphemeralButtonHighlighted(true));
}

// If the ephemeral button hides while its toast is showing (e.g. the task is
// disassociated), the toast loses its anchor and is dismissed with it.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonPinningV2PromoInteractiveTest,
    AbortsEphemeralPromoWhenButtonHides) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), CreateTaskForTab(0),
      SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForPromo(
          feature_engagement::kIPHContextualTasksEphemeralToolbarButtonFeature),
      RemoveTaskFromTab(0),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      CheckPromoActive(
          feature_engagement::kIPHContextualTasksEphemeralToolbarButtonFeature,
          false));
}

// If the ephemeral button hides again before it has settled in the toolbar
// (e.g. the task is disassociated right after the panel closes), the toast is
// never requested.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonPinningV2PromoInteractiveTest,
    EphemeralPromoNotRequestedWhenButtonHidesImmediately) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), CreateTaskForTab(0),
      SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(), RemoveTaskFromTab(0),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      // Let any posted promo request run.
      Do([]() { base::RunLoop().RunUntilIdle(); }),
      CheckPromoRequested(
          feature_engagement::kIPHContextualTasksEphemeralToolbarButtonFeature,
          false),
      EnsureNotPresent(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting));
}

// The toast is not shown on top of the Lens overlay: if the overlay starts
// opening right after the side panel collapses, the pending toast request is
// dropped. The toast is requested again the next time the side panel collapses
// without the overlay.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonPinningV2PromoInteractiveTest,
    EphemeralPromoNotRequestedWhileLensOverlayIsShowing) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), CreateTaskForTab(0),
      SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([this]() {
        // Allow the overlay to open without the permission dialog.
        PrefService* const prefs = browser()->GetProfile()->GetPrefs();
        prefs->SetBoolean(lens::prefs::kLensSharingPageScreenshotEnabled, true);
        prefs->SetBoolean(lens::prefs::kLensSharingPageContentEnabled, true);
        // Collapse the side panel and open the overlay in the same task, so
        // the overlay is already opening when the toast request runs.
        contextual_tasks::ContextualTasksPanelController::From(browser())
            ->Close();
        ResetPinnedToolbarActionsLayoutIfAnimationsDisabled();
        LensSearchController::From(browser()->GetActiveTabInterface())
            ->OpenLensOverlay(lens::LensOverlayInvocationSource::kAppMenu);
      }),
      CheckLensOverlayShowingOrInitializing(),
      // Let the posted toast request run. It was posted before the quit
      // closure below, so it has run by the time the loop exits.
      Do([]() {
        base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, run_loop.QuitClosure());
        run_loop.Run();
      }),
      CheckLensOverlayShowingOrInitializing(),
      EnsurePresent(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CheckPromoRequested(
          feature_engagement::kIPHContextualTasksEphemeralToolbarButtonFeature,
          false),
      EnsureNotPresent(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      // Once the overlay is gone, the next collapse shows the toast.
      Do([this]() {
        LensSearchController::From(browser()->GetActiveTabInterface())
            ->CloseLensSync(
                lens::LensOverlayDismissalSource::kOverlayCloseButton);
      }),
      SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForPromo(feature_engagement::
                       kIPHContextualTasksEphemeralToolbarButtonFeature));
}

// If the Lens overlay opens while the toast is already showing, the toast is
// dismissed so that it does not stay on top of the overlay. The button itself
// stays in the toolbar.
IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonPinningV2PromoInteractiveTest,
    AbortsEphemeralPromoWhenLensOverlayOpens) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), CreateTaskForTab(0),
      SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForPromo(
          feature_engagement::kIPHContextualTasksEphemeralToolbarButtonFeature),
      Do([this]() {
        // Allow the overlay to open without the permission dialog.
        PrefService* const prefs = browser()->GetProfile()->GetPrefs();
        prefs->SetBoolean(lens::prefs::kLensSharingPageScreenshotEnabled, true);
        prefs->SetBoolean(lens::prefs::kLensSharingPageContentEnabled, true);
        LensSearchController::From(browser()->GetActiveTabInterface())
            ->OpenLensOverlay(lens::LensOverlayInvocationSource::kAppMenu);
      }),
      CheckLensOverlayShowingOrInitializing(),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      CheckPromoActive(
          feature_engagement::kIPHContextualTasksEphemeralToolbarButtonFeature,
          false),
      // The toast was dismissed because the overlay opened, rather than by
      // timing out on its own.
      ExpectUniqueSample(
          base::StrCat(
              {"UserEducation.MessageAction.",
               feature_engagement::
                   kIPHContextualTasksEphemeralToolbarButtonFeature.name}),
          user_education::FeaturePromoClosedReason::kAbortedByFeature),
      EnsurePresent(kPinnedToolbarActionShowSidePanelContextualTasksElementId));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       ButtonHidesOnContextualTasksPage) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      NavigateWebContents(kFirstTab, GURL(chrome::kChromeUIContextualTasksURL)),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Check([this]() {
        content::WebContents* const web_contents =
            browser()->GetTabStripModel()->GetWebContentsAt(0);
        SessionID session_id =
            sessions::SessionTabHelper::IdForTab(web_contents);
        return !GetContextualTasksService()
                    ->GetContextualTaskForTab(session_id)
                    .has_value();
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       NavigatingWhileSidePanelOpenDoesNotDisassociateTab) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      NavigateWebContents(
          kFirstTab,
          embedded_test_server()->GetURL("example.com", "/title2.html")),
      Check([this]() {
        content::WebContents* const web_contents =
            browser()->GetTabStripModel()->GetWebContentsAt(0);
        SessionID session_id =
            sessions::SessionTabHelper::IdForTab(web_contents);
        return GetContextualTasksService()
            ->GetContextualTaskForTab(session_id)
            .has_value();
      }),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CheckButtonCheckedState(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId,
          ax::mojom::CheckedState::kFalse));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       LogsEphemeralMetricsOnToolbarButtonShown) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(2, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.Shown"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.Shown", true, 2);
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.Shown."
                         "ActivePanelCollapsed"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.Shown.ActivePanelCollapsed",
            true, 1);
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       LogsEphemeralMetricsOnToolbarButtonPress) {
  base::UserActionTester user_action_tester;
  base::SimpleTestTickClock tick_clock;

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      Do([&]() {
        if (auto* controller =
                ContextualTasksEphemeralButtonController::From(browser())) {
          controller->SetTickClockForTesting(&tick_clock);
        }
      }),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "OpenSidePanel"));
        histogram_tester_.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.UserAction.OpenSidePanel",
            true, 1);
        histogram_tester_.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.ShownDuration", 1);
        histogram_tester_.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.ShownDuration.Clicked", 1);
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "OpenSidePanel"));
      }),
      ExpectTotalCount(
          "ContextualTasks.EphemeralToolbarButton."
          "OpenSidePanelCountPerSession",
          0),
      // First reopen: closed within 3 seconds (1s) -> RapidToggle.
      Do([&]() { tick_clock.Advance(base::Seconds(1)); }),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      // Second reopen: stays open for >= 3 seconds (4s) -> SustainedOpen.
      Do([&]() { tick_clock.Advance(base::Seconds(4)); }),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      RemoveTaskFromTab(0),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        if (auto* controller =
                ContextualTasksEphemeralButtonController::From(browser())) {
          controller->SetTickClockForTesting(nullptr);
        }
      }),
      ExpectUniqueSample(
          "ContextualTasks.EphemeralToolbarButton."
          "OpenSidePanelCountPerSession",
          2, 1),
      ExpectUniqueSample(
          "ContextualTasks.EphemeralToolbarButton."
          "OpenSidePanelCountPerSession.RapidToggle",
          1, 1),
      ExpectUniqueSample(
          "ContextualTasks.EphemeralToolbarButton."
          "OpenSidePanelCountPerSession.SustainedOpen",
          1, 1),
      ExpectUniqueSample(
          "ContextualTasks.ToolbarButton.OpenSidePanelCountPerSession", 2, 1),
      ExpectUniqueSample(
          "ContextualTasks.ToolbarButton.OpenSidePanelCountPerSession."
          "RapidToggle",
          1, 1),
      ExpectUniqueSample(
          "ContextualTasks.ToolbarButton.OpenSidePanelCountPerSession."
          "SustainedOpen",
          1, 1),
      ExpectTotalCount(
          "ContextualTasks.PermanentToolbarButton."
          "OpenSidePanelCountPerSession",
          0));
}

class ContextualTasksEphemeralButtonPinningV2InteractiveTest
    : public ContextualTasksEphemeralButtonInteractiveTest {
 public:
  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksEphemeralButtonInteractiveTest::GetEnabledFeatures();
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksPinningV2, {}});
    return enabled_features;
  }

  auto SetContextualTasksRightAligned(bool right_aligned) {
    return Do([this, right_aligned]() {
      ScopedDictPrefUpdate(browser()->GetProfile()->GetPrefs(),
                           prefs::kSidePanelAlignmentOverrides)
          ->Set("kContextualTasks", right_aligned);
      browser()->GetProfile()->GetPrefs()->SetBoolean(
          prefs::kSidePanelHorizontalAlignment, right_aligned);
    });
  }
};

using ContextualTasksPinningV2RefactorInteractiveTest =
    ContextualTasksPinningV2RefactorMixin<
        ContextualTasksEphemeralButtonPinningV2InteractiveTest>;

IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2RefactorInteractiveTest,
                       EphemeralButtonDoesNotShowInIncognito) {
  BrowserWindowInterface* const incognito_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  SidePanelUI::From(incognito_browser)->DisableAnimationsForTesting();

  auto* const incognito_service =
      contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
          incognito_browser->GetProfile());
  ASSERT_NE(incognito_service, nullptr);
  auto* const incognito_ephemeral_controller =
      ContextualTasksEphemeralButtonController::From(incognito_browser);
  ASSERT_NE(incognito_ephemeral_controller, nullptr);
  auto* const incognito_panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(incognito_browser);
  ASSERT_NE(incognito_panel_controller, nullptr);

  content::WebContents* const web_contents =
      incognito_browser->GetActiveTabInterface()->GetContents();
  const SessionID session_id =
      sessions::SessionTabHelper::IdForTab(web_contents);

  contextual_tasks::ContextualTask task = incognito_service->CreateTask();
  incognito_service->AssociateTabWithTask(task.GetTaskId(), session_id);
  incognito_service->UpdateThreadForTask(
      task.GetTaskId(), contextual_tasks::ThreadType::kAiMode, "test_server_id",
      std::nullopt, "Test Title");

  incognito_panel_controller->Show();
  EXPECT_FALSE(incognito_ephemeral_controller->ShouldShowEphemeralButton());

  incognito_panel_controller->Close();
  EXPECT_FALSE(incognito_ephemeral_controller->ShouldShowEphemeralButton());

  RunTestSequence(
      InContext(BrowserView::GetBrowserViewForBrowser(incognito_browser)
                    ->GetElementContext(),
                EnsureNotPresent(EphemeralButtonId())));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2RefactorInteractiveTest,
                       ButtonShowsAndHighlightsWhileSidePanelIsOpen) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;
  const std::u16string expected_open_tooltip = l10n_util::GetStringUTF16(
      contextual_tasks::GetContextualTasksPinningStringId(
          IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CLOSE_TOOL_TIP));
  const std::u16string expected_closed_tooltip = l10n_util::GetStringUTF16(
      contextual_tasks::GetContextualTasksPinningStringId(
          IDS_CONTEXTUAL_TASKS_SIDE_PANEL_REOPEN_TOOL_TIP));

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), EnsureNotPresent(EphemeralButtonId()),
      CreateTaskForTab(0), EnsureNotPresent(EphemeralButtonId()),
      SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(EphemeralButtonId()), Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.Shown."
                         "ActivePanelOpen"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.Shown.ActivePanelOpen",
            true, 1);
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.Shown."
                         "ActivePanelCollapsed"));
        histogram_tester.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.Shown.ActivePanelCollapsed",
            0);
      }),
      CheckEphemeralButtonHighlighted(true),
      CheckEphemeralButtonCheckedState(ax::mojom::CheckedState::kTrue),
      CheckEphemeralButtonTooltip(expected_open_tooltip),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(EphemeralButtonId()), Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.Shown."
                         "ActivePanelCollapsed"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.Shown.ActivePanelCollapsed",
            true, 1);
      }),
      CheckEphemeralButtonHighlighted(false),
      CheckEphemeralButtonCheckedState(ax::mojom::CheckedState::kFalse),
      CheckEphemeralButtonTooltip(expected_closed_tooltip),
      PressButton(EphemeralButtonId()), Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "OpenSidePanel"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.UserAction.OpenSidePanel",
            true, 1);
        EXPECT_EQ(2, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.Shown."
                         "ActivePanelOpen"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.Shown.ActivePanelOpen",
            true, 2);
        histogram_tester.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.ShownDuration", 1);
        histogram_tester.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.ShownDuration.Clicked", 1);
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "OpenSidePanel"));
      }),
      EnsurePresent(EphemeralButtonId()), CheckEphemeralButtonHighlighted(true),
      CheckEphemeralButtonCheckedState(ax::mojom::CheckedState::kTrue),
      CheckEphemeralButtonTooltip(expected_open_tooltip),
      PressButton(EphemeralButtonId()), Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "CloseSidePanel"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.UserAction.CloseSidePanel",
            true, 1);
        EXPECT_EQ(2, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.Shown."
                         "ActivePanelCollapsed"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.Shown.ActivePanelCollapsed",
            true, 2);
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "CloseSidePanel"));
      }),
      EnsurePresent(EphemeralButtonId()),
      CheckEphemeralButtonHighlighted(false),
      CheckEphemeralButtonCheckedState(ax::mojom::CheckedState::kFalse),
      CheckEphemeralButtonTooltip(expected_closed_tooltip));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2RefactorInteractiveTest,
                       ButtonShowsWhileSidePanelIsOpenWithoutPreexistingTask) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), EnsureNotPresent(EphemeralButtonId()),
      SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(EphemeralButtonId()), CheckEphemeralButtonHighlighted(true));
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonPinningV2InteractiveTest,
    LensOverlayEntryPointHighlightsPinButtonInsteadOfLensButton) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), Do([&]() {
        contextual_tasks::ContextualTasksPanelController::From(browser())->Show(
            /*transition_from_tab=*/false,
            omnibox::ChromeAimEntryPoint::
                DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
      }),
      // When unpinned, the ephemeral pin button should be shown and
      // highlighted, and the Lens toolbar button must not be highlighted.
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CheckEphemeralButtonHighlighted(true), Check([&]() {
        auto* pinned_actions =
            ToolbarButtonProvider::From(browser())->GetPinnedToolbarActions();
        return pinned_actions && !pinned_actions->IsActionHighlighted(
                                     kActionSidePanelShowLensOverlayResults);
      }),
      SimulateClosingContextualTaskSidePanel(),
      CheckEphemeralButtonHighlighted(false),
      // Pin the Contextual Tasks button permanently and reopen from the Lens
      // entry point via InitSidePanelWithGhostLoader (which runs when a closed
      // side panel still holds cached WebContents): the side panel should
      // reopen and the permanent pin button should be highlighted instead of
      // the Lens toolbar button.
      Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
        contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
            browser()->GetProfile())
            ->InitSidePanelWithGhostLoader(
                browser(), browser()->GetActiveTabInterface(), nullptr,
                omnibox::ChromeAimEntryPoint::
                    DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
      }),
      Check([&]() {
        auto* pinned_actions =
            ToolbarButtonProvider::From(browser())->GetPinnedToolbarActions();
        return pinned_actions &&
               pinned_actions->IsActionHighlighted(
                   kActionSidePanelShowContextualTasks) &&
               !pinned_actions->IsActionHighlighted(
                   kActionSidePanelShowLensOverlayResults);
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonInteractiveTest,
                       LogsPermanentMetricsOnToolbarButtonPress) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "OpenSidePanel"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.PermanentToolbarButton.UserAction.OpenSidePanel",
            true, 1);
        histogram_tester.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.ShownDuration", 0);
        histogram_tester.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.ShownDuration.Clicked", 0);
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "OpenSidePanel"));
      }),
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "CloseSidePanel"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.PermanentToolbarButton.UserAction.CloseSidePanel",
            true, 1);
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "CloseSidePanel"));
      }));
}

class ContextualTasksEphemeralButtonCobrowseDisabledInteractiveTest
    : public ContextualTasksButtonInteractiveTestBase {
 public:
  void SetUp() override {
    scoped_feature_list_.InitWithFeaturesAndParameters(GetEnabledFeatures(),
                                                       GetDisabledFeatures());
    InteractiveBrowserTest::SetUp();
  }

  virtual std::vector<base::test::FeatureRef> GetDisabledFeatures() {
    return {contextual_tasks::kContextualTasks,
            contextual_tasks::kContextualTasksRearchitecture,
            contextual_tasks::kContextualTasksSidePanelRearchitecture};
  }

  virtual std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() {
    return {{contextual_tasks::kContextualTasksEphemeralBrandedEntryPoint,
             {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}}},
            {contextual_tasks::kEnableContextualTasksPinButtonInToolbar, {}},
            {contextual_tasks::kContextualTasksPinningV2, {}},
            {contextual_tasks::kContextualTasksEphemeralPinButtonRefactor, {}}};
  }

  void SetUpOnMainThread() override {
    ContextualTasksButtonInteractiveTestBase::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    ui_test_utils::SetAndWaitForBounds(*browser(), gfx::Rect(0, 0, 1280, 800));
    BrowserView::GetBrowserViewForBrowser(browser())
        ->GetWidget()
        ->LayoutRootViewIfNecessary();
    if (auto* pinned_actions =
            ToolbarButtonProvider::From(browser())->GetPinnedToolbarActions()) {
      if (auto* container = views::AsViewClass<PinnedToolbarActionsContainer>(
              pinned_actions->GetContainerView())) {
        container->GetAnimatingLayoutManager()->SetAnimationDuration(
            base::TimeDelta());
      }
    }
    SidePanelUI::From(browser())->DisableAnimationsForTesting();
  }

  auto CreateTaskForTab(int tab_index) {
    return Do([this, tab_index] {
      tabs::TabInterface* tab =
          browser()->GetTabStripModel()->GetTabAtIndex(tab_index);
      contextual_tasks::ContextualTask task =
          GetContextualTasksService()->CreateTask();
      GetContextualTasksService()->AssociateTabWithTask(
          task.GetTaskId(),
          sessions::SessionTabHelper::IdForTab(tab->GetContents()));
      GetContextualTasksService()->UpdateThreadForTask(
          task.GetTaskId(), contextual_tasks::ThreadType::kAiMode,
          "test_server_id", std::nullopt, "Test Title");
    });
  }

  auto SimulateOpeningContextualTaskSidePanel() {
    return Do([&] {
      contextual_tasks::ContextualTasksPanelController::From(browser())->Show();
      content::WebContents* side_panel_contents =
          contextual_tasks::ContextualTasksPanelController::From(browser())
              ->GetActiveWebContents();
      if (side_panel_contents) {
        contextual_tasks::GetWebUiInterface(side_panel_contents)
            ->SetIsAiPage(true);
      }
    });
  }

  auto SimulateClosingContextualTaskSidePanel() {
    return Do([&] {
      contextual_tasks::ContextualTasksPanelController::From(browser())
          ->Close();
    });
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonCobrowseDisabledInteractiveTest,
    ShowsEphemeralButtonWhenCobrowseDisabled) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CheckButtonCheckedState(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId,
          ax::mojom::CheckedState::kFalse));
}

class ContextualTasksEphemeralButtonCobrowseDisabledPinningV2InteractiveTest
    : public ContextualTasksEphemeralButtonCobrowseDisabledInteractiveTest {
 public:
  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksEphemeralButtonCobrowseDisabledInteractiveTest::
            GetEnabledFeatures();
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksPinningV2, {}});
    return enabled_features;
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonCobrowseDisabledPinningV2InteractiveTest,
    PermanentPinButtonTogglesExistingTaskAndOpensZeroStateWhenNone) {
  base::Uuid initial_task_id;
  base::Uuid resumed_task_id;
  base::Uuid pinned_resumed_task_id;
  base::Uuid new_task_id;

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      // Create initial task and open side panel.
      CreateTaskForTab(0), Do([&]() {
        tabs::TabInterface* tab =
            browser()->GetTabStripModel()->GetTabAtIndex(0);
        initial_task_id =
            GetContextualTasksService()
                ->GetContextualTaskForTab(
                    sessions::SessionTabHelper::IdForTab(tab->GetContents()))
                ->GetTaskId();
      }),
      SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      // Pressing the ephemeral button resumes the original task.
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        tabs::TabInterface* tab =
            browser()->GetTabStripModel()->GetTabAtIndex(0);
        resumed_task_id =
            GetContextualTasksService()
                ->GetContextualTaskForTab(
                    sessions::SessionTabHelper::IdForTab(tab->GetContents()))
                ->GetTaskId();
        EXPECT_EQ(initial_task_id, resumed_task_id);
      }),
      SimulateClosingContextualTaskSidePanel(),
      // Pin to toolbar and press permanent button: should toggle existing task
      // open because tab 0 already has an associated session.
      Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      // Pinning replaces the popped-out ephemeral button with a separate
      // pinned button. Let the old button finish being removed so the presses
      // below target the pinned one.
      Do([&]() {
        if (auto* container = views::AsViewClass<PinnedToolbarActionsContainer>(
                ToolbarButtonProvider::From(browser())
                    ->GetPinnedToolbarActions()
                    ->GetContainerView())) {
          container->GetAnimatingLayoutManager()->ResetLayout();
        }
        BrowserView::GetBrowserViewForBrowser(browser())
            ->GetWidget()
            ->LayoutRootViewIfNecessary();
        base::RunLoop(base::RunLoop::Type::kNestableTasksAllowed)
            .RunUntilIdle();
      }),
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        tabs::TabInterface* tab =
            browser()->GetTabStripModel()->GetTabAtIndex(0);
        pinned_resumed_task_id =
            GetContextualTasksService()
                ->GetContextualTaskForTab(
                    sessions::SessionTabHelper::IdForTab(tab->GetContents()))
                ->GetTaskId();
        EXPECT_EQ(initial_task_id, pinned_resumed_task_id);
      }),
      // Switch to tab 1 (which has no associated task) and press permanent
      // button: should open a new zero-state thread.
      SelectTab(kTabStripElementId, 1),
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        tabs::TabInterface* tab =
            browser()->GetTabStripModel()->GetTabAtIndex(1);
        new_task_id =
            GetContextualTasksService()
                ->GetContextualTaskForTab(
                    sessions::SessionTabHelper::IdForTab(tab->GetContents()))
                ->GetTaskId();
        EXPECT_NE(initial_task_id, new_task_id);
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2RefactorInteractiveTest,
                       LogsPermanentEphemeralMetricsForContinueVsNewThread) {
  base::UserActionTester user_action_tester;

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      // Pressing the permanent button on tab 0 (no active task) starts a new
      // thread and logs NewThread.
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "OpenSidePanel"));
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "OpenSidePanel.NewThread"));
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "OpenSidePanel.ContinueThread"));
        histogram_tester_.ExpectUniqueSample(
            "ContextualTasks.PermanentToolbarButton.UserAction."
            "OpenSidePanel.ThreadAction",
            contextual_tasks::ContextualTasksPanelController::
                PermanentToolbarButtonThreadAction::kNewThread,
            1);
      }),
      // Close the side panel with results so the permanent button enters its
      // ephemeral task-resumption state on tab 0.
      SimulateNavigateToAiPage(), SimulateClosingContextualTaskSidePanel(),
      // Pressing the permanent button on tab 0 now continues the existing
      // thread, logs ContinueThread, and does NOT log NewThread.
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(2, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "OpenSidePanel"));
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "OpenSidePanel.NewThread"));
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "OpenSidePanel.ContinueThread"));
        histogram_tester_.ExpectBucketCount(
            "ContextualTasks.PermanentToolbarButton.UserAction."
            "OpenSidePanel.ThreadAction",
            contextual_tasks::ContextualTasksPanelController::
                PermanentToolbarButtonThreadAction::kNewThread,
            1);
        histogram_tester_.ExpectBucketCount(
            "ContextualTasks.PermanentToolbarButton.UserAction."
            "OpenSidePanel.ThreadAction",
            contextual_tasks::ContextualTasksPanelController::
                PermanentToolbarButtonThreadAction::kContinueThread,
            1);
        histogram_tester_.ExpectTotalCount(
            "ContextualTasks.PermanentToolbarButton.UserAction."
            "OpenSidePanel.ThreadAction",
            2);
      }),
      ExpectTotalCount("ContextualTasks.PermanentToolbarButton."
                       "OpenSidePanelCountPerSession",
                       0),
      SimulateClosingContextualTaskSidePanel(), RemoveTaskFromTab(0),
      ExpectUniqueSample("ContextualTasks.PermanentToolbarButton."
                         "OpenSidePanelCountPerSession",
                         1, 1),
      ExpectUniqueSample("ContextualTasks.PermanentToolbarButton."
                         "OpenSidePanelCountPerSession.RapidToggle",
                         1, 1),
      ExpectUniqueSample("ContextualTasks.PermanentToolbarButton."
                         "OpenSidePanelCountPerSession.SustainedOpen",
                         0, 1),
      ExpectUniqueSample(
          "ContextualTasks.ToolbarButton.OpenSidePanelCountPerSession", 1, 1),
      ExpectUniqueSample(
          "ContextualTasks.ToolbarButton.OpenSidePanelCountPerSession."
          "RapidToggle",
          1, 1),
      ExpectUniqueSample(
          "ContextualTasks.ToolbarButton.OpenSidePanelCountPerSession."
          "SustainedOpen",
          0, 1),
      ExpectTotalCount("ContextualTasks.EphemeralToolbarButton."
                       "OpenSidePanelCountPerSession",
                       0));
}

// Metrics that attribute the end of a collapsed ephemeral button or of a
// session reopened from it.
class ContextualTasksPinningV2RefactorMetricsInteractiveTest
    : public ContextualTasksPinningV2RefactorInteractiveTest {
 public:
  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksPinningV2RefactorInteractiveTest::GetEnabledFeatures();
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksEphemeralButtonAutoDismiss,
         {{"ContextualTasksEphemeralButtonAutoDismissTimeMinutes", "120"}}});
    return enabled_features;
  }

  void SetUpOnMainThread() override {
    ContextualTasksPinningV2RefactorInteractiveTest::SetUpOnMainThread();
    task_runner_ = base::MakeRefCounted<base::TestMockTimeTaskRunner>();
    if (auto* controller =
            ContextualTasksEphemeralButtonController::From(browser())) {
      controller->SetTaskRunnerForTesting(task_runner_);
    }
  }

  void TearDownOnMainThread() override {
    if (auto* controller =
            ContextualTasksEphemeralButtonController::From(browser())) {
      controller->SetTaskRunnerForTesting(nullptr);
    }
    task_runner_.reset();
    ContextualTasksPinningV2RefactorInteractiveTest::TearDownOnMainThread();
  }

  auto FastForwardBy(base::TimeDelta delta) {
    return Do([this, delta]() { task_runner_->FastForwardBy(delta); });
  }

 private:
  scoped_refptr<base::TestMockTimeTaskRunner> task_runner_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2RefactorMetricsInteractiveTest,
                       AutoDismissRecordsShownDuration) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), CreateTaskForTab(0),
      SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(EphemeralButtonId()), FastForwardBy(base::Minutes(120)),
      WaitForHide(EphemeralButtonId()),
      ExpectUniqueSample("ContextualTasks.EphemeralToolbarButton.AutoDismissed",
                         120, 1),
      ExpectTotalCount("ContextualTasks.EphemeralToolbarButton.ShownDuration",
                       1),
      ExpectTotalCount(
          "ContextualTasks.EphemeralToolbarButton.ShownDuration.AutoDismissed",
          1));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2RefactorMetricsInteractiveTest,
                       NavigationRecordsTaskDisassociatedShownDuration) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), CreateTaskForTab(0),
      SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(EphemeralButtonId()),
      NavigateWebContents(kFirstTab, embedded_test_server()->GetURL(
                                         "example.com", "/title2.html")),
      WaitForHide(EphemeralButtonId()),
      ExpectTotalCount("ContextualTasks.EphemeralToolbarButton.ShownDuration",
                       1),
      ExpectTotalCount("ContextualTasks.EphemeralToolbarButton.ShownDuration."
                       "TaskDisassociated",
                       1),
      ExpectTotalCount(
          "ContextualTasks.EphemeralToolbarButton.ShownDuration.Clicked", 0));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2RefactorMetricsInteractiveTest,
                       ReopenFromEphemeralButtonRecordsSessionDuration) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), CreateTaskForTab(0),
      SimulateOpeningContextualTaskSidePanel(), SimulateNavigateToAiPage(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(EphemeralButtonId()),
      ExpectTotalCount(
          "ContextualTasks.Session.Duration.EphemeralToolbarButton", 0),
      // Reopen the thread from the ephemeral button, then close it again.
      PressButton(EphemeralButtonId()), CheckEphemeralButtonHighlighted(true),
      SimulateClosingContextualTaskSidePanel(),
      CheckEphemeralButtonHighlighted(false),
      ExpectTotalCount(
          "ContextualTasks.Session.Duration.EphemeralToolbarButton", 1),
      ExpectTotalCount(
          "ContextualTasks.Session.Duration.PermanentToolbarButton", 0));
}

// Lifecycle behavior shared by both ephemeral button implementations.

IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2RefactorInteractiveTest,
                       ButtonVisibilityIsTiedToTab) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), EnsureNotPresent(EphemeralButtonId()),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(EphemeralButtonId()), SelectTab(kTabStripElementId, 1),
      WaitForHide(EphemeralButtonId()), SelectTab(kTabStripElementId, 0),
      WaitForShow(EphemeralButtonId()));
}

// A thread that spans several tabs shows the button on each of them, and
// dismissing it from one tab removes it from all of them.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2RefactorInteractiveTest,
                       MultiTabThreadShowsButtonOnEveryTabAndDismissesAll) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), CreateTaskForTab(0),
      // Share the task with the second tab.
      Do([this]() {
        TabStripModel* const tab_strip = browser()->GetTabStripModel();
        const SessionID first_tab_id = sessions::SessionTabHelper::IdForTab(
            tab_strip->GetWebContentsAt(0));
        const SessionID second_tab_id = sessions::SessionTabHelper::IdForTab(
            tab_strip->GetWebContentsAt(1));
        std::optional<contextual_tasks::ContextualTask> task =
            GetContextualTasksService()->GetContextualTaskForTab(first_tab_id);
        ASSERT_TRUE(task.has_value());
        GetContextualTasksService()->AssociateTabWithTask(task->GetTaskId(),
                                                          second_tab_id);
      }),
      SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(EphemeralButtonId()), SelectTab(kTabStripElementId, 1),
      EnsurePresent(EphemeralButtonId()),
      // When side panel state is scoped to the tab, the second tab keeps the
      // panel open after it was closed on the first tab. The dismiss option is
      // only offered while the panel is closed, so close it here as well.
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(EphemeralButtonId()),
      // Dismiss from the second tab via the context menu.
      ShowToolbarButtonContextMenu(EphemeralButtonId()),
      WaitForShow(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      SelectMenuItem(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      WaitForHide(EphemeralButtonId()), SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(EphemeralButtonId()));
}

// Closing one of a thread's tabs keeps the button on the remaining tabs.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2RefactorInteractiveTest,
                       ClosingOneThreadTabKeepsButtonOnRemainingTabs) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), CreateTaskForTab(0), Do([this]() {
        TabStripModel* const tab_strip = browser()->GetTabStripModel();
        const SessionID first_tab_id = sessions::SessionTabHelper::IdForTab(
            tab_strip->GetWebContentsAt(0));
        const SessionID second_tab_id = sessions::SessionTabHelper::IdForTab(
            tab_strip->GetWebContentsAt(1));
        std::optional<contextual_tasks::ContextualTask> task =
            GetContextualTasksService()->GetContextualTaskForTab(first_tab_id);
        ASSERT_TRUE(task.has_value());
        GetContextualTasksService()->AssociateTabWithTask(task->GetTaskId(),
                                                          second_tab_id);
      }),
      SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(EphemeralButtonId()), SelectTab(kTabStripElementId, 1),
      EnsurePresent(EphemeralButtonId()), Do([this]() {
        browser()->GetTabStripModel()->CloseWebContentsAt(
            1, TabCloseTypes::CLOSE_USER_GESTURE);
      }),
      WaitForShow(EphemeralButtonId()));
}

// Pinning while the side panel is open moves the active button into the pinned
// area; unpinning moves it back to the ephemeral slot, still active.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2RefactorInteractiveTest,
                       PinAndUnpinWhileSidePanelOpenKeepsActiveState) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), CreateTaskForTab(0),
      SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(EphemeralButtonId()), CheckEphemeralButtonHighlighted(true),
      Do([this]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Check([this]() {
        auto* pinned_actions =
            ToolbarButtonProvider::From(browser())->GetPinnedToolbarActions();
        return pinned_actions && pinned_actions->IsActionHighlighted(
                                     kActionSidePanelShowContextualTasks);
      }),
      Do([this]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, false);
      }),
      WaitForShow(EphemeralButtonId()), CheckEphemeralButtonHighlighted(true),
      Check([this]() {
        auto* controller =
            contextual_tasks::ContextualTasksPanelController::From(browser());
        return controller && controller->IsPanelOpenForContextualTask();
      }));
}

class ContextualTasksEphemeralButtonAutoDismissInteractiveTest
    : public ContextualTasksEphemeralButtonInteractiveTest {
 public:
  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksEphemeralButtonInteractiveTest::GetEnabledFeatures();
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksEphemeralButtonAutoDismiss,
         {{"ContextualTasksEphemeralButtonAutoDismissTimeMinutes", "120"}}});
    return enabled_features;
  }

  void SetUpOnMainThread() override {
    ContextualTasksEphemeralButtonInteractiveTest::SetUpOnMainThread();
    task_runner_ = base::MakeRefCounted<base::TestMockTimeTaskRunner>();
    if (auto* controller =
            ContextualTasksEphemeralButtonController::From(browser())) {
      controller->SetTaskRunnerForTesting(task_runner_);
    }
  }

  void TearDownOnMainThread() override {
    if (auto* controller =
            ContextualTasksEphemeralButtonController::From(browser())) {
      controller->SetTaskRunnerForTesting(nullptr);
    }
    task_runner_.reset();
    ContextualTasksEphemeralButtonInteractiveTest::TearDownOnMainThread();
  }

  auto FastForwardBy(base::TimeDelta delta) {
    return Do([this, delta]() { task_runner_->FastForwardBy(delta); });
  }

 private:
  scoped_refptr<base::TestMockTimeTaskRunner> task_runner_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonAutoDismissInteractiveTest,
                       AutoDismissHidesButtonAndDisassociatesTaskAfterTimeout) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      // Fast-forward the mock clock so the auto-dismiss timer fires and hides
      // the ephemeral button.
      FastForwardBy(base::Minutes(120)),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton."
                         "AutoDismissed"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.AutoDismissed", 120, 1);
        histogram_tester.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.ShownDuration", 1);
        histogram_tester.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.ShownDuration."
            "AutoDismissed",
            1);
      }),
      Check([this]() {
        content::WebContents* const web_contents =
            browser()->GetTabStripModel()->GetWebContentsAt(0);
        SessionID session_id =
            sessions::SessionTabHelper::IdForTab(web_contents);
        return !GetContextualTasksService()
                    ->GetContextualTaskForTab(session_id)
                    .has_value();
      }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralButtonAutoDismissInteractiveTest,
                       ReopeningSidePanelCancelsAutoDismissTimer) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Check([this]() {
        content::WebContents* const web_contents =
            browser()->GetTabStripModel()->GetWebContentsAt(0);
        SessionID session_id =
            sessions::SessionTabHelper::IdForTab(web_contents);
        auto* controller =
            ContextualTasksEphemeralButtonController::From(browser());
        return controller &&
               controller->HasAutoDismissTimerForTesting(session_id);
      }),
      // Reopening the side panel cancels the pending auto-dismiss timer.
      SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Check([this]() {
        content::WebContents* const web_contents =
            browser()->GetTabStripModel()->GetWebContentsAt(0);
        SessionID session_id =
            sessions::SessionTabHelper::IdForTab(web_contents);
        auto* controller =
            ContextualTasksEphemeralButtonController::From(browser());
        return controller &&
               !controller->HasAutoDismissTimerForTesting(session_id);
      }),
      // Closing the side panel again restarts the auto-dismiss timer, which
      // then hides the button when it expires.
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      FastForwardBy(base::Minutes(120)),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId));
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonAutoDismissInteractiveTest,
    NavigatingTabWhenPanelClosedDismissesButtonForNavigatedTabOnly) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      // Associate the second tab with the same task after the panel closed.
      Do([this]() {
        content::WebContents* const tab0 =
            browser()->GetTabStripModel()->GetWebContentsAt(0);
        content::WebContents* const tab1 =
            browser()->GetTabStripModel()->GetWebContentsAt(1);
        std::optional<contextual_tasks::ContextualTask> task =
            GetContextualTasksService()->GetContextualTaskForTab(
                sessions::SessionTabHelper::IdForTab(tab0));
        ASSERT_TRUE(task.has_value());
        GetContextualTasksService()->AssociateTabWithTask(
            task->GetTaskId(), sessions::SessionTabHelper::IdForTab(tab1));
      }),
      // Navigate the first tab away while the panel is closed: the first tab
      // loses the button and is disassociated, while the second tab keeps the
      // button and gets an auto-dismiss timer.
      NavigateWebContents(
          kFirstTab,
          embedded_test_server()->GetURL("example.com", "/title2.html")),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Check([this]() {
        content::WebContents* const tab0 =
            browser()->GetTabStripModel()->GetWebContentsAt(0);
        content::WebContents* const tab1 =
            browser()->GetTabStripModel()->GetWebContentsAt(1);
        SessionID tab0_id = sessions::SessionTabHelper::IdForTab(tab0);
        SessionID tab1_id = sessions::SessionTabHelper::IdForTab(tab1);
        auto* controller =
            ContextualTasksEphemeralButtonController::From(browser());
        auto* panel_controller =
            contextual_tasks::ContextualTasksPanelController::From(browser());
        return !GetContextualTasksService()
                    ->GetContextualTaskForTab(tab0_id)
                    .has_value() &&
               GetContextualTasksService()
                   ->GetContextualTaskForTab(tab1_id)
                   .has_value() &&
               controller &&
               !controller->HasAutoDismissTimerForTesting(tab0_id) &&
               controller->HasAutoDismissTimerForTesting(tab1_id) &&
               panel_controller &&
               panel_controller->GetPanelWebContentsList().size() == 1u;
      }),
      SelectTab(kTabStripElementId, 1),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      FastForwardBy(base::Minutes(120)),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Check([this]() {
        auto* panel_controller =
            contextual_tasks::ContextualTasksPanelController::From(browser());
        return panel_controller &&
               panel_controller->GetPanelWebContentsList().empty();
      }));
}

class ContextualTasksEphemeralButtonCloseSidePanelContextMenuInteractiveTest
    : public ContextualTasksEphemeralButtonInteractiveTest {
 public:
  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksEphemeralButtonInteractiveTest::GetEnabledFeatures();
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksEphemeralButtonContextMenu,
         {{"ContextualTasksEphemeralButtonContextMenuCloseSidePanel",
           "true"}}});
    return enabled_features;
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonCloseSidePanelContextMenuInteractiveTest,
    RightClickShowsCloseSidePanelAndRemovesButton) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      WaitForShow(kPinnedActionToolbarPinElementId),
      WaitForShow(kPinnedActionToolbarCustomizeElementId),
      CheckView(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem,
          [](views::MenuItemView* menu_item) {
            return !menu_item->GetIcon().IsEmpty();
          }),
      CheckViewProperty(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem,
          &views::MenuItemView::title,
          l10n_util::GetStringUTF16(
              IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CONTEXT_MENU_CLOSE)),
      SelectMenuItem(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId));
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonCloseSidePanelContextMenuInteractiveTest,
    RightClickEphemeralButtonPinToToolbarPinsAndHidesEphemeralButton) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(kPinnedActionToolbarPinElementId),
      SelectMenuItem(kPinnedActionToolbarPinElementId),
      // The button is already showing ephemerally, so waiting for it to show
      // does not wait for the menu command. Wait for the menu to close, which
      // is asynchronous on Mac, before checking the result of pinning.
      WaitForHide(kPinnedActionToolbarPinElementId),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "PinByContextMenu"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.UserAction."
            "PinByContextMenu",
            true, 1);
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "Actions.PinnedToolbarButton.Pinned.ByContextMenu."
                         "kActionSidePanelShowContextualTasks"));
      }),
      CheckResult(
          [this]() {
            return PinnedToolbarActionsModel::Get(browser()->GetProfile())
                ->Contains(kActionSidePanelShowContextualTasks);
          },
          true));
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonCloseSidePanelContextMenuInteractiveTest,
    RightClickPinnedButtonDoesNotShowCloseSidePanelOption) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(kPinnedActionToolbarUnpinElementId),
      WaitForShow(kPinnedActionToolbarCustomizeElementId),
      EnsureNotPresent(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem));
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralButtonCloseSidePanelContextMenuInteractiveTest,
    RightClickWhenNotPinningEligibleHidesPinAndCustomizeOptions) {
  RunTestSequence(
      SignIntoEligibleAccount(), SetIsFuseboxEligible(false),
      InstrumentTab(kFirstTab), AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      WaitForShow(kPinnedActionToolbarPinElementId),
      CheckViewProperty(kPinnedActionToolbarPinElementId,
                        &views::View::GetEnabled, false),
      EnsureNotPresent(kPinnedActionToolbarUnpinElementId),
      SelectMenuItem(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId));
}

class ContextualTasksPinnedButtonActiveIndicatorInteractiveTest
    : public ContextualTasksEphemeralButtonPinningV2InteractiveTest {
 public:
  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksEphemeralButtonPinningV2InteractiveTest::
            GetEnabledFeatures();
    // These tests cover the underline indicator without the "Close side
    // panel" context menu option.
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksPinnedButtonActiveIndicator,
         {{"ContextualTasksPinnedButtonActiveIndicatorCircleHighlight",
           "false"},
          {"ContextualTasksPinnedButtonContextMenuCloseSidePanel", "false"}}});
    return enabled_features;
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksPinnedButtonActiveIndicatorInteractiveTest,
    ShowsActiveIndicatorOnlyWhenActiveTabHasOngoingTask) {
  auto VerifyActiveIndicator = [&](bool expected_active) {
    actions::ActionItem* const action_item =
        actions::ActionManager::Get().FindAction(
            kActionSidePanelShowContextualTasks,
            BrowserActions::From(browser())->root_action_item());
    ASSERT_NE(action_item, nullptr);
    EXPECT_EQ(action_item->GetProperty(kActionItemUnderlineIndicatorKey),
              expected_active);
    EXPECT_EQ(
        PinnedActionTestAccessor(browser(), kActionSidePanelShowContextualTasks)
            .IsActivated(),
        expected_active);
  };

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() { PinnedActionTestAccessor::WaitForAnimation(browser()); }),
      // Before opening the side panel on Tab 0, the pinned button should not
      // show the active indicator.
      Do([&]() { VerifyActiveIndicator(false); }),
      // Opening the side panel in zero state shows the active indicator while
      // open, but closing it in zero state clobbers eligibility and hides it.
      Do([&]() {
        contextual_tasks::ContextualTasksPanelController::From(browser())
            ->Show();
      }),
      Do([&]() { VerifyActiveIndicator(true); }),
      SimulateClosingContextualTaskSidePanel(),
      Do([&]() { VerifyActiveIndicator(false); }), RemoveTaskFromTab(0),
      // Create an ongoing task on Tab 0 and open/close the side panel: the
      // pinned button should show the active indicator (blue icon + underline).
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      Do([&]() { VerifyActiveIndicator(true); }),
      SimulateClosingContextualTaskSidePanel(),
      Do([&]() { VerifyActiveIndicator(true); }),
      // Switch to Tab 1 (no ongoing task, would lead to zero state): active
      // indicator should be hidden.
      SelectTab(kTabStripElementId, 1),
      Do([&]() { VerifyActiveIndicator(false); }),
      // Switch back to Tab 0 (ongoing task): active indicator should be
      // restored.
      SelectTab(kTabStripElementId, 0),
      Do([&]() { VerifyActiveIndicator(true); }),
      // Disassociate the task from Tab 0: active indicator should be cleared.
      RemoveTaskFromTab(0), Do([&]() { VerifyActiveIndicator(false); }),
      // Variant 1 (default): right-clicking the permanent pin button does not
      // show the "Close/Hide side panel" context menu option.
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(kPinnedActionToolbarUnpinElementId),
      WaitForShow(kPinnedActionToolbarCustomizeElementId),
      EnsureNotPresent(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem));
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksPinnedButtonActiveIndicatorInteractiveTest,
    NavigatingTabWhenPanelClosedDismissesActiveThreadOnPinnedButton) {
  base::Uuid initial_task_id;

  auto VerifyActiveIndicator = [&](bool expected_active) {
    actions::ActionItem* const action_item =
        actions::ActionManager::Get().FindAction(
            kActionSidePanelShowContextualTasks,
            BrowserActions::From(browser())->root_action_item());
    ASSERT_NE(action_item, nullptr);
    EXPECT_EQ(action_item->GetProperty(kActionItemUnderlineIndicatorKey),
              expected_active);
    EXPECT_EQ(
        PinnedActionTestAccessor(browser(), kActionSidePanelShowContextualTasks)
            .IsActivated(),
        expected_active);
  };

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() { PinnedActionTestAccessor::WaitForAnimation(browser()); }),
      CreateTaskForTab(0), Do([&]() {
        content::WebContents* const web_contents =
            browser()->GetTabStripModel()->GetWebContentsAt(0);
        initial_task_id =
            GetContextualTasksService()
                ->GetContextualTaskForTab(
                    sessions::SessionTabHelper::IdForTab(web_contents))
                ->GetTaskId();
      }),
      SimulateOpeningContextualTaskSidePanel(),
      Do([&]() { VerifyActiveIndicator(true); }),
      // Navigating while the side panel is open keeps the active thread.
      NavigateWebContents(kFirstTab, embedded_test_server()->GetURL(
                                         "example.com", "/title2.html")),
      Do([&]() {
        VerifyActiveIndicator(true);
        content::WebContents* const web_contents =
            browser()->GetTabStripModel()->GetWebContentsAt(0);
        EXPECT_TRUE(GetContextualTasksService()
                        ->GetContextualTaskForTab(
                            sessions::SessionTabHelper::IdForTab(web_contents))
                        .has_value());
      }),
      // Close the side panel: the active thread and indicator remain.
      SimulateClosingContextualTaskSidePanel(),
      Do([&]() { VerifyActiveIndicator(true); }),
      // Navigating while the side panel is closed dismisses the active thread,
      // clears the active indicator, and cleans up the cached WebContents.
      NavigateWebContents(kFirstTab, embedded_test_server()->GetURL(
                                         "example.com", "/title3.html")),
      Do([&]() {
        VerifyActiveIndicator(false);
        content::WebContents* const web_contents =
            browser()->GetTabStripModel()->GetWebContentsAt(0);
        EXPECT_FALSE(GetContextualTasksService()
                         ->GetContextualTaskForTab(
                             sessions::SessionTabHelper::IdForTab(web_contents))
                         .has_value());
        auto* panel_controller =
            contextual_tasks::ContextualTasksPanelController::From(browser());
        ASSERT_NE(panel_controller, nullptr);
        EXPECT_TRUE(panel_controller->GetPanelWebContentsList().empty());
      }),
      // Clicking the permanent pin button now opens a fresh zero-state thread.
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        content::WebContents* const web_contents =
            browser()->GetTabStripModel()->GetWebContentsAt(0);
        std::optional<contextual_tasks::ContextualTask> new_task =
            GetContextualTasksService()->GetContextualTaskForTab(
                sessions::SessionTabHelper::IdForTab(web_contents));
        ASSERT_TRUE(new_task.has_value());
        EXPECT_NE(initial_task_id, new_task->GetTaskId());
      }));
}

class ContextualTasksPinnedButtonActiveIndicatorWithContextMenuInteractiveTest
    : public ContextualTasksPinnedButtonActiveIndicatorInteractiveTest {
 public:
  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksEphemeralButtonPinningV2InteractiveTest::
            GetEnabledFeatures();
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksPinnedButtonActiveIndicator,
         {{"ContextualTasksPinnedButtonActiveIndicatorCircleHighlight",
           "false"},
          {"ContextualTasksPinnedButtonContextMenuCloseSidePanel", "true"}}});
    return enabled_features;
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksPinnedButtonActiveIndicatorWithContextMenuInteractiveTest,
    RightClickPinnedButtonShowsCloseSidePanelOnlyWhenClosedWithActiveTask) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  auto IsActiveIndicatorVisible = [&]() {
    return PinnedActionTestAccessor(browser(),
                                    kActionSidePanelShowContextualTasks)
        .IsActivated();
  };

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() { PinnedActionTestAccessor::WaitForAnimation(browser()); }),
      // Without an ongoing task, right-clicking the permanent pin button
      // should not show "Close/Hide side panel".
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(kPinnedActionToolbarUnpinElementId),
      WaitForShow(kPinnedActionToolbarCustomizeElementId),
      EnsureNotPresent(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      SelectMenuItem(kPinnedActionToolbarCustomizeElementId),
      WaitForHide(kPinnedActionToolbarUnpinElementId),
      // Create an ongoing task on Tab 0 and open the side panel: the active
      // indicator should show, but "Close/Hide side panel" should not be
      // offered while the side panel is open.
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(
          ContextualTasksCloseTabButton::kContextualTasksCloseTabButton),
      Check([&]() { return IsActiveIndicatorVisible(); }),
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(kPinnedActionToolbarUnpinElementId),
      WaitForShow(kPinnedActionToolbarCustomizeElementId),
      EnsureNotPresent(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      SelectMenuItem(kPinnedActionToolbarCustomizeElementId),
      WaitForHide(kPinnedActionToolbarUnpinElementId),
      SimulateClosingContextualTaskSidePanel(),
      // Once the side panel is closed with an active task, right-clicking the
      // pinned button SHOULD show "Close/Hide side panel".
      Check([&]() { return IsActiveIndicatorVisible(); }),
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(kPinnedActionToolbarUnpinElementId),
      WaitForShow(kPinnedActionToolbarCustomizeElementId),
      WaitForShow(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      // Selecting it should dismiss the task for this tab and clear the
      // active indicator.
      SelectMenuItem(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      WaitForHide(kPinnedActionToolbarUnpinElementId),
      Check([&]() { return !IsActiveIndicatorVisible(); }), Do([&]() {
        // The removal came from the permanently pinned button, so it must be
        // attributed to it rather than to the ephemeral button.
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "RemoveByContextMenu"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.PermanentToolbarButton.UserAction."
            "RemoveByContextMenu",
            true, 1);
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "RemoveByContextMenu"));
        histogram_tester.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.UserAction."
            "RemoveByContextMenu",
            0);
      }),
      // The option should be gone again now that the task was dismissed.
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(kPinnedActionToolbarUnpinElementId),
      WaitForShow(kPinnedActionToolbarCustomizeElementId),
      EnsureNotPresent(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      SelectMenuItem(kPinnedActionToolbarCustomizeElementId),
      WaitForHide(kPinnedActionToolbarUnpinElementId));
}

class ContextualTasksPinnedIconChangedPromoInteractiveTest
    : public ContextualTasksEphemeralButtonPromoInteractiveTestBase {
 public:
  ContextualTasksPinnedIconChangedPromoInteractiveTest()
      : ContextualTasksEphemeralButtonPromoInteractiveTestBase(
            UseDefaultTrackerAllowingPromos(
                {feature_engagement::
                     kIPHContextualTasksPinnedIconChangedFeature})) {}
  ~ContextualTasksPinnedIconChangedPromoInteractiveTest() override = default;

  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksEphemeralButtonPromoInteractiveTestBase::
            GetEnabledFeatures();
    const std::string test_name =
        testing::UnitTest::GetInstance()->current_test_info()->name();
    if (test_name != "PRE_ShowsPromoForPreviouslyPinnedUserInSuperGArm") {
      enabled_features.push_back(
          {contextual_tasks::kContextualTasksUnifyPinButtonLogos,
           {{"ContextualTasksUnifyPinButtonLogo", "super-g"}}});
    }
    return enabled_features;
  }

  std::vector<base::test::FeatureRef> GetDisabledFeatures() override {
    std::vector<base::test::FeatureRef> disabled_features =
        ContextualTasksEphemeralButtonPromoInteractiveTestBase::
            GetDisabledFeatures();
    const std::string test_name =
        testing::UnitTest::GetInstance()->current_test_info()->name();
    if (test_name == "PRE_ShowsPromoForPreviouslyPinnedUserInSuperGArm") {
      // The user pins the button before the logo is unified.
      disabled_features.push_back(
          contextual_tasks::kContextualTasksUnifyPinButtonLogos);
    }
    return disabled_features;
  }
};

IN_PROC_BROWSER_TEST_F(ContextualTasksPinnedIconChangedPromoInteractiveTest,
                       PRE_ShowsPromoForPreviouslyPinnedUserInSuperGArm) {
  RunTestSequence(
      SignIntoEligibleAccount(), Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPinnedIconChangedPromoInteractiveTest,
                       ShowsPromoForPreviouslyPinnedUserInSuperGArm) {
  RunTestSequence(
      SignIntoEligibleAccount(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForPromo(
          feature_engagement::kIPHContextualTasksPinnedIconChangedFeature),
      CheckView(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting,
          [](user_education::HelpBubbleView* bubble) {
            return bubble->arrow();
          },
          views::BubbleBorder::TOP_RIGHT),
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPinnedIconChangedPromoInteractiveTest,
                       PRE_DoesNotShowPromoWhenNewlyPinnedInSuperGArm) {
  RunTestSequence(
      SignIntoEligibleAccount(), Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CheckPromoRequested(
          feature_engagement::kIPHContextualTasksPinnedIconChangedFeature,
          false));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPinnedIconChangedPromoInteractiveTest,
                       DoesNotShowPromoWhenNewlyPinnedInSuperGArm) {
  RunTestSequence(
      SignIntoEligibleAccount(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CheckPromoRequested(
          feature_engagement::kIPHContextualTasksPinnedIconChangedFeature,
          false));
}

class ContextualTasksPinnedButtonActiveIndicatorCircleHighlightInteractiveTest
    : public ContextualTasksEphemeralButtonPinningV2InteractiveTest {
 public:
  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksEphemeralButtonPinningV2InteractiveTest::
            GetEnabledFeatures();
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksPinnedButtonActiveIndicator,
         {{"ContextualTasksPinnedButtonActiveIndicatorCircleHighlight",
           "true"}}});
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksUnifyPinButtonLogos,
         {{"ContextualTasksUnifyPinButtonLogo", "gray-super-g"}}});
    return enabled_features;
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksPinnedButtonActiveIndicatorCircleHighlightInteractiveTest,
    ShowsCircleHighlightOnlyWhenPanelClosedAndRefreshesOnHighlight) {
  const std::u16string expected_open_tooltip = l10n_util::GetStringUTF16(
      contextual_tasks::GetContextualTasksPinningStringId(
          IDS_CONTEXTUAL_TASKS_CUSTOMIZE_CHROME_LABEL));
  const std::u16string expected_close_tooltip = l10n_util::GetStringUTF16(
      contextual_tasks::GetContextualTasksPinningStringId(
          IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CLOSE_TOOL_TIP));
  const std::u16string expected_reopen_tooltip = l10n_util::GetStringUTF16(
      contextual_tasks::GetContextualTasksPinningStringId(
          IDS_CONTEXTUAL_TASKS_SIDE_PANEL_REOPEN_TOOL_TIP));

  auto VerifyCircleHighlight = [&](bool expected_active,
                                   const std::u16string& expected_tooltip) {
    PinnedActionTestAccessor accessor(browser(),
                                      kActionSidePanelShowContextualTasks);
    actions::ActionItem* const action_item =
        actions::ActionManager::Get().FindAction(
            kActionSidePanelShowContextualTasks,
            BrowserActions::From(browser())->root_action_item());
    ASSERT_NE(action_item, nullptr);
    EXPECT_EQ(action_item->GetProperty(kActionItemEngagedIndicatorStyleKey),
              ActionItemEngagedIndicatorStyle::kCircleHighlight);
    EXPECT_EQ(action_item->GetProperty(kActionItemUnderlineIndicatorKey),
              expected_active);
    EXPECT_EQ(accessor.GetTooltipText(), expected_tooltip);
    if (auto* pinned_button =
            GetViewsPinnedButton(kActionSidePanelShowContextualTasks)) {
      ASSERT_NE(pinned_button->GetStatusIndicatorForTesting(), nullptr);
      EXPECT_FALSE(pinned_button->GetStatusIndicatorForTesting()->GetVisible());
      EXPECT_EQ(pinned_button->GetBackground() != nullptr, expected_active);
    }
  };

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      // Zero state: no circle highlight, and close side panel action is hidden
      // and disabled.
      Do([&]() {
        VerifyCircleHighlight(false, expected_open_tooltip);
        actions::ActionItem* const close_action =
            actions::ActionManager::Get().FindAction(
                kActionContextualTasksCloseSidePanel,
                BrowserActions::From(browser())->root_action_item());
        ASSERT_NE(close_action, nullptr);
        EXPECT_FALSE(close_action->GetVisible());
        EXPECT_FALSE(close_action->GetEnabled());
      }),
      // Create an ongoing task on Tab 0 and open/close the side panel: while
      // the side panel is open, `ShouldShowPinnedButtonActiveIndicator()`
      // returns false in circle highlight mode; closing the side panel shows
      // the circle highlight and hides the underline.
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      Do([&]() { VerifyCircleHighlight(false, expected_close_tooltip); }),
      SimulateClosingContextualTaskSidePanel(),
      Do([&]() { VerifyCircleHighlight(true, expected_reopen_tooltip); }),
      // Dynamically switching the engaged indicator style updates the status
      // indicator and background immediately (Views toolbar only).
      Do([&]() {
        if (auto* pinned_button =
                GetViewsPinnedButton(kActionSidePanelShowContextualTasks)) {
          pinned_button->SetEngagedIndicatorStyle(
              ActionItemEngagedIndicatorStyle::kUnderline);
          EXPECT_TRUE(
              pinned_button->GetStatusIndicatorForTesting()->GetVisible());
          EXPECT_EQ(pinned_button->GetBackground(), nullptr);
          pinned_button->SetEngagedIndicatorStyle(
              ActionItemEngagedIndicatorStyle::kCircleHighlight);
          EXPECT_FALSE(
              pinned_button->GetStatusIndicatorForTesting()->GetVisible());
          EXPECT_NE(pinned_button->GetBackground(), nullptr);
        }
      }),
      // Highlighting the button hides the circle background; resetting restores
      // it (Views toolbar only).
      Do([&]() {
        if (auto* pinned_button =
                GetViewsPinnedButton(kActionSidePanelShowContextualTasks)) {
          pinned_button->AddHighlight();
          EXPECT_EQ(pinned_button->GetBackground(), nullptr);
          pinned_button->ResetHighlight();
          EXPECT_NE(pinned_button->GetBackground(), nullptr);
        }
      }),
      // Switching to Tab 1 (no ongoing task) clears the circle highlight.
      SelectTab(kTabStripElementId, 1),
      Do([&]() { VerifyCircleHighlight(false, expected_open_tooltip); }),
      // Switching back to Tab 0 restores the circle highlight.
      SelectTab(kTabStripElementId, 0),
      Do([&]() { VerifyCircleHighlight(true, expected_reopen_tooltip); }),
      // Disassociating the task clears the circle highlight.
      RemoveTaskFromTab(0),
      Do([&]() { VerifyCircleHighlight(false, expected_open_tooltip); }));
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksPinnedButtonActiveIndicatorCircleHighlightInteractiveTest,
    OtherPinnedActionKeepsUnderlineIndicator) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab), Do([&]() {
        auto* const model =
            PinnedToolbarActionsModel::Get(browser()->GetProfile());
        model->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
        model->UpdatePinnedState(kActionSidePanelShowBookmarks, true);
      }),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(kPinnedToolbarActionShowSidePanelBookmarksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(), Do([&]() {
        actions::ActionItem* const bookmarks_action =
            actions::ActionManager::Get().FindAction(
                kActionSidePanelShowBookmarks,
                BrowserActions::From(browser())->root_action_item());
        ASSERT_NE(bookmarks_action, nullptr);
        bookmarks_action->SetProperty(kActionItemUnderlineIndicatorKey, true);
      }),
      Do([&]() {
        actions::ActionItem* const bookmarks_action =
            actions::ActionManager::Get().FindAction(
                kActionSidePanelShowBookmarks,
                BrowserActions::From(browser())->root_action_item());
        ASSERT_NE(bookmarks_action, nullptr);
        EXPECT_EQ(
            bookmarks_action->GetProperty(kActionItemEngagedIndicatorStyleKey),
            ActionItemEngagedIndicatorStyle::kUnderline);
        EXPECT_TRUE(
            PinnedActionTestAccessor(browser(), kActionSidePanelShowBookmarks)
                .IsActivated());
        if (auto* bookmarks_button =
                GetViewsPinnedButton(kActionSidePanelShowBookmarks)) {
          ASSERT_NE(bookmarks_button->GetStatusIndicatorForTesting(), nullptr);
          EXPECT_TRUE(
              bookmarks_button->GetStatusIndicatorForTesting()->GetVisible());
          EXPECT_EQ(bookmarks_button->GetBackground(), nullptr);
        }

        actions::ActionItem* const contextual_tasks_action =
            actions::ActionManager::Get().FindAction(
                kActionSidePanelShowContextualTasks,
                BrowserActions::From(browser())->root_action_item());
        ASSERT_NE(contextual_tasks_action, nullptr);
        EXPECT_EQ(contextual_tasks_action->GetProperty(
                      kActionItemEngagedIndicatorStyleKey),
                  ActionItemEngagedIndicatorStyle::kCircleHighlight);
        EXPECT_TRUE(contextual_tasks_action->GetProperty(
            kActionItemUnderlineIndicatorKey));
        if (auto* contextual_tasks_button =
                GetViewsPinnedButton(kActionSidePanelShowContextualTasks)) {
          ASSERT_NE(contextual_tasks_button->GetStatusIndicatorForTesting(),
                    nullptr);
          EXPECT_FALSE(contextual_tasks_button->GetStatusIndicatorForTesting()
                           ->GetVisible());
          EXPECT_NE(contextual_tasks_button->GetBackground(), nullptr);
        }
      }));
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksPinnedButtonActiveIndicatorCircleHighlightInteractiveTest,
    EphemeralButtonShowsCircleHighlightOnlyWhenPanelClosed) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab), Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, false);
      }),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        actions::ActionItem* const action_item =
            actions::ActionManager::Get().FindAction(
                kActionSidePanelShowContextualTasks,
                BrowserActions::From(browser())->root_action_item());
        ASSERT_NE(action_item, nullptr);
        EXPECT_EQ(action_item->GetProperty(kActionItemEngagedIndicatorStyleKey),
                  ActionItemEngagedIndicatorStyle::kCircleHighlight);
        EXPECT_FALSE(
            action_item->GetProperty(kActionItemUnderlineIndicatorKey));
        if (auto* button =
                GetViewsPinnedButton(kActionSidePanelShowContextualTasks)) {
          ASSERT_NE(button->GetStatusIndicatorForTesting(), nullptr);
          EXPECT_FALSE(button->GetStatusIndicatorForTesting()->GetVisible());
          EXPECT_EQ(button->GetBackground(), nullptr);
        }
      }),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        actions::ActionItem* const action_item =
            actions::ActionManager::Get().FindAction(
                kActionSidePanelShowContextualTasks,
                BrowserActions::From(browser())->root_action_item());
        ASSERT_NE(action_item, nullptr);
        EXPECT_EQ(action_item->GetProperty(kActionItemEngagedIndicatorStyleKey),
                  ActionItemEngagedIndicatorStyle::kCircleHighlight);
        EXPECT_TRUE(action_item->GetProperty(kActionItemUnderlineIndicatorKey));
        if (auto* button =
                GetViewsPinnedButton(kActionSidePanelShowContextualTasks)) {
          ASSERT_NE(button->GetStatusIndicatorForTesting(), nullptr);
          EXPECT_FALSE(button->GetStatusIndicatorForTesting()->GetVisible());
          EXPECT_NE(button->GetBackground(), nullptr);
        }
      }),
      RemoveTaskFromTab(0),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        actions::ActionItem* const action_item =
            actions::ActionManager::Get().FindAction(
                kActionSidePanelShowContextualTasks,
                BrowserActions::From(browser())->root_action_item());
        ASSERT_NE(action_item, nullptr);
        EXPECT_FALSE(
            action_item->GetProperty(kActionItemUnderlineIndicatorKey));
      }));
}

class ContextualTasksNonBrandedEntryPointCircleHighlightInteractiveTest
    : public ContextualTasksEphemeralButtonInteractiveTest {
 public:
  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    return {
        {contextual_tasks::kContextualTasks,
         {{"ContextualTasksExpandButtonOptions", "toolbar-close-button"}}},
        {contextual_tasks::kContextualTasksHideCloseButtonInVerticalTabs, {}},
        {contextual_tasks::kEnableContextualTasksPinButtonInToolbar, {}},
        {contextual_tasks::kContextualTasksPinnedButtonActiveIndicator,
         {{"ContextualTasksPinnedButtonActiveIndicatorCircleHighlight",
           "true"}}}};
  }

  std::vector<base::test::FeatureRef> GetDisabledFeatures() override {
    return {contextual_tasks::kContextualTasksRearchitecture,
            contextual_tasks::kContextualTasksSidePanelRearchitecture,
            contextual_tasks::kContextualTasksEphemeralBrandedEntryPoint};
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksNonBrandedEntryPointCircleHighlightInteractiveTest,
    TracksPanelOpenStateAndUpdatesActiveIndicator) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab), Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(), Do([&]() {
        auto* const pinned_button =
            GetViewsPinnedButton(kActionSidePanelShowContextualTasks);
        auto* const controller =
            ContextualTasksEphemeralButtonController::From(browser());
        ASSERT_NE(controller, nullptr);
        actions::ActionItem* const action_item =
            actions::ActionManager::Get().FindAction(
                kActionSidePanelShowContextualTasks,
                BrowserActions::From(browser())->root_action_item());
        ASSERT_NE(action_item, nullptr);

        // Panel is initially open after SimulateOpeningContextualTaskSidePanel:
        // circle highlight is hidden while open.
        EXPECT_FALSE(
            action_item->GetProperty(kActionItemUnderlineIndicatorKey));
        if (pinned_button) {
          EXPECT_EQ(pinned_button->GetBackground(), nullptr);
        }

        // OnEntryWillHide: panel is hiding with results, marking the tab
        // eligible and showing the circle highlight.
        if (pinned_button) {
          pinned_button->ResetHighlight();
        }
        controller->OnEntryWillHide(
            /*entry=*/nullptr, SidePanelEntryHideReason::kSidePanelClosed);
        EXPECT_TRUE(
            action_item->GetProperty(kActionItemUnderlineIndicatorKey));
        if (pinned_button) {
          EXPECT_NE(pinned_button->GetBackground(), nullptr);
        }

        // OnEntryShown: panel is open, circle highlight is hidden.
        controller->OnEntryShown(/*entry=*/nullptr);
        EXPECT_FALSE(
            action_item->GetProperty(kActionItemUnderlineIndicatorKey));
        if (pinned_button) {
          EXPECT_EQ(pinned_button->GetBackground(), nullptr);
        }

        // OnEntryWillHide: panel is hiding, circle highlight is shown.
        controller->OnEntryWillHide(
            /*entry=*/nullptr, SidePanelEntryHideReason::kSidePanelClosed);
        EXPECT_TRUE(
            action_item->GetProperty(kActionItemUnderlineIndicatorKey));
        if (pinned_button) {
          EXPECT_NE(pinned_button->GetBackground(), nullptr);
        }

        // OnEntryHideCancelled: panel remains open, circle highlight is hidden.
        controller->OnEntryHideCancelled(/*entry=*/nullptr);
        EXPECT_FALSE(
            action_item->GetProperty(kActionItemUnderlineIndicatorKey));
        if (pinned_button) {
          EXPECT_EQ(pinned_button->GetBackground(), nullptr);
        }

        // OnEntryWillHide (backgrounded) followed by OnEntryHidden: circle
        // highlight is shown.
        controller->OnEntryWillHide(/*entry=*/nullptr,
                                    SidePanelEntryHideReason::kBackgrounded);
        EXPECT_TRUE(
            action_item->GetProperty(kActionItemUnderlineIndicatorKey));
        if (pinned_button) {
          EXPECT_NE(pinned_button->GetBackground(), nullptr);
        }

        controller->OnEntryHidden(/*entry=*/nullptr,
                                  SidePanelEntryHideReason::kBackgrounded);
        EXPECT_TRUE(
            action_item->GetProperty(kActionItemUnderlineIndicatorKey));
        if (pinned_button) {
          EXPECT_NE(pinned_button->GetBackground(), nullptr);
        }
      }));
}

class ContextualTasksEphemeralPinButtonRefactorInteractiveTest
    : public ContextualTasksEphemeralButtonPinningV2InteractiveTest {
 public:
  void SetUpOnMainThread() override {
    ContextualTasksEphemeralButtonPinningV2InteractiveTest::
        SetUpOnMainThread();
    ui_test_utils::SetAndWaitForBounds(*browser(), gfx::Rect(0, 0, 1280, 800));
    BrowserView::GetBrowserViewForBrowser(browser())
        ->GetWidget()
        ->LayoutRootViewIfNecessary();
    if (auto* pinned_actions =
            ToolbarButtonProvider::From(browser())->GetPinnedToolbarActions()) {
      if (auto* container = views::AsViewClass<PinnedToolbarActionsContainer>(
              pinned_actions->GetContainerView())) {
        container->GetAnimatingLayoutManager()->SetAnimationDuration(
            base::TimeDelta());
      }
    }
  }

  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksEphemeralButtonPinningV2InteractiveTest::
            GetEnabledFeatures();
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksEphemeralPinButtonRefactor, {}});
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksPinnedButtonActiveIndicator, {}});
    return enabled_features;
  }

  std::vector<base::test::FeatureRef> GetDisabledFeatures() override {
    return ContextualTasksEphemeralButtonInteractiveTest::GetDisabledFeatures();
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralPinButtonRefactorInteractiveTest,
    ShowsEphemeralPinnedActionInRightDockAndUpdatesTooltipAndMetrics) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;
  const std::u16string expected_open_tooltip = l10n_util::GetStringUTF16(
      contextual_tasks::GetContextualTasksPinningStringId(
          IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CLOSE_TOOL_TIP));
  const std::u16string expected_closed_tooltip = l10n_util::GetStringUTF16(
      contextual_tasks::GetContextualTasksPinningStringId(
          IDS_CONTEXTUAL_TASKS_SIDE_PANEL_REOPEN_TOOL_TIP));

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.Shown."
                         "ActivePanelOpen"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.Shown.ActivePanelOpen",
            true, 1);
      }),
      Check([&]() {
        auto* pinned_actions =
            ToolbarButtonProvider::From(browser())->GetPinnedToolbarActions();
        return pinned_actions && pinned_actions->IsActionHighlighted(
                                     kActionSidePanelShowContextualTasks);
      }),
      CheckEphemeralButtonTooltip(expected_open_tooltip),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.Shown."
                         "ActivePanelCollapsed"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.Shown.ActivePanelCollapsed",
            true, 1);
      }),
      Check([&]() {
        auto* pinned_actions =
            ToolbarButtonProvider::From(browser())->GetPinnedToolbarActions();
        return pinned_actions && !pinned_actions->IsActionHighlighted(
                                     kActionSidePanelShowContextualTasks);
      }),
      CheckEphemeralButtonTooltip(expected_closed_tooltip),
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "OpenSidePanel"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.UserAction.OpenSidePanel",
            true, 1);
        histogram_tester.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.ShownDuration", 1);
        histogram_tester.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.ShownDuration.Clicked", 1);
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "OpenSidePanel"));
        // Ephemeral presses must not count as pinned toolbar activations.
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "Actions.PinnedToolbarButtonActivation"));
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         GetContextualTasksPinnedActivationActionName()));
      }),
      CheckEphemeralButtonTooltip(expected_open_tooltip),
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "CloseSidePanel"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.UserAction.CloseSidePanel",
            true, 1);
      }),
      CheckEphemeralButtonTooltip(expected_closed_tooltip),
      RemoveTaskFromTab(0),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton."
            "OpenSidePanelCountPerSession",
            1, 1);
      }));
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralPinButtonRefactorInteractiveTest,
    CloseSidePanelOptionAndSeparatorInContextMenu) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(kPinnedActionToolbarPinElementId),
      WaitForShow(kPinnedActionToolbarCustomizeElementId),
      EnsureNotPresent(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      CheckView(
          kPinnedActionToolbarPinElementId,
          [](views::MenuItemView* pin_item) {
            views::View* parent = pin_item->parent();
            if (!parent) {
              return false;
            }
            for (views::View* child : parent->children()) {
              if (views::IsViewClass<views::MenuSeparator>(child) &&
                  child->GetVisible()) {
                return false;
              }
            }
            return true;
          },
          true),
      SelectMenuItem(kPinnedActionToolbarCustomizeElementId),
      WaitForHide(kPinnedActionToolbarPinElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "OpenContextMenu"));
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "OpenContextMenu.CloseSidePanelOptionHidden"));
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "OpenContextMenu.CloseSidePanelOptionVisible"));
      }),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      WaitForShow(kPinnedActionToolbarPinElementId),
      WaitForShow(kPinnedActionToolbarCustomizeElementId),
      CheckView(
          kPinnedActionToolbarPinElementId,
          [](views::MenuItemView* pin_item) {
            views::View* parent = pin_item->parent();
            if (!parent) {
              return false;
            }
            for (views::View* child : parent->children()) {
              if (views::IsViewClass<views::MenuSeparator>(child) &&
                  child->GetVisible()) {
                return true;
              }
            }
            return false;
          },
          true),
      SelectMenuItem(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "RemoveByContextMenu"));
        histogram_tester.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.ShownDuration."
            "RemovedByContextMenu",
            1);
        EXPECT_EQ(2, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "OpenContextMenu"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.UserAction."
            "OpenContextMenu.CloseSidePanelOptionVisible",
            true, 1);
      }));
}

// Under the ephemeral pin button refactor, pinning the unpinned button from its
// context menu must record the same Contextual Tasks metric as the legacy
// ephemeral button's context menu.
IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralPinButtonRefactorInteractiveTest,
                       PinByContextMenuRecordsEphemeralMetric) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab), CreateTaskForTab(0),
      SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(kPinnedActionToolbarPinElementId),
      SelectMenuItem(kPinnedActionToolbarPinElementId),
      WaitForHide(kPinnedActionToolbarPinElementId), Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "PinByContextMenu"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.UserAction."
            "PinByContextMenu",
            true, 1);
      }),
      // Once pinned, the menu belongs to the permanent button and must no
      // longer record ephemeral context menu metrics.
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(kPinnedActionToolbarUnpinElementId), Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "OpenContextMenu"));
      }),
      // Presses on the now permanently pinned button still count as pinned
      // toolbar button activations.
      SelectMenuItem(kPinnedActionToolbarCustomizeElementId),
      WaitForHide(kPinnedActionToolbarUnpinElementId),
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "Actions.PinnedToolbarButtonActivation"));
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         GetContextualTasksPinnedActivationActionName()));
      }));
}

// Under the ephemeral pin button refactor, losing entry point eligibility must
// hide the popped-out pinned action in its thread state, matching the legacy
// ephemeral button.
IN_PROC_BROWSER_TEST_F(ContextualTasksEphemeralPinButtonRefactorInteractiveTest,
                       PinnedActionHidesWhenUserBecomesIneligible) {
  const auto rich_animation_lock =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  base::HistogramTester histogram_tester;

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SetIsAimEligible(false),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        histogram_tester.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.ShownDuration."
            "TaskDisassociated",
            1);
      }),
      // Regaining eligibility does not resurrect the dismissed button; a new
      // side panel session is required.
      SetIsAimEligible(true),
      EnsureNotPresent(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId));
}

// Under the ephemeral pin button refactor, "Close/Remove" from the permanently
// pinned button's context menu must be attributed to the permanent button, and
// "Close/Remove" from the unpinned button's context menu to the ephemeral one.
class ContextualTasksEphemeralPinButtonRefactorPinnedCloseInteractiveTest
    : public ContextualTasksEphemeralPinButtonRefactorInteractiveTest {
 public:
  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksEphemeralButtonPinningV2InteractiveTest::
            GetEnabledFeatures();
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksEphemeralPinButtonRefactor, {}});
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksPinnedButtonActiveIndicator,
         {{"ContextualTasksPinnedButtonContextMenuCloseSidePanel", "true"}}});
    return enabled_features;
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralPinButtonRefactorPinnedCloseInteractiveTest,
    RemoveByContextMenuIsAttributedToPinnedOrUnpinnedButton) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0),
      // Unpinned: remove the task from the ephemeral button's context menu.
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      SelectMenuItem(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      WaitForHide(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "RemoveByContextMenu"));
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "RemoveByContextMenu"));
      }),
      // Pinned: remove the task from the permanent button's context menu.
      Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      ShowToolbarButtonContextMenu(
          kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      WaitForShow(kPinnedActionToolbarUnpinElementId),
      WaitForShow(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      SelectMenuItem(
          ContextualTasksEphemeralButtonController::kRemoveForTaskMenuItem),
      WaitForHide(kPinnedActionToolbarUnpinElementId), Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "RemoveByContextMenu"));
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "RemoveByContextMenu"));
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.PermanentToolbarButton.UserAction."
            "RemoveByContextMenu",
            true, 1);
        histogram_tester.ExpectUniqueSample(
            "ContextualTasks.EphemeralToolbarButton.UserAction."
            "RemoveByContextMenu",
            true, 1);
      }));
}

// The two-button `kEphemeralPinningVisibleWhenPermanentlyPinned` mode is not
// supported under the ephemeral pin button refactor, since the ephemeral and
// permanent buttons are the same toolbar action. A pinned user must only see
// the permanent button and must not record ephemeral button metrics.
class ContextualTasksEphemeralPinButtonRefactorVisibleWhenPinnedInteractiveTest
    : public ContextualTasksEphemeralPinButtonRefactorInteractiveTest {
 public:
  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksEphemeralPinButtonRefactorInteractiveTest::
            GetEnabledFeatures();
    enabled_features.push_back(
        {contextual_tasks::kEphemeralPinningVisibleWhenPermanentlyPinned, {}});
    return enabled_features;
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksEphemeralPinButtonRefactorVisibleWhenPinnedInteractiveTest,
    PinnedButtonDoesNotRecordEphemeralMetrics) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab), Do([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
      }),
      WaitForShow(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      CreateTaskForTab(0), SimulateOpeningContextualTaskSidePanel(),
      SimulateClosingContextualTaskSidePanel(),
      EnsurePresent(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.Shown"));
        histogram_tester.ExpectTotalCount(
            "ContextualTasks.EphemeralToolbarButton.Shown", 0);
      }),
      PressButton(kPinnedToolbarActionShowSidePanelContextualTasksElementId),
      Do([&]() {
        EXPECT_EQ(1, user_action_tester.GetActionCount(
                         "ContextualTasks.PermanentToolbarButton.UserAction."
                         "OpenSidePanel"));
        EXPECT_EQ(0, user_action_tester.GetActionCount(
                         "ContextualTasks.EphemeralToolbarButton.UserAction."
                         "OpenSidePanel"));
        EXPECT_TRUE(
            histogram_tester
                .GetTotalCountsForPrefix(
                    "ContextualTasks.EphemeralToolbarButton.ShownDuration")
                .empty());
      }));
}

// Under Pinning V2 with `kContextualTasksPinningV2LensToolbarButton`:
// - The unpinned Lens toolbar button is shown while the Lens overlay covers the
//   page or the side panel is open on the Lens results page.
// - The unpinned Contextual Tasks toolbar button is hidden in those two cases,
//   and otherwise behaves as usual.
// - A pinned button always shows.
// - The Lens toolbar button is highlighted while the Lens overlay covers the
//   page.
// - The Contextual Tasks toolbar button is not shown as active on the Lens
//   results page.
class ContextualTasksPinningV2LensToolbarButtonInteractiveTest
    : public ContextualTasksEphemeralPinButtonRefactorInteractiveTest {
 public:
  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksEphemeralPinButtonRefactorInteractiveTest::
            GetEnabledFeatures();
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksPinningV2LensToolbarButton, {}});
    return enabled_features;
  }

  void SetUpOnMainThread() override {
    ContextualTasksEphemeralPinButtonRefactorInteractiveTest::
        SetUpOnMainThread();
    // Let the embedded test server stand in for Google so that results pages
    // served from it are recognized as such.
    contextual_tasks::SetForcedEmbeddedPageHostOverride(
        contextual_tasks::HostOverride{
            .host = "www.google.com",
            .port = embedded_test_server()->port()});
  }

  void TearDownOnMainThread() override {
    inner_contents_.reset();
    contextual_tasks::SetForcedEmbeddedPageHostOverride(std::nullopt);
    ContextualTasksEphemeralPinButtonRefactorInteractiveTest::
        TearDownOnMainThread();
  }

  contextual_tasks::ContextualTasksPanelController* panel_controller() {
    return contextual_tasks::ContextualTasksPanelController::From(browser());
  }

  PinnedToolbarActions* pinned_actions() {
    return ToolbarButtonProvider::From(browser())->GetPinnedToolbarActions();
  }

  // The Lens toolbar button state can be refreshed from a posted task. Any
  // such task was posted before the quit closure below, so it has run by the
  // time the loop exits.
  auto FlushPostedTasks() {
    return Do([this]() {
      base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, run_loop.QuitClosure());
      run_loop.Run();
      ResetPinnedToolbarActionsLayoutIfAnimationsDisabled();
    });
  }

  // Loads a page that paints into `tab_id`. The Lens overlay only shows once
  // it has taken a screenshot of the page.
  auto LoadTestPage(ui::ElementIdentifier tab_id) {
    return Steps(NavigateWebContents(tab_id, GetTestURL()),
                 WaitForWebContentsPainted(tab_id));
  }

  // Opens the Lens overlay and waits until it covers the page. The overlay
  // takes a screenshot before it shows, so it does not open synchronously.
  auto OpenLensOverlay() {
    auto open_overlay = Do([this]() {
      // Allow the overlay to open without the permission dialog.
      PrefService* const prefs = browser()->GetProfile()->GetPrefs();
      prefs->SetBoolean(lens::prefs::kLensSharingPageScreenshotEnabled, true);
      prefs->SetBoolean(lens::prefs::kLensSharingPageContentEnabled, true);
      LensSearchController::From(browser()->GetActiveTabInterface())
          ->OpenLensOverlay(lens::LensOverlayInvocationSource::kAppMenu);
    });
    return Steps(std::move(open_overlay),
                 WaitForShow(LensOverlayController::kOverlayId),
                 FlushPostedTasks());
  }

  // Waits until the Lens overlay has finished initializing. A Lens session
  // whose overlay is still initializing is closed when its tab is backgrounded.
  auto WaitForLensOverlayInitialized() {
    DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                        kLensOverlayInitializedState);
    return Steps(
        PollState(kLensOverlayInitializedState,
                  [this]() {
                    LensOverlayController* const overlay_controller =
                        LensSearchController::From(
                            browser()->GetActiveTabInterface())
                            ->lens_overlay_controller();
                    return overlay_controller->IsOverlayShowing() &&
                           !overlay_controller->IsOverlayInitializing();
                  }),
        WaitForState(kLensOverlayInitializedState, true),
        StopObservingState(kLensOverlayInitializedState));
  }

  auto CloseLensOverlay() {
    auto close_overlay = Do([this]() {
      LensSearchController::From(browser()->GetActiveTabInterface())
          ->CloseLensSync(
              lens::LensOverlayDismissalSource::kOverlayCloseButton);
    });
    return Steps(std::move(close_overlay), FlushPostedTasks());
  }

  // Opens the Contextual Tasks side panel on Lens results.
  auto OpenSidePanelOnLensResults() {
    auto show_panel = Do([this]() {
      panel_controller()->Show(
          /*transition_from_tab=*/false,
          omnibox::ChromeAimEntryPoint::
              DESKTOP_CHROME_LENS_CONTEXTUAL_SEARCHBOX_ENTRY_POINT);
    });
    return Steps(std::move(show_panel), FlushPostedTasks());
  }

  auto CloseSidePanel() {
    return Steps(SimulateClosingContextualTaskSidePanel(), FlushPostedTasks());
  }

  // A results page URL that counts as Lens results: a Google search results
  // page that is not an AI Mode page.
  GURL GetLensResultsURL() {
    return embedded_test_server()->GetURL("www.google.com", "/search?q=lens");
  }

  // A results page URL that counts as an AI Mode page.
  GURL GetAiModeURL() {
    return embedded_test_server()->GetURL("g.ai", "/search?udm=50");
  }

  // Navigates the results page embedded in the open side panel to `url`, as
  // if the user had navigated within the panel. The test environment does not
  // create the WebUI's webview, so the first navigation attaches a stand-in
  // embedded page.
  auto NavigateSidePanelResultsTo(const GURL& url) {
    auto navigate = Do([this, url]() {
      // The WebUI drops its embedded page whenever its own main frame commits
      // a navigation. Let the WebUI finish loading first so that commit cannot
      // land while waiting on the inner navigation below and detach the
      // embedded page.
      content::WebContents* const side_panel_contents =
          GetSidePanelWebContents();
      ASSERT_TRUE(content::WaitForLoadStop(side_panel_contents));
      auto* const web_ui = static_cast<ContextualTasksUI*>(
          contextual_tasks::GetWebUiInterface(side_panel_contents));
      ASSERT_TRUE(web_ui);
      content::WebContents* inner_contents = web_ui->GetInnerWebContents();
      if (!inner_contents) {
        inner_contents_ = content::WebContents::Create(
            content::WebContents::CreateParams(browser()->GetProfile()));
        inner_contents = inner_contents_.get();
        web_ui->SetInnerWebContentsForTesting(inner_contents);
      }
      // The test server has no page at these URLs; the navigation still
      // commits (as a 404), which is all that matters here.
      content::TestNavigationObserver navigation_observer(inner_contents);
      inner_contents->GetController().LoadURL(url, content::Referrer(),
                                              ui::PAGE_TRANSITION_TYPED,
                                              std::string());
      navigation_observer.Wait();
      ASSERT_EQ(web_ui->GetInnerFrameUrl(), url);
    });
    return Steps(std::move(navigate), FlushPostedTasks());
  }

  auto CheckLensResultsOpen(bool expected) {
    return CheckResult(
        [this]() {
          return panel_controller()->IsPanelOpenForContextualTask() &&
                 panel_controller()->IsShowingLensResults();
        },
        expected, "Lens results open in the side panel");
  }

  auto CheckLensButtonShown(bool expected) {
    return CheckResult(
        [this]() {
          return pinned_actions()->IsActionPoppedOut(
              kActionSidePanelShowLensOverlayResults);
        },
        expected, "Lens action popped out");
  }

  auto CheckLensButtonHighlighted(bool expected) {
    return CheckResult(
        [this]() {
          return pinned_actions()->IsActionHighlighted(
              kActionSidePanelShowLensOverlayResults);
        },
        expected, "Lens action highlighted");
  }

  auto CheckLensOverlayShowing(bool expected) {
    return CheckResult(
        [this]() {
          LensSearchController* const search_controller =
              LensSearchController::From(browser()->GetActiveTabInterface());
          return !search_controller->IsOff() &&
                 !search_controller->IsClosing() &&
                 search_controller->lens_overlay_controller()
                     ->IsOverlayShowing();
        },
        expected, "Lens overlay showing");
  }

  auto CheckContextualTasksButtonShown(bool expected) {
    return CheckResult(
        [this]() {
          return pinned_actions()->IsActionPoppedOut(
              kActionSidePanelShowContextualTasks);
        },
        expected, "Contextual Tasks action popped out");
  }

  auto CheckContextualTasksButtonActive(bool expected) {
    return CheckResult(
        [this]() {
          return pinned_actions()->IsActionHighlighted(
              kActionSidePanelShowContextualTasks);
        },
        expected, "Contextual Tasks action active");
  }

  // Opens the Contextual Tasks side panel on an AI Mode thread.
  auto OpenSidePanelOnAiMode() {
    return Steps(SimulateOpeningContextualTaskSidePanel(), FlushPostedTasks());
  }

  auto SetPinned(actions::ActionId action_id, bool pinned) {
    auto update_pinned_state = Do([this, action_id, pinned]() {
      PinnedToolbarActionsModel::Get(browser()->GetProfile())
          ->UpdatePinnedState(action_id, pinned);
    });
    return Steps(std::move(update_pinned_state), FlushPostedTasks());
  }

  auto CheckPinned(actions::ActionId action_id) {
    return CheckResult(
        [this, action_id]() {
          return pinned_actions()->IsActionPinned(action_id);
        },
        true, "Action is pinned in the toolbar");
  }

 private:
  // Stand-in for the results page embedded in the side panel WebUI.
  std::unique_ptr<content::WebContents> inner_contents_;
};

// Neither button pinned: the Lens overlay shows the Lens toolbar button and
// hides the Contextual Tasks toolbar button.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       ShownWhileOverlayShowing) {
  RunTestSequence(SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
                  LoadTestPage(kFirstTab), CheckLensButtonShown(false),
                  OpenLensOverlay(), CheckLensResultsOpen(false),
                  CheckLensButtonShown(true), CheckLensButtonHighlighted(true),
                  CheckContextualTasksButtonShown(false), CloseLensOverlay(),
                  CheckLensButtonShown(false),
                  CheckLensButtonHighlighted(false));
}

// Neither button pinned: on an AI Mode side panel only the Contextual Tasks
// toolbar button shows. The Lens overlay opened over it swaps the buttons for
// as long as it is showing.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       OverlaySwapsButtonsOverAiModeSidePanel) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      LoadTestPage(kFirstTab), CreateTaskForTab(0), OpenSidePanelOnAiMode(),
      CheckLensResultsOpen(false), CheckLensButtonShown(false),
      CheckContextualTasksButtonShown(true), OpenLensOverlay(),
      CheckLensButtonShown(true), CheckLensButtonHighlighted(true),
      CheckContextualTasksButtonShown(false), CloseLensOverlay(),
      CheckLensButtonShown(false), CheckContextualTasksButtonShown(true));
}

// Neither button pinned: the Contextual Tasks toolbar button left behind by a
// closed side panel is hidden while the Lens overlay is showing.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       OverlayHidesClosedPanelContextualTasksButton) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      LoadTestPage(kFirstTab), CreateTaskForTab(0), OpenSidePanelOnAiMode(),
      CloseSidePanel(), CheckContextualTasksButtonShown(true),
      OpenLensOverlay(), CheckLensButtonShown(true),
      CheckContextualTasksButtonShown(false), CloseLensOverlay(),
      CheckLensButtonShown(false), CheckContextualTasksButtonShown(true));
}

// Neither button pinned: opening an AI Mode side panel while the Lens overlay
// is showing dismisses the overlay, so the Contextual Tasks toolbar button
// takes over from the Lens toolbar button.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       AiModeSidePanelOpenedOverOverlay) {
  RunTestSequence(SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
                  LoadTestPage(kFirstTab), CreateTaskForTab(0),
                  OpenLensOverlay(), CheckLensButtonShown(true),
                  CheckLensButtonHighlighted(true), OpenSidePanelOnAiMode(),
                  CheckLensOverlayShowing(false), CheckLensButtonShown(false),
                  CheckLensButtonHighlighted(false),
                  CheckContextualTasksButtonShown(true),
                  CheckContextualTasksButtonActive(true));
}

// Pinning the Contextual Tasks toolbar button while the side panel is on the
// Lens results page keeps it inactive.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       PinningContextualTasksOnLensResults) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab), CreateTaskForTab(0),
      OpenSidePanelOnLensResults(), CheckLensResultsOpen(true),
      SetPinned(kActionSidePanelShowContextualTasks, true),
      CheckPinned(kActionSidePanelShowContextualTasks),
      CheckContextualTasksButtonActive(false), CheckLensButtonShown(true));
}

// Pinning another action while the side panel is on the Lens results page
// re-evaluates the open side panel's toolbar button. The unpinned Contextual
// Tasks toolbar button stays hidden and inactive.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       PinningLensOnLensResults) {
  RunTestSequence(SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
                  CreateTaskForTab(0), OpenSidePanelOnLensResults(),
                  CheckLensResultsOpen(true),
                  CheckContextualTasksButtonShown(false),
                  SetPinned(kActionSidePanelShowLensOverlayResults, true),
                  CheckPinned(kActionSidePanelShowLensOverlayResults),
                  CheckContextualTasksButtonShown(false),
                  CheckContextualTasksButtonActive(false));
}

// Same as above with the Contextual Tasks toolbar button pinned: it stays
// inactive.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       PinningLensWhileContextualTasksPinnedOnLensResults) {
  RunTestSequence(SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
                  SetPinned(kActionSidePanelShowContextualTasks, true),
                  CreateTaskForTab(0), OpenSidePanelOnLensResults(),
                  CheckLensResultsOpen(true),
                  CheckContextualTasksButtonActive(false),
                  SetPinned(kActionSidePanelShowLensOverlayResults, true),
                  CheckPinned(kActionSidePanelShowLensOverlayResults),
                  CheckPinned(kActionSidePanelShowContextualTasks),
                  CheckContextualTasksButtonActive(false));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       FollowsActiveTab) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      LoadTestPage(kFirstTab), AddInstrumentedTab(kSecondTab, GetTestURL()),
      SelectTab(kTabStripElementId, 0), OpenLensOverlay(),
      WaitForLensOverlayInitialized(), CheckLensButtonShown(true),
      // The Lens overlay is not showing on the other tab.
      SelectTab(kTabStripElementId, 1), FlushPostedTasks(),
      CheckLensButtonShown(false),
      // The button comes back with the tab that has the Lens overlay.
      SelectTab(kTabStripElementId, 0), FlushPostedTasks(),
      CheckLensButtonShown(true));
}

// Neither button pinned: on the Lens results page only the Lens toolbar button
// shows.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       ShownWhileLensResultsOpen) {
  RunTestSequence(SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
                  CreateTaskForTab(0), OpenSidePanelOnLensResults(),
                  CheckLensResultsOpen(true), CheckLensButtonShown(true),
                  CheckContextualTasksButtonShown(false), CloseSidePanel(),
                  CheckLensResultsOpen(false), CheckLensButtonShown(false));
}

// The Lens toolbar button follows the open side panel as its results page
// navigates between Lens results and AI Mode.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       FollowsSidePanelNavigation) {
  RunTestSequence(SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
                  CreateTaskForTab(0), OpenSidePanelOnLensResults(),
                  CheckLensResultsOpen(true), CheckLensButtonShown(true),
                  // Navigating away from Lens results hides the button.
                  NavigateSidePanelResultsTo(GetAiModeURL()),
                  CheckLensResultsOpen(false), CheckLensButtonShown(false),
                  // Navigating back to Lens results shows it again.
                  NavigateSidePanelResultsTo(GetLensResultsURL()),
                  CheckLensResultsOpen(true), CheckLensButtonShown(true));
}

// Lens pinned, Contextual Tasks unpinned: the Lens toolbar button always shows,
// and the Contextual Tasks toolbar button still hides for Lens.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       LensPinned) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      LoadTestPage(kFirstTab),
      SetPinned(kActionSidePanelShowLensOverlayResults, true),
      CheckPinned(kActionSidePanelShowLensOverlayResults), CreateTaskForTab(0),
      // AI Mode side panel.
      OpenSidePanelOnAiMode(),
      CheckPinned(kActionSidePanelShowLensOverlayResults),
      CheckContextualTasksButtonShown(true),
      // Lens overlay.
      OpenLensOverlay(), CheckPinned(kActionSidePanelShowLensOverlayResults),
      CheckLensButtonHighlighted(true), CheckContextualTasksButtonShown(false),
      CloseLensOverlay(), CloseSidePanel(),
      // Lens results.
      OpenSidePanelOnLensResults(), CheckLensResultsOpen(true),
      CheckPinned(kActionSidePanelShowLensOverlayResults),
      CheckLensButtonHighlighted(false), CheckContextualTasksButtonShown(false),
      CheckContextualTasksButtonActive(false));
}

// Contextual Tasks pinned, Lens unpinned: the Contextual Tasks toolbar button
// always shows, but is not active on the Lens results page. The Lens toolbar
// button still shows for Lens only.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       ContextualTasksPinned) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      LoadTestPage(kFirstTab),
      SetPinned(kActionSidePanelShowContextualTasks, true),
      CheckPinned(kActionSidePanelShowContextualTasks), CreateTaskForTab(0),
      // AI Mode side panel.
      OpenSidePanelOnAiMode(), CheckPinned(kActionSidePanelShowContextualTasks),
      CheckContextualTasksButtonActive(true), CheckLensButtonShown(false),
      // Lens overlay.
      OpenLensOverlay(), CheckPinned(kActionSidePanelShowContextualTasks),
      CheckContextualTasksButtonActive(true), CheckLensButtonShown(true),
      CloseLensOverlay(), CloseSidePanel(),
      // Lens results.
      OpenSidePanelOnLensResults(), CheckLensResultsOpen(true),
      CheckPinned(kActionSidePanelShowContextualTasks),
      CheckContextualTasksButtonActive(false), CheckLensButtonShown(true));
}

// Both buttons pinned: both always show, but the Contextual Tasks toolbar
// button is not active on the Lens results page.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       BothPinned) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      LoadTestPage(kFirstTab),
      SetPinned(kActionSidePanelShowLensOverlayResults, true),
      SetPinned(kActionSidePanelShowContextualTasks, true), CreateTaskForTab(0),
      // AI Mode side panel.
      OpenSidePanelOnAiMode(),
      CheckPinned(kActionSidePanelShowLensOverlayResults),
      CheckPinned(kActionSidePanelShowContextualTasks),
      CheckContextualTasksButtonActive(true),
      // Lens overlay.
      OpenLensOverlay(), CheckPinned(kActionSidePanelShowLensOverlayResults),
      CheckPinned(kActionSidePanelShowContextualTasks), CloseLensOverlay(),
      CloseSidePanel(),
      // Lens results.
      OpenSidePanelOnLensResults(), CheckLensResultsOpen(true),
      CheckPinned(kActionSidePanelShowLensOverlayResults),
      CheckPinned(kActionSidePanelShowContextualTasks),
      CheckContextualTasksButtonActive(false));
}

// Neither button pinned: on an AI Mode side panel the Lens toolbar button does
// not show, and the Contextual Tasks toolbar button does.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       NotShownOnAiModeSidePanel) {
  RunTestSequence(SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
                  CreateTaskForTab(0), OpenSidePanelOnAiMode(),
                  CheckLensResultsOpen(false), CheckLensButtonShown(false),
                  CheckContextualTasksButtonShown(true));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       StaysForLensResultsAfterOverlayCloses) {
  RunTestSequence(SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
                  LoadTestPage(kFirstTab), CreateTaskForTab(0),
                  OpenSidePanelOnLensResults(), OpenLensOverlay(),
                  CheckLensButtonShown(true), CheckLensButtonHighlighted(true),
                  // The button stays for as long as the Lens results are open,
                  // but is only highlighted while the overlay is showing.
                  CloseLensOverlay(), CheckLensResultsOpen(true),
                  CheckLensButtonShown(true), CheckLensButtonHighlighted(false),
                  CheckContextualTasksButtonShown(false));
}

// Clicking the Lens toolbar button while the overlay is showing dismisses the
// overlay. Without Lens results, nothing is left for the button to show for.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       ClickingButtonDismissesOverlay) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      LoadTestPage(kFirstTab), OpenLensOverlay(),
      WaitForLensOverlayInitialized(), CheckLensButtonShown(true),
      PressButton(kPinnedToolbarActionShowSidePanelLensOverlayResultsElementId),
      WaitForHide(LensOverlayController::kOverlayId), FlushPostedTasks(),
      CheckLensButtonShown(false));
}

// Clicking the Lens toolbar button over open Lens results dismisses the
// overlay, but the button stays for as long as the Lens results are open.
IN_PROC_BROWSER_TEST_F(ContextualTasksPinningV2LensToolbarButtonInteractiveTest,
                       ClickingButtonKeepsItWhileLensResultsOpen) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      LoadTestPage(kFirstTab), CreateTaskForTab(0),
      OpenSidePanelOnLensResults(), OpenLensOverlay(),
      WaitForLensOverlayInitialized(), CheckLensButtonShown(true),
      PressButton(kPinnedToolbarActionShowSidePanelLensOverlayResultsElementId),
      WaitForHide(LensOverlayController::kOverlayId), FlushPostedTasks(),
      CheckLensResultsOpen(true), CheckLensButtonShown(true));
}

// With `kContextualTasksPinningV2LensToolbarButton` disabled, the Lens overlay
// and the Lens results do not change either toolbar button.
class ContextualTasksPinningV2LensToolbarButtonDisabledInteractiveTest
    : public ContextualTasksPinningV2LensToolbarButtonInteractiveTest {
 public:
  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    return ContextualTasksEphemeralPinButtonRefactorInteractiveTest::
        GetEnabledFeatures();
  }

  std::vector<base::test::FeatureRef> GetDisabledFeatures() override {
    std::vector<base::test::FeatureRef> disabled_features =
        ContextualTasksPinningV2LensToolbarButtonInteractiveTest::
            GetDisabledFeatures();
    disabled_features.push_back(
        contextual_tasks::kContextualTasksPinningV2LensToolbarButton);
    return disabled_features;
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksPinningV2LensToolbarButtonDisabledInteractiveTest,
    ButtonsUnchanged) {
  RunTestSequence(
      SignIntoEligibleAccount(), InstrumentTab(kFirstTab),
      LoadTestPage(kFirstTab), CreateTaskForTab(0),
      // Lens overlay.
      OpenLensOverlay(), CheckLensButtonShown(false), CloseLensOverlay(),
      // Lens results.
      OpenSidePanelOnLensResults(), CheckLensResultsOpen(true),
      CheckLensButtonShown(false), CheckContextualTasksButtonShown(true),
      CheckContextualTasksButtonActive(true),
      // Lens overlay over the side panel.
      OpenLensOverlay(), CheckLensButtonShown(false),
      CheckContextualTasksButtonShown(true),
      CheckContextualTasksButtonActive(true));
}

class ContextualTasksWebUIPinnedToolbarSuperGInteractiveTest
    : public ContextualTasksEphemeralButtonPinningV2InteractiveTest {
 public:
  std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        ContextualTasksEphemeralButtonPinningV2InteractiveTest::
            GetEnabledFeatures();
    enabled_features.push_back({features::kInitialWebUI, {}});
    enabled_features.push_back({features::kWebUIReloadButton, {}});
    enabled_features.push_back({features::kWebUIPinnedToolbarActions, {}});
    enabled_features.push_back(
        {contextual_tasks::kContextualTasksUnifyPinButtonLogos,
         {{"ContextualTasksUnifyPinButtonLogo", "super-g"}}});
    return enabled_features;
  }
};

IN_PROC_BROWSER_TEST_F(ContextualTasksWebUIPinnedToolbarSuperGInteractiveTest,
                       PinAndUnpinSuperGIconInWebUIToolbar) {
  RunTestSequence(
      SignIntoEligibleAccount(), Do([&]() {
        auto* const model =
            PinnedToolbarActionsModel::Get(browser()->GetProfile());
        auto* const pinned_actions =
            ToolbarButtonProvider::From(browser())->GetPinnedToolbarActions();
        ASSERT_NE(model, nullptr);
        ASSERT_NE(pinned_actions, nullptr);

        model->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
        EXPECT_TRUE(pinned_actions->IsActionPinned(
            kActionSidePanelShowContextualTasks));

        model->UpdatePinnedState(kActionSidePanelShowContextualTasks, false);
        EXPECT_FALSE(pinned_actions->IsActionPinned(
            kActionSidePanelShowContextualTasks));
      }));
}

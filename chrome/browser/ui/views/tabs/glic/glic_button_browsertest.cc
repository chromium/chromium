// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/test/run_until.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/context_hub/record_replay/skill_recording_service.h"
#include "chrome/browser/context_hub/record_replay/skill_recording_service_factory.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_ui_state.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/resources/grit/glic_browser_resources.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/glic/test_support/scoped_geic_test_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/custom_theme_supplier.h"
#include "chrome/browser/themes/theme_helper.h"
#include "chrome/browser/themes/theme_properties.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/agents/agent_tab_strip_button.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/glic/glic_button_interface.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/tabs/glic/tab_strip_glic_button.h"
#include "chrome/browser/ui/views/tabs/tab_strip_action_container.h"
#include "chrome/browser/ui/views/tabs/tab_strip_control_button.h"
#include "chrome/browser/ui/views/toolbar/test_support/glic_button_test_accessor.h"
#include "chrome/browser/ui/views/toolbar/toolbar_glic_actor_task_icon.h"
#include "chrome/browser/ui/views/toolbar/toolbar_glic_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/prefs/pref_service.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom-shared.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/event_constants.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/mouse_watcher.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace glic {
namespace {

// Returns the agent buttons of type `T` in `container`.
template <typename T>
std::vector<T*> GetAgentButtons(views::View* container) {
  std::vector<T*> buttons;
  for (views::View* child : container->children()) {
    if (auto* button = views::AsViewClass<T>(child)) {
      buttons.push_back(button);
    }
  }
  return buttons;
}

class GlicButtonTest : public InProcessBrowserTest {
 public:
  GlicButtonTest()
      : glic_test_env_({},
                       GetDefaultEnabledGlicTestFeatures(),
                       GetDisabledFeatures()) {}

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
  }

 protected:
  glic::TabStripGlicButton* glic_button() {
    return views::AsViewClass<glic::TabStripGlicButton>(
        glic::GlicButtonInterface::FromBrowser(browser()));
  }

  GlicKeyedService* glic_service() {
    return GlicKeyedServiceFactory::GetGlicKeyedService(
        browser()->GetProfile());
  }

  void WaitForGlicPanelShow() {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return glic_service()->instance_coordinator().IsAnyPanelShowing();
    })) << "Glic panel should have been shown";
  }

 private:
  static std::vector<base::test::FeatureRef> GetDisabledFeatures() {
    std::vector<base::test::FeatureRef> disabled =
        GetDefaultDisabledGlicTestFeatures();
    disabled.push_back(features::kGlicHorizontalTabToolbarButton);
    return disabled;
  }

  GlicTestEnvironment glic_test_env_;
};

// Returns true if `button`'s normal-state icon is the image resource
// `resource_id`. ResourceBundle caches one ImageSkia per resource id, so
// comparing backing objects identifies which resource was selected. This
// matters because in unbranded builds the Glic and GEiC resources
// intentionally point at the same placeholder art, so a pixel comparison would
// pass even if the wrong resource were chosen.
bool NormalIconIsResource(views::LabelButton* button, int resource_id) {
  const std::optional<ui::ImageModel>& model =
      button->GetImageModel(views::Button::STATE_NORMAL);
  if (!model.has_value() || !model->IsImage()) {
    return false;
  }
  const gfx::ImageSkia* expected =
      ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(resource_id);
  return expected &&
         model->GetImage().AsImageSkia().BackedBySameObjectAs(*expected);
}

const gfx::VectorIcon* GetButtonVectorIcon(const views::LabelButton* button) {
  const std::optional<ui::ImageModel>& model =
      button->GetImageModel(views::Button::STATE_NORMAL);
  if (!model.has_value() || !model->IsVectorIcon()) {
    return nullptr;
  }
  return model->GetVectorIcon().vector_icon();
}

// By default the button shows the Glic spark.
IN_PROC_BROWSER_TEST_F(GlicButtonTest, NormalIconIsGlicIcon) {
  ASSERT_TRUE(glic_button());
  EXPECT_TRUE(NormalIconIsResource(glic_button(), IDR_GLIC_BUTTON_ALT_ICON));
  const auto& spec = glic::GetGlicProviderSpec(browser()->GetProfile());
  EXPECT_EQ(spec.GetSettingsSectionId(), glic::kGeminiSettingsSectionId);
  EXPECT_EQ(spec.GetSettingsSubpage(), chrome::kGlicSettingsSubpage);
  EXPECT_EQ(spec.GetEntryPointIconId(), IDR_GLIC_BUTTON_ALT_ICON);
}

// With Gemini Enterprise enabled for the profile, the button shows the GEiC
// icon instead.
class GlicButtonGeicIconTest : public GlicButtonTest {
 private:
  ScopedGeicTestFeatures geic_features_;
};

IN_PROC_BROWSER_TEST_F(GlicButtonGeicIconTest, NormalIconIsGeicIcon) {
  ASSERT_TRUE(glic_button());
  EXPECT_TRUE(NormalIconIsResource(glic_button(), IDR_GEIC_BUTTON_ICON));
  const auto& spec = glic::GetGlicProviderSpec(browser()->GetProfile());
  EXPECT_EQ(spec.GetSettingsSectionId(),
            glic::kGeminiEnterpriseSettingsSectionId);
  EXPECT_EQ(spec.GetSettingsSubpage(), chrome::kGlicEnterpriseSettingsSubpage);
  EXPECT_EQ(spec.GetEntryPointIconId(), IDR_GEIC_BUTTON_ICON);
}

IN_PROC_BROWSER_TEST_F(GlicButtonTest, ContextMenuPinned) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      glic::prefs::kGlicPinnedToTabstrip, true);

  glic_button()->ShowContextMenuForViewImpl(glic_button(), gfx::Point(),
                                            ui::mojom::MenuSourceType::kMouse);
  EXPECT_TRUE(glic_button()->IsContextMenuShowingForTest());
}

IN_PROC_BROWSER_TEST_F(GlicButtonTest, ContextMenuUnpinned) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      glic::prefs::kGlicPinnedToTabstrip, false);

  glic_button()->ShowContextMenuForViewImpl(glic_button(), gfx::Point(),
                                            ui::mojom::MenuSourceType::kMouse);
  EXPECT_FALSE(glic_button()->IsContextMenuShowingForTest());
}

IN_PROC_BROWSER_TEST_F(GlicButtonTest, UnpinCommand) {
  PrefService* profile_prefs = browser()->GetProfile()->GetPrefs();
  profile_prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, true);

  glic_button()->ExecuteCommand(IDC_GLIC_TOGGLE_PIN, ui::EF_NONE);
  EXPECT_FALSE(profile_prefs->GetBoolean(glic::prefs::kGlicPinnedToTabstrip));
}

IN_PROC_BROWSER_TEST_F(GlicButtonTest, GetAnchorBoundsInScreenExcludesInsets) {
  TabStripGlicButton* button = glic_button();
  ASSERT_TRUE(button);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  const gfx::Insets insets = button->GetInsets();
  ASSERT_FALSE(insets.IsEmpty());

  const views::View* view = button;
  gfx::Rect expected = view->GetBoundsInScreen();
  expected.Inset(insets);
  ASSERT_FALSE(expected.IsEmpty());
  EXPECT_EQ(view->GetAnchorBoundsInScreen(), expected);
  EXPECT_NE(view->GetAnchorBoundsInScreen(), view->GetBoundsInScreen());
}

std::optional<size_t> FindMenuItemIndex(const ui::MenuModel* menu_model,
                                        int command_id) {
  for (size_t i = 0; i < menu_model->GetItemCount(); ++i) {
    if (menu_model->GetCommandIdAt(i) == command_id) {
      return i;
    }
  }
  return std::nullopt;
}

IN_PROC_BROWSER_TEST_F(GlicButtonTest, ContextMenuHidesRecordReplayByDefault) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      glic::prefs::kGlicPinnedToTabstrip, true);

  glic_button()->ShowContextMenuForViewImpl(glic_button(), gfx::Point(),
                                            ui::mojom::MenuSourceType::kMouse);
  ASSERT_TRUE(glic_button()->IsContextMenuShowingForTest());
  const ui::MenuModel* menu_model = glic_button()->GetMenuModelForTesting();
  ASSERT_TRUE(menu_model);
  EXPECT_FALSE(FindMenuItemIndex(
                   menu_model, TabStripGlicButton::kRecordReplayToggleCommandId)
                   .has_value());
}

class GlicButtonRecordReplayTest : public GlicButtonTest {
 private:
  base::test::ScopedFeatureList record_replay_feature_list_{
      browser::context_hub::mojom::kRecordReplay};
};

IN_PROC_BROWSER_TEST_F(GlicButtonRecordReplayTest,
                       ContextMenuTogglesSkillRecording) {
  Profile* profile = browser()->GetProfile();
  profile->GetPrefs()->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, true);

  context_hub::SkillRecordingService* service =
      SkillRecordingServiceFactory::GetForProfile(profile);
  ASSERT_TRUE(service);
  EXPECT_FALSE(service->is_recording());

  glic_button()->ShowContextMenuForViewImpl(glic_button(), gfx::Point(),
                                            ui::mojom::MenuSourceType::kMouse);
  ASSERT_TRUE(glic_button()->IsContextMenuShowingForTest());
  const ui::MenuModel* menu_model = glic_button()->GetMenuModelForTesting();
  ASSERT_TRUE(menu_model);
  std::optional<size_t> item_index = FindMenuItemIndex(
      menu_model, TabStripGlicButton::kRecordReplayToggleCommandId);
  ASSERT_TRUE(item_index.has_value());
  EXPECT_EQ(menu_model->GetLabelAt(*item_index),
            l10n_util::GetStringUTF16(IDS_GLIC_BUTTON_CXMENU_RECORD_SKILL));

  glic_button()->ExecuteCommand(
      TabStripGlicButton::kRecordReplayToggleCommandId, ui::EF_NONE);
  EXPECT_TRUE(service->is_recording());

  glic_button()->ShowContextMenuForViewImpl(glic_button(), gfx::Point(),
                                            ui::mojom::MenuSourceType::kMouse);
  menu_model = glic_button()->GetMenuModelForTesting();
  ASSERT_TRUE(menu_model);
  item_index = FindMenuItemIndex(
      menu_model, TabStripGlicButton::kRecordReplayToggleCommandId);
  ASSERT_TRUE(item_index.has_value());
  EXPECT_EQ(menu_model->GetLabelAt(*item_index),
            l10n_util::GetStringUTF16(IDS_GLIC_BUTTON_CXMENU_STOP_RECORDING));

  glic_button()->ExecuteCommand(
      TabStripGlicButton::kRecordReplayToggleCommandId, ui::EF_NONE);
  EXPECT_FALSE(service->is_recording());
}

IN_PROC_BROWSER_TEST_F(GlicButtonRecordReplayTest,
                       ContextMenuHidesRecordReplayWithoutGlicConsent) {
  Profile* profile = browser()->GetProfile();
  profile->GetPrefs()->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, true);
  SetFRECompletion(profile, prefs::FreStatus::kNotStarted);

  context_hub::SkillRecordingService* service =
      SkillRecordingServiceFactory::GetForProfile(profile);
  ASSERT_TRUE(service);
  EXPECT_FALSE(service->is_recording());

  glic_button()->ShowContextMenuForViewImpl(glic_button(), gfx::Point(),
                                            ui::mojom::MenuSourceType::kMouse);
  ASSERT_TRUE(glic_button()->IsContextMenuShowingForTest());
  const ui::MenuModel* menu_model = glic_button()->GetMenuModelForTesting();
  ASSERT_TRUE(menu_model);
  EXPECT_FALSE(
      FindMenuItemIndex(menu_model,
                        TabStripGlicButton::kRecordReplayToggleCommandId)
          .has_value());

  glic_button()->ExecuteCommand(
      TabStripGlicButton::kRecordReplayToggleCommandId, ui::EF_NONE);
  EXPECT_FALSE(service->is_recording());
}

IN_PROC_BROWSER_TEST_F(GlicButtonTest, TooltipAndA11yTextForOpening) {
  EXPECT_FALSE(glic_service()->instance_coordinator().IsAnyPanelShowing());
  EXPECT_EQ(glic_button()->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP));
}

// Tests using programmatic window activation are flaky on Linux.
// TODO(crbug.com/428742560): De-flake for Linux.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_TooltipAndA11yTextWhileGlicWindowOpen \
  DISABLED_TooltipAndA11yTextWhileGlicWindowOpen
#else
#define MAYBE_TooltipAndA11yTextWhileGlicWindowOpen \
  TooltipAndA11yTextWhileGlicWindowOpen
#endif  // BUILDFLAG(IS_LINUX)
IN_PROC_BROWSER_TEST_F(GlicButtonTest,
                       MAYBE_TooltipAndA11yTextWhileGlicWindowOpen) {
  if (base::FeatureList::IsEnabled(features::kGlicMultiInstance)) {
    // TODO(b/453696965): Broken in multi-instance.
    GTEST_SKIP() << "Skipping for kGlicMultiInstance";
  }
  // Toggle to open the glic window.
  glic_service()->ToggleUI(browser(), false,
                           mojom::InvocationSource::kTopChromeButton);
  WaitForGlicPanelShow();

  EXPECT_EQ(glic_button()->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP_CLOSE));
  EXPECT_EQ(glic_button()->GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP_CLOSE));
}

class TestCustomThemeSupplier : public CustomThemeSupplier {
 public:
  TestCustomThemeSupplier() : CustomThemeSupplier(ThemeType::kExtension) {}

  void SetColor(int id, SkColor color) override { colors_[id] = color; }

  bool GetColor(int id, SkColor* color) const override {
    auto it = colors_.find(id);
    if (it != colors_.end()) {
      *color = it->second;
      return true;
    }
    return false;
  }

 protected:
  ~TestCustomThemeSupplier() override = default;

 private:
  std::map<int, SkColor> colors_;
};
class FakeThemeService : public ThemeService {
 public:
  explicit FakeThemeService(Profile* profile)
      : ThemeService(profile, GetFakeThemeHelper()) {}

  CustomThemeSupplier* GetThemeSupplier() const override {
    return theme_supplier_ ? theme_supplier_.get()
                           : ThemeService::GetThemeSupplier();
  }

  bool UsingExtensionTheme() const override {
    return is_using_extension_theme_ || ThemeService::UsingExtensionTheme();
  }
  void set_using_extension_theme(bool value) {
    is_using_extension_theme_ = value;
  }

  void SetCustomThemeSupplier(
      scoped_refptr<CustomThemeSupplier> theme_supplier) {
    theme_supplier_ = std::move(theme_supplier);
  }

 private:
  static const ThemeHelper& GetFakeThemeHelper() {
    static base::NoDestructor<ThemeHelper> helper;
    return *helper;
  }

  scoped_refptr<CustomThemeSupplier> theme_supplier_;
  bool is_using_extension_theme_ = false;
};

class GlicButtonThemeTest : public GlicButtonTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    GlicButtonTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating([](content::BrowserContext* context) {
                  ThemeServiceFactory::GetInstance()->SetTestingFactory(
                      context,
                      base::BindRepeating([](content::BrowserContext* context)
                                              -> std::unique_ptr<KeyedService> {
                        auto service = std::make_unique<FakeThemeService>(
                            static_cast<Profile*>(context));
                        service->Init();
                        return service;
                      }));
                }));
  }

  void SetUpOnMainThread() override {
    GlicButtonTest::SetUpOnMainThread();
    // `TabStripGlicButton` selects between active- and inactive-frame colors
    // based on `Widget::ShouldPaintAsActive()`, while the tests below assert
    // active-frame theme colors. Lock active painting so parallel browser_tests
    // windows stealing OS focus do not flip the button to inactive colors.
    paint_as_active_lock_ = BrowserView::GetBrowserViewForBrowser(browser())
                                ->GetWidget()
                                ->LockPaintAsActive();
  }

  void TearDownOnMainThread() override {
    paint_as_active_lock_.reset();
    GlicButtonTest::TearDownOnMainThread();
  }

 private:
  base::CallbackListSubscription create_services_subscription_;
  std::unique_ptr<views::Widget::PaintAsActiveLock> paint_as_active_lock_;
};

IN_PROC_BROWSER_TEST_F(GlicButtonThemeTest, CustomThemeFallback) {
  FakeThemeService* fake_theme_service = static_cast<FakeThemeService*>(
      ThemeServiceFactory::GetForProfile(browser()->GetProfile()));
  ASSERT_TRUE(fake_theme_service);

  // 1. By default, the button should not use the fallback text color.
  EXPECT_NE(glic_button()->GetTextColorForTesting(views::Button::STATE_NORMAL),
            glic_button()->GetColorProvider()->GetColor(
                kColorTabForegroundInactiveFrameActive));

  // 2. Enable the custom theme fallback in the fake theme service.
  fake_theme_service->set_using_extension_theme(true);

  // Trigger OnThemeChanged to update the button colors.
  glic_button()->OnThemeChanged();

  // 3. Verify that the button now uses the custom theme fallback color.
  EXPECT_EQ(glic_button()->GetTextColorForTesting(views::Button::STATE_NORMAL),
            glic_button()->GetColorProvider()->GetColor(
                kColorTabForegroundInactiveFrameActive));
}

IN_PROC_BROWSER_TEST_F(GlicButtonThemeTest,
                       CustomThemeDarkBackgroundHasLightTextColor) {
  FakeThemeService* fake_theme_service = static_cast<FakeThemeService*>(
      ThemeServiceFactory::GetForProfile(browser()->GetProfile()));
  ASSERT_TRUE(fake_theme_service);

  auto theme_supplier = base::MakeRefCounted<TestCustomThemeSupplier>();
  theme_supplier->SetColor(ThemeProperties::COLOR_FRAME_ACTIVE, SK_ColorBLACK);
  theme_supplier->SetColor(
      ThemeProperties::COLOR_TAB_BACKGROUND_INACTIVE_FRAME_ACTIVE,
      SkColorSetRGB(0x20, 0x20, 0x20));
  fake_theme_service->set_using_extension_theme(true);
  fake_theme_service->SetCustomThemeSupplier(theme_supplier);
  glic_button()->OnThemeChanged();

  const SkColor text_color =
      glic_button()->GetTextColorForTesting(views::Button::STATE_NORMAL);
  const SkColor expected_fg_color = glic_button()->GetColorProvider()->GetColor(
      kColorTabForegroundInactiveFrameActive);
  EXPECT_EQ(text_color, expected_fg_color);

  // The text color must be light and contrast adequately with the dark
  // background.
  const SkColor bg_color = glic_button()->GetColorProvider()->GetColor(
      kColorNewTabButtonCRBackgroundFrameActive);
  EXPECT_FALSE(color_utils::IsDark(text_color));
  EXPECT_GE(color_utils::GetContrastRatio(text_color, bg_color),
            color_utils::kMinimumReadableContrastRatio);
}

class ToolbarGlicButtonThemeTest : public InProcessBrowserTest {
 public:
  ToolbarGlicButtonThemeTest()
      : glic_test_env_({},
                       GetEnabledFeatures(),
                       GetDefaultDisabledGlicTestFeatures()) {}

  void SetUpInProcessBrowserTestFixture() override {
    InProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating([](content::BrowserContext* context) {
                  ThemeServiceFactory::GetInstance()->SetTestingFactory(
                      context,
                      base::BindRepeating([](content::BrowserContext* context)
                                              -> std::unique_ptr<KeyedService> {
                        auto service = std::make_unique<FakeThemeService>(
                            static_cast<Profile*>(context));
                        service->Init();
                        return service;
                      }));
                }));
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    // Keep the browser widget painting as active so parallel browser_tests
    // windows stealing OS focus do not trigger `PaintAsActive` visual state
    // changes mid-test.
    paint_as_active_lock_ = BrowserView::GetBrowserViewForBrowser(browser())
                                ->GetWidget()
                                ->LockPaintAsActive();
  }

  void TearDownOnMainThread() override {
    paint_as_active_lock_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  GlicButtonTestAccessor glic_button() {
    return GlicButtonTestAccessor(browser());
  }

 private:
  static std::vector<base::test::FeatureRef> GetEnabledFeatures() {
    std::vector<base::test::FeatureRef> enabled =
        GetDefaultEnabledGlicTestFeatures();
    enabled.push_back(features::kGlicHorizontalTabToolbarButton);
    return enabled;
  }

  GlicTestEnvironment glic_test_env_;
  base::CallbackListSubscription create_services_subscription_;
  std::unique_ptr<views::Widget::PaintAsActiveLock> paint_as_active_lock_;
};

IN_PROC_BROWSER_TEST_F(ToolbarGlicButtonThemeTest, CustomThemeFallback) {
  FakeThemeService* fake_theme_service = static_cast<FakeThemeService*>(
      ThemeServiceFactory::GetForProfile(browser()->GetProfile()));
  ASSERT_TRUE(fake_theme_service);
  ASSERT_TRUE(glic_button().GetControl());

  // 1. By default, the button should not use the fallback text color.
  EXPECT_NE(glic_button().GetTextColor(),
            glic_button().GetColorProvider()->GetColor(
                kColorAvatarButtonHighlightDefaultForeground));

  // 2. Enable the custom theme fallback in the fake theme service.
  fake_theme_service->set_using_extension_theme(true);

  // Trigger OnThemeChanged to update the button colors.
  glic_button().OnThemeChanged();

  // 3. Verify that the button now uses the custom theme fallback color.
  EXPECT_EQ(glic_button().GetTextColor(),
            glic_button().GetColorProvider()->GetColor(
                kColorAvatarButtonHighlightDefaultForeground));
}

IN_PROC_BROWSER_TEST_F(ToolbarGlicButtonThemeTest,
                       CustomThemeDarkBackgroundHasLightTextColor) {
  FakeThemeService* fake_theme_service = static_cast<FakeThemeService*>(
      ThemeServiceFactory::GetForProfile(browser()->GetProfile()));
  ASSERT_TRUE(fake_theme_service);
  ASSERT_TRUE(glic_button().GetControl());

  auto theme_supplier = base::MakeRefCounted<TestCustomThemeSupplier>();
  theme_supplier->SetColor(ThemeProperties::COLOR_FRAME_ACTIVE, SK_ColorBLACK);
  theme_supplier->SetColor(
      ThemeProperties::COLOR_TAB_BACKGROUND_INACTIVE_FRAME_ACTIVE,
      SkColorSetRGB(0x20, 0x20, 0x20));
  fake_theme_service->set_using_extension_theme(true);
  fake_theme_service->SetCustomThemeSupplier(theme_supplier);
  glic_button().OnThemeChanged();

  const SkColor text_color = glic_button().GetTextColor();
  const SkColor expected_fg_color = glic_button().GetColorProvider()->GetColor(
      kColorAvatarButtonHighlightDefaultForeground);
  EXPECT_EQ(text_color, expected_fg_color);

  // The text color must be light and contrast adequately with the dark
  // background.
  const SkColor bg_color = glic_button().GetColorProvider()->GetColor(
      kColorAvatarButtonHighlightDefault);
  EXPECT_FALSE(color_utils::IsDark(text_color));
  EXPECT_GE(color_utils::GetContrastRatio(text_color, bg_color),
            color_utils::kMinimumReadableContrastRatio);
}

class ToolbarGlicActivityHubTest : public InProcessBrowserTest {
 public:
  ToolbarGlicActivityHubTest()
      : glic_test_env_({},
                       GetEnabledFeatures(),
                       GetDefaultDisabledGlicTestFeatures()) {}

 protected:
  ToolbarView* toolbar() {
    return BrowserView::GetBrowserViewForBrowser(browser())->toolbar();
  }

  void UpdateGlicSplitButtonUi(const GlicSplitButtonUiState& state) {
    ToolbarView* toolbar_view = toolbar();
    toolbar_view->UpdateGlicSplitButtonUi(state);
    // Flush any deferred nudge show/hide queued when the OS cursor happens to
    // rest over `ToolbarView` on a Swarming bot.
    static_cast<views::MouseWatcherListener*>(toolbar_view)
        ->MouseMovedOutOfHost();
  }

 private:
  static std::vector<base::test::FeatureRef> GetEnabledFeatures() {
    std::vector<base::test::FeatureRef> enabled =
        GetDefaultEnabledGlicTestFeatures();
    enabled.push_back(features::kGlicHorizontalTabToolbarButton);
    enabled.push_back(features::kGlicActivityHub);
    return enabled;
  }

  GlicTestEnvironment glic_test_env_;
};

IN_PROC_BROWSER_TEST_F(ToolbarGlicActivityHubTest,
                       UpdateGlicSplitButtonUiTransitions) {
  gfx::ScopedAnimationDurationScaleMode disable_animations(
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);

  ToolbarView* toolbar_view = toolbar();
  ASSERT_TRUE(toolbar_view);
  auto* primary_button = views::AsViewClass<ToolbarGlicButton>(
      GlicButtonInterface::FromBrowser(browser()));
  ASSERT_TRUE(primary_button);
  const std::u16string default_label(primary_button->GetText());
  ASSERT_FALSE(default_label.empty());
  auto* secondary_button = toolbar_view->glic_secondary_button();
  ASSERT_TRUE(secondary_button);

  // 1. Show kChevron: primary button stays expanded, secondary is focusable.
  GlicSplitButtonUiState state;
  state.secondary_action = GlicSplitButtonUiState::SecondaryAction::kChevron;
  UpdateGlicSplitButtonUi(state);
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_TRUE(secondary_button->IsFocusable());
  EXPECT_EQ(secondary_button->GetText(), u"");
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kKeyboardArrowDownIcon);
  EXPECT_EQ(secondary_button->GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_GLIC_ACTIVITY_INDICATOR_TOOLTIP));
  EXPECT_EQ(primary_button->GetText(), default_label);

  // 2. Transition from kChevron to kText alerts collapses primary button and
  // updates per-alert icons and tooltips.
  state.secondary_action = GlicSplitButtonUiState::SecondaryAction::kText;
  state.secondary_icon = GlicSplitButtonUiState::SecondaryIcon::kCursorSpark;
  state.secondary_label = u"Check task";
  UpdateGlicSplitButtonUi(state);
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_TRUE(secondary_button->IsFocusable());
  EXPECT_TRUE(toolbar_view->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(secondary_button->GetText(), u"Check task");
  EXPECT_EQ(secondary_button->GetTooltipText(), u"Check task");
  EXPECT_EQ(GetButtonVectorIcon(secondary_button), &kCursorSparkIcon);
  EXPECT_EQ(primary_button->GetText(), u"");

  state.secondary_icon = GlicSplitButtonUiState::SecondaryIcon::kTaskSpark;
  state.secondary_label = u"Task done";
  UpdateGlicSplitButtonUi(state);
  EXPECT_TRUE(toolbar_view->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(secondary_button->GetText(), u"Task done");
  EXPECT_EQ(secondary_button->GetTooltipText(), u"Task done");
  EXPECT_EQ(
      GetButtonVectorIcon(secondary_button),
      features::IsRoundedIconsEnabled() ? &kTaskSparkIcon : &kTaskSparkOldIcon);

  state.secondary_icon = GlicSplitButtonUiState::SecondaryIcon::kChatSpark;
  state.secondary_label = u"Response ready";
  UpdateGlicSplitButtonUi(state);
  EXPECT_TRUE(toolbar_view->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(secondary_button->GetText(), u"Response ready");
  EXPECT_EQ(secondary_button->GetTooltipText(), u"Response ready");
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kChatSparkIcon);

  // 3. Transition from kText back to kChevron clears the secondary label,
  // restores the primary button label, and keeps the chevron focusable.
  state.secondary_action = GlicSplitButtonUiState::SecondaryAction::kChevron;
  state.secondary_icon = GlicSplitButtonUiState::SecondaryIcon::kNone;
  state.secondary_label = u"";
  UpdateGlicSplitButtonUi(state);
  EXPECT_TRUE(secondary_button->GetVisible());
  EXPECT_TRUE(secondary_button->IsFocusable());
  EXPECT_FALSE(toolbar_view->GetIsShowingGlicSecondaryNudge());
  EXPECT_EQ(secondary_button->GetText(), u"");
  EXPECT_EQ(GetButtonVectorIcon(secondary_button),
            &vector_icons::kKeyboardArrowDownIcon);
  EXPECT_EQ(secondary_button->GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_GLIC_ACTIVITY_INDICATOR_TOOLTIP));
  EXPECT_EQ(primary_button->GetText(), default_label);

  // 4. Transition from kChevron to kNone hides the secondary button.
  state.secondary_action = GlicSplitButtonUiState::SecondaryAction::kNone;
  UpdateGlicSplitButtonUi(state);
  EXPECT_FALSE(secondary_button->GetVisible());
}

class TabStripGlicButtonAgentsTest : public InProcessBrowserTest {
 public:
  TabStripGlicButtonAgentsTest()
      : glic_test_env_({}, GetEnabledFeatures(), GetDisabledFeatures()) {}

 protected:
  TabStripGlicButton* glic_button() {
    return views::AsViewClass<TabStripGlicButton>(
        GlicButtonInterface::FromBrowser(browser()));
  }

  // Ensures `toolbar` is wide enough that FlexLayout does not overflow the
  // toolbar agent container on narrow test displays (where the OS may clamp
  // top-level widget bounds). SetSize() lays out `toolbar` directly; callers
  // must not call RunScheduledLayout() afterward, as that re-lays out the root
  // widget and restores the clamped size.
  static void EnsureToolbarFitsPreferredWidth(ToolbarView* toolbar) {
    if (const int preferred_width = toolbar->GetPreferredSize().width();
        toolbar->width() < preferred_width) {
      toolbar->SetSize(gfx::Size(preferred_width, toolbar->height()));
    }
  }

 private:
  static std::vector<base::test::FeatureRef> GetEnabledFeatures() {
    std::vector<base::test::FeatureRef> enabled =
        GetDefaultEnabledGlicTestFeatures();
    enabled.push_back(features::kAgents);
    return enabled;
  }

  static std::vector<base::test::FeatureRef> GetDisabledFeatures() {
    std::vector<base::test::FeatureRef> disabled =
        GetDefaultDisabledGlicTestFeatures();
    disabled.push_back(features::kGlicHorizontalTabToolbarButton);
    // Disable `kInitialWebUI` so intervening toolbar controls remain native
    // Views children rather than moving into `WebUIToolbarWebView` under
    // fieldtrial_testing_config.json when checking left-of-profile ordering.
    disabled.push_back(features::kInitialWebUI);
    return disabled;
  }

  GlicTestEnvironment glic_test_env_;
};

IN_PROC_BROWSER_TEST_F(TabStripGlicButtonAgentsTest,
                       IconOnlyAndShapedLikeTabSearchButton) {
  TabStripGlicButton* button = glic_button();
  ASSERT_TRUE(button);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  EXPECT_TRUE(button->GetText().empty());
  EXPECT_EQ(button->GetContentsBounds().size(),
            TabStripControlButton::kButtonSize);
  EXPECT_EQ(button->GetLeftCornerRadius(), 10);
  EXPECT_EQ(button->GetRightCornerRadius(), 10);
  EXPECT_EQ(button->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP));
}

IN_PROC_BROWSER_TEST_F(TabStripGlicButtonAgentsTest,
                       AgentButtonsMoveToTabStripLeftOfGlic) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  auto paint_as_active_lock = browser_view->GetWidget()->LockPaintAsActive();

  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  constexpr char kAgentIdA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  constexpr char kAgentIdB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
  agents::Agent a(kAgentIdA);
  a.title = u"Agent A";
  a.icon = agents::Agent::GetPlaceholderIcon();
  agents::Agent b(kAgentIdB);
  b.title = u"Agent B";
  b.icon = agents::Agent::GetPlaceholderIcon();
  service->SetAgentsForTesting({std::move(a), std::move(b)});

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kTabStrip));

  views::test::RunScheduledLayout(browser_view);

  ToolbarView* toolbar = browser_view->toolbar();
  ToolbarButtonProvider* button_provider =
      ToolbarButtonProvider::From(browser());
  ASSERT_TRUE(button_provider);
  TabStripGlicButton* glic_btn = glic_button();
  agents::AgentToolbarButtonsContainer* tabstrip_container =
      browser_view->GetTabStripAgentToolbarButtonsContainer();
  agents::AgentToolbarButtonsContainer* toolbar_container =
      toolbar->agent_buttons_container_for_testing();
  ASSERT_TRUE(glic_btn);
  ASSERT_TRUE(tabstrip_container);
  ASSERT_TRUE(toolbar_container);

  // When Gemini is visible in the tab strip, agent buttons appear in the tab
  // strip immediately left of Gemini and are hidden in the toolbar.
  EXPECT_TRUE(glic_btn->GetVisible());
  EXPECT_TRUE(tabstrip_container->GetVisible());
  EXPECT_FALSE(toolbar_container->GetVisible());
  EXPECT_EQ(button_provider->GetAgentToolbarButtonsContainer(),
            tabstrip_container);

  views::View* action_container = tabstrip_container->parent();
  ASSERT_EQ(action_container, glic_btn->parent());
  const std::optional<size_t> agent_index =
      action_container->GetIndexOf(tabstrip_container);
  const std::optional<size_t> glic_index =
      action_container->GetIndexOf(glic_btn);
  ASSERT_TRUE(agent_index.has_value());
  ASSERT_TRUE(glic_index.has_value());
  EXPECT_LT(*agent_index, *glic_index);
  EXPECT_LE(tabstrip_container->bounds().right(), glic_btn->x());
  for (size_t i = *agent_index + 1; i < *glic_index; ++i) {
    EXPECT_FALSE(action_container->children()[i]->GetVisible());
  }

  // Tab strip agent buttons match TabStripGlicButton's shape, vertical
  // alignment, and background color.
  ASSERT_EQ(
      2u,
      GetAgentButtons<agents::AgentTabStripButton>(tabstrip_container).size());
  auto* tabstrip_agent_a =
      GetAgentButtons<agents::AgentTabStripButton>(tabstrip_container)[0];
  ASSERT_TRUE(tabstrip_agent_a);
  EXPECT_EQ(tabstrip_agent_a->GetContentsBounds().size(),
            glic_btn->GetContentsBounds().size());
  EXPECT_EQ(tabstrip_agent_a->GetLeftCornerRadius(),
            glic_btn->GetLeftCornerRadius());
  EXPECT_EQ(tabstrip_agent_a->GetRightCornerRadius(),
            glic_btn->GetRightCornerRadius());
  EXPECT_EQ(tabstrip_agent_a->GetBackgroundColor(),
            glic_btn->GetBackgroundColor());
  gfx::Rect agent_contents_screen = tabstrip_agent_a->GetContentsBounds();
  views::View::ConvertRectToScreen(tabstrip_agent_a, &agent_contents_screen);
  gfx::Rect glic_contents_screen = glic_btn->GetContentsBounds();
  views::View::ConvertRectToScreen(glic_btn, &glic_contents_screen);
  EXPECT_EQ(agent_contents_screen.y(), glic_contents_screen.y());
  EXPECT_EQ(agent_contents_screen.height(), glic_contents_screen.height());

  // Set an active side panel extension on the tab strip container.
  button_provider->GetAgentToolbarButtonsContainer()
      ->SetActiveSidePanelExtensionId(kAgentIdA);
  EXPECT_TRUE(tabstrip_agent_a->is_side_panel_active());

  // Unpinning Gemini does NOT move agent buttons out of the tab strip.
  prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, false);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_FALSE(glic_btn->GetVisible());
  EXPECT_TRUE(tabstrip_container->GetVisible());
  EXPECT_FALSE(toolbar_container->can_show());
  EXPECT_EQ(button_provider->GetAgentToolbarButtonsContainer(),
            tabstrip_container);
  EXPECT_TRUE(tabstrip_agent_a->is_side_panel_active());

  // Switching to vertical tabs falls back to the toolbar (preserving active
  // state), and switching back returns them to the tab strip.
  auto* vertical_tabs_controller =
      tabs::VerticalTabStripStateController::From(browser());
  ASSERT_TRUE(vertical_tabs_controller);
  vertical_tabs_controller->SetVerticalTabsEnabled(true);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_TRUE(toolbar_container->can_show());
  EnsureToolbarFitsPreferredWidth(toolbar);
  EXPECT_TRUE(toolbar_container->GetVisible());
  EXPECT_FALSE(toolbar_container->bounds().IsEmpty());
  EXPECT_EQ(button_provider->GetAgentToolbarButtonsContainer(),
            toolbar_container);
  auto* toolbar_agent_a =
      GetAgentButtons<agents::AgentToolbarButton>(toolbar_container)[0];
  ASSERT_TRUE(toolbar_agent_a);
  EXPECT_TRUE(toolbar_agent_a->is_side_panel_active());
  EXPECT_FALSE(tabstrip_agent_a->is_side_panel_active());

  vertical_tabs_controller->SetVerticalTabsEnabled(false);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_TRUE(tabstrip_container->GetVisible());
  EXPECT_FALSE(toolbar_container->can_show());
  EXPECT_FALSE(toolbar_container->GetVisible());
  EXPECT_EQ(button_provider->GetAgentToolbarButtonsContainer(),
            tabstrip_container);
  EXPECT_TRUE(tabstrip_agent_a->is_side_panel_active());
  EXPECT_FALSE(toolbar_agent_a->is_side_panel_active());
}

IN_PROC_BROWSER_TEST_F(TabStripGlicButtonAgentsTest,
                       AgentButtonsStayExclusiveWhenPositionPrefToggles) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ToolbarView* toolbar = browser_view->toolbar();

  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  constexpr char kAgentIdA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  agents::Agent a(kAgentIdA);
  a.title = u"Agent A";
  a.icon = agents::Agent::GetPlaceholderIcon();
  service->SetAgentsForTesting({std::move(a)});
  views::test::RunScheduledLayout(browser_view);

  ToolbarButtonProvider* button_provider =
      ToolbarButtonProvider::From(browser());
  ASSERT_TRUE(button_provider);
  agents::AgentToolbarButtonsContainer* tabstrip_container =
      browser_view->GetTabStripAgentToolbarButtonsContainer();
  agents::AgentToolbarButtonsContainer* toolbar_container =
      toolbar->agent_buttons_container_for_testing();
  ASSERT_TRUE(tabstrip_container);
  ASSERT_TRUE(toolbar_container);
  // Default position is right-of-omnibox in the toolbar.
  ASSERT_FALSE(tabstrip_container->GetVisible());
  ASSERT_TRUE(toolbar_container->can_show());
  EnsureToolbarFitsPreferredWidth(toolbar);
  ASSERT_TRUE(toolbar_container->GetVisible());

  button_provider->GetAgentToolbarButtonsContainer()
      ->SetActiveSidePanelExtensionId(kAgentIdA);
  auto* tabstrip_agent_a =
      GetAgentButtons<agents::AgentTabStripButton>(tabstrip_container)[0];
  auto* toolbar_agent_a =
      GetAgentButtons<agents::AgentToolbarButton>(toolbar_container)[0];
  ASSERT_TRUE(tabstrip_agent_a);
  ASSERT_TRUE(toolbar_agent_a);
  ASSERT_TRUE(toolbar_agent_a->is_side_panel_active());

  // Switching the pref to TabStrip hides the toolbar container and transfers
  // active side panel state.
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kTabStrip));
  views::test::RunScheduledLayout(browser_view);
  EXPECT_TRUE(tabstrip_container->GetVisible());
  EXPECT_FALSE(toolbar_container->can_show());
  EXPECT_FALSE(toolbar_container->GetVisible());
  EXPECT_EQ(button_provider->GetAgentToolbarButtonsContainer(),
            tabstrip_container);
  EXPECT_TRUE(tabstrip_agent_a->is_side_panel_active());
  EXPECT_FALSE(toolbar_agent_a->is_side_panel_active());

  // Switching back to LeftOfOmnibox moves buttons and active state back to the
  // toolbar.
  prefs->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kLeftOfOmnibox));
  views::test::RunScheduledLayout(browser_view);
  EXPECT_FALSE(tabstrip_container->GetVisible());
  EXPECT_TRUE(toolbar_container->can_show());
  EnsureToolbarFitsPreferredWidth(toolbar);
  EXPECT_TRUE(toolbar_container->GetVisible());
  EXPECT_EQ(button_provider->GetAgentToolbarButtonsContainer(),
            toolbar_container);
  EXPECT_FALSE(tabstrip_agent_a->is_side_panel_active());
  EXPECT_TRUE(toolbar_agent_a->is_side_panel_active());
}

IN_PROC_BROWSER_TEST_F(
    TabStripGlicButtonAgentsTest,
    FollowGlicTracksHorizontalTabStripAndVerticalTabsToolbar) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ToolbarView* toolbar = browser_view->toolbar();

  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  constexpr char kAgentIdA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  agents::Agent a(kAgentIdA);
  a.title = u"Agent A";
  a.icon = agents::Agent::GetPlaceholderIcon();
  service->SetAgentsForTesting({std::move(a)});

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kFollowGlic));
  views::test::RunScheduledLayout(browser_view);

  ToolbarButtonProvider* button_provider =
      ToolbarButtonProvider::From(browser());
  ASSERT_TRUE(button_provider);
  TabStripGlicButton* tabstrip_glic = glic_button();
  agents::AgentToolbarButtonsContainer* tabstrip_container =
      browser_view->GetTabStripAgentToolbarButtonsContainer();
  agents::AgentToolbarButtonsContainer* toolbar_container =
      toolbar->agent_buttons_container_for_testing();
  ASSERT_TRUE(tabstrip_glic);
  ASSERT_TRUE(tabstrip_container);
  ASSERT_TRUE(toolbar_container);

  // Horizontal tabs with Glic in the tab strip: agents follow to the tab strip
  // immediately left of Glic.
  EXPECT_TRUE(tabstrip_glic->GetVisible());
  EXPECT_TRUE(tabstrip_container->GetVisible());
  EXPECT_FALSE(toolbar_container->GetVisible());
  EXPECT_EQ(button_provider->GetAgentToolbarButtonsContainer(),
            tabstrip_container);
  EXPECT_LE(tabstrip_container->bounds().right(), tabstrip_glic->x());

  button_provider->GetAgentToolbarButtonsContainer()
      ->SetActiveSidePanelExtensionId(kAgentIdA);
  auto* tabstrip_agent_a =
      GetAgentButtons<agents::AgentTabStripButton>(tabstrip_container)[0];
  auto* toolbar_agent_a =
      GetAgentButtons<agents::AgentToolbarButton>(toolbar_container)[0];
  ASSERT_TRUE(tabstrip_agent_a);
  ASSERT_TRUE(toolbar_agent_a);
  EXPECT_TRUE(tabstrip_agent_a->is_side_panel_active());

  // Unpinning Gemini still keeps agents in Gemini's configured tab-strip slot.
  prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, false);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_FALSE(tabstrip_glic->GetVisible());
  EXPECT_TRUE(tabstrip_container->GetVisible());
  EXPECT_FALSE(toolbar_container->can_show());

  // Re-pin Gemini and switch to vertical tabs: Gemini moves to the toolbar
  // (left of profile chip by default), and agents follow right beside it.
  prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, true);
  auto* vertical_tabs_controller =
      tabs::VerticalTabStripStateController::From(browser());
  ASSERT_TRUE(vertical_tabs_controller);
  vertical_tabs_controller->SetVerticalTabsEnabled(true);
  views::test::RunScheduledLayout(browser_view);
  EnsureToolbarFitsPreferredWidth(toolbar);

  views::LabelButton* toolbar_glic = toolbar->GetGlicButton();
  ASSERT_TRUE(toolbar_glic);
  EXPECT_TRUE(toolbar_glic->GetVisible());
  EXPECT_TRUE(toolbar_container->GetVisible());
  EXPECT_FALSE(tabstrip_container->GetVisible());
  EXPECT_EQ(button_provider->GetAgentToolbarButtonsContainer(),
            toolbar_container);
  EXPECT_TRUE(toolbar_agent_a->is_side_panel_active());
  EXPECT_FALSE(tabstrip_agent_a->is_side_panel_active());

  const std::optional<size_t> location_index =
      toolbar->GetIndexOf(toolbar->location_bar_view());
  const std::optional<size_t> agent_index =
      toolbar->GetIndexOf(toolbar_container);
  const std::optional<size_t> glic_index = toolbar->GetIndexOf(toolbar_glic);
  ASSERT_TRUE(location_index.has_value());
  ASSERT_TRUE(agent_index.has_value());
  ASSERT_TRUE(glic_index.has_value());
  EXPECT_GT(*agent_index, *location_index + 1);
  EXPECT_LT(*agent_index, *glic_index);
  EXPECT_LE(toolbar_container->bounds().right(), toolbar_glic->x());

  // Returning to horizontal tabs moves agents back to the tab strip.
  vertical_tabs_controller->SetVerticalTabsEnabled(false);
  views::test::RunScheduledLayout(browser_view);
  EXPECT_TRUE(tabstrip_container->GetVisible());
  EXPECT_FALSE(toolbar_container->can_show());
  EXPECT_EQ(button_provider->GetAgentToolbarButtonsContainer(),
            tabstrip_container);
  EXPECT_TRUE(tabstrip_agent_a->is_side_panel_active());
  EXPECT_FALSE(toolbar_agent_a->is_side_panel_active());
}

class ToolbarGlicButtonAgentsTest : public InProcessBrowserTest {
 public:
  ToolbarGlicButtonAgentsTest()
      : glic_test_env_({}, GetEnabledFeatures(), GetDisabledFeatures()) {}

 protected:
  ToolbarGlicButton* glic_button() {
    return views::AsViewClass<ToolbarGlicButton>(
        GlicButtonInterface::FromBrowser(browser()));
  }

 private:
  static std::vector<base::test::FeatureRef> GetEnabledFeatures() {
    std::vector<base::test::FeatureRef> enabled =
        GetDefaultEnabledGlicTestFeatures();
    enabled.push_back(features::kGlicHorizontalTabToolbarButton);
    enabled.push_back(features::kAgents);
    return enabled;
  }

  static std::vector<base::test::FeatureRef> GetDisabledFeatures() {
    std::vector<base::test::FeatureRef> disabled =
        GetDefaultDisabledGlicTestFeatures();
    disabled.push_back(features::kWebUIGlicButton);
    disabled.push_back(features::kWebUIToolbar);
    return disabled;
  }

  GlicTestEnvironment glic_test_env_;
};

IN_PROC_BROWSER_TEST_F(ToolbarGlicButtonAgentsTest,
                       IconOnlyByDefaultAndExpandsForNudge) {
  auto disable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  gfx::ScopedAnimationDurationScaleMode disable_animations(
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);
  ToolbarGlicButton* button = glic_button();
  ASSERT_TRUE(button);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  const int toolbar_button_height =
      GetLayoutConstant(LayoutConstant::kToolbarButtonHeight);
  EXPECT_TRUE(button->GetText().empty());
  EXPECT_EQ(button->GetPreferredSize(),
            gfx::Size(toolbar_button_height, toolbar_button_height));
  EXPECT_EQ(button->size(),
            gfx::Size(toolbar_button_height, toolbar_button_height));
  EXPECT_EQ(button->GetRoundedCornerRadius(), toolbar_button_height / 2);

  // Accessible name stays populated when toggling open/closed.
  button->SetGlicPanelIsOpen(true);
  EXPECT_EQ(button->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP_CLOSE));
  button->SetGlicPanelIsOpen(false);
  EXPECT_EQ(button->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP));

  // Showing a contextual nudge expands the toolbar button and hiding it
  // returns to icon-only square dimensions.
  button->SetNudgeLabel("Ask about this page");
  button->SetIsShowingNudge(true);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  EXPECT_TRUE(button->GetIsShowingNudge());
  EXPECT_EQ(button->GetText(), u"Ask about this page");
  const int first_nudge_width = button->GetPreferredSize().width();
  EXPECT_GT(first_nudge_width, toolbar_button_height);
  EXPECT_EQ(button->size().width(), first_nudge_width);

  // Updating the nudge text while already nudging keeps the expanded width
  // accurate (including label side spacing).
  button->SetNudgeLabel("Ask about this page");
  EXPECT_EQ(button->GetPreferredSize().width(), first_nudge_width);

  // Snapping a nudging button to its icon-only minimum hides the label;
  // widening restores it.
  views::Label* label = nullptr;
  for (views::View* child : button->children()) {
    if (auto* child_label = views::AsViewClass<views::Label>(child)) {
      label = child_label;
      break;
    }
  }
  ASSERT_TRUE(label);
  EXPECT_TRUE(label->GetVisible());
  button->SetSize(gfx::Size(toolbar_button_height, toolbar_button_height));
  EXPECT_FALSE(label->GetVisible());
  button->SetSize(gfx::Size(first_nudge_width, toolbar_button_height));
  EXPECT_TRUE(label->GetVisible());

  button->SetIsShowingNudge(false);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  EXPECT_FALSE(button->GetIsShowingNudge());
  EXPECT_TRUE(button->GetText().empty());
  EXPECT_FALSE(label->GetVisible());
  EXPECT_EQ(button->GetPreferredSize(),
            gfx::Size(toolbar_button_height, toolbar_button_height));
  EXPECT_EQ(button->size(),
            gfx::Size(toolbar_button_height, toolbar_button_height));

  // Triggering a second nudge after hiding (with animations disabled) still
  // expands to the full nudge width rather than subtracting stale label bounds.
  button->SetNudgeLabel("Ask about this page");
  button->SetIsShowingNudge(true);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  EXPECT_TRUE(button->GetIsShowingNudge());
  EXPECT_EQ(button->GetText(), u"Ask about this page");
  EXPECT_EQ(button->GetPreferredSize().width(), first_nudge_width);
  EXPECT_EQ(button->size().width(), first_nudge_width);

  button->SetIsShowingNudge(false);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  EXPECT_FALSE(button->GetIsShowingNudge());
  EXPECT_TRUE(button->GetText().empty());
  EXPECT_EQ(button->GetPreferredSize(),
            gfx::Size(toolbar_button_height, toolbar_button_height));

  // Collapse()/Expand() (e.g. split secondary button) keeps the icon-only
  // width instead of expanding to kCollapsedWidth (41px).
  button->Collapse();
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  EXPECT_TRUE(button->GetText().empty());
  EXPECT_EQ(button->GetPreferredSize(),
            gfx::Size(toolbar_button_height, toolbar_button_height));

  button->SetIsSplit(true);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  const int split_width = button->GetPreferredSize().width();
  EXPECT_LT(split_width, 41);
  EXPECT_GT(split_width, toolbar_button_height);

  button->Expand();
  button->SetIsSplit(false);
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));
  EXPECT_TRUE(button->GetText().empty());
  EXPECT_EQ(button->GetPreferredSize(),
            gfx::Size(toolbar_button_height, toolbar_button_height));
  EXPECT_EQ(button->size(),
            gfx::Size(toolbar_button_height, toolbar_button_height));
}

}  // namespace
}  // namespace glic

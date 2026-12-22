// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_context_menu_controller.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/branding_buildflags.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/searchbox_context_data.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_tab_helper.h"
#include "chrome/browser/ui/omnibox/test_omnibox_popup_file_selector.h"
#include "chrome/browser/ui/omnibox/test_omnibox_popup_view.h"
#include "chrome/browser/ui/views/location_bar/omnibox_popup_file_selector.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_ui.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_tasks/public/features.h"
#include "components/favicon_base/favicon_types.h"
#include "components/omnibox/browser/test_omnibox_client.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/input_state.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_service_impl.h"
#include "components/strings/grit/components_strings.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/model_config.pb.h"
#include "third_party/omnibox_proto/model_mode.pb.h"
#include "third_party/omnibox_proto/section_config.pb.h"
#include "third_party/omnibox_proto/tool_config.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/gfx/image/image_unittest_util.h"

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/webui/resources/grit/webui_resources.h"
#endif

class FakeContextualSearchboxHandler : public ContextualSearchboxHandler {
 public:
  FakeContextualSearchboxHandler(Profile* profile,
                                 content::WebContents* web_contents)
      : ContextualSearchboxHandler(
            mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
            MakeDummyPageRemote(),
            profile,
            web_contents,
            nullptr,
            base::NullCallback()) {}
  ~FakeContextualSearchboxHandler() override = default;

  static mojo::PendingRemote<searchbox::mojom::Page> MakeDummyPageRemote() {
    mojo::PendingRemote<searchbox::mojom::Page> page_remote;
    std::ignore = page_remote.InitWithNewPipeAndPassReceiver();
    return page_remote;
  }

  bool IsSmartTabSharingActive() const override { return active_; }
  void SetSmartTabSharingActive(bool active) override { active_ = active; }

  void SetActiveToolMode(omnibox::ToolKey tool_mode,
                         bool is_set_by_aim) override {
    active_tool_mode_ = tool_mode;
  }
  omnibox::ToolKey active_tool_mode() const { return active_tool_mode_; }

  void SetActiveModelMode(omnibox::ModelKey model_mode,
                          bool is_set_by_aim) override {
    active_model_mode_ = model_mode;
  }
  omnibox::ModelKey active_model_mode() const { return active_model_mode_; }

  void OnThumbnailRemoved() override {}

  bool active_ = false;
  omnibox::ToolKey active_tool_mode_ = omnibox::ToolMode::TOOL_MODE_UNSPECIFIED;
  omnibox::ModelKey active_model_mode_ =
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED;
};

class TestOmniboxContextMenuController : public OmniboxContextMenuController {
 public:
  using OmniboxContextMenuController::AddContextualInputItems;
  using OmniboxContextMenuController::BuildMenu;
  using OmniboxContextMenuController::GetIconForInputType;
  using OmniboxContextMenuController::GetIconForModel;
  using OmniboxContextMenuController::GetIconForTool;
  using OmniboxContextMenuController::GetMenuLabelForModel;
  using OmniboxContextMenuController::GetMenuLabelForTool;
  using OmniboxContextMenuController::GetShareTabsTooltip;
  using OmniboxContextMenuController::GetTooltipForModel;
  using OmniboxContextMenuController::GetTooltipForTool;
  using OmniboxContextMenuController::input_type_for_command_id_;
  using OmniboxContextMenuController::IsInputTypeEnabled;
  using OmniboxContextMenuController::model_for_command_id_;
  using OmniboxContextMenuController::OmniboxContextMenuController;
  using OmniboxContextMenuController::OnFaviconDataAvailable;
  using OmniboxContextMenuController::OnInputStateChanged;
  using OmniboxContextMenuController::tool_for_command_id_;

  void SetContextualSearchboxHandler(ContextualSearchboxHandler* handler) {
    contextual_searchbox_handler_ = handler;
  }

  OmniboxPopupUI* GetOmniboxPopupUI() const override { return nullptr; }

  bool IsLoomnibox() const override { return is_loomnibox_; }

  void SetIsLoomnibox(bool is_loomnibox) { is_loomnibox_ = is_loomnibox; }

  std::vector<OmniboxContextMenuController::TabInfo> GetRecentTabs()
      const override {
    cached_recent_tabs_ = mock_tabs_;
    return mock_tabs_;
  }

  void SetMockTabs(std::vector<OmniboxContextMenuController::TabInfo> tabs) {
    mock_tabs_ = std::move(tabs);
    cached_recent_tabs_ = mock_tabs_;
  }

  void RebuildMenu() { BuildMenu(); }

  bool IsContentSharingEnabled() const override {
    return is_content_sharing_enabled_;
  }

  void SetContentSharingEnabled(bool enabled) {
    is_content_sharing_enabled_ = enabled;
  }

  bool IsTabContextEnabled() const override { return is_tab_context_enabled_; }

  void SetTabContextEnabled(bool enabled) { is_tab_context_enabled_ = enabled; }

 private:
  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs_;
  bool is_content_sharing_enabled_ = true;
  bool is_tab_context_enabled_ = true;
  bool is_loomnibox_ = false;
};

class OmniboxContextMenuControllerTest : public testing::Test {
 public:
  OmniboxContextMenuControllerTest() {
    policy_provider_.Init();
    policy::PolicyServiceImpl::Providers providers = {&policy_provider_};
    TestingProfile::Builder builder;
    builder.SetPolicyService(
        std::make_unique<policy::PolicyServiceImpl>(std::move(providers)));
    profile_ = builder.Build();

    OptimizationGuideKeyedServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              testing::NiceMock<MockOptimizationGuideKeyedService>>();
        }));
    file_selector_ =
        std::make_unique<TestOmniboxPopupFileSelector>(gfx::NativeWindow());
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    ON_CALL(browser_window_interface_, GetProfile())
        .WillByDefault(testing::Return(profile_.get()));
    ON_CALL(browser_window_interface_, GetFeatures())
        .WillByDefault(testing::ReturnRef(browser_window_features_));
    webui::SetBrowserWindowInterface(web_contents_.get(),
                                     &browser_window_interface_);
    OmniboxPopupWebContentsHelper::CreateForWebContents(web_contents_.get());
    omnibox_controller_ = std::make_unique<OmniboxController>(
        std::make_unique<TestOmniboxClient>(), std::nullopt);
    auto* client =
        static_cast<TestOmniboxClient*>(omnibox_controller_->client());
    ON_CALL(*client, IsAimPopupEnabled()).WillByDefault(testing::Return(true));
    OmniboxPopupWebContentsHelper::FromWebContents(web_contents_.get())
        ->set_omnibox_controller(omnibox_controller_.get());
    omnibox_controller_->edit_model()->set_popup_view(&popup_view_);
    controller_ = std::make_unique<TestOmniboxContextMenuController>(
        file_selector_.get(), web_contents_.get());
  }

  void TearDown() override {
    policy_provider_.Shutdown();
    if (web_contents_) {
      auto* helper =
          OmniboxPopupWebContentsHelper::FromWebContents(web_contents_.get());
      if (helper) {
        helper->set_omnibox_controller(nullptr);
      }
    }
  }

  TestOmniboxContextMenuController* controller() { return controller_.get(); }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;

  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  std::unique_ptr<TestingProfile> profile_;
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface_;
  BrowserWindowFeatures browser_window_features_;

  std::unique_ptr<OmniboxPopupFileSelector> file_selector_;
  // `omnibox_controller_` must outlive `web_contents_`, as `web_contents_`
  // holds an `OmniboxPopupWebContentsHelper` with a raw_ptr to
  // `omnibox_controller_`.
  std::unique_ptr<OmniboxController> omnibox_controller_;
  TestOmniboxPopupView popup_view_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<TestOmniboxContextMenuController> controller_;
};

TEST_F(OmniboxContextMenuControllerTest, GetMaxTabSuggestions_UsesServerLimit) {
  base::FieldTrialParams params;
  params[omnibox::kContextMenuMaxTabSuggestions.name] = "2";
  base::test::ScopedFeatureList feature_list;
  // Context management removes the feature param limit.
  feature_list.InitWithFeaturesAndParameters(
      {{omnibox::internal::kWebUIOmniboxAimPopup, params}},
      {omnibox::kContextManagementInComposebox});

  // Initially should use feature param limit.
  EXPECT_EQ(controller()->GetMaxTabSuggestions(), std::optional<size_t>(2u));

  // Set server-provided limit.
  omnibox::InputState state;
  state.max_inputs_by_type[omnibox::InputType::INPUT_TYPE_BROWSER_TAB] = 1;
  controller()->OnInputStateChanged(state);

  EXPECT_EQ(controller()->GetMaxTabSuggestions(), std::optional<size_t>(1u));

  // Fallback to feature param limit if not in map.
  state.max_inputs_by_type.erase(omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  controller()->OnInputStateChanged(state);

  EXPECT_EQ(controller()->GetMaxTabSuggestions(), std::optional<size_t>(2u));
}

TEST_F(OmniboxContextMenuControllerTest, GetIconForInputType_Drive) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  ui::ImageModel expected_icon = ui::ImageModel::FromVectorIcon(
      vector_icons::kGoogleDriveMonochromeIcon, ui::kColorMenuIcon,
      ui::SimpleMenuModel::kDefaultIconSize);
#else
  ui::ImageModel expected_icon = ui::ImageModel();
#endif
  EXPECT_EQ(
      controller()->GetIconForInputType(omnibox::InputType::INPUT_TYPE_DRIVE),
      expected_icon);
}

TEST_F(OmniboxContextMenuControllerTest,
       GetIconForModel_UseSearchboxConfigIconIds) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kAimUseSearchboxConfigIconIds);

  omnibox::InputState state;
  omnibox::ModelConfig regular_config;
  regular_config.set_model_key(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  regular_config.mutable_icon()->set_icon_id(omnibox::IconResourceIds::BOLT);
  state.model_configs.push_back(regular_config);

  controller()->OnInputStateChanged(state);

  ui::ImageModel expected_icon = ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? kBoltIcon : kBoltOldIcon,
      ui::kColorMenuIcon, ui::SimpleMenuModel::kDefaultIconSize);
  EXPECT_EQ(controller()->GetIconForModel(
                omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR),
            expected_icon);

  omnibox::ModelConfig drive_config;
  drive_config.set_model_key(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  drive_config.mutable_icon()->set_icon_id(omnibox::IconResourceIds::DRIVE);
  state.model_configs.push_back(drive_config);

  omnibox::ModelConfig photo_prints_config;
  photo_prints_config.set_model_key(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO_AUTOROUTE);
  photo_prints_config.mutable_icon()->set_icon_id(
      omnibox::IconResourceIds::PHOTO_PRINTS);
  state.model_configs.push_back(photo_prints_config);

  controller()->OnInputStateChanged(state);

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  ui::ImageModel expected_drive_icon = ui::ImageModel::FromVectorIcon(
      vector_icons::kGoogleDriveMonochromeIcon, ui::kColorMenuIcon,
      ui::SimpleMenuModel::kDefaultIconSize);
#else
  ui::ImageModel expected_drive_icon = ui::ImageModel();
#endif
  EXPECT_EQ(controller()->GetIconForModel(
                omnibox::ModelMode::MODEL_MODE_GEMINI_PRO),
            expected_drive_icon);
  EXPECT_EQ(controller()->GetIconForModel(
                omnibox::ModelMode::MODEL_MODE_GEMINI_PRO_AUTOROUTE),
            ui::ImageModel());
}

TEST_F(OmniboxContextMenuControllerTest, GetIconForModel_LegacyFallback) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::kAimUseSearchboxConfigIconIds);

  omnibox::InputState state;
  omnibox::ModelConfig regular_config;
  regular_config.set_model_key(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  regular_config.mutable_icon()->set_icon_id(omnibox::IconResourceIds::BOLT);
  state.model_configs.push_back(regular_config);

  controller()->OnInputStateChanged(state);

  ui::ImageModel expected_legacy_icon = ui::ImageModel::FromVectorIcon(
      kAcuteIcon, ui::kColorMenuIcon, ui::SimpleMenuModel::kDefaultIconSize);
  EXPECT_EQ(controller()->GetIconForModel(
                omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR),
            expected_legacy_icon);
}

TEST_F(OmniboxContextMenuControllerTest,
       GetIconForTool_UseSearchboxConfigIconIds) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kAimUseSearchboxConfigIconIds);

  omnibox::InputState state;
  omnibox::ToolConfig deep_search_config;
  deep_search_config.set_tool_key(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  deep_search_config.mutable_icon()->set_icon_id(
      omnibox::IconResourceIds::TRAVEL_EXPLORE);
  state.tool_configs.push_back(deep_search_config);

  omnibox::ToolConfig canvas_config;
  canvas_config.set_tool_key(omnibox::ToolMode::TOOL_MODE_CANVAS);
  canvas_config.mutable_icon()->set_icon_id(
      omnibox::IconResourceIds::DRAFT_SPARK);
  state.tool_configs.push_back(canvas_config);

  controller()->OnInputStateChanged(state);

  ui::ImageModel expected_deep_search_icon = ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? kTravelExploreIcon
                                        : kTravelExploreOldIcon,
      ui::kColorMenuIcon, ui::SimpleMenuModel::kDefaultIconSize);
  EXPECT_EQ(
      controller()->GetIconForTool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH),
      expected_deep_search_icon);

  ui::ImageModel expected_canvas_icon = ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? kDraftSparkIcon : kDraftSparkOldIcon,
      ui::kColorMenuIcon, ui::SimpleMenuModel::kDefaultIconSize);
  EXPECT_EQ(controller()->GetIconForTool(omnibox::ToolMode::TOOL_MODE_CANVAS),
            expected_canvas_icon);

  // Tool not present in tool_configs uses empty ImageModel (zero value).
  EXPECT_EQ(
      controller()->GetIconForTool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN),
      ui::ImageModel());

  // Adding tool_config with IMAGE_CREATE resolves to kImageCreateIcon.
  omnibox::ToolConfig image_gen_config;
  image_gen_config.set_tool_key(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  image_gen_config.mutable_icon()->set_icon_id(
      omnibox::IconResourceIds::IMAGE_CREATE);
  state.tool_configs.push_back(image_gen_config);
  controller()->OnInputStateChanged(state);

  ui::ImageModel expected_image_gen_icon =
      ui::ImageModel::FromVectorIcon(kImageCreateIcon, ui::kColorMenuIcon,
                                     ui::SimpleMenuModel::kDefaultIconSize);
  EXPECT_EQ(
      controller()->GetIconForTool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN),
      expected_image_gen_icon);

  // Unconfigured tool continues to return an empty ImageModel.
  EXPECT_EQ(
      controller()->GetIconForTool(omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE),
      ui::ImageModel());
}

TEST_F(OmniboxContextMenuControllerTest, GetIconForTool_PtmTool) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kAimUseSearchboxConfigIconIds);

  omnibox::InputState state;
  omnibox::ToolConfig gemini_pro_config;
  gemini_pro_config.set_tool_key(omnibox::ToolMode::TOOL_MODE_GEMINI_PRO);
  gemini_pro_config.mutable_icon()->set_icon_id(
      omnibox::IconResourceIds::PTM_TOOL);
  state.tool_configs.push_back(gemini_pro_config);
  controller()->OnInputStateChanged(state);

  ui::ImageModel ptm_tool_icon =
      controller()->GetIconForTool(omnibox::ToolMode::TOOL_MODE_GEMINI_PRO);
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  constexpr gfx::Size kExpectedSize(ui::SimpleMenuModel::kDefaultIconSize,
                                    ui::SimpleMenuModel::kDefaultIconSize);
  ASSERT_TRUE(ptm_tool_icon.IsImageGenerator());
  EXPECT_EQ(ptm_tool_icon.Size(), kExpectedSize);

  ui::ResourceBundle& bundle = ui::ResourceBundle::GetSharedInstance();
  auto expect_icon_for_background = [&](SkColor background_color,
                                        int expected_resource_id) {
    ui::ColorProvider color_provider;
    color_provider.SetColorForTesting(ui::kColorMenuBackground,
                                      background_color);
    gfx::ImageSkia image = ptm_tool_icon.Rasterize(&color_provider);
    EXPECT_EQ(image.size(), kExpectedSize);
    EXPECT_TRUE(gfx::test::AreBitmapsEqual(
        image.GetRepresentation(2.0f).GetBitmap(),
        bundle.GetImageNamed(expected_resource_id).AsBitmap()));
  };
  expect_icon_for_background(SK_ColorWHITE,
                             IDR_SEARCHBOX_ICONS_PTM_TOOL_LIGHT_32_PNG);
  expect_icon_for_background(SK_ColorBLACK,
                             IDR_SEARCHBOX_ICONS_PTM_TOOL_DARK_32_PNG);
#else
  EXPECT_TRUE(ptm_tool_icon.IsEmpty());
#endif
}

TEST_F(OmniboxContextMenuControllerTest, GetIconForTool_LegacyFallback) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::kAimUseSearchboxConfigIconIds);

  omnibox::InputState state;
  omnibox::ToolConfig deep_search_config;
  deep_search_config.set_tool_key(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  deep_search_config.mutable_icon()->set_icon_id(
      omnibox::IconResourceIds::BOLT);
  state.tool_configs.push_back(deep_search_config);

  controller()->OnInputStateChanged(state);

  ui::ImageModel expected_legacy_icon = ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? kTravelExploreIcon
                                        : kTravelExploreOldIcon,
      ui::kColorMenuIcon, ui::SimpleMenuModel::kDefaultIconSize);
  EXPECT_EQ(
      controller()->GetIconForTool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH),
      expected_legacy_icon);
}

TEST_F(OmniboxContextMenuControllerTest, ExecuteCommand_DriveInputType) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kComposeboxDriveContextMenuOption);

  omnibox::InputState state;
  state.allowed_input_types.push_back(omnibox::InputType::INPUT_TYPE_DRIVE);
  controller()->OnInputStateChanged(state);
  controller()->AddContextualInputItems();

  // Find the command ID for DRIVE.
  int drive_command_id = -1;
  for (const auto& pair : controller()->input_type_for_command_id_) {
    if (pair.second == omnibox::InputType::INPUT_TYPE_DRIVE) {
      drive_command_id = pair.first;
      break;
    }
  }
  ASSERT_NE(drive_command_id, -1);

  TestOmniboxPopupFileSelector* test_selector =
      static_cast<TestOmniboxPopupFileSelector*>(file_selector_.get());
  int initial_calls = test_selector->open_file_upload_dialog_calls();

  // Execute command.
  controller()->ExecuteCommand(drive_command_id, 0);

  // Verify that OpenFileUploadDialog was NOT called.
  EXPECT_EQ(test_selector->open_file_upload_dialog_calls(), initial_calls);
}

TEST_F(OmniboxContextMenuControllerTest,
       IsInputTypeEnabled_DriveDisabledInLoomnibox) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kComposeboxDriveContextMenuOption);

  controller()->SetIsLoomnibox(false);
  EXPECT_TRUE(
      controller()->IsInputTypeEnabled(omnibox::InputType::INPUT_TYPE_DRIVE));

  controller()->SetIsLoomnibox(true);
  EXPECT_FALSE(
      controller()->IsInputTypeEnabled(omnibox::InputType::INPUT_TYPE_DRIVE));
}

TEST_F(OmniboxContextMenuControllerTest,
       AddContextualInputItems_DriveOmittedInLoomnibox) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kComposeboxDriveContextMenuOption);

  omnibox::InputState state;
  state.allowed_input_types.push_back(omnibox::InputType::INPUT_TYPE_DRIVE);
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);

  controller()->SetIsLoomnibox(true);
  controller()->OnInputStateChanged(state);
  controller()->AddContextualInputItems();

  // DRIVE should not be added to input_type_for_command_id_ when in Loomnibox.
  bool drive_found = false;
  for (const auto& pair : controller()->input_type_for_command_id_) {
    if (pair.second == omnibox::InputType::INPUT_TYPE_DRIVE) {
      drive_found = true;
      break;
    }
  }
  EXPECT_FALSE(drive_found);
}

TEST_F(OmniboxContextMenuControllerTest,
       ExecuteCommand_DriveDisabledInLoomnibox) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kComposeboxDriveContextMenuOption);

  // Simulate a command ID mapped to DRIVE.
  int drive_command_id = 34000;
  controller()->input_type_for_command_id_[drive_command_id] =
      omnibox::InputType::INPUT_TYPE_DRIVE;
  controller()->SetIsLoomnibox(true);

  TestOmniboxPopupFileSelector* test_selector =
      static_cast<TestOmniboxPopupFileSelector*>(file_selector_.get());
  int initial_calls = test_selector->open_file_upload_dialog_calls();

  // Execute command in Loomnibox mode should be a no-op.
  controller()->ExecuteCommand(drive_command_id, 0);
  EXPECT_EQ(test_selector->open_file_upload_dialog_calls(), initial_calls);
}

TEST_F(OmniboxContextMenuControllerTest, IsTabCommandId_HandlesInfinity) {
  // Test 1: Feature param limit = 2
  {
    base::test::ScopedFeatureList feature_list;
    base::FieldTrialParams params;
    params[omnibox::kContextMenuMaxTabSuggestions.name] = "2";
    feature_list.InitWithFeaturesAndParameters(
        {{omnibox::internal::kWebUIOmniboxAimPopup, params}},
        {omnibox::kContextManagementInComposebox});

    EXPECT_EQ(controller()->GetMaxTabSuggestions(), std::optional<size_t>(2u));
    EXPECT_TRUE(controller()->IsTabCommandId(33000));
    EXPECT_TRUE(controller()->IsTabCommandId(33001));
    EXPECT_FALSE(controller()->IsTabCommandId(33002));
    EXPECT_FALSE(controller()->IsTabCommandId(32999));
    EXPECT_FALSE(
        controller()->IsTabCommandId(IDC_OMNIBOX_CONTEXT_SHARED_TABS_SUBMENU));
  }

  // Test 2: ContextManagementInComposebox and ContextManagementInOmnibox
  // features enabled -> returns std::nullopt
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({omnibox::kContextManagementInComposebox,
                                   omnibox::kContextManagementInOmnibox},
                                  {});

    EXPECT_EQ(controller()->GetMaxTabSuggestions(), std::nullopt);
    EXPECT_TRUE(controller()->IsTabCommandId(33000));
    EXPECT_TRUE(controller()->IsTabCommandId(33001));
    EXPECT_TRUE(controller()->IsTabCommandId(33002));
    EXPECT_TRUE(controller()->IsTabCommandId(33005));
    EXPECT_FALSE(controller()->IsTabCommandId(32999));
    EXPECT_FALSE(
        controller()->IsTabCommandId(IDC_OMNIBOX_CONTEXT_SHARED_TABS_SUBMENU));
  }

  // Test 3: InputState limit = -1 -> returns std::nullopt
  {
    omnibox::InputState state;
    state.max_inputs_by_type[omnibox::InputType::INPUT_TYPE_BROWSER_TAB] = -1;
    controller()->OnInputStateChanged(state);

    EXPECT_EQ(controller()->GetMaxTabSuggestions(), std::nullopt);
    EXPECT_TRUE(controller()->IsTabCommandId(33000));
    EXPECT_TRUE(controller()->IsTabCommandId(33001));
    EXPECT_TRUE(controller()->IsTabCommandId(33002));
    EXPECT_TRUE(controller()->IsTabCommandId(33005));
    EXPECT_FALSE(controller()->IsTabCommandId(32999));
    EXPECT_FALSE(
        controller()->IsTabCommandId(IDC_OMNIBOX_CONTEXT_SHARED_TABS_SUBMENU));
  }
}

TEST_F(OmniboxContextMenuControllerTest, SmartTabSharingTogglesState) {
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);

  OmniboxPopupWebContentsHelper::CreateForWebContents(web_contents_.get());
  fake_handler.active_ = false;

  // Execute toggle command
  controller()->ExecuteCommand(IDC_OMNIBOX_CONTEXT_SMART_TAB_SHARING, 0);

  // Verification: state is toggled to true
  EXPECT_TRUE(fake_handler.IsSmartTabSharingActive());

  // Execute toggle command again
  controller()->ExecuteCommand(IDC_OMNIBOX_CONTEXT_SMART_TAB_SHARING, 0);

  // Verification: state is toggled back to false
  EXPECT_FALSE(fake_handler.IsSmartTabSharingActive());
}

TEST_F(OmniboxContextMenuControllerTest, ExecuteCommand_ToolModes) {
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);

  controller()->ExecuteCommand(IDC_OMNIBOX_CONTEXT_CREATE_IMAGES, 0);
  EXPECT_EQ(fake_handler.active_tool_mode(),
            omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);

  controller()->ExecuteCommand(IDC_OMNIBOX_CONTEXT_DEEP_RESEARCH, 0);
  EXPECT_EQ(fake_handler.active_tool_mode(),
            omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);

  controller()->ExecuteCommand(IDC_OMNIBOX_CONTEXT_CANVAS, 0);
  EXPECT_EQ(fake_handler.active_tool_mode(),
            omnibox::ToolMode::TOOL_MODE_CANVAS);
}

TEST_F(OmniboxContextMenuControllerTest,
       SharedTabsSubmenuDisabledWhenSmartTabSharingActive) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kContextManagementInComposebox,
                                 omnibox::kContextManagementInOmnibox},
                                {});

  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);

  // 1. Smart Tab Sharing NOT active -> submenu is enabled
  fake_handler.active_ = false;
  EXPECT_TRUE(controller()->IsCommandIdEnabled(
      IDC_OMNIBOX_CONTEXT_SHARED_TABS_SUBMENU));

  // 2. Smart Tab Sharing active -> submenu is disabled
  fake_handler.active_ = true;
  EXPECT_FALSE(controller()->IsCommandIdEnabled(
      IDC_OMNIBOX_CONTEXT_SHARED_TABS_SUBMENU));
}

TEST_F(OmniboxContextMenuControllerTest,
       SmartTabSharingToggleLayoutWhenActive) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitFromCommandLine(
      "ContextManagementInComposebox,ContextManagementInOmnibox,"
      "ContextualTasksForceEntryPointEligibility,"
      "ContextualTasksContext<ContextualTasksContextStudy."
      "ContextualTasksContextGroup:ContextualTasksContextSmartTabSharing/true",
      /*disable_features=*/"");

  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);

  // Set up mock tabs so AddRecentTabItems compiles the tab sections
  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs;
  OmniboxContextMenuController::TabInfo tab;
  tab.tab_id = 1;
  tab.title = u"Tab 1";
  tab.url = GURL("https://example.com");
  mock_tabs.push_back(tab);
  controller()->SetMockTabs(mock_tabs);

  // 1. Set Smart Tab Sharing active
  fake_handler.active_ = true;
  omnibox::InputState state;
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  controller()->OnInputStateChanged(state);

  // 2. Verify: Toggle is in main menu
  EXPECT_TRUE(controller()
                  ->menu_model()
                  ->GetIndexOfCommandId(IDC_OMNIBOX_CONTEXT_SMART_TAB_SHARING)
                  .has_value());

  // 3. Verify: Submenu is NOT in main menu
  EXPECT_FALSE(
      controller()
          ->menu_model()
          ->GetIndexOfCommandId(IDC_OMNIBOX_CONTEXT_SHARED_TABS_SUBMENU)
          .has_value());

  // 4. Verify: Minor icon (checkmark on the right) is present
  size_t index =
      controller()
          ->menu_model()
          ->GetIndexOfCommandId(IDC_OMNIBOX_CONTEXT_SMART_TAB_SHARING)
          .value();
  EXPECT_FALSE(controller()->menu_model()->GetMinorIconAt(index).IsEmpty());
  EXPECT_EQ(controller()->menu_model()->GetAccessibleNameAt(index),
            l10n_util::GetStringFUTF16(
                IDS_STS_MEGAPLUS_CHECKED_MENU_ITEM_A11Y_LABEL,
                controller()->menu_model()->GetLabelAt(index)));

  // 5. Verify: Left icon has the screensaver auto vector icon
  ui::ImageModel icon = controller()->menu_model()->GetIconAt(index);
  EXPECT_FALSE(icon.IsEmpty());
  EXPECT_TRUE(icon.IsVectorIcon());
  EXPECT_EQ(icon.GetVectorIcon().vector_icon(), &kScreensaverAutoIcon);
}

TEST_F(OmniboxContextMenuControllerTest,
       SmartTabSharingToggleLayoutWhenInactive) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitFromCommandLine(
      "ContextManagementInComposebox,ContextManagementInOmnibox,"
      "ContextualTasksForceEntryPointEligibility,"
      "ContextualTasksContext<ContextualTasksContextStudy."
      "ContextualTasksContextGroup:ContextualTasksContextSmartTabSharing/true",
      /*disable_features=*/"");

  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);

  // Set up mock tabs
  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs;
  OmniboxContextMenuController::TabInfo tab;
  tab.tab_id = 1;
  tab.title = u"Tab 1";
  tab.url = GURL("https://example.com");
  mock_tabs.push_back(tab);
  controller()->SetMockTabs(mock_tabs);

  // 1. Set Smart Tab Sharing inactive
  fake_handler.active_ = false;
  omnibox::InputState state;
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  controller()->OnInputStateChanged(state);

  // 2. Verify: Toggle is NOT in main menu
  EXPECT_FALSE(controller()
                   ->menu_model()
                   ->GetIndexOfCommandId(IDC_OMNIBOX_CONTEXT_SMART_TAB_SHARING)
                   .has_value());

  // 3. Verify: Submenu IS in main menu
  EXPECT_TRUE(controller()
                  ->menu_model()
                  ->GetIndexOfCommandId(IDC_OMNIBOX_CONTEXT_SHARED_TABS_SUBMENU)
                  .has_value());

  // 4. Verify: Toggle IS in submenu, directly below the "Automatically add
  // tabs" header.
  ASSERT_TRUE(controller()->shared_tabs_menu_model());
  EXPECT_EQ(controller()->shared_tabs_menu_model()->GetIndexOfCommandId(
                IDC_OMNIBOX_CONTEXT_SMART_TAB_SHARING),
            1u);

  // 5. Verify: Minor icon is empty (unchecked)
  size_t index =
      controller()
          ->shared_tabs_menu_model()
          ->GetIndexOfCommandId(IDC_OMNIBOX_CONTEXT_SMART_TAB_SHARING)
          .value();
  EXPECT_TRUE(
      controller()->shared_tabs_menu_model()->GetMinorIconAt(index).IsEmpty());
  EXPECT_EQ(controller()->shared_tabs_menu_model()->GetAccessibleNameAt(index),
            l10n_util::GetStringFUTF16(
                IDS_STS_MEGAPLUS_UNCHECKED_MENU_ITEM_A11Y_LABEL,
                controller()->shared_tabs_menu_model()->GetLabelAt(index)));

  // 6. Verify: Left icon has the screensaver auto vector icon
  ui::ImageModel icon =
      controller()->shared_tabs_menu_model()->GetIconAt(index);
  EXPECT_FALSE(icon.IsEmpty());
  EXPECT_TRUE(icon.IsVectorIcon());
  EXPECT_EQ(icon.GetVectorIcon().vector_icon(), &kScreensaverAutoIcon);
}

TEST_F(OmniboxContextMenuControllerTest,
       SmartTabSharingSubmenuShowsSectionHeaders) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitFromCommandLine(
      "ContextManagementInComposebox,ContextManagementInOmnibox,"
      "ContextualTasksForceEntryPointEligibility,"
      "ContextualTasksContext<ContextualTasksContextStudy."
      "ContextualTasksContextGroup:ContextualTasksContextSmartTabSharing/true",
      /*disable_features=*/"");

  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);

  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs;
  OmniboxContextMenuController::TabInfo tab;
  tab.tab_id = 1;
  tab.title = u"Tab 1";
  tab.url = GURL("https://example.com");
  mock_tabs.push_back(tab);
  controller()->SetMockTabs(mock_tabs);

  fake_handler.active_ = false;
  omnibox::InputState state;
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  controller()->OnInputStateChanged(state);

  ui::SimpleMenuModel* submenu = controller()->shared_tabs_menu_model();
  ASSERT_TRUE(submenu);
  ASSERT_EQ(submenu->GetItemCount(), 5u);

  // "Automatically add tabs" header, then the toggle.
  EXPECT_EQ(submenu->GetTypeAt(0), ui::MenuModel::TYPE_TITLE);
  EXPECT_EQ(submenu->GetLabelAt(0),
            l10n_util::GetStringUTF16(
                IDS_STS_MEGAPLUS_AUTOMATICALLY_ADD_TABS_HEADER));
  EXPECT_EQ(submenu->GetCommandIdAt(1), IDC_OMNIBOX_CONTEXT_SMART_TAB_SHARING);

  // Separator, then "Manually add tabs" header, then the tab list.
  EXPECT_EQ(submenu->GetTypeAt(2), ui::MenuModel::TYPE_SEPARATOR);
  EXPECT_EQ(submenu->GetTypeAt(3), ui::MenuModel::TYPE_TITLE);
  EXPECT_EQ(
      submenu->GetLabelAt(3),
      l10n_util::GetStringUTF16(IDS_STS_MEGAPLUS_MANUALLY_ADD_TABS_HEADER));
  EXPECT_EQ(submenu->GetLabelAt(4), u"Tab 1");
  EXPECT_EQ(submenu->GetElementIdentifierAt(4),
            OmniboxContextMenuController::kFirstTabMenuItemIdForTesting);
}

TEST_F(OmniboxContextMenuControllerTest,
       SmartTabSharingSubmenuHidesSectionHeadersWhenHeadersDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitFromCommandLine(
      "ContextManagementInComposebox,ContextManagementInOmnibox,"
      "ContextualTasksForceEntryPointEligibility,"
      "WebUIOmniboxAimPopup:Omnibox_ShowContextMenuHeaders/false,"
      "ContextualTasksContext<ContextualTasksContextStudy."
      "ContextualTasksContextGroup:ContextualTasksContextSmartTabSharing/true",
      /*disable_features=*/"");
  ASSERT_FALSE(omnibox::kShowContextMenuHeaders.Get());

  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);

  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs;
  OmniboxContextMenuController::TabInfo tab;
  tab.tab_id = 1;
  tab.title = u"Tab 1";
  tab.url = GURL("https://example.com");
  mock_tabs.push_back(tab);
  controller()->SetMockTabs(mock_tabs);

  fake_handler.active_ = false;
  omnibox::InputState state;
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  controller()->OnInputStateChanged(state);

  ui::SimpleMenuModel* submenu = controller()->shared_tabs_menu_model();
  ASSERT_TRUE(submenu);
  ASSERT_EQ(submenu->GetItemCount(), 3u);
  EXPECT_EQ(submenu->GetCommandIdAt(0), IDC_OMNIBOX_CONTEXT_SMART_TAB_SHARING);
  EXPECT_EQ(submenu->GetTypeAt(1), ui::MenuModel::TYPE_SEPARATOR);
  EXPECT_EQ(submenu->GetLabelAt(2), u"Tab 1");
  for (size_t i = 0; i < submenu->GetItemCount(); ++i) {
    EXPECT_NE(submenu->GetTypeAt(i), ui::MenuModel::TYPE_TITLE);
  }
}

TEST_F(OmniboxContextMenuControllerTest,
       SmartTabSharingToggleLayoutWhenDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kContextManagementInComposebox,
                                 omnibox::kContextManagementInOmnibox},
                                {contextual_tasks::kContextualTasksContext});

  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);

  // Set up mock tabs
  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs;
  OmniboxContextMenuController::TabInfo tab;
  tab.tab_id = 1;
  tab.title = u"Tab 1";
  tab.url = GURL("https://example.com");
  mock_tabs.push_back(tab);
  controller()->SetMockTabs(mock_tabs);

  // Rebuild menu
  omnibox::InputState state;
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  controller()->OnInputStateChanged(state);

  // 1. Verify: Toggle is NOT in main menu
  EXPECT_FALSE(controller()
                   ->menu_model()
                   ->GetIndexOfCommandId(IDC_OMNIBOX_CONTEXT_SMART_TAB_SHARING)
                   .has_value());

  // 2. Verify: Submenu IS in main menu
  EXPECT_TRUE(controller()
                  ->menu_model()
                  ->GetIndexOfCommandId(IDC_OMNIBOX_CONTEXT_SHARED_TABS_SUBMENU)
                  .has_value());

  // 3. Verify: Toggle is NOT in submenu
  ASSERT_TRUE(controller()->shared_tabs_menu_model());
  EXPECT_FALSE(controller()
                   ->shared_tabs_menu_model()
                   ->GetIndexOfCommandId(IDC_OMNIBOX_CONTEXT_SMART_TAB_SHARING)
                   .has_value());
}

TEST_F(OmniboxContextMenuControllerTest,
       TabSharingCommandsDisabledWhenTabContextDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kContextManagementInComposebox,
                                 omnibox::kContextManagementInOmnibox},
                                /*disabled_features=*/{});

  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);

  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs;
  OmniboxContextMenuController::TabInfo tab1;
  tab1.tab_id = 1;
  tab1.title = u"Tab 1";
  tab1.url = GURL("https://example.com");
  mock_tabs.push_back(tab1);
  controller()->SetMockTabs(mock_tabs);

  // Disable tab context.
  controller()->SetTabContextEnabled(false);
  omnibox::InputState state;
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  controller()->OnInputStateChanged(state);

  // Verify submenu is present.
  EXPECT_NE(std::nullopt, controller()->menu_model()->GetIndexOfCommandId(
                              IDC_OMNIBOX_CONTEXT_SHARED_TABS_SUBMENU));

  // Verify submenu is disabled.
  EXPECT_FALSE(controller()->IsCommandIdEnabled(
      IDC_OMNIBOX_CONTEXT_SHARED_TABS_SUBMENU));

  // Verify smart tab sharing toggle is disabled.
  EXPECT_FALSE(
      controller()->IsCommandIdEnabled(IDC_OMNIBOX_CONTEXT_SMART_TAB_SHARING));
}

TEST_F(OmniboxContextMenuControllerTest,
       HandleDriveUploadResponse_CancelledWhenAiModeClosed_RemainsNone) {
  auto* omnibox_controller =
      OmniboxContextMenuController::GetOmniboxController(web_contents_.get());
  ASSERT_TRUE(omnibox_controller);
  ASSERT_EQ(omnibox_controller->popup_state_manager()->popup_state(),
            OmniboxPopupState::kNone);

  auto response = searchbox::mojom::DriveUploadResponse::New();

  OmniboxContextMenuController::HandleDriveUploadResponse(
      /*was_ai_mode_open=*/false, web_contents_->GetWeakPtr(),
      std::move(response));

  // If upload is cancelled and AI mode was not open, state should remain
  // `kNone`.
  EXPECT_EQ(omnibox_controller->popup_state_manager()->popup_state(),
            OmniboxPopupState::kNone);
}

TEST_F(OmniboxContextMenuControllerTest,
       HandleDriveUploadResponse_CancelledWhenAiModeOpen_RemainsAim) {
  auto* omnibox_controller =
      OmniboxContextMenuController::GetOmniboxController(web_contents_.get());
  ASSERT_TRUE(omnibox_controller);
  // Set initial state to `kAim`.
  omnibox_controller->edit_model()->OpenAiMode(
      OmniboxEditModel::AimActivation::kContextMenu);
  ASSERT_EQ(omnibox_controller->popup_state_manager()->popup_state(),
            OmniboxPopupState::kAim);

  // Set an empty/cancelled response.
  auto response = searchbox::mojom::DriveUploadResponse::New();

  OmniboxContextMenuController::HandleDriveUploadResponse(
      /*was_ai_mode_open=*/true, web_contents_->GetWeakPtr(),
      std::move(response));

  // If upload is cancelled and AI mode was not open, state should remain
  // `kAim`.
  EXPECT_EQ(omnibox_controller->popup_state_manager()->popup_state(),
            OmniboxPopupState::kAim);
}

TEST_F(OmniboxContextMenuControllerTest,
       HandleDriveUploadResponse_SuccessTransitionsState) {
  SearchboxContextData searchbox_context_data(
      browser_window_interface_.GetUnownedUserDataHost());
  auto* omnibox_controller =
      OmniboxContextMenuController::GetOmniboxController(web_contents_.get());
  ASSERT_TRUE(omnibox_controller);
  ASSERT_EQ(omnibox_controller->popup_state_manager()->popup_state(),
            OmniboxPopupState::kNone);

  const base::UnguessableToken expected_token =
      base::UnguessableToken::Create();
  const GURL expected_icon_url(
      "https://drive-thirdparty.googleusercontent.com/16/type/image/jpeg");
  auto response = searchbox::mojom::DriveUploadResponse::New();
  auto file = searchbox::mojom::DriveFile::New();
  file->token = expected_token;
  file->file_name = "photo.jpg";
  file->mime_type = "image/jpeg";
  file->icon_url = expected_icon_url;
  response->files.push_back(std::move(file));

  OmniboxContextMenuController::HandleDriveUploadResponse(
      /*was_ai_mode_open=*/false, web_contents_->GetWeakPtr(),
      std::move(response));

  // If upload is successful, state should transition to `kAim` and pending
  // context should include the Drive file chip metadata without image data.
  EXPECT_EQ(omnibox_controller->popup_state_manager()->popup_state(),
            OmniboxPopupState::kAim);
  auto pending_context = searchbox_context_data.TakePendingContext();
  ASSERT_TRUE(pending_context);
  ASSERT_EQ(1u, pending_context->file_infos.size());
  ASSERT_TRUE(pending_context->file_infos[0]->is_file_attachment());
  const auto& attachment =
      pending_context->file_infos[0]->get_file_attachment();
  EXPECT_EQ(expected_token, attachment->uuid);
  EXPECT_EQ("photo.jpg", attachment->name);
  EXPECT_EQ("image/jpeg", attachment->mime_type);
  EXPECT_FALSE(attachment->image_data_url.has_value());
  EXPECT_EQ(expected_icon_url, attachment->icon_url);
}

TEST_F(OmniboxContextMenuControllerTest, BuildMenu_IsIdempotent) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kContextManagementInComposebox,
                                 omnibox::kContextManagementInOmnibox},
                                {});

  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs;
  OmniboxContextMenuController::TabInfo tab1;
  tab1.tab_id = 1;
  tab1.title = u"Tab 1";
  tab1.url = GURL("https://example.com/1");
  mock_tabs.push_back(tab1);
  controller()->SetMockTabs(mock_tabs);

  omnibox::InputState state;
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  state.allowed_tools.push_back(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);

  // Update input state and build menu with state and mock tabs.
  controller()->OnInputStateChanged(state);
  size_t initial_count = controller()->menu_model()->GetItemCount();
  EXPECT_GT(initial_count, 0u);

  // Rebuilding directly should produce the identical menu count.
  controller()->BuildMenu();
  EXPECT_EQ(controller()->menu_model()->GetItemCount(), initial_count);

  controller()->BuildMenu();
  EXPECT_EQ(controller()->menu_model()->GetItemCount(), initial_count);
}

TEST_F(OmniboxContextMenuControllerTest,
       OnInputStateChanged_RebuildsMenuWithoutDuplicates) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kContextManagementInComposebox,
                                 omnibox::kContextManagementInOmnibox},
                                {});

  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs;
  OmniboxContextMenuController::TabInfo tab1;
  tab1.tab_id = 1;
  tab1.title = u"Tab 1";
  tab1.url = GURL("https://example.com/1");
  mock_tabs.push_back(tab1);
  controller()->SetMockTabs(mock_tabs);

  omnibox::InputState state;
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  state.allowed_tools.push_back(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);

  controller()->OnInputStateChanged(state);
  size_t count_after_first = controller()->menu_model()->GetItemCount();
  EXPECT_GT(count_after_first, 0u);

  // Updating or receiving the state again must not duplicate items.
  controller()->OnInputStateChanged(state);
  EXPECT_EQ(controller()->menu_model()->GetItemCount(), count_after_first);
}

TEST_F(OmniboxContextMenuControllerTest,
       Constructor_WithInjectedHandler_SynchronousInputStateDoesNotDuplicate) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kContextManagementInComposebox,
                                 omnibox::kContextManagementInOmnibox},
                                {});

  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());

  // Construct controller with injected searchbox handler to exercise the
  // constructor execution path with a known handler.
  TestOmniboxContextMenuController test_controller(
      file_selector_.get(), web_contents_.get(), &fake_handler);

  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs;
  OmniboxContextMenuController::TabInfo tab1;
  tab1.tab_id = 1;
  tab1.title = u"Tab 1";
  tab1.url = GURL("https://example.com/1");
  mock_tabs.push_back(tab1);
  test_controller.SetMockTabs(mock_tabs);

  omnibox::InputState state;
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  state.allowed_tools.push_back(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);

  test_controller.OnInputStateChanged(state);
  size_t count = test_controller.menu_model()->GetItemCount();
  EXPECT_GT(count, 0u);

  test_controller.BuildMenu();
  EXPECT_EQ(test_controller.menu_model()->GetItemCount(), count);
}

TEST_F(OmniboxContextMenuControllerTest,
       ToolAndModelTooltips_FeatureEnabledWithoutContextManagement) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kComposeboxContextMenuTooltips},
                                {omnibox::kContextManagementInComposebox,
                                 omnibox::kContextManagementInOmnibox});

  omnibox::InputState state;
  state.allowed_tools = {omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH};
  omnibox::ToolConfig tool_config;
  tool_config.set_tool_key(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  tool_config.set_menu_label("Deep search");
  tool_config.set_menu_tooltip("Research a topic in depth");
  state.tool_configs.push_back(tool_config);

  state.allowed_models = {omnibox::ModelMode::MODEL_MODE_GEMINI_PRO};
  omnibox::ModelConfig model_config;
  model_config.set_model_key(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  model_config.set_menu_label("Thinking");
  model_config.set_menu_tooltip("Best for complex reasoning");
  state.model_configs.push_back(model_config);

  controller()->OnInputStateChanged(state);

  EXPECT_EQ(
      controller()->GetTooltipForTool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH),
      u"Research a topic in depth");
  EXPECT_EQ(controller()->GetTooltipForModel(
                omnibox::ModelMode::MODEL_MODE_GEMINI_PRO),
            u"Best for complex reasoning");

  ui::SimpleMenuModel* menu_model = controller()->menu_model();
  ASSERT_TRUE(menu_model);
  bool found_tool = false;
  bool found_model = false;
  for (size_t i = 0; i < menu_model->GetItemCount(); ++i) {
    int cmd_id = menu_model->GetCommandIdAt(i);
    std::u16string tooltip = controller()->GetTooltipForCommandId(cmd_id);
    if (tooltip == u"Research a topic in depth") {
      found_tool = true;
    } else if (tooltip == u"Best for complex reasoning") {
      found_model = true;
    }
  }
  EXPECT_TRUE(found_tool);
  EXPECT_TRUE(found_model);
}

TEST_F(OmniboxContextMenuControllerTest,
       ToolAndModelTooltips_FeatureDisabledWithContextManagement) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kContextManagementInComposebox,
                                 omnibox::kContextManagementInOmnibox},
                                {omnibox::kComposeboxContextMenuTooltips});

  omnibox::InputState state;
  state.allowed_tools = {omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH};
  omnibox::ToolConfig tool_config;
  tool_config.set_tool_key(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  tool_config.set_menu_label("Deep search");
  tool_config.set_menu_tooltip("Research a topic in depth");
  state.tool_configs.push_back(tool_config);

  state.allowed_models = {omnibox::ModelMode::MODEL_MODE_GEMINI_PRO};
  omnibox::ModelConfig model_config;
  model_config.set_model_key(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  model_config.set_menu_label("Thinking");
  model_config.set_menu_tooltip("Best for complex reasoning");
  state.model_configs.push_back(model_config);

  controller()->OnInputStateChanged(state);

  EXPECT_EQ(
      controller()->GetTooltipForTool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH),
      u"");
  EXPECT_EQ(controller()->GetTooltipForModel(
                omnibox::ModelMode::MODEL_MODE_GEMINI_PRO),
            u"");

  ui::SimpleMenuModel* menu_model = controller()->menu_model();
  ASSERT_TRUE(menu_model);
  for (size_t i = 0; i < menu_model->GetItemCount(); ++i) {
    int cmd_id = menu_model->GetCommandIdAt(i);
    EXPECT_EQ(controller()->GetTooltipForCommandId(cmd_id), u"");
  }
}

TEST_F(OmniboxContextMenuControllerTest,
       KeysOnlyToolAndModelConfigsShowLabelAndIcon) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kAimUseSearchboxConfigIconIds);

  constexpr omnibox::ToolKey kToolKey = 99;
  constexpr omnibox::ModelKey kModelKey = 98;

  omnibox::InputState state;
  state.allowed_tools = {kToolKey};
  omnibox::ToolConfig tool_config;
  tool_config.set_tool_key(kToolKey);
  tool_config.set_menu_label("Custom tool");
  tool_config.mutable_icon()->set_icon_id(
      omnibox::IconResourceIds::TRAVEL_EXPLORE);
  state.tool_configs.push_back(tool_config);

  state.allowed_models = {kModelKey};
  omnibox::ModelConfig model_config;
  model_config.set_model_key(kModelKey);
  model_config.set_menu_label("Custom model");
  model_config.mutable_icon()->set_icon_id(omnibox::IconResourceIds::BOLT);
  state.model_configs.push_back(model_config);

  controller()->OnInputStateChanged(state);

  EXPECT_EQ(controller()->GetMenuLabelForTool(kToolKey), u"Custom tool");
  EXPECT_FALSE(controller()->GetIconForTool(kToolKey).IsEmpty());
  EXPECT_EQ(controller()->GetMenuLabelForModel(kModelKey), u"Custom model");
  EXPECT_FALSE(controller()->GetIconForModel(kModelKey).IsEmpty());

  ui::SimpleMenuModel* menu_model = controller()->menu_model();
  ASSERT_TRUE(menu_model);
  bool found_tool = false;
  bool found_model = false;
  for (size_t i = 0; i < menu_model->GetItemCount(); ++i) {
    if (menu_model->GetLabelAt(i) == u"Custom tool") {
      found_tool = true;
      EXPECT_FALSE(menu_model->GetIconAt(i).IsEmpty());
    } else if (menu_model->GetLabelAt(i) == u"Custom model") {
      found_model = true;
      EXPECT_FALSE(menu_model->GetIconAt(i).IsEmpty());
    }
  }
  EXPECT_TRUE(found_tool);
  EXPECT_TRUE(found_model);
}

TEST_F(OmniboxContextMenuControllerTest,
       ShareTabsTooltip_TabsChecked_FeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kComposeboxContextMenuTooltips,
                                 omnibox::kContextManagementInComposebox,
                                 omnibox::kContextManagementInOmnibox},
                                {});

  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs;
  OmniboxContextMenuController::TabInfo tab;
  tab.tab_id = 1;
  tab.title = u"Tab 1";
  tab.url = GURL("https://example.com");
  tab.is_checked = true;
  mock_tabs.push_back(tab);
  controller()->SetMockTabs(mock_tabs);
  controller()->RebuildMenu();

  EXPECT_EQ(controller()->GetShareTabsTooltip(),
            l10n_util::GetStringUTF16(IDS_COMPOSE_SHARING_TABS_WITH_GOOGLE));
  EXPECT_EQ(controller()->GetTooltipForCommandId(
                IDC_OMNIBOX_CONTEXT_SHARED_TABS_SUBMENU),
            l10n_util::GetStringUTF16(IDS_COMPOSE_SHARING_TABS_WITH_GOOGLE));
}

TEST_F(OmniboxContextMenuControllerTest,
       ShareTabsTooltip_NoTabsChecked_FeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kComposeboxContextMenuTooltips,
                                 omnibox::kContextManagementInComposebox,
                                 omnibox::kContextManagementInOmnibox},
                                {});

  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs;
  OmniboxContextMenuController::TabInfo tab;
  tab.tab_id = 1;
  tab.title = u"Tab 1";
  tab.url = GURL("https://example.com");
  tab.is_checked = false;
  mock_tabs.push_back(tab);
  controller()->SetMockTabs(mock_tabs);
  controller()->RebuildMenu();

  EXPECT_EQ(
      controller()->GetShareTabsTooltip(),
      l10n_util::GetStringUTF16(IDS_COMPOSE_ADD_OPEN_TABS_TO_ASK_ANYTHING));
  EXPECT_EQ(
      controller()->GetTooltipForCommandId(
          IDC_OMNIBOX_CONTEXT_SHARED_TABS_SUBMENU),
      l10n_util::GetStringUTF16(IDS_COMPOSE_ADD_OPEN_TABS_TO_ASK_ANYTHING));
}

TEST_F(OmniboxContextMenuControllerTest, ShareTabsTooltip_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kContextManagementInComposebox,
                                 omnibox::kContextManagementInOmnibox},
                                {omnibox::kComposeboxContextMenuTooltips});

  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs;
  OmniboxContextMenuController::TabInfo tab;
  tab.tab_id = 1;
  tab.title = u"Tab 1";
  tab.url = GURL("https://example.com");
  tab.is_checked = true;
  mock_tabs.push_back(tab);
  controller()->SetMockTabs(mock_tabs);
  controller()->RebuildMenu();

  EXPECT_EQ(controller()->GetShareTabsTooltip(), u"");
  EXPECT_EQ(controller()->GetTooltipForCommandId(
                IDC_OMNIBOX_CONTEXT_SHARED_TABS_SUBMENU),
            u"");
}

TEST_F(OmniboxContextMenuControllerTest,
       ExecuteCommand_TabSelectionRecordsTabPickerTelemetry) {
  base::HistogramTester histogram_tester;

  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs;
  OmniboxContextMenuController::TabInfo tab0;
  tab0.tab_id = 1;
  tab0.title = u"Tab 1";
  tab0.url = GURL("https://example.com/1");
  tab0.is_active_tab = false;
  mock_tabs.push_back(tab0);

  OmniboxContextMenuController::TabInfo tab1;
  tab1.tab_id = 2;
  tab1.title = u"Tab 2";
  tab1.url = GURL("https://example.com/2");
  tab1.is_active_tab = true;
  mock_tabs.push_back(tab1);

  controller()->SetMockTabs(mock_tabs);
  controller()->RebuildMenu();

  // Execute command on tab 1 (command ID: 33000 + 1).
  controller()->ExecuteCommand(33000 + 1, 0);

  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.TabPicker.SelectedTabIsActive.Omnibox", true, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.TabPicker.SelectedTabPosition.Omnibox", 1, 1);
}

TEST_F(OmniboxContextMenuControllerTest,
       ExecuteCommand_TabSelectionWithoutActiveTabOmitsIsActiveMetric) {
  base::HistogramTester histogram_tester;

  std::vector<OmniboxContextMenuController::TabInfo> mock_tabs;
  OmniboxContextMenuController::TabInfo tab0;
  tab0.tab_id = 1;
  tab0.title = u"Tab 1";
  tab0.url = GURL("https://example.com/1");
  tab0.is_active_tab = false;
  mock_tabs.push_back(tab0);

  controller()->SetMockTabs(mock_tabs);
  controller()->RebuildMenu();

  // Execute command on tab 0 (command ID: 33000 + 0).
  controller()->ExecuteCommand(33000 + 0, 0);

  histogram_tester.ExpectTotalCount(
      "ContextualSearch.TabPicker.SelectedTabIsActive.Omnibox", 0);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.TabPicker.SelectedTabPosition.Omnibox", 0, 1);
}

class OmniboxContextMenuControllerSingleTabItemTest
    : public OmniboxContextMenuControllerTest {
 public:
  OmniboxContextMenuControllerSingleTabItemTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{omnibox::kContextManagementInComposebox,
          {{omnibox::kContextManagementInComposeboxSingleTabMenuItem.name,
            "true"}}},
         {omnibox::kContextManagementInOmnibox, {}}},
        {});
  }

  void SetUp() override {
    OmniboxContextMenuControllerTest::SetUp();
    omnibox::InputState state;
    state.allowed_input_types.push_back(
        omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
    controller()->OnInputStateChanged(state);
  }

  static OmniboxContextMenuController::TabInfo MakeTab(
      int tab_id,
      std::u16string title,
      bool is_active_tab,
      bool is_checked = false) {
    OmniboxContextMenuController::TabInfo tab;
    tab.tab_id = tab_id;
    tab.title = std::move(title);
    tab.url = GURL("https://example.com/" + base::NumberToString(tab_id));
    tab.is_active_tab = is_active_tab;
    tab.is_checked = is_checked;
    return tab;
  }

  std::optional<size_t> SingleTabIndex() {
    return controller()->menu_model()->GetIndexOfCommandId(
        IDC_OMNIBOX_CONTEXT_SINGLE_TAB);
  }

  std::optional<size_t> SubmenuIndex() {
    return controller()->menu_model()->GetIndexOfCommandId(
        IDC_OMNIBOX_CONTEXT_SHARED_TABS_SUBMENU);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(OmniboxContextMenuControllerSingleTabItemTest,
       ShowsCurrentTabAboveAddTabsRow) {
  controller()->SetMockTabs({MakeTab(1, u"Active", /*is_active_tab=*/true),
                             MakeTab(2, u"Other", /*is_active_tab=*/false)});
  controller()->RebuildMenu();

  ui::SimpleMenuModel* menu = controller()->menu_model();
  ASSERT_TRUE(SingleTabIndex().has_value());
  ASSERT_TRUE(SubmenuIndex().has_value());
  EXPECT_EQ(*SingleTabIndex(), 1u);
  EXPECT_EQ(*SingleTabIndex() + 1, *SubmenuIndex());

  EXPECT_EQ(menu->GetTypeAt(0), ui::MenuModel::TYPE_TITLE);
  EXPECT_EQ(menu->GetLabelAt(0),
            l10n_util::GetStringUTF16(IDS_OMNIBOX_NAVATTACH_TABS));

  const size_t index = *SingleTabIndex();
  EXPECT_EQ(menu->GetTypeAt(index), ui::MenuModel::TYPE_COMMAND);
  EXPECT_EQ(menu->GetLabelAt(index), u"Active");
  EXPECT_EQ(menu->GetMinorTextAt(index), u"");
  EXPECT_TRUE(menu->GetMinorIconAt(index).IsEmpty());
  EXPECT_FALSE(menu->GetIconAt(index).IsEmpty());
  EXPECT_EQ(menu->GetElementIdentifierAt(index),
            OmniboxContextMenuController::kSingleTabMenuItemIdForTesting);
}

TEST_F(OmniboxContextMenuControllerSingleTabItemTest,
       OmitsTabsHeaderWhenShowContextMenuHeadersDisabled) {
  base::test::ScopedFeatureList headers_feature_list;
  headers_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::internal::kWebUIOmniboxAimPopup,
      {{omnibox::kShowContextMenuHeaders.name, "false"}});

  controller()->SetMockTabs({MakeTab(1, u"Active", /*is_active_tab=*/true)});
  controller()->RebuildMenu();

  ASSERT_TRUE(SingleTabIndex().has_value());
  EXPECT_EQ(*SingleTabIndex(), 0u);
}

TEST_F(OmniboxContextMenuControllerSingleTabItemTest,
       OmitsTabsHeaderWhenTabsHeaderParamDisabled) {
  base::test::ScopedFeatureList tabs_header_feature_list;
  tabs_header_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{omnibox::kContextManagementInComposeboxSingleTabMenuItem.name, "true"},
       {omnibox::kContextManagementInComposeboxTabsHeader.name, "false"}});

  omnibox::InputState state;
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  state.allowed_tools.push_back(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  omnibox::SectionConfig tools_section;
  tools_section.set_header("Tools");
  state.tools_section_config = tools_section;
  controller()->OnInputStateChanged(state);

  controller()->SetMockTabs({MakeTab(1, u"Active", /*is_active_tab=*/true)});
  controller()->RebuildMenu();

  ASSERT_TRUE(SingleTabIndex().has_value());
  EXPECT_EQ(*SingleTabIndex(), 0u);

  ui::SimpleMenuModel* menu = controller()->menu_model();
  std::vector<std::u16string> titles;
  for (size_t i = 0; i < menu->GetItemCount(); ++i) {
    if (menu->GetTypeAt(i) == ui::MenuModel::TYPE_TITLE) {
      titles.push_back(menu->GetLabelAt(i));
    }
  }
  EXPECT_THAT(titles, testing::Not(testing::Contains(l10n_util::GetStringUTF16(
                          IDS_OMNIBOX_NAVATTACH_TABS))));
  EXPECT_THAT(titles, testing::Contains(u"Tools"));
}

TEST_F(OmniboxContextMenuControllerSingleTabItemTest,
       ShowsRecentTabWhenNoActiveTab) {
  controller()->SetMockTabs({MakeTab(1, u"Recent", /*is_active_tab=*/false),
                             MakeTab(2, u"Older", /*is_active_tab=*/false)});
  controller()->RebuildMenu();

  ui::SimpleMenuModel* menu = controller()->menu_model();
  ASSERT_TRUE(SingleTabIndex().has_value());
  const size_t index = *SingleTabIndex();
  EXPECT_EQ(menu->GetLabelAt(index), u"Recent");
  EXPECT_EQ(menu->GetMinorTextAt(index), u"");
}

TEST_F(OmniboxContextMenuControllerSingleTabItemTest,
       SurfacesActiveTabEvenWhenNotFirst) {
  // Checked tabs sort ahead of the active tab in `GetRecentTabs()`, so the
  // active tab is not necessarily at index 0.
  controller()->SetMockTabs(
      {MakeTab(1, u"Checked", /*is_active_tab=*/false, /*is_checked=*/true),
       MakeTab(2, u"Active", /*is_active_tab=*/true)});
  controller()->RebuildMenu();

  ui::SimpleMenuModel* menu = controller()->menu_model();
  ASSERT_TRUE(SingleTabIndex().has_value());
  EXPECT_EQ(menu->GetLabelAt(*SingleTabIndex()), u"Active");
  EXPECT_EQ(menu->GetMinorTextAt(*SingleTabIndex()), u"");
}

TEST_F(OmniboxContextMenuControllerSingleTabItemTest,
       CheckmarkReflectsSelection) {
  controller()->SetMockTabs(
      {MakeTab(1, u"Active", /*is_active_tab=*/true, /*is_checked=*/true)});
  controller()->RebuildMenu();

  ui::SimpleMenuModel* menu = controller()->menu_model();
  ASSERT_TRUE(SingleTabIndex().has_value());
  EXPECT_FALSE(menu->GetMinorIconAt(*SingleTabIndex()).IsEmpty());
}

TEST_F(OmniboxContextMenuControllerSingleTabItemTest, TabRemainsInFlyout) {
  controller()->SetMockTabs({MakeTab(1, u"Active", /*is_active_tab=*/true),
                             MakeTab(2, u"Other", /*is_active_tab=*/false)});
  controller()->RebuildMenu();

  ui::SimpleMenuModel* submenu = controller()->shared_tabs_menu_model();
  ASSERT_TRUE(submenu);
  ASSERT_EQ(submenu->GetItemCount(), 2u);
  EXPECT_EQ(submenu->GetLabelAt(0), u"Active");
  EXPECT_EQ(submenu->GetLabelAt(1), u"Other");
}

TEST_F(OmniboxContextMenuControllerSingleTabItemTest,
       HiddenWhenSmartTabSharingActive) {
  base::test::ScopedFeatureList sts_feature_list;
  sts_feature_list.InitFromCommandLine(
      "ContextualTasksForceEntryPointEligibility,"
      "ContextualTasksContext<ContextualTasksContextStudy."
      "ContextualTasksContextGroup:ContextualTasksContextSmartTabSharing/true",
      "");

  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);
  controller()->SetMockTabs({MakeTab(1, u"Active", /*is_active_tab=*/true)});

  fake_handler.active_ = true;
  controller()->RebuildMenu();
  EXPECT_FALSE(SingleTabIndex().has_value());
  EXPECT_NE(controller()->menu_model()->GetTypeAt(0),
            ui::MenuModel::TYPE_TITLE);
  EXPECT_TRUE(controller()
                  ->menu_model()
                  ->GetIndexOfCommandId(IDC_OMNIBOX_CONTEXT_SMART_TAB_SHARING)
                  .has_value());

  fake_handler.active_ = false;
  controller()->RebuildMenu();
  EXPECT_TRUE(SingleTabIndex().has_value());
  EXPECT_EQ(controller()->menu_model()->GetTypeAt(0),
            ui::MenuModel::TYPE_TITLE);
}

TEST_F(OmniboxContextMenuControllerSingleTabItemTest, HiddenWhenNoTabs) {
  controller()->SetMockTabs({});
  controller()->RebuildMenu();
  EXPECT_FALSE(SingleTabIndex().has_value());
  if (controller()->menu_model()->GetItemCount() > 0) {
    EXPECT_NE(controller()->menu_model()->GetLabelAt(0),
              l10n_util::GetStringUTF16(IDS_OMNIBOX_NAVATTACH_TABS));
  }
}

TEST_F(OmniboxContextMenuControllerSingleTabItemTest,
       AliasResolvesToUnderlyingTabCommand) {
  controller()->SetMockTabs({MakeTab(1, u"Other", /*is_active_tab=*/false),
                             MakeTab(2, u"Active", /*is_active_tab=*/true)});
  controller()->RebuildMenu();

  // The active tab is the second suggestion, i.e. command 33000 + 1.
  constexpr int kActiveTabCommandId = 33000 + 1;
  EXPECT_TRUE(controller()->IsCommandIdEnabled(IDC_OMNIBOX_CONTEXT_SINGLE_TAB));
  EXPECT_TRUE(controller()->IsCommandIdEnabled(kActiveTabCommandId));
  EXPECT_TRUE(controller()->IsCommandIdVisible(IDC_OMNIBOX_CONTEXT_SINGLE_TAB));
  EXPECT_TRUE(controller()->IsCommandIdVisible(kActiveTabCommandId));

  controller()->SetTabContextEnabled(false);
  EXPECT_FALSE(
      controller()->IsCommandIdEnabled(IDC_OMNIBOX_CONTEXT_SINGLE_TAB));
  controller()->SetTabContextEnabled(true);

  // Executing the alias behaves like executing the flyout row for the same
  // tab, including the tab picker telemetry for that tab's position.
  base::HistogramTester histogram_tester;
  controller()->ExecuteCommand(IDC_OMNIBOX_CONTEXT_SINGLE_TAB, 0);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.TabPicker.SelectedTabIsActive.Omnibox", true, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.TabPicker.SelectedTabPosition.Omnibox", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.SingleTabMenuItem.Action.Omnibox",
      omnibox::SingleTabMenuItemAction::kCurrentTabSelected, 1);
}

TEST_F(OmniboxContextMenuControllerSingleTabItemTest,
       SingleTabItemMetrics_SelectAndDeselectCurrentTab) {
  SearchboxContextData searchbox_context_data(
      browser_window_interface_.GetUnownedUserDataHost());
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);
  controller()->SetMockTabs({MakeTab(1, u"Active", /*is_active_tab=*/true),
                             MakeTab(2, u"Other", /*is_active_tab=*/false)});
  controller()->RebuildMenu();

  base::HistogramTester histogram_tester;
  controller()->ExecuteCommand(IDC_OMNIBOX_CONTEXT_SINGLE_TAB, 0);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.SingleTabMenuItem.Action.Omnibox",
      omnibox::SingleTabMenuItemAction::kCurrentTabSelected, 1);
  auto pending_context = searchbox_context_data.TakePendingContext();
  ASSERT_TRUE(pending_context);
  ASSERT_EQ(1u, pending_context->file_infos.size());
  ASSERT_TRUE(pending_context->file_infos[0]->is_tab_attachment());
  EXPECT_TRUE(pending_context->file_infos[0]
                  ->get_tab_attachment()
                  ->from_single_tab_menu_item);
  EXPECT_TRUE(
      pending_context->file_infos[0]->get_tab_attachment()->is_active_tab);

  // Stage tab 1 as uploaded and execute `IDC_OMNIBOX_CONTEXT_SINGLE_TAB` again
  // to deselect it.
  fake_handler.selected_tabs[base::UnguessableToken::Create()] = 1;
  controller()->ExecuteCommand(IDC_OMNIBOX_CONTEXT_SINGLE_TAB, 0);
  histogram_tester.ExpectBucketCount(
      "ContextualSearch.SingleTabMenuItem.Action.Omnibox",
      omnibox::SingleTabMenuItemAction::kCurrentTabDeselected, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualSearch.SingleTabMenuItem.Action.Omnibox", 2);
}

TEST_F(OmniboxContextMenuControllerSingleTabItemTest,
       SingleTabItemMetrics_SelectAndDeselectRecentTab) {
  SearchboxContextData searchbox_context_data(
      browser_window_interface_.GetUnownedUserDataHost());
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);
  controller()->SetMockTabs({MakeTab(1, u"Recent", /*is_active_tab=*/false),
                             MakeTab(2, u"Older", /*is_active_tab=*/false)});
  controller()->RebuildMenu();

  base::HistogramTester histogram_tester;
  controller()->ExecuteCommand(IDC_OMNIBOX_CONTEXT_SINGLE_TAB, 0);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.SingleTabMenuItem.Action.Omnibox",
      omnibox::SingleTabMenuItemAction::kRecentTabSelected, 1);
  auto pending_context = searchbox_context_data.TakePendingContext();
  ASSERT_TRUE(pending_context);
  ASSERT_EQ(1u, pending_context->file_infos.size());
  ASSERT_TRUE(pending_context->file_infos[0]->is_tab_attachment());
  EXPECT_TRUE(pending_context->file_infos[0]
                  ->get_tab_attachment()
                  ->from_single_tab_menu_item);
  EXPECT_FALSE(
      pending_context->file_infos[0]->get_tab_attachment()->is_active_tab);

  // Stage tab 1 as uploaded and execute `IDC_OMNIBOX_CONTEXT_SINGLE_TAB` again
  // to deselect it.
  fake_handler.selected_tabs[base::UnguessableToken::Create()] = 1;
  controller()->ExecuteCommand(IDC_OMNIBOX_CONTEXT_SINGLE_TAB, 0);
  histogram_tester.ExpectBucketCount(
      "ContextualSearch.SingleTabMenuItem.Action.Omnibox",
      omnibox::SingleTabMenuItemAction::kRecentTabDeselected, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualSearch.SingleTabMenuItem.Action.Omnibox", 2);
}

TEST_F(OmniboxContextMenuControllerSingleTabItemTest,
       SingleTabItemMetrics_FlyoutDoesNotRecordSingleTabMetrics) {
  SearchboxContextData searchbox_context_data(
      browser_window_interface_.GetUnownedUserDataHost());
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);
  controller()->SetMockTabs({MakeTab(1, u"Active", /*is_active_tab=*/true),
                             MakeTab(2, u"Other", /*is_active_tab=*/false)});
  controller()->RebuildMenu();

  base::HistogramTester histogram_tester;
  // Execute the flyout command (33000) directly instead of
  // `IDC_OMNIBOX_CONTEXT_SINGLE_TAB`.
  controller()->ExecuteCommand(33000, 0);
  auto pending_context = searchbox_context_data.TakePendingContext();
  ASSERT_TRUE(pending_context);
  ASSERT_EQ(1u, pending_context->file_infos.size());
  ASSERT_TRUE(pending_context->file_infos[0]->is_tab_attachment());
  EXPECT_FALSE(pending_context->file_infos[0]
                   ->get_tab_attachment()
                   ->from_single_tab_menu_item);
  fake_handler.selected_tabs[base::UnguessableToken::Create()] = 1;
  controller()->ExecuteCommand(33000, 0);

  histogram_tester.ExpectTotalCount(
      "ContextualSearch.SingleTabMenuItem.Action.Omnibox", 0);
}

TEST_F(OmniboxContextMenuControllerSingleTabItemTest,
       FaviconUpdatesMainMenuRow) {
  controller()->SetMockTabs({MakeTab(1, u"Active", /*is_active_tab=*/true)});
  controller()->RebuildMenu();
  ASSERT_TRUE(SingleTabIndex().has_value());

  favicon_base::FaviconImageResult result;
  result.image = gfx::test::CreateImage(16, 16);
  controller()->OnFaviconDataAvailable(IDC_OMNIBOX_CONTEXT_SINGLE_TAB, result);

  ui::ImageModel icon =
      controller()->menu_model()->GetIconAt(*SingleTabIndex());
  EXPECT_TRUE(icon.IsImage());
  // The flyout row keeps its own (default) icon.
  EXPECT_FALSE(controller()->shared_tabs_menu_model()->GetIconAt(0).IsImage());
}

TEST_F(OmniboxContextMenuControllerTest, SingleTabItem_HiddenWhenParamOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{omnibox::kContextManagementInComposebox,
        {{omnibox::kContextManagementInComposeboxSingleTabMenuItem.name,
          "false"}}},
       {omnibox::kContextManagementInOmnibox, {}}},
      {});

  OmniboxContextMenuController::TabInfo tab;
  tab.tab_id = 1;
  tab.title = u"Active";
  tab.url = GURL("https://example.com");
  tab.is_active_tab = true;
  controller()->SetMockTabs({tab});
  omnibox::InputState state;
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  controller()->OnInputStateChanged(state);

  EXPECT_FALSE(controller()
                   ->menu_model()
                   ->GetIndexOfCommandId(IDC_OMNIBOX_CONTEXT_SINGLE_TAB)
                   .has_value());
  ASSERT_TRUE(controller()->shared_tabs_menu_model());
}

TEST_F(OmniboxContextMenuControllerTest, PecToolCommandRecordsClick) {
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);
  omnibox::InputState state;
  state.allowed_tools.push_back(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  controller()->OnInputStateChanged(state);
  ASSERT_EQ(controller()->tool_for_command_id_.size(), 1u);
  const int command_id = controller()->tool_for_command_id_.begin()->first;
  const std::string clicked =
      base::StrCat({kClassicContextTypeHistogramPrefix, ".Clicked"});
  base::HistogramTester histogram_tester;

  controller()->ExecuteCommand(command_id, /*event_flags=*/0);
  EXPECT_EQ(fake_handler.active_tool_mode(),
            omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  histogram_tester.ExpectUniqueSample(clicked,
                                      omnibox::ContextType::kDeepResearch, 1);
}

TEST_F(OmniboxContextMenuControllerTest, PecModelCommandRecordsClick) {
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);
  omnibox::InputState state;
  state.allowed_models.push_back(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  controller()->OnInputStateChanged(state);
  ASSERT_EQ(controller()->model_for_command_id_.size(), 1u);
  const int command_id = controller()->model_for_command_id_.begin()->first;
  const std::string clicked =
      base::StrCat({kClassicContextTypeHistogramPrefix, ".Clicked"});
  base::HistogramTester histogram_tester;

  controller()->ExecuteCommand(command_id, /*event_flags=*/0);
  EXPECT_EQ(fake_handler.active_model_mode(),
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  histogram_tester.ExpectUniqueSample(clicked,
                                      omnibox::ContextType::kThinkingModel, 1);
}

TEST_F(OmniboxContextMenuControllerTest,
       ActiveModelShowsCheckmarkWhenOmniboxEverywhereInComposeboxMode) {
  class TestOmniboxEverywhereUIConfig : public OmniboxEverywhereUIConfig {
   public:
    bool IsWebUIEnabled(content::BrowserContext*) override { return true; }
  };
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider(
      variations::VariationsIdsProvider::Mode::kUseSignedInState);
  base::test::ScopedFeatureList feature_list(omnibox::kOmniboxEverywhere);
  content::ScopedWebUIConfigRegistration webui_config_reg(
      std::make_unique<TestOmniboxEverywhereUIConfig>());
  content::WebContentsTester::For(web_contents_.get())
      ->NavigateAndCommit(GURL(chrome::kChromeUIOmniboxEverywhereURL));
  ASSERT_TRUE(web_contents_->GetWebUI());
  auto* omnibox_everywhere_ui =
      web_contents_->GetWebUI()->GetController()->GetAs<OmniboxEverywhereUI>();
  ASSERT_TRUE(omnibox_everywhere_ui);

  omnibox::InputState state;
  state.allowed_models = {omnibox::ModelMode::MODEL_MODE_GEMINI_PRO};
  state.active_model = omnibox::ModelMode::MODEL_MODE_GEMINI_PRO;
  omnibox::ModelConfig model_config;
  model_config.set_model_key(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  model_config.set_menu_label("Thinking");
  state.model_configs.push_back(model_config);

  const gfx::VectorIcon& expected_check_icon =
      features::IsRoundedIconsEnabled() ? kCheckSmallIcon : kCheckOldIcon;

  auto find_model_index = [&]() -> std::optional<size_t> {
    ui::SimpleMenuModel* menu_model = controller()->menu_model();
    for (size_t i = 0; i < menu_model->GetItemCount(); ++i) {
      if (menu_model->GetLabelAt(i) == u"Thinking") {
        return i;
      }
    }
    return std::nullopt;
  };

  auto has_checkmark_at = [&](size_t index) {
    ui::SimpleMenuModel* menu_model = controller()->menu_model();
    auto is_check = [&](const ui::ImageModel& icon) {
      return icon.IsVectorIcon() &&
             icon.GetVectorIcon().vector_icon() == &expected_check_icon;
    };
    return is_check(menu_model->GetIconAt(index)) ||
           is_check(menu_model->GetMinorIconAt(index));
  };

  // In Searchbox mode, the model item does not show a selected checkmark.
  omnibox_everywhere_ui->SetIsComposebox(false);
  controller()->OnInputStateChanged(state);
  std::optional<size_t> model_index = find_model_index();
  ASSERT_TRUE(model_index.has_value());
  EXPECT_FALSE(has_checkmark_at(*model_index));

  // In Composebox mode, IsAimPopupOpen() is true and the active model shows
  // the selected checkmark.
  omnibox_everywhere_ui->SetIsComposebox(true);
  controller()->RebuildMenu();
  model_index = find_model_index();
  ASSERT_TRUE(model_index.has_value());
  EXPECT_TRUE(has_checkmark_at(*model_index));
}

// `ExecuteWebUIMenuAction()` for the WebUI context menu.
class OmniboxContextMenuControllerWebUIMenuTest
    : public OmniboxContextMenuControllerTest {
 public:
  void TearDown() override {
    // Opening the file picker makes the file selector point at the edit model,
    // so destroy it before the omnibox controller, which owns the edit model.
    controller_.reset();
    file_selector_.reset();
    OmniboxContextMenuControllerTest::TearDown();
  }

 protected:
  int file_dialog_calls() {
    return static_cast<TestOmniboxPopupFileSelector*>(file_selector_.get())
        ->open_file_upload_dialog_calls();
  }
};

TEST_F(OmniboxContextMenuControllerWebUIMenuTest, ImageUploadOpensFilePicker) {
  omnibox::InputState state;
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  controller()->OnInputStateChanged(state);
  const int initial_calls = file_dialog_calls();

  controller()->ExecuteWebUIMenuAction(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE,
      omnibox::ToolMode::TOOL_MODE_UNSPECIFIED,
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  EXPECT_EQ(file_dialog_calls(), initial_calls + 1);
}

TEST_F(OmniboxContextMenuControllerWebUIMenuTest, ToolSetsToolMode) {
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);
  omnibox::InputState state;
  state.allowed_tools.push_back(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  controller()->OnInputStateChanged(state);

  controller()->ExecuteWebUIMenuAction(
      omnibox::InputType::INPUT_TYPE_UNSPECIFIED,
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  EXPECT_EQ(fake_handler.active_tool_mode(),
            omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
}

TEST_F(OmniboxContextMenuControllerWebUIMenuTest,
       ActionBeforeInputStateRunsOnceItArrives) {
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);

  controller()->ExecuteWebUIMenuAction(
      omnibox::InputType::INPUT_TYPE_UNSPECIFIED,
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_EQ(fake_handler.active_tool_mode(),
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);

  omnibox::InputState state;
  state.allowed_tools.push_back(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  controller()->OnInputStateChanged(state);
  EXPECT_EQ(fake_handler.active_tool_mode(),
            omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);

  // The deferred action runs only once.
  fake_handler.active_tool_mode_ = omnibox::ToolMode::TOOL_MODE_UNSPECIFIED;
  controller()->OnInputStateChanged(state);
  EXPECT_EQ(fake_handler.active_tool_mode(),
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
}

TEST_F(OmniboxContextMenuControllerWebUIMenuTest, DisabledToolIsNotRun) {
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);
  omnibox::InputState state;
  state.allowed_tools.push_back(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  state.disabled_tools.push_back(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  controller()->OnInputStateChanged(state);

  controller()->ExecuteWebUIMenuAction(
      omnibox::InputType::INPUT_TYPE_UNSPECIFIED,
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  EXPECT_EQ(fake_handler.active_tool_mode(),
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
}

TEST_F(OmniboxContextMenuControllerWebUIMenuTest, UnspecifiedActionIsNoOp) {
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);
  omnibox::InputState state;
  state.allowed_input_types.push_back(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  state.allowed_tools.push_back(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  controller()->OnInputStateChanged(state);
  const int initial_calls = file_dialog_calls();

  controller()->ExecuteWebUIMenuAction(
      omnibox::InputType::INPUT_TYPE_UNSPECIFIED,
      omnibox::ToolMode::TOOL_MODE_UNSPECIFIED,
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  EXPECT_EQ(file_dialog_calls(), initial_calls);
  EXPECT_EQ(fake_handler.active_tool_mode(),
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
}

TEST_F(OmniboxContextMenuControllerWebUIMenuTest,
       DisallowedActionIsDroppedNotDeferred) {
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);
  // The input state has arrived and doesn't allow Deep Search.
  controller()->OnInputStateChanged(omnibox::InputState());

  controller()->ExecuteWebUIMenuAction(
      omnibox::InputType::INPUT_TYPE_UNSPECIFIED,
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  // A later state that allows it must not run the stale pick.
  omnibox::InputState state;
  state.allowed_tools.push_back(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  controller()->OnInputStateChanged(state);
  EXPECT_EQ(fake_handler.active_tool_mode(),
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
}

TEST_F(OmniboxContextMenuControllerWebUIMenuTest, ActionDoesNotLogShown) {
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);
  omnibox::InputState state;
  state.allowed_tools.push_back(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  controller()->OnInputStateChanged(state);
  base::HistogramTester histogram_tester;

  controller()->ExecuteWebUIMenuAction(
      omnibox::InputType::INPUT_TYPE_UNSPECIFIED,
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  ASSERT_EQ(fake_handler.active_tool_mode(),
            omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  // The WebUI menu renders its own items, so running one must not count as
  // the native menu showing it.
  histogram_tester.ExpectTotalCount(
      base::StrCat({kClassicContextTypeHistogramPrefix, ".Shown"}), 0);
  histogram_tester.ExpectTotalCount(
      base::StrCat({kAimContextTypeHistogramPrefix, ".Shown"}), 0);
}

TEST_F(OmniboxContextMenuControllerWebUIMenuTest, WebUIToolRecordsClick) {
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);
  omnibox::InputState state;
  state.allowed_tools.push_back(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  controller()->OnInputStateChanged(state);
  base::HistogramTester histogram_tester;

  controller()->ExecuteWebUIMenuAction(
      omnibox::InputType::INPUT_TYPE_UNSPECIFIED,
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  EXPECT_EQ(fake_handler.active_tool_mode(),
            omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kClassicContextTypeHistogramPrefix, ".Clicked"}),
      omnibox::ContextType::kDeepResearch, 1);
}

TEST_F(OmniboxContextMenuControllerWebUIMenuTest, WebUIModelRecordsClick) {
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);
  omnibox::InputState state;
  state.allowed_models.push_back(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  controller()->OnInputStateChanged(state);
  base::HistogramTester histogram_tester;

  controller()->ExecuteWebUIMenuAction(
      omnibox::InputType::INPUT_TYPE_UNSPECIFIED,
      omnibox::ToolMode::TOOL_MODE_UNSPECIFIED,
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  EXPECT_EQ(fake_handler.active_model_mode(),
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kClassicContextTypeHistogramPrefix, ".Clicked"}),
      omnibox::ContextType::kThinkingModel, 1);
}

TEST_F(OmniboxContextMenuControllerWebUIMenuTest, DisabledModelIsNotRun) {
  FakeContextualSearchboxHandler fake_handler(profile_.get(),
                                              web_contents_.get());
  controller()->SetContextualSearchboxHandler(&fake_handler);
  omnibox::InputState state;
  state.allowed_models.push_back(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  state.disabled_models.push_back(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  controller()->OnInputStateChanged(state);

  controller()->ExecuteWebUIMenuAction(
      omnibox::InputType::INPUT_TYPE_UNSPECIFIED,
      omnibox::ToolMode::TOOL_MODE_UNSPECIFIED,
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  EXPECT_EQ(fake_handler.active_model_mode(),
            omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
}

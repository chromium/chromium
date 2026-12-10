// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/omnibox/autocomplete_controller_android.h"

#include <memory>
#include <optional>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/android/omnibox/composebox_query_controller_bridge.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/page_load_metrics/chrome_navigation_initiator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/contextual_search/input_state_model.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_controller_config.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/fake_autocomplete_provider_client.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/mock_navigation_handle.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/metrics_proto/omnibox_focus_type.pb.h"
#include "third_party/omnibox_proto/model_mode.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace {

// Aliases.
using ::testing::AllOf;
using ::testing::Bool;
using ::testing::Combine;
using ::testing::Conditional;
using ::testing::Eq;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::NiceMock;
using ::testing::Property;
using ::testing::Values;
using ::testing::WithParamInterface;

// Mocks -----------------------------------------------------------------------

class MockAutocompleteController : public AutocompleteController {
 public:
  MockAutocompleteController()
      : AutocompleteController(
            std::make_unique<FakeAutocompleteProviderClient>(),
            AutocompleteControllerConfig{}) {}

  // AutocompleteController:
  MOCK_METHOD(void, Start, (const AutocompleteInput&), (override));
};

}  // namespace

// AutocompleteControllerAndroidTest -------------------------------------------

// Base class for tests of `AutocompleteControllerAndroid`.
class AutocompleteControllerAndroidTest
    : public ChromeRenderViewHostTestHarness {
 public:
  AutocompleteControllerAndroid* controller() { return controller_; }
  NiceMock<MockAutocompleteController>* mock() { return mock_; }

  std::unique_ptr<ComposeboxQueryControllerBridge> CreateBridge() {
    auto bridge = ComposeboxQueryControllerBridge::CreateForTesting(
        profile(), web_contents());
    controller_->SetComposeboxQueryControllerBridge(bridge.get());
    return bridge;
  }

  std::unique_ptr<ComposeboxQueryControllerBridge>
  CreateBridgeWithDynamicFulfillment(
      base::test::ScopedFeatureList& feature_list,
      bool enabled) {
    if (enabled) {
      feature_list.InitWithFeatures(
          {omnibox::kDynamicAimFulfillment,
           omnibox::kDynamicAimFulfillmentAndroidOmnibox},
          {});
    } else {
      feature_list.InitWithFeatures(
          {}, {omnibox::kDynamicAimFulfillment,
               omnibox::kDynamicAimFulfillmentAndroidOmnibox});
    }
    return CreateBridge();
  }

  auto MatchInputState(omnibox::ToolKey tool,
                       omnibox::ModelKey model,
                       bool will_fulfill_in_aim) {
    return Property(&AutocompleteInput::input_state,
                    AllOf(Field(&omnibox::InputState::active_tool, Eq(tool)),
                          Field(&omnibox::InputState::active_model, Eq(model)),
                          Field(&omnibox::InputState::will_fulfill_in_aim,
                                Eq(will_fulfill_in_aim))));
  }

 private:
  // ChromeRenderViewHostTestHarness:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          auto* profile = Profile::FromBrowserContext(context);
          auto service = std::make_unique<NiceMock<MockAimEligibilityService>>(
              *profile->GetPrefs(), /*template_url_service=*/nullptr,
              /*url_loader_factory=*/nullptr,
              /*identity_manager=*/nullptr,
              AimEligibilityService::Configuration{});
          service->config().mutable_rule_set();
          service->config().add_model_configs()->set_model(
              omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
          service->config().add_model_configs()->set_model(
              omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
          service->config().add_tool_configs()->set_tool(
              omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
          return service;
        }));

    // Initialize autocomplete controller/mock.
    controller_ =
        AutocompleteControllerAndroid::Factory::GetForProfile(profile());
    ASSERT_TRUE(controller_);
    mock_ = controller_->SetAutocompleteControllerForTesting(
        std::make_unique<NiceMock<MockAutocompleteController>>());
  }

  raw_ptr<AutocompleteControllerAndroid> controller_ = nullptr;
  raw_ptr<NiceMock<MockAutocompleteController>> mock_ = nullptr;
};

TEST_F(AutocompleteControllerAndroidTest, OnOmniboxFocused_NTP) {
  using OEP = metrics::OmniboxEventProto;
  using OFT = metrics::OmniboxFocusType;

  GURL url("chrome://newtab");

  auto page_classification = OEP::NTP;

  EXPECT_CALL(
      *mock(),
      Start(AllOf(Property(&AutocompleteInput::text, IsEmpty()),
                  Property(&AutocompleteInput::current_url, Eq(url)),
                  Property(&AutocompleteInput::current_title, Eq(u"title")),
                  Property(&AutocompleteInput::focus_type,
                           Eq(OFT::INTERACTION_FOCUS)))));

  controller()->OnOmniboxFocused(nullptr, u"", url, page_classification,
                                 omnibox::TOOL_MODE_UNSPECIFIED, u"title");
}

TEST_F(AutocompleteControllerAndroidTest, OnOmniboxFocused_OTHER) {
  using OEP = metrics::OmniboxEventProto;
  using OFT = metrics::OmniboxFocusType;

  GURL url("https://site.biz/");

  auto page_classification = OEP::OTHER;

  EXPECT_CALL(
      *mock(),
      Start(AllOf(Property(&AutocompleteInput::text, IsEmpty()),
                  Property(&AutocompleteInput::current_url, Eq(url)),
                  Property(&AutocompleteInput::current_title, Eq(u"title")),
                  Property(&AutocompleteInput::focus_type,
                           Eq(OFT::INTERACTION_FOCUS)))));

  controller()->OnOmniboxFocused(nullptr, u"text", url, page_classification,
                                 omnibox::TOOL_MODE_UNSPECIFIED, u"title");
}

TEST_F(AutocompleteControllerAndroidTest, GetTemplateUrlForText_NotFound) {
  auto result = controller()->GetTemplateUrlForText(u"nonexistent_keyword");
  EXPECT_TRUE(result.is_null());
}

TEST_F(AutocompleteControllerAndroidTest, Start_InKeywordMode) {
  using OEP = metrics::OmniboxEventProto;

  GURL url("https://site.biz/");

  EXPECT_CALL(
      *mock(),
      Start(AllOf(Property(&AutocompleteInput::text, Eq(u"query")),
                  Property(&AutocompleteInput::current_url, Eq(url)),
                  Property(&AutocompleteInput::in_keyword_mode, Eq(true)))));

  controller()->Start(nullptr, u"query", -1, "", url, OEP::OTHER,
                      omnibox::TOOL_MODE_UNSPECIFIED, false, true, false, true);
}

TEST_F(AutocompleteControllerAndroidTest,
       CreateNavigationObserver_OmniboxDirectUrlInput_AttachesUserData) {
  content::MockNavigationHandle navigation_handle(web_contents());
  AutocompleteMatch match;
  match.transition = ui::PAGE_TRANSITION_TYPED;

  controller()->CreateNavigationObserver(
      reinterpret_cast<uintptr_t>(&navigation_handle),
      reinterpret_cast<uintptr_t>(&match));

  auto* holder =
      page_load_metrics::NavigationInitiatorHolder::GetForNavigationHandle(
          navigation_handle);
  ASSERT_TRUE(holder);
  EXPECT_EQ(holder->initiator(),
            chrome_navigation_initiator::kOmniboxDirectUrlInput);
}

TEST_F(AutocompleteControllerAndroidTest,
       CreateNavigationObserver_OmniboxDefaultSearchEngine_AttachesUserData) {
  content::MockNavigationHandle navigation_handle(web_contents());
  AutocompleteMatch match;
  match.transition = ui::PAGE_TRANSITION_GENERATED;

  controller()->CreateNavigationObserver(
      reinterpret_cast<uintptr_t>(&navigation_handle),
      reinterpret_cast<uintptr_t>(&match));

  auto* holder =
      page_load_metrics::NavigationInitiatorHolder::GetForNavigationHandle(
          navigation_handle);
  ASSERT_TRUE(holder);
  EXPECT_EQ(holder->initiator(),
            chrome_navigation_initiator::kOmniboxDefaultSearchEngine);
}

TEST_F(AutocompleteControllerAndroidTest,
       InputState_NullModelPreservesToolMode) {
  using OEP = metrics::OmniboxEventProto;
  std::unique_ptr<ComposeboxQueryControllerBridge> bridge = CreateBridge();
  bridge->ResetInputStateModel();
  ASSERT_EQ(bridge->input_state_model(), nullptr);
  GURL url("https://site.biz/");

  EXPECT_CALL(*mock(), Start(MatchInputState(omnibox::TOOL_MODE_IMAGE_GEN,
                                             omnibox::MODEL_MODE_UNSPECIFIED,
                                             /*will_fulfill_in_aim=*/true)))
      .Times(2);

  controller()->Start(nullptr, u"query", -1, "", url,
                      OEP::OTHER_OMNIBOX_COMPOSEBOX,
                      omnibox::TOOL_MODE_IMAGE_GEN, false, false, false, true);
  controller()->OnOmniboxFocused(nullptr, u"", url,
                                 OEP::OTHER_OMNIBOX_COMPOSEBOX,
                                 omnibox::TOOL_MODE_IMAGE_GEN, u"title");
}

TEST_F(AutocompleteControllerAndroidTest,
       InputState_DynamicFulfillmentDisabledLeavesDefaults) {
  using OEP = metrics::OmniboxEventProto;
  base::test::ScopedFeatureList feature_list;
  std::unique_ptr<ComposeboxQueryControllerBridge> bridge =
      CreateBridgeWithDynamicFulfillment(feature_list, /*enabled=*/false);
  ASSERT_TRUE(bridge->input_state_model());
  ASSERT_FALSE(bridge->input_state_model()->dynamic_aim_fulfillment_enabled());
  ASSERT_EQ(bridge->input_state_model()->GetInputState().active_model,
            omnibox::MODEL_MODE_GEMINI_REGULAR);
  GURL url("https://site.biz/");

  EXPECT_CALL(*mock(), Start(MatchInputState(omnibox::TOOL_MODE_IMAGE_GEN,
                                             omnibox::MODEL_MODE_UNSPECIFIED,
                                             /*will_fulfill_in_aim=*/true)))
      .Times(2);

  controller()->Start(nullptr, u"query", -1, "", url,
                      OEP::NTP_OMNIBOX_COMPOSEBOX, omnibox::TOOL_MODE_IMAGE_GEN,
                      false, false, false, true);
  controller()->OnOmniboxFocused(nullptr, u"", url, OEP::NTP_OMNIBOX_COMPOSEBOX,
                                 omnibox::TOOL_MODE_IMAGE_GEN, u"title");
}

TEST_F(AutocompleteControllerAndroidTest,
       InputState_DynamicFulfillmentSrpPassesWillFulfillFalse) {
  using OEP = metrics::OmniboxEventProto;
  base::test::ScopedFeatureList feature_list;
  std::unique_ptr<ComposeboxQueryControllerBridge> bridge =
      CreateBridgeWithDynamicFulfillment(feature_list, /*enabled=*/true);
  ASSERT_TRUE(bridge->input_state_model());
  ASSERT_FALSE(
      bridge->input_state_model()->GetInputState().will_fulfill_in_aim);
  GURL url("https://site.biz/");

  EXPECT_CALL(*mock(), Start(MatchInputState(omnibox::TOOL_MODE_IMAGE_GEN,
                                             omnibox::MODEL_MODE_UNSPECIFIED,
                                             /*will_fulfill_in_aim=*/false)))
      .Times(2);

  controller()->Start(nullptr, u"query", -1, "", url,
                      OEP::NTP_OMNIBOX_COMPOSEBOX, omnibox::TOOL_MODE_IMAGE_GEN,
                      false, false, false, true);
  controller()->OnOmniboxFocused(nullptr, u"", url, OEP::NTP_OMNIBOX_COMPOSEBOX,
                                 omnibox::TOOL_MODE_IMAGE_GEN, u"title");
}

TEST_F(AutocompleteControllerAndroidTest,
       InputState_DynamicFulfillmentAimPassesActiveModelAndToolMode) {
  using OEP = metrics::OmniboxEventProto;
  base::test::ScopedFeatureList feature_list;
  std::unique_ptr<ComposeboxQueryControllerBridge> bridge =
      CreateBridgeWithDynamicFulfillment(feature_list, /*enabled=*/true);
  bridge->SetActiveModel(omnibox::MODEL_MODE_GEMINI_PRO);
  ASSERT_TRUE(bridge->input_state_model());
  ASSERT_TRUE(bridge->input_state_model()->GetInputState().will_fulfill_in_aim);
  ASSERT_EQ(bridge->input_state_model()->GetInputState().active_model,
            omnibox::MODEL_MODE_GEMINI_PRO);
  GURL url("https://site.biz/");

  EXPECT_CALL(*mock(),
              Start(MatchInputState(omnibox::TOOL_MODE_IMAGE_GEN_UPLOAD,
                                    omnibox::MODEL_MODE_GEMINI_PRO,
                                    /*will_fulfill_in_aim=*/true)))
      .Times(2);

  controller()->Start(
      nullptr, u"query", -1, "", url, OEP::OTHER_OMNIBOX_COMPOSEBOX,
      omnibox::TOOL_MODE_IMAGE_GEN_UPLOAD, false, false, false, true);
  controller()->OnOmniboxFocused(nullptr, u"", url,
                                 OEP::OTHER_OMNIBOX_COMPOSEBOX,
                                 omnibox::TOOL_MODE_IMAGE_GEN_UPLOAD, u"title");
}

TEST_F(AutocompleteControllerAndroidTest,
       InputState_NonComposeboxKeepsDefaults) {
  using OEP = metrics::OmniboxEventProto;
  base::test::ScopedFeatureList feature_list;
  std::unique_ptr<ComposeboxQueryControllerBridge> bridge =
      CreateBridgeWithDynamicFulfillment(feature_list, /*enabled=*/true);
  ASSERT_TRUE(bridge->input_state_model());
  ASSERT_FALSE(
      bridge->input_state_model()->GetInputState().will_fulfill_in_aim);
  GURL url("https://site.biz/");

  EXPECT_CALL(*mock(), Start(MatchInputState(omnibox::TOOL_MODE_UNSPECIFIED,
                                             omnibox::MODEL_MODE_UNSPECIFIED,
                                             /*will_fulfill_in_aim=*/true)))
      .Times(2);

  controller()->Start(nullptr, u"query", -1, "", url, OEP::OTHER,
                      omnibox::TOOL_MODE_UNSPECIFIED, false, false, false,
                      true);
  controller()->OnOmniboxFocused(nullptr, u"", url, OEP::OTHER,
                                 omnibox::TOOL_MODE_UNSPECIFIED, u"title");
}

TEST_F(AutocompleteControllerAndroidTest,
       InputState_NonComposeboxIgnoresActiveModel) {
  using OEP = metrics::OmniboxEventProto;
  base::test::ScopedFeatureList feature_list;
  std::unique_ptr<ComposeboxQueryControllerBridge> bridge =
      CreateBridgeWithDynamicFulfillment(feature_list, /*enabled=*/true);
  bridge->SetActiveModel(omnibox::MODEL_MODE_GEMINI_PRO);
  ASSERT_TRUE(bridge->input_state_model());
  ASSERT_EQ(bridge->input_state_model()->GetInputState().active_model,
            omnibox::MODEL_MODE_GEMINI_PRO);
  GURL url("https://site.biz/");

  EXPECT_CALL(*mock(), Start(MatchInputState(omnibox::TOOL_MODE_UNSPECIFIED,
                                             omnibox::MODEL_MODE_UNSPECIFIED,
                                             /*will_fulfill_in_aim=*/true)))
      .Times(2);

  controller()->Start(nullptr, u"query", -1, "", url, OEP::OTHER,
                      omnibox::TOOL_MODE_UNSPECIFIED, false, false, false,
                      true);
  controller()->OnOmniboxFocused(nullptr, u"", url, OEP::OTHER,
                                 omnibox::TOOL_MODE_UNSPECIFIED, u"title");
}

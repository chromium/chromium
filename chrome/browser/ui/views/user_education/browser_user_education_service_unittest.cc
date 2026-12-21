// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/user_education/browser_user_education_service.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_util.h"
#include "base/test/metrics/action_variants_reader.h"
#include "base/test/metrics/histogram_variants_reader.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_performance_tuning_manager.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_state.mojom-shared.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection_platform_delegate.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_iph_controller.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/mock_vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/split_view_iph_controller.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/global_media_controls/media_dialog_view.h"
#include "chrome/browser/ui/views/user_education/impl/browser_feature_promo_preconditions.h"
#include "chrome/browser/ui/views/user_education/impl/browser_user_education_context.h"
#include "chrome/browser/user_education/tutorial_identifiers.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/browser_apis/tab_strip/types/node_id.h"
#include "components/feature_engagement/public/configuration.h"
#include "components/feature_engagement/public/feature_configurations.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/pdf/browser/pdf_document_helper.h"
#include "components/pdf/browser/pdf_document_helper_client.h"
#include "components/performance_manager/public/user_tuning/prefs.h"
#include "components/prefs/pref_service.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tabs/public/tab_interface.h"
#include "components/user_education/common/feature_promo/feature_promo_registry.h"
#include "components/user_education/common/feature_promo/feature_promo_result.h"
#include "components/user_education/common/feature_promo/feature_promo_specification.h"
#include "components/user_education/common/feature_promo/impl/typed_data_collection.h"
#include "components/user_education/common/help_bubble/help_bubble_factory_registry.h"
#include "components/user_education/common/help_bubble/help_bubble_params.h"
#include "components/user_education/common/tutorial/tutorial_description.h"
#include "components/user_education/common/tutorial/tutorial_registry.h"
#include "components/user_education/common/tutorial/tutorial_service.h"
#include "components/user_education/common/user_education_data.h"
#include "components/user_education/common/user_education_metadata.h"
#include "components/user_education/test/test_help_bubble.h"
#include "components/user_education/test/test_user_education_storage_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "services/screen_ai/buildflags/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/interaction_sequence.h"
#include "ui/base/interaction/safe_castable.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace {

// Checks metadata and returns a list of errors.
std::vector<std::string> CheckMetadata(
    const user_education::Metadata& metadata) {
  std::vector<std::string> errors;
  if (!metadata.launch_milestone) {
    errors.emplace_back("launch milestone");
  }
  if (metadata.owners.empty()) {
    errors.emplace_back("owners list");
  }
  if (metadata.additional_description.empty()) {
    errors.emplace_back("description");
  }
  return errors;
}

template <size_t N>
bool Contains(const char* const (&values)[N], const std::string& value) {
  return std::find(std::begin(values), std::end(values), value) !=
         std::end(values);
}

class TestTutorialService : public user_education::TutorialService {
 public:
  using TutorialService::TutorialService;
  ~TestTutorialService() override = default;

 protected:
  std::u16string GetBodyIconAltText(bool is_last_step) const override {
    return std::u16string();
  }
};

}  // namespace

TEST(BrowserUserEducationServiceTest, CheckFeaturePromoHistograms) {
  std::optional<base::HistogramVariantsEntryMap> iph_features;
  std::vector<std::string> missing_features;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    iph_features =
        base::ReadVariantsFromHistogramsXml("IPHFeature", "feature_engagement");
    ASSERT_TRUE(iph_features.has_value());
  }

  user_education::FeaturePromoRegistry registry;
  MaybeRegisterChromeFeaturePromos(registry);
  const auto& iph_specifications = registry.feature_data();
  for (const auto& [feature, spec] : iph_specifications) {
    if (!iph_features->contains(feature->name)) {
      missing_features.emplace_back(feature->name);
    }
  }
  ASSERT_TRUE(missing_features.empty())
      << "IPH Features:\n"
      << base::JoinString(missing_features, ", ")
      << "\nconfigured in browser_user_education_service.cc but no "
         "corresponding variants were added to IPHFeature variants in "
         "//tools/metrics/histograms/metadata/feature_engagement/"
         "histograms.xml";
}

TEST(BrowserUserEducationServiceTest, CheckFeaturePromoActions) {
  std::vector<base::test::ActionVariantsEntryMap> iph_variants;
  std::vector<std::string> missing_features;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    iph_variants = base::test::ReadActionVariantsForAction(
        "UserEducation.MessageShown.IPH", "_");
    ASSERT_EQ(1U, iph_variants.size());
  }

  user_education::FeaturePromoRegistry registry;
  MaybeRegisterChromeFeaturePromos(registry);
  const auto& iph_specifications = registry.feature_data();
  for (const auto& [feature, spec] : iph_specifications) {
    std::string feature_name = feature->name;
    if (feature_name.starts_with("IPH_")) {
      feature_name = feature_name.substr(4);
    }
    if (!iph_variants[0].contains(feature_name)) {
      missing_features.emplace_back(feature->name);
    }
  }
  ASSERT_TRUE(missing_features.empty())
      << "IPH Features:\n"
      << base::JoinString(missing_features, ", ")
      << "\nconfigured in browser_user_education_service.cc but no "
         "corresponding action variants were added in "
         "//tools/metrics/actions/actions.xml";
}

TEST(BrowserUserEducationServiceTest, CheckNewBadgeHistograms) {
  std::optional<base::HistogramVariantsEntryMap> new_badge_features;
  std::vector<std::string> missing_features;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    new_badge_features = base::ReadVariantsFromHistogramsXml("NewBadgeFeature",
                                                             "user_education");
    ASSERT_TRUE(new_badge_features.has_value());
  }
  user_education::NewBadgeRegistry registry;
  MaybeRegisterChromeNewBadges(registry);
  const auto& new_badge_specifications = registry.feature_data();
  for (const auto& [feature, spec] : new_badge_specifications) {
    if (!new_badge_features->contains(feature->name)) {
      missing_features.emplace_back(feature->name);
    }
  }
  ASSERT_TRUE(missing_features.empty())
      << "New Badge Features:\n"
      << base::JoinString(missing_features, ", ")
      << "\nconfigured in browser_user_education_service.cc but no "
         "corresponding variants were added to NewBadgeFeature variants in "
         "//tools/metrics/histograms/metadata/user_education/histograms.xml";
}

TEST(BrowserUserEducationServiceTest, CheckTutorialHistograms) {
  std::optional<base::HistogramVariantsEntryMap> tutorial_features;
  std::map<std::string, std::string> known_histograms;
  std::vector<std::tuple<std::string, std::string, std::string>>
      histogram_collisions;
  std::vector<std::string> missing_features;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    tutorial_features =
        base::ReadVariantsFromHistogramsXml("TutorialID", "user_education");
    ASSERT_TRUE(tutorial_features.has_value());
  }
  user_education::TutorialRegistry registry;
  MaybeRegisterChromeTutorials(registry);
  const auto& tutorial_identifiers = registry.GetTutorialIdentifiers();
  for (const auto& identifier : tutorial_identifiers) {
    const auto* tutorial = registry.GetTutorialDescription(identifier);
    ASSERT_NE(nullptr, tutorial->histograms)
        << "Tutorials must be created with a histogram prefix";
    const auto variant_name = tutorial->histograms->GetTutorialPrefix();
    if (!known_histograms.emplace(variant_name, identifier).second) {
      histogram_collisions.emplace_back(
          identifier, known_histograms[identifier], variant_name);
    }
    if (!tutorial_features->contains(variant_name)) {
      missing_features.emplace_back(variant_name);
    }
  }
  EXPECT_TRUE(missing_features.empty())
      << "Tutorial Features:\n"
      << base::JoinString(missing_features, ", ")
      << "\nconfigured in browser_user_education_service.cc but no "
         "corresponding variants were added to TutorialID variants in "
         "//tools/metrics/histograms/metadata/user_education/histograms.xml";
  for (const auto& [t1, t2, histogram] : histogram_collisions) {
    ADD_FAILURE() << "Error: tutorial " << t1 << " and " << t2
                  << " share histogram " << histogram;
  }
  EXPECT_TRUE(histogram_collisions.empty());
}

TEST(BrowserUserEducationServiceTest, PreventNewHardCodedConfigurations) {
  // LINT.IfChange(HistoricallyAllowedConfigurationWarning)
  // ----------------------------------------------------------------
  // To be triaged:
  //
  // (These are listed because they were present prior to this test being
  // written; in the future as many as possible should be eliminated.
  //
  // DO NOT ADD ENTRIES TO THIS LIST, EVER.
  // ----------------------------------------------------------------
  // LINT.ThenChange(:HistoricallyAllowedConfigurations)

  // LINT.IfChange(HistoricallyAllowedConfigurations)
  const base::Feature* const kAllowedConfigurations[] = {
      &feature_engagement::kIPHBatterySaverModeFeature,
      &feature_engagement::kIPHCompanionSidePanelFeature,
      &feature_engagement::kIPHComposeMSBBSettingsFeature,
      &feature_engagement::kIPHDesktopSharedHighlightingFeature,
      &feature_engagement::kIPHDiscardRingFeature,
      &feature_engagement::kIPHDownloadEsbPromoFeature,
      &feature_engagement::kIPHExtensionsMenuFeature,
      &feature_engagement::kIPHExtensionsRequestAccessButtonFeature,
      &feature_engagement::kIPHGMCCastStartStopFeature,
      &feature_engagement::kIPHGMCLocalMediaCastingFeature,
      &feature_engagement::kIPHMemorySaverModeFeature,
      &feature_engagement::kIPHPasswordsManagementBubbleAfterSaveFeature,
      &feature_engagement::kIPHPasswordsManagementBubbleDuringSigninFeature,
      &feature_engagement::kIPHPasswordsWebAppProfileSwitchFeature,
      &feature_engagement::kIPHPasswordManagerShortcutFeature,
      &feature_engagement::kIPHPasswordSharingFeature,
      &feature_engagement::kIPHPowerBookmarksSidePanelFeature,
      &feature_engagement::kIPHReadingListInSidePanelFeature,
      &feature_engagement::kIPHSidePanelGenericPinnableFeature,
      &feature_engagement::kIPHProfileSwitchFeature,
      &feature_engagement::kIPHPriceTrackingInSidePanelFeature,
      &feature_engagement::kIPHBackNavigationMenuFeature,
      &feature_engagement::kIPHAutofillCreditCardBenefitFeature,
      &feature_engagement::kIPHAutofillExternalAccountProfileSuggestionFeature,
      &feature_engagement::kIPHAutofillVirtualCardCVCSuggestionFeature,
      &feature_engagement::kIPHAutofillVirtualCardSuggestionFeature,
  };
  // LINT.ThenChange(:HistoricallyAllowedConfigurationWarning)

  std::vector<std::string> invalid_configs;

  user_education::FeaturePromoRegistry registry;
  MaybeRegisterChromeFeaturePromos(registry);
  const auto& iph_specifications = registry.feature_data();
  for (const auto& [feature, spec] : iph_specifications) {
    const auto config = feature_engagement::GetClientSideFeatureConfig(feature);
    if (config && !std::ranges::contains(kAllowedConfigurations, feature)) {
      invalid_configs.emplace_back(feature->name);
    }
  }

  ASSERT_TRUE(invalid_configs.empty())
      << "Disallowed desktop Chrome entries in feature_configurations.cc:\n"
      << base::JoinString(invalid_configs, "\n")
      << "\nPlease note that configurations are automatically generated for"
         " Desktop IPH. In nearly all cases, this auto-configuration (plus"
         " additional configuration options in FeaturePromoSpecification)"
         " should be sufficient, and adding to feature_configurations.cc"
         " should be avoided.";
}

TEST(BrowserUserEducationServiceTest, CheckFeaturePromoMetadata) {
  // LINT.IfChange(NoMetadataAllowedWarning)
  // ----------------------------------------------------------------
  // These promos get a pass because they are old and never had metadata
  // associated with them. All new promos should have metadata.
  //
  // DO NOT ADD ENTRIES TO THIS LIST, EVER.
  // ----------------------------------------------------------------
  // LINT.ThenChange(:NoMetadataAllowedList)

  // LINT.IfChange(NoMetadataAllowedList)
  const base::Feature* const kExistingPromosWithoutMetadata[] = {
      &feature_engagement::kIPHComposeMSBBSettingsFeature,
      &feature_engagement::kIPHDesktopSharedHighlightingFeature,
      &feature_engagement::kIPHExplicitBrowserSigninPreferenceRememberedFeature,
      &feature_engagement::kIPHGMCCastStartStopFeature,
      &feature_engagement::kIPHGMCLocalMediaCastingFeature,
      &feature_engagement::kIPHTabAudioMutingFeature,
      &feature_engagement::kIPHPasswordsManagementBubbleDuringSigninFeature,
      &feature_engagement::kIPHPasswordsWebAppProfileSwitchFeature,
      &feature_engagement::kIPHPasswordManagerShortcutFeature,
      &feature_engagement::kIPHPasswordSharingFeature,
      &feature_engagement::kIPHReadingListDiscoveryFeature,
      &feature_engagement::kIPHReadingListEntryPointFeature,
      &feature_engagement::kIPHReadingListInSidePanelFeature,
      &feature_engagement::kIPHProfileSwitchFeature,
      &feature_engagement::kIPHBackNavigationMenuFeature};
  // LINT.ThenChange(:NoMetadataAllowedWarning)

  user_education::FeaturePromoRegistry registry;
  MaybeRegisterChromeFeaturePromos(registry);
  const auto& iph_specifications = registry.feature_data();
  std::ostringstream oss;
  bool failed = false;
  for (const auto& [feature, spec] : iph_specifications) {
    const auto errors = CheckMetadata(spec.metadata());
    if (!errors.empty() &&
        !std::ranges::contains(kExistingPromosWithoutMetadata, feature)) {
      failed = true;
      oss << "\n"
          << feature->name
          << " is missing metadata: " << base::JoinString(errors, ", ");
    }
  }
  EXPECT_FALSE(failed) << "Feature promos missing metadata:" << oss.str();
}

TEST(BrowserUserEducationServiceTest, CheckTutorialPromoMetadata) {
  user_education::TutorialRegistry registry;
  MaybeRegisterChromeTutorials(registry);
  const auto& tutorial_identifiers = registry.GetTutorialIdentifiers();
  std::ostringstream oss;
  bool failed = false;
  for (const auto& identifier : tutorial_identifiers) {
    const auto* tutorial = registry.GetTutorialDescription(identifier);
    const auto errors = CheckMetadata(tutorial->metadata);
    if (!errors.empty()) {
      failed = true;
      oss << "\n"
          << identifier
          << " is missing metadata: " << base::JoinString(errors, ", ");
    }
  }
  EXPECT_FALSE(failed) << "Tutorials missing metadata:" << oss.str();
}

TEST(BrowserUserEducationServiceTest, CheckNewBadgeMetadata) {
  user_education::NewBadgeRegistry registry;
  MaybeRegisterChromeNewBadges(registry);
  const auto& new_badge_specifications = registry.feature_data();
  std::ostringstream oss;
  bool failed = false;
  for (const auto& [feature, spec] : new_badge_specifications) {
    const auto errors = CheckMetadata(spec.metadata);
    if (!errors.empty()) {
      failed = true;
      oss << "\n"
          << feature->name
          << " is missing metadata: " << base::JoinString(errors, ", ");
    }
  }
  EXPECT_FALSE(failed) << "\"New\" Badges missing metadata:" << oss.str();
}

TEST(BrowserUserEducationServiceTest,
     ContextualTasksPinnablePromoExemptFromToolbarNotCollapsed) {
  user_education::FeaturePromoRegistry registry;
  MaybeRegisterChromeFeaturePromos(registry);

  const auto* const pinnable_spec = registry.GetParamsForFeature(
      feature_engagement::kIPHSidePanelContextualTasksPinnableFeature);
  ASSERT_NE(nullptr, pinnable_spec);
  EXPECT_TRUE(pinnable_spec->is_exempt_from(kToolbarNotCollapsedPrecondition));

  // Sibling Contextual Tasks promos that trigger when the side panel is closed
  // (when the toolbar button is unhighlighted and can overflow) must remain
  // subject to `kToolbarNotCollapsedPrecondition`.
  const auto* const ephemeral_spec = registry.GetParamsForFeature(
      feature_engagement::kIPHContextualTasksEphemeralToolbarButtonFeature);
  ASSERT_NE(nullptr, ephemeral_spec);
  EXPECT_FALSE(
      ephemeral_spec->is_exempt_from(kToolbarNotCollapsedPrecondition));

  const auto* const pinned_icon_spec = registry.GetParamsForFeature(
      feature_engagement::kIPHContextualTasksPinnedIconChangedFeature);
  ASSERT_NE(nullptr, pinned_icon_spec);
  EXPECT_FALSE(
      pinned_icon_spec->is_exempt_from(kToolbarNotCollapsedPrecondition));
}

TEST(BrowserUserEducationServiceTest,
     SaveVideoFrameTutorialSurvivesDialogCloseBeforeDownloadEnds) {
  base::test::SingleThreadTaskEnvironment task_environment;
  bool completed = false;
  bool aborted = false;

  user_education::TutorialRegistry tutorial_registry;
  MaybeRegisterChromeTutorials(tutorial_registry);

  user_education::HelpBubbleFactoryRegistry bubble_factory_registry;
  bubble_factory_registry
      .MaybeRegister<user_education::test::TestHelpBubbleFactory>();
  TestTutorialService tutorial_service(&tutorial_registry,
                                       &bubble_factory_registry);

  const ui::ElementContext context =
      ui::ElementContext::CreateFakeContextForTesting(1);
  ui::test::TestElement toolbar_button(kToolbarMediaButtonElementId, context);
  ui::test::TestElement save_button(
      MediaDialogView::kSaveVideoFrameButtonElementId, context);
  toolbar_button.Show();

  auto get_bubble = [&tutorial_service]() {
    return static_cast<user_education::test::TestHelpBubble*>(
        tutorial_service.currently_displayed_bubble_for_testing());
  };

  tutorial_service.StartTutorial(
      kSaveVideoFrameTutorialId, context,
      base::BindOnce([](bool* flag) { *flag = true; }, &completed),
      base::BindOnce([](bool* flag) { *flag = true; }, &aborted));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* bubble = get_bubble();
    return bubble && bubble->anchor_element() == &toolbar_button;
  }));

  // Showing the Save Video Frame button advances the tutorial to the save
  // button bubble.
  save_button.Show();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* bubble = get_bubble();
    return bubble && bubble->anchor_element() == &save_button;
  }));

  // Closing the GMC dialog before kDownloadEndedCustomEventId fires must not
  // abort the tutorial.
  save_button.Hide();
  EXPECT_EQ(nullptr, get_bubble());
  EXPECT_TRUE(tutorial_service.IsRunningTutorial(kSaveVideoFrameTutorialId));
  EXPECT_FALSE(aborted);

  // Completing the download advances to the final celebration bubble.
  toolbar_button.SendCustomEvent(kDownloadEndedCustomEventId);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* bubble = get_bubble();
    return bubble && bubble->anchor_element() == &toolbar_button;
  }));
  EXPECT_FALSE(aborted);

  get_bubble()->SimulateDismiss();
  EXPECT_TRUE(completed);
  EXPECT_FALSE(aborted);
}

TEST(BrowserUserEducationServiceTest,
     SaveVideoFramePromoDoesNotStealFocusOnShow) {
  user_education::FeaturePromoRegistry registry;
  MaybeRegisterChromeFeaturePromos(registry);

  const user_education::FeaturePromoSpecification* spec =
      registry.GetParamsForFeature(
          feature_engagement::kIPHGMCSaveVideoFrameFeature);
  ASSERT_NE(nullptr, spec);
  EXPECT_EQ(false, spec->focus_on_show_override());
}

namespace {

class TestBrowserElements : public BrowserElements {
 public:
  DECLARE_SAFE_CAST_TARGET()

  explicit TestBrowserElements(BrowserWindowInterface& browser)
      : BrowserElements(browser),
        context_(ui::ElementContext::CreateFakeContextForTesting(this)) {}
  ~TestBrowserElements() override = default;

  ui::ElementContext GetContext() override { return context_; }

 private:
  const ui::ElementContext context_;
};

DEFINE_SAFE_CAST_TARGET(TestBrowserElements)

class BrowserUserEducationContextUnitTest : public ChromeViewsTestBase {};

}  // namespace

TEST_F(BrowserUserEducationContextUnitTest, DecoupledFromBrowserView) {
  TestingProfile profile;
  ui::UnownedUserDataHost user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser;
  ON_CALL(mock_browser, GetProfile()).WillByDefault(testing::Return(&profile));
  ON_CALL(mock_browser, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(user_data_host));
  ON_CALL(mock_browser, GetWindow()).WillByDefault(testing::Return(nullptr));

  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  user_education::test::TestUserEducationStorageService storage_service;

  auto context = base::MakeRefCounted<BrowserUserEducationContext>(
      mock_browser, *widget, storage_service);
  EXPECT_TRUE(context->IsValid());
  EXPECT_EQ(&mock_browser, context->GetBrowser());
  EXPECT_EQ(views::ElementTrackerViews::GetContextForWidget(widget.get()),
            context->GetElementContext());

  TestBrowserElements browser_elements(mock_browser);
  EXPECT_EQ(browser_elements.GetContext(), context->GetElementContext());

  user_education::UnownedTypedDataCollection data;
  EXPECT_EQ(user_education::FeaturePromoResult::Success(),
            context->GetSharedPrecondition(kOmniboxNotOpenPrecondition)
                ->CheckPrecondition(data));

  auto toolbar_precondition =
      context->GetSharedPrecondition(kToolbarNotCollapsedPrecondition);
  EXPECT_EQ(user_education::FeaturePromoResult::Success(),
            toolbar_precondition->CheckPrecondition(data));
  {
    ui::test::TestElement overflow_button(kToolbarOverflowButtonElementId,
                                          browser_elements.GetContext());
    overflow_button.Show();
    EXPECT_EQ(user_education::FeaturePromoResult::kWindowTooSmall,
              toolbar_precondition->CheckPrecondition(data));
  }

  toolbar_precondition.reset();
  context.reset();
  widget.reset();
}

TEST(BrowserUserEducationServiceTest,
     AnchorFiltersHandleNonViewsElementsSafely) {
  user_education::FeaturePromoRegistry registry;
  MaybeRegisterChromeFeaturePromos(registry);

  const ui::ElementContext test_context =
      ui::ElementContext::CreateFakeContextForTesting(&registry);

  {
    const auto* spec = registry.GetParamsForFeature(
        feature_engagement::kIPHDiscardRingFeature);
    ASSERT_TRUE(spec);
    ui::test::TestElement tab_icon(kTabIconElementId, test_context, "invalid");
    tab_icon.Show();
    EXPECT_EQ(nullptr, spec->GetAnchorElement(test_context, {}, std::nullopt));
  }

  {
    const auto* spec = registry.GetParamsForFeature(
        feature_engagement::kIPHSendTabToSelfTutorialFeature);
    ASSERT_TRUE(spec);
    ui::test::TestElement tab(kTabElementId, test_context, "invalid");
    tab.Show();
    EXPECT_EQ(nullptr, spec->GetAnchorElement(test_context, {}, std::nullopt));
  }

  {
    const auto* spec = registry.GetParamsForFeature(
        feature_engagement::kIPHPdfSearchifyFeature);
    ASSERT_TRUE(spec);
    ui::test::TestElement dialog_anchor(kBrowserDialogAnchorElementId,
                                        test_context);
    dialog_anchor.Show();
    EXPECT_EQ(nullptr, spec->GetAnchorElement(test_context, {}, std::nullopt));
  }
}

namespace {

class BrowserUserEducationServiceNonViewsTest
    : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    SendTabToSelfSyncServiceFactory::GetInstance()->SetTestingFactory(
        profile(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<
                  send_tab_to_self::StubSendTabToSelfSyncService>();
            }));

    test_tab_strip_model_delegate_.SetBrowserWindowInterface(&mock_browser_);
    tab_strip_model_ = std::make_unique<TabStripModel>(
        &test_tab_strip_model_delegate_, profile());

    ON_CALL(mock_browser_, GetTabStripModel())
        .WillByDefault(testing::Return(tab_strip_model_.get()));
    ON_CALL(mock_browser_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(user_data_host_));
    ON_CALL(mock_browser_, GetProfile())
        .WillByDefault(testing::Return(profile()));
    ON_CALL(mock_browser_, GetWindow()).WillByDefault(testing::Return(nullptr));
    ON_CALL(mock_browser_, GetType()).WillByDefault([this]() {
      return browser_type_;
    });
    ON_CALL(mock_browser_, GetActiveTabInterface()).WillByDefault([this]() {
      return tab_strip_model_->GetActiveTab();
    });

    browser_elements_.emplace(mock_browser_);
    static_cast<BrowserCollectionObserver*>(
        GlobalBrowserCollection::GetInstance()->GetPlatformDelegate())
        ->OnBrowserCreated(&mock_browser_);
  }

  void TearDown() override {
    static_cast<BrowserCollectionObserver*>(
        GlobalBrowserCollection::GetInstance()->GetPlatformDelegate())
        ->OnBrowserClosed(&mock_browser_);
    browser_elements_.reset();
    DeleteContents();
    tab_strip_model_.reset();
    test_tab_strip_model_delegate_.SetBrowserWindowInterface(nullptr);
    ChromeRenderViewHostTestHarness::TearDown();
  }

  tabs::TabInterface* AddTab(const GURL& url, bool foreground) {
    auto contents =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
    content::WebContents* raw_contents = contents.get();
    content::WebContentsTester::For(raw_contents)->NavigateAndCommit(url);
    tab_strip_model_->AppendWebContents(std::move(contents), foreground);
    return tab_strip_model_->GetTabForWebContents(raw_contents);
  }

  TabStripModel* tab_strip_model() { return tab_strip_model_.get(); }
  MockBrowserWindowInterface* mock_browser() { return &mock_browser_; }
  ui::ElementContext element_context() {
    return browser_elements_->GetContext();
  }
  void set_browser_type(BrowserWindowInterface::Type type) {
    browser_type_ = type;
  }

 private:
  BrowserWindowInterface::Type browser_type_ =
      BrowserWindowInterface::Type::TYPE_NORMAL;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_;
  TestTabStripModelDelegate test_tab_strip_model_delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  ui::UnownedUserDataHost user_data_host_;
  std::optional<TestBrowserElements> browser_elements_;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
};

}  // namespace

TEST_F(BrowserUserEducationServiceNonViewsTest,
       DiscardRingAnchorFilterResolvesNonViewsTabElement) {
  user_education::FeaturePromoRegistry registry;
  MaybeRegisterChromeFeaturePromos(registry);
  const auto* spec =
      registry.GetParamsForFeature(feature_engagement::kIPHDiscardRingFeature);
  ASSERT_TRUE(spec);

  tabs::TabInterface* const active_tab =
      AddTab(GURL("https://example.com/a"), /*foreground=*/true);
  tabs::TabInterface* const discarded_tab =
      AddTab(GURL("https://example.com/b"), /*foreground=*/false);
  ASSERT_TRUE(active_tab);
  ASSERT_TRUE(discarded_tab);

  TabUIHelper active_helper(*active_tab);
  TabUIHelper discarded_helper(*discarded_tab);

  discarded_tab->GetContents()->SetWasDiscarded(true);
  performance_manager::user_tuning::UserPerformanceTuningManager::
      PreDiscardResourceUsage::CreateForWebContents(
          discarded_tab->GetContents(), base::KiB(1024),
          ::mojom::LifecycleUnitDiscardReason::PROACTIVE);
  ASSERT_FALSE(active_helper.ShouldShowDiscardStatus());
  ASSERT_TRUE(discarded_helper.ShouldShowDiscardStatus());

  ui::test::TestElement active_icon(
      kTabIconElementId, element_context(),
      std::string(
          tabs_api::NodeId::FromTabHandle(active_tab->GetHandle()).Id()));
  ui::test::TestElement discarded_icon(
      kTabIconElementId, element_context(),
      std::string(
          tabs_api::NodeId::FromTabHandle(discarded_tab->GetHandle()).Id()));
  active_icon.Show();
  discarded_icon.Show();

  EXPECT_EQ(&discarded_icon,
            spec->GetAnchorElement(element_context(), {}, std::nullopt));
}

TEST_F(BrowserUserEducationServiceNonViewsTest,
       SendTabToSelfAnchorFilterResolvesNonViewsTabElement) {
  user_education::FeaturePromoRegistry registry;
  MaybeRegisterChromeFeaturePromos(registry);
  const auto* spec = registry.GetParamsForFeature(
      feature_engagement::kIPHSendTabToSelfTutorialFeature);
  ASSERT_TRUE(spec);

  static_cast<send_tab_to_self::StubSendTabToSelfSyncService*>(
      SendTabToSelfSyncServiceFactory::GetForProfile(profile()))
      ->SetEntryPointDisplayReason(
          send_tab_to_self::EntryPointDisplayReason::kOfferFeature);

  send_tab_to_self::SendTabToSelfIphController iph_controller(mock_browser());

  tabs::TabInterface* const inactive_tab =
      AddTab(GURL("https://example.com/a"), /*foreground=*/true);
  tabs::TabInterface* const active_tab =
      AddTab(GURL("https://example.com/b"), /*foreground=*/true);
  ASSERT_TRUE(inactive_tab);
  ASSERT_TRUE(active_tab);
  ASSERT_FALSE(inactive_tab->IsActivated());
  ASSERT_TRUE(active_tab->IsActivated());

  ui::test::TestElement inactive_element(
      kTabElementId, element_context(),
      std::string(
          tabs_api::NodeId::FromTabHandle(inactive_tab->GetHandle()).Id()));
  ui::test::TestElement active_element(
      kTabElementId, element_context(),
      std::string(
          tabs_api::NodeId::FromTabHandle(active_tab->GetHandle()).Id()));
  inactive_element.Show();
  active_element.Show();

  EXPECT_EQ(&active_element,
            spec->GetAnchorElement(element_context(), {}, std::nullopt));
  EXPECT_TRUE(iph_controller.IsPromoTab(active_tab->GetHandle()));
  EXPECT_FALSE(iph_controller.IsPromoTab(inactive_tab->GetHandle()));
}

TEST_F(BrowserUserEducationServiceNonViewsTest,
       NonViewsTabGroupsAndVerticalTabsCallbacks) {
  AddTab(GURL("https://example.com/a"), /*foreground=*/true);

  testing::NiceMock<tabs::test::MockVerticalTabStripStateController>
      vertical_tabs_controller(*mock_browser());
  bool vertical_tabs_enabled = false;
  ON_CALL(vertical_tabs_controller, ShouldDisplayVerticalTabs())
      .WillByDefault([&]() { return vertical_tabs_enabled; });

  ui::test::TestElement non_views_element(kBrowserViewElementId,
                                          element_context());
  non_views_element.Show();

  user_education::TutorialRegistry tutorial_registry;
  MaybeRegisterChromeTutorials(tutorial_registry);
  const auto* tutorial =
      tutorial_registry.GetTutorialDescription(kTabGroupTutorialId);
  ASSERT_TRUE(tutorial);
  ASSERT_FALSE(tutorial->steps.empty());
  ASSERT_FALSE(tutorial->steps[0].branches().empty());
  const auto& has_tab_groups_cb = tutorial->steps[0].branches()[0].first;
  ASSERT_FALSE(tutorial->steps[0].branches()[0].second.empty());
  ASSERT_FALSE(tutorial->steps[0].branches()[0].second[0].branches().empty());
  const auto& is_vertical_tabs_cb =
      tutorial->steps[0].branches()[0].second[0].branches()[0].first;

  EXPECT_FALSE(has_tab_groups_cb.Run(&non_views_element));
  tab_strip_model()->AddToNewGroup({0});
  EXPECT_TRUE(has_tab_groups_cb.Run(&non_views_element));

  user_education::FeaturePromoRegistry promo_registry;
  MaybeRegisterChromeFeaturePromos(promo_registry);
  const auto* focusing_spec = promo_registry.GetParamsForFeature(
      feature_engagement::kIPHTabGroupsFocusingFeature);
  ASSERT_TRUE(focusing_spec);

  EXPECT_FALSE(is_vertical_tabs_cb.Run(&non_views_element));
  EXPECT_EQ(user_education::HelpBubbleArrow::kTopCenter,
            focusing_spec->GetBubbleArrow(&non_views_element));

  vertical_tabs_enabled = true;
  EXPECT_TRUE(is_vertical_tabs_cb.Run(&non_views_element));
  EXPECT_EQ(user_education::HelpBubbleArrow::kLeftTop,
            focusing_spec->GetBubbleArrow(&non_views_element));

  set_browser_type(BrowserWindowInterface::Type::TYPE_POPUP);
  EXPECT_FALSE(is_vertical_tabs_cb.Run(&non_views_element));
  EXPECT_EQ(user_education::HelpBubbleArrow::kTopCenter,
            focusing_spec->GetBubbleArrow(&non_views_element));
}

TEST_F(BrowserUserEducationServiceNonViewsTest,
       DiscardRingAnchorFilterReturnsNullWhenPrefDisabled) {
  user_education::FeaturePromoRegistry registry;
  MaybeRegisterChromeFeaturePromos(registry);
  const auto* spec =
      registry.GetParamsForFeature(feature_engagement::kIPHDiscardRingFeature);
  ASSERT_TRUE(spec);

  tabs::TabInterface* const discarded_tab =
      AddTab(GURL("https://example.com/b"), /*foreground=*/false);
  ASSERT_TRUE(discarded_tab);
  TabUIHelper discarded_helper(*discarded_tab);
  discarded_tab->GetContents()->SetWasDiscarded(true);
  performance_manager::user_tuning::UserPerformanceTuningManager::
      PreDiscardResourceUsage::CreateForWebContents(
          discarded_tab->GetContents(), base::KiB(1024),
          ::mojom::LifecycleUnitDiscardReason::PROACTIVE);
  ASSERT_TRUE(discarded_helper.ShouldShowDiscardStatus());

  ui::test::TestElement discarded_icon(
      kTabIconElementId, element_context(),
      std::string(
          tabs_api::NodeId::FromTabHandle(discarded_tab->GetHandle()).Id()));
  discarded_icon.Show();

  PrefService* const local_state =
      TestingBrowserProcess::GetGlobal()->local_state();
  ASSERT_TRUE(local_state);
  const bool prev_enabled = local_state->GetBoolean(
      performance_manager::user_tuning::prefs::kDiscardRingTreatmentEnabled);
  local_state->SetBoolean(
      performance_manager::user_tuning::prefs::kDiscardRingTreatmentEnabled,
      false);
  EXPECT_EQ(nullptr,
            spec->GetAnchorElement(element_context(), {}, std::nullopt));
  local_state->SetBoolean(
      performance_manager::user_tuning::prefs::kDiscardRingTreatmentEnabled,
      prev_enabled);
}

TEST_F(BrowserUserEducationServiceNonViewsTest,
       GetTabHandleRejectsTabOwnedByDifferentBrowser) {
  user_education::FeaturePromoRegistry registry;
  MaybeRegisterChromeFeaturePromos(registry);
  const auto* spec =
      registry.GetParamsForFeature(feature_engagement::kIPHDiscardRingFeature);
  ASSERT_TRUE(spec);

  ui::UnownedUserDataHost other_user_data_host;
  TestTabStripModelDelegate other_delegate;
  auto other_model =
      std::make_unique<TabStripModel>(&other_delegate, profile());
  testing::NiceMock<MockBrowserWindowInterface> other_browser;
  other_delegate.SetBrowserWindowInterface(&other_browser);
  ON_CALL(other_browser, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(other_user_data_host));
  ON_CALL(other_browser, GetTabStripModel())
      .WillByDefault(testing::Return(other_model.get()));
  ON_CALL(other_browser, GetProfile())
      .WillByDefault(testing::Return(profile()));

  auto contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::WebContents* raw_contents = contents.get();
  content::WebContentsTester::For(raw_contents)
      ->NavigateAndCommit(GURL("https://example.com/other"));
  other_model->AppendWebContents(std::move(contents), /*foreground=*/false);
  tabs::TabInterface* const other_tab =
      other_model->GetTabForWebContents(raw_contents);
  ASSERT_TRUE(other_tab);

  {
    TabUIHelper other_helper(*other_tab);
    raw_contents->SetWasDiscarded(true);
    performance_manager::user_tuning::UserPerformanceTuningManager::
        PreDiscardResourceUsage::CreateForWebContents(
            raw_contents, base::KiB(1024),
            ::mojom::LifecycleUnitDiscardReason::PROACTIVE);
    ASSERT_TRUE(other_helper.ShouldShowDiscardStatus());

    ui::test::TestElement foreign_icon(
        kTabIconElementId, element_context(),
        std::string(
            tabs_api::NodeId::FromTabHandle(other_tab->GetHandle()).Id()));
    foreign_icon.Show();
    EXPECT_EQ(nullptr,
              spec->GetAnchorElement(element_context(), {}, std::nullopt));
  }

  other_model->CloseAllTabs();
  other_model.reset();
  other_delegate.SetBrowserWindowInterface(nullptr);
}

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
TEST_F(BrowserUserEducationServiceNonViewsTest,
       PdfSearchifyFallbackChecksActiveTabAndSplitPanes) {
  user_education::FeaturePromoRegistry registry;
  MaybeRegisterChromeFeaturePromos(registry);
  const auto* spec =
      registry.GetParamsForFeature(feature_engagement::kIPHPdfSearchifyFeature);
  ASSERT_TRUE(spec);

  tabs::TabInterface* const tab0 =
      AddTab(GURL("https://example.com/pdf"), /*foreground=*/true);
  AddTab(GURL("https://example.com/other"), /*foreground=*/false);
  ASSERT_TRUE(tab0);

  ui::test::TestElement dialog_anchor(kBrowserDialogAnchorElementId,
                                      element_context());
  dialog_anchor.Show();
  EXPECT_EQ(nullptr,
            spec->GetAnchorElement(element_context(), {}, std::nullopt));

  pdf::PDFDocumentHelper::CreateForCurrentDocument(
      tab0->GetContents()->GetPrimaryMainFrame(),
      std::make_unique<pdf::PDFDocumentHelperClient>());
  auto* const pdf_helper =
      pdf::PDFDocumentHelper::MaybeGetForWebContents(*tab0->GetContents());
  ASSERT_TRUE(pdf_helper);
  pdf_helper->OnSearchifyStarted();

  // Active tab is searchified.
  EXPECT_EQ(&dialog_anchor,
            spec->GetAnchorElement(element_context(), {}, std::nullopt));

  // Un-searchified tab is active alone -> returns null.
  tab_strip_model()->ActivateTabAt(1);
  EXPECT_EQ(nullptr,
            spec->GetAnchorElement(element_context(), {}, std::nullopt));

  // Split with the searchified tab -> returns anchor.
  tab_strip_model()->AddToNewSplit(
      {0},
      split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  EXPECT_EQ(&dialog_anchor,
            spec->GetAnchorElement(element_context(), {}, std::nullopt));
}
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

TEST_F(BrowserUserEducationServiceNonViewsTest,
       SplitViewTutorialNameElementsResolvesNonViewsTab) {
  SplitViewIphController iph_controller(mock_browser());
  AddTab(GURL("https://example.com/0"), /*foreground=*/true);
  tabs::TabInterface* const tab1 =
      AddTab(GURL("https://example.com/1"), /*foreground=*/false);
  ASSERT_TRUE(tab1);

  tab_strip_model()->ActivateTabAt(1);
  tab_strip_model()->ActivateTabAt(0);

  ui::test::TestElement tab1_element(
      kTabElementId, element_context(),
      std::string(tabs_api::NodeId::FromTabHandle(tab1->GetHandle()).Id()));
  ui::test::TestElement browser_element(kBrowserViewElementId,
                                        element_context());
  tab1_element.Show();
  browser_element.Show();

  user_education::TutorialRegistry tutorial_registry;
  MaybeRegisterChromeTutorials(tutorial_registry);
  const auto* tutorial =
      tutorial_registry.GetTutorialDescription(kSplitViewTutorialId);
  ASSERT_TRUE(tutorial);
  ASSERT_FALSE(tutorial->steps.empty());

  auto sequence = ui::InteractionSequence::Builder()
                      .SetContext(element_context())
                      .AddStep(ui::InteractionSequence::StepBuilder()
                                   .SetElementID(kBrowserViewElementId)
                                   .Build())
                      .Build();
  ASSERT_TRUE(tutorial->steps[0].name_elements_callback().Run(
      sequence.get(), &browser_element));
  EXPECT_EQ(&tab1_element, sequence->GetNamedElement("LastInactiveTab"));
}

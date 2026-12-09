// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/lens/lens_searchbox_controller.h"

#include <cstdint>
#include <optional>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/lens/lens_composebox_handler.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/webui/searchbox/lens_searchbox_handler.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_test_utils.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/omnibox/browser/actions/tab_switch_action.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/fake_autocomplete_controller.h"
#include "components/omnibox/browser/fake_autocomplete_provider.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/omnibox_proto/groups.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"
#include "url/gurl.h"

using ::testing::_;

namespace lens {

// Minimalist wrapper to override parent-dependent methods and isolate
// the specific lifecycle logic under investigation.
class TestLensSearchboxController : public LensSearchboxController {
 public:
  TestLensSearchboxController() : LensSearchboxController(nullptr) {}
  ~TestLensSearchboxController() override = default;

  metrics::OmniboxEventProto::PageClassification GetPageClassification()
      const override {
    // Bypasses navigating the uninitialized parent pointers to calculate
    // classification.
    return metrics::OmniboxEventProto::CONTEXTUAL_SEARCHBOX;
  }
};

class LensSearchboxControllerTest : public testing::Test {
 public:
  LensSearchboxControllerTest() = default;
  ~LensSearchboxControllerTest() override = default;

  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), content::SiteInstance::Create(profile_.get()));
    controller_ = std::make_unique<TestLensSearchboxController>();
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<TestLensSearchboxController> controller_;
};

TEST_F(LensSearchboxControllerTest, FlushesPendingTextQueryOnHandlerSet) {
  controller_->OnSessionStart(/*suppress_contextualization=*/false);

  // Setup data that should be pushed once bound.
  const std::string expected_text = "test search query";
  controller_->SetSearchboxInputText(expected_text);

  // Setup mock page to listen for instructions.
  testing::NiceMock<MockSearchboxPage> mock_page;
  EXPECT_CALL(mock_page, SetInputText(expected_text)).Times(1);

  // Create a real handler but point it to our mock page via mojo.
  auto handler = std::make_unique<LensSearchboxHandler>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      mock_page.BindAndGetRemote(), profile_.get(), web_contents_.get(),
      controller_.get());

  // Act: This injection should now properly route to OnPageBound and fire.
  controller_->SetSidePanelSearchboxHandler(std::move(handler));

  // Verify execution over async boundary.
  mock_page.FlushForTesting();
}

TEST_F(LensSearchboxControllerTest, FlushesPendingThumbnailOnHandlerSet) {
  controller_->OnSessionStart(/*suppress_contextualization=*/false);

  // Setup data that should be pushed once bound.
  const std::string expected_uri = "data:image/jpeg;base64,abc";
  controller_->SetSearchboxThumbnail(expected_uri);

  // Setup mock page to listen for instructions.
  testing::NiceMock<MockSearchboxPage> mock_page;
  EXPECT_CALL(mock_page, SetThumbnail(expected_uri, false)).Times(1);

  auto handler = std::make_unique<LensSearchboxHandler>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      mock_page.BindAndGetRemote(), profile_.get(), web_contents_.get(),
      controller_.get());

  // Act: Injection must trigger OnPageBound successfully.
  controller_->SetContextualSearchboxHandler(std::move(handler));

  mock_page.FlushForTesting();
}

namespace {

class LensComposeboxHandlerPublic : public LensComposeboxHandler {
 public:
  using LensComposeboxHandler::LensComposeboxHandler;
  using SearchboxHandler::autocomplete_controller;
  using SearchboxHandler::autocomplete_controller_observation_;
  using SearchboxHandler::omnibox_controller;
  using SearchboxHandler::SetAutocompleteControllerForTesting;
};

}  // namespace

TEST_F(LensSearchboxControllerTest,
       LensComposeboxHandlerRejectsPopupSelectionAndDoesNotDelete) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      omnibox::kWebUISearchboxWithoutModelController);

  TestingProfile::Builder profile_builder;
  profile_builder.AddTestingFactory(BookmarkModelFactory::GetInstance(),
                                    BookmarkModelFactory::GetDefaultFactory());
  profile_builder.AddTestingFactory(
      TemplateURLServiceFactory::GetInstance(),
      base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
  std::unique_ptr<TestingProfile> test_profile = profile_builder.Build();
  std::unique_ptr<content::WebContents> test_web_contents =
      content::WebContentsTester::CreateTestWebContents(
          test_profile.get(),
          content::SiteInstance::Create(test_profile.get()));

  auto make_match = [](FakeAutocompleteProvider* provider) {
    AutocompleteMatch match(provider, 1000, /*deletable=*/true,
                            omnibox::AutocompleteMatchType::kSearchHistory);
    match.destination_url = GURL("https://www.google.com/search?q=sample");
    match.contents = u"sample";
    match.fill_into_edit = u"sample";
    match.actions.push_back(
        base::MakeRefCounted<TabSwitchAction>(match.destination_url));
    return match;
  };

  auto run_and_verify_rejected = [&](base::OnceCallback<void(
                                         searchbox::mojom::PageHandler*,
                                         uint32_t)> call) {
    mojo::Remote<composebox::mojom::PageHandler> composebox_remote;
    mojo::Remote<searchbox::mojom::PageHandler> searchbox_remote;
    testing::NiceMock<MockSearchboxPage> mock_page;
    auto handler = std::make_unique<LensComposeboxHandlerPublic>(
        /*parent_controller=*/nullptr, test_profile.get(),
        test_web_contents.get(), composebox_remote.BindNewPipeAndPassReceiver(),
        searchbox_remote.BindNewPipeAndPassReceiver(),
        mock_page.BindAndGetRemote());

    auto provider = base::MakeRefCounted<FakeAutocompleteProvider>(
        AutocompleteProvider::Type::kSearch);
    AutocompleteMatch match = make_match(provider.get());
    ASSERT_TRUE(match.SupportsDeletion());
    provider->matches_.push_back(match);
    auto fake_controller =
        std::make_unique<FakeAutocompleteController>(&task_environment_);
    fake_controller->providers_.push_back(provider);
    fake_controller->internal_result_.AppendMatches({match});
    fake_controller->published_result_.AppendMatches({match});
    const uint32_t seq_id = fake_controller->result().sequence_id();
    handler->autocomplete_controller_observation_.Reset();
    handler->SetAutocompleteControllerForTesting(std::move(fake_controller));

    mojo::test::BadMessageObserver bad_message_observer;
    std::move(call).Run(searchbox_remote.get(), seq_id);
    EXPECT_FALSE(bad_message_observer.WaitForBadMessage().empty());
    EXPECT_EQ(provider->matches_.size(), 1u);
    EXPECT_EQ(handler->omnibox_controller()->edit_model()->GetPopupSelection(),
              OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch));
  };

  run_and_verify_rejected(base::BindOnce(
      [](searchbox::mojom::PageHandler* handler, uint32_t) {
        handler->SetPopupSelection(searchbox::mojom::OmniboxPopupSelection::New(
            0, searchbox::mojom::SelectionLineState::
                   kFocusedButtonRemoveSuggestion,
            0));
      }));
  run_and_verify_rejected(base::BindOnce(
      [](searchbox::mojom::PageHandler* handler, uint32_t seq_id) {
        handler->OpenPopupSelection(
            seq_id,
            searchbox::mojom::OmniboxPopupSelection::New(
                0, searchbox::mojom::SelectionLineState::
                       kFocusedButtonRemoveSuggestion,
                0),
            searchbox::mojom::ActionModifiers::New());
      }));
  run_and_verify_rejected(base::BindOnce(
      [](searchbox::mojom::PageHandler* handler, uint32_t seq_id) {
        handler->OpenPopupSelectionWithDisposition(
            seq_id,
            searchbox::mojom::OmniboxPopupSelection::New(
                0, searchbox::mojom::SelectionLineState::kFocusedButtonAction,
                0),
            ui::mojom::WindowOpenDisposition::kCurrentTab);
      }));
}

}  // namespace lens

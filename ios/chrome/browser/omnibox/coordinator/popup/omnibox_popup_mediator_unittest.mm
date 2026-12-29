// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/coordinator/popup/omnibox_popup_mediator.h"

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#import <memory>
#import <optional>
#import <string>
#import <utility>
#import <vector>

#import "base/memory/scoped_refptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/task_environment.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/image_fetcher/core/image_data_fetcher.h"
#import "components/omnibox/browser/actions/omnibox_action_in_suggest.h"
#import "components/omnibox/browser/actions/omnibox_pedal_concepts.h"
#import "components/omnibox/browser/autocomplete_controller.h"
#import "components/omnibox/browser/autocomplete_match.h"
#import "components/omnibox/browser/autocomplete_match_test_util.h"
#import "components/omnibox/browser/autocomplete_result.h"
#import "components/omnibox/browser/fake_autocomplete_provider_client.h"
#import "components/omnibox/browser/mock_autocomplete_provider_client.h"
#import "components/omnibox/common/omnibox_features.h"
#import "components/password_manager/core/browser/manage_passwords_referrer.h"
#import "components/search_engines/search_engines_test_environment.h"
#import "components/search_engines/template_url_service.h"
#import "components/search_engines/template_url_service_client.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/omnibox/coordinator/popup/omnibox_popup_mediator+Testing.h"
#import "ios/chrome/browser/omnibox/model/omnibox_image_fetcher.h"
#import "ios/chrome/browser/omnibox/model/suggestions/autocomplete_match_formatter.h"
#import "ios/chrome/browser/omnibox/model/suggestions/autocomplete_result_wrapper.h"
#import "ios/chrome/browser/omnibox/model/suggestions/autocomplete_suggestion.h"
#import "ios/chrome/browser/omnibox/model/suggestions/autocomplete_suggestion_group_impl.h"
#import "ios/chrome/browser/omnibox/model/suggestions/omnibox_pedal.h"
#import "ios/chrome/browser/omnibox/model/suggestions/omnibox_pedal_swift.h"
#import "ios/chrome/browser/omnibox/model/suggestions/suggest_action.h"
#import "ios/chrome/browser/omnibox/ui/popup/carousel/carousel_item.h"
#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_consumer.h"
#import "ios/chrome/browser/omnibox/ui/popup/row/favicon_retriever.h"
#import "ios/chrome/browser/omnibox/ui/popup/row/image_retriever.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

// Returns an autocomplete suggestion with a reviews action attached to it.
id<AutocompleteSuggestion> SuggestionWithReviewsAction() {
  AutocompleteMatch actionMatch = CreateActionInSuggestMatch(
      u"Action",
      {omnibox::SuggestTemplateInfo_TemplateAction_ActionType_REVIEWS});

  AutocompleteMatchFormatter* suggestion =
      [[AutocompleteMatchFormatter alloc] initWithMatch:actionMatch];

  NSMutableArray* actions = [[NSMutableArray alloc] init];

  for (auto& action : actionMatch.actions) {
    SuggestAction* suggestAction =
        [SuggestAction actionWithOmniboxAction:action.get()];
    [actions addObject:suggestAction];
  }

  suggestion.actionsInSuggest = actions;

  return suggestion;
}

// Returns a suggest action of type `action_type` opening `action_uri`.
SuggestAction* SuggestActionWithTypeAndURI(
    omnibox::SuggestTemplateInfo::TemplateAction::ActionType action_type,
    const std::string& action_uri) {
  omnibox::SuggestTemplateInfo::TemplateAction template_action;
  template_action.set_action_type(action_type);
  template_action.set_action_uri(action_uri);
  scoped_refptr<OmniboxActionInSuggest> action =
      base::MakeRefCounted<OmniboxActionInSuggest>(std::move(template_action),
                                                   std::nullopt);
  return [SuggestAction actionWithOmniboxActionInSuggest:action.get()];
}

id<OmniboxPedal> OmniboxPedal(OmniboxPedalId pedalId) {
  return [[OmniboxPedalData alloc] initWithTitle:@""
                                        subtitle:@""
                               accessibilityHint:@""
                                           image:[[UIImage alloc] init]
                                  imageTintColor:nil
                                 backgroundColor:nil
                                imageBorderColor:nil
                                            type:static_cast<int>(pedalId)
                                          action:^{
                                          }];
}

// Finds the copy accessibility action for a carousel item matching `url`.
UIAccessibilityCustomAction* FindCopyCarouselAction(
    OmniboxPopupMediator* mediator,
    const GURL& url) {
  CarouselItem* item = [[CarouselItem alloc] init];
  item.URL = [[CrURL alloc] initWithGURL:url];
  NSArray<UIAccessibilityCustomAction*>* actions =
      [mediator accessibilityActionsForCarouselItem:item
                                           fromView:[[UIView alloc] init]];
  NSString* copy_name = l10n_util::GetNSString(IDS_IOS_COPY_LINK_ACTION_TITLE);
  for (UIAccessibilityCustomAction* action in actions) {
    if ([action.name isEqualToString:copy_name]) {
      return action;
    }
  }
  return nil;
}

// Mock of ImageDataFetcher class.
class MockImageDataFetcher : public image_fetcher::ImageDataFetcher {
 public:
  MockImageDataFetcher() : image_fetcher::ImageDataFetcher(nullptr) {}
};

class OmniboxPopupMediatorTest : public PlatformTest {
 public:
  OmniboxPopupMediatorTest() {}

 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    std::unique_ptr<image_fetcher::ImageDataFetcher> mock_image_data_fetcher =
        std::make_unique<MockImageDataFetcher>();

    mockResultConsumer_ = OCMProtocolMock(@protocol(OmniboxPopupConsumer));

    omnibox_image_fetcher_ = [[OmniboxImageFetcher alloc]
        initWithFaviconLoader:nil
                 imageFetcher:std::move(mock_image_data_fetcher)];

    mediator_ =
        [[OmniboxPopupMediator alloc] initWithTracker:&mock_tracker_
                                  omniboxImageFetcher:omnibox_image_fetcher_
                                    pasteboardService:&pasteboard_service_];
    mediator_.consumer = mockResultConsumer_;
  }

  void TearDown() override {
    [mediator_ disconnect];
    PlatformTest::TearDown();
  }

  // Sets a strict mock scene handler on the mediator, expecting `url` to be
  // opened in a new tab, in incognito or not depending on `in_incognito`.
  void ExpectURLOpenedInNewTab(const GURL& url, BOOL in_incognito) {
    mock_scene_handler_ = OCMStrictProtocolMock(@protocol(SceneCommands));
    mediator_.sceneHandler = mock_scene_handler_;
    GURL expected_url = url;
    OCMExpect([mock_scene_handler_
        openURLInNewTab:[OCMArg
                            checkWithBlock:^BOOL(OpenNewTabCommand* command) {
                              return command.URL == expected_url &&
                                     command.inIncognito == in_incognito;
                            }]]);
  }

  // Message loop for the main test thread.
  base::test::TaskEnvironment environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  search_engines::SearchEnginesTestEnvironment search_engines_test_environment_;
  feature_engagement::test::MockTracker mock_tracker_;
  FakePasteboard fake_pasteboard_;
  PasteboardService pasteboard_service_ = fake_pasteboard_.CreateService();
  OmniboxPopupMediator* mediator_;
  OmniboxImageFetcher* omnibox_image_fetcher_;
  id mockResultConsumer_;
  id mock_scene_handler_;
};

// Tests the mediator initalisation.
TEST_F(OmniboxPopupMediatorTest, Init) {
  EXPECT_TRUE(mediator_);
}

// Tests that the right "PasswordManager.ManagePasswordsReferrer" metric is
// recorded when tapping the Manage Passwords suggestion.
TEST_F(OmniboxPopupMediatorTest, SelectManagePasswordSuggestionMetricLogged) {
  id<OmniboxPedal> pedal = OmniboxPedal(OmniboxPedalId::MANAGE_PASSWORDS);
  id mockSuggestionWithPedal =
      [OCMockObject mockForProtocol:@protocol(AutocompleteSuggestion)];
  [[[mockSuggestionWithPedal stub] andReturn:pedal] pedal];
  [[[mockSuggestionWithPedal stub] andReturn:nil] actionsInSuggest];

  base::HistogramTester histogram_tester;

  // Verify that bucker count is zero.
  histogram_tester.ExpectBucketCount(
      "PasswordManager.ManagePasswordsReferrer",
      password_manager::ManagePasswordsReferrer::kOmniboxPedalSuggestion, 0);

  [mediator_ selectSuggestion:mockSuggestionWithPedal inRow:0];

  // Bucket count should now be one.
  histogram_tester.ExpectBucketCount(
      "PasswordManager.ManagePasswordsReferrer",
      password_manager::ManagePasswordsReferrer::kOmniboxPedalSuggestion, 1);
}

// Tests action in suggestion shown logged when selecting a non-action
// suggestion.
TEST_F(OmniboxPopupMediatorTest, ActionInSuggestMetricLogged) {
  id<AutocompleteSuggestion> match1 = SuggestionWithReviewsAction();
  id<AutocompleteSuggestion> match2 = [[AutocompleteMatchFormatter alloc]
      initWithMatch:CreateSearchMatch(u"search 1")];

  NSArray<id<AutocompleteSuggestion>>* mockedSuggestions =
      [[NSArray alloc] initWithObjects:match1, match2, nil];

  id<AutocompleteSuggestionGroup> group = [AutocompleteSuggestionGroupImpl
      groupWithTitle:@""
         suggestions:mockedSuggestions
                type:SuggestionGroupType::kUnspecifiedSuggestionGroup];

  NSArray<id<AutocompleteSuggestionGroup>>* groups =
      [[NSArray alloc] initWithObjects:group, nil];

  [mediator_ omniboxAutocompleteController:nil
                didUpdateSuggestionsGroups:groups];

  id<AutocompleteSuggestion> actionSuggestion =
      mediator_.suggestionGroups[0].suggestions[0];
  EXPECT_EQ(actionSuggestion.actionsInSuggest.count, 1u);

  id<AutocompleteSuggestion> nonActionSuggestion =
      mediator_.suggestionGroups[0].suggestions[1];
  EXPECT_EQ(nonActionSuggestion.actionsInSuggest.count, 0u);

  // Review type from ActionInSuggestType enum.
  const int kActionTypeReview = 4;

  base::HistogramTester histogram_tester;

  histogram_tester.ExpectBucketCount("Omnibox.ActionInSuggest.Shown",
                                     kActionTypeReview, 0);

  // Select an action suggestion.
  [mediator_ selectSuggestion:actionSuggestion inRow:0];

  // Expect Shown not logged when selecting an action.
  histogram_tester.ExpectBucketCount("Omnibox.ActionInSuggest.Shown",
                                     kActionTypeReview, 0);

  // Select another suggestion.
  [mediator_ selectSuggestion:nonActionSuggestion inRow:1];

  // Expect Shown logged.
  histogram_tester.ExpectBucketCount("Omnibox.ActionInSuggest.Shown",
                                     kActionTypeReview, 1);
}

// Tests pedals shown logged.
TEST_F(OmniboxPopupMediatorTest, PedalMetricLogged) {
  id<OmniboxPedal> pedal = OmniboxPedal(OmniboxPedalId::CLEAR_BROWSING_DATA);
  id match1 = [OCMockObject mockForProtocol:@protocol(AutocompleteSuggestion)];
  [[[match1 stub] andReturn:pedal] pedal];
  [[[match1 stub] andReturn:nil] actionsInSuggest];

  id<AutocompleteSuggestion> match2 = [[AutocompleteMatchFormatter alloc]
      initWithMatch:CreateSearchMatch(u"search 1")];

  id<AutocompleteSuggestionGroup> pedalgroup = [AutocompleteSuggestionGroupImpl
      groupWithTitle:@""
         suggestions:[[NSArray alloc] initWithObjects:match1, nil]
                type:SuggestionGroupType::kPedalSuggestionGroup];

  id<AutocompleteSuggestionGroup> nonPedalgroup =
      [AutocompleteSuggestionGroupImpl
          groupWithTitle:@""
             suggestions:[[NSArray alloc] initWithObjects:match2, nil]
                    type:SuggestionGroupType::kUnspecifiedSuggestionGroup];

  NSArray<id<AutocompleteSuggestionGroup>>* groups =
      [[NSArray alloc] initWithObjects:pedalgroup, nonPedalgroup, nil];

  [mediator_ omniboxAutocompleteController:nil
                didUpdateSuggestionsGroups:groups];

  base::HistogramTester histogram_tester;

  // Select a suggestion.
  [mediator_ selectSuggestion:match2 inRow:1];

  histogram_tester.ExpectUniqueSample("Omnibox.PedalShown", 1, 1);
}

// Tests that selecting a reviews action opens its URL in a regular tab when
// the mediator is not in incognito.
TEST_F(OmniboxPopupMediatorTest, ReviewsActionOpensRegularTab) {
  const GURL url("https://example.com/reviews");
  SuggestAction* action = SuggestActionWithTypeAndURI(
      omnibox::SuggestTemplateInfo_TemplateAction_ActionType_REVIEWS,
      url.spec());
  mediator_.incognito = NO;

  ExpectURLOpenedInNewTab(url, NO);
  [mediator_ selectSuggestionAction:action suggestion:nil inRow:0];
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
}

// Tests that selecting a reviews action opens its URL in an incognito tab when
// the mediator is in incognito.
TEST_F(OmniboxPopupMediatorTest, ReviewsActionOpensIncognitoTabInIncognito) {
  const GURL url("https://example.com/reviews");
  SuggestAction* action = SuggestActionWithTypeAndURI(
      omnibox::SuggestTemplateInfo_TemplateAction_ActionType_REVIEWS,
      url.spec());
  mediator_.incognito = YES;

  ExpectURLOpenedInNewTab(url, YES);
  [mediator_ selectSuggestionAction:action suggestion:nil inRow:0];
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
}

// Tests that selecting a directions action in incognito opens its URL in an
// incognito tab.
TEST_F(OmniboxPopupMediatorTest, DirectionsActionOpensIncognitoTabInIncognito) {
  const GURL url("https://example.com/directions");
  SuggestAction* action = SuggestActionWithTypeAndURI(
      omnibox::SuggestTemplateInfo_TemplateAction_ActionType_DIRECTIONS,
      url.spec());
  mediator_.incognito = YES;

  ExpectURLOpenedInNewTab(url, YES);
  [mediator_ selectSuggestionAction:action suggestion:nil inRow:0];
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
}

// Test that the "Open in New Window" accessibility custom action for a carousel
// item is included only when `sceneState.multipleScenesAvailable` is YES.
TEST_F(OmniboxPopupMediatorTest,
       CarouselAccessibilityActionsMultipleScenesAvailable) {
  SceneState* scene_state = [[SceneState alloc] init];
  mediator_.sceneState = scene_state;

  CarouselItem* item = [[CarouselItem alloc] init];
  item.URL = [[CrURL alloc] initWithGURL:GURL("https://example.com")];
  UIView* view = [[UIView alloc] init];
  NSString* open_in_new_window_name =
      l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_OPENINNEWWINDOW);

  scene_state.multipleScenesAvailable = NO;
  NSArray<UIAccessibilityCustomAction*>* actions_unavailable =
      [mediator_ accessibilityActionsForCarouselItem:item fromView:view];
  BOOL found_when_unavailable = NO;
  for (UIAccessibilityCustomAction* action in actions_unavailable) {
    if ([action.name isEqualToString:open_in_new_window_name]) {
      found_when_unavailable = YES;
    }
  }
  EXPECT_FALSE(found_when_unavailable);

  scene_state.multipleScenesAvailable = YES;
  NSArray<UIAccessibilityCustomAction*>* actions_available =
      [mediator_ accessibilityActionsForCarouselItem:item fromView:view];
  BOOL found_when_available = NO;
  for (UIAccessibilityCustomAction* action in actions_available) {
    if ([action.name isEqualToString:open_in_new_window_name]) {
      found_when_available = YES;
    }
  }
  EXPECT_TRUE(found_when_available);
}

// Tests that the carousel item copy accessibility action writes the item URL.
TEST_F(OmniboxPopupMediatorTest, CarouselCopyAccessibilityActionCopiesURL) {
  UIAccessibilityCustomAction* copy_action =
      FindCopyCarouselAction(mediator_, GURL("https://example.com/"));
  ASSERT_TRUE(copy_action);
  UIAccessibilityCustomActionHandler copy_handler = copy_action.actionHandler;
  ASSERT_TRUE(copy_handler);

  EXPECT_TRUE(copy_handler(copy_action));
  EXPECT_EQ(GURL("https://example.com/"), fake_pasteboard_.StoredURL());
}

// Tests that the carousel item copy accessibility action returns NO and does
// not write after `-disconnect`.
TEST_F(OmniboxPopupMediatorTest,
       CarouselCopyAccessibilityActionReturnsNOAfterDisconnect) {
  UIAccessibilityCustomAction* copy_action =
      FindCopyCarouselAction(mediator_, GURL("https://example.com/"));
  ASSERT_TRUE(copy_action);
  UIAccessibilityCustomActionHandler copy_handler = copy_action.actionHandler;
  ASSERT_TRUE(copy_handler);

  [mediator_ disconnect];
  EXPECT_FALSE(copy_handler(copy_action));
  EXPECT_EQ(0u, fake_pasteboard_.write_count());
}

// Tests that the context menu configuration for a carousel item does not retain
// the mediator or the carousel item.
TEST_F(OmniboxPopupMediatorTest,
       ContextMenuConfigurationDoesNotRetainMediatorOrItem) {
  __weak OmniboxPopupMediator* weak_mediator = nil;
  __weak CarouselItem* weak_item = nil;
  NS_VALID_UNTIL_END_OF_SCOPE UIContextMenuConfiguration* configuration = nil;
  @autoreleasepool {
    OmniboxPopupMediator* mediator =
        [[OmniboxPopupMediator alloc] initWithTracker:&mock_tracker_
                                  omniboxImageFetcher:omnibox_image_fetcher_
                                    pasteboardService:&pasteboard_service_];
    CarouselItem* item = [[CarouselItem alloc] init];
    item.URL = [[CrURL alloc] initWithGURL:GURL("https://example.com/")];
    item.title = @"Example";
    weak_mediator = mediator;
    weak_item = item;

    configuration = [mediator
        contextMenuConfigurationForCarouselItem:item
                                       fromView:[[UIView alloc] init]];
    [mediator disconnect];
  }
  ASSERT_TRUE(configuration);
  EXPECT_FALSE(weak_mediator);
  EXPECT_FALSE(weak_item);
}

}  // namespace

// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/location_bar/ui_bundled/location_bar_mediator.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <memory>
#import <optional>
#import <utility>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/scoped_feature_list.h"
#import "components/omnibox/common/omnibox_features.h"
#import "components/search_engines/template_url.h"
#import "components/search_engines/template_url_data.h"
#import "components/search_engines/template_url_service.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/favicon/model/mock_favicon_loader.h"
#import "ios/chrome/browser/location_bar/ui_bundled/location_bar_consumer.h"
#import "ios/chrome/browser/omnibox/model/placeholder_service/placeholder_service.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_write_options.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

// The name of the default search provider established in SetUp.
const char16_t kTestProviderName[] = u"TestProvider";

}  // namespace

class LocationBarMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();

    template_url_service_ =
        ios::TemplateURLServiceFactory::GetForProfile(profile_.get());

    // Initialize with a default search engine.
    AddAndSetDefaultSearchProvider(kTestProviderName);

    mock_favicon_loader_ =
        std::make_unique<testing::NiceMock<MockFaviconLoader>>();

    placeholder_service_ = std::make_unique<PlaceholderService>(
        mock_favicon_loader_.get(), template_url_service_);

    pasteboard_service_.emplace(
        /*is_off_the_record=*/false,
        base::BindRepeating(&LocationBarMediatorTest::RecordPasteboardWrite,
                            weak_factory_.GetWeakPtr()));

    mediator_ = [[LocationBarMediator alloc]
        initWithURLLoadingBrowsingAgent:nil
                  aimEligibilityService:nullptr
                      pasteboardService:&*pasteboard_service_
                            isIncognito:NO];
    mediator_.templateURLService = template_url_service_;
    mediator_.placeholderService = placeholder_service_.get();
  }

  void TearDown() override {
    [mediator_ disconnect];
    placeholder_service_->Shutdown();
    PlatformTest::TearDown();
  }

  // Helper to create, register, and select a default search provider.
  void AddAndSetDefaultSearchProvider(const std::u16string& name) {
    TemplateURLData data;
    data.SetShortName(name);
    data.SetURL("https://www.test.com/?q={searchTerms}");

    TemplateURL* template_url =
        template_url_service_->Add(std::make_unique<TemplateURL>(data));
    template_url_service_->SetUserSelectedDefaultSearchProvider(template_url);
  }

  // Inserts an active `FakeWebState` displaying `url` into a test browser and
  // attaches its `WebStateList` to `mediator_`.
  void AttachActiveWebStateWithURL(const GURL& url) {
    browser_.emplace(profile_.get());
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetCurrentURL(url);
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::AtIndex(0).Activate());
    mediator_.webStateList = browser_->GetWebStateList();
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::optional<TestBrowser> browser_;
  raw_ptr<TemplateURLService> template_url_service_;
  std::unique_ptr<testing::NiceMock<MockFaviconLoader>> mock_favicon_loader_;
  std::unique_ptr<PlaceholderService> placeholder_service_;
  NSArray<NSDictionary<NSString*, id>*>* recorded_pasteboard_items_;
  std::optional<PasteboardService> pasteboard_service_;
  LocationBarMediator* mediator_;

 private:
  // Records written pasteboard `items` and runs `completion`.
  void RecordPasteboardWrite(NSArray<NSDictionary<NSString*, id>*>* items,
                             PasteboardWriteOptions options,
                             base::OnceClosure completion) {
    recorded_pasteboard_items_ = [items copy];
    std::move(completion).Run();
  }

  base::WeakPtrFactory<LocationBarMediatorTest> weak_factory_{this};
};

// Tests that the consumer is updated with the placeholder text immediately
// upon being set.
TEST_F(LocationBarMediatorTest, SetConsumerUpdatesPlaceholderTextImmediately) {
  id mock_consumer = OCMProtocolMock(@protocol(LocationBarConsumer));

  NSString* expectedPlaceholder = l10n_util::GetNSStringF(
      IDS_OMNIBOX_EMPTY_HINT_WITH_DSE_NAME, kTestProviderName);
  OCMExpect([mock_consumer setPlaceholderText:expectedPlaceholder]);

  [mediator_ setConsumer:mock_consumer];

  EXPECT_OCMOCK_VERIFY(mock_consumer);
}

// Tests that the consumer is updated with the placeholder icon immediately
// upon being set.
TEST_F(LocationBarMediatorTest, SetConsumerUpdatesPlaceholderIconImmediately) {
  id mock_consumer = OCMProtocolMock(@protocol(LocationBarConsumer));

  OCMExpect(
      [mock_consumer setPlaceholderDefaultSearchEngineIcon:[OCMArg isNotNil]]);

  [mediator_ setConsumer:mock_consumer];

  EXPECT_OCMOCK_VERIFY(mock_consumer);
}

// Tests that the consumer is updated with the placeholder text when the
// placeholder service is set AFTER the consumer.
TEST_F(LocationBarMediatorTest, SetPlaceholderServiceUpdatesConsumer) {
  // Re-create mediator without placeholder service set initially
  [mediator_ disconnect];
  mediator_ = [[LocationBarMediator alloc]
      initWithURLLoadingBrowsingAgent:nil
                aimEligibilityService:nullptr
                    pasteboardService:&*pasteboard_service_
                          isIncognito:NO];
  mediator_.templateURLService = template_url_service_;

  id mock_consumer = OCMProtocolMock(@protocol(LocationBarConsumer));

  // Setting consumer when service is nil should set empty placeholder
  OCMExpect([mock_consumer setPlaceholderText:@""]);
  [mediator_ setConsumer:mock_consumer];
  EXPECT_OCMOCK_VERIFY(mock_consumer);

  // Setting placeholder service should now update the consumer with correct
  // text and icon
  NSString* expectedPlaceholder = l10n_util::GetNSStringF(
      IDS_OMNIBOX_EMPTY_HINT_WITH_DSE_NAME, kTestProviderName);
  OCMExpect([mock_consumer setPlaceholderText:expectedPlaceholder]);
  OCMExpect(
      [mock_consumer setPlaceholderDefaultSearchEngineIcon:[OCMArg isNotNil]]);

  mediator_.placeholderService = placeholder_service_.get();
  EXPECT_OCMOCK_VERIFY(mock_consumer);
}

// Tests that `locationUpdated` skips updating the consumer when the mediator is
// inactive and `kLocationBarPerformanceImprovements` is enabled, and syncs the
// placeholder type when becoming active.
TEST_F(LocationBarMediatorTest,
       SkipsLocationUpdatedWhenInactiveFeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kLocationBarPerformanceImprovements);

  id mock_consumer = OCMProtocolMock(@protocol(LocationBarConsumer));
  [mediator_ setConsumer:mock_consumer];

  mediator_.active = NO;

  OCMReject(
      [mock_consumer setPlaceholderType:LocationBarPlaceholderType::kNone]);
  [mediator_ locationUpdated];
  EXPECT_OCMOCK_VERIFY(mock_consumer);

  id inactive_consumer = OCMProtocolMock(@protocol(LocationBarConsumer));
  OCMReject(
      [inactive_consumer setPlaceholderType:LocationBarPlaceholderType::kNone]);
  [mediator_ setConsumer:inactive_consumer];
  EXPECT_OCMOCK_VERIFY(inactive_consumer);

  id active_mock_consumer = OCMProtocolMock(@protocol(LocationBarConsumer));
  [mediator_ setConsumer:active_mock_consumer];
  OCMExpect([active_mock_consumer
      setPlaceholderType:LocationBarPlaceholderType::kNone]);
  mediator_.active = YES;
  EXPECT_OCMOCK_VERIFY(active_mock_consumer);
}

// Tests that `locationUpdated` still updates the consumer when the mediator is
// inactive if `kLocationBarPerformanceImprovements` is disabled.
TEST_F(LocationBarMediatorTest,
       LocationUpdatedUpdatesConsumerWhenInactiveFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kLocationBarPerformanceImprovements);

  id mock_consumer = OCMProtocolMock(@protocol(LocationBarConsumer));
  [mediator_ setConsumer:mock_consumer];

  mediator_.active = NO;

  OCMExpect(
      [mock_consumer setPlaceholderType:LocationBarPlaceholderType::kNone]);
  [mediator_ locationUpdated];
  EXPECT_OCMOCK_VERIFY(mock_consumer);
}

// Tests that `copyURL` writes the active WebState's visible URL to the
// pasteboard service.
TEST_F(LocationBarMediatorTest, CopyURLWritesActiveWebStateURL) {
  AttachActiveWebStateWithURL(GURL("https://example.com/"));

  [mediator_ copyURL];

  ASSERT_EQ(1u, recorded_pasteboard_items_.count);
  EXPECT_NSEQ([NSURL URLWithString:@"https://example.com/"],
              recorded_pasteboard_items_[0][UTTypeURL.identifier]);
}

// Tests that `copyURL` does not write when there is no active WebState.
TEST_F(LocationBarMediatorTest, CopyURLWithoutActiveWebStateDoesNotWrite) {
  [mediator_ copyURL];

  EXPECT_EQ(0u, recorded_pasteboard_items_.count);
}

// Tests that `copyURL` is ignored after `-disconnect`.
TEST_F(LocationBarMediatorTest, CopyURLIgnoredAfterDisconnect) {
  AttachActiveWebStateWithURL(GURL("https://example.com/"));

  [mediator_ disconnect];
  pasteboard_service_.reset();
  [mediator_ copyURL];

  EXPECT_EQ(0u, recorded_pasteboard_items_.count);
}

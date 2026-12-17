// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/content_area_account_tab_helper.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/run_until.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/navigation_simulator.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/net_errors.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content_metadata.mojom.h"
#include "third_party/blink/public/mojom/content_extraction/frame_metadata_observer_registry.mojom.h"
#include "url/gurl.h"

namespace enterprise_connectors {
namespace {

using TagStatus = ContentAreaAccountTabHelper::TagStatus;

constexpr char kMainFrameUrl[] = "https://mail.google.com/mail/u/0/";
constexpr char kEmail[] = "user@example.com";
constexpr char kOtherEmail[] = "other@example.com";

struct Tag {
  std::string name;
  std::string content;
};

std::vector<blink::mojom::MetaTagPtr> MakeTags(const std::vector<Tag>& tags) {
  std::vector<blink::mojom::MetaTagPtr> result;
  for (const Tag& tag : tags) {
    result.push_back(blink::mojom::MetaTag::New(tag.name, tag.content));
  }
  return result;
}

// Returns the tags of a document with a single account tag holding `content`.
std::vector<blink::mojom::MetaTagPtr> MakeAccountTag(
    const std::string& content) {
  return MakeTags({{ContentAreaAccountTabHelper::kMetaTagName, content}});
}

ContentAreaAccountTabHelper::TagResult Parse(const std::vector<Tag>& tags) {
  return ContentAreaAccountTabHelper::ParseTag(MakeTags(tags));
}

ContentAreaAccountTabHelper::TagResult ParseContent(
    const std::string& content) {
  return ContentAreaAccountTabHelper::ParseTag(MakeAccountTag(content));
}

TEST(ContentAreaAccountTabHelperParseTest, ValidTag) {
  auto result = ParseContent(kEmail);
  EXPECT_EQ(TagStatus::kValid, result.status);
  EXPECT_EQ(kEmail, result.email);
}

TEST(ContentAreaAccountTabHelperParseTest, NoTags) {
  auto result = Parse({});
  EXPECT_EQ(TagStatus::kMissing, result.status);
  EXPECT_TRUE(result.email.empty());
}

TEST(ContentAreaAccountTabHelperParseTest, OtherTagsIgnored) {
  EXPECT_EQ(TagStatus::kMissing, Parse({{"author", kOtherEmail}}).status);

  auto result = Parse({{"author", kOtherEmail},
                       {ContentAreaAccountTabHelper::kMetaTagName, kEmail}});
  EXPECT_EQ(TagStatus::kValid, result.status);
  EXPECT_EQ(kEmail, result.email);
}

TEST(ContentAreaAccountTabHelperParseTest, DuplicateTagsThatAgree) {
  auto result = Parse({{ContentAreaAccountTabHelper::kMetaTagName, kEmail},
                       {ContentAreaAccountTabHelper::kMetaTagName, kEmail}});
  EXPECT_EQ(TagStatus::kValid, result.status);
  EXPECT_EQ(kEmail, result.email);
}

TEST(ContentAreaAccountTabHelperParseTest, DuplicateTagsThatDisagree) {
  auto result =
      Parse({{ContentAreaAccountTabHelper::kMetaTagName, kEmail},
             {ContentAreaAccountTabHelper::kMetaTagName, kOtherEmail}});
  EXPECT_EQ(TagStatus::kMissing, result.status);
  EXPECT_TRUE(result.email.empty());
}

TEST(ContentAreaAccountTabHelperParseTest, DuplicateTagsDifferingInWhitespace) {
  auto result = Parse(
      {{ContentAreaAccountTabHelper::kMetaTagName, kEmail},
       {ContentAreaAccountTabHelper::kMetaTagName, " user@example.com\n"}});
  EXPECT_EQ(TagStatus::kValid, result.status);
  EXPECT_EQ(kEmail, result.email);
}

TEST(ContentAreaAccountTabHelperParseTest, EmptyContent) {
  auto result = ParseContent("");
  EXPECT_EQ(TagStatus::kEmpty, result.status);
  EXPECT_TRUE(result.email.empty());

  EXPECT_EQ(TagStatus::kEmpty, ParseContent(" \t\n").status);
}

TEST(ContentAreaAccountTabHelperParseTest, SurroundingWhitespaceTrimmed) {
  auto result = ParseContent("  user@example.com\n");
  EXPECT_EQ(TagStatus::kValid, result.status);
  EXPECT_EQ(kEmail, result.email);
}

TEST(ContentAreaAccountTabHelperParseTest, ContentLength) {
  const std::string suffix = "@example.com";
  const std::string longest =
      std::string(ContentAreaAccountTabHelper::kMaxEmailLength - suffix.size(),
                  'a') +
      suffix;
  ASSERT_EQ(ContentAreaAccountTabHelper::kMaxEmailLength, longest.size());

  auto result = ParseContent(longest);
  EXPECT_EQ(TagStatus::kValid, result.status);
  EXPECT_EQ(longest, result.email);

  result = ParseContent("a" + longest);
  EXPECT_EQ(TagStatus::kTooLong, result.status);
  EXPECT_TRUE(result.email.empty());
}

TEST(ContentAreaAccountTabHelperParseTest, NotAnEmail) {
  const char* const kInvalid[] = {
      // For example an obfuscated Gaia ID instead of an email.
      "123456789012345678901",
      "@",
      "user@",
      "@example.com",
      "a@b@example.com",
      "user name@example.com",
      "user@exam ple.com",
      "user@example..com",
      "User Name <user@example.com>",
  };
  for (const char* content : kInvalid) {
    auto result = ParseContent(content);
    EXPECT_EQ(TagStatus::kNotAnEmail, result.status) << content;
    EXPECT_TRUE(result.email.empty()) << content;
  }
}

TEST(ContentAreaAccountTabHelperParseTest, WellFormedEmails) {
  const char* const kValid[] = {
      "user@example.com",
      "first.last+label@mail.example.co.uk",
      "USER_1@Example.COM",
      "user@localhost",
  };
  for (const char* content : kValid) {
    auto result = ParseContent(content);
    EXPECT_EQ(TagStatus::kValid, result.status) << content;
    EXPECT_EQ(content, result.email);
  }
}

// Stands in for the renderers of the tab: receives the helper's request to
// observe meta tags and lets a test report tags the way a renderer would.
class FakeRenderer : public blink::mojom::FrameMetadataObserverRegistry,
                     public content::WebContentsObserver {
 public:
  explicit FakeRenderer(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents) {
    InterceptRegistryRequests(web_contents->GetPrimaryMainFrame());
  }

  // Number of times the helper asked to observe meta tags.
  int observe_request_count() const { return observe_request_count_; }

  // The meta tag names of the helper's latest request.
  const std::vector<std::string>& observed_names() const {
    return observed_names_;
  }

  // Whether the helper is still listening to its latest request.
  bool has_connected_observer() {
    return observer_.is_bound() && observer_.is_connected();
  }

  // Reports `tags` to the helper, as the tags of the observed document.
  void ReportTags(std::vector<blink::mojom::MetaTagPtr> tags) {
    ASSERT_TRUE(observer_.is_bound());
    observer_->OnMetaTagsChanged(std::move(tags));
    observer_.FlushForTesting();
  }

  // Waits until every request the helper has sent so far has been received.
  void FlushRequests() { registry_receivers_.FlushForTesting(); }

  // Simulates the renderer of the observed document going away.
  void Disconnect() { observer_.reset(); }

 private:
  // blink::mojom::FrameMetadataObserverRegistry:
  void AddPaidContentMetadataObserver(
      mojo::PendingRemote<blink::mojom::PaidContentMetadataObserver> observer)
      override {}
  void AddMetaTagsObserver(
      const std::vector<std::string>& names,
      mojo::PendingRemote<blink::mojom::MetaTagsObserver> observer) override {
    ++observe_request_count_;
    observed_names_ = names;
    observer_.reset();
    observer_.Bind(std::move(observer));
  }

  // content::WebContentsObserver:
  void RenderFrameCreated(
      content::RenderFrameHost* render_frame_host) override {
    InterceptRegistryRequests(render_frame_host);
  }

  // A navigation can commit in a new RenderFrameHost. This is called before
  // the helper sees the new page.
  void ReadyToCommitNavigation(
      content::NavigationHandle* navigation_handle) override {
    InterceptRegistryRequests(navigation_handle->GetRenderFrameHost());
  }

  void InterceptRegistryRequests(content::RenderFrameHost* render_frame_host) {
    // The interfaces of a frame are only available once its renderer exists.
    if (!render_frame_host->IsRenderFrameLive()) {
      return;
    }
    service_manager::InterfaceProvider::TestApi(
        render_frame_host->GetRemoteInterfaces())
        .SetBinderForName(blink::mojom::FrameMetadataObserverRegistry::Name_,
                          base::BindRepeating(&FakeRenderer::BindRegistry,
                                              base::Unretained(this)));
  }

  void BindRegistry(mojo::ScopedMessagePipeHandle handle) {
    registry_receivers_.Add(
        this,
        mojo::PendingReceiver<blink::mojom::FrameMetadataObserverRegistry>(
            std::move(handle)));
  }

  mojo::ReceiverSet<blink::mojom::FrameMetadataObserverRegistry>
      registry_receivers_;
  mojo::Remote<blink::mojom::MetaTagsObserver> observer_;
  std::vector<std::string> observed_names_;
  int observe_request_count_ = 0;
};

class ContentAreaAccountTabHelperTest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    renderer_ = std::make_unique<FakeRenderer>(web_contents());
  }

  void TearDown() override {
    helper_.reset();
    renderer_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  ContentAreaAccountTabHelper* CreateHelper() {
    helper_ = std::make_unique<ContentAreaAccountTabHelper>(mock_tab_,
                                                            web_contents());
    return helper_.get();
  }

  // Navigates the tab to `url` and lets the helper's request to observe the
  // new page, if any, reach the renderer.
  void Navigate(const std::string& url) {
    NavigateAndCommit(GURL(url));
    renderer().FlushRequests();
  }

  FakeRenderer& renderer() { return *renderer_; }

 private:
  std::unique_ptr<FakeRenderer> renderer_;
  tabs::MockTabInterface mock_tab_;
  std::unique_ptr<ContentAreaAccountTabHelper> helper_;
};

TEST_F(ContentAreaAccountTabHelperTest, NotObservingBeforeNavigation) {
  ContentAreaAccountTabHelper* helper = CreateHelper();
  renderer().FlushRequests();

  EXPECT_FALSE(helper->is_observing_for_testing());
  EXPECT_EQ(0, renderer().observe_request_count());
  EXPECT_EQ(std::nullopt, helper->GetActiveAccountEmail());
}

TEST_F(ContentAreaAccountTabHelperTest, ObservesOnlyTheAccountTag) {
  CreateHelper();
  Navigate(kMainFrameUrl);

  EXPECT_THAT(renderer().observed_names(),
              testing::ElementsAre(ContentAreaAccountTabHelper::kMetaTagName));
}

TEST_F(ContentAreaAccountTabHelperTest, ObservesOnlyHttpsGooglePages) {
  ContentAreaAccountTabHelper* helper = CreateHelper();

  Navigate(kMainFrameUrl);
  EXPECT_TRUE(helper->is_observing_for_testing());
  EXPECT_EQ(1, renderer().observe_request_count());

  Navigate("https://example.com/");
  EXPECT_FALSE(helper->is_observing_for_testing());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !renderer().has_connected_observer(); }));
  EXPECT_EQ(1, renderer().observe_request_count());

  Navigate("https://docs.google.com/document/d/1");
  EXPECT_TRUE(helper->is_observing_for_testing());
  EXPECT_EQ(2, renderer().observe_request_count());

  Navigate("http://docs.google.com/document/d/1");
  EXPECT_FALSE(helper->is_observing_for_testing());

  Navigate("https://google.com.example.com/");
  EXPECT_FALSE(helper->is_observing_for_testing());
  EXPECT_EQ(2, renderer().observe_request_count());
}

// An error page shown for a Google URL isn't a page of that site.
TEST_F(ContentAreaAccountTabHelperTest, ErrorPageNotObserved) {
  ContentAreaAccountTabHelper* helper = CreateHelper();

  content::NavigationSimulator::NavigateAndFailFromBrowser(
      web_contents(), GURL(kMainFrameUrl), net::ERR_TIMED_OUT);
  renderer().FlushRequests();

  ASSERT_TRUE(web_contents()->GetPrimaryMainFrame()->IsErrorDocument());
  ASSERT_EQ(GURL(kMainFrameUrl), web_contents()->GetLastCommittedURL());
  EXPECT_FALSE(helper->is_observing_for_testing());
  EXPECT_EQ(0, renderer().observe_request_count());
}

TEST_F(ContentAreaAccountTabHelperTest, AttachedToAlreadyNavigatedTab) {
  Navigate(kMainFrameUrl);

  ContentAreaAccountTabHelper* helper = CreateHelper();
  renderer().FlushRequests();
  EXPECT_TRUE(helper->is_observing_for_testing());

  renderer().ReportTags(MakeAccountTag(kEmail));
  EXPECT_EQ(kEmail, helper->GetActiveAccountEmail());
}

TEST_F(ContentAreaAccountTabHelperTest, MissingUntilTagIsReported) {
  ContentAreaAccountTabHelper* helper = CreateHelper();
  Navigate(kMainFrameUrl);
  EXPECT_EQ(TagStatus::kMissing, helper->ReadTag().status);
  EXPECT_EQ(std::nullopt, helper->GetActiveAccountEmail());

  renderer().ReportTags(MakeAccountTag(kEmail));

  EXPECT_EQ(TagStatus::kValid, helper->ReadTag().status);
  EXPECT_EQ(kEmail, helper->GetActiveAccountEmail());
}

TEST_F(ContentAreaAccountTabHelperTest, LatestReportWins) {
  ContentAreaAccountTabHelper* helper = CreateHelper();
  Navigate(kMainFrameUrl);
  renderer().ReportTags(MakeAccountTag(kEmail));

  // The page changes the tag in place.
  renderer().ReportTags(MakeAccountTag(kOtherEmail));
  EXPECT_EQ(kOtherEmail, helper->GetActiveAccountEmail());

  // The page changes the tag to something that isn't an email.
  renderer().ReportTags(MakeAccountTag("123456789012345678901"));
  EXPECT_EQ(TagStatus::kNotAnEmail, helper->ReadTag().status);
  EXPECT_EQ(std::nullopt, helper->GetActiveAccountEmail());

  // The page removes the tag.
  renderer().ReportTags({});
  EXPECT_EQ(TagStatus::kMissing, helper->ReadTag().status);
}

// A new page never inherits the account of the previous one.
TEST_F(ContentAreaAccountTabHelperTest, NewDocumentDropsTag) {
  ContentAreaAccountTabHelper* helper = CreateHelper();
  Navigate(kMainFrameUrl);
  renderer().ReportTags(MakeAccountTag(kEmail));
  ASSERT_EQ(kEmail, helper->GetActiveAccountEmail());

  Navigate("https://mail.google.com/mail/u/1/");
  EXPECT_EQ(std::nullopt, helper->GetActiveAccountEmail());
  EXPECT_EQ(2, renderer().observe_request_count());

  renderer().ReportTags(MakeAccountTag(kOtherEmail));
  EXPECT_EQ(kOtherEmail, helper->GetActiveAccountEmail());
}

TEST_F(ContentAreaAccountTabHelperTest, NonGooglePageDropsTag) {
  ContentAreaAccountTabHelper* helper = CreateHelper();
  Navigate(kMainFrameUrl);
  renderer().ReportTags(MakeAccountTag(kEmail));
  ASSERT_EQ(kEmail, helper->GetActiveAccountEmail());

  Navigate("https://example.com/");
  EXPECT_EQ(std::nullopt, helper->GetActiveAccountEmail());
}

// Web apps such as Gmail change the URL of the page without loading a new
// document. The tag of the document stays readable.
TEST_F(ContentAreaAccountTabHelperTest, SameDocumentNavigationKeepsTag) {
  ContentAreaAccountTabHelper* helper = CreateHelper();
  Navigate(kMainFrameUrl);
  renderer().ReportTags(MakeAccountTag(kEmail));
  ASSERT_EQ(kEmail, helper->GetActiveAccountEmail());

  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://mail.google.com/mail/u/0/#inbox/123"), main_rfh())
      ->CommitSameDocument();
  renderer().FlushRequests();

  EXPECT_EQ(kEmail, helper->GetActiveAccountEmail());
  EXPECT_EQ(1, renderer().observe_request_count());

  // Later changes of the tag are still received.
  renderer().ReportTags(MakeAccountTag(kOtherEmail));
  EXPECT_EQ(kOtherEmail, helper->GetActiveAccountEmail());
}

TEST_F(ContentAreaAccountTabHelperTest, RendererGoneDropsTag) {
  ContentAreaAccountTabHelper* helper = CreateHelper();
  Navigate(kMainFrameUrl);
  renderer().ReportTags(MakeAccountTag(kEmail));
  ASSERT_EQ(kEmail, helper->GetActiveAccountEmail());

  renderer().Disconnect();

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !helper->is_observing_for_testing(); }));
  EXPECT_EQ(std::nullopt, helper->GetActiveAccountEmail());
}

}  // namespace
}  // namespace enterprise_connectors

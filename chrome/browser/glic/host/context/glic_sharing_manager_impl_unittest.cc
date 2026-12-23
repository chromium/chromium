// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/context/glic_sharing_manager_impl.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/test/test_future.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/context/glic_empty_focused_browser_manager.h"
#include "chrome/browser/glic/host/context/glic_empty_focused_tab_manager.h"
#include "chrome/browser/glic/host/context/glic_empty_pinned_tab_manager.h"
#include "chrome/browser/glic/host/context/glic_focused_browser_manager.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/test_support/scoped_page_context_eligibility.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/test/base/testing_profile.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "url/gurl.h"

namespace glic {
namespace {

class FakePinnedTabManager : public GlicEmptyPinnedTabManager {
 public:
  void set_pinned(bool pinned) { pinned_ = pinned; }
  bool IsTabPinned(tabs::TabHandle tab_handle) const override {
    return pinned_;
  }

 private:
  bool pinned_ = true;
};

class FakePageContextEligibilityHelper
    : public tabs::PageContextEligibilityHelper {
 public:
  FakePageContextEligibilityHelper(
      tabs::TabInterface& tab,
      optimization_guide::PageContextEligibilityStatus status)
      : tabs::PageContextEligibilityHelper(tab), status_(status) {}

  void set_status(optimization_guide::PageContextEligibilityStatus status) {
    status_ = status;
  }

  optimization_guide::PageContextEligibilityStatus IsPageContextEligible()
      const override {
    return status_;
  }

 private:
  optimization_guide::PageContextEligibilityStatus status_;
};

class FakeAIPageContentAgent : public blink::mojom::AIPageContentAgent {
 public:
  explicit FakeAIPageContentAgent(content::RenderFrameHost* rfh)
      : rfh_id_(rfh->GetGlobalId()) {
    service_manager::InterfaceProvider::TestApi test_api(
        rfh->GetRemoteInterfaces());
    test_api.SetBinderForName(blink::mojom::AIPageContentAgent::Name_,
                              base::BindRepeating(&FakeAIPageContentAgent::Bind,
                                                  base::Unretained(this)));
  }

  ~FakeAIPageContentAgent() override {
    receivers_.Clear();
    if (auto* rfh = content::RenderFrameHost::FromID(rfh_id_)) {
      service_manager::InterfaceProvider::TestApi test_api(
          rfh->GetRemoteInterfaces());
      if (test_api.HasBinderForName(blink::mojom::AIPageContentAgent::Name_)) {
        test_api.ClearBinderForName(blink::mojom::AIPageContentAgent::Name_);
      }
    }
  }

  void GetAIPageContent(blink::mojom::AIPageContentOptionsPtr options,
                        GetAIPageContentCallback callback) override {
    std::move(callback).Run(nullptr);
  }

  void GetImageBytes(int32_t dom_node_id,
                     const blink::DocumentToken& document_token,
                     GetImageBytesCallback callback) override {
    received_request_ = true;
    saved_callback_ = std::move(callback);
    if (on_request_) {
      std::move(on_request_).Run();
    }
  }

  bool received_request() const { return received_request_; }

  void FlushForTesting() { receivers_.FlushForTesting(); }

  void WaitForRequest() {
    if (saved_callback_) {
      return;
    }
    base::RunLoop run_loop;
    on_request_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void RespondWithImageBytes() {
    CHECK(saved_callback_);
    auto result = blink::mojom::AIPageContentImageBytesResult::New();
    const std::vector<uint8_t> bytes = {0x47, 0x49, 0x46, 0x38};
    result->image_bytes = mojo_base::BigBuffer(bytes);
    result->image_info = blink::mojom::AIPageContentImageInfo::New();
    result->image_info->mime_type = "image/gif";
    std::move(saved_callback_).Run(std::move(result));
  }

 private:
  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(this,
                   mojo::PendingReceiver<blink::mojom::AIPageContentAgent>(
                       std::move(handle)));
  }

  content::GlobalRenderFrameHostId rfh_id_;
  bool received_request_ = false;
  GetImageBytesCallback saved_callback_;
  mojo::ReceiverSet<blink::mojom::AIPageContentAgent> receivers_;
  base::OnceClosure on_request_;
};

class GlicSharingManagerImplTest : public testing::Test {
 protected:
  ScopedPageContextEligibilityForTesting scoped_eligibility_;
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
};

TEST_F(GlicSharingManagerImplTest,
       GetContextForActorFromTab_NullWebContentsReturnsTabNotFound) {
  GlicSharingManagerImpl sharing_manager(
      nullptr, static_cast<GlicFocusedBrowserManager*>(nullptr), nullptr,
      &profile_);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetProfile).WillByDefault(testing::Return(&profile_));
  ON_CALL(mock_tab, GetContents).WillByDefault(testing::Return(nullptr));

  base::test::TestFuture<GlicGetContextResult> future;
  sharing_manager.GetContextForActorFromTab(
      mock_tab.GetHandle(), mojom::TabContextOptions(), future.GetCallback());

  const GlicGetContextResult& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            GlicGetContextFromTabError::kTabNotFound);
  EXPECT_EQ(result.error().message, "tab web contents not found");
}

TEST_F(
    GlicSharingManagerImplTest,
    GetContextForActorFromTab_MissingGlicServiceReturnsPageContextNotEligible) {
  GlicSharingManagerImpl sharing_manager(
      nullptr, static_cast<GlicFocusedBrowserManager*>(nullptr), nullptr,
      &profile_);

  std::unique_ptr<content::WebContents> wc =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  const GURL url("https://example.com/");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(wc.get(), url);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetProfile).WillByDefault(testing::Return(&profile_));
  ON_CALL(mock_tab, GetContents).WillByDefault(testing::Return(wc.get()));
  ON_CALL(mock_tab, GetURL).WillByDefault(testing::Return(url));

  base::test::TestFuture<GlicGetContextResult> future;
  sharing_manager.GetContextForActorFromTab(
      mock_tab.GetHandle(), mojom::TabContextOptions(), future.GetCallback());

  const GlicGetContextResult& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            GlicGetContextFromTabError::kPageContextNotEligible);
  EXPECT_EQ(result.error().message, "enterprise policy checker unavailable");
}

std::unique_ptr<content::WebContents> CreateCommittedWebContents(
    TestingProfile* profile,
    const GURL& url) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile, nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents.get(),
                                                             url);
  return web_contents;
}

struct ImageBytesTestEnv {
  explicit ImageBytesTestEnv(
      TestingProfile* profile,
      std::optional<optimization_guide::PageContextEligibilityStatus>
          eligibility_status =
              optimization_guide::PageContextEligibilityStatus::kEligible,
      const GURL& url = GURL("https://example.com/"))
      : sharing_manager(std::make_unique<GlicSharingManagerImpl>(
            std::make_unique<GlicEmptyFocusedTabManager>(),
            std::make_unique<GlicEmptyFocusedBrowserManager>(),
            &pinned_tab_manager,
            profile)),
        web_contents(CreateCommittedWebContents(profile, url)),
        fake_agent(web_contents->GetPrimaryMainFrame()) {
    std::optional<std::string> maybe_doc_id =
        optimization_guide::DocumentIdentifierUserData::GetDocumentIdentifier(
            web_contents->GetPrimaryMainFrame()->GetGlobalFrameToken());
    CHECK(maybe_doc_id.has_value());
    doc_id = *maybe_doc_id;

    ON_CALL(mock_tab, GetProfile).WillByDefault(testing::Return(profile));
    ON_CALL(mock_tab, GetContents)
        .WillByDefault(testing::Return(web_contents.get()));
    ON_CALL(mock_tab, GetURL).WillByDefault(testing::Return(url));
    ON_CALL(mock_tab, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(user_data_host));
    if (eligibility_status.has_value()) {
      eligibility_helper.emplace(mock_tab, *eligibility_status);
    }
  }

  FakePinnedTabManager pinned_tab_manager;
  std::unique_ptr<GlicSharingManagerImpl> sharing_manager;
  std::unique_ptr<content::WebContents> web_contents;
  FakeAIPageContentAgent fake_agent;
  std::string doc_id;
  ui::UnownedUserDataHost user_data_host;
  tabs::MockTabInterface mock_tab;
  std::optional<FakePageContextEligibilityHelper> eligibility_helper;
};

TEST_F(GlicSharingManagerImplTest,
       GetImageBytes_MissingEligibilityHelperReturnsPageContextNotEligible) {
  ImageBytesTestEnv env(&profile_, /*eligibility_status=*/std::nullopt);

  base::test::TestFuture<GlicGetImageBytesResult> future;
  env.sharing_manager->GetImageBytes(env.mock_tab.GetHandle(), env.doc_id, 1,
                                     future.GetCallback());

  const GlicGetImageBytesResult& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            GlicGetContextFromTabError::kPageContextNotEligible);
  env.fake_agent.FlushForTesting();
  EXPECT_FALSE(env.fake_agent.received_request());
}

TEST_F(GlicSharingManagerImplTest,
       GetImageBytes_UnknownEligibilityReturnsPageContextNotEligible) {
  ImageBytesTestEnv env(
      &profile_, optimization_guide::PageContextEligibilityStatus::kUnknown);

  base::test::TestFuture<GlicGetImageBytesResult> future;
  env.sharing_manager->GetImageBytes(env.mock_tab.GetHandle(), env.doc_id, 1,
                                     future.GetCallback());

  const GlicGetImageBytesResult& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            GlicGetContextFromTabError::kPageContextNotEligible);
  env.fake_agent.FlushForTesting();
  EXPECT_FALSE(env.fake_agent.received_request());
}

TEST_F(GlicSharingManagerImplTest,
       GetImageBytes_NotEligibleReturnsPageContextNotEligible) {
  ImageBytesTestEnv env(
      &profile_,
      optimization_guide::PageContextEligibilityStatus::kNotEligible);

  base::test::TestFuture<GlicGetImageBytesResult> future;
  env.sharing_manager->GetImageBytes(env.mock_tab.GetHandle(), env.doc_id, 1,
                                     future.GetCallback());

  const GlicGetImageBytesResult& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            GlicGetContextFromTabError::kPageContextNotEligible);
  env.fake_agent.FlushForTesting();
  EXPECT_FALSE(env.fake_agent.received_request());
}

TEST_F(GlicSharingManagerImplTest,
       GetImageBytes_DiscardedWebContentsReturnsTabNotFound) {
  ImageBytesTestEnv env(&profile_);
  env.web_contents->SetWasDiscarded(true);

  base::test::TestFuture<GlicGetImageBytesResult> future;
  env.sharing_manager->GetImageBytes(env.mock_tab.GetHandle(), env.doc_id, 1,
                                     future.GetCallback());

  const GlicGetImageBytesResult& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            GlicGetContextFromTabError::kTabNotFound);
  env.fake_agent.FlushForTesting();
  EXPECT_FALSE(env.fake_agent.received_request());
}

TEST_F(GlicSharingManagerImplTest, GetImageBytes_EligibleTabSucceeds) {
  ImageBytesTestEnv env(&profile_);

  base::test::TestFuture<GlicGetImageBytesResult> future;
  env.sharing_manager->GetImageBytes(env.mock_tab.GetHandle(), env.doc_id, 1,
                                     future.GetCallback());
  env.fake_agent.WaitForRequest();
  env.fake_agent.RespondWithImageBytes();

  const GlicGetImageBytesResult& result = future.Get();
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result.value());
  EXPECT_EQ(result.value()->image_bytes.size(), 4u);
}

TEST_F(GlicSharingManagerImplTest,
       GetImageBytes_MidFlightIneligibleReturnsPageContextNotEligible) {
  ImageBytesTestEnv env(&profile_);

  base::test::TestFuture<GlicGetImageBytesResult> future;
  env.sharing_manager->GetImageBytes(env.mock_tab.GetHandle(), env.doc_id, 1,
                                     future.GetCallback());
  env.fake_agent.WaitForRequest();

  // Eligibility flips to ineligible while the IPC is in flight.
  env.eligibility_helper->set_status(
      optimization_guide::PageContextEligibilityStatus::kNotEligible);
  env.fake_agent.RespondWithImageBytes();

  const GlicGetImageBytesResult& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            GlicGetContextFromTabError::kPageContextNotEligible);
}

TEST_F(GlicSharingManagerImplTest,
       GetImageBytes_MidFlightUnknownEligibilityReturnsPageContextNotEligible) {
  ImageBytesTestEnv env(&profile_);

  base::test::TestFuture<GlicGetImageBytesResult> future;
  env.sharing_manager->GetImageBytes(env.mock_tab.GetHandle(), env.doc_id, 1,
                                     future.GetCallback());
  env.fake_agent.WaitForRequest();

  // Eligibility reverts to unknown while the IPC is in flight.
  env.eligibility_helper->set_status(
      optimization_guide::PageContextEligibilityStatus::kUnknown);
  env.fake_agent.RespondWithImageBytes();

  const GlicGetImageBytesResult& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            GlicGetContextFromTabError::kPageContextNotEligible);
}

TEST_F(GlicSharingManagerImplTest,
       GetImageBytes_MidFlightNavigationReturnsWebContentsChanged) {
  ImageBytesTestEnv env(
      &profile_, optimization_guide::PageContextEligibilityStatus::kEligible,
      GURL("https://example.com/a"));

  base::test::TestFuture<GlicGetImageBytesResult> future;
  env.sharing_manager->GetImageBytes(env.mock_tab.GetHandle(), env.doc_id, 1,
                                     future.GetCallback());
  env.fake_agent.WaitForRequest();

  // Navigate to a different document while the IPC is in flight.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      env.web_contents.get(), GURL("https://other.example/b"));
  env.fake_agent.RespondWithImageBytes();

  const GlicGetImageBytesResult& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            GlicGetContextFromTabError::kWebContentsChanged);
}

TEST_F(GlicSharingManagerImplTest,
       GetImageBytes_MidFlightDiscardedWebContentsReturnsTabNotFound) {
  ImageBytesTestEnv env(&profile_);

  base::test::TestFuture<GlicGetImageBytesResult> future;
  env.sharing_manager->GetImageBytes(env.mock_tab.GetHandle(), env.doc_id, 1,
                                     future.GetCallback());
  env.fake_agent.WaitForRequest();

  env.web_contents->SetWasDiscarded(true);
  env.fake_agent.RespondWithImageBytes();

  const GlicGetImageBytesResult& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            GlicGetContextFromTabError::kTabNotFound);
}

TEST_F(GlicSharingManagerImplTest,
       GetImageBytes_MidFlightUnpinReturnsPermissionDenied) {
  profile_.GetPrefs()->SetBoolean(glic::prefs::kGlicTabContextEnabled, true);
  ImageBytesTestEnv env(&profile_);

  base::test::TestFuture<GlicGetImageBytesResult> future;
  env.sharing_manager->GetImageBytes(env.mock_tab.GetHandle(), env.doc_id, 1,
                                     future.GetCallback());
  env.fake_agent.WaitForRequest();

  env.pinned_tab_manager.set_pinned(false);
  env.fake_agent.RespondWithImageBytes();

  const GlicGetImageBytesResult& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            GlicGetContextFromTabError::kPermissionDenied);
}

TEST_F(GlicSharingManagerImplTest,
       GetImageBytes_MidFlightSharingManagerDestroyedInvokesCallbackWithError) {
  ImageBytesTestEnv env(&profile_);

  base::test::TestFuture<GlicGetImageBytesResult> future;
  env.sharing_manager->GetImageBytes(env.mock_tab.GetHandle(), env.doc_id, 1,
                                     future.GetCallback());
  env.fake_agent.WaitForRequest();

  env.sharing_manager.reset();
  env.fake_agent.RespondWithImageBytes();

  const GlicGetImageBytesResult& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            GlicGetContextFromTabError::kPageContextNotEligible);
}

}  // namespace
}  // namespace glic
